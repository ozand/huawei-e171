# `SBI` / `SSBI` Register Map & `RTR6285` Rev-Read RE (`#26`)

Strictly read-only offline analysis of `05_AMSS.bin` (`CD1E153M VER A RF` /
`MSM6290`, FW `11.126.85.01.143`) via Ghidra 12.1 headless (`ARM:LE:32:v5t`,
`-noanalysis`, logs retained off-git in `ozx1nano:/home/ozand/.cache/e171-re/`).
No live modem, NAND, `/dev/sdb`, or external devices were touched.

## Key Correction: `0x80005300` Is **Not** the `SBI` Transaction Engine

Decompiling `0x0044d8d8`, `0x0044d938`, `0x007b1d24`/`0x007b1dbe` (`maoint.c`),
and `0x00e84166`/`0x00e8425c`/`0x00e842c8` shows `0x80005300` (`virt 0xfad05300`)
is the **Always-On Interrupt / Wakeup block (`MAOINT`)** sharing a single
config bit (`+0x3c = 4`) with `SBI` init:

| Offset | Verified Usage in `05_AMSS.bin` | Live `task-3837` (`0x5300` / `0x5380`) | Status |
|---|---|---|---|
| `+0x00` | Not directly accessed in decompiled funcs | `0x0000001b` / `0x0000001b` | Hypothesis (version/cfg) |
| `+0x0c` | Not directly accessed in decompiled funcs | `0x0046a448` / `0x0047d036` | Hypothesis (counter/ts) |
| `+0x10` | `0x00e842c8`: `(*(u32*) & 0xef) + 0x10` | `0x00000000` / `0x00000000` | Verified RMW |
| `+0x20` | `maoint_1dbe`: IRQ clear | `0x00000000` / `0x00000000` | Verified |
| `+0x24` | `maoint_1dbe`: IRQ enable mask | `0x00000000` / `0x00000000` | Verified |
| `+0x2c` | `maoint_1d24`: IRQ polarity/edge config | `0x00000000` / `0x00000000` | Verified |
| `+0x30` | `maoint_1dbe`: `INT_STATUS` (masked with `+0x24`) | `0x3fffde09` / `0x3fffde09` | Verified |
| `+0x3c` | `sbi_44d8d8`/`938`: `= 4` if `cfg+0x10==1`; `0x00e8425c`: bits `[1:0]` | `0x00000004` / `0x00000004` | Verified |
| `+0x44`, `+0x6c` | `0x00e84166`: `+0x6c = 0`, `+0x44 = 1` | `0x00000000` / `0x00000000` | Verified |

`0x80005380` (`0xfad05380`) has **zero** direct literal references in
`05_AMSS.bin`; its matching `+0x00/+0x30/+0x3c` and differing `+0x0c` suggest a
mirrored/second window (hypothesis, not proven from disassembly).

## Real `SBI` / `SSBI` Dispatch Chain & `RTR6285` Mapping

1. `sbi_write_n` (`0x0044d9ec`) / `sbi_read_n` (`0x0044d99c`) look up
   `entry_idx = tbl[8 + bus_id * 4]` (`tbl = 0x01d7dc70`, built by `0x0044d898`
   from config table `0x01035608`, `count = 6`, stride `12 B`).
2. `0x00458304` (write) / `0x004583a2` (read) dispatch by `type`:
   - `type == 0/1` → `0x00a5892c` / `0x00a58940` (hardware controllers).
   - `type == 2` → `0x00df8f64` / `0x00df913e` (GPIO bit-bang 3-wire).
3. `0x00a5892c` / `0x00a58940` dispatch by `ctrl = *(u32*)(param_1 + 4)`:
   - `ctrl < 3` → legacy **`SBI`**: `0x00c38234` (cfg), `0x00c383e4` (wr), `0x00c385ae` (rd).
   - `ctrl >= 3` → **`SSBI`**: `0x00978ce4` (cfg), `0x00979038` (wr), `0x00979174` (rd).

Entries in `0x01035608` (bus map `0x01035d28 = [0x10, 0x11, 0x00, 0x10, 0x11, 0x12, 0x00, 0x01]`):

| Entry | `bus_id` | `slave` | `type` | `ctrl` | `map[ctrl]` | Target Controller Base |
|---:|---:|---:|---:|---:|---|---|
| 1 | `1` | `0x38` | `1` | `6` | `0x00` | App `SSBI` ch 0: `0x80005000` |
| 2 | `2` | `0x26` | `1` | `5` | `0x12` | Modem `SSBI` ch 2: `0x900055d0` |
| 3 | `13` | `0x26` | `1` | `7` | `0x01` | App `SSBI` ch 1: `0x80005100` |
| **4** | **`3` (`RTR6285`)** | **`0x0a`** | **`1`** | **`4`** | **`0x11`** | **Modem `SSBI` ch 1: `0x900055a8`** (`0x90005580 + 0x28`) |
| 5 | `8` | `0x03` | `1` | `3` | `0x10` | Modem `SSBI` ch 0: `0x90005580` |

