---
id: E171-010
title: "zImage-net resets after 180 s without /api/status KEEP; SSH tunnel falls through to ASUS router"
category: networking
tags: [e171-net, cdc-ncm, safety-timeout, keepalive, ssh-tunnel, link-local, 169-254-7-2]
severity: medium
status: active
created: 2027-01-02
updated: 2027-01-02
environment:
  os: Linux 6.1.119-e171-net (0525:a4a2, 169.254.7.2) / Fedora ozx1nano
error_signatures:
  - "http://127.0.0.1:18080/ redirects to /Main_Login.asp (ASUS Login)"
  - "e171-ncm: safety timeout, resetting to stock"
  - "169.254.7.2 via 192.168.1.1 dev wlp0s20f3"
---

# `zImage-net` resets after 180 s without `/api/status` `KEEP`; SSH tunnel falls through to ASUS router

## Symptom
**verified:**
1. ~2 min 55 s after booting `zImage-net` via `e171_net_boot.py` and checking only `/api/apps` and `/apps/model-hub/*`, E171 (`3-3.3.2`) disconnected from `0525:a4a2` and rebooted back to `12d1:1436`.
2. While the SSH tunnel `ssh -L 127.0.0.1:18080:169.254.7.2:80 ozx1nano` remained `RUNNING`, opening `http://127.0.0.1:18080/` served `HTTP/1.0 404` / `/Main_Login.asp` (`Server: httpd/3.0`, ASUS router).

## Root Cause
1. `projects/e171-net/e171-hsusb-ncm.c` defines `#define SAFETY_TIMEOUT_S 180U`. `ctl_net("KEEP\n")` is only triggered inside `e171-httpd.c` on the first authenticated `GET /api/status` or `GET /api/diag` (not on `/api/apps` or static assets).
2. When `usb0` (`169.254.7.2`) disappears, `ozx1nano` has no link-local route for `169.254.7.2` and falls back to default gateway `192.168.1.1` (LAN router), answering TCP `:80` cleanly.

## Fix / Prevention
1. Immediately after booting `zImage-net` for interactive use, call authenticated `GET /api/status` (or `GET /api/diag`) to arm `KEEP`.
2. When debugging tunnel weirdness (`Main_Login.asp`, `404 httpd/3.0`), run `lsusb | grep -E '12d1|0525'` and `ip route get 169.254.7.2` on `ozx1nano` before debugging `ssh`.
