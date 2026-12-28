---
id: E171-004
workspace_kb_ref: KB-1129
title: "MSM6290 OEMSBL hardware watchdog (~390 ms) resets target during Linux zImage LZO decompression"
category: runtime
tags: [msm6290, oemsbl, watchdog, wdt, lzo, zimage, decompression, arm926, embedded]
severity: high
status: active
created: 2026-12-28
updated: 2026-12-28
environment:
  os: Linux 6.1.119 (ARM926EJ-S, ARMv5TE)
  shell: bare-metal / initramfs
  tools: [arm-linux-gnueabi-gcc, KERNEL_LZO, e171_dmss.py]
error_signatures:
  - "OSError: [Errno 5] Input/output error"
  - "dt = 12773"
  - "no DMSS response after trigger"
---

# MSM6290 OEMSBL hardware watchdog (~390 ms) resets target during Linux zImage LZO decompression

## Symptom
**measured:** Larger ARMv5 `Linux 6.1.119` `zImage` builds (`MMC_BLOCK`, `EXT2_FS`, `EXT4_FS`, or `GZIP` compression) silently reset during boot, causing DMSS `NOP`/`MEM_READ` probes to fail with `OSError: [Errno 5] Input/output error` (or `no DMSS response after trigger`) and dropping the modem back to `12d1:1436`.

## Root Cause
**measured:** The Qualcomm MSM6290 `OEMSBL` on Huawei E171 (`CD1E153M`) leaves a hardware watchdog armed with an approximately `~390 ms` timeout that is cleared by writing `1` to `0x8000540c`. Unpatched `LZO` decompression of `zImage` alone consumed almost the entire budget before `e171_tmr_init()` ran:
- `M013` (checkpoint before `memblock_free_all()`): `dt = 12606` ticks at `32768 Hz` (`384.7 ms`, survived).
- `M011` (after `free(0x004e5c28, 0x01400000)`): `dt = 12773` ticks (`389.8 ms`, survived).
- `M012` (after `free(0x004e5c28, 0x01800000)`): hard WDT reset (`Errno 5`).

## Why Not Obvious
Because smaller `Stage 2` `LZO` builds finished just under `~390 ms`, adding `MMC_BLOCK`/`EXT4_FS` looked like a memory corruption or `memblock_free_all()` overlap bug until the live `32768 Hz` timer (`0x80005408`) delta was measured.

## Detection
- **measured:** Record the `32768 Hz` hardware timer delta (`t1 - t0` from stub entry to checkpoint) on the very first early reset after jumping to `zImage`; if failures cluster around `~385–390 ms`, suspect an un-petted bootloader watchdog before bisecting RAM ranges or drivers.

## Resolution
- **verified:** Pet the MSM6290 watchdog register (`*(volatile unsigned int *)0x8000540cUL = 1U;`) in two places (applied reproducibly by `huawei-e171/scripts/stage4/build_stage4.sh`):
  1. `arch/arm/boot/compressed/misc.c` immediately before `putstr("Uncompressing Linux...");` (before/after `do_decompress()`).
  2. `lib/decompress_unlzo.c` guarded by `#ifdef PREBOOT` inside the block decompression loop (`\t\ttmp = dst_len;\n`).
- **verified:** After adding the WDT pet, `zImage` (`1,981,024 B`, `MMC_BLOCK` + `EXT4_FS` + `NET`/`UNIX`) booted reliably into PID 1 (`STAGE3_OK=1 STAGE4_OK=1`, `UPTIME: 0.82 0.37`).

## Prevention
- Pet the hardware watchdog during stub upload, decompression, and early bring-up until continuous kernel timer IRQs are active.
- Always measure live hardware timer deltas at early boot checkpoints before bisecting `memblock` or peripheral subsystems.

## Examples
### Bad
```c
/* No watchdog pet during zImage decompression on MSM6290 (~390 ms WDT). */
putstr("Uncompressing Linux...");
```

### Good
```c
/* arch/arm/boot/compressed/misc.c */
*(volatile unsigned int *)0x8000540cUL = 1U; /* e171 MSM6290 WDT pet */
putstr("Uncompressing Linux...");

/* lib/decompress_unlzo.c (inside block loop) */
#ifdef PREBOOT
*(volatile unsigned int *)0x8000540cUL = 1U; /* e171 MSM6290 WDT pet */
#endif
```

## Related
- `KB-1126` (MSM6290 `IRQ_VEC_RD` in-service latching)
- `KB-1128` (USB DMSS `ttyUSB` binding and `EAGAIN` retry)
- `huawei-e171/docs/RESEARCH.md` (commit `b9f309e`, lines 791–802)
- `huawei-e171/scripts/stage4/build_stage4.sh`
