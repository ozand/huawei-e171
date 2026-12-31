# `e171-edgecoder` — Pretrained DeBERTa-v2 Encoder on Huawei E171 (`ARMv5TE`)

Zero-`float`, zero-`libm` static `ARMv5TE` DeBERTa-v2 inference engine (`503 KiB` stripped)
running factorized-embedding **EdgeCoder** models directly on Huawei E171
(`CD1E153M` / `ARM926EJ-S`, `24.3 MiB` `MemTotal`, no FPU/NEON):

- **Formats:** `EEMB v1` (`INT8` factorized `128`-d token embeddings, `pread()`-friendly) +
  `EENC v1` (`INT8`, `INT4` nibble-packed with `SMLABB`/`SMLATT`, `BitNet5` base-3 `T-MAC`).
- **Active-span relative attention:** projects only the `2n - 1` active relative rows per
  layer instead of all `1,024` rows (`33×` faster at `n=16`).
- **Host-assisted tokenization:** `edgecoder_bridge.py` runs `UnigramTok` (pure stdlib) on the
  host and sends comma-separated IDs via `e171-mcp` (`enc_embed` over `MCPC_RUN` COBS).

## Files
- `sf_tok.py` — 0-dependency `.safetensors` reader (lazy `numpy`) + pure-stdlib `UnigramTok`.
- `ref_deberta.py` — NumPy DeBERTa-v2 (`c2c + c2p + p2c`, `share_att_key=True`) reference.
- `export_edgecoder.py` — exports `EdgeCoder-31M` (or pruned `61M`) to `EEMB v1` + `EENC v1`.
- `e171_edgecoder.c` — zero-`float`, zero-`libm` `ARMv5TE` engine (`--embed`, `--bench`).
- `distill_multilingual_qat.py` — prunes `EdgeCoder-Multilingual-61M` (`16L -> 6L`,
  `251K -> 1,274` RU/EN vocab `159.3 KiB`), compares `INT4` vs `BitNet5` QAT.
- `exp_looped_ec61.py` / `exp_int4_qat_ec61.py` — controlled ablation of `loop_count`
  (`3×1`, `3×2` block/stack, `2×3` stack) with and without per-row `INT4` STE QAT.
- `edgecoder_bridge.py` — host tokenizer + offline 56-card OpenAPI semantic RAG demo.

## Verified Results
| Model | Backbone | `.emb` | Fidelity / Accuracy | Speed | RAM Free (`CD1E153M`) |
|---|---|---|---|---|---|
| `EdgeCoder-31M` `INT8` (ref) | `14.19 MiB` | `15.64 MiB` | `cos vs FP32 = 0.9958` | — | — |
| `EdgeCoder-31M` `INT4` (naive v1) | `7.44 MiB` | `15.64 MiB` | `cos vs FP32 = 0.7674`, C parity `0.9791` | `10.32 s` (`n=8`), `20.96 s` (`n=16`), `50.09 s` (`n=32`) live | **`7.0 MiB`** |
| `ec61_6l_fp_i4` (`6L`, `1,274v`) | **`5.69 MiB`** | **`159.3 KiB`** | `acc56=0.888`, `unseen_r@1=0.625`, **C `INT4` `R@1=99/112 (0.884)`**, `R@5=0.982` | `46.2 ms` (`n=8`) / `92.3 ms` (`n=16`) host | ~`8–9 MiB` est. |
| **`ec61_3l_i4qat`** (`3×1`, `INT4` QAT) | **`3.06 MiB`** | **`159.3 KiB`** | `acc56=0.915`, **C `INT4` `R@1=95/112 (0.848)`**, `R@5=0.973` *(no-QAT `3×1`: `R@1=0.830`, `R@5=0.991`)* | `23.4 ms` (`n=8`) host; **`1.28 s` (`n=4`), `1.61 s` (`n=5`), `2.61 s` (`n=8`), `5.33 s` (`n=16`) live** | **`15.5–15.6 MiB`** |
| `ec61_3x2stk_i4` / `_i4qat` (`3×2` stack) | `3.06 MiB` | `159.3 KiB` | Post-hoc: `acc56=0.920`, C `R@1=0.723`; QAT: `pcos=0.394`, C `R@1=0.607` | `46.3–46.5 ms` (`n=8`) host | — |
| `ec61_2x3stk_i4` / `_i4qat` (`2×3` stack) | `2.19 MiB` | `159.3 KiB` | Post-hoc: `acc56=0.893`, C `R@1=0.732`; QAT: `acc56=0.871`, C `R@1=0.688` | `46.4–47.0 ms` (`n=8`) host | — |
| `ec61_6l_bitnet5` (`6L`, `1,274v`) | **`2.71 MiB`** | **`159.3 KiB`** | QAT collapsed (`pair_cos=1.000`, `acc56=0.009–0.031`) | **`16.8 ms`** (`n=8`) host / **`2.86 s`** (`n=5`) live `MCPC_RUN` | **`13.3 MiB`** |

*Takeaway:* looping pretrained DeBERTa-v2 weights (`3×2`/`2×3`) amplifies `INT4` quantization drift in zero-`float` C (`-10..24 pp` vs `3×1`) even with `INT4` QAT and gives no latency win (`~46 ms`, 6 passes). Plain unlooped **`ec61_3l_i4qat`** (`3×1`, `[0,7,15]`) is `1.86×` smaller and `2.0×` faster than `6L` while keeping `R@1=0.848` (`-3.6 pp`). `EENC v1` `flags` still decodes optional `loop_count` (`flags & 0xFF`) / `loop_style` (`(flags >> 8) & 1`, `0=block`, `1=stack`) with `flags=0` backward compatible.

See [`docs/adr/ADR-005-on-device-edgecoder-encoder.md`](../../docs/adr/ADR-005-on-device-edgecoder-encoder.md)
for the hybrid routing decision (`router_56` fast-path `0.07 ms` + `ec61_6l_fp_i4` semantic fallback).
