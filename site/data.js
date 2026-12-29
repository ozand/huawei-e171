const REPO = "https://github.com/ozand/huawei-e171";

window.E171_UI = {
  ru: {
    page_title: "Huawei E171 Linux — MSM6290 / CD1E153M",
    nav_overview: "О проекте",
    nav_arch: "Архитектура",
    nav_projects: "Проекты",
    nav_re: "RE 0:AMSS",
    nav_start: "Запуск",
    hero_pill: "CD1E153M VER A RF · RAM-BOOT VERIFIED",
    hero_title: 'Linux 6.1.119<br>в 3G-модеме<br><span class="accent">Huawei E171</span>',
    hero_lead: "Исследовательский проект по запуску полноценного mainline Linux 6.1.119 (armv5tejl) с BusyBox, MicroPython, Rust, Java 8, DSP-ускорением и MCP-сервером прямо в RAM обычного 3G USB-модема — с сохранением заводской прошивки 0:AMSS.",
    hero_cta_projects: "Что уже работает",
    hero_cta_start: "Инструкция запуска",
    spec_header: "ПАСПОРТ ПЛАТЫ · VERIFIED",
    ov_eyebrow: "01 / НАЗНАЧЕНИЕ",
    ov_title: "Зачем запускать Linux внутри USB-свистка",
    ov_sub: "Внутри дешёвого 3G-модема 2010-х скрывается полноценный ARM926EJ-S с 32 МиБ ОЗУ, DSP-инструкциями ARMv5TE, Jazelle DBX, слотом microSD и High-Speed USB. Проект превращает его в безопасную лабораторию embedded Linux и компактный вычислительный sidecar.",
    arch_eyebrow: "02 / АРХИТЕКТУРА",
    arch_title: "Двухрежимная схема (Dual-Mode Variant A)",
    arch_sub: "MSM6290 — одноядерный SoC, поэтому заводской стек радио/DSP (0:AMSS) и Linux не работают одновременно. Переключайте режимы и кликайте по сегментам ОЗУ.",
    mode_linux: "RAM-boot Linux (0525:a4a7)",
    mode_stock: "Штатный 0:AMSS (12d1:1436)",
    ram_title: "SDRAM 32 MiB · 0x00000000..0x01ffffff",
    ram_hint: "Нажмите на сегмент для деталей",
    bench_eyebrow: "03 / ЗАМЕРЫ НА ЖЕЛЕЗЕ",
    bench_title: "Что реально подтверждено на живом E171",
    proj_eyebrow: "04 / ПОРТФЕЛЬ МОДУЛЕЙ",
    proj_title: "Проекты и рантаймы в репозитории",
    re_eyebrow: "05 / РЕВЕРС-ИНЖИНИРИНГ 05_AMSS.bin",
    re_title: "Офлайн-разбор заводской прошивки",
    re_sub: "Дамп 05_AMSS.bin (14,64 МиБ кода/данных внутри 16,75 МиБ) оказался незашифрованным ARM32 ELF. Анализ выполнен офлайн в Ghidra 12.1 и Python, а выводы сверены живыми read-only и обратимыми пробами.",
    rm_eyebrow: "06 / ДОРОЖНАЯ КАРТА",
    rm_title: "Пройденные этапы и текущие задачи",
    qs_eyebrow: "07 / БЕЗОПАСНОСТЬ И ЗАПУСК",
    qs_title: "Ограничения и быстрый старт",
    copy: "Копировать",
    copied: "Скопировано",
    foot_note: "Исследовательский проект · Только CD1E153M VER A RF (MSM6290, FW 11.126.85.01.143)",
    filter_all: "Все",
    filter_linux: "RAM-boot Linux",
    filter_stock: "Штатный 0:AMSS",
    filter_sidecar: "Протокол / Sidecar",
    safety_title: "ПРАВИЛА БЕЗОПАСНОСТИ",
  },
  en: {
    page_title: "Huawei E171 Linux — MSM6290 / CD1E153M",
    nav_overview: "Overview",
    nav_arch: "Architecture",
    nav_projects: "Projects",
    nav_re: "RE 0:AMSS",
    nav_start: "Quick Start",
    hero_pill: "CD1E153M VER A RF · RAM-BOOT VERIFIED",
    hero_title: 'Linux 6.1.119<br>on a 3G Dongle<br><span class="accent">Huawei E171</span>',
    hero_lead: "An open hardware research project booting mainline Linux 6.1.119 (armv5tejl) with BusyBox, MicroPython, Rust, Java 8, fixed-point DSP, and an on-device MCP server purely from RAM on a Huawei E171 3G USB modem — while keeping stock 0:AMSS intact.",
    hero_cta_projects: "What works today",
    hero_cta_start: "Quick start guide",
    spec_header: "SILICON SHEET · VERIFIED",
    ov_eyebrow: "01 / PURPOSE",
    ov_title: "Why run mainline Linux inside a 3G USB dongle",
    ov_sub: "Inside a classic USB modem sits a capable ARM926EJ-S with 32 MiB SDRAM, ARMv5TE DSP instructions, Jazelle DBX, a microSD slot, and High-Speed USB. This repository turns it into a reproducible embedded Linux lab and compact compute sidecar.",
    arch_eyebrow: "02 / ARCHITECTURE",
    arch_title: "Dual-mode design (Variant A)",
    arch_sub: "MSM6290 is a single-core SoC, so stock radio/DSP firmware (0:AMSS) and Linux do not run simultaneously. Toggle operating modes and inspect the 32 MiB SDRAM map below.",
    mode_linux: "RAM-boot Linux (0525:a4a7)",
    mode_stock: "Stock 0:AMSS (12d1:1436)",
    ram_title: "SDRAM 32 MiB · 0x00000000..0x01ffffff",
    ram_hint: "Click a region to inspect",
    bench_eyebrow: "03 / LIVE HARDWARE BENCHMARKS",
    bench_title: "Measurements verified on real silicon",
    proj_eyebrow: "04 / PROJECT PORTFOLIO",
    proj_title: "Runnable modules and runtimes",
    re_eyebrow: "05 / REVERSE ENGINEERING 05_AMSS.bin",
    re_title: "Offline analysis of stock firmware",
    re_sub: "The backed-up 05_AMSS.bin partition (14.64 MiB used of 16.75 MiB) is an unencrypted ARM32 ELF. Static analysis used Ghidra 12.1 and Python, cross-checked against live read-only and reversible RAM probes.",
    rm_eyebrow: "06 / ROADMAP",
    rm_title: "Completed milestones and open work",
    qs_eyebrow: "07 / SAFETY & QUICK START",
    qs_title: "Guardrails and reproduction steps",
    copy: "Copy",
    copied: "Copied",
    foot_note: "Research project · Verified only on CD1E153M VER A RF (MSM6290, FW 11.126.85.01.143)",
    filter_all: "All",
    filter_linux: "RAM-boot Linux",
    filter_stock: "Stock 0:AMSS",
    filter_sidecar: "Protocol / Sidecar",
    safety_title: "SAFETY NOTICE",
  }
};

