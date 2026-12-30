# `e171-net` — Direct USB `CDC NCM` + `mDNS` + PIN-Auth Web Console (`#29`, `#34`)

Real USB Ethernet (**`CDC NCM 1.0`** default, `CDC ECM` optional) + IPv4 TCP/IP
stack (`CONFIG_INET=y`, `CONFIG_IP_MULTICAST=y`) + static `e171-httpd` with
**`mDNS` (`http://e171.local/`)** and **PIN / session-token auth**, serving an
offline Ubuntu-style desktop web UI **directly from Huawei E171**
(`Linux 6.1.119-e171-net`, `CD1E153M VER A RF` / `MSM6290`), strictly
**RAM-only** (`ADR-001`, zero NAND writes).

- **Issues:** [`#29`](https://github.com/ozand/huawei-e171/issues/29) (v1 `CDC ECM`, closed), [`#34`](https://github.com/ozand/huawei-e171/issues/34) (v2 `CDC NCM` + `mDNS` + PIN auth + `tailscale serve`)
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
| `e171-httpd.c` | Static `ARMv5TE` `poll()` server (`665 KiB`): HTTP/1.1 + `mDNS` (`224.0.0.251:5353`, `e171.local`) + PIN/session auth (`Cookie`, `Bearer`, `X-E171-Pin`, `429` cooldown) |
| `www/index.html` | Offline desktop-style Web UI (`10.6 KiB`, zero CDN): PIN modal + Lock, Status, Terminal/Exec, Files, Runtimes/DSP, Reboot |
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
