# Hardware Reference — Huawei E171 (`CD1E153M` / `MSM6290`)

Verified on the dedicated test unit (`3-3.3.2`, stock FW `11.126.85.01.143`).
Do **not** assume identical addresses or pins on other hardware revisions (`E171`
revisions with different PCB/SoC exist).

## Core & Memory

| Item | Value | Verification |
|---|---|---|
| PCB / Board | `CD1E153M VER A RF` | Marking + `AT^HWVER="CD1E153M"` |
| SoC | Qualcomm `MSM6290` | Owner die marking (`M62xx-OEMSBL`) |
| CPU | `ARM926EJ-S` r0p5 (`ARMv5TEJ`) | `MIDR=0x41069265` |
| Caches | 32 KiB I-cache + 32 KiB D-cache (VIVT, 4-way, 32 B line) | `CTR=0x1d192192` |
| ITCM / DTCM | **None** | `TCM=0x00000000` |
| ARMv5TE DSP | Present (`SMLABB`/`SMLATT`/`SMULBB`/`QADD`/`QDADD`) | **`2.23×`** speedup (`145 → 65 ms` on 2M MAC) |
| Jazelle DBX | Present (`BXJ` does not trap) | `JIDR=0x64100004` |
| SDRAM | 32 MiB (`0x00000000..0x01ffffff`) | DMSS `MEMQ` + Linux `~22 MiB` free |
| Internal NAND | Hynix 1 Gbit (128 MiB) ×8 1.8V SLC | `NAND_READ_ID=0x0015ada1` (`0x60000320`) |
| microSD | 2 GiB `SU02G` test card (`ext3`, `LABEL="e171-root"`) | Mounted `ro,noload` at `/dev/mmcblk0` |

## Verified MMIO Map (Physical)

| Peripheral | Base | Key Registers / Notes |
|---|---|---|
| `HAL_PIC_V1` (VIC) | `0x80000400` | Bank 1 `0x404`/`0x434`/`0x478`; **do NOT read `0x49c`** (`IRQ_VEC_RD` latches in-service — see [`E171-001`](../kb/lessons/E171-001-msm6290-irq-vec-rd-latches-in-service.md)) |
| `GPIO` / `TLMM` | `0x80000900` | Bank 4 (`GPIO 67..98`): `OUT=0x908`, `OE=0x918`, `IN=0x93c`; **`GPIO 83` = `bit 16` = `VREG_MMC`** |
| `HSUSB0` (active) | `0x80002000` | ChipIdea `tdi_4x`, `ID=0x0042fa05`, `HWDEVICE=0x21` (16 EP), `USBMODE=0x1a`, `PORTSC1=0x88000205` (ULPI, HS) |
| `HSUSB1` (inactive) | `0x80003000` | `HWDEVICE=0x09` (4 EP) |
| Timer & WDT | `0x80005400` | `0x5408` (32768 Hz counter), **`0x540c = 1` (WDT pet, `~390 ms` timeout in `OEMSBL`!)** |
| `SDCC0` | — | `TLMM` group `0xb`, `sdc1_clk[5]` (`16 MHz`, `md=0x0002fff0 ns=0xfff20114`) |
| `EBI2_NAND_CTLR_A` | `0x60000000` | `+0x304` SW cmd/addr, `+0x308` status (`0x40` busy, `0x20` ready), `+0x320` ID |

## RAM Map Used for Linux Boot

| Range | Purpose |
|---|---|
| `0x00000000..0x001fffff` | `OEMSBL`, vectors, `ENDPTLISTADDR` (`0x000da000`), preserved |
| `0x00200000..0x01dfffff` | Linux 6.1.119 SDRAM (`28 MiB` node) |
| `0x01000000` | `boot_stub.bin` (328 B trampoline) |
| `0x01200000` | `zImage` upload region |
| `0x01f00000..0x01f0ffff` | `PMEM` (`no-map`, preserved across soft return) |
| `0x01f10000..0x01f1ffff` | `e171log` ring console buffer (`no-map`) |
| `0x01f20000..0x01f23fff` | Uncached ChipIdea USB DMA window (`ioremap`) |
| `0x01f80000..0x01f8ffff` | FDT / DTB (`no-map`) |