window.E171_DATA = {
  specs: [
    { k: "SoC / PCB", v: "MSM6290", note: { ru: "CD1E153M VER A RF", en: "CD1E153M VER A RF" } },
    { k: "CPU", v: "ARM926EJ-S", note: { ru: "ARMv5TEJ · 32K I / 32K D", en: "ARMv5TEJ · 32K I / 32K D" } },
    { k: "SDRAM", v: "32 MiB", note: { ru: "~22 MiB свободно в Linux", en: "~22 MiB free in Linux" } },
    { k: "NAND", v: "128 MiB SLC", note: { ru: "Hynix 0x0015ada1 · Backup #13", en: "Hynix 0x0015ada1 · Backup #13" } },
    { k: "Storage", v: "microSD ext3", note: { ru: "ro,noload · /dev/mmcblk0", en: "ro,noload · /dev/mmcblk0" } },
    { k: "USB", v: "HSUSB0 ULPI", note: { ru: "ChipIdea tdi_4x · CDC ACM", en: "ChipIdea tdi_4x · CDC ACM" } },
    { k: "Kernel", v: "Linux 6.1.119", note: { ru: "allnoconfig + LZO + SLOB", en: "allnoconfig + LZO + SLOB" } },
    { k: "Stock FW", v: "11.126.85.01", note: { ru: "0:AMSS + DMSS 12d1:1001", en: "0:AMSS + DMSS 12d1:1001" } },
  ],
  pillars: [
    {
      idx: "01",
      title: { ru: "RAM-only лаборатория Linux", en: "RAM-only Linux lab" },
      body: {
        ru: "Загрузка mainline Linux 6.1.119 через DMSS прямо в SDRAM с корнем BusyBox 1.36.1 на microSD. Внутренняя NAND, загрузчики PBL/QCSBL/OEMSBL и EFS2/NV остаются нетронутыми.",
        en: "Boots mainline Linux 6.1.119 over DMSS directly into SDRAM with a BusyBox 1.36.1 rootfs on microSD. Internal NAND, PBL/QCSBL/OEMSBL, and EFS2/NV stay untouched."
      }
    },
    {
      idx: "02",
      title: { ru: "Полигон рантаймов и DSP", en: "Runtimes & DSP playground" },
      body: {
        ru: "На 32 МиБ ОЗУ без FPU уже работают ARMv5TE Q15 FFT, MicroPython v1.24.1, статический Rust (armv5te), mini_jvm (Java 8) и локальный MCP JSON-RPC 2.0 сервер.",
        en: "Inside 32 MiB RAM with no FPU, the dongle runs ARMv5TE Q15 FFT, MicroPython v1.24.1, static Rust (armv5te), mini_jvm (Java 8), and an on-device MCP JSON-RPC 2.0 server."
      }
    },
    {
      idx: "03",
      title: { ru: "Двойной режим и реверс 0:AMSS", en: "Dual-mode & 0:AMSS RE" },
      body: {
        ru: "Перезагрузка возвращает модем в штатный режим 12d1:1436 с AT/DIAG телеметрией. Параллельно ведётся офлайн-анализ ELF-образа 05_AMSS.bin (DSP, SSBI, RTR6285, PMIC).",
        en: "A clean reboot restores stock 12d1:1436 with AT/DIAG telemetry. In parallel, offline RE maps 05_AMSS.bin (DSP images, SSBI buses, RTR6285, and PMIC)."
      }
    }
  ]
};

