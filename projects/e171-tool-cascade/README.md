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
- `cascade_bridge.py` — end-to-end demo CLI (`--local` or live E171 over `CDC ACM`, mock or live A-Parser `POST /API/v2`).
