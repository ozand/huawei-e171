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
- `build_aparser_56_rich.py` — combinatorial RU/EN verbs×nouns generator across all 56 methods (`12,320` train / `896` val, strictly disjoint verbs, nouns, IDs, parsers, files, and queries).
- `train_cascade_56_gpu.py` — CUDA trainer (`RTX 3090 Ti`) for the 56-method rich ablation (`router_56c`: `898.0 KiB`, `act_acc=0.367`, `exact_slotted=0.340`, `37.5 s`; `bitnet5_loop2_56`: `454.5 KiB`, `val_bpb=2.6661`, `act_acc=0.167`, `exact_json=0.113`, `exact_slotted=0.149` — showing the zero-lexical-overlap ceiling without a pretrained encoder or 7B/14B teacher-paraphrased corpus).
- `cascade_bridge.py` — end-to-end demo CLI (`--local` or live E171 over `CDC ACM`, checks `/mnt/cards.bin` before `/apps/cards.bin`, mock or live A-Parser `POST /API/v2` via `--url`).

## Deployed Bundle & Live Status
`zImage-runtime` (`3.4 MiB`) ships the **16-method** bundle (`router.bin` `128.6 KiB`, `model_bitnet5_loop2.bin` `454.5 KiB`, `tok.bin` `1.6 KiB`) plus all **56** OpenAPI cards (`cards.bin` `7.5 KiB`, `/mnt/cards.bin` preferred by `e171-mcp` `card_lookup` and `cascade_bridge.py`). Verified live over `MCPC_RUN` COBS (`>64 B` frames) on `CD1E153M`: `tool_route("list tasks")` → `tasks.list`, `card_lookup("scheduler.upsert")` → `458 µs`, `tool_gen("pause task 42")` → exact JSON (`17.05 tok/s`). Live A-Parser endpoint test remains open until `APARSER_URL` is supplied.
