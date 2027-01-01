// Lightweight offline window manager, taskbar, Ctrl+K palette, toasts (#43).
(function (root) {
  const LS_KEY = 'e171_wm_v4';
  let z = 10, defaults = {}, actions = [], palIdx = 0, activeId = '', lastFocus = null;

  function toast(msg, kind = 'info', ms = 3200) {
    const c = document.getElementById('toasts');
    if (!c) return;
    const el = document.createElement('div');
    el.className = 'toast ' + kind;
    el.textContent = msg;
    c.appendChild(el);
    setTimeout(() => { el.remove(); }, ms);
  }

  function saveLayout() {
    const out = {};
    document.querySelectorAll('.win[data-win]').forEach(w => {
      out[w.dataset.win] = {
        left: w.style.left, top: w.style.top, width: w.style.width, height: w.style.height,
        hidden: w.style.display === 'none', min: w.dataset.min === '1', max: w.classList.contains('max')
      };
    });
    try { localStorage.setItem(LS_KEY, JSON.stringify(out)); } catch {}
    renderTaskbar();
  }

  function renderTaskbar() {
    const tb = document.getElementById('taskbar');
    if (!tb) return;
    tb.innerHTML = '';
    document.querySelectorAll('.win[data-win]').forEach(w => {
      if (w.style.display === 'none' && w.dataset.min !== '1') return;
      const b = document.createElement('button');
      b.textContent = w.dataset.title || w.dataset.win;
      if (w.dataset.min === '1') b.classList.add('min');
      if (w.dataset.win === activeId && w.dataset.min !== '1' && w.style.display !== 'none') b.classList.add('act');
      b.onclick = () => {
        if (w.dataset.min === '1' || w.style.display === 'none') showWin(w.dataset.win);
        else focusWin(w);
      };
      tb.appendChild(b);
    });
    const sp = document.createElement('span');
    sp.style.marginLeft = 'auto';
    sp.innerHTML = '<span class="mut"><kbd>Ctrl&nbsp;K</kbd> Palette</span> ';
    const rb = document.createElement('button');
    rb.textContent = 'Reset layout';
    rb.setAttribute('aria-label', 'Reset window layout');
    rb.onclick = resetLayout;
    tb.appendChild(sp);
    tb.appendChild(rb);
  }

  function focusWin(w) {
    w.style.zIndex = ++z;
    activeId = w.dataset.win || '';
    renderTaskbar();
  }
  function clampBox(w) {
    const desk = document.getElementById('desk');
    if (!desk || w.classList.contains('max')) return;
    const dw = desk.clientWidth || 960, dh = desk.clientHeight || 680;
    const ww = Math.min(Math.max(240, w.offsetWidth), dw);
    const hh = Math.min(Math.max(140, w.offsetHeight), dh);
    const lx = Math.max(0, Math.min(w.offsetLeft, Math.max(0, dw - ww)));
    const ty = Math.max(0, Math.min(w.offsetTop, Math.max(0, dh - hh)));
    w.style.width = ww + 'px'; w.style.height = hh + 'px';
    w.style.left = lx + 'px'; w.style.top = ty + 'px';
  }
  function showWin(id) {
    const w = document.getElementById('w-' + id);
    if (!w) return;
    w.style.display = 'flex'; w.dataset.min = '0'; focusWin(w); saveLayout();
  }
  function hideWin(id) {
    const w = document.getElementById('w-' + id);
    if (!w) return;
    w.style.display = 'none'; w.dataset.min = '0'; saveLayout();
  }
  function minWin(id) {
    const w = document.getElementById('w-' + id);
    if (!w) return;
    w.style.display = 'none'; w.dataset.min = '1'; saveLayout();
  }
  function maxWin(id) {
    const w = document.getElementById('w-' + id);
    if (!w) return;
    w.classList.toggle('max'); focusWin(w); saveLayout();
  }
  function resetLayout() {
    try { localStorage.removeItem(LS_KEY); } catch {}
    Object.keys(defaults).forEach(id => {
      const w = document.getElementById('w-' + id);
      const d = defaults[id];
      if (!w || !d) return;
      w.classList.remove('max'); w.dataset.min = '0';
      Object.assign(w.style, { left: d.left, top: d.top, width: d.width, height: d.height, display: d.display });
    });
    renderTaskbar();
    toast('Layout reset', 'ok');
  }

  function filterPal() {
    const q = (document.getElementById('pal-in').value || '').toLowerCase();
    const ul = document.getElementById('pal-list');
    const items = actions.filter(a => a.label.toLowerCase().includes(q));
    palIdx = Math.min(palIdx, Math.max(0, items.length - 1));
    ul.innerHTML = '';
    items.forEach((a, i) => {
      const li = document.createElement('li');
      const btn = document.createElement('button');
      btn.type = 'button';
      btn.setAttribute('role', 'option');
      btn.setAttribute('aria-selected', i === palIdx ? 'true' : 'false');
      btn.textContent = a.label;
      if (i === palIdx) btn.className = 'sel';
      btn.onclick = () => { closePalette(); a.run(); };
      li.appendChild(btn);
      ul.appendChild(li);
    });
    ul._items = items;
  }
  function openPalette() {
    lastFocus = document.activeElement;
    const m = document.getElementById('palette'), inp = document.getElementById('pal-in');
    m.style.display = 'flex'; inp.value = ''; palIdx = 0; filterPal(); inp.focus();
  }
  function closePalette() {
    const m = document.getElementById('palette');
    if (m.style.display === 'none') return;
    m.style.display = 'none';
    if (lastFocus && lastFocus.focus) { try { lastFocus.focus(); } catch {} lastFocus = null; }
  }
  function palKey(e) {
    const ul = document.getElementById('pal-list'), items = ul._items || [];
    if (e.key === 'Escape') { closePalette(); return; }
    if (e.key === 'ArrowDown') { e.preventDefault(); palIdx = Math.min(items.length - 1, palIdx + 1); filterPal(); }
    else if (e.key === 'ArrowUp') { e.preventDefault(); palIdx = Math.max(0, palIdx - 1); filterPal(); }
    else if (e.key === 'Enter' && items[palIdx]) { closePalette(); items[palIdx].run(); }
  }

  function init(palActions) {
    actions = palActions || [];
    let saved = {};
    try { saved = JSON.parse(localStorage.getItem(LS_KEY) || '{}'); } catch {}
    document.querySelectorAll('.win[data-win]').forEach(w => {
      const id = w.dataset.win;
      defaults[id] = { left: w.style.left, top: w.style.top, width: w.style.width, height: w.style.height, display: w.style.display || 'flex' };
      const s = saved[id];
      if (s) {
        if (s.left) w.style.left = s.left;
        if (s.top) w.style.top = s.top;
        if (s.width) w.style.width = s.width;
        if (s.height) w.style.height = s.height;
        if (s.max) w.classList.add('max');
        w.dataset.min = s.min ? '1' : '0';
        w.style.display = (s.hidden || s.min) ? 'none' : 'flex';
      }
      w.addEventListener('mousedown', () => focusWin(w));
      const h = w.querySelector('.wh');
      if (h) h.onmousedown = e => {
        if (e.target.tagName === 'BUTTON' || w.classList.contains('max')) return;
        e.preventDefault();
        document.body.classList.add('dragging');
        const ox = e.clientX - w.offsetLeft, oy = e.clientY - w.offsetTop;
        const mv = ev => {
          const desk = document.getElementById('desk');
          const dw = desk ? desk.clientWidth : 960, dh = desk ? desk.clientHeight : 680;
          const mx = Math.max(0, dw - w.offsetWidth), my = Math.max(0, dh - w.offsetHeight);
          w.style.left = Math.max(0, Math.min(ev.clientX - ox, mx)) + 'px';
          w.style.top = Math.max(0, Math.min(ev.clientY - oy, my)) + 'px';
        };
        const up = () => {
          document.body.classList.remove('dragging');
          document.removeEventListener('mousemove', mv); document.removeEventListener('mouseup', up); saveLayout();
        };
        document.addEventListener('mousemove', mv); document.addEventListener('mouseup', up);
      };
      const rz = document.createElement('div');
      rz.className = 'rz';
      rz.setAttribute('aria-hidden', 'true');
      rz.onmousedown = e => {
        if (w.classList.contains('max')) return;
        e.stopPropagation(); e.preventDefault();
        document.body.classList.add('dragging');
        const sx = e.clientX, sy = e.clientY, sw = w.offsetWidth, sh = w.offsetHeight;
        const mv = ev => {
          const desk = document.getElementById('desk');
          const maxW = desk ? Math.max(240, desk.clientWidth - w.offsetLeft) : 1200;
          const maxH = desk ? Math.max(140, desk.clientHeight - w.offsetTop) : 900;
          w.style.width = Math.max(240, Math.min(sw + ev.clientX - sx, maxW)) + 'px';
          w.style.height = Math.max(140, Math.min(sh + ev.clientY - sy, maxH)) + 'px';
        };
        const up = () => {
          document.body.classList.remove('dragging');
          document.removeEventListener('mousemove', mv); document.removeEventListener('mouseup', up); saveLayout();
        };
        document.addEventListener('mousemove', mv); document.addEventListener('mouseup', up);
      };
      w.appendChild(rz);
      if (w.style.display !== 'none') clampBox(w);
    });
    document.addEventListener('keydown', e => {
      const auth = document.getElementById('auth');
      if (e.key === 'Escape') {
        const pv = document.getElementById('prev');
        if (pv && pv.style.display === 'flex') pv.style.display = 'none';
        closePalette();
        return;
      }
      if (auth && auth.style.display === 'flex') return;
      if ((e.ctrlKey || e.metaKey) && (e.key.toLowerCase() === 'k' || e.code === 'Space')) {
        e.preventDefault(); openPalette();
      }
    });
    window.addEventListener('resize', () => {
      document.querySelectorAll('.win[data-win]').forEach(w => { if (w.style.display !== 'none') clampBox(w); });
    });
    document.getElementById('palette').addEventListener('click', e => { if (e.target.id === 'palette') closePalette(); });
    renderTaskbar();
  }

  root.E171WM = { init, show: showWin, hide: hideWin, min: minWin, max: maxWin, resetLayout, toast, openPalette, closePalette, filterPal, palKey };
})(typeof globalThis !== 'undefined' ? globalThis : this);