Object.assign(window.E171_DATA, {
  modes: {
    linux: {
      badge: "0525:a4a7 · /dev/ttyACM*",
      title: { ru: "RAM-boot Linux 6.1.119", en: "RAM-boot Linux 6.1.119" },
      desc: {
        ru: "Загружается через DMSS 12d1:1001 за ~1,5 мин без записи во внутреннюю NAND. Через 4 с после QUIT watchdog автоматически возвращает модем в штатный режим.",
        en: "Loaded via DMSS 12d1:1001 in ~1.5 min with zero internal NAND writes. After QUIT, the watchdog cleanly resets back to stock mode within 4 s."
      },
      items: [
        { dot: "emerald", ru: "Ядро 6.1.119 + BusyBox 1.36.1 с microSD (ext3, ro,noload)", en: "Linux 6.1.119 + BusyBox 1.36.1 off microSD (ext3, ro,noload)" },
        { dot: "emerald", ru: "Двунаправленная USB-консоль CDC ACM без sudo (HSUSB0 @ 0x80002000)", en: "Bidirectional CDC ACM console without sudo (HSUSB0 @ 0x80002000)" },
        { dot: "emerald", ru: "MicroPython, Rust, mini_jvm Java 8, kissfft Q15, e171-mcp", en: "MicroPython, Rust, mini_jvm Java 8, kissfft Q15, e171-mcp" },
        { dot: "amber", ru: "Только allowlisted RO MMIO и обратимые пробы SSBI/RTR6285", en: "Allowlisted RO MMIO snapshots and reversible SSBI/RTR6285 probes" },
      ]
    },
    stock: {
      badge: "12d1:1436 · /dev/ttyUSB*",
      title: { ru: "Штатный модем 0:AMSS", en: "Stock 0:AMSS firmware" },
      desc: {
        ru: "Заводская прошивка 11.126.85.01.143 остаётся на NAND (ADR-001). Это даёт немедленный доступ к радиостеку 2G/3G, AT-командам и диагностическому порту Qualcomm DIAG.",
        en: "Factory 11.126.85.01.143 stays untouched on NAND (ADR-001), keeping full 2G/3G radio, AT commands, and the Qualcomm DIAG port ready to use."
      },
      items: [
        { dot: "amber", ru: "Стек WCDMA/HSDPA/EGPRS, MDSP (164 KiB) и QDSP4000 внутри 0:AMSS", en: "WCDMA/HSDPA/EGPRS, MDSP (164 KiB), and QDSP4000 inside 0:AMSS" },
        { dot: "amber", ru: "AT/DIAG телеметрия через diag-telemetry (at_diag_probe + JSONL)", en: "AT/DIAG telemetry via diag-telemetry (at_diag_probe + JSONL)" },
        { dot: "emerald", ru: "Проверенная точка возврата DMSS 12d1:1001", en: "Verified DMSS 12d1:1001 recovery & RAM-upload entry" },
        { dot: "emerald", ru: "Полный RO-бэкап 128 MiB NAND (#13) хранится вне git", en: "Full 128 MiB RO NAND backup (#13) stored outside git" },
      ]
    }
  },
  ram: [
    { id: "oemsbl", w: 6.25, color: "#66736c", short: "OEMSBL", range: "0x00000000..0x001fffff", size: "2 MiB",
      ru: "OEMSBL, векторы, ENDPTLISTADDR (0x000da000) — сохраняется нетронутым.",
      en: "OEMSBL, vectors, ENDPTLISTADDR (0x000da000) — preserved untouched." },
    { id: "linux", w: 87.5, color: "#28d18a", short: "Linux 6.1.119 · 28 MiB SDRAM (boot_stub @ 0x01000000 · zImage @ 0x01200000)", range: "0x00200000..0x01dfffff", size: "28 MiB",
      ru: "Основной узел памяти Linux 6.1.119 (~22 MiB свободно; ~19.2 MiB в zImage-runtime; ~17.7 MiB с e171-mcp).",
      en: "Main Linux 6.1.119 SDRAM node (~22 MiB free; ~19.2 MiB in zImage-runtime; ~17.7 MiB with e171-mcp)." },
    { id: "pmem", w: 3.1, color: "#f0a500", short: "", range: "0x01f00000..0x01f1ffff", size: "128 KiB",
      ru: "PMEM + кольцевой буфер логов e171log (no-map, переживает мягкий возврат).",
      en: "PMEM + e171log ring buffer (no-map, survives soft return)." },
    { id: "dma", w: 1.6, color: "#52b8d8", short: "", range: "0x01f20000..0x01f23fff", size: "16 KiB",
      ru: "Некешированное DMA-окно ChipIdea HSUSB0 (ioremap).",
      en: "Uncached ChipIdea HSUSB0 DMA window (ioremap)." },
    { id: "fdt", w: 1.55, color: "#e56b55", short: "", range: "0x01f80000..0x01f8ffff", size: "64 KiB",
      ru: "Flattened Device Tree (FDT/DTB, no-map).",
      en: "Flattened Device Tree (FDT/DTB, no-map)." },
  ],
  benchmarks: [
    { label: { ru: "kissfft Q15 vs float (256-pt FFT)", en: "kissfft Q15 vs float (256-pt FFT)" }, val: "3.63×", pct: 92, meta: { ru: "659 мкс на 256-точечное FFT · #16", en: "659 us per 256-pt FFT · #16" } },
    { label: { ru: "ARMv5TE DSP (SMLABB/SMLATT, 2M MAC)", en: "ARMv5TE DSP (SMLABB/SMLATT, 2M MAC)" }, val: "2.23×", pct: 66, meta: { ru: "145 → 65 мс · ~32 MMAC/s · #8", en: "145 → 65 ms · ~32 MMAC/s · #8" } },
    { label: { ru: "Свободная RAM в Linux 6.1.119", en: "Free RAM inside Linux 6.1.119" }, val: "~22 MiB", pct: 74, meta: { ru: "19.2 MiB в zImage-runtime · 17.7 MiB с MCP", en: "19.2 MiB in zImage-runtime · 17.7 MiB w/ MCP" } },
    { label: { ru: "Rust COBS/CRC16 (e171-sidecar-proto)", en: "Rust COBS/CRC16 (e171-sidecar-proto)" }, val: "34–60 µs", pct: 84, meta: { ru: "820–828 KiB static · round-trip на E171", en: "820–828 KiB static · round-trip on E171" } },
    { label: { ru: "e171-java (mini_jvm, Java 8)", en: "e171-java (mini_jvm, Java 8)" }, val: "19 ms", pct: 80, meta: { ru: "HelloE171 · E171Bench crc16=0xfbdf 3,993 ms · #20", en: "HelloE171 · E171Bench crc16=0xfbdf 3,993 ms · #20" } },
    { label: { ru: "e171-mcp (Rust JSON-RPC 2.0)", en: "e171-mcp (Rust JSON-RPC 2.0)" }, val: "896 KiB", pct: 70, meta: { ru: "0 внешних зависимостей · 12 tools · #23/#24", en: "0 external deps · 12 tools · #23/#24" } },
    { label: { ru: "e171-cmd-router (char n-gram Q15)", en: "e171-cmd-router (char n-gram Q15)" }, val: "37 µs", pct: 95, meta: { ru: "495 KiB static + 40.2 KiB · 28/28 parity max_diff=0", en: "495 KiB static + 40.2 KiB · 28/28 parity max_diff=0" } },
    { label: { ru: "e171-moe-llm (BitNet 1.58-bit)", en: "e171-moe-llm (BitNet 1.58-bit)" }, val: "57–173 ms", pct: 78, meta: { ru: "tiny 17.5 tok/s · 6m 8.6 tok/s · 15m 5.8 tok/s", en: "tiny 17.5 tok/s · 6m 8.6 tok/s · 15m 5.8 tok/s" } },
  ]
});

