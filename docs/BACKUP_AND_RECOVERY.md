# Backup & Recovery — Huawei E171 (`CD1E153M`)

## Mandatory Rule Before Any NAND Write

> **Never** erase or write internal NAND without a complete, double-read
> verified read-only backup of the live device's own 128 MiB Hynix SLC NAND
> (`ID=0x0015ada1`) stored **outside git** (`~/.cache/e171-backup/`, `chmod 700`).
> Never commit raw NAND dumps, `EFS2`/NV, IMEI/RF calibration, or stock firmware.

## Completed Full Read-Only Backup (Verified 2026-12-28, Issue `#13`)

- **Tool:** [`scripts/backup/e171-nand-backup.c`](../scripts/backup/e171-nand-backup.c)
  (zero write/erase opcodes; uses `OEMSBL`'s `CMD=1` read sequence on
  `0x60000300 = page_idx << 9`, `VIC 0x80000488 & 2`),
  [`scripts/backup/build_nand_backup.sh`](../scripts/backup/build_nand_backup.sh),
  [`scripts/backup/dump_nand_host.py`](../scripts/backup/dump_nand_host.py).
- **Host path (outside git):** `/home/ozand/.cache/e171-backup/` (`chmod 700`).
- **Full image:** `e171_nand_128m.bin` (`134,217,728 B`, `728.7 KiB/s`, `fail=0`)
  - `SHA-256`: `b0c02e05fdda68f40008b0bc2035d1c4f789cedac19f8e1209d4f6543a74b325`
- **4 MiB double-read verification (`e171_boot_4m_verify.bin`):** **`match=True`**
  - `SHA-256`: `0eb7f87eb3a9fc7fd04ded0f0f5fd5b0d49c4714ba6d4590ce28469225b4093b`
- **Contiguity check:** `OEMSBL` entry @ `0x00282000`, next `2 KiB` page matches
  reference `E173Update` `OEMSBL` @ `0x2000` (`65,536 / 65,536` bytes matched).
- **All 10 partitions extracted** alongside `manifest.sha256`.

## Live `MIBIB v3` Partition Table (`CD1E153M`)

| # | Partition | Blocks (`128 KiB`) | Range | Size | Policy |
|---|---|---|---|---|---|
| 0 | `0:MIBIB` | `0..9` | `0x00000000..0x00140000` | `1,280 KiB` | **DO NOT TOUCH** |
| 1 | `0:SIM_SECURE` | `10..15` | `0x00140000..0x00200000` | `768 KiB` | **DO NOT TOUCH** |
| 2 | `0:QCSBL` | `16..19` | `0x00200000..0x00280000` | `512 KiB` | **DO NOT TOUCH** |
| 3 | `0:OEMSBL1` | `20..25` | `0x00280000..0x00340000` | `768 KiB` | **DO NOT TOUCH** (`DMSS` recovery) |
| 4 | `0:OEMSBL2` | `26..31` | `0x00340000..0x00400000` | `768 KiB` | **DO NOT TOUCH** (identical copy) |
| 5 | `0:AMSS` | `32..165` | `0x00400000..0x014c0000` | `17,152 KiB` | Plain ARM ELF (`entry=0xf0000000`, `paddr=0x00100000`) |
| 6 | `0:FOTA` | `166..167` | `0x014c0000..0x01500000` | `256 KiB` | Leave untouched |
| 7 | `0:EFS2` | `168..219` | `0x01500000..0x01b80000` | `6,656 KiB` | **DO NOT TOUCH** (NV / RF / modem state) |
| 8 | `0:MMC` | `220..1005` | `0x01b80000..0x07dc0000` | `100,608 KiB` | Internal virtual CD (`~100 MiB`) |
| 9 | `0:OEMINFO` | `1006..1022` | `0x07dc0000..0x07fe0000` | `2,176 KiB` | **DO NOT TOUCH** (IMEI / board info) |

## Recovery Path

- `PBL`, `QCSBL`, `OEMSBL1`, and `OEMSBL2` stay untouched.
- `0:AMSS` can be restored from `partitions/05_AMSS.bin`
  (`sha256: 54f7e0507ce470a83c55e47d114f97d50729de57bc630bb505d475efc0a7ed4f`).
- `0:OEMSBL1` and `0:OEMSBL2` are identical
  (`5c696f79f6c02d326cb8d8ec19b91ec62cd24ec239f937d503dfe7c69d36e142`).
- Next step: persistent Linux ELF boot in `0:AMSS` ([Issue #14](https://github.com/ozand/huawei-e171/issues/14)).

## Stage 6 Pre-Flash Findings (Issue `#14`, ZERO NAND Writes)

- **`02_QCSBL.bin` loader rules (verified):**
  - Live `boot_feature_cfg` ID 4 (`0x8000551c` bit 10) is `0` (`0x80005518=0`, `0x8000551c=0`, verified against ticking `0x80005408=0x9881` and `0x80005514=1`): `qcsbl_auth.c` skips signature verification.
  - ELF check (`0x919c`, `0x7bb8`, `0x7e0c`) requires `EI_CLASS=1`, `EI_VERSION=1`, **`e_shoff=0`**, a `PT_LOAD` matching `e_entry`, and a `PH[hash]` (`0x02200004`, 20-byte SHA-1 per segment) if `[fp, #20]` is set.
  - `e171-linux-amss.elf` (`1.91 MiB`, `16 / 134` blocks, `SHA-256: c6e49c5b...8423`) passes all `QCSBL` checks.
- **Stage 6 RAM test (`test_stage6_ram.py`, verified live):**
  - `e171_nand_stub.bin` booted from `0x00100000`; persistent `0525:a4a7` (`/dev/ttyACM1`) responded to `PING`, `UNAME`, `ECHO`, `SDSTAT` (`READY`), `ULPI`, `AMSS_INFO`, `AMSS_READ_PAGE 2048` (`CRC32=0x7c384ba0`, exact match to `05_AMSS.bin[0:2048]`), `SH` (BusyBox off microSD, `22,020 kB` free), refused `AMSS_ERASE 31/166` (`ERR_BOUNDS`) and `32` (`ERR_DISARMED`), and returned cleanly to `12d1:1436`.
- **Why `0:AMSS` is NOT flashed yet:**
  - `QCSBL` does **not** initialize `HSUSB0`, `ULPI PHY`, `SDCC0`, or `VREG_MMC` (`GPIO 83`); `e171_hsusb_cold_init()` is compiled but untested on a cold boot (`COLD=0` in RAM test).
  - No cold-boot hardware trigger into `0:OEMSBL` (`DMSS`) has been verified yet — writing `0:AMSS` without a verified recovery trigger risks needing UART/JTAG soldering.
