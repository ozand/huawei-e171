(() => {
  const UI = window.E171_UI;
  const D = window.E171_DATA;
  const REPO = "https://github.com/ozand/huawei-e171";

  const params = new URLSearchParams(location.search);
  const stored = (() => { try { return localStorage.getItem("e171_lang"); } catch { return null; } })();
  let lang = params.get("lang") || (stored === "en" || stored === "ru" ? stored : "ru");
  let mode = "linux";
  let filter = "all";
  let activeRam = "linux";

  const $ = (s) => document.querySelector(s);
  const t = (k) => (UI[lang] && UI[lang][k]) || k;

  function renderSchematic() {
    const isL = mode === "linux";
    const cAct = isL ? "#28d18a" : "#f0a500";
    const cOff = "rgba(151,163,156,0.28)";
    const bAct = isL ? "rgba(40,209,138,0.12)" : "rgba(240,165,0,0.12)";
    const box = (x, y, w, h, title, sub, active, stroke) => {
      const sc = active ? stroke : cOff;
      const fc = active ? (stroke === "#f0a500" ? "rgba(240,165,0,0.1)" : "rgba(40,209,138,0.1)") : "rgba(255,255,255,0.02)";
      const tc = active ? "#eceae2" : "#66736c";
      return `<rect x="${x}" y="${y}" width="${w}" height="${h}" rx="7" fill="${fc}" stroke="${sc}" stroke-width="${active ? 1.6 : 1}"/>` +
        `<text x="${x + w/2}" y="${y + 23}" text-anchor="middle" fill="${tc}" font-family="JetBrains Mono,monospace" font-size="11.5" font-weight="600">${title}</text>` +
        `<text x="${x + w/2}" y="${y + 40}" text-anchor="middle" fill="${active ? "#97a39c" : "#515b55"}" font-family="IBM Plex Sans,sans-serif" font-size="10">${sub}</text>`;
    };
    const hostSub = isL ? "CDC ACM /dev/ttyACM*" : "AT + DIAG /dev/ttyUSB*";
    const usbSub = isL ? "0525:a4a7 · HSUSB0" : "12d1:1436 · Stock";
    const socSub = isL ? "Linux 6.1.119 · ARMv5TE" : "0:AMSS 11.126.85.01";
    const sdSub = isL ? "BusyBox 1.36.1 (ro)" : (lang === "ru" ? "Обычно простой" : "Idle / host card");
    const nandSub = isL ? (lang === "ru" ? "Не тронута (RO ID)" : "Untouched (RO ID)") : "0:AMSS + EFS2/NV";
    const rfSub = isL ? (lang === "ru" ? "Только RO/пробы" : "RO / probe only") : "WCDMA / GSM / HSDPA";
    const dspSub = isL ? (lang === "ru" ? "Прошивки в 05_AMSS" : "Cataloged offline") : "Active baseband";
    $("#schematic-box").innerHTML = `
      <svg viewBox="0 0 600 260" role="img" aria-label="MSM6290 dual-mode block diagram">
        <g stroke="${cAct}" stroke-width="1.5" fill="none" stroke-dasharray="${isL ? '0' : '4 3'}" opacity="0.75">
          <path d="M135 55 H195"/><path d="M335 55 H395"/>
          <path d="M265 82 V112"/><path d="M492 82 V139 H400"/>
          <path d="M152 139 H180"/>
        </g>
        <g stroke="${isL ? '#28d18a' : cOff}" stroke-width="1.4" fill="none">
          <path d="M230 166 V183 H108 V198"/>
        </g>
        <g stroke="${!isL ? '#f0a500' : cOff}" stroke-width="1.4" fill="none">
          <path d="M300 166 V198"/><path d="M355 166 V183 H497 V198"/>
        </g>
        ${box(10, 28, 125, 54, "HOST / PC", hostSub, true, cAct)}
        ${box(195, 28, 140, 54, "HSUSB0 ULPI", usbSub, true, cAct)}
        ${box(395, 28, 195, 54, "SDRAM · 32 MiB", isL ? "~22 MiB free · Linux" : "0:AMSS runtime", true, cAct)}
        ${box(180, 112, 220, 54, "MSM6290 · ARM926EJ-S", socSub, true, cAct)}
        ${box(25, 198, 165, 50, "microSD ext3", sdSub, isL, "#28d18a")}
        ${box(215, 198, 170, 50, "NAND · 128 MiB", nandSub, !isL, "#f0a500")}
        ${box(410, 198, 175, 50, "RTR6285 + MDSP", isL ? dspSub : rfSub, !isL, "#f0a500")}
        <rect x="10" y="118" width="142" height="42" rx="6" fill="${bAct}" stroke="${cAct}" stroke-opacity="0.4"/>
        <text x="81" y="136" text-anchor="middle" fill="${cAct}" font-family="JetBrains Mono,monospace" font-size="10" font-weight="600">DMSS 12d1:1001</text>
        <text x="81" y="150" text-anchor="middle" fill="#97a39c" font-family="IBM Plex Sans,sans-serif" font-size="9.5">${lang === "ru" ? "Точка входа / отката" : "Upload / recovery"}</text>
      </svg>`;
  }

  function renderModeDetail() {
    const m = D.modes[mode];
    $("#mode-badge").textContent = m.badge;
    $("#mode-detail").innerHTML = `<h3>${m.title[lang]}</h3><p>${m.desc[lang]}</p>` +
      `<ul class="detail-list">${m.items.map(i => `<li><span class="detail-dot ${i.dot}"></span><span>${i[lang]}</span></li>`).join("")}</ul>`;
    document.querySelectorAll(".mode-tab").forEach(b => {
      const on = b.dataset.mode === mode;
      b.classList.toggle("active", on);
      b.setAttribute("aria-selected", String(on));
    });
  }

  function renderRam() {
    $("#ram-bar").innerHTML = D.ram.map(r =>
      `<button type="button" class="ram-seg ${r.id === activeRam ? "active" : ""}" data-id="${r.id}" style="width:${r.w}%;background:${r.color}" title="${r.range}">${r.short}</button>`
    ).join("");
    const cur = D.ram.find(r => r.id === activeRam) || D.ram[1];
    $("#ram-info").innerHTML = `<strong>${cur.range}</strong><span class="mono">${cur.size}</span><span class="muted">${cur[lang]}</span>`;
    $("#ram-bar").querySelectorAll(".ram-seg").forEach(b => {
      b.onclick = () => { activeRam = b.dataset.id; renderRam(); };
    });
  }

  function renderProjects() {
    const cats = [
      ["all", t("filter_all")],
      ["linux", t("filter_linux")],
      ["stock", t("filter_stock")],
      ["sidecar", t("filter_sidecar")],
    ];
    $("#filter-bar").innerHTML = cats.map(([id, lbl]) =>
      `<button type="button" class="filter-btn ${filter === id ? "active" : ""}" data-cat="${id}" role="tab" aria-selected="${filter === id}">${lbl}</button>`
    ).join("");
    $("#filter-bar").querySelectorAll(".filter-btn").forEach(b => {
      b.onclick = () => { filter = b.dataset.cat; renderProjects(); };
    });
    const list = filter === "all" ? D.projects : D.projects.filter(p => p.cat === filter);
    $("#proj-grid").innerHTML = list.map(p => `
      <article class="card">
        <div class="card-top">
          <span class="tag ${p.tag}">${p.status[lang]}</span>
          <span class="mono muted" style="font-size:11px">${p.issue}</span>
        </div>
        <h3>${p.name}</h3>
        <p>${p[lang]}</p>
        <div class="card-foot">
          <span>${p.path}</span>
          <a href="${REPO}/tree/main/${p.path}" target="_blank" rel="noopener">${lang === "ru" ? "Открыть ↗" : "Open ↗"}</a>
        </div>
      </article>`).join("");
  }

  function renderAll() {
    document.documentElement.lang = lang;
    document.title = t("page_title");
    document.querySelectorAll("[data-i18n]").forEach(el => {
      const k = el.dataset.i18n;
      if (UI[lang][k] !== undefined) el.innerHTML = UI[lang][k];
    });
    document.querySelectorAll(".lang-btn").forEach(b => {
      b.setAttribute("aria-pressed", String(b.dataset.lang === lang));
    });
    $("#spec-grid").innerHTML = D.specs.map(s =>
      `<div class="spec-cell"><div class="spec-k">${s.k}</div><div class="spec-v">${s.v}</div><div class="spec-note">${s.note[lang]}</div></div>`
    ).join("");
    $("#pillar-grid").innerHTML = D.pillars.map(p =>
      `<article class="pillar"><span class="pillar-idx">${p.idx}</span><h3>${p.title[lang]}</h3><p>${p.body[lang]}</p></article>`
    ).join("");
    renderSchematic();
    renderModeDetail();
    renderRam();
    $("#bench-grid").innerHTML = D.benchmarks.map(b =>
      `<article class="bench-card"><div class="bench-top"><span class="bench-label">${b.label[lang]}</span><span class="bench-val">${b.val}</span></div>` +
      `<div class="bench-track"><div class="bench-fill" style="width:${b.pct}%"></div></div><div class="bench-meta">${b.meta[lang]}</div></article>`
    ).join("");
    renderProjects();
    $("#re-grid").innerHTML = D.reReports.map(r => `
      <article class="card">
        <div class="card-top"><span class="tag re">05_AMSS.bin RE</span><span class="mono muted" style="font-size:11px">${r.issue}</span></div>
        <h3>${r.name}</h3><p>${r[lang]}</p>
        <div class="card-foot"><span>${r.path}</span><a href="${REPO}/blob/main/${r.path}" target="_blank" rel="noopener">${lang === "ru" ? "Отчёт ↗" : "Report ↗"}</a></div>
      </article>`).join("");
    $("#timeline").innerHTML = D.roadmap.map(x =>
      `<li class="tl-item ${x.wip ? "wip" : ""}"><span class="tl-stage">${x.stage}</span><div class="tl-body"><strong>${x.title[lang]}</strong><span>${x.desc[lang]}</span></div></li>`
    ).join("");
    $("#safety-box").innerHTML = `<strong>${t("safety_title")}</strong><ul>${D.safety[lang].map(s => `<li>${s}</li>`).join("")}</ul>`;
    $("#steps-grid").innerHTML = D.steps.map((s, idx) =>
      `<article class="step-card"><div class="step-head"><span>${s.title[lang]}</span><button type="button" class="copy-btn" data-idx="${idx}">${t("copy")}</button></div>` +
      `<pre><code>${s.cmd}</code></pre><p class="step-note">${s.note[lang]}</p></article>`
    ).join("");
    $("#steps-grid").querySelectorAll(".copy-btn").forEach(btn => {
      btn.onclick = async () => {
        try { await navigator.clipboard.writeText(D.steps[btn.dataset.idx].cmd); btn.textContent = t("copied"); setTimeout(() => { btn.textContent = t("copy"); }, 1400); } catch {}
      };
    });
    $("#footer-links").innerHTML = D.footerLinks.map(l => `<a href="${l.href}" target="_blank" rel="noopener">${l.label}</a>`).join("");
  }

  document.querySelectorAll(".lang-btn").forEach(b => {
    b.onclick = () => {
      lang = b.dataset.lang;
      try { localStorage.setItem("e171_lang", lang); } catch {}
      const url = new URL(location.href);
      url.searchParams.set("lang", lang);
      history.replaceState(null, "", url);
      renderAll();
    };
  });
  document.querySelectorAll(".mode-tab").forEach(b => {
    b.onclick = () => { mode = b.dataset.mode; renderSchematic(); renderModeDetail(); };
  });

  renderAll();
  const io = new IntersectionObserver(es => es.forEach(e => { if (e.isIntersecting) { e.target.classList.add("in"); io.unobserve(e.target); } }), { threshold: 0.08 });
  document.querySelectorAll(".reveal").forEach(el => io.observe(el));
})();
