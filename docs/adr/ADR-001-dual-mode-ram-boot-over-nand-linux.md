# ADR-001: Keep stock `0:AMSS` on NAND and boot Linux via RAM only (dual-mode)

**Status**: Accepted — Implemented
**Date**: 2026-12-28
**Authors**: ozand, Antigravity (recorded retroactively after `#14`)
**Supersedes**: None
**Related**: `#13`, `#14`, `KB E171-007`

## Context
Huawei E171 (`CD1E153M VER A RF`, single-core `MSM6290`) runs stock `0:AMSS`
(`14.64 MiB` of radio/DSP stack for `QDSP4000`, `RTR6285`, `WCDMA`/`GSM`, `AT`/`DIAG`).
Static analysis of `02_QCSBL.bin` and live RAM probes (`#14`) showed that `QCSBL`
has no USB/GPIO/DLOAD fallback to `OEMSBL`: any boot error spins in `0x164..0x1a4`
petting WDT `0x8000540c`. Full read-only `128 MiB` NAND backup exists off-git (`#13`).

## Decision
Operate the E171 in **dual-mode**: leave internal NAND (`0:AMSS`, `EFS2`, `QCSBL`,
`OEMSBL`) unmodified, and run `Linux 6.1.119` exclusively via `DMSS` RAM-boot.
Non-goal: flashing Linux into `0:AMSS` or overwriting `EFS2`/NV partitions.

## Alternatives Considered
- **Flash Linux into `0:AMSS` NAND:** gives standalone 5 V boot without a host,
  but removes the `2G/3G` `AT`/`DIAG` modem stack and carries high brick risk
  requiring Test Point / UART / JTAG recovery (rejected).

## Consequences
- *What gets easier:* zero brick risk; instant switch back to `AT`/`DIAG` (`12d1:1436`) via WDT reset.
- *What gets harder:* every Linux session requires `~2 min` `DMSS` RAM upload from a host.
- *What does not change:* `microSD` (`ext3`) rootfs, `USB CDC ACM`, `ARMv5TE` DSP, `~21 MiB` free RAM.

## Test Contract
| Claim in Decision | Test | Currently |
|---|---|---|
| Full read-only NAND backup verified off-git | `#13` (`b0c02e05...25`, 4 MiB double-read) | passing |
| `02_QCSBL.bin` has no software `OEMSBL` fallback | `#14` / `KB E171-007` disassembly | passing |
| Clean WDT reboot returns E171 to stock `12d1:1436` | `scripts/stage6/test_stage6_ram.py`, `projects/rust-armv5te/test_rust_ram.py` | passing |

## References
- [BACKUP_AND_RECOVERY.md](../BACKUP_AND_RECOVERY.md), [IDEAS.md](../IDEAS.md)
- GitHub issues `#13`, `#14`; `kb/lessons/E171-007-qcsbl-no-oemsbl-fallback-and-clk21-mask.md`
