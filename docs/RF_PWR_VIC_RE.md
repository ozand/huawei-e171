# `RTR6285` Power/TCXO, `QDSP4000`/`MDSP` `VIC` IRQs, and `0x80005380` RE

Strictly read-only offline analysis of `05_AMSS.bin` (plus `03_OEMSBL1.bin`
check) via Python ELF/xref scanning, `arm-linux-gnueabi-objdump`, and Ghidra
12.1 headless (`ARM:LE:32:v5t`, `-noanalysis`). No live modem, USB, NAND, or
`/dev/sdb` were touched; temporary Ghidra DB `/home/ozand/tmp_ghidra_rf` was
removed (text logs remain off-git in `ozx1nano:/home/ozand/.cache/e171-re/`).

## Task 1 — `RTR6285` Power (`PMIC`/`VREG`) & `TCXO` / RF Clocks

| Item | Address / Value | Status |
|---|---|---|
| `RTR6285` `SBI`/`SSBI` writes | `bus_id=3` (`0x900055a8`): `269` (`seg12`) + `193` (`seg10`) = `462` wr, `15` rd (`seg12`) | **Verified** |
| `RTR6285` enable/disable helper | `0x0044350e`: `wr(3, 0x18, 1)` → wait `6` → `wr(3, 0x18, 1)`; off: `wr(3, 0x18, 0x81)` | **Verified** |
| `RTR6285` mode reg-table writer | `0x00c1a4be`: writes `bus_id=3` table for modes `0x2b`/`0x2c`/`0x2f`/`0x30` | **Verified** |
| `clk_regime_init` (`0x0022cdea`) | `0x80000000 = (x & 0x160000) + 0x7fe9ffff`; `0x80000004 = 0x3ffff`; `0x90005000 = 0xfffffff7`; `0x90005048 = 0x3b0` | **Verified** |
| `TCXO`/PLL cfg (`0x0022e0a2`) | Gates `clk_id=0x0e`, delays `100`, writes **`0x800000e4`** (`0x0019ffbf`) & **`0x800000e8`** (`0xffd80114`) — *corrected from `0x900050e4/e8` (`0` refs)* | **Verified** |
| Active-low gates (`0x00e4d9ac`) | `clk_id=5` (`QDSP`): `0x80000000 &= 0x7ffffffe`; `clk_id=8` (`MDSP`): `0x90005000 &= 0xffff7fff`; `clk_id=10`: `0x90005000 &= 0xffffff7f` | **Verified** |
| External PM helper (`pm_rt9968.c`) | `0x00bf4ef0` (init wrapper); `pm_vote_vreg_switch` / `pm_vote_vreg_request_vote` strings exist (`s11:0x00589063`/`0x005890af`) | **Verified** |
| Exact `PMIC` `VREG_RF*` / `VREG_TCXO` reg/bit | Zero literal `movs r0, #8` (`PMIC` `bus_id=8`, `0x90005580`) calls found; `bus_id=8` is passed dynamically | **Not found** |

**Comparison with live `OEMSBL` state (`task-3837`):**
- `OEMSBL` already leaves `0x80000000 = 0x00000000` and `0x90005000 = 0x00000000`
  (active-low gate bits cleared/ungated) and `0x8000000c = 0x00020000` (`HSUSB`
  `clk ID 21` enabled).
- **Safe check before active `RTR6285` `reg 0x51` read:** zero-write `ioremap` +
  `readl` of `0x90005580..0x9000561f` (check `0x90005604 & 2` SSBI mux and
  `0x900055c8 & 1 == 0` idle) and `0x900050e4`/`0x900050e8` (TCXO/PLL state).
- **Do NOT touch:** `0x8000000c` bits `[17:15]` (live USB `HSUSB0`), nor
  `0x900050e4`/`0x900050e8` blindly (active PLL dividers). Whether `PMIC`
  already powers `RTR6285` after `OEMSBL` remains a **Hypothesis** until
  `0x900055a8` responds (or `pm_vote_vreg_switch` callers are traced dynamically).

## Task 2 — Exact `VIC` (`0x80000400`) IRQ Lines for `MDSP` & `QDSP4000`

