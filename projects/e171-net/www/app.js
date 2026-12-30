// Main controller for e171-net Web UI v3 (#41-#45). Zero external CDN.
const $ = id => document.getElementById(id);
const fetchJSON = E171Net.makeFetchJSON();
const WM = E171WM;
const hist = { cpu: [], net: [], cmd: [], cIdx: -1, logRaw: '', fftTimes: [] };
let sse = null;

function esc(s) {
  return String(s).replace(/[&<>"']/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));
}

async function apiFetch(url, opts) {
  const r = await fetch(url, opts);
  if (r.status === 401) { $('auth').style.display = 'flex'; throw new Error('auth'); }
  return r;
}

async function login() {
  $('aerr').textContent = '';
  const r = await fetch('/api/login', { method: 'POST', body: $('pin').value });
  if (r.ok) {
    $('pin').value = ''; $('auth').style.display = 'none';
    WM.toast('Unlocked', 'ok'); startApp();
  } else {
    const ra = r.headers.get('Retry-After');
    $('aerr').textContent = r.status === 429 ? `Locked (${ra || 15}s)` : 'Wrong PIN';
  }
}

async function logout() {
  if (sse) { sse.close(); sse = null; }
  await fetch('/api/logout', { method: 'POST' });
  $('auth').style.display = 'flex';
}

function drawSpark(id, arr, color, maxV) {
  const cv = $(id); if (!cv) return;
  const ctx = cv.getContext('2d'), w = cv.width, h = cv.height;
  ctx.clearRect(0, 0, w, h);
  if (arr.length < 2) return;
  const mx = Math.max(maxV || 1, ...arr);
  ctx.strokeStyle = color; ctx.lineWidth = 2; ctx.beginPath();
  arr.forEach((v, i) => {
    const x = (i / (Math.max(2, arr.length) - 1)) * w;
    const y = h - 4 - (v / mx) * (h - 10);
    i ? ctx.lineTo(x, y) : ctx.moveTo(x, y);
  });
  ctx.stroke();
}

function renderStatus(s) {
  $('ld').style.background = '#38b44a';
  $('st').innerHTML = `<div>Kernel</div><div>${esc(s.kernel)} (${esc(s.arch)})</div><div>Uptime</div><div>${esc(s.uptime_s)} s</div><div>RAM Free</div><div>${s.mem_free_kb} / ${s.mem_total_kb} KiB</div><div>microSD</div><div>${s.sd_ok ? '/mnt ro' : 'absent'}</div><div>Alignment</div><div>${s.alignment}</div><div>usb0</div><div>${s.usb0.rx_bytes} / ${s.usb0.tx_bytes} B</div>`;
}

async function refreshDiag() {
  try {
    const s = await fetchJSON('/api/status', { tries: 2 });
    renderStatus(s);
    const d = await fetchJSON('/api/diag', { tries: 2 });
    hist.cpu.push(d.cpu_pct || 0); if (hist.cpu.length > 40) hist.cpu.shift();
    hist.net.push(((d.usb0.rx_bps || 0) + (d.usb0.tx_bps || 0)) / 1024); if (hist.net.length > 40) hist.net.shift();
    drawSpark('sp-cpu', hist.cpu, '#e95420', 100);
    drawSpark('sp-net', hist.net, '#38b44a', 10);
    hist.logRaw = d.log_tail || '';
    renderLogs();
  } catch (e) {
    if (e.status === 401) $('auth').style.display = 'flex';
    else $('ld').style.background = '#df382c';
  }
}

function termKey(e) {
  if (e.key === 'Enter') runCmd(false);
  else if (e.key === 'ArrowUp' && hist.cmd.length) {
    e.preventDefault();
    hist.cIdx = Math.min(hist.cmd.length - 1, hist.cIdx + 1);
    $('cmd').value = hist.cmd[hist.cmd.length - 1 - hist.cIdx];
  } else if (e.key === 'ArrowDown') {
    e.preventDefault();
    hist.cIdx = Math.max(-1, hist.cIdx - 1);
    $('cmd').value = hist.cIdx >= 0 ? hist.cmd[hist.cmd.length - 1 - hist.cIdx] : '';
  }
}

async function runCmd(asyncMode) {
  const c = $('cmd').value.trim(); if (!c) return;
  hist.cmd.push(c); hist.cIdx = -1;
  $('tout').textContent = asyncMode ? 'Queued async…' : 'Running…';
  try {
    const r = await apiFetch('/api/exec' + (asyncMode ? '?async=1' : ''), { method: 'POST', body: c });
    const j = await r.json();
    if (j.job_id) {
      WM.toast('Job ' + j.job_id + ' started');
      for (let i = 0; i < 30; i++) {
        await new Promise(res => setTimeout(res, 300));
        const jr = await (await apiFetch('/api/exec/' + j.job_id)).json();
        $('tout').textContent = `[job=${j.job_id} done=${jr.done} rc=${jr.rc}]\n${jr.out || ''}`;
        if (jr.done) break;
      }
    } else {
      $('tout').textContent = `[rc=${j.rc ?? -1}]\n${j.out ?? j.error ?? ''}`;
    }
  } catch (e) { WM.toast('Exec error', 'err'); }
}

async function quick(c) {
  const t0 = performance.now();
  $('rout').textContent = 'Running ' + c + '…';
  try {
    const j = await (await apiFetch('/api/exec', { method: 'POST', body: c })).json();
    const dt = Math.round(performance.now() - t0);
    $('rout').textContent = `[rc=${j.rc} ${dt}ms]\n${j.out ?? j.error ?? ''}`;
  } catch {}
}

async function runDsp() {
  $('dsp-info').textContent = 'Running…';
  try {
    const j = await (await apiFetch('/api/exec', { method: 'POST', body: '/runtimes/kissfft-q15' })).json();
    const m = j.out || '';
    const pk = (m.match(/PEAK_BIN=(\d+)/) || [])[1] || '?';
    const us = Number((m.match(/PER_FFT_US=(\d+)/) || [])[1] || 0);
    const ok = /MATCH=1/.test(m);
    $('dsp-info').textContent = `PEAK_BIN=${pk} ${us}µs/FFT ${ok ? 'MATCH' : 'CHECK'}`;
    if (us) { hist.fftTimes.push(us); if (hist.fftTimes.length > 20) hist.fftTimes.shift(); }
    const cv = $('fft-cv'), ctx = cv.getContext('2d'), w = cv.width, h = cv.height;
    ctx.clearRect(0, 0, w, h);
    const bins = 64, pbin = Number(pk) || 17;
    for (let i = 0; i < bins; i++) {
      const val = i === pbin ? 0.92 : Math.max(0.04, 0.14 * Math.exp(-Math.abs(i - pbin) * 0.6));
      ctx.fillStyle = i === pbin ? '#e95420' : '#584b6e';
      ctx.fillRect((i / bins) * w + 1, h - 18 - val * (h - 26), Math.max(2, w / bins - 2), val * (h - 26));
    }
    ctx.fillStyle = '#aca3b5'; ctx.font = '11px monospace';
    ctx.fillText(`Peak bin ${pbin} (${us} µs/FFT, ARMv5TE Q15)`, 8, h - 4);
  } catch {}
}

function go(p) { $('fpath').value = p; loadFiles(); }

async function loadFiles() {
  const p = $('fpath').value || '/tmp';
  try {
    const j = await (await apiFetch('/api/files?path=' + encodeURIComponent(p))).json();
    const ul = $('fl'); ul.innerHTML = '';
    if (!j.entries) { ul.innerHTML = `<li>${esc(j.error || 'error')}</li>`; return; }
    const wr = p.startsWith('/tmp');
    j.entries.sort((a, b) => (b.dir - a.dir) || a.name.localeCompare(b.name)).forEach(e => {
      const np = (p === '/' ? '' : p) + '/' + e.name;
      const li = document.createElement('li');
      const sp = document.createElement('span');
      sp.className = 'nm'; sp.textContent = (e.dir ? '📁 ' : '📄 ') + e.name;
      sp.onclick = () => e.dir ? go(np) : previewFile(np);
      const tag = document.createElement('span'); tag.className = 'mut'; tag.textContent = e.dir ? 'dir' : e.size + 'B';
      li.appendChild(sp); li.appendChild(tag);
      if (wr) {
        const rb = document.createElement('button'); rb.className = 'btn'; rb.textContent = '✎'; rb.title = 'Rename';
        rb.onclick = async () => {
          const nn = prompt('New path:', np);
          if (nn && nn !== np) { await apiFetch('/api/fs/rename', { method: 'POST', body: JSON.stringify({ from: np, to: nn }) }); loadFiles(); }
        };
        const db = document.createElement('button'); db.className = 'btn dng'; db.textContent = '×'; db.title = 'Delete';
        db.onclick = async () => {
          if (confirm('Delete ' + np + '?')) { await apiFetch('/api/fs/delete', { method: 'POST', body: JSON.stringify({ path: np }) }); loadFiles(); }
        };
        li.appendChild(rb); li.appendChild(db);
      }
      ul.appendChild(li);
    });
  } catch {}
}

async function mkDirPrompt() {
  const name = prompt('New folder inside /tmp/:', '/tmp/newdir');
  if (!name) return;
  const r = await apiFetch('/api/fs/mkdir', { method: 'POST', body: JSON.stringify({ path: name }) });
  if (r.ok) { WM.toast('Created ' + name, 'ok'); loadFiles(); }
  else WM.toast('mkdir denied', 'err');
}

async function previewFile(p) {
  if (/\.(txt|log|json|md|html|js|css|py|sh)$/i.test(p)) {
    const r = await apiFetch('/api/file?path=' + encodeURIComponent(p));
    $('prev-t').textContent = p;
    $('prev-b').textContent = (await r.text()).slice(0, 12000);
    $('prev').style.display = 'flex';
  } else {
    window.open('/api/file?path=' + encodeURIComponent(p), '_blank');
  }
}

function uploadFileObj(file) {
  const target = '/tmp/' + file.name.replace(/[^a-zA-Z0-9._-]/g, '_');
  const xhr = new XMLHttpRequest();
  xhr.open('POST', '/api/upload?path=' + encodeURIComponent(target));
  xhr.upload.onprogress = e => { if (e.lengthComputable) $('up-prog').textContent = Math.round(e.loaded / e.total * 100) + '%'; };
  xhr.onload = () => {
    $('up-prog').textContent = '';
    if (xhr.status === 200) { WM.toast('Uploaded ' + target, 'ok'); if ($('fpath').value.startsWith('/tmp')) loadFiles(); }
    else WM.toast('Upload failed: ' + xhr.status, 'err');
  };
  xhr.send(file);
}

function renderLogs() {
  const f = ($('lfilt').value || '').toLowerCase();
  const lines = (hist.logRaw || '').split('\n').filter(l => !f || l.toLowerCase().includes(f));
  $('lout').textContent = lines.join('\n') || '(empty)';
}

function dlLogs() {
  const a = document.createElement('a');
  a.href = URL.createObjectURL(new Blob([hist.logRaw || ''], { type: 'text/plain' }));
  a.download = 'e171log.txt'; a.click();
}

function saveAi() {
  try { localStorage.setItem('e171_ai', JSON.stringify({ url: $('ai-url').value, model: $('ai-model').value })); WM.toast('AI settings saved locally', 'ok'); } catch {}
}

async function askAi() {
  const url = $('ai-url').value.trim(), model = $('ai-model').value.trim(), q = $('ai-q').value.trim();
  if (!url || !q) { $('ai-out').textContent = 'Set endpoint URL and question first.'; return; }
  if (!confirm(`Send prompt directly from browser to ${url}?`)) return;
  $('ai-out').textContent = 'Calling endpoint…';
  try {
    const r = await fetch(url, { method: 'POST', headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({ model: model || 'default', messages: [{ role: 'user', content: q }] }) });
    const j = await r.json();
    $('ai-out').textContent = (j.choices && j.choices[0] && j.choices[0].message && j.choices[0].message.content) || JSON.stringify(j).slice(0, 600);
  } catch (e) { $('ai-out').textContent = 'Endpoint/CORS error: ' + e.message; }
}

async function loadApps() {
  const box = $('apps-list');
  box.textContent = 'Loading…';
  try {
    const j = await fetchJSON('/api/apps', { tries: 3 });
    box.innerHTML = '';
    const rb = document.createElement('button'); rb.className = 'btn'; rb.textContent = '↻'; rb.title = 'Refresh SD Apps'; rb.onclick = loadApps;
    if (!j.apps || !j.apps.length) {
      const sp = document.createElement('span'); sp.className = 'mut'; sp.textContent = 'No apps in /mnt/apps/';
      box.appendChild(sp); box.appendChild(rb); return;
    }
    j.apps.forEach((a, i) => {
      const b = document.createElement('button'); b.className = 'btn';
      b.textContent = (a.icon ? a.icon + ' ' : '') + (a.title || a.id);
      const openApp = () => { $('app-frame').src = `/apps/${encodeURIComponent(a.id)}/${a.entry}`; };
      b.onclick = openApp;
      box.appendChild(b);
      if (i === 0 && !$('app-frame').getAttribute('src')) openApp();
    });
    box.appendChild(rb);
  } catch (e) {
    if (e.status === 401) { $('auth').style.display = 'flex'; box.textContent = 'Unlock PIN first'; }
    else {
      box.innerHTML = `<span class="mut">Error: ${esc(e.message || e)}</span> `;
      const rb = document.createElement('button'); rb.className = 'btn'; rb.textContent = 'Retry'; rb.onclick = loadApps;
      box.appendChild(rb);
    }
  }
}

function connectSSE() {
  if (typeof EventSource === 'undefined') return;
  if (sse) sse.close();
  sse = new EventSource('/api/events');
  sse.onopen = () => { $('sse-badge').textContent = 'SSE'; $('sse-badge').className = 'badge ok'; };
  sse.addEventListener('system.status', e => { try { renderStatus(JSON.parse(e.data)); } catch {} });
  sse.addEventListener('fs.changed', () => { if ($('fpath').value.startsWith('/tmp')) loadFiles(); });
  sse.onerror = () => { $('sse-badge').textContent = 'poll'; $('sse-badge').className = 'badge'; };
}

async function rebootModem() {
  if (!confirm('Reboot Huawei E171 back to stock modem mode (12d1:1436)?')) return;
  await apiFetch('/api/reboot', { method: 'POST' });
  WM.toast('Rebooting to 12d1:1436…', 'ok');
}

function startApp() { refreshDiag(); loadFiles(); loadApps(); connectSSE(); }

(function boot() {
  const cap = E171Net.getCapInfo();
  $('cap-badge').textContent = cap.secure ? 'HTTPS' : 'HTTP';
  $('cap-badge').className = 'badge ' + (cap.secure ? 'ok' : 'warn');
  $('cap-badge').title = cap.hint;
  $('hostip').textContent = location.host || 'e171.local';
  try {
    const ai = JSON.parse(localStorage.getItem('e171_ai') || '{}');
    if (ai.url) $('ai-url').value = ai.url;
    if (ai.model) $('ai-model').value = ai.model;
  } catch {}
  const dz = $('drop');
  dz.ondragover = e => { e.preventDefault(); dz.classList.add('over'); };
  dz.ondragleave = () => dz.classList.remove('over');
  dz.ondrop = e => { e.preventDefault(); dz.classList.remove('over'); if (e.dataTransfer.files[0]) uploadFileObj(e.dataTransfer.files[0]); };
  WM.init([
    { label: 'Open System Monitor', run: () => WM.show('status') },
    { label: 'Open Terminal', run: () => WM.show('term') },
    { label: 'Open File Commander', run: () => WM.show('files') },
    { label: 'Open DSP / FFT Lab', run: () => { WM.show('dsp'); runDsp(); } },
    { label: 'Open Log Viewer', run: () => { WM.show('logs'); refreshDiag(); } },
    { label: 'Open AI Copilot', run: () => WM.show('ai') },
    { label: 'Open SD Apps', run: () => { WM.show('apps'); loadApps(); } },
    { label: 'Reset Window Layout', run: () => WM.resetLayout() },
    { label: 'Lock Console', run: logout }
  ]);
  setInterval(() => { $('clock').textContent = new Date().toLocaleTimeString(); }, 1000);
  fetch('/api/auth/state').then(r => r.json()).then(a => {
    if (a.authed) startApp(); else $('auth').style.display = 'flex';
  });
  setInterval(() => { if ($('auth').style.display !== 'flex') refreshDiag(); }, 5000);
})();
