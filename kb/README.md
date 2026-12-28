# Huawei E171 Project Knowledge Base (`kb/`)

Project-scoped OKF knowledge base for **Huawei E171 (`CD1E153M`, Qualcomm `MSM6290`)**
and embedded Linux bring-up lessons. Keeping device-specific lessons here keeps
them versioned alongside the scripts and independent of the shared workspace KB
(`T:/Code/.workspace-kb`).

## Topics

- [`topics/embedded-boot-evidence.md`](./topics/embedded-boot-evidence.md) — distinguishing board descriptions from verified execution and peripheral tests.

## Lessons (`lessons/`)

| ID | Title | Shared KB ref |
|---|---|---|
| `E171-001` | [`MSM6290 IRQ_VEC_RD (0x8000049c) latches in-service`](lessons/E171-001-msm6290-irq-vec-rd-latches-in-service.md) | `KB-1126` |
| `E171-002` | [`Linux 6.1 ARM32 allnoconfig: use SYS_CLOCK_NANOSLEEP_TIME64 (407)`](lessons/E171-002-linux-arm32-allnoconfig-nanosleep-time64.md) | `KB-1127` |
| `E171-003` | [`USB DMSS: wait for ttyUSB binding and retry EBUSY/EAGAIN/empty reads`](lessons/E171-003-usb-dmss-tty-bind-and-eagain-retry.md) | `KB-1128` |
| `E171-004` | [`MSM6290 OEMSBL ~390 ms WDT resets target during LZO decompression`](lessons/E171-004-msm6290-oemsbl-wdt-lzo-decompress.md) | `KB-1129` |
| `E171-005` | [`ChipIdea tdi_4x HSUSB0 live CDC-ACM enumeration and DMA gotchas`](lessons/E171-005-chipidea-tdi4x-hsusb-live-cdc-acm.md) | — |
| `E171-006` | [`Safe userspace CP14/Jazelle probe and no-sudo ext3 rootfs packaging`](lessons/E171-006-userspace-cp14-probe-and-nosudo-ext3-rootfs.md) | — |
| `E171-007` | [`MSM6290 QCSBL has no OEMSBL fallback; clk ID 21 mask & integrated ULPI PHY`](lessons/E171-007-qcsbl-no-oemsbl-fallback-and-clk21-mask.md) | — |
| `E171-008` | [`mini_jvm on ARMv5TE: unaligned field ldr rotation, java_debug=1 NULL deref, and sync GC`](lessons/E171-008-minijvm-armv5te-alignment-and-sync-gc.md) | — |
