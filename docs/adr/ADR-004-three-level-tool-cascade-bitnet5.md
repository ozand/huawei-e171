# ADR-004: 3-Level Tool Cascade (`router` + `BitNet5 base-3 loop2` + `ECDX` `pread()`) on E171

**Status**: Accepted — Implemented (`#30`, `#31`, `#32` closed; `#33` awaiting SIM radio data)
**Date**: 2026-12-30
**Authors**: ozand, Antigravity
**Supersedes**: None
**Related**: `#30`, `#31`, `#32`, `#33`, `ADR-001`, `ADR-002`, `ADR-003`, `.research/tiny-ml-armv5te/`

## Context
Huawei E171 (`CD1E153M` / `MSM6290`, `ARM926EJ-S`, `ARMv5TE`, no FPU/NEON,
`~20–22 MiB` free RAM) cannot host full SLMs (`0.5B` requires `62–400 MiB`,
`SDCC0` `16 MHz` caps streaming at `≤ 8 MB/s`). Live benchmarks showed:
- `e171-cmd-router` (`char_ngram_q15`): `39–115 µs/req`, zero hallucinations.
- `e171-moe-llm`: scalar `T-MAC` LUT + `SMLABB`/`SMLABT` prepacked `x` gave
  `1.47–1.61×` speedup; base-3 `5 trits/byte` (`1.6 b/w`, `EMOE_MODE_BITNET_T5=2`)
  saved `17.8%` of pure ternary weights (`-693 kB` on `15m`) and reached
  `6.31–18.57 tok/s`; `MobileLLM-LS` `loop_count=2` beat larger models at the
  same `313.3 KiB` footprint.

## Decision
Deploy on-device AI as a **3-level cascade** rather than a single dense LLM:
1. **Level 1 (`e171-router`):** fast deterministic intent routing with margin gate.
2. **Level 2 (`e171-moe` `bitnet5` `loop2`):** structured JSON tool-call generation
   using `Sparse MoE (top_k=1)`, `BitNet b1.58` base-3 (`5 trits/byte`), `T-MAC`
   LUT, `AbsMedian` QAT (`arXiv:2407.09527`), and `loop_count=2` weight sharing.
3. **SD-Offload Reference (`e171-card`, `ECDX` v1):** binary-searched OpenAPI
   3.1.0 card index read via `pread()` (0 RAM for card payloads).
4. **Level 3 (Host Bridge):** executes `POST /API/v2` / MCP calls and handles
   large responses on the host.

## Alternatives Considered
- **MicroSD layer streaming (`0.5B` Q4/1-bit):** rejected (`10–75+ s/tok` I/O).
- **Single dense `INT8` transformer:** rejected (`3.5–3.8×` larger, worse `val_bpb`).
- **Flash Linux into `0:AMSS` NAND:** remains rejected per `ADR-001`.

## Test Contract
| Claim in Decision | Test | Currently |
|---|---|---|
| Python↔C exact integer parity (`INT8`, `2-bit`, `base-3`) | `projects/e171-moe-llm/test_moe_parity.py` (6/6) | passing |
| Live `1.72M` A-Parser cascade (`9/9`, `19.7 MiB` free) | `zImage-aparser-cascade` on `CD1E153M` (`3-3.3.2`) | passing |
| 56-card OpenAPI index via `pread()` (`427–580 µs`) | `e171-card /apps/cards.bin` on `CD1E153M` | passing |
| Slot-extracted unseen args (`taskId`, `Custom::Demo`, `query`) | `16`-method val **`81.5%`** (`391/480`) + HTTP loopback + live `4/5` | passing |
| `56`-method Qwen3.8 27B distillation (`13,440` train / `896` val, `10+10` RU/EN per method) | `router_56` (`898 KiB`): **`0.907`** action / **`0.872`** slotted (exact C parity `813/896`), judge **`1.567/2.0`**; `bitnet5_loop2_56` (`454.5 KiB`): **`0.690`** / **`0.655`** slotted | passing |
| 12-tool unified MCP server over COBS (`>64 B`, bad CRC `-32700`, `/mnt/cards.bin` fallback) | `zImage-runtime` (`4.1 MiB`, `e171-moe-v5` + `56q`) `MCPC_RUN` on `CD1E153M` (`13.6–14.2 MiB` free) | passing |
| `e171-dsp-anomaly` Q15 `SMLABB` (`712 B`, `18 µs/frame`) + live 256-pt `kissfft` Q15 frontend | `e171-fft-anomaly`: **`40/40`** unseen, **`819 µs`** total (`795 µs` FFT+feat + `24 µs` MLP) | passing |
| Live E171 → Host → A-Parser `1.2.4012` `POST /API/v2` (read-only audit) | `9/9` routed on `CD1E153M`; fixed `presets.list` (`kind`/`parser`), `files.list` (`root`), `tasks.getBatch` (`taskIds`), `files.readResult`/`writeQuery` (`path`), `presets.get` (`kind`/`preset`), `parserTest.getState` (`uid`); `10` no-arg + `5` `taskId` + `tasks.getBatch` live `200 OK` | passing |
| `e171-moe.c` UTF-8 ASCII+Cyrillic case-folding (`lowercase_utf8_prompt`) | `model_bitnet5_d128_loop2.bin` (`n=320` C eval): `0.625` → **`0.675` (`216/320`, `+5.0 pp`)**, `UPPERCASE` **`64.0%`**; rebuilt `e171-moe-v5` + `zImage-runtime` | passing |
| Clean WDT reboot to stock `12d1:1436` | `BYE_WDT_RESET` after live run | passing |