## Exact Register Offsets

### Modem `SSBI` (`0x90005580 + ch * 0x28`, **used by `RTR6285` at `ch=1 -> 0x900055a8`**)
Shared arbiter/mode registers at **`0x90005600..0x90005614`** (bit `ch` = `0x02` for `RTR6285`, done/clear bit = `1 << (ch + 2)` = `0x08` for `ch=1`):

| Phys Addr (`ch=1`) | Base+Off | Verified Semantics (`0x00978ce4`/`0x00978f9e`/`0x00978fe6`/`0x00979038`/`0x00979174`) |
|---|---|---|
| `0x900055a8` | `+0x00` | Enable/reset (`= 1`) |
| `0x900055ac` | `+0x04` | Enable/reset (`= 1`) |
| `0x900055b0` | `+0x08` | Cfg/mode (`0x00018001`, bit 4=`0x10`, slave addr if `mode==1`: `(slave&0x3f)<<8 \| 0x80`) |
| `0x900055b4` | `+0x0c` | Init (`= 1`) |
| **`0x900055b8`** | **`+0x10`** | **CMD**: write `(reg<<16) \| val`, read **`(reg<<16) \| 0x01000000`** |
| `0x900055c0` | `+0x18` | Timing/clk cfg (`0x000014e5`) |
| **`0x900055c4`** | **`+0x1c`** | **RD_DATA**: `(u8)*(u32*)` result byte |
| **`0x900055c8`** | **`+0x20`** | **BUSY**: wait `(val & 1) == 0` (100 retries) |
| `0x90005600` | `base+0x80` | Shared init (`= 0`) |
| **`0x90005604`** | `base+0x84` | **Channel mux**: `0` = legacy `SBI` (`0x00c38234`), `1` = `SSBI` (`0x00978ce4`) |
| `0x9000560c` | `base+0x8c` | Done clear (`= 1 << (ch + 2)`, i.e. `0x08` for `ch=1`) |
| `0x90005610` | `base+0x90` | IRQ/status clear (`= 1 << (ch + 2)`) |
| **`0x90005614`** | `base+0x94` | **DONE_STAT**: wait `(val & (1 << (ch + 2))) == (1 << (ch + 2))` |

*Legacy modem `SBI` (`ctrl < 3`, `0x90005500 + ch * 0x40`):* `+0x00/+0x04` rst, `+0x08` mode, `+0x0c` slave, `+0x14` cmd FIFO (`(reg&0x7f)<<8 \| val` or `+0x8000` for rd), `+0x18` start (`0 -> 1`), `+0x1c` timing (`0x65`), `+0x24` busy (`bit 2`), `+0x2c/+0x30/+0x34` RX data bytes.
*App `SSBI` (`0x80005000 + ch * 0x100`):* `+0x00` cfg, `+0x04` rst, `+0x08` cmd, `+0x10` rd data, `+0x14` busy (`bit 0`), shared `0x80000440` (`+0x10/+0x20/+0x54` done).
*App legacy `SBI` (`0x80004600 + ch * 0x40`):* `+0x00` mode, `+0x04` slave, `+0x0c` cmd FIFO, `+0x10` start, `+0x14` timing (`0x65`), `+0x18` busy (`bit 2`), `+0x24/+0x28` rd data, `+0x2c` done.

## `RTR6285` Rev-Read Verdict for `Linux 6.1.119`

From `rtr6285_mdsp_buf` (`0x00eb872c`), reading `RTR6285` rev (`reg 0x51`) is
**not** purely passive on the RF IC itself — it writes `0xfc |= 0x04` (`25 µs`),
`0x4f = 0x52` (`66 µs`), reads `0x51`, then restores `0xfc &= ~0x04` (gated by
`MDSP` `*(u16*)0x91200042 == 0`).

**Sufficient for next step?**
- **Zero-write Linux check (YES, immediately):** `ioremap` + `readl` snapshot of
  **`0x90005580..0x9000561f`** (and `0x80005000..0x8000501f`) to verify whether
  `OEMSBL` already leaves `ch=1` (`0x900055a8`) in `SSBI` mode (`0x90005604 & 2`)
  and idle (`0x900055c8 & 1 == 0`).
- **Active `RTR6285` `reg 0x51` probe (Plausible, requires care):** we now have
  every exact `SSBI` register offset and sequence for `0x900055a8`, **but**
  confirming RF power rail / TCXO clock state (PMIC / `0x90005000`) and checking
  whether `0x900055a8` is already configured by `OEMSBL` should come **first**
  via the zero-write snapshot above.
- **Follow-up RE ([`RF_PWR_VIC_RE.md`](RF_PWR_VIC_RE.md)):** `OEMSBL` already
  leaves active-low gates `0x80000000=0` and `0x90005000=0` open; include
  `0x900050e4`/`0x900050e8` in the zero-write snapshot (`PMIC` `VREG_RF*`
  dynamic `bus_id=8` calls not resolved statically). `0x80005380` confirmed
  zero refs in both `05_AMSS.bin` and `03_OEMSBL1.bin`.
