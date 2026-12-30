# `e171-net` — Direct USB `CDC ECM` Network + On-Device `httpd` (`#29`)

Real USB Ethernet (`CDC ECM`, `0525:a4a2`, Linux `cdc_ether`) + IPv4 TCP/IP
stack (`CONFIG_INET=y`) + static `e171-httpd` serving an offline Ubuntu-style
desktop web UI **directly from Huawei E171** (`Linux 6.1.119-e171-net`,
`CD1E153M VER A RF` / `MSM6290`), strictly **RAM-only** (`ADR-001`, zero NAND
writes).

- **Issue:** [`#29`](https://github.com/ozand/huawei-e171/issues/29)
- **Device IP:** `169.254.7.2/16` (matches Fedora/Linux `NetworkManager`
  default `link-local` profile out of the box — **zero `sudo`**, zero DHCP,
  zero host route/DNS changes).
- **Host MAC / Device MAC:** `02:e1:71:00:00:01` / `02:e1:71:00:00:02`
- **Isolated build:** uses `out/kbuild-net` and `out/artifacts/zImage-net`
  (`2.9 MiB`), leaving `out/kbuild` and `zImage-runtime` untouched.

## Files

| File | Role |
|---|---|
| `e171-hsusb-ecm.c` | ChipIdea `HSUSB0` polling `CDC ECM` driver exposing Linux `usb0` (`1514 B` MTU, `16 KiB` DMA @ `0x01f20000`, `180 s` safety auto-reboot canceled on first HTTP hit) |
| `e171-net-init.c` | Freestanding PID 1: mounts `/dev`, `/proc`, `/sys`, `/tmp`, optional `/mnt` (`ext3 ro,noload`), sets `alignment=2`, configures `lo` + `usb0` via `ioctl`, launches `e171-httpd` |
| `e171-httpd.c` | Static `ARMv5TE` HTTP/1.1 server (`655 KiB`, zero pthread/external deps) with REST API & path-traversal checks |
| `www/index.html` | Offline desktop-style Web UI (`9 KiB`, zero CDN): Status, Terminal/Exec, Files, Runtimes/DSP, Reboot |
| `build_net_zimage.sh` | Reproducible isolated `out/kbuild-net` builder (`CONFIG_INET=y`, `CONFIG_NETDEVICES=y`, `CONFIG_ETHERNET=y`, restores shared `Makefile` on exit) |
| `e171_net_boot.py` | RAM-only DMSS boot helper (`E171_USB=3-3.3.2`) |
| `test_net_live.py` | End-to-end verification (`ping`, HTTP APIs, upload/download, `403` controls, throughput, `POST /api/reboot`) |

## HTTP API (`http://169.254.7.2`)

- `GET /` — offline desktop Web UI (`www/index.html`).
- `GET /api/status` — kernel, arch, uptime, load, RAM, `alignment`, `sd_ok`, `usb0` RX/TX counters.
- `GET /api/files?path=...` — JSON listing (`/`, `/mnt`, `/tmp`, `/runtimes`, `/www`; blocks `..`).
- `GET /api/file?path=...` — file download (same allowlist).
- `POST /api/upload?path=/tmp/<name>` — raw body upload (only `/tmp/`).
- `POST /api/exec` — executes `/runtimes/*`, `/bin/*`, `/tmp/*` directly or `chroot /mnt /bin/sh -c <cmd>`.
- `POST /api/reboot` — WDT reset back to stock `12d1:1436`.

## Verified Live Results (`task-4578`, `task-4596`, 2026-12-30, `3-3.3.2`)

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

## Run

```bash
# On ozx1nano (keep alive for browser browsing via E171_KEEP_UP=1):
E171_USB=3-3.3.2 E171_KEEP_UP=1 python3 /home/ozand/.cache/e171-stage2/work/e171-net/test_net_live.py
# From Windows browser, forward port 80 via SSH:
# ssh -L 18080:169.254.7.2:80 ozx1nano   ->   open http://127.0.0.1:18080/
```

## Known Limits & Scope Notes

- `CDC ECM` works natively on Linux, macOS, and Android. Direct Windows 10/11
  USB plug-in without Linux host would need `CDC NCM` framing (`UsbNcm.sys`).
- `e171-httpd` is single-threaded plain HTTP (no TLS) intended strictly for the
  point-to-point USB link (`169.254.7.2`).
- `POST /api/exec` intentionally exposes local shell access on that trusted
  point-to-point USB link — do not bridge `usb0` directly to an untrusted LAN.