Object.assign(window.E171_DATA, {
  projects: [
    { name: "e171-mcp", cat: "linux", tag: "live", issue: "#23 #24", path: "projects/e171-mcp/",
      status: { ru: "Verified live", en: "Verified live" },
      ru: "Лёгкий MCP-сервер (JSON-RPC 2.0) прямо на E171 на Rust (896 KiB, без внешних крейтов). Режимы line и COBS >64 B, 12 инструментов (включая dsp_fft, py_eval, java_run, sh_run) и host-мост e171_mcp_host.py.",
      en: "Zero-dep static Rust MCP JSON-RPC 2.0 server running on E171 (896 KiB). Supports line and COBS >64 B framing, 12 unified tools (dsp_fft, py_eval, java_run, sh_run), and e171_mcp_host.py bridge." },
    { name: "e171-runtime", cat: "linux", tag: "live", issue: "#21 #27 #28", path: "projects/e171-runtime/",
      status: { ru: "Verified live", en: "Verified live" },
      ru: "Единый образ zImage-runtime (2.8 MiB), загрузчик e171ctl.py, MicroPython v1.24.1 (935 KiB), статический Rust, allowlisted RO MMIO снапшоты и обратимые команды RTR_PROBE / DIAG28.",
      en: "Unified zImage-runtime (2.8 MiB), e171ctl.py controller, MicroPython v1.24.1 (935 KiB), static Rust, allowlisted RO MMIO snapshots, and reversible RTR_PROBE / DIAG28 diagnostics." },
    { name: "e171-java", cat: "linux", tag: "live", issue: "#20", path: "projects/e171-java/",
      status: { ru: "Verified live", en: "Verified live" },
      ru: "Статический mini_jvm (885 KiB + 480 KiB обрезанная jvm-lib, sync GC) для запуска реальных .class (javac --release 8) на ARMv5TE. Аппаратный Jazelle DBX (JIDR=0x64100004) отложен.",
      en: "Static mini_jvm (885 KiB + 480 KiB trimmed jvm-lib, sync GC) executing real javac --release 8 .class files on ARMv5TE. Hardware Jazelle DBX (JIDR=0x64100004) execution is deferred." },
    { name: "kissfft-dsp", cat: "linux", tag: "live", issue: "#16", path: "projects/kissfft-dsp/",
      status: { ru: "3.63× Q15", en: "3.63× Q15" },
      ru: "Бенчмарк и сервис 256-точечного FFT в фиксированной точке Q15 против float на ARM926EJ-S без FPU (659 мкс / FFT, ускорение 3.63×).",
      en: "256-point fixed-point Q15 vs float FFT benchmark and service on ARM926EJ-S with no FPU (659 us / FFT, 3.63× faster)." },
    { name: "tinybot", cat: "linux", tag: "live", issue: "#15", path: "projects/tinybot/",
      status: { ru: "6/6 tools", en: "6/6 tools" },
      ru: "Автономный мини-агент на MicroPython поверх USB CDC ACM с прокси на хосте. Проверен на 6/6 инструментах с mock OpenAI endpoint (~21.1 MiB свободно).",
      en: "Compact MicroPython agent running over USB CDC ACM with a host proxy. Verified 6/6 tools against a mock OpenAI endpoint (~21.1 MiB free RAM)." },
    { name: "rust-armv5te", cat: "linux", tag: "live", issue: "Tier-2", path: "projects/rust-armv5te/",
      status: { ru: "828 KiB static", en: "828 KiB static" },
      ru: "Статическая сборка Rust (armv5te-unknown-linux-gnueabi) с общим крейтом e171-sidecar-proto: CLI probe/bench/crc16/encode/info, round-trip 59.5 мкс.",
      en: "Static Rust binary (armv5te-unknown-linux-gnueabi) linking e171-sidecar-proto: probe/bench/crc16/encode/info CLI, 59.5 us round-trip." },
    { name: "diag-telemetry", cat: "stock", tag: "stock", issue: "#17 #25", path: "projects/diag-telemetry/",
      status: { ru: "Stock 0:AMSS", en: "Stock 0:AMSS" },
      ru: "Работает без перепрошивки на штатном 12d1:1436 (/dev/ttyUSB*): at_diag_probe.py и diag_logger.py для сырого локального сбора AT/DIAG в JSONL.",
      en: "Runs on stock 12d1:1436 (/dev/ttyUSB*) without flashing: at_diag_probe.py and diag_logger.py capturing raw local AT/DIAG records into JSONL." },
    { name: "cardputer-sidecar", cat: "sidecar", tag: "live", issue: "#18 #19", path: "projects/cardputer-sidecar/",
      status: { ru: "Verified live", en: "Verified live" },
      ru: "Спецификация COBS + CRC16-CCITT (64 B), Python-кодек (3/3), no_std Rust-крейт e171-sidecar-proto (3/3) и живой 3-way roundtrip Cardputer ADV (ESP32-S3) ↔ E171 (#19, 0xfbdf, PEAK_BIN=17).",
      en: "64 B chunk-safe COBS + CRC16-CCITT spec, Python codec (3/3), no_std Rust crate e171-sidecar-proto (3/3), and live 3-way Cardputer ADV (ESP32-S3) ↔ E171 roundtrip (#19, 0xfbdf, PEAK_BIN=17)." },
    { name: "e171-cmd-router", cat: "linux", tag: "live", issue: "ML/Q15", path: "projects/e171-cmd-router/",
      status: { ru: "37 µs/req", en: "37 µs/req" },
      ru: "Классификатор команд RU/EN на char n-gram (3..5) без float (495 KiB static + 40.2 KiB модель). Точный паритет Python↔C (28/28, max_diff=0) и 37 мкс/запрос на живом ARM926EJ-S.",
      en: "Zero-float RU/EN char n-gram (3..5) command router (495 KiB static + 40.2 KiB model). Exact Python-to-C parity (28/28, max_diff=0) and 37 us/request live on ARM926EJ-S." },
    { name: "e171-moe-llm", cat: "linux", tag: "live", issue: "BitNet/MoE", path: "projects/e171-moe-llm/",
      status: { ru: "17.5 tok/s", en: "17.5 tok/s" },
      ru: "Целочисленный движок Sparse MoE + GQA + BitNet b1.58 / INT8 с внешними эмбеддингами на microSD (511 KiB static, без float/libm). На E171: tiny 57.2 ms/tok, 6m 116.5 ms/tok, 15m 173.2 ms/tok.",
      en: "Zero-float Sparse MoE + GQA + BitNet b1.58 / INT8 engine with external microSD embeddings (511 KiB static, no libm). Live on E171: tiny 57.2 ms/tok, 6m 116.5 ms/tok, 15m 173.2 ms/tok." },
  ]
});

