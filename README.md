# Linux 6.1.119 on Huawei E171 (`CD1E153M` / `MSM6290`)

Boot and run mainline **Linux 6.1.119** (`armv5tejl`) with **BusyBox 1.36.1**
on a **Huawei E171** 3G USB dongle (`CD1E153M VER A RF`, Qualcomm `MSM6290`,
32 MiB SDRAM, 128 MiB Hynix SLC NAND, microSD slot).

## What Works Right Now (Verified on Live Hardware)

- **Linux 6.1.119 kernel** (`allnoconfig` + `LZO` + `SLOB`, `~22 MiB` free RAM)
  with 100 Hz timer, `32768 Hz` clocksource, and `~390 ms` `OEMSBL` WDT handling.
- **BusyBox 1.36.1 rootfs on microSD** (`e171-root`, `ext3`, `ro,noload`) booted
  directly from `/dev/mmcblk0` using a `3.2 KiB` initramfs launcher (`sha256sum`
  verified bit-for-bit against host build).
- **Live bidirectional USB console (`CDC ACM`)** via the onboard ChipIdea
  `tdi_4x` controller (`HSUSB0 @ 0x80002000`, `0525:a4a7` → `/dev/ttyACM*`, no
  `sudo` needed): `PING`, `UNAME`, `ECHO`, `QUIT` + automatic 4 s WDT reset
  back to stock `12d1:1436`.
- **Verified hardware capabilities**: `ARMv5TE DSP` (`2.23×` speedup on
  `SMLABB`/`SMLATT`, `~32 MMAC/s`), `Jazelle DBX` present (`JIDR=0x64100004`),
  passive `Hynix` NAND ID (`0x0015ada1`), no `ITCM`/`DTCM` (`TCM=0`).

## Safety Notice

- Tested **only** on **`CD1E153M VER A RF`** (`MSM6290`, FW `11.126.85.01.143`).
  Other Huawei E171 PCB revisions may differ — verify `AT^HWVER="CD1E153M"` and
  exact sysfs USB path before running anything.
- **Never write or erase internal NAND** before completing and verifying a full
  read-only 128 MiB NAND backup (see [`docs/BACKUP_AND_RECOVERY.md`](docs/BACKUP_AND_RECOVERY.md),
  [Issue #13](https://github.com/ozand/huawei-e171/issues/13)).
- All RAM-boot guides keep `PBL`, `QCSBL`, `OEMSBL`, `EFS2`/NV, and `DMSS`
  (`12d1:1001`) recovery untouched.

## Quick Start

1. Read hardware limits: [`docs/HARDWARE.md`](docs/HARDWARE.md).
2. Follow the step-by-step RAM + microSD + live USB guide: [`docs/INSTALL.md`](docs/INSTALL.md).
3. Backup & recovery status (prerequisite for persistent NAND install):
   [`docs/BACKUP_AND_RECOVERY.md`](docs/BACKUP_AND_RECOVERY.md).

## Roadmap

- [x] RAM bring-up Stages 1–4 (`#1`–`#7`): marker, Linux 6.1.119, microSD RO, `AF_UNIX` health service.
- [x] Stage 5 (`#8`–`#11` + `sdroot`): ARMv5TE DSP/Jazelle, live USB CDC-ACM, BusyBox rootfs from microSD, passive NAND ID.
- [x] User-facing repo reorganization (`#12`).
- [x] Full read-only 128 MiB NAND backup & live `MIBIB` analysis (`#13`, `SHA-256: b0c02e05...25` outside git).
- [x] `0:AMSS` feasibility checked & closed as **dual-mode Variant A** (`#14`, keep stock `0:AMSS` for `AT`/`DIAG`, RAM-boot Linux).
- [x] `projects/` portfolio (`#15` `tinybot`, `#16` `kissfft-dsp`, `#17` `diag-telemetry`, `#18` `cardputer-sidecar`).

## Repository Map

### User Guide & Reference
- [`docs/INSTALL.md`](docs/INSTALL.md) — reproducible build, microSD rootfs, RAM boot, live USB CDC-ACM.
- [`docs/HARDWARE.md`](docs/HARDWARE.md) — verified `MSM6290` / `CD1E153M` MMIO & RAM map.
- [`docs/BACKUP_AND_RECOVERY.md`](docs/BACKUP_AND_RECOVERY.md) — mandatory NAND backup & recovery rules.
- [`docs/IDEAS.md`](docs/IDEAS.md) — roadmap ideas, links (`ARMv5TE` DSP, `CDC ACM`, `AT`/`DIAG`), and NAND vs RAM-boot trade-offs.
- [`docs/adr/INDEX.md`](docs/adr/INDEX.md) — Architecture Decision Records (`ADR-001` dual-mode RAM-boot, `ADR-002` E171 runtimes first).
- [`projects/README.md`](projects/README.md) — runnable projects (`tinybot`, `kissfft-dsp`, `diag-telemetry`, `cardputer-sidecar`, `rust-armv5te`).
- [`scripts/README.md`](scripts/README.md) — index of build, boot, rootfs, USB, and test scripts.
- [`kb/README.md`](kb/README.md) — project OKF lessons (`E171-001`..`E171-006`).
- [`skills/embedded-linux-bringup/SKILL.md`](skills/embedded-linux-bringup/SKILL.md) — reusable bring-up skill.

### Research & Provenance
- [`docs/RESEARCH.md`](docs/RESEARCH.md) — full chronological engineering log & measurements.
- [`TODO.md`](TODO.md) — original staged acceptance plan and outcomes.
- [`.research/embedded-boot-methods/BRIEF.md`](.research/embedded-boot-methods/BRIEF.md) — comparative embedded boot research.
- [`context/sources/README.md`](context/sources/README.md) — source registry (raw binaries live outside git).
