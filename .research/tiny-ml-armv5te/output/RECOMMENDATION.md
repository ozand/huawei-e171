# Actionable Recommendation — Next Steps for `huawei-e171` ML Track

Based on `.research/tiny-ml-armv5te/synthesis/FINDINGS.md` and live E171 benchmarks (`v2`):

1. **Immediate code upgrade (zero risk, high gain) — `5 trits/byte` base-3 packing for `BitNet`:**
   - Borrowed from `atome-lm` (`3^5 = 243 <= 256` -> `1.6 b/w` instead of `2.0 b/w`).
   - Fits directly into our existing `TMAC_LUT[k][256]` (zero extra LUT RAM): **-20% RAM** and **-25% inner-loop lookups/adds**.
2. **Immediate training upgrade — `AbsMedian` quantization for small `BitNet` QAT:**
   - From `BitNet b1.58 Reloaded` (`arXiv:2407.09527`, `100K–48M` models): switch `train_moe_torch.py` from `abs().mean()` to `abs().median()` and run a clean A/B against `INT8` on the same `6m` architecture.
3. **Recommended order of real-world prototypes:**
   - **First (fastest real utility):** Expand `e171-cmd-router` to 20–40 RU/EN intents for E171/MCP (`39–115 µs/req`, deterministic).
   - **Second (real generative test):** Sequence-level distill a clean narrow RU/EN command/status dataset into `e171-moe-llm` **`6m INT8`** (`6.2 MiB`, `7.46 tok/s`) vs **`6m BitNet`** (`~1.9 MiB` with base-3, `8.6–10+ tok/s`) using `RTX 3090 Ti` (`T:\Code\.venv-e171-ml`) or `omarchy` (`RTX 3060`).
   - **Third (optional DSP/sensor track):** `MambaLite-Micro`-style tiny fixed-point sequence classifier or `micro-wake-word`/VAD on top of verified `kissfft-dsp` (`659 µs`/FFT).
4. **Do not pursue right now:** `0.5B` streaming from `microSD`, byte-only tokenization for Russian without testing sequence length blowup, or flashing Linux into `0:AMSS` NAND.
