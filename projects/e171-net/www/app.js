// Main controller for e171-net Web UI v4.2 (#50-#59). Zero external CDN.
const $ = id => document.getElementById(id);
const fetchJSON = E171Net.makeFetchJSON();
const WM = E171WM;
const hist = { cpu: [], net: [], cmd: [], cIdx: -1, logRaw: '', logSrc: 'none', fftTimes: [] };
let sse = null, sseOpen = false, diagTimer = null, lockTimer = null;
let sortMode = 'name', logPaused = false, logAuto = true, prevPath = '', mcpTools = [];
try { hist.cmd = JSON.parse(localStorage.getItem('e171_cmd_hist') || '[]'); } catch {}

function esc(s) {
  return String(s).replace(/[&<>"']/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));
}
function showAuth() {
  $('auth').style.display = 'flex';
  setTimeout(() => { if ($('pin')) $('pin').focus(); }, 30);
}
function clearSensitiveDOM() {
  ['st', 'fl', 'lout', 'tout', 'rout', 'procs', 'anom-out', 'mcp-out', 'ai-out'].forEach(id => { if ($(id)) $(id).textContent = ''; });
  $('apps-list').textContent = 'Locked'; $('app-desc').textContent = ''; $('app-open').style.display = 'none';
  $('app-frame').src = 'about:blank';
  hist.logRaw = ''; hist.cpu = []; hist.net = [];
}
function startLockCountdown(secs) {
  clearInterval(lockTimer);
  let rem = Math.max(1, parseInt(secs, 10) || 15);
  const btn = $('btn-unlock'); btn.disabled = true;
  $('aerr').textContent = `Locked (${rem}s)`;
  lockTimer = setInterval(() => {
    rem--;
    if (rem <= 0) { clearInterval(lockTimer); btn.disabled = false; $('aerr').textContent = ''; }
    else $('aerr').textContent = `Locked (${rem}s)`;
  }, 1000);
}
async function login() {
  const btn = $('btn-unlock'); if (btn.disabled) return;
  btn.disabled = true; $('aerr').textContent = '';
  try {
    const r = await fetch('/api/login', { method: 'POST', body: $('pin').value });
    if (r.ok) {
      $('pin').value = ''; $('auth').style.display = 'none'; btn.disabled = false;
      WM.toast('Unlocked', 'ok'); startApp();
    } else if (r.status === 429) {
      startLockCountdown(r.headers.get('Retry-After'));
    } else {
      btn.disabled = false; $('aerr').textContent = 'Wrong PIN';
    }
  } catch (e) { btn.disabled = false; $('aerr').textContent = 'Network error: ' + e.message; }
}
async function logout() {
  if (sse) { sse.close(); sse = null; sseOpen = false; }
  clearInterval(diagTimer); diagTimer = null;
  try { await fetch('/api/logout', { method: 'POST' }); } catch {}
  clearSensitiveDOM(); showAuth();
}
async function apiFetch(url, opts) {
  const r = await fetch(url, opts);
  if (r.status === 401) { showAuth(); throw new Error('auth'); }
  return r;
}

function drawSpark(id, arr, color, maxV) {
  const cv = $(id); if (!cv) return;
  const dpr = window.devicePixelRatio || 1;
  const cw = cv.clientWidth || 276, ch = cv.clientHeight || 52;
  if (cv.width !== Math.round(cw * dpr) || cv.height !== Math.round(ch * dpr)) {
    cv.width = Math.round(cw * dpr); cv.height = Math.round(ch * dpr);
  }
  const ctx = cv.getContext('2d');
  ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
  ctx.clearRect(0, 0, cw, ch);
  ctx.strokeStyle = 'rgba(255,255,255,.07)'; ctx.lineWidth = 1;
  ctx.beginPath(); ctx.moveTo(0, ch / 2); ctx.lineTo(cw, ch / 2); ctx.stroke();
  if (arr.length < 2) return;
  const mx = Math.max(maxV || 1, ...arr);
  ctx.strokeStyle = color; ctx.lineWidth = 1.8; ctx.beginPath();
  arr.forEach((v, i) => {
    const x = (i / (Math.max(2, arr.length) - 1)) * cw;
    const y = ch - 4 - (v / mx) * (ch - 10);
    i ? ctx.lineTo(x, y) : ctx.moveTo(x, y);
  });
  ctx.stroke();
}
function renderStatus(s) {
  $('ld').style.background = '#38b44a';
  $('st').innerHTML = `<div>Kernel</div><div>${esc(s.kernel)} (${esc(s.arch)})</div><div>Uptime</div><div>${esc(s.uptime_s)} s · load ${esc((s.load || '').split(' ')[0])}</div><div>RAM Free/Av</div><div>${s.mem_free_kb}/${s.mem_avail_kb}/${s.mem_total_kb} KiB</div><div>microSD</div><div>${s.sd_ok ? '/mnt ro' : 'absent'} · align ${s.alignment}</div><div>usb0 total</div><div>${s.usb0.rx_bytes} / ${s.usb0.tx_bytes} B</div>`;
}
async function refreshDiag() {
  try {
    if (!sseOpen) renderStatus(await fetchJSON('/api/status', { tries: 2 }));
    const d = await fetchJSON('/api/diag', { tries: 2 });
    const kbs = ((d.usb0.rx_bps || 0) + (d.usb0.tx_bps || 0)) / 1024;
    hist.cpu.push(d.cpu_pct || 0); if (hist.cpu.length > 40) hist.cpu.shift();
    hist.net.push(kbs); if (hist.net.length > 40) hist.net.shift();
    $('cpu-lbl').textContent = `${(d.cpu_pct || 0).toFixed(1)}% (ncm ${(d.ncm_cpu_pct || 0).toFixed(1)}%)`;
    $('net-lbl').textContent = `${kbs.toFixed(1)} KiB/s`;
    drawSpark('sp-cpu', hist.cpu, '#e95420', 100);
    drawSpark('sp-net', hist.net, '#38b44a', 10);
    if (d.procs) $('procs').textContent = `procs(${d.procs.length}): ` + d.procs.map(p => `${p.pid}:${p.comm}(${p.rss_kb}K)`).join(' ');
    if (!logPaused) { hist.logRaw = d.log_tail || ''; hist.logSrc = d.log_src || 'none'; renderLogs(); }
  } catch (e) {
    if (e.status === 401) showAuth();
    else $('ld').style.background = '#df382c';
  }
}
function saveCmdHist(c) {
  if (hist.cmd[hist.cmd.length - 1] !== c) {
    hist.cmd.push(c); if (hist.cmd.length > 50) hist.cmd.shift();
    try { localStorage.setItem('e171_cmd_hist', JSON.stringify(hist.cmd)); } catch {}
  }
}
function termKey(e) {
  if (e.key === 'Enter') runCmd(false);
  else if (e.key === 'ArrowUp' && hist.cmd.length) {
    e.preventDefault(); hist.cIdx = Math.min(hist.cmd.length - 1, hist.cIdx + 1);
    $('cmd').value = hist.cmd[hist.cmd.length - 1 - hist.cIdx];
  } else if (e.key === 'ArrowDown') {
    e.preventDefault(); hist.cIdx = Math.max(-1, hist.cIdx - 1);
    $('cmd').value = hist.cIdx >= 0 ? hist.cmd[hist.cmd.length - 1 - hist.cIdx] : '';
  }
}
function presetCmd(c, asyncMode) { $('cmd').value = c; runCmd(!!asyncMode); }
async function copyOut(id) {
  try { await navigator.clipboard.writeText($(id).textContent || ''); WM.toast('Copied', 'ok'); }
  catch (e) { WM.toast('Copy failed: ' + e.message, 'err'); }
}
async function runCmd(asyncMode) {
  const c = $('cmd').value.trim(); if (!c) return;
  saveCmdHist(c); hist.cIdx = -1;
  const out = $('tout'); out.textContent = asyncMode ? 'Queued async…' : 'Running…';
  try {
    const j = await fetchJSON('/api/exec' + (asyncMode ? '?async=1' : ''), { method: 'POST', body: c, tries: 1, timeout: 18000 });
    if (j.job_id) {
      WM.toast('Job ' + j.job_id + ' started');
      for (let i = 0; i < 60; i++) {
        await new Promise(res => setTimeout(res, 300));
        const jr = await fetchJSON('/api/exec/' + j.job_id, { tries: 2 });
        out.textContent = `[job=${j.job_id} done=${jr.done} rc=${jr.rc}]\n${jr.out || ''}`;
        out.scrollTop = out.scrollHeight;
        if (jr.done) break;
      }
    } else {
      out.textContent = `[rc=${j.rc ?? -1}]\n${j.out ?? j.error ?? ''}`;
      out.scrollTop = out.scrollHeight;
    }
  } catch (e) {
    if (e.status === 401) showAuth();
    else { out.textContent = 'Error: ' + e.message; WM.toast('Exec error: ' + e.message, 'err'); }
  }
}

async function quick(c) {
  const t0 = performance.now(), out = $('rout');
  out.textContent = 'Running ' + c + '…';
  try {
    const j = await fetchJSON('/api/exec', { method: 'POST', body: c, tries: 2, timeout: 12000 });
    out.textContent = `[rc=${j.rc} ${Math.round(performance.now() - t0)}ms]\n${j.out ?? j.error ?? ''}`;
  } catch (e) {
    if (e.status === 401) showAuth();
    else out.textContent = 'Error: ' + e.message;
  }
}
function runPyArg() { quick('/bin/micropython -c ' + (($('rt-arg').value.trim()) || 'print(6*7)')); }
function runRouterArg() { quick('/runtimes/e171-router' + ($('rt-arg').value.trim() ? ' ' + $('rt-arg').value.trim() : '')); }
function runAnomalyRt() { quick('/runtimes/e171-anomaly'); }
async function runAnomaly() {
  $('anom-out').textContent = 'Running e171-anomaly…';
  try {
    const j = await fetchJSON('/api/exec', { method: 'POST', body: '/runtimes/e171-anomaly', tries: 2 });
    $('anom-out').textContent = `[rc=${j.rc}]\n${j.out || j.error || '(empty)'}`;
  } catch (e) { $('anom-out').textContent = 'Error: ' + e.message; }
}
async function runDsp() {
  $('dsp-info').textContent = 'Running…';
  try {
    const j = await fetchJSON('/api/exec', { method: 'POST', body: '/runtimes/kissfft-q15', tries: 2 });
    const m = j.out || '';
    const pk = (m.match(/PEAK_BIN=(\d+)/) || [])[1] || '?';
    const us = Number((m.match(/PER_FFT_US=(\d+)/) || [])[1] || 0);
    $('dsp-info').textContent = `PEAK=${pk} ${us}µs/FFT ${/MATCH=1/.test(m) ? 'MATCH' : 'CHECK'}`;
    if (us) {
      hist.fftTimes.push(us); if (hist.fftTimes.length > 24) hist.fftTimes.shift();
      $('fft-t-lbl').textContent = `${us} µs`;
      drawSpark('fft-times', hist.fftTimes, '#ff9b71', 2000);
    }
    const cv = $('fft-cv'), ctx = cv.getContext('2d'), w = cv.width, h = cv.height;
    ctx.clearRect(0, 0, w, h);
    const bins = 64, pbin = Number(pk) || 17;
    for (let i = 0; i < bins; i++) {
      const val = i === pbin ? 0.9 : Math.max(0.04, 0.14 * Math.exp(-Math.abs(i - pbin) * 0.6));
      ctx.fillStyle = i === pbin ? '#e95420' : '#584b6e';
      ctx.fillRect((i / bins) * w + 1, h - 18 - val * (h - 26), Math.max(2, w / bins - 2), val * (h - 26));
    }
    ctx.fillStyle = '#aca3b5'; ctx.font = '10px monospace';
    ctx.fillText(`Synthetic envelope around PEAK_BIN=${pbin} (${us} µs/FFT)`, 6, h - 4);
  } catch (e) {
    if (e.status === 401) showAuth();
    else $('dsp-info').textContent = 'Error: ' + e.message;
  }
}
function go(p) { $('fpath').value = p || '/'; loadFiles(); }
function goUp() {
  let p = ($('fpath').value || '/').replace(/\/+$/, '');
  if (!p || p === '/') return go('/');
  const idx = p.lastIndexOf('/'); go(idx <= 0 ? '/' : p.slice(0, idx));
}
function toggleSort() { sortMode = sortMode === 'name' ? 'size' : 'name'; $('sort-btn').textContent = sortMode === 'name' ? 'Name' : 'Size'; loadFiles(); }
function renderCrumbs(p) {
  const c = $('fcrumb'); c.innerHTML = '';
  const rootB = document.createElement('button'); rootB.textContent = '/'; rootB.onclick = () => go('/'); c.appendChild(rootB);
  let acc = '';
  p.split('/').filter(Boolean).forEach(seg => {
    acc += '/' + seg; const cur = acc;
    const sp = document.createElement('span'); sp.textContent = '›'; c.appendChild(sp);
    const b = document.createElement('button'); b.textContent = seg; b.onclick = () => go(cur); c.appendChild(b);
  });
}

async function fsPost(url, payload, okMsg) {
  try {
    const r = await apiFetch(url, { method: 'POST', body: JSON.stringify(payload) });
    if (r.ok) { WM.toast(okMsg, 'ok'); loadFiles(); }
    else { const j = await r.json().catch(() => ({})); WM.toast(`${r.status}: ${j.error || 'denied'}`, 'err'); }
  } catch (e) { if (e.message !== 'auth') WM.toast('Error: ' + e.message, 'err'); }
}
async function loadFiles() {
  const p = $('fpath').value || '/tmp';
  renderCrumbs(p);
  const ul = $('fl'); ul.innerHTML = '<li class="mut">Loading…</li>';
  try {
    const j = await fetchJSON('/api/files?path=' + encodeURIComponent(p), { tries: 2 });
    ul.innerHTML = '';
    if (!j.entries) { ul.innerHTML = `<li>${esc(j.error || 'error')}</li>`; return; }
    const wr = p.startsWith('/tmp');
    j.entries.sort((a, b) => (b.dir - a.dir) || (sortMode === 'size' ? b.size - a.size : a.name.localeCompare(b.name))).forEach(e => {
      const np = (p === '/' ? '' : p) + '/' + e.name;
      const li = document.createElement('li');
      const sp = document.createElement('span'); sp.className = 'nm'; sp.textContent = (e.dir ? '📁 ' : '📄 ') + e.name;
      sp.onclick = () => e.dir ? go(np) : previewFile(np);
      const tag = document.createElement('span'); tag.className = 'mut'; tag.textContent = e.dir ? 'dir' : e.size + 'B';
      li.appendChild(sp); li.appendChild(tag);
      if (wr) {
        const rb = document.createElement('button'); rb.className = 'btn sm'; rb.textContent = '✎';
        rb.onclick = () => { const nn = prompt('New path:', np); if (nn && nn !== np) fsPost('/api/fs/rename', { from: np, to: nn }, 'Renamed'); };
        const db = document.createElement('button'); db.className = 'btn dng sm'; db.textContent = '×';
        db.onclick = () => { if (confirm('Delete ' + np + '?')) fsPost('/api/fs/delete', { path: np }, 'Deleted'); };
        li.appendChild(rb); li.appendChild(db);
      }
      ul.appendChild(li);
    });
  } catch (e) {
    if (e.status === 401) showAuth();
    else { ul.innerHTML = `<li class="mut">Error: ${esc(e.message)} <button class="btn sm" onclick="loadFiles()">Retry</button></li>`; }
  }
}
function mkDirPrompt() { const n = prompt('New folder inside /tmp/:', '/tmp/newdir'); if (n) fsPost('/api/fs/mkdir', { path: n }, 'Created ' + n); }
async function previewFile(p) {
  prevPath = p;
  if (/\.(txt|log|json|md|html|js|css|py|sh)$/i.test(p)) {
    try {
      const r = await apiFetch('/api/file?path=' + encodeURIComponent(p));
      const full = await r.text(), cut = full.length > 12000;
      $('prev-t').textContent = p;
      $('prev-note').textContent = cut ? '(truncated to 12,000 chars)' : `${full.length} chars`;
      const ta = $('prev-b'); ta.value = cut ? full.slice(0, 12000) : full;
      const canEdit = p.startsWith('/tmp/') && !cut;
      ta.readOnly = !canEdit; $('prev-save').style.display = canEdit ? 'inline-block' : 'none';
      $('prev').style.display = 'flex';
    } catch (e) { if (e.message !== 'auth') WM.toast('Preview error: ' + e.message, 'err'); }
  } else { window.open('/api/file?path=' + encodeURIComponent(p), '_blank'); }
}
function dlPreview() { if (prevPath) window.open('/api/file?path=' + encodeURIComponent(prevPath), '_blank'); }
async function savePreview() {
  if (!prevPath.startsWith('/tmp/')) return;
  try {
    const r = await apiFetch('/api/upload?path=' + encodeURIComponent(prevPath), { method: 'POST', body: $('prev-b').value });
    if (r.ok) { WM.toast('Saved ' + prevPath, 'ok'); $('prev').style.display = 'none'; loadFiles(); }
    else WM.toast('Save failed: ' + r.status, 'err');
  } catch (e) { if (e.message !== 'auth') WM.toast('Save error: ' + e.message, 'err'); }
}
function uploadFileObj(file) {
  const target = '/tmp/' + file.name.replace(/[^a-zA-Z0-9._-]/g, '_');
  const xhr = new XMLHttpRequest(); xhr.timeout = 60000;
  xhr.open('POST', '/api/upload?path=' + encodeURIComponent(target));
  xhr.upload.onprogress = e => { if (e.lengthComputable) $('up-prog').textContent = Math.round(e.loaded / e.total * 100) + '%'; };
  xhr.onload = () => { $('up-prog').textContent = ''; if (xhr.status === 200) { WM.toast('Uploaded ' + target, 'ok'); if ($('fpath').value.startsWith('/tmp')) loadFiles(); } else WM.toast('Upload failed: ' + xhr.status, 'err'); };
  xhr.onerror = () => { $('up-prog').textContent = ''; WM.toast('Upload network error', 'err'); };
  xhr.ontimeout = () => { $('up-prog').textContent = ''; WM.toast('Upload timeout', 'err'); };
  xhr.send(file);
}

function toggleLogPause() { logPaused = !logPaused; $('log-pause').textContent = logPaused ? 'Resume' : 'Pause'; }
function toggleLogAuto() { logAuto = !logAuto; $('log-auto').textContent = logAuto ? 'Auto' : 'Manual'; }
function renderLogs() {
  const f = ($('lfilt').value || '').toLowerCase();
  const all = (hist.logRaw || '').split('\n').filter(l => l.length > 0);
  const lines = all.filter(l => !f || l.toLowerCase().includes(f));
  $('log-title').textContent = `Log Viewer (${hist.logSrc || 'none'}, ${hist.logRaw.length}B)`;
  $('log-cnt').textContent = `${lines.length}/${all.length}`;
  $('lout').innerHTML = lines.map(l => {
    const cls = /err|fail|panic|oops/i.test(l) ? 'log-err' : /warn/i.test(l) ? 'log-warn' : /e171/i.test(l) ? 'log-e171' : '';
    return cls ? `<span class="${cls}">${esc(l)}</span>` : esc(l);
  }).join('\n') || '(empty)';
  if (logAuto) $('lout').scrollTop = $('lout').scrollHeight;
}
function dlLogs() {
  const url = URL.createObjectURL(new Blob([hist.logRaw || ''], { type: 'text/plain' }));
  const a = document.createElement('a'); a.href = url; a.download = 'e171log.txt'; a.click();
  setTimeout(() => URL.revokeObjectURL(url), 1000);
}
async function loadMcpTools() {
  $('mcp-desc').textContent = 'Loading tools…';
  try {
    const j = await fetchJSON('/api/mcp', { method: 'POST', body: JSON.stringify({ jsonrpc: '2.0', id: 1, method: 'tools/list' }), tries: 2 });
    mcpTools = (j.result && j.result.tools) || [];
    const sel = $('mcp-sel'); sel.innerHTML = '';
    mcpTools.forEach((t, i) => { const o = document.createElement('option'); o.value = String(i); o.textContent = t.name; sel.appendChild(o); });
    onMcpSel();
  } catch (e) { $('mcp-desc').textContent = 'Error: ' + e.message; }
}
function onMcpSel() {
  const t = mcpTools[Number($('mcp-sel').value)];
  if (!t) { $('mcp-desc').textContent = 'No tools loaded'; return; }
  $('mcp-desc').textContent = `${t.description || t.name} ${t.inputSchema ? JSON.stringify(t.inputSchema.properties || {}) : ''}`;
}
async function callMcpTool() {
  const t = mcpTools[Number($('mcp-sel').value)]; if (!t) return;
  let args; try { args = JSON.parse($('mcp-args').value || '{}'); } catch (e) { $('mcp-out').textContent = 'Invalid JSON: ' + e.message; return; }
  const t0 = performance.now(); $('mcp-out').textContent = 'Calling ' + t.name + '…';
  try {
    const j = await fetchJSON('/api/mcp', { method: 'POST', body: JSON.stringify({ jsonrpc: '2.0', id: 2, method: 'tools/call', params: { name: t.name, arguments: args } }), tries: 1, timeout: 15000 });
    $('mcp-ms').textContent = `${Math.round(performance.now() - t0)} ms`;
    $('mcp-out').textContent = JSON.stringify(j, null, 2);
  } catch (e) { $('mcp-out').textContent = 'Error: ' + e.message; }
}
function checkAiWarn() {
  const u = ($('ai-url').value || '').trim();
  $('ai-warn').style.display = (location.protocol === 'https:' && u.startsWith('http://')) ? 'block' : 'none';
}
function saveAi() {
  try { localStorage.setItem('e171_ai', JSON.stringify({ url: $('ai-url').value, model: $('ai-model').value, key: $('ai-key').value })); WM.toast('AI settings saved locally', 'ok'); } catch {}
}
async function askAi() {
  const url = $('ai-url').value.trim(), model = $('ai-model').value.trim(), key = $('ai-key').value.trim(), q = $('ai-q').value.trim();
  if (!url || !q) { $('ai-out').textContent = 'Set endpoint URL and question first.'; return; }
  if (!confirm(`Send prompt directly from browser to ${url}?`)) return;
  $('ai-out').textContent = 'Calling endpoint…';
  try {
    const hdr = { 'Content-Type': 'application/json' }; if (key) hdr.Authorization = 'Bearer ' + key;
    const msgs = [{ role: 'user', content: q }];
    if ($('ai-mcp').checked) {
      if (!mcpTools.length) await loadMcpTools();
      msgs.unshift({ role: 'system', content: 'To run an E171 tool, reply ONLY JSON: {"mcp_tool":"<name>","arguments":{...}}. Available: ' + mcpTools.map(x => x.name).join(', ') });
    }
    const r = await fetch(url, { method: 'POST', headers: hdr, body: JSON.stringify({ model: model || 'default', messages: msgs }) });
    if (!r.ok) { $('ai-out').textContent = `HTTP ${r.status}: ${(await r.text()).slice(0, 300)}`; return; }
    const j = await r.json();
    const txt = (j.choices && j.choices[0] && j.choices[0].message && j.choices[0].message.content) || JSON.stringify(j).slice(0, 600);
    if ($('ai-mcp').checked && txt.trim().startsWith('{')) {
      try {
        const tc = JSON.parse(txt.trim());
        if (tc.mcp_tool && confirm(`Approve MCP call?\nTool: ${tc.mcp_tool}\nArgs: ${JSON.stringify(tc.arguments || {})}`)) {
          const mr = await fetchJSON('/api/mcp', { method: 'POST', body: JSON.stringify({ jsonrpc: '2.0', id: 9, method: 'tools/call', params: { name: tc.mcp_tool, arguments: tc.arguments || {} } }), tries: 1 });
          $('ai-out').textContent = JSON.stringify(mr.result || mr, null, 2); return;
        }
      } catch {}
    }
    $('ai-out').textContent = txt;
  } catch (e) { $('ai-out').textContent = 'Endpoint/CORS error: ' + e.message; }
}
async function loadApps() {
  const box = $('apps-list'); box.textContent = 'Loading…';
  try {
    const j = await fetchJSON('/api/apps', { tries: 3 });
    box.innerHTML = '';
    const rb = document.createElement('button'); rb.className = 'btn sm'; rb.textContent = '↻'; rb.onclick = loadApps;
    if (!j.apps || !j.apps.length) { const sp = document.createElement('span'); sp.className = 'mut'; sp.textContent = 'No apps in /mnt/apps/'; box.appendChild(sp); box.appendChild(rb); return; }
    j.apps.forEach((a, i) => {
      const b = document.createElement('button'); b.className = 'btn sm';
      b.textContent = (a.icon ? a.icon + ' ' : '') + (a.title || a.id);
      const openApp = () => {
        const href = `/apps/${encodeURIComponent(a.id)}/${a.entry}`;
        $('app-frame').src = href;
        $('app-desc').textContent = a.description || a.title || a.id;
        $('app-open').href = href; $('app-open').style.display = 'inline';
      };
      b.onclick = openApp; box.appendChild(b);
      if (i === 0 && (!$('app-frame').getAttribute('src') || $('app-frame').getAttribute('src') === 'about:blank')) openApp();
    });
    box.appendChild(rb);
  } catch (e) {
    if (e.status === 401) { showAuth(); box.textContent = 'Unlock PIN first'; }
    else { box.innerHTML = `<span class="mut">Error: ${esc(e.message)}</span> `; const rb = document.createElement('button'); rb.className = 'btn sm'; rb.textContent = 'Retry'; rb.onclick = loadApps; box.appendChild(rb); }
  }
}
function connectSSE() {
  if (typeof EventSource === 'undefined') return;
  if (sse) sse.close();
  sse = new EventSource('/api/events');
  sse.onopen = () => { sseOpen = true; $('sse-badge').textContent = 'SSE'; $('sse-badge').className = 'badge ok'; };
  sse.addEventListener('system.status', e => { try { renderStatus(JSON.parse(e.data)); } catch {} });
  sse.addEventListener('fs.changed', () => { if ($('fpath').value.startsWith('/tmp')) loadFiles(); });
  sse.onerror = () => { sseOpen = false; $('sse-badge').textContent = 'poll'; $('sse-badge').className = 'badge'; };
}
async function rebootModem() {
  if (!confirm('Reboot Huawei E171 back to stock modem mode (12d1:1436)?')) return;
  if (sse) { sse.close(); sse = null; sseOpen = false; }
  clearInterval(diagTimer); diagTimer = null;
  $('reboot-ov').style.display = 'flex';
  try { await apiFetch('/api/reboot', { method: 'POST' }); } catch {}
}
function startApp() {
  refreshDiag(); loadFiles(); loadApps(); loadMcpTools(); connectSSE();
  if (!diagTimer) diagTimer = setInterval(() => { if ($('auth').style.display !== 'flex') refreshDiag(); }, 5000);
}
(function boot() {
  const cap = E171Net.getCapInfo();
  $('cap-badge').textContent = cap.label;
  $('cap-badge').className = 'badge ' + (cap.isHttps ? 'ok' : 'warn');
  $('cap-badge').title = cap.hint;
  $('hostip').textContent = location.host || 'e171.local';
  try {
    const ai = JSON.parse(localStorage.getItem('e171_ai') || '{}');
    if (ai.url) $('ai-url').value = ai.url;
    if (ai.model) $('ai-model').value = ai.model;
    if (ai.key) $('ai-key').value = ai.key;
  } catch {}
  checkAiWarn();
  const dz = $('drop');
  dz.ondragover = e => { e.preventDefault(); dz.classList.add('over'); };
  dz.ondragleave = () => dz.classList.remove('over');
  dz.ondrop = e => { e.preventDefault(); dz.classList.remove('over'); if (e.dataTransfer.files[0]) uploadFileObj(e.dataTransfer.files[0]); };
  WM.init([
    { label: 'Open System Monitor', run: () => WM.show('status') },
    { label: 'Open Terminal', run: () => WM.show('term') },
    { label: 'Open File Commander', run: () => { WM.show('files'); loadFiles(); } },
    { label: 'Open DSP / FFT Lab', run: () => { WM.show('dsp'); runDsp(); } },
    { label: 'Open Runtimes Console', run: () => WM.show('rt') },
    { label: 'Open MCP Explorer', run: () => { WM.show('mcp'); loadMcpTools(); } },
    { label: 'Open Log Viewer', run: () => { WM.show('logs'); refreshDiag(); } },
    { label: 'Open AI Copilot', run: () => { WM.show('ai'); checkAiWarn(); } },
    { label: 'Open Model Hub (Local AI)', run: () => { WM.show('apps'); $('app-frame').src = '/apps/model-hub/index.html'; $('app-desc').textContent = 'Browser WebGPU/WASM models: Text, GLiNER, Vision, STT, TTS'; $('app-open').href = '/apps/model-hub/index.html'; $('app-open').style.display = 'inline'; } },
    { label: 'Open AI Chat (Full App)', run: () => { WM.show('apps'); $('app-frame').src = '/apps/ai-chat/index.html'; $('app-desc').textContent = 'Streaming Markdown AI Chat + 12-tool MCP'; $('app-open').href = '/apps/ai-chat/index.html'; $('app-open').style.display = 'inline'; } },
    { label: 'Open File Commander (Full App)', run: () => { WM.show('apps'); $('app-frame').src = '/apps/file-commander/index.html'; $('app-desc').textContent = 'Explorer-style File Manager + /tmp Editor'; $('app-open').href = '/apps/file-commander/index.html'; $('app-open').style.display = 'inline'; } },
    { label: 'Open Terminal (Full App)', run: () => { WM.show('apps'); $('app-frame').src = '/apps/terminal/index.html'; $('app-desc').textContent = 'Multi-tab Terminal + Ghost + Ctrl+R + :mcp'; $('app-open').href = '/apps/terminal/index.html'; $('app-open').style.display = 'inline'; } },
    { label: 'Open SD Apps', run: () => { WM.show('apps'); loadApps(); } },
    { label: 'Reset Window Layout', run: () => WM.resetLayout() },
    { label: 'Lock Console', run: logout }
  ]);
  setInterval(() => { $('clock').textContent = new Date().toLocaleTimeString(); }, 1000);
  fetch('/api/auth/state').then(r => r.json()).then(a => { if (a.authed) startApp(); else showAuth(); })
    .catch(e => { showAuth(); $('aerr').textContent = 'Device unreachable: ' + e.message; });
})();
