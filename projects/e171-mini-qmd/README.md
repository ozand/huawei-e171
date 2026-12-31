# `e171-mini-qmd` — Zero-`float` `ARMv5TE` Hybrid Search (`BM25 + vec + RRF + pread()`)

Ultra-compact on-device hybrid search engine modeled on [`tobi/qmd`](https://github.com/tobi/qmd)
v2.9.0 (`BM25` + vector cosine + `RRF k=60` + domain context tree + `#docid:offset:len`
zero-RAM `pread()` slice retrieval), built in pure zero-`float`, zero-`libm` C for Huawei E171
(`ARM926EJ-S` / `ARMv5TE`, `24.3 MiB` `MemTotal`).

## Files & Binary Format (`EQMD v1`)
- `build_mini_qmd.py` — builds 4-byte-aligned `EQMD v1` index (`aparser56.qmdx`: **`48.6 KiB`**
  for all 56 A-Parser OpenAPI cards = `281` FNV-1a BM25 terms, `669` postings, `56 × 384`
  L2-normalized `INT8` `ec61_6l_fp_i4` vectors, domain contexts, and body arena).
- `e171_mini_qmd.c` — standalone static `ARMv5TE` binary (**`491 KiB`** stripped,
  `-O2 -Wall -Wextra -Werror`) with `SMLABB`/`SMLATT` `INT8` dot product, `Q16.16` `RRF(k=60)`:
  - `--search <idx.qmdx> <query> [--vec csv] [-k N]`
  - `--get <idx.qmdx> <docid|action> [offset:len]` (zero-RAM `pread()`)
  - `--bench <idx.qmdx> <iters>`

## Verified Benchmark (`56` Held-Out `Qwen3.8` RU/EN Queries, `omarchy`)
| Mode | `Top-1` | `Top-5` | Latency |
|---|---|---|---|
| `BM25` only (`lex`) | `34/56` (`0.607`) | `46/56` (`0.821`) | `< 5 µs` |
| **`HYBRID RRF (k=60)`** | **`45/56` (`0.804`)** | **`55/56` (`0.982`)** | **`5 µs`** (`200K/s`) |
| `VEC` only (`ec61_6l_fp_i4`) | **`49/56` (`0.875`)** | **`56/56` (`1.000`)** | `< 5 µs` *(excl. encoder)* |

- **Host (`omarchy`):** `QMD_GET #af5c6a scheduler.upsert 0:72` → **`6 µs`**; `QMD_BENCH` → **`5 µs`/search**.
- **Live on `CD1E153M` (`3-3.3.2`, `zImage-mqmd` `2.1 MiB`, `MemFree=22,128 kB` / `21.6 MiB`):**
  - `QMD_BENCH` (`500` iters, `BM25` + `56×384` `INT8` `vec` + `RRF k=60`): **`1,743 µs`/search (`574 searches/s`)**.
  - `QMD_GET #af5c6a 0:72`: **`152 µs`**; `QMD_GET config.get` (`230 B`): **`92 µs`**.
  - `SEARCH RU` (`"список задач"`): **`152 µs`** (all top-3 `tasks.*`); `SEARCH EN` (`"restart daemon"`): **`91 µs`** (`TOP-1: #e0b0fc server.restart`).
  - Clean `BYE_WDT_RESET` → stock **`12d1:1436`**.
