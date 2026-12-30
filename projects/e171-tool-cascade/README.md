# `e171-tool-cascade` — 3-Level A-Parser API v2 Tool Cascade on Huawei E171

End-to-end showcase combining the verified techniques for `ARM926EJ-S`
(`ARMv5TE`, no FPU/NEON, `~20 MiB` free RAM):

1. **Level 1 — `e171-cmd-router`** (`char_ngram_q15`, confidence-margin gate, `< 0.2 ms`).
2. **Level 2 — `e171-moe-llm` (`bitnet5` + `loop2`)** (`Sparse MoE top_k=1`,
   `BitNet b1.58` base-3 `5 trits/byte`, scalar `T-MAC` LUT, `MobileLLM-LS`
   weight sharing `loop_count=2`, `AbsMedian` QAT) — generates exact A-Parser
   API v2 JSON calls with arguments.
3. **SD-Offload OpenAPI Card Index (`e171_card.c`, `ECDX` v1)** — all **56**
   methods from official A-Parser OpenAPI 3.1.0 (`a-parser/api-spec`), read
   on demand via `pread()` (0 RAM for card payloads).
4. **Level 3 — Host Bridge (`cascade_bridge.py`)** — executes the generated
   `POST /API/v2` payload against a built-in mock server (or live `--url`)
   while keeping heavy response handling honestly on the host.

## Files
- `build_aparser_assets.py` — parses `openapi.json` → `cards.bin` (all 56 methods) + RU/EN `train.jsonl` / `val.jsonl` (16 core methods, held-out phrases & args).
- `e171_card.c` — zero-`float`, zero-payload-RAM `pread()` card lookup (`ECDX` v1).
- `train_cascade.py` — trains `ByteBPE`, `router.bin`, `int8`, and `bitnet5 loop2` on CUDA/CPU and logs `results_cascade.tsv`.
- `build_aparser_56_rich.py` — combinatorial RU/EN verbs×nouns baseline across all 56 methods (`12,320` train / `896` val; `router_56c`: `0.367` / `0.340` slotted; `bitnet5_loop2_56`: `0.167` / `0.149` slotted).
- `distill_qwen_56.py` — teacher distillation via `un/qwen3.8-27b-gguf` (`litellm.ayga.tech/v1`, key read strictly in memory via `read-litellm-api-key.ps1`, placeholder validation, resumable `raw_batches.jsonl`): **`56/56`** methods (`10/10` RU + `10/10` EN each = `1,120` unique LLM phrases, strictly disjoint val templates) → **`13,440` train / `896` val**.
- `judge_qwen.py` — independent LLM-as-a-judge (`un/qwen3.8-27b-gguf`; auto-scores exact matches as `2`, sends mismatches in batches of `3` to keep thinking concise).
- `train_cascade_56_gpu.py` — CUDA trainer (`RTX 3090 Ti`). On the Qwen-distilled `56q` set:
  - **`router_56.bin`** (`8,192` buckets, **`898.0 KiB`**, `34.4 s`): `act_acc=0.907` (`813/896` exact C parity), `exact_slotted=0.872` (`781/896`), `mgn_ok_med=135092` vs `mgn_bad_med=24363` (`5.54×` separation).
  - **`model_bitnet5_loop2_56.bin`** (`1.72M`, **`454.5 KiB`**, `1,000` steps, `198.4 s`): `act_acc=0.690`, `exact_json=0.476`, `exact_slotted=0.655`.
- `cascade_bridge.py` — end-to-end demo CLI (`--local` or live E171 over `CDC ACM`, checks `/mnt/cards.bin` before `/apps/cards.bin`, mock or live A-Parser `POST /API/v2` via `--url`).