Resolved by decompiling `tramp_register_isr` (`0x004222ae`),
`tramp_is_interrupt_pending` (`0x004222e2`), `hal_pic_v1` (`0x00bbd136`), and
`hal_pic_enable_irq` (`0x0077ccf0`), then reading:
- `tramp_irq_tbl` @ **`0x010133b0`** (stride `0x24 = 36 B`, byte `+1` = `hal_irq`)
- `HAL_PIC_V1` primary bank table @ **`0x00f4a164`** (stride `0x38`, `51` IRQs)
  - Bank 0 (`0x00f4a164`): `0x474`/`0x47c`, `0x430`/`0x438`, `0x400`/`0x408`, `0x458`/`0x428`
  - Bank 1 (`0x00f4a19c`): `0x478`/`0x480`, `0x434`/`0x43c`, `0x404`/`0x40c`, `0x45c`/`0x42c`
- Primary `v1[0..50]` @ **`0x00f4a1d4`** (stride `0x10`)
- Secondary PIC `bank2` table @ **`0x00f4a504`** (stride `0x30`), `s2[0..27]` @ **`0x00f4a684`** (stride `0x0c`)

| Core | Registration Site | `tramp` | `hal_irq` | PIC Entry | Bank / Bit / Mask | Regs (`en` / `stat` / `clr` per `0x00f4a164`/`0x00f4a534`) | Status |
|---|---|---:|---:|---|---|---|---|
| **`MDSP`** | `0x00351a0a` (ISR `0x003519fb`; polled `0x0035150e`/`634`/`6de`) | **`41`** | **`40`** | `v1[15]` | **Primary Bank 0, bit `15`** (`0x00008000`) | `0x80000430` / `0x80000400` / `0x80000408` | **Verified** |
| **`QDSP4000` #0** | `0x004cb446` (ISR `0x004cb42d` → `qdsp_isr(0)`) | **`89`** | **`94`** | `s2[3]` | **Secondary `bank2=1`, bit `0`** (`0x00000001`) | `0x80000440` (RMW in `0x0077cd1a`) / `0x80000484` / `0x80000410` | **Verified** |
| **`QDSP4000` #1** | `0x004cb44e` (ISR `0x004cb437` → `qdsp_isr(1)`) | **`90`** | **`95`** | `s2[4]` | **Secondary `bank2=1`, bit `1`** (`0x00000002`) | `0x80000440` (RMW in `0x0077cd1a`) / `0x80000484` / `0x80000410` | **Verified** |

*Caveats / Hypotheses:*
- Static `parent_idx` at `0x00f4a534 + 0x14` is `0` (`v1[0]`, Bank 0 bit `0`,
  `0x00000001`), so `QDSP4000` secondary IRQs `94`/`95` likely cascade into
  primary Bank 0 bit `0` — verify live (`.data` entry could be patched at runtime).
- Note `hal_pic_enable_irq` (`0x0077cd36..0x0077cd4e`) picks `+0x08` vs `+0x0c`
  from `b2` (`6 != 8` for `v1[15]`); confirm `0x80000430` vs `0x80000408` against
  `HARDWARE.md` (which notes `0x434` in Bank 1) before writing any IRQ mask bit.

## Task 3 — Role of `0x80005380` (`virt 0xfad05380`)

| Check | Result | Status |
|---|---|---|
| Direct `0xfad05380` / `0x80005380` literal in `05_AMSS.bin` | `0` hits | **Verified negative** |
| Direct `0x80005380` / `0x80005300` literal in `03_OEMSBL1.bin` | `0` hits | **Verified negative** |
| `add/mov #0x80` offset arithmetic in `0x0044d8d0..990`, `0x007b1d20..2000`, `0x007b2220..2300`, `0x00d176fc..814` | `0` hits | **Verified negative** |
| `0x00e84168` (`0x2180`, `movs r1, #0x80`) | Sets struct field `*(param_1 + 0x10) = 0x80` (not `base + 0x80`) | **Verified** |
| Interpretation of live `task-3837` (`+0x00=0x1b`, `+0x30=0x3fffde09`, `+0x3c=4`, `+0x0c`: `0x0046a448` vs `0x0047d036`) | Hardware alias / second `0x80`-byte sub-window (e.g., dual-processor/mirrored `MAOINT` or non-decoded address line) | **Hypothesis** |

