# `e171-static-embed` — Universal `Model2Vec / Potion` `INT8` `EEMB v1` Encoder (`#67`)

Domain-agnostic, zero-`float`, zero-`libm`, `ARMv5TE` (`SMLABB`/`SMLATT`) static embedding
engine streaming **`minishlab/potion-multilingual-128M`** (PCA-ordered `256`-d, distilled
from `BAAI/bge-m3` across 101 languages; `[0:128]` holds `2.46×` more energy than `[128:256]`)
directly from **`EEMB v1`** (`ADR-005`) + **`ESLT v1`** sorted FNV-1a token table via `pread()`.

## Files & Formats
- [`export_static_embed.py`](export_static_embed.py) — pure stdlib exporter (no `torch`/`numpy`/`safetensors`) selecting lowercase-deduped RU/EN tokens (0 hash collisions at `16K` and `48K`), `p99.9` clipped global `INT8` quantization into:
  - **`.eemb` (`EEMB v1`):** `16 B` header (`magic=0x45454D42, vocab, dim, scale_q24`) + `vocab × stride` signed `int8_t` rows.
  - **`.htbl` (`ESLT v1`):** `16 B` header (`magic=0x45534C54, n_entries, 0, 0`) + sorted `<2I` `(fnv1a_32(utf8), row_id)` pairs (`8 B`/entry).
- [`e171_static_embed.c`](e171_static_embed.c) — **`491 KiB`** stripped static `ARMv5TE` (`-O2 -Wall -Wextra -Werror`, zero `float`/`libm`, `~4 KiB` RAM via `pread()`). Supports `--embed`, `--bench`, and `--sim`.
  - Tokenization: UTF-8 lowercase (`ё→е`) + greedy longest-prefix SentencePiece (`▁word` + up to 8 pieces/word).
  - Exact integer parity vs Python reference: **`max_abs_diff=0`, `exact=128/128`** across all 5 RU/EN test sentences.
- [`build_eval_sets.py`](build_eval_sets.py) — builds neutral repo-docs RAG TSVs (`12` real docs from `docs/*.md` + `ADR-001..006`, `20` RU/EN queries) and `ap56_hard56` (`56` methods, `hard_56` queries).

## Live `CD1E153M` Benchmark (`zImage-semb` `4.63 MiB`, `SHA-256: 906a6a0d...1a9`)

All `EEMB` / `ESLT` timings below are **100% live on physical Huawei E171 (`CD1E153M`, `ARM926EJ-S`, `ARMv5TE`, clean `REBOOT` → `12d1:1436`)**:

| Model (Vocab / Dim) | `.eemb` + `.htbl` | Eval Set | `R@1` / `R@5` | Token Hit | Index Time | Query Latency | `MemFree` |
|---|---|---|---|---|---|---|---|
| `potion_16k_d64` (`8K` RU + `8K` EN) | `1.00 MiB` + `125 KiB` | `--bench status` | — | `1/1` | — | **`497 µs`** | **`18.1 MiB`** |
| `potion_16k_d128` (`8K` RU + `8K` EN) | `2.00 MiB` + `125 KiB` | `--bench status` | — | `1/1` | — | **`604 µs`** | **`18.1 MiB`** |
| `potion_16k_d64` (zero-shot) | `1.12 MiB` | `docs_rag` (20 RU/EN) | `11/20` / `15/20` (`75%`) | `340/351` | `3.58 s` | `17.50 ms` | `18.1 MiB` |
| **`potion_16k_d128` (zero-shot)** | **`2.12 MiB`** | **`docs_rag` (20 RU/EN)** | **`11/20` / `19/20` (`95%`)** | `340/351` | `3.59 s` | `17.66 ms` | **`18.1 MiB`** |
| `potion_16k_d64` (zero-shot) | `1.12 MiB` | `ap56_hard56` (56) | `11/56` / `26/56` | `622/624` | `1.55 s` | **`8.96 ms`** | `18.1 MiB` |
| **`potion_16k_d128` (zero-shot)** | **`2.12 MiB`** | `ap56_hard56` (56) | `17/56` / `31/56` (`55.4%`) | **`622/624` (`99.7%`)** | **`1.57 s`** | **`9.32 ms`** | **`18.1 MiB`** |
| `potion_48k_d128` *(host `x86` ref, `microSD`)* | `6.00 MiB` + `375 KiB` | `docs_rag` / `ap56_hard56` | `12/20` / `18/20` ; `20/56` / **`40/56` (`71.4%`)** | `96.4%` / `99.6%` | — | *(pending `microSD`)* | — |
| *Compare: `ec61_3l_nce_mrl` (fine-tuned)* | `3.06 MiB` + `256 KiB` | `ap56_hard56` (56, live) | `29/56` / `45/56` (`80.4%`) | — | ~`3.6 min` | **`3,896 ms`** | `14.0 MiB` |

## Key Insights & Next Step
- **`418×` faster and `+4.1 MiB` more free RAM** than `ec61_3l_nce_mrl` (`9.32 ms` vs `3,896 ms`, `18.1 MiB` vs `14.0 MiB`), with **zero training** and **`95%` `R@5` on neutral RU/EN repo docs**.
- **Bottleneck discovered:** `d64` (`8.96 ms`) ≈ `d128` (`9.32 ms`), proving latency is dominated by **`pread()` binary-search probes in `.htbl`** (not `dim=128` dot product). Loading the `125 KiB` `.htbl` into RAM (or using open-addressing) can cut query latency to `< 1 ms`.
- **Natural pairing (Track #2):** combine `e171-static-embed` (`potion_16k/48k_d128`) + universal `e171-mini-qmd-univ` (`BM25F` + `RRF`) for general-purpose `docs/*.md` RAG and `pi.dev`-style tool routing (`read/write/edit/bash/rag_search`).
