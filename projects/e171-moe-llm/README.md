# `e171-moe-llm` — Zero-Float `Sparse MoE` + `SD-Embeddings` Micro-LLM

Standalone integer-only C inference engine (`INT8` and `BitNet b1.58`, zero
`float`, zero `libm`) designed for Huawei E171 (`CD1E153M` / `MSM6290`,
`ARM926EJ-S`, `ARMv5TE`, ~18–21 MiB free RAM under `zImage-runtime`).

## Architecture Highlights
- **GQA (`n_heads` / `n_kv_heads`)**: cuts KV-cache RAM by `n_heads / n_kv_heads`.
- **Sparse MoE FFN (`n_experts`, `top_k=1`)**: activates 1 expert per token.
- **Weight Sharing (`loop_count`)**: repeats transformer blocks for extra depth
  with zero additional RAM.
- **External `tok_embeddings` (`.emb`)**: reads 1 row per token via `pread()`
  (e.g. from `microSD`), keeping input embeddings out of SDRAM.
- **Fixes over draft snippets**: `per-row` `Q16.16` scales (no underflow),
  `int64_t` multiply before shift, tail-safe matmul for any `in_dim`, and
  exact `isqrt_u64` + `rmsnorm_q16` + `quantize_act_int8` + `softmax_q16`.

## Target RAM Budget (Example: `dim=256, 6L, GQA 8/2, 4x SwiGLU 384`)
| Variant | Transformer | `4K` tied emb | `16K` `lm_head` (input on SD) | Active MAC/tok |
|---|---|---|---|---|
| `INT8` | `~7.7 MiB` | `~8.7 MiB` | `~11.7 MiB` | `~2.75M` |
| `BitNet 1.58-bit` | `~1.9 MiB` | `~2.9 MiB` | `~5.9 MiB` | `~2.75M` |

## Verification Contract
- **Hypothesis:** Zero-`float` C engine executes `INT8` and `BitNet 1.58-bit`
  `Sparse MoE` forward passes with external `pread()` embeddings and exact
  integer parity against the Python reference.
- **Pass Criterion:** `gcc -O2 -Wall -Wextra -Werror` builds cleanly and
  `test_moe_parity.py` reports `PARITY_OK` (`max_logit_diff == 0`) for both
  weight modes (`INT8` and `1.58-bit`).

## Verified Results (2026-12-30)
- **Host (`ozx1nano`, `gcc -O2 -Wall -Wextra -Werror`):** `4/4` `PARITY_OK` (`int8_tied_loop2 next=1`, `bitnet_ext_emb_loop2 next=1`, `bitnet_tmac_multitile next=16`, `int8_tied_packed_wide next=11`, all `max_diff=0`).
- **Live Huawei E171 (`3-3.3.2`, RAM-boot `zImage-ai-bench` `2.3 MiB`, `511 KiB` static `ARMv5TE` ELF, clean `REBOOT` → `12d1:1436`):**
  - Parity: `bitnet_tmac` → `NEXT=16`, `int8_wide` → `NEXT=11` (exact match with Python host).
  - `--bench int8 tiny 8`: `weights_kb=2544`, `mf_after_kb=19096`, **`63,385 µs/tok`** (`15.8 tok/s`).
  - `--bench bitnet tiny 8`: `weights_kb=960`, `mf_after_kb=20684`, **`57,224 µs/tok`** (`17.5 tok/s`).
  - `--bench bitnet 6m 4`: `weights_kb=2416`, `mf_after_kb=19212`, **`116,539 µs/tok`** (`8.6 tok/s`).
  - `--bench bitnet 15m 4`: `weights_kb=4927`, `mf_after_kb=16696`, **`173,225 µs/tok`** (`5.8 tok/s`).
  - `--sd-bench /mnt/bin/busybox 256 200`: **`2,783 µs/row`** random `pread()` from `microSD ext3`.