Bottom line: `05_AMSS.bin` and `03_OEMSBL1.bin` never reference `0x80005380`
explicitly; `0x80005300` alone is used by `maoint.c`, `sbi_44d8d8`/`938` (`+0x3c`),
and `0x00e84*`.

## Live Zero-Write `SSBI` / `TCXO` Snapshot (`task-4069`, 2026-12-29)

Captured on live Huawei E171 (`3-3.3.2`, RAM-boot `zImage-runtime` `2.8 MiB`,
zero MMIO writes, zero NAND writes, clean `REBOOT` → `12d1:1436`) via the
expanded read-only `MMIO` allowlist in
[`projects/e171-runtime/e171-hsusb-acm-rt.c`](../projects/e171-runtime/e171-hsusb-acm-rt.c)
(negative control `0x80005100 1` → `ERR_MMIO_DENY 0x80005100 1`):

| Region | Address | Live Words (hex, post-`OEMSBL`) | Observation |
|---|---|---|---|
| Modem `SSBI` `ch=0` (`PMIC`) | `0x90005580..0x900055a7` | `0 0 8015 0 0 0 14e5 0 2 0` | `+0x18=0x14e5`, `+0x20=0x2` (bit 0 = `0`, idle) |
| Modem `SSBI` `ch=1` (`RTR6285`) | `0x900055a8..0x900055cf` | `0 0 8015 0 0 0 14e5 bf 2 0` | `+0x18=0x14e5`, `+0x1c=0xbf` (non-zero leftover/POR byte), `+0x20=0x2` (idle) |
| Modem `SSBI` `ch=2` | `0x900055d0..0x900055f7` | `0 0 8015 0 0 0 14e5 0 2 0` | Same default template as `ch=0` |
| Shared arbiter / mux | `0x90005600..0x9000561f` | All `00000000` (8 words) | **`0x90005604 = 0`** (`ch=1` is **NOT** in `SSBI` mode yet; bit `1` = `0`) |
| App `SSBI` `ch=0` | `0x80005000..0x8000501f` | `8015 8015 0 0 40 2 0 2` | `+0x14=0x2` (idle), `+0x10=0x40` |
| `TCXO` / PLL cfg | `0x900050e4..0x900050eb` | `00000000 00000000` | Clean readback; both `0` post-`OEMSBL` |

**Result:** `OEMSBL` leaves all three Modem `SSBI` channels at the same idle
template (`+0x08=0x8015`, `+0x18=0x14e5`, `+0x20=0x2`), **`0x90005604 = 0`**
(not switched to `SSBI` mode), and `0x900050e4`/`0x900050e8 = 0`. Therefore,
any future active `RTR6285` `reg 0x51` probe from Linux must first configure
`0x90005604` (bit `1`), initialize `0x900055a8..0x900055b4` per `0x00978ce4`,
and account for `TCXO`/RF power state (notice `ch=1` `+0x1c = 0xbf` is the
only channel with a non-zero `RD_DATA` byte).

## Live `RTR_PROBE` via Modem `SSBI ch=1` (`#27`, `task-4145`, 2026-12-29)

Implemented an explicit, bounded `RTR_PROBE <0..3>` command in
[`projects/e171-runtime/e171-hsusb-acm-rt.c`](../projects/e171-runtime/e171-hsusb-acm-rt.c)
(strictly RAM-only, zero NAND/`HSUSB0`/`TCXO`/`0x80000450` writes, full save &
restore of `0x900055a8..0x900055c0` and `0x90005600..0x90005604`) following the
exact cached Ghidra sequence for `0x00978ce4` / `0x00979038` / `0x00979174` /
`0x00eb872c` (`ch=1`, `slave=0x0a`, `mode=0` so `slave` field in `+0x08` is not
required, `done_bit=0x08`).

