# `05_AMSS.bin` Static Reverse Engineering (`QDSP4000`, `MDSP`, `RTR6285`, `SMEM/SMD`)

Read-only offline analysis of the backed-up Huawei E171 (`CD1E153M VER A RF` /
Qualcomm `MSM6290`, FW `11.126.85.01.143`) partition
`ozx1nano:/home/ozand/.cache/e171-backup/partitions/05_AMSS.bin` using Python
ELF/literal parsing, `arm-linux-gnueabi-objdump`, and **Ghidra 12.1** headless
decompilation (`ARM:LE:32:v5t`, `-noanalysis`, targeted Thumb disassembly).
No live modem, NAND, `/dev/sdb`, or external devices were touched.

- **Issue:** [`#22`](https://github.com/ozand/huawei-e171/issues/22)
- **File size:** `17,563,648 B` (`0x10c0000`), non-`0xFF` end `15,348,962 B` (`0xea34e2`, `14.64 MiB`)
- **SHA-256 (full):** `54f7e0507ce470a83c55e47d114f97d50729de57bc630bb505d475efc0a7ed4f`
- **SHA-256 (`0x0..0xea34e2`):** `61194ef951f80e9608c3934ebb9103b4cbe77e63f2fd139b015b0bd17c716558`

## Q1 — ELF Layout & Embedded DSP Firmware Images

`05_AMSS.bin` is a **clean, unencrypted ARM32 ELF** (`ET_EXEC`, `EM_ARM`,
`e_entry = 0xf0000000`, `e_phoff = 0x1000`, `e_shoff = 0`, `e_phnum = 21`,
`e_flags = 0x202`).

| Seg | Offset | Virt Addr | Phys Addr | FileSz | MemSz | Fl | Role (observed) |
|---:|---|---|---|---|---|---|---|
| 0 | `0x0008000` | `0xf0000000` | `0x00100000` | `0x001b1c4` | `0x0020d80` | RWX | Entry stub & MMU table (`0xf0019944`) |
| 1 | `0x0024000` | `0xf0024000` | `0x00124000` | `0x0007000` | `0x0007000` | RW- | Boot RW data |
| 2–5 | `0x0030000`.. | `0xb0000000`.. | `0x001b0000`.. | `~0.11 MiB` | `~0.18 MiB` | R-X/RW- | Locked/high-mapped code & data |
| 6 | `0x0059000` | `0xb0400000` | `0x001f0000` | `0x000c424` | `0x0010180` | RWX | Trampoline / helper |
| 7 | `0x0066000` | `0x00207000` | `0x00207000` | `0x0004000` | `0x0004000` | R-X | Vectors / early code |
| 8 | `0x006b000` | `0x0020d000` | `0x0020d000` | `0x00001a4` | `0x0001000` | R-- | QCOM hash segment (`0x02200004`) |
| 9 | `0x006d000` | `0x0020f000` | `0x0020f000` | `0x001b000` | `0x001b000` | R-X | Fast/resident Thumb code (`mdspasync.c`) |
| 10 | `0x0089000` | `0x0022a000` | `0x0022a000` | `0x0342000` | `0x0342000` | R-X | Main code (`3.26 MiB`, `CLK`, `MDSP`, `SBI`) |
| 11 | `0x03cc000` | `0x0056c000` | `0x0056c000` | `0x020e000` | `0x020e000` | R-- | RO data & embedded `MDSP` FW (`2.05 MiB`) |
| 12 | `0x05db000` | `0x0077a000` | `0x0077a000` | `0x07af000` | `0x07af000` | R-X | Main code/RO (`7.68 MiB`, `QDSP`, `RTR6285`) |
| 13–14 | `0x0d8b000`.. | `0x00f29000`.. | `0x00f29000`.. | `1.06 MiB` | `1.06 MiB` | RWX/RW- | `.data` & `MDSP` section descriptors |
| 15–19 | `0x0e9c000`.. | `0x01038000`.. | `0x01038000`.. | `0` | `14.43 MiB` | RW- | `.bss` (`0x01045000..0x01e57000` = `14.07 MiB`) |
| 20 | `0x0ea0000` | `0x0000c000` | `0x00202000` | `0x0003000` | `0x0003000` | RW- | Low-mapped RW (`12 KiB`) |

### Embedded DSP Firmware Catalog

`05_AMSS.bin` embeds firmware for **two distinct DSP cores**:
1. **`MDSP` (GSM/WCDMA/HSDPA Modem DSP, `0x91000000..0x91c00000`)**
   - Section table in `seg14: 0x00f36334..0x00f366cc`: **47 records** of
     `{ 0, 1, word_count, dst_virt, src_va }` (`20 B` each, **`4 B/word`** verified
     by `0x6722f8 - 0x672184 = 0x174 = 0x5d × 4`).
   - Total payload: **`168,372 B` (`164.4 KiB`)**, source VA `0x00672184..0x0069b338`
     (`seg11`), destination PA `0x91400424..0x91813264` (`14` in `0x9140xxxx`,
     `31` in `0x9180xxxx`, `2` in `0x9181xxxx`).
   - Preceded by `70,068 B` of `0xe600` fill (`0x0065b000..0x0066c1b4`); followed by
     descriptors at `0x0069b344..0x0069b8d0` referenced from `mdspext.c` table
     `0x00657fe0`. Largest sections: `0x0068aba4 -> 0x918009b8` (`65.9 KiB`),
     `0x0067ad34 -> 0x91803b94` (`48.6 KiB`).
2. **`QDSP4000` / aDSP (Audio/Vocoder DSP, `0x70000000..0x70c00000`)**
   - Catalog at `seg12: 0x008a29c0..0x008a29dc` (`{ table_va, count }` pairs),
     adjacent to sample-rate table (`8000..48000 Hz`, `0x008a2a84`).
   - Three IRAM vector tables matching `{ 0xfa600000, 2, 0xfa600010, 2, ... }`
     (`0xfa600000 -> phys 0x70800000`, `4 B/word`):
     - `seg12: 0x00a779b8` (file `0x08d89b8`): `31` sections, `7,534` words (`29.4 KiB`).
     - `seg12: 0x00c5b150` (file `0x0abc150`): `43` sections, `7,982` words (`31.2 KiB`).
     - `seg12: 0x00ad33f0` (file `0x09343f0`): `43` sections, `5,770` words (`22.5 KiB`).
   - Two Bank-1 (`0xfa00xxxx -> phys 0x7020xxxx`) tables: `0x00a7792c` (`15` sections,
     payload near `0x00992a5c`) and `0x00d42c3c` (`16` sections, payload near `0x00c5b2a8`).
   - Module/image registry `qdsp_image_info` at `seg12: 0x008a2380` (stride `0x28 = 40 B`;
     slots `0`, `1`, `9` populated).

## Q2 — `SMEM` / `SMD` / `MPROC` Presence & AMSS MMU Map

**Verified NEGATIVE:** `05_AMSS.bin` on single-core `MSM6290` does **not** use
`SMEM`, `SMD`, `SMSM`, `MPROC`, or `ONCRPC` IPC.

| Keyword | Hits | Actual Matches (All False Positives) |
|---|---:|---|
| `mproc` / `oncrpc` | `0` | None |
| `smem` / `SMEM` | `4` | `"SMEM DS"` (`0x005db242`), `"^SMSMEMFULL:..."` (`0x0064734c`), `"gsmem.c"` ×2 |
| `smd_` | `1` | `"al_ser_obex_smd_ioctl: cmd %u not supported"` (`0x00edf838`, OBEX serial) |
| `SMSM` | `1` | Substring of `"^SMSMEMFULL"` (`0x0064734c`) |
| `ssbi` | `0` | None (`MSM6290` uses legacy `SBI`, see Q4) |

Instead, AMSS runs natively on the single `ARM926EJ-S` core and maps MMIO via an
exact 57-entry `(virt, phys)` table at `seg0: 0xf0019944..0xf0019b10`
(cross-checked against `HARDWARE.md`: `0xf9c00300 -> 0x60000300` NAND,
`0xfad00400 -> 0x80000400` VIC, `0xfad05400 -> 0x80005400` TMR/WDT):

| Subsystem | AMSS Virt Range | Phys Range | Key Sub-offsets Observed |
|---|---|---|---|
| `EBI2_NAND` | `0xf9c00000` | `0x60000000` | `+0x300` (65 refs) |
| **`QDSP4000` (aDSP)** | `0xf9e00000..0xfaa00000` | **`0x70000000..0x70c00000`** | `+0x0` B0, `+0x200000` B1, `+0x400000` B2, `+0x800000` IRAM, **`+0xc00000` (`0x70c00000`) CTL** |
| MSM System / Clks / VIC / SBI | `0xfad00000` | **`0x80000000`** | `+0x000` `CLK_REGIME`, `+0x400` `VIC`, `+0x900` `GPIO`, `+0x2000` `HSUSB0`, **`+0x5300` `SBI`**, `+0x5400` `TMR/WDT` |
| Modem Clks / Timers | `0xfb800000..0xfbc00000` | `0x90000000..0x90400000` | **`0x90005000`** (`MDSP` clk gate), `0x90004800`, `0x90005080`, `0x90005800` |
| **`MDSP` (Modem DSP)** | `0xfbd00000..0xfc900000` | **`0x91000000..0x91c00000`** | `+0x0` B0, `+0x200000` B1 (`+0x20/+0x40/+0xa0`), `+0x400000` B2 (`+0x340/+0x35c/+0x400`), `+0x800000` IRAM, **`+0xc00000` (`0x91c00000`) CTL** |

*Open gap:* exact `VIC` (`0x80000400`) IRQ line numbers for `QDSP4000` and `MDSP`
were not resolved statically in this bounded pass.
*(Resolved in [`RF_PWR_VIC_RE.md`](RF_PWR_VIC_RE.md): `MDSP` = primary Bank 0 bit `15`; `QDSP4000` #0/#1 = secondary `bank2=1` bits `0`/`1`.)*

## Q3 — `QDSP4000` & `MDSP` Clock, Reset, Boot & Handshake (Ghidra 12.1)

All addresses below were decompiled directly with Ghidra 12.1 headless
(`ARM:LE:32:v5t`, `-noanalysis`, logs retained off-git in
`ozx1nano:/home/ozand/.cache/e171-re/`).

### `QDSP4000` (aDSP)
- **`clk_regime_enable(5)`** (`0x0045b8cc`/`0x0088c560` veneer → `0x00e4d6d2` →
  `0x00e4d9ac` `case 5`): enables PLL/source domain `0` via `0x00e4d6b0`, then
  clears active-low gate bits at **`0x80000000`** (`0xfad00000`):
  `*(u32 *)0x80000000 &= 0x7ffffffe;` (`0x7ffffffd + 1`, bits 0 and 31 cleared).
- **Control / reset write** (`qdsp_ctl_wr` @ `0x004cb124`, `qdspext.c`):
  `*(u32 *)0x70c00000 = (param_1 == 1) ? 1 : 0;` (`0xfaa00000`).
- **Bank table** (`0x008a231c`, `qdspext.c`): base `0x70000000`, bank offsets
  `0x0`, `0x200000`, `0x400000`, `0x800000` (IRAM), `0xc00000` (CTL).
- **Mailbox & IRQ handshake** (`qdsp_irq_trig` @ `0x00957cfa`, `qdsptask.c`):
  1. Checks `*cmd_flag == 0` (previous command retired).
  2. Copies `count` 16-bit argument words into shared DSP buffer (`param_5`).
  3. Writes `*cmd_flag = (short)cmd_id`.
  4. Triggers DSP interrupt: **`*(u32 *)0x70c00004 = 1;`** (`0xfaa00004`).
- **Image enable flow** (`qdsp_dl_main` @ `0x00958406` + `0x00958378`):
  calls `clk_regime_enable(5)`, switches ADSP BIOS clock (`0x0097b9a0`/`994`/`9d0`),
  computes 64-bit module mask across up to `0x5d` (93) modules (`0x0095833a`),
  and sends command **`0x100`** via `qdsp_irq_trig`.

### `MDSP` (Modem DSP)
- **`clk_regime_enable(8)`** (`0x00e4d6d2` → `0x00e4d9ac` `case 8`):
  enables PLL/source domain `1`, then clears bit 15 at **`0x90005000`**
  (`0xfb805000`): `*(u32 *)0x90005000 &= 0xffff7fff;`.
- **Module enable / wake** (`0x003541a2`, `mdsptask.c`):
  calls `clk_regime_enable(8)`, writes command **`5`** to **`0x912000b4`**
  (`0x91200020 + 0x94`), triggers **`*(u32 *)0x91c00008 = img_int_mask | (ctx << 26)`**,
  and polls `*(u16 *)0x912000b4 == 0` (`25 ms` sleep, `1000 ms` timeout).
- **Module update / disable** (`0x0035434a`, `0x00354600`, `0x00354f14`):
  writes active module mask to **`0x9140035c`** (`0x91400340 + 0x1c`),
  command `4` (sleep/disable) or `3` to `0x912000b4`, triggers `0x91c00008`
  with bit 31 (`0x80000000`), and calls `clk_regime_disable(8)` when mask hits `0`.

## Q4 — `RTR6285` RF / Baseband Control Interface

- **Bus:** legacy Qualcomm **`SBI`** (`sbi_compat.c`, `sbi_err.c`), **not `SSBI`**
  (`ssbi`: `0` hits).
- **Controller base:** **`0x80005300`** (`0xfad05300`, referenced at `0x0044dbf0`
  beside `sbi_write_n` @ `0x0044d9ec` and `sbi_read_n` @ `0x0044d99c`), supporting
  up to `17` (`0x11`) logical SBI buses (`param_1 < 0x11`).
- **`RTR6285` uses `SBI` bus `3`**, gated with `MDSP` flag **`*(u16 *)0x91200042`**:
  - Revision/status sequence (`rtr6285_mdsp_buf` @ `0x00eb872c`, `rtr6285.c`):
    1. If `*(u16 *)0x91200042 == 0`:
    2. `sbi_write(3, 0xfc, shadow[0xfc] | 0x04)` → wait `25 µs` (`0x19`)
    3. `sbi_write(3, 0x4f, 0x52)` → wait `66 µs` (`0x42`)
    4. `sbi_read(3, 0x51, &rev)`
    5. `sbi_write(3, 0xfc, shadow[0xfc] & ~0x04)`
  - Mode setup (`rtr6285_set_mode` @ `0x00eb6f60`): writes registers
    `0x3b`, `0x3a`, `0x3c`, `0x3d`, `0x4b`, `0x4c`, `0x4d`, `0x47` on bus `3`
    (band-dependent values, e.g. `0x3a = 0x6f` vs `0x7d`).
  - Timed radio bursts are dispatched via `MDSP` `SBI/GRFC` burst buffers
    (`SBI/GRFC burst buffer %d not processed`, `MDSP SBI CTRL overflow`).
- *Open gap:* exact register-level offsets inside `0x80005300` (inside
  `0x00458304` / `0x004583a2`) were not decompiled in this pass.

## Q5 — Feasibility Verdict & Smallest Safe Next Experiment

| Topic | Status | Basis | Realistic under `Linux 6.1.119`? |
|---|---|---|---|
| No `SMEM`/`SMD`/`MPROC`/`ONCRPC` | **Verified** | Zero real refs across `05_AMSS.bin` | N/A — single-core direct MMIO/RAM |
| Embedded `MDSP` (`164.4 KiB`) & `QDSP4000` FW | **Verified** | Tables @ `0x00f36334`, `0x00a779b8`, `0x00c5b150`, `0x00ad33f0` | Stock blobs extractable offline |
| Clock gates (`0x80000000`, `0x90005000`) & CTL (`0x70c00000`, `0x91c00000`) | **Verified** | Ghidra 12.1 decompilation of `clk_hw_enable`, `qdsp*`, `mdsp*` | **Trivial** for read-only snapshot |
| `RTR6285` on `SBI` bus `3` (`0x80005300`) | **Verified** | Ghidra 12.1 of `rtr6285_set_mode`, `rtr6285_mdsp_buf`, `sbi_*` | **Plausible** read-only ID probe after mapping `0x80005300` offsets |
| Boot `QDSP4000` w/ stock blob for DSP/FFT | **Hypothesis** | Needs exact `VIC` IRQ line + firmware copy loop | **Medium effort**; lower ROI than live `ARMv5TE DSP` (`~32 MMAC/s`) |
| Full cellular stack (`WCDMA`/`GSM`/`HSPA`) | **Hypothesis** | Proprietary `L1`/`RRC`/`NAS`, calibration, `EFS2` NV | **No / impractical** — keep `ADR-001` dual-mode |

### Smallest Safe Read-Only Next Test
Add a **zero-write** `ioremap` + `readl` snapshot inside a RAM-booted `Linux 6.1.119`
probe covering `0x80000000`, `0x90005000`, `0x80005300..0x800053ff` (`SBI`),
`0x70c00000..0x70c0000f` (`QDSP4000` CTL), and `0x91c00000..0x91c0000f` (`MDSP` CTL)
to confirm live post-`OEMSBL` reset/clock states before any write experiment.
No NAND, `EFS2`, `0:AMSS`, or RF TX access is needed.

## Live Read-Only MMIO Snapshot (`task-3837`, 2026-12-28)

Verified on live Huawei E171 (`3-3.3.2`, RAM-boot `zImage-runtime` `2.7 MiB`,
zero MMIO writes, zero bus hangs, clean `REBOOT` -> `12d1:1436`) via the
allowlisted read-only `MMIO` command in
[`projects/e171-runtime/e171-hsusb-acm-rt.c`](../projects/e171-runtime/e171-hsusb-acm-rt.c)
(negative control `0x80005000` returned `ERR_MMIO_DENY 0x80005000 1`):

| Region | Address | Live Words (hex, post-`OEMSBL` handoff) | Notes |
|---|---|---|---|
| `CLK_REGIME` | `0x80000000..0x8000001f` | `00000000 00000000 00000000 00020000 00000001 0000000a 00000000 00000000` | Bits 0/31 already `0`; `0x8000000c=0x00020000` (`clk ID 21`, `KB E171-007`) |
| `CLK_REGIME` | `0x80000020..0x8000003f` | `00000000 00000000 00000000 00000000 00000007 0000000c 00000004 00000005` | Non-zero at `+0x30..+0x3c` |
| `MDSP_CLK` | `0x90005000..0x9000500f` | `00000000 00000003 00000000 00000000` | Bit 15 already `0` |
| `MDSP_CLK` | `0x90005010..0x9000503f` | `00000000`×10, `0x90005038=00000004`, `0x9000503c=0000fff0` | Clean readback |
| `SBI` (win A) | `0x80005300..0x8000533f` | `+0x00=0000001b`, `+0x0c=0046a448`, `+0x30=3fffde09`, `+0x3c=00000004` | All other words `00000000` |
| `SBI` (win B) | `0x80005380..0x800053bf` | `+0x00=0000001b`, `+0x0c=0047d036`, `+0x30=3fffde09`, `+0x3c=00000004` | Mirrors `0x80` layout; `+0x0c` differs |
| `QDSP4000_CTL` | `0x70c00000..0x70c0000f` | `00000001 00000000 00000000 00000000` | Readable without clock writes |
| `MDSP_CTL` | `0x91c00000..0x91c0000f` | `00000001 00000000 00000000 00000000` | Readable without clock writes |

All `SBI` words in `0x80005340..0x8000537f` and `0x800053c0..0x800053ff` read `00000000`.
No register semantics beyond the observed values are claimed for `SBI` `+0x0c`/`+0x30`.

> **Update (`#26`, [`SBI_RTR6285_RE.md`](SBI_RTR6285_RE.md)):** Deeper Ghidra 12.1
> decompilation proved `0x80005300` is actually **`MAOINT` / Always-On IRQ**
> (`+0x30 INT_STATUS`), NOT the `SBI` transaction engine. The real `RTR6285`
> controller (`bus_id=3`, `slave=0x0a`) is Modem **`SSBI` `ch=1` @ `0x900055a8`**
> (mux/done `0x90005600..0x90005614`).