## LLM Judge (`un/qwen3.8-27b-gguf`, Real C Outputs)
| Model | Size | Mean (`/2.0`) | Exact (`2`) | Acceptable (`>=1`) | `action_ok` |
|---|---|---|---|---|---|
| **`ap56q_router_slot`** (`56` methods, `n=30`) | `898.0 KiB` | **`1.567`** | **`0.767`** | **`0.800`** | **`0.800`** |
| `ap56q_bitnet5_slot` (`56` methods, `n=30`) | `454.5 KiB` | `1.167` | `0.567` | `0.600` | `0.600` |
| `ap_router_slot` (`16` methods, `n=25`) | `128.6 KiB` | `1.400` | `0.680` | `0.720` | `0.680` |
| `ap_bitnet5` (`16` methods raw, `n=25`) | `454.5 KiB` | `0.800` | `0.400` | `0.400` | `0.520` |
| **`moe_bitnet5_loop2`** (`e171-moe-llm`, `n=20`) | **`313.3 KiB`** | **`1.150`** | **`0.550`** | **`0.600`** | **`0.600`** |
| `moe_int8_d128` (`e171-moe-llm`, `n=20`) | `1.10 MiB` | `1.100` | `0.550` | `0.550` | `0.550` |

## Deployed Bundle & Live Status
`zImage-runtime` (`4.1 MiB`, built with `e171-moe-v5`) now ships the **56-method Qwen-distilled bundle** (`router_56.bin` `898.0 KiB`, `model_bitnet5_loop2_56.bin` `454.5 KiB`, `tok_56.bin` `1.6 KiB`, `cards.bin` `7.5 KiB`). Verified live on `CD1E153M` (`3-3.3.2`, `13.5–14.2 MiB` free RAM) via `MCPC_RUN` COBS (`>64 B` frames — avoids the `64 B` USB bulk limit of raw `RUN`): `tool_route` (`config.get`, `tasks.clearCompleted`, `tasks.getLogs`), `tool_gen` (`scheduler.setActive` `active:false` at `13.6 tok/s`; `13.9 tok/s` on `config`), `card_lookup` (`458–550 µs`), `dsp_anomaly` (`18 µs/frame`), bad-CRC `-32700`.

### Live A-Parser `1.2.4012` `POST /API/v2` Verification (Read-Only)
End-to-end `E171 (MCPC_RUN COBS)` → `cascade_bridge.py` (`slot_extract.py`) → live A-Parser `POST /API/v2` (IP/password supplied via env, never committed):
- **`9/9`** read-only RU queries routed accurately on `CD1E153M` (`mgn=81,903..204,951`, `cards` `458–550 µs`, clean `BYE_WDT_RESET` → `12d1:1436`).
- Initial live run returned `7/9` `HTTP 200 success=True` (`server.ping`, `server.info`, `tasks.list`, `config.get`, `parsers.list`, `proxies.list`, `scheduler.list`) and caught two real required-parameter contracts missing from mock tests:
  - `presets.list` requires `data.kind` ∈ `{"parser","task","config"}` (and `data.parser` when `kind="parser"`).
  - `files.list` requires `data.root` ∈ `{"queries","results"}`.
- Added both rules in `slot_extract.py` and removed both actions from `NO_ARG_ACTIONS` in `cascade_bridge.py`; re-verified `presets.list` (all 3 kinds), `files.list` (both roots), and `tasks.get` (`success=True`).
- Full read-only contract audit across A-Parser `1.2.4012` caught and fixed four more field names in `slot_extract.py` (unit-tested; `tasks.getBatch` also verified live):
  - `tasks.getBatch`: requires `data.taskIds: [int, ...]` (not `taskId`).
  - `files.readResult` / `files.writeQuery`: require `data.path` (not `data.file`).
  - `presets.get`: requires `data.kind` ∈ `{"parser","task","config"}` + `data.preset` string.
  - `parserTest.getState`: requires `data.uid` string.
  - Confirmed `200 OK` no-arg: `server.ping`, `server.info`, `config.get`, `templates.getTools`, `tasks.list`, `tasks.listLogged`, `parsers.list`, `parsers.getAccounts`, `proxies.list`, `proxies.listCheckers`, `scheduler.list`.
  - Confirmed `200 OK` `taskId`: `tasks.get`, `tasks.getConfig`, `tasks.getLogs`, `tasks.getResults`, `tasks.getResultsLink`.
