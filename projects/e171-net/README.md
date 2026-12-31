# `e171-net` — Direct USB `CDC NCM` + `mDNS` + PIN-Auth Web Console (`#29`, `#34`)

Real USB Ethernet (**`CDC NCM 1.0`** default, `CDC ECM` optional) + IPv4 TCP/IP
stack (`CONFIG_INET=y`, `CONFIG_IP_MULTICAST=y`) + static `e171-httpd` with
**`mDNS` (`http://e171.local/`)** and **PIN / session-token auth**, serving an
offline Ubuntu-style desktop web UI **directly from Huawei E171**
(`Linux 6.1.119-e171-net`, `CD1E153M VER A RF` / `MSM6290`), strictly
**RAM-only** (`ADR-001`, zero NAND writes).

- **Issues:** [`#29`](https://github.com/ozand/huawei-e171/issues/29) (v1 `CDC ECM`), [`#34`](https://github.com/ozand/huawei-e171/issues/34) (v2 `CDC NCM` + `mDNS` + PIN auth + `tailscale serve`), [`#35`](https://github.com/ozand/huawei-e171/issues/35)–[`#45`](https://github.com/ozand/huawei-e171/issues/45) (v3 Web OS upgrade)
- **USB VID:PID:** `0525:a4a2` — intentionally kept because upstream `systemd`
  `/usr/lib/udev/hwdb.d/82-net-auto-link-local.hwdb` matches `usb:v0525pA4A2*`
  and sets `ID_NET_AUTO_LINK_LOCAL_ONLY=1` (**instant `169.254.x.x/16`, zero
  `sudo`, zero DHCP** on Linux/Fedora). Linux `cdc_ncm` and Windows 10/11 inbox
  `UsbNcm.sys` match by class/subclass/protocol (`EF/02/01` IAD + `02/0D/00`
  NCM Comm + `0A/00/01` NTB Data), not PID.
- **Device URL / IP:** `http://e171.local/` → `169.254.7.2/16` (device MAC `02:e1:71:00:00:12`, host NIC MAC `02:e1:71:00:00:11` for NCM).
- **Isolated build:** uses `out/kbuild-net` and `out/artifacts/zImage-net`
  (`2.9 MiB`), leaving `out/kbuild` and `zImage-runtime` untouched.

## Files

| File | Role |
|---|---|
| `e171-hsusb-ncm.c` | Default `CDC NCM 1.0` (`0525:a4a2`, `IAD` `ef/02/01`, `NTH16`/`NDP16`, Linux `cdc_ncm` + Windows `UsbNcm.sys`, `16 KiB` DMA @ `0x01f20000`) |
| `e171-hsusb-ecm.c` | Optional legacy `CDC ECM` driver (`E171_USB_MODE=ecm`, Linux `cdc_ether`) |
| `e171-net-init.c` | Freestanding PID 1: mounts `/dev`, `/proc`, `/sys`, `/tmp`, optional `/mnt` (`ext3 ro,noload`), sets `alignment=2`, configures `lo` + `usb0` via `ioctl`, launches `e171-httpd` |
| `e171-httpd.c` + `httpd_*.c` + `httpd_common.h` | Modular static `ARMv5TE` `poll()` server (`686 KiB`): HTTP/1.1, `mDNS`, `.gz` + `ETag`/`304`, MIME, LRU multi-session + per-IP auth, streaming upload (4 MiB cap) + `mkdir`/`delete`/`rename`, `/api/diag`, async `/api/exec`, `SSE /api/events`, `/api/mcp`, `/api/apps` |
| `www/{index.html,style.css,boot-fetch.js,wm.js,app.js}` | Modular offline Web UI v3 (zero CDN, pre-gzipped): retry `boot-fetch`, `isSecureContext` badge, WM resize/max/taskbar/`Ctrl+K`/toasts, File Commander v2 (DnD upload, preview), Terminal v2 (history, async jobs), `<canvas>` Monitor & DSP FFT Lab, Runtimes, Log Viewer, optional browser-side AI Copilot, SD Apps launcher |
| `mock_server.py` + `test_mock.py` | Host-first Python stdlib mock server & smoke tests (`#35`, zero external deps, isolated temp dir) |
| `tests/boot-fetch.test.mjs` | Host `node --test` unit tests for `boot-fetch` retry, `Retry-After`, `loadState`, and `getCapInfo` |
| `test_net_v3.py` | Live RAM-only E2E verification for `#36`–`#45` on `E171` hardware |
| `build_net_zimage.sh` | Reproducible isolated `out/kbuild-net` builder (`E171_USB_MODE=ncm\|ecm`, `CONFIG_IP_MULTICAST=y`, optional off-git `/etc/e171.pin`, restores shared `Makefile`) |
| `e171_net_boot.py` | RAM-only DMSS boot helper (`E171_USB=3-3.3.2`) |
| `test_net_live.py` | End-to-end verification (`cdc_ncm`, `ping`, `mDNS`/`avahi-resolve`, `401`/login/`Cookie`/`Bearer`/`X-E171-Pin`/logout, throughput, auth `POST /api/reboot`) |

## HTTP API (`http://e171.local/` / `http://169.254.7.2`)

- `GET /` — offline desktop Web UI (`www/index.html`, includes PIN modal).
- `GET /api/auth/state` — `{"authed":true|false}` (public).
- `POST /api/login` — body is PIN; returns `Set-Cookie: e171_sid=...; HttpOnly; SameSite=Lax` and JSON `{"ok":true,"token":"..."}` (500 ms fail delay, 5-fail/15 s `429` cooldown).
- `POST /api/logout` — clears active session (`e171_sid`).
- All remaining `/api/*` endpoints require `Cookie: e171_sid=...`, `Authorization: Bearer <token>`, or `X-E171-Pin: <pin>` (otherwise `401`):
  - `GET /api/status`, `GET /api/files?path=...`, `GET /api/file?path=...`, `POST /api/upload?path=/tmp/<name>`, `POST /api/exec`, `POST /api/reboot`.
- PIN file stays **off-git** at `ozx1nano:/home/ozand/.cache/e171-stage2/out/e171_pin.txt` (`0600`, embedded into `/etc/e171.pin` at build time; if absent, `e171-httpd` generates a random 6-digit PIN in `/tmp/e171.pin`).

## Verified Live Results — v2 `CDC NCM` + `mDNS` + PIN Auth (`task-4716`, 2026-12-30, `3-3.3.2`)

- USB enumeration: **`0525:a4a2` in `5.5 s`** (`driver=cdc_ncm`, `<BROADCAST,MULTICAST,UP,LOWER_UP>`), `NetworkManager` auto-assigned `169.254.239.185/16` in `0.0 s` (zero `sudo`).
- ICMP `ping 169.254.7.2`: **`4/4`, `0% loss`, `2.668 / 3.391 / 5.048 ms`**.
- `mDNS`: `raw_mdns_query -> 169.254.7.2`, **`avahi-resolve -n -4 e171.local -> 169.254.7.2` (`rc=0`)**.
- Auth: `UNAUTH GET /api/status -> 401`, `UNAUTH POST /api/exec -> 401`, `WRONG_PIN -> 401`, `LOGIN_OK -> 200` (32-char token + `HttpOnly` cookie), `cookie=200 bearer=200 x_pin=200`, `POST_LOGOUT bearer -> 401`.
- `GET /api/status`: `kernel=6.1.119-e171-net`, `mem_free_kb=18020 / 24036`, `mem_avail_kb=17140`, `alignment=2`, `sd_ok=true`.
- `POST /api/exec`: `/runtimes/kissfft-q15` (`PEAK_BIN=17 MATCH=1`, `1,369 µs`/FFT), `/bin/micropython -c print(6*7)` (`42`), `/runtimes/e171-rust-probe info` (`rc=0`).
- `POST /api/upload` (`60,000 B`): **`151.2 KiB/s`**, `SHA256_MATCH=True`.
- `GET /runtimes/e171-rust-probe` (`847,056 B`): **`703.0 KiB/s` (`5.76 Mbit/s`)**, SHA-256 `627cef810643162c` exact match.
- Host link stats: `RX 961,247 B / 764 pkts / 0 err / 0 drop`, `TX 119,399 B / 619 pkts / 0 err`.
- Clean recovery: auth `POST /api/reboot` → **`12d1:1436` in `4.5 s`** (`GOAL_NCM_MDNS_AUTH_PASS`).

## Verified Live Results — v1 `CDC ECM` (`task-4578`, `task-4596`, 2026-12-30, `3-3.3.2`)

- USB enumeration: **`0525:a4a2` in `5.0 s`** (`cdc_ether`, `<BROADCAST,MULTICAST,UP,LOWER_UP>`), `NetworkManager` auto-assigned `169.254.249.239/16` in `0.5 s` (no `sudo`).
- ICMP `ping 169.254.7.2`: **`4/4`, `0% loss`, `1.078 / 1.419 / 2.200 ms`**.
- `GET /api/status`: `kernel=6.1.119-e171-net`, `mem_free_kb=18072 / 24056`, `mem_avail_kb=17192`, `alignment=2`, `sd_ok=true`.
- `POST /api/exec`: `uname -a; free` (`rc=0`), `/runtimes/kissfft-q15` (`PEAK_BIN=17 MATCH=1`, `1,361 µs`/FFT while polling `usb0`), `/bin/micropython -c print(6*7)` (`42`), `/runtimes/e171-rust-probe info` (`rc=0`).
- `POST /api/upload` + `GET /api/file` (`60,000 B`): **`481.5 KiB/s`**, `SHA256_MATCH=True`.
- `GET /runtimes/e171-rust-probe` (`847,056 B`): **`738.9 KiB/s` (`6.01 Mbit/s`)**, SHA-256 `627cef810643162c` exact match (`31×` faster than `~23 KiB/s` DMSS).
- `GET /mnt/bin/busybox` (`1,043,092 B` off `microSD`): **`729.9 KiB/s` (`5.98 Mbit/s`)**.
- Negative controls: `/api/file?path=/tmp/../etc/passwd` → `403`, `/api/file?path=/bin/e171-httpd` → `403`.
- Clean recovery: `POST /api/reboot` → **`12d1:1436`** (note: `urllib` may see EOF/timeout on `/api/reboot` as the device resets immediately after sending).
- Inline UI JS syntax: `node --check` → `UI_JS_OK`.

## Run & `tailscale serve`

```bash
# On ozx1nano (keep alive for browser browsing via E171_KEEP_UP=1):
E171_USB=3-3.3.2 E171_KEEP_UP=1 python3 /home/ozand/.cache/e171-stage2/work/e171-net/test_net_live.py
# Read off-git PIN (never commit):
cat /home/ozand/.cache/e171-stage2/out/e171_pin.txt
# Open directly on Linux host: http://e171.local/  (or http://169.254.7.2/)
# Tailscale HTTPS proxy (active on ozx1nano, tailnet-only):
#   https://ozx1nano.tailf1441a.ts.net:8443 (tailnet only)
#   |-- / proxy http://169.254.7.2:80
# To reconfigure on another host:
sudo tailscale serve --bg --https=8443 http://169.254.7.2:80
# (or once: sudo tailscale set --operator=$USER)
```

## Known Limits & Scope Notes

- `0525:a4a2` with `IAD` `ef/02/01` + `02/0d/00` binds `cdc_ncm` on Linux and
  is structured for Windows 10/11 inbox `UsbNcm.sys` (not yet plugged directly
  into a Windows host for live verification).
- `e171-httpd` is single-threaded plain HTTP inside the point-to-point USB link;
  use `tailscale serve` (TLS) when exposing beyond the USB host.
- `tailscale serve` is **active** on `ozx1nano` (`https://ozx1nano.tailf1441a.ts.net:8443`, tailnet-only proxy to `http://169.254.7.2:80`). Live HTTPS pass-through request was deferred while `3-3.3.2` ran another session's `0525:a4a7` runtime image.
- `POST /api/exec` is protected by PIN/session auth but still executes shell
  commands once unlocked — keep the PIN private and do not disable auth.

## v3 Additions (`#35`–`#45`)

- **Host-first mock server (`#35`):** `E171_PIN=123456 python3 projects/e171-net/mock_server.py --port 18080` (tests: `python3 projects/e171-net/test_mock.py` and `node --test projects/e171-net/tests/boot-fetch.test.mjs`).
- **Additional HTTP APIs:**
  - `POST /api/upload?path=/tmp/<name>` — streaming chunked upload up to `4 MiB` (`413` oversize, atomic `.part` replace).
  - `POST /api/fs/mkdir`, `POST /api/fs/rename`, `POST /api/fs/delete` — strictly inside `/tmp/`.
  - `GET /api/diag` — `/proc/stat` `cpu_pct` (honest workload % excluding `e171ncm`/`e171ecm` polling ticks), `cpu_raw_pct`, `ncm_cpu_pct`, `usb0.rx_bps`/`tx_bps`, USB info, `/proc` summary, and non-empty `log_tail` (`log_src`: `/dev/e171log` with `klogctl` kernel ring fallback).
  - `GET /api/events` — authenticated `SSE` stream (`id:`, `system.status`, `fs.changed`, `exec.done`, single-client `last-wins`).
  - `POST /api/exec?async=1` + `GET /api/exec/<job_id>` — non-blocking async jobs (4 slots, 15 s timeout, `waitpid()` reaping).
  - `POST /api/mcp` — proxies JSON-RPC 2.0 directly to on-device Rust `/runtimes/e171-mcp --mode line` (all **12 tools**: `e171_info`, `e171_list`, `proto_crc16`, `proto_encode`, `py_eval`, `java_run`, `dsp_fft`, `sh_run`, `tool_route`, `card_lookup`, `tool_gen`, `dsp_anomaly`), keeping the 4-tool C fallback if absent.
  - `GET /api/apps` + `GET /apps/<id>/<file>` — app catalog checking `microSD` `/mnt/apps/<id>/manifest.json` first and falling back to built-in pre-gzipped `/www/apps/<id>/` (`ai-chat`, `file-commander`, `terminal`). Putting an updated copy in `/mnt/apps/<id>/` overrides the built-in version **without rebuilding `zImage-net`**. `realpath` symlink-escape guard enforced on both roots. **Trust model (`#56`):** the UI loads apps in `<iframe sandbox="allow-scripts allow-same-origin">` so trusted owner-installed apps can call `/api/*` directly using the active session cookie; do **not** install untrusted third-party HTML apps into `/mnt/apps/` (same-origin scripts share the console's session). Safe installer (requires `sudo` on `ozx1nano` to mount `LABEL=e171-root`): `sudo bash /home/ozand/.cache/e171-stage2/work/e171-net/install_sd_app.sh apps/<id>`.
- **AI Copilot (`#44`):** disabled by default, runs strictly **browser → user endpoint** (Ollama/LM Studio/OpenAI-compatible) with config kept in `localStorage` (`0 MiB` inference RAM on E171) and explicit user confirmation before sending prompts. Note: calling `http://127.0.0.1:...` from `https://...ts.net:8443` may trigger mixed-content/CORS blocks in browsers.

## Verified Live Results — v3 (`task-4936`, 2026-12-30, `3-3.3.2`)

- `e171-httpd` v3: **`686K`** (`-Os -Wall -Wextra -Werror -static`), `zImage-net`: **`2.9M`** (`3,011,848 B`).
- Local checks: `node --check` (3/3), `node --test` (`4/4`, `103 ms`), `test_mock.py` (`MOCK_SMOKE_PASS`).
- `[#36 PASS]` `/` gzip `2,421 B` vs raw `8,417 B` (`3.48×`), `ETag="975-2-gz"` → `304`.
- `[#39 PASS]` multi-session simultaneous `Bearer`/`X-E171-Pin`, selective logout revokes only caller.
- `[#37 PASS]` streaming upload `256 KiB` in `0.75 s` (`341.1 KiB/s`) + `mkdir`/`rename`/`delete` + `403` on `/mnt` and `..`.
- `[#38 PASS]` `/api/diag` `cpu=100.0%` (polling `e171ncm` kthread), `rx_bps=2333`, `procs=12`, `log_len=0`.
- `[#40 PASS]` async `/api/exec` queued in `21 ms`, non-blocking `status`, `SSE` stream verified.
- `[#44 PASS]` `/api/mcp` `tools/list` + `kissfft_q15` (`PEAK_BIN=17`).
- `[#45 PASS]` `/api/apps` (`len=0` without `/mnt/apps/`), traversal `403`.
- Clean recovery: auth `POST /api/reboot` → **`12d1:1436`** (`GOAL_E171_NET_V3_LIVE_PASS`).

## Verified Live Results — v4 (`task-4993`, 2026-12-30, `3-3.3.2`)

- `e171-httpd` v4: **`690K`** (`-Os -Wall -Wextra -Werror -static`), `zImage-net`: **`3.0M`** (`3,102,232 B`, includes `/runtimes/e171-mcp` + `/runtimes/e171-anomaly`).
- `[#38 PASS]` `/api/diag`: **`cpu=10.0%`**, `raw=100.0%`, `ncm=90.0%`, `rx_bps=7208`, **`log_src=klog`**, **`log_len=4095`**.
- `[#44 PASS]` `/api/mcp`: **`12` tools** from on-device Rust `e171-mcp --mode line` + live `dsp_fft` (`PEAK_BIN=17`) + `proto_crc16`.
- `[#45 PASS]` sample app `projects/e171-net/apps/hello/` + `install_sd_app.sh` ready (mounting `/dev/sdb` on `ozx1nano` needs one-time `sudo`).
- `[#36/#37/#39/#40 PASS]` all prior checks green (`gzip` `2,421 B`, `304`, streaming `256 KiB` at `329.1 KiB/s`, async exec queued in `39 ms` + `SSE`, clean reboot → `12d1:1436`).

## Verified Live Results — v5 Full Apps (`task-5237`, 2026-12-31, `3-3.3.2`)

- `e171-httpd` v5: **`690K`** (`-Os -Wall -Wextra -Werror -static`), `zImage-net`: **`3.2M`** (`3,263,784 B`, includes pre-gzipped `/www/apps/{ai-chat,file-commander,terminal}/`; `/mnt/apps/<id>/` overrides without rebuilding).
- `GET /api/apps`: **`200`** `['hello', 'terminal', 'file-commander', 'ai-chat']`.
- `GET /apps/ai-chat/index.html`: **`200`**, `9,185 B` gzip (`28,133 B` raw, `3.06×`).
- `GET /apps/file-commander/index.html`: **`200`**, `5,733 B` gzip (`16,773 B` raw, `2.93×`).
- `GET /apps/terminal/index.html`: **`200`**, `4,796 B` gzip (`13,536 B` raw, `2.82×`).
- `GET /apps/hello/index.html`: **`200`**, `1,533 B` straight off `microSD` (`/mnt/apps/hello/`).
- Traversal `/apps/ai-chat/../../etc/passwd`: **`403`**.
- Visual browser QA against `mock_server.py`: **`0` console errors**, all 3 apps verified cleanly.

## Model Hub (`apps/model-hub/`, Local Browser AI — v3.1.0)

Separate built-in web app (`/apps/model-hub/index.html`, overridable via `/mnt/apps/model-hub/`) with an updatable `catalog.json` (**41 HF/MLC-verified models**, **6 categories**: **Text / LLM**, **Classifiers / GLiNER**, **Vision / VLM**, **OCR & Tables**, **Audio → Text (STT)**, **Text → Audio (TTS)**) across **7 browser engine handlers** (`@huggingface/transformers@4.4.0`, `651 KiB`), prioritizing **Russian-capable models** and **AMD/Intel laptop iGPU & CPU (`≤400 MB`)** targets. Includes per-model `GPU`/`CPU` selector, `System & Hardware Diagnostics` (distinguishing discrete vs integrated iGPU vs CPU-only), `RU / Multi`, `Laptop / iGPU ≤400 MB`, `Fast ≤150 MB`, `Loaded`, `Cached` filters, `RU + Laptop first` default sort, and `Grid / Compact List` view:

| Engine | Runtime (lazy `import()` on click) | Models |
|---|---|---|
| `webllm` | `@mlc-ai/web-llm` (`WebGPU only`) | SmolLM2 360M, Qwen2.5 0.5B, Qwen3 0.6B, Llama 3.2 1B, Qwen3 1.7B (`HEAVY`) |
| `gliner` | `gliner@0.0.19` (`ONNX Runtime Web`, `WebGPU→WASM`) | GLiNER Small/Multi v2.1 (`RU`), GLiNER PII Edge v1.0, GLiNER Multi PII v1 (`RU`) |
| `vlm_chat` | `AutoProcessor` + `AutoModelForVision2Seq` / `AutoModelForImageTextToText` (`transformers@4.4.0`) | Granite Docling 258M (`RU/Multi`), Chart-to-Table Multi (`RU/Multi`, `q8` CPU default), LFM2.5-VL 450M |
| `florence2` | `Florence2ForConditionalGeneration` + `AutoProcessor` (`transformers@4.4.0`) | Florence-2 Base, Florence-2 Large (`HEAVY`) |
| `tesseract` | `tesseract.js@5` (`WASM`, `CPU only`) | Tesseract OCR v5 (`rus+eng`, full page) |
| `kokoro` | `kokoro-js@1.2.1` (`WebGPU/WASM`) | Kokoro 82M TTS (EN only, multi-voice) |
| `transformers` | `@huggingface/transformers@4.4.0` (`ONNX`) | PII Redactor, Prompt Injection Guard, DistilBERT Multi NER (`RU`), MobileBERT Zero-Shot, Multilingual E5 (`RU`), Granite Embed 97M Multi (`RU`), Nomic Embed v1.5, ViT-GPT2, YOLOS Tiny, RMBG-1.4 (canvas cutout), TrOCR Printed/Handwritten, Table Transformer Detect & v1.1-All/v1.1-Fin (`<canvas>` bbox overlay), Donut DocVQA, Whisper Tiny/Base/Small/Large-v3-Turbo (`RU`, `HEAVY`), MMS-TTS RU/EN, Phonon 31M (EN, `41 MB` q4f16), Supertonic TTS 2 (no RU, `<lang>` + steps) |

- **Zero E171 RAM/CPU for inference:** models download and run **inside the browser**.
- **Zero external requests on startup:** engines load lazily via dynamic `import()` only on explicit user click (`Load / Run`).
- **Updatable catalog:** bundled `./catalog.json` (overridable via `microSD` `/mnt/apps/model-hub/catalog.json`, remote JSON URL, Import/Export JSON, `+ Add model`, Reset; `localStorage` key bumped to `v2`).
- **Local checks (`mock_server.py`):** `NODE_CHECK_OK`, `MOCK_SMOKE_PASS`, visual QA `0` console errors, `0` external requests on load, `25` cards (`5/5/3/6/3/3`), `index.html` `11,281 B` gz (`34,152 B` raw), `catalog.json` `1,923 B` gz (`7,515 B` raw).
- **Verified live on E171 (`task-5368`, v1 `v6`, 2026-12-31, `3-3.3.2`, RAM-only):** `GET /api/apps -> 200 ['hello', 'terminal', 'model-hub', 'file-commander', 'ai-chat']`, traversal `403`. (`zImage-net` v7 with Model Hub v2.0.0 is built at `3,289,384 B`; live re-boot deferred while another `run_stage2.py` process holds `/dev/ttyUSB2`.)
