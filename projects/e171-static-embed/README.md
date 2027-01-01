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
- **`418×` faster (`pread`) → `3,307×` faster (RAM `.htbl`) and `+4.1 MiB` more free RAM** than `ec61_3l_nce_mrl` (`1.18 ms` vs `3,896 ms`, `18.1 MiB` vs `14.0 MiB`).

## RAM-Cached `.htbl` & Track #2 Universal Hybrid RAG (`zImage-rag` `3.80 MiB`, `SHA-256: 86a472e4...825a`)

Added automatic `.htbl` RAM cache (`125 KiB`, fallback `--no-htbl-cache` to `pread()`) in [`e171_static_embed.c`](e171_static_embed.c), universal zero-synonym [`build_docs_qmdx.py`](build_docs_qmdx.py) (`docs_rag.qmdx`: `75.2 KiB`, `12` docs, `2,450` terms, `4,409` postings), and [`rag_runner.c`](rag_runner.c).

**Live `CD1E153M` A/B (`pread` vs `RAM` `.htbl`, `MemFree = 18.1 MiB`):**
| Benchmark | `pread` `.htbl` | `RAM` `.htbl` (`125 KiB`) | Speedup | Result (bit-exact) |
|---|---|---|---|---|
| `--bench status` | `609 µs` | **`306 µs`** | **`2.0×`** (`3,268/s`) | `sink=-1927` |
| `docs_rag` indexing (`12` docs) | `3,635 ms` | **`171 ms`** | **`21.2×`** | `hit=340/351` |
| `docs_rag` query (`20` RU/EN) | `17.88 ms` | **`1.20 ms`** | **`14.9×`** | `R@1=11/20, R@5=19/20` |
| `ap56_hard56` indexing (`56` docs) | `1,568 ms` | **`123.6 ms`** | **`12.7×`** | `hit=622/624 (99.7%)` |
| `ap56_hard56` query (`56`) | `9.32 ms` | **`1.18 ms`** | **`7.9×`** (`3,307×` vs `ec61`) | `R@1=17/56, R@5=31/56` |

**Live `CD1E153M` Universal `docs_rag` (0 A-Parser words, 0 synonyms, `20` RU/EN queries):**
| Mode (`ragrun wb wv k`) | `R@1` | `R@5` | Wall `semb` + `qm` |
|---|---|---|---|
| **`BM25F` only (`1 0 30`)** | **`16/20 (80.0%)`** | **`20/20 (100.0%)`** | `0` + `22.3 ms` |
| `StaticEmbed` only (`0 1 30`) | `11/20 (55.0%)` | `19/20 (95.0%)` | `30.9` + `24.2 ms` *(pure `1.20 ms`)* |
| `Hybrid RRF` (`1 1 30`) | `13/20 (65.0%)` | **`20/20 (100.0%)`** | `30.8` + `24.1 ms` |
| `Hybrid RRF` (`2 1 30`) | `14/20 (70.0%)` | **`20/20 (100.0%)`** | `30.0` + `23.3 ms` |
| `Hybrid RRF` (`1 2 30`) | `12/20 (60.0%)` | **`20/20 (100.0%)`** | `30.7` + `24.2 ms` |

- **Takeaway:** On technical RU/EN docs with exact identifiers, universal `BM25F` (`e171-mini-qmd-univ`, **0** synonyms) leads `R@1` (`16/20`), while `StaticEmbed` provides zero-shot cross-lingual recall (`19/20 R@5`, **`20/20 R@5`** in every hybrid mode). Best universal policy: **`BM25F` primary + `StaticEmbed` (`1.18 ms`) on `miss`/weak score**.
- **Next:** Track #3 — universal `pi.dev`-style tool router (`read`/`write`/`edit`/`bash`/`rag_search`/`chat`).