Object.assign(window.E171_DATA, {
  reReports: [
    { name: "QDSP4000_RE.md", issue: "#22", path: "docs/QDSP4000_RE.md",
      ru: "ELF-карта 05_AMSS.bin (21 сегмент, 14.64 MiB), каталог прошивок MDSP (47 секций, 164.4 KiB) и QDSP4000 (audio DSP), плюс первый RO MMIO снапшот.",
      en: "05_AMSS.bin ELF layout (21 segments, 14.64 MiB), embedded MDSP (47 sections, 164.4 KiB) and QDSP4000 audio DSP catalogs, plus first live RO MMIO snapshot." },
    { name: "SBI_RTR6285_RE.md", issue: "#26", path: "docs/SBI_RTR6285_RE.md",
      ru: "Опровергнута старая метка 0x80005300 (это MAOINT, а не SBI). Трансивер RTR6285 сопоставлен с Modem SSBI ch=1 @ 0x900055a8 (arbiter 0x90005600..0x90005614).",
      en: "Corrected 0x80005300 as MAOINT (not SBI) and mapped the RTR6285 RF transceiver to Modem SSBI ch=1 @ 0x900055a8 (arbiter 0x90005600..0x90005614)." },
    { name: "RF_PWR_VIC_RE.md", issue: "#27 #28", path: "docs/RF_PWR_VIC_RE.md",
      ru: "Линии VIC IRQ (MDSP tramp=41/hal=40, QDSP4000 89/90), живые RTR_PROBE и DIAG28: PMIC сидит на App SSBI ch=0 @ 0x80005000 (bus_id=1), оба контроллера дают rc=0 и 0x00.",
      en: "VIC IRQs (MDSP tramp=41/hal=40, QDSP4000 89/90), live RTR_PROBE and DIAG28: PMIC sits on App SSBI ch=0 @ 0x80005000 (bus_id=1); both controllers complete DONE (rc=0) returning 0x00." },
  ],
  roadmap: [
    { stage: "Stages 1–4", wip: false, title: { ru: "RAM bring-up (#1–#7)", en: "RAM bring-up (#1–#7)" }, desc: { ru: "Маркер в RAM, Linux 6.1.119, таймер 100 Гц, microSD RO, AF_UNIX сервис.", en: "RAM marker, Linux 6.1.119, 100 Hz timer, microSD RO, AF_UNIX health service." } },
    { stage: "Stage 5", wip: false, title: { ru: "Живой USB и rootfs (#8–#12)", en: "Live USB & rootfs (#8–#12)" }, desc: { ru: "ARMv5TE DSP (2.23×), Jazelle JIDR, CDC ACM (0525:a4a7), BusyBox с microSD, пассивный NAND ID.", en: "ARMv5TE DSP (2.23×), Jazelle JIDR, CDC ACM (0525:a4a7), BusyBox off microSD, passive NAND ID." } },
    { stage: "#13–#14", wip: false, title: { ru: "Бэкап NAND и Dual-Mode", en: "NAND backup & Dual-Mode" }, desc: { ru: "Полный RO-дамп 128 MiB NAND и решение ADR-001: оставить штатный 0:AMSS, Linux грузить в RAM.", en: "Full 128 MiB RO NAND backup and ADR-001: keep stock 0:AMSS, RAM-boot Linux." } },
    { stage: "#15–#21", wip: false, title: { ru: "Портфель проектов и рантаймы", en: "Projects & runtimes" }, desc: { ru: "tinybot, kissfft-dsp, diag-telemetry, cardputer-sidecar, e171-runtime (MicroPython/Rust), e171-java (Java 8).", en: "tinybot, kissfft-dsp, diag-telemetry, cardputer-sidecar, e171-runtime (MicroPython/Rust), e171-java (Java 8)." } },
    { stage: "#22–#26", wip: false, title: { ru: "MCP-сервер и RE 05_AMSS.bin", en: "MCP server & 05_AMSS.bin RE" }, desc: { ru: "Rust MCP JSON-RPC 2.0 (ADR-003), host-мост, dsp_fft, raw DIAG logger, QDSP4000/SBI/RTR6285 RE.", en: "Rust MCP JSON-RPC 2.0 (ADR-003), host bridge, dsp_fft, raw DIAG logger, QDSP4000/SBI/RTR6285 RE." } },
    { stage: "#27–#28", wip: false, title: { ru: "Граница SSBI/RF и #19 Sidecar", en: "SSBI/RF boundary & #19 Sidecar" }, desc: { ru: "Живой roundtrip Cardputer ADV ↔ E171 (#19) выполнен; тесты RTR_PROBE/DIAG28/SSBI_INST/CLK04_TEST (cf04db0) закрыли безопасную границу SSBI под Linux (радио остаётся в 0:AMSS).", en: "Live Cardputer ADV ↔ E171 roundtrip (#19) complete; RTR_PROBE/DIAG28/SSBI_INST/CLK04_TEST (cf04db0) fixed the safe Linux SSBI boundary (radio stays on 0:AMSS)." } },
    { stage: "AI/ML", wip: false, title: { ru: "Zero-float Router & BitNet MoE", en: "Zero-float Router & BitNet MoE" }, desc: { ru: "e171-cmd-router (37 мкс/запрос) и e171-moe-llm (BitNet 1.58-bit, 5.8–17.5 tok/s) проверены вживую на ARM926EJ-S.", en: "e171-cmd-router (37 us/req) and e171-moe-llm (BitNet 1.58-bit, 5.8–17.5 tok/s) verified live on ARM926EJ-S." } },
  ],
  safety: {
    ru: [
      "Проверено только на CD1E153M VER A RF (MSM6290, FW 11.126.85.01.143) — другие ревизии E171 могут отличаться.",
      "Не записывайте и не стирайте внутреннюю NAND без проверенного 128 MiB RO-бэкапа (#13).",
      "Всегда указывайте точный путь sysfs USB (например, E171_USB=3-3.3.2), а не только номер /dev/ttyUSB*.",
    ],
    en: [
      "Verified only on CD1E153M VER A RF (MSM6290, FW 11.126.85.01.143) — other E171 PCB revisions may differ.",
      "Never write or erase internal NAND without a verified full 128 MiB read-only backup (#13).",
      "Always target the exact sysfs USB path (e.g. E171_USB=3-3.3.2), never /dev/ttyUSB* numbering alone.",
    ]
  },
  steps: [
    { title: { ru: "1. Определить USB-путь", en: "1. Locate sysfs USB path" }, cmd: "ls -d /sys/bus/usb/devices/*/idVendor | xargs grep -H 12d1", note: { ru: "Пример проверенного пути: E171_USB=3-3.3.2", en: "Example verified path: E171_USB=3-3.3.2" } },
    { title: { ru: "2. Сборка rootfs BusyBox", en: "2. Build BusyBox rootfs" }, cmd: "podman build -t localhost/e171-busybox-build:1 \\\n  -f scripts/stage5/Dockerfile.busybox scripts/stage5", note: { ru: "Упаковка ext3 (16 MiB) выполняется без sudo.", en: "Packs the 16 MiB ext3 image with no sudo required." } },
    { title: { ru: "3. Сборка и RAM-boot ядра", en: "3. Build & RAM-boot kernel" }, cmd: "E171_USB=3-3.3.2 python3 scripts/stage2/run_stage2.py --ensure-dmss", note: { ru: "Загружает Linux 6.1.119 в SDRAM (~1,5 мин) с корнем на microSD.", en: "Uploads Linux 6.1.119 into SDRAM (~1.5 min) with microSD rootfs." } },
    { title: { ru: "4. Живой CDC ACM / возврат", en: "4. Live CDC ACM / return" }, cmd: "python3 scripts/stage5/test_live_usb.py\n# QUIT → WDT reset back to 12d1:1436", note: { ru: "Подробные шаги — в docs/INSTALL.md и kb/README.md (E171-001..008).", en: "Full steps in docs/INSTALL.md and kb/README.md (E171-001..008)." } },
  ],
  footerLinks: [
    { label: "README", href: `${REPO}` },
    { label: "INSTALL.md", href: `${REPO}/blob/main/docs/INSTALL.md` },
    { label: "HARDWARE.md", href: `${REPO}/blob/main/docs/HARDWARE.md` },
    { label: "ADR", href: `${REPO}/blob/main/docs/adr/INDEX.md` },
    { label: "KB (E171-001..008)", href: `${REPO}/blob/main/kb/README.md` },
    { label: "Issues", href: `${REPO}/issues` },
  ]
});