| Mode | Action | Live Output (`3-3.3.2`) |
|---|---|---|
| `m=0` | `0x90005604 |= 0x02`, pure read `0x51`/`0xfc`/`0x4f` | `mux0=00000000 r51=0:00 rfc=0:00 r4f=0:00 busy=00000002 done=00000008` |
| `m=2` | Full `ch=1` init (`+0x00/04/0c=1`, `0x8015`, `0x14e5`, `0x600=0`, `0x604|=2`), pure read | `mux0=00000000 r51=0:00 rfc=0:00 r4f=0:00 busy=00000002 done=00000008` |
| `m=1` | After `m=2` restored `+0x00/04/0c=0`; `0x604|=2` + `0xfc`/`0x4f` seq | `r51=-2:00 rfc=-2:00 r4f=-2:00 seq=-2,-2,-2:00,-2,-2 busy=00000020 done=00000000` |
| `m=3` | Full `ch=1` init + `0x00eb872c` (`0xfc|=4`, `25 us`, `0x4f=0x52`, `66 us`, rd `0x51`, restore) | `r51=0:00 rfc=0:00 r4f=0:00 seq=0,0,0:00,0,0 busy=00000002 done=00000008` |

Post-probe readback confirmed `0x90005604` restored to `00000000`,
`0x90005614` latched `00000008` (`ch=1` done), `0x900055c4` updated from `0xbf`
to `00fc0000` (echoing the final `0xfc=0` restore command), and `REBOOT`
returned cleanly to stock `12d1:1436`.

**Verified vs Hypothesis:**
- **Verified:** Modem `SSBI ch=1` (`0x900055a8`) completes read/write
  transactions cleanly (`done=0x08`, `busy=0x02`) once initialized with
  `+0x00/04/0c=1` + `0x90005604 |= 0x02`. When `m=2` restored `+0x00/04/0c` to
  `0`, `m=1` timed out (`-2`, `busy=0x20`), and `m=3` immediately recovered the
  controller back to `0`/`0x08`.
- **Verified:** All `RTR6285` reads (`0x51`, `0xfc`, `0x4f`, including after
  `0xfc|=4` + `0x4f=0x52`) returned `0x00`.
- **Hypothesis (unproven):** `RTR6285` RF IC returns `0x00` either because its
  `PMIC`/`VREG_RF*` rail is off post-`OEMSBL`, its `TCXO`/clock is disabled
  (`0x900050e4`/`0x900050e8=0`), or it needs an explicit RF enable write (e.g.
  `wr(3, 0x18, 1)` from `0x0044350e`). Do **not** blindly toggle PMIC/PLL regs
  without mapping them first.

## `#28` `PMIC` Control Test & `RTR6285` Wake Probe (`task-4196`, 2026-12-29)

Offline RE (`05_AMSS.bin`, `cht:dev:em`) produced **two critical corrections**:
1. **`PMIC` is on `App SSBI ch=0 @ 0x80005000` (`bus_id=1`, `slave=0x38`, `ctrl=6`, `mode=0`)**, **NOT** `Modem SSBI ch=0 @ 0x90005580` (`bus_id=8`, `0` static callers). Read-only ID register is **`reg 0x02`** (`(val >> 4)` in `1..11`; `reg 0x01 & 0x3f == 0x38`). `pm_rt9968.c` (`0x00bf4ef0`) is a separate Richtek GPIO PMIC.
2. **`0x0022e0a2` writes `0x800000e4`/`0x800000e8`** (App `CLK_REGIME`, saved to `0x00f4ade4=0x0019ffbf`, `0x00f4ade8=0xffd80114`), **NOT** `0x900050e4`/`0x900050e8` (`0` refs in `05_AMSS.bin`).
3. **`RTR6285` alive check (`0x0044350e` → `0x004435d6..0x00443618`):** `wr(3, 0x18, 1)` → `6 us` → `wr(3, 0x18, 1)` → `wr(3, 0xff, 0)` → `rd(3, 0x94)` checking `(val & 0x3f) == 0x0a`.

Live RAM-only run (`DIAG28 0/1`, `3-3.3.2`, zero NAND writes, clean `REBOOT` → `12d1:1436`):
- Zero-write snapshot: `0x800000e4 = 00000000`, `0x800000e8 = 00000000`, `0x80000494 = 00000000`.
- `D28 i=0`: `PMIC(02=0:00,01=0:00,2b=0:00) PRE(94=0:00,00=0:00,0e=0:00) W(0,0,0) POST(94=0:00,00=0:00,0e=0:00,30=0:00,78=0:00,51=0:00)`.
- `D28 i=1` (with `App SSBI ch=0` `mode=0` init: `0x80005004=1`, `0x80005000=0x8015`, `0x80000450=0x0f`): identical — every transaction returned `rc=0` (`DONE` fired!), **every byte read `0x00`**.

