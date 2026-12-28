---
id: E171-003
workspace_kb_ref: KB-1128
title: "USB DMSS/modem bring-up: wait for ttyUSB interface binding and retry transient empty reads and EAGAIN"
category: tooling
tags: [usb, dmss, serial, ttyusb, modemmanager, eagain, embedded, python]
severity: medium
status: active
created: 2026-12-27
updated: 2026-12-27
environment:
  os: Linux (Fedora 45 host)
  shell: bash
  tools: [Python 3, option, ModemManager]
error_signatures:
  - "RuntimeError: Expected 1 ttyUSB on if2, got []"
  - "RuntimeError: verify fail @+0x0: exp=... got="
  - "struct.error: unpack requires a buffer of 4 bytes"
  - "BlockingIOError: [Errno 11] Resource temporarily unavailable"
---

# USB DMSS/modem bring-up: wait for ttyUSB interface binding and retry transient empty reads and EAGAIN

## Symptom
**verified:** Immediately after a USB modem mode switch (`12d1:1436 <-> 12d1:1001`) or during large DMSS `MEM_READ` verification bursts, host Python scripts fail sporadically with `Expected 1 ttyUSB on if2, got []`, empty `mread()` replies (`got=`), `unpack requires a buffer of 4 bytes`, `EBUSY` (ModemManager probing), or `BlockingIOError: [Errno 11]` on `O_NONBLOCK` serial reads.

## Root Cause
**verified:** (1) `sysfs` exposes `idVendor`/`idProduct` before the kernel `option` driver finishes attaching `ttyUSB*` child nodes. (2) ModemManager briefly opens newly enumerated serial ports. (3) Non-blocking `os.read()` and single-shot DMSS `0x12` reads fail on transient empty responses or `EAGAIN` even when the device is healthy.

## Why Not Obvious
The script passes on most runs, so a single missing retry aborts a 60-second RAM upload or reports a false hardware failure.

## Detection
- Watch for empty hex output (`got=`), `struct.error` on `mread(...)[:4]`, `if2, got []` right after VID:PID flips, or `Errno 11` on `AT^HWVER`.

## Resolution
- **verified:** Wait for both the sysfs VID:PID match **and** the target `ifN/ttyUSB*` node (plus a retry loop on `open()` for transient `EBUSY`).
- Build bounded retries (e.g. 4 attempts with `0.1 s` backoff) directly into `mread()` rather than only around one caller.
- Catch `BlockingIOError` inside `select()` loops until the full response (`OK`) or deadline arrives.
- **verified:** After adding `tries=4` inside `mread()` in `huawei-e171/scripts/stage2/run_stage2.py` (commit `16f3da3`), multi-boot uploads and verifications completed reliably.

## Prevention
- Centralize `wait_for_tty(usb_path, vidpid, iface)`, `open_wait(tty)`, and retrying `mread()` in one shared helper module; avoid copying single-shot inline snippets.
- Always gate device access by exact sysfs USB path and hardware ID (`AT^HWVER`), never by `/dev/ttyUSB*` name alone (re-enumeration shifts device numbers).

## Examples
### Bad
```python
raw = D.transact(fd, pkt, 1.5)
fr = D.hdlc_decode(raw)
return fr[0][7:] if fr else b""
```

### Good
```python
for _ in range(tries):
    raw = D.transact(fd, pkt, 1.5)
    fr = D.hdlc_decode(raw)
    if fr and len(fr[0]) >= 7:
        return fr[0][7 : 7 + struct.unpack(">H", fr[0][5:7])[0]]
    time.sleep(0.1)
return b""
```

## Related
- `KB-0035`
- `huawei-e171` `scripts/stage2/run_stage2.py`
