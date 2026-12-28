---
id: E171-002
workspace_kb_ref: KB-1127
title: "Linux 6.1 ARM32 allnoconfig: legacy SYS_NANOSLEEP (162) returns without sleeping; use SYS_CLOCK_NANOSLEEP_TIME64 (407)"
category: runtime
tags: [linux-6.1, arm32, armv5, allnoconfig, nanosleep, time64, syscall, freestanding, init]
severity: medium
status: active
created: 2026-12-27
updated: 2026-12-27
environment:
  os: Linux 6.1.119 (ARMv5TEJ, allnoconfig)
  shell: any
  tools: [arm-linux-gnueabi-gcc]
error_signatures:
  - "SYS_NANOSLEEP (162) returns immediately with UPTIME_T0 == UPTIME_T1"
  - "freestanding ARM EABI /init skips sleep on Linux 6.1"
---

# Linux 6.1 ARM32 allnoconfig: legacy SYS_NANOSLEEP (162) returns without sleeping; use SYS_CLOCK_NANOSLEEP_TIME64 (407)

## Symptom
**verified:** A freestanding ARM EABI `/init` binary compiled without libc running on a minimal Linux 6.1.119 (`allnoconfig`, no `CONFIG_COMPAT_32BIT_TIME`) calls legacy `SYS_NANOSLEEP` (`162`) for 500 ms and returns immediately; `/proc/uptime` and `/proc/interrupts` show zero elapsed time (`0.22 -> 0.22`, `IRQ 22 -> 22`).

## Root Cause
**verified:** `allnoconfig` omits `CONFIG_COMPAT_32BIT_TIME` (32-bit `time_t` compatibility syscalls). On Linux 6.1 ARM32 without `CONFIG_COMPAT_32BIT_TIME`, `SYS_NANOSLEEP` (`162`) is unavailable and returns `-ENOSYS` immediately.

## Why Not Obvious
When a freestanding `/init` ignores syscall return values, a skipped `nanosleep` looks identical to a frozen timer interrupt, wasting debugging time on IRQ/clocksource layers.

## Detection
- Compare `/proc/uptime` before and after sleep alongside `/proc/interrupts`.
- Check syscall return values in freestanding `/init` and check `CONFIG_COMPAT_32BIT_TIME` in `.config`.

## Resolution
- Switch to `SYS_CLOCK_NANOSLEEP_TIME64` (syscall `407`) with `struct ts64 { long long sec; long long nsec; }` and `CLOCK_MONOTONIC` (`1`).
- **verified:** On Huawei E171 (`huawei-e171` commit `16f3da3`), switching from `162` to `407` produced `UPTIME_T0: 0.22 0.00` -> `UPTIME_T1: 0.72 0.50` and `IRQ_T0: 22` -> `IRQ_T1: 73` (`+51` ticks at 100 Hz, `Err: 0`).

## Prevention
- In freestanding ARM32 Linux 5.1+/6.x `init` binaries, use `*_time64` syscalls (`403..423`) or explicitly enable `CONFIG_COMPAT_32BIT_TIME`.
- Never silently discard return values of `sleep`/`mount`/`ioctl` syscalls during bring-up.

## Examples
### Bad
```c
struct ts { long sec, nsec; } delay = { 0, 500000000L };
sc3(162 /* SYS_NANOSLEEP */, (long)&delay, 0, 0);
```

### Good
```c
struct ts64 { long long sec, nsec; } delay = { 0, 500000000LL };
sc5(407 /* SYS_CLOCK_NANOSLEEP_TIME64 */, 1 /* CLOCK_MONOTONIC */, 0, (long)&delay, 0, 0);
```

## Related
- `KB-1126`
- `huawei-e171` `scripts/stage2/e171-init.c`