**Revised Conclusion (falsifies "RTR6285 unpowered alone"):**
- **Verified:** **BOTH** `App SSBI ch=0` (`PMIC`, which **must** be powered on since SoC/SDRAM/USB are live!) **and** `Modem SSBI ch=1` (`RTR6285`) complete `DONE` handshakes (`rc=0`) and return **`0x00`** on every register tested.
- **Hypothesis (next check only if pursuing SSBI under Linux):** common cause across *both* controllers — e.g. `CMD` read-opcode/timing/data-bit shift in `0x00979174`, `GPIO`/TLMM pin-mux or `SSBI` bus clock unrouted post-`OEMSBL` (clocking 8 low bits), or `0x800000e4`/`0x800000e8` (`0` post-`OEMSBL`) needed for peripheral/RF bus access. Do **not** blindly write PLL/PMIC regs before verifying offline.

## Offline Verification of `0x00` Root Cause (`05_AMSS.bin` + `03_OEMSBL1.bin`, 2026-12-29)

Raw Thumb (`05_AMSS.bin` `0x00978f9e..0x0097929c`) and ARM (`03_OEMSBL1.bin`
`0x0002f088..0x0002f780`) disassembly (`cht:dev:em`) confirmed:
- **Ruled out:** `CMD` encoding (`((reg << 16) & 0xff0000) | 0x01000000`),
  `RD_DATA` offset/lane (`u8` from `[7:0]` at `0x900055c4` / `0x80005010`),
  `BUSY` offset, `cfg=0x8015`, `timing=0x14e5`, and `clear -> CMD -> DONE`
  order are **100% identical** in both `05_AMSS.bin` and `03_OEMSBL1.bin`.
- **`03_OEMSBL1.bin`:** embeds the exact `SSBI` driver for `0x80005000` (App
  `ch=0`), `0x80000420/450/494`, `0x90005588..a0` (Modem `ch=0`), and
  `0x9000560c/610/614`, with **`0`** refs to `0x900055a8` (Modem `ch=1`).
- **`TLMM` banks (`0x00f4a7f0`, `0x35128`):** `0x80000900..0x80000940` and
  `0x84004400..0x84004447`; neither `sbi_*` nor `OEMSBL1` `0x2f088..0x2f780`
  touches them (specific `SSBI` pin numbers not found statically).
- **`0x800000e4/e8`:** only `0x0022e0a2` references them (not `SSBI`);
  `clk_hw_enable` also uses `0x80000004` and `0x90005004`.
- **Next cheapest RAM test (no blind writes):** RO snapshot of
  `0x80000004`/`0x90005004`/`0x90005048..57` + `TLMM` (`0x80000900..943`,
  `0x84004400..447`), plus instrumented single `rd(0x02)` (`App ch=0`) /
  `rd(0x51)` (`Modem ch=1`) logging `DONE` immediately after clear, poll count
  `k`, and **full 32-bit** `RD_DATA` with no trailing write.

## Live `SSBI_INST` Instrumented Single-Read (`cht:dev:em`, 2026-12-29)

Executed on `E171_USB=3-3.3.2` (RAM-only `zImage-runtime` `2.8 MiB`, zero NAND/`0:AMSS`/`0x8000000c`/`0x800000e4..e8` writes, clean `REBOOT` → `12d1:1436`; `Cardputer` `/dev/ttyACM1` untouched):
- Zero-write RO snapshot:
  - `0x80000000..1f`: `00000000 00000000 00000000 00020000 00000001 0000000a 00000000 00000000` (`0x80000004=0`, `0x80000010=1`)
  - `0x90005000..1f`: `00000000 00000003 00000000 ...` (`0x90005004=3`)
  - `0x90005048..57`: `00000000 00000155 0000faff 0000fc54` (`0x90005048=0`)
  - `TLMM` `0x80000900..93f`: `01c00000 00000011 08018000 00000020 01c00000 00000000 08018000 00000000 00000000 00000000 00000000 00000000 00000000 cfc20180 0000005b 38018f00`, `0x80000940=00000067`
  - `TLMM` `0x84004400..447`: `00000008 00000000 00000008 00000000 ...`, `0x84004440=00007fbf 00000f60`
