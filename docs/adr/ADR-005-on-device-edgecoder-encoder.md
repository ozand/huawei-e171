# ADR-005: On-Device `EdgeCoder` DeBERTa-v2 Encoder (`EENC v1` + `EEMB v1`) on E171

**Status**: Accepted — Implemented (`#46`–`#49`)
**Date**: 2026-12-30
**Authors**: ozand, Antigravity
**Supersedes**: None
**Related**: `#46`, `#47`, `#48`, `#49`, `ADR-001`, `ADR-003`, `ADR-004`

## Context
`char_ngram_q15` (`router_56.bin`, `898 KiB`, `0.07 ms`) achieves `90.7%` on known
A-Parser methods but cannot generalize to unseen domains or perform semantic retrieval.
Unlike `TinyASR` (`31.85 MiB` gzip, `~100 MiB` RAM) or `0.5B` decoders, **EdgeCoder**
uses factorized token embeddings (`128`-d → `384`-d) and single-pass encoding with no KV cache.

## Decision
1. **Binary formats:** `EEMB v1` (`INT8` embeddings, `pread()` offload) + `EENC v1`
   (`INT8`, `INT4` nibble-packed `SMLABB`/`SMLATT`, `BitNet5` base-3 `T-MAC`), zero-`float`
   `ARMv5TE` C engine (`projects/e171-edgecoder/e171_edgecoder.c`, `503 KiB` stripped).
2. **Active-span relative attention:** project only `2n - 1` active relative rows per layer.
3. **Host-side tokenization:** `e171-mcp` exposes `enc_embed` (13th tool) accepting host-tokenized IDs over `MCPC_RUN` COBS (`>64 B` safe).
4. **Hybrid routing rule:** `router_56.bin` (`0.07 ms`) remains the fast-path for fixed known methods; pruned **`ec61_6l_fp_i4`** (`5.69 MiB` + `159.3 KiB` RU/EN `.emb`, `acc56=0.888`, `unseen_r@1=0.625`) is the semantic fallback / offline RAG encoder.

## Alternatives Considered
- **Short post-hoc `BitNet5` QAT on pretrained DeBERTa-v2:** fastest (`2.71 MiB`, `2.86 s` live on E171, `13.3 MiB` free RAM), but collapses (`pair_cos=1.000`, `acc56=0.009–0.031`) with both `AbsMedian` (`CE+KD+var`) and `AbsMean` (`CE`-only). Requires full `SubLN`/`BitLinear` pretraining.
- **Looped / weight-shared pretrained DeBERTa-v2 (`3×2` block/stack, `2×3` stack `INT4`):** tested with and without per-row `INT4` STE QAT (`exp_looped_ec61.py`, `exp_int4_qat_ec61.py`). Unlike scratch-trained `SubLN` `BitLinear` decoders (`e171-moe-llm`), looping pretrained `INT4` layers amplifies quantization error in zero-`float` C (`R@1=0.696–0.732` post-hoc, `0.607–0.688` QAT on 112-query 56-card RAG) with no speedup (`46.3–47.0 ms` = 6 passes). Plain **`ec61_3l_i4qat`** (`3×1`, `[0,7,15]`, `3.06 MiB`, `23.4 ms`, C `R@1=0.848`) strictly dominates looped variants.
- **Full `16L`/`251K` `EdgeCoder-Multilingual-61M`:** rejected (`270.88 MiB` FP32, `~28.7 MiB` `INT8` backbone exceeds RAM).
- **On-device C `128K`/`251K` SentencePiece tokenizer:** rejected (unnecessary complexity vs host IDs over COBS).

## Test Contract
| Claim | Test | Result |
|---|---|---|
| `EdgeCoder-31M` export (`15.64 MiB` `.emb`, `14.19 MiB` `INT8`, `7.44 MiB` `INT4`) | `export_edgecoder.py` (`1.0 s`) | `INT8` cos `0.9958`, `INT4` cos `0.7674` |
| Python↔C parity (`e171_edgecoder.c`, zero `float`/`libm`) | `omarchy` `-Wall -Wextra -Werror` | `cos_vs_ref_int4 = 0.9791` |
| Live `CD1E153M` `EdgeCoder-31M` `INT4` (`zImage-ec31` naive v1) | `n=8/16/32` bench, `MemFree` | `10.32 / 20.96 / 50.09 s`, **`7.0 MiB` free** |
| Pruned `6L`/`1,274v` `Multilingual-61M` (`INT4` vs `BitNet5`) | `RTX 3090 Ti` (`48–71 s`) | `INT4`: `5.69 MiB`, `acc56=0.888`, **`unseen_r@1=0.625`** vs teacher `0.188`; `BitNet5`: collapsed (`pair_cos=1.000`) |
| Live `CD1E153M` `e171-mcp-v3` (`13` tools, `enc_embed` `BitNet5` `6L` `T-MAC`) | `zImage-ec-mcp` `MCPC_RUN` COBS | `2.86 s` (`n=5`), **`13.3 MiB` free**, bad-CRC `-32700`, clean `12d1:1436` |
| Zero-`float` C 56-card semantic RAG (`ec61_6l_fp_i4`) | `edgecoder_bridge.py --search` | `3/4` `TOP-1` (`0.93–0.996`), `4/4` right family `TOP-3` |
| Looped vs plain `3L` `INT4` (post-hoc & `INT4` QAT, 112 RU/EN queries) | `exp_looped_ec61.py`, `exp_int4_qat_ec61.py` + `e171_edgecoder.c` | `6L`: `0.884` (`46.2 ms`); **`3×1` QAT**: **`0.848`** (`23.4 ms`, `3.06 MiB`); `3×2` stk: `0.723`/`0.607` (`46.5 ms`); `2×3` stk: `0.732`/`0.688` (`46.4 ms`) |
| Live `CD1E153M` `ec61_3l_i4qat` (`zImage-ec3l` `4.5 MiB`, `-march=armv5te`) | `n=4/5/8/16` via `e171ctl.rt_fetch` | **`1.28 s` (`n=4`), `1.61 s` (`n=5`), `2.61 s` (`n=8`), `5.33 s` (`n=16`)**, **`15.5–15.6 MiB` free**, clean `12d1:1436` |
