---
id: E171-006
title: "Safe userspace CP14/Jazelle probe, no-sudo ext3 rootfs packaging, and DMSS path safety"
category: tooling
tags: [arm926, cp14, cp15, jazelle, sigill, busybox, mke2fs, ext3, usb, safety]
severity: medium
status: active
created: 2026-12-28
updated: 2026-12-28
environment:
  os: Linux 6.1.119 (ARM926EJ-S) / Fedora 45 host
error_signatures:
  - "fatal error: bits/libc-header-start.h: No such file or directory"
  - "bzip2 is not installed"
  - "RuntimeError: 3-3.3.1.2.4 is 0fcf:1008, expected 12d1:1001"
---

# Safe userspace CP14/Jazelle probe, no-sudo ext3 rootfs packaging, and DMSS path safety

## Symptom
**verified:**
1. Reading unsupported CP15 `ID_PFR0` (`mrc p15, 0, r0, c0, c1, 0`) in kernel mode hung the E171 (`devnum=80`, `EAGAIN` on USB) while the 100 Hz timer kept petting WDT.
2. Building `BusyBox 1.36.1` in `localhost/e171-linux-build:1` failed with missing `bits/libc-header-start.h` (bare kernel toolchain, no `armel` libc) and missing `bzip2` (`scripts/mkconfigs`).
3. Running `e171_dmss.py reset` without overriding `TARGET_USB` hit the stale default path `3-3.3.1.2.4` (now holding ANT stick `0fcf:1008`), which the sysfs guard safely refused.

## Resolution
- **verified (CP14/Jazelle):** Probe uncertain coprocessor registers in a forked userspace child (`SYS_CLONE` + `SYS_PIPE` + `SYS_WAIT4`) so `SIGILL` kills only the child. On E171, `mrc p14, 7, r0, c0, c0, 0` returned `JAZELLE_JIDR=0x64100004` (`WAITSTAT=0`) and `bxj r12` executed cleanly (`scripts/stage5/e171-dsp-test.c`).
- **verified (BusyBox & ext3 without sudo):** Use a tiny derived image (`scripts/stage5/Dockerfile.busybox` adding `libc6-dev-armel-cross bzip2`), edit `.config` keys in place (avoid duplicate `SH_IS_ASH`/`SH_IS_NONE` lines), and pack the `ext3` image inside the container using `mke2fs -t ext3 -L e171-root -d <tree> -F <img>` (zero `sudo` or loop mount).
- **verified (DMSS path safety):** Always pass `E171_USB=3-3.3.2` / `D.TARGET_USB = "3-3.3.2"` explicitly (as `run_stage2.py` does) and keep sysfs VID:PID + `AT^HWVER="CD1E153M"` checks mandatory.

## Prevention
- Never run unverified `mrc` instructions in kernel context without `__ex_table` fixups.
- Never write to `/dev/sdb` autonomously when `sudo` requires a password; ship a guarded owner script (`scripts/stage5/write_microsd_rootfs.sh`).