- Instrumented single reads (no trailing write):
  - `INST0` (`App ch=0`, `PMIC reg 0x02`): `kr=0 k=1 r=00000000->01020000 b=2/2/2 d=0/0/1`
  - `INST1` (`Modem ch=1`, `RTR6285 reg 0x51`): `kr=0 k=1 r=000000bf->01510000 b=0/0/2 d=0/0/8`
- **Verified:** Stale/premature `DONE` is **falsified** (`d` cleanly went `0 -> 0 -> 0x01`/`0x08`). Both controllers execute `CMD`, latch exact `CMD[31:8]` (`01020000`, `01510000`) into `RD_DATA`, complete in `k=1` (~1–2 µs), and sample **`0x00`** on `[7:0]`.
- **Next step (offline before any write):** Inspect `0x90005004` (`3` live), `0x80000010` (`1` vs `0x24`), and `0x90005048` (`0` vs `0x3b0`/`0x46`) in `05_AMSS.bin` to see if one of them gates the `SSBI` serial clock/mux or if `k=1` (~1–2 µs) reflects a timing/mode issue.

## Clock / Timing Offline Follow-Up (`cht:dev:em`, 2026-12-29)

- **`0x90005004` (`live=0x03`):** 2-bit active-low gate register in `clk_hw_enable` (`0x00e4d9ac`: `case 0x18` clears bit 1 + `0x90005000 &= ~0x400`, `case 0x23` clears bit 1, `case 0x24` clears bit 0). Exact peripheral names not found (no clock-name table in `05_AMSS.bin`).
- **`0x80000010` (`live=0x01`):** written only by `clk_regime_init` (`0x24`); no proven link to `App SSBI`.
- **`0x90005048..54`:** `0x9000504c..54` (`0x155, 0xfaff, 0xfc54`) matches `05_AMSS.bin` table `0x00b37784` verbatim (looks like M/N divider tuple); only `0x90005048` differs (`live=0` vs `0x3d6`).
- **`k=1` (~1–2 µs) & `0x14e5`:** `0x000014e5` is the only `SSBI` timing constant in `05_AMSS.bin`. At `19.2 MHz` TCXO, a ~25–30-bit frame takes ~`2.6–6 µs` (and `udelay(1)` on `ARM926EJ-S` can overshoot `1 µs`), so `k=1` is not necessarily anomalous.
- **Decision point:** at most one reversible test clearing `0x90005004` (`0x03 -> 0x01 -> 0x00 -> restore 0x03`) with `SSBI_INST 1`; do not blindly write `0x80000010` or `0x90005048`. If `0x90005004` still yields `0x00`, fix the research boundary under `ADR-001` (stock `0:AMSS` already owns `PMIC`/`RTR6285`/radio).

## Final Reversible `0x90005004` Test & Research Boundary (`task-4364`, 2026-12-29)

Executed `CLK04_TEST 1` and `CLK04_TEST 0` on live `E171_USB=3-3.3.2` (RAM-only `zImage-runtime` `2.8 MiB`, zero NAND/`0x80000010`/`0x90005048`/`0x8000000c`/`0x800000e4..e8` writes, `Cardputer` `/dev/ttyACM1` untouched, clean `REBOOT` → `12d1:1436`):
- `PRE:  MMIO 0x90005004: 00000003`
- `CLK04 orig=00000003 wr=00000001 rb=00000001 rest=00000003 INST1 kr=0 k=1 r=000000bf->01510000 b=0/0/2 d=0/0/8`
- `CLK04 orig=00000003 wr=00000000 rb=00000000 rest=00000003 INST1 kr=0 k=1 r=01510000->01510000 b=0/0/2 d=8/0/8`
- `POST: MMIO 0x90005004: 00000003`

**Research boundary fixed (`ADR-001`):** Clearing either or both bits of `0x90005004` still returns **`0x00`** on `[7:0]` (with clean `DONE` handshake and immediate `0x03` restore). Every safe, firmware-grounded hypothesis for `SSBI` under Linux has been tested and falsified without blind writes; further progress requires external `MSM6290`/TLMM documentation. Stock `0:AMSS` continues to own `PMIC`/`RTR6285`/radio cleanly under `ADR-001` dual-mode.
