# Backup & Recovery — Huawei E171 (`CD1E153M`)

## Mandatory Rule Before Any NAND Write

> **Never** erase or write internal NAND until you hold a complete, double-read
> verified read-only backup of the live device's own 128 MiB Hynix SLC NAND
> (`ID=0x0015ada1`) stored **outside git** (e.g., `~/.cache/e171-backup/`,
> `chmod 700`). Never commit raw NAND dumps, `EFS2`/NV, IMEI/RF calibration, or
> stock firmware to git.

## What Must Be Backed Up

1. Full raw 128 MiB NAND image (`65,536 × 2,048 B` pages) + spare/OOB where readable.
2. Live `MIBIB` partition table (`0xaa73ee55` `0x55ee73aa`).
3. Boot chain partitions: `QCSBL`, `OEMSBL`, `AMSS`.
4. Calibration & modem state: `EFS2` / NV / RF calibration (required to restore
   working modem/cellular functionality or use the modem from Linux).
5. `manifest.sha256` with double-read verification on critical boot/partition blocks.

## Status

- Read-only `NAND_READ_ID` verified on live E171: `0x0015ada1` (Hynix 1 Gbit / 128 MiB ×8 1.8V SLC, `0x60000320`, status `+0x308=0x00017020` Ready).
- Full read-only backup script & live `MIBIB` decoding: tracked in [Issue #13](https://github.com/ozand/huawei-e171/issues/13).
- Persistent NAND Linux boot (preserving `PBL`, `QCSBL`, `OEMSBL`, `EFS2`): tracked in [Issue #14](https://github.com/ozand/huawei-e171/issues/14).

## Recovery Path

While `PBL`, `QCSBL`, and `OEMSBL` remain untouched:
- On normal reset/power-cycle, `OEMSBL` boots into `12d1:1436` (or `12d1:1001` DMSS if no valid OS image / triggered by `DIAG_DLOAD_F 0x3A`).
- DMSS `12d1:1001` stays available for RAM boot and future recovery.
