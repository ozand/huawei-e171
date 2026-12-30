# Synthesis — Tiny ML Optimization, Training & Use Cases for Huawei E171 (`ARMv5TE`)

Date: 2026-12-30. Evidence basis: `search_web` summaries (`sources/repos-search-summary.md`,
`sources/papers-search-summary.md`; direct HTTP capture blocked by local proxy `501`)
cross-referenced with **live hardware measurements** on `CD1E153M` / `MSM6290`
(`~21.7 MiB` free RAM, `ARM926EJ-S`, 32 KiB I/D-cache, `SDCC0` 16 MHz, no FPU/NEON).

## 1. Optimization Projects & Techniques (Compared to Our E171 Engine)

| Project / Method | Key Technique | What Transfers Directly to E171 (`ARMv5TE`) | Limitation / Gap |
|---|---|---|---|
| **`TilelliLab/atome-lm`** | Ternary `{-1,0,+1}`, **base-3 packing (5 trits/byte = 1.6 b/w)**, byte tokenizer, zero-heap C99, routed 3-pathway block | **5 trits/byte** drops directly into our `TMAC_LUT[k][256]` (`243 <= 256`): **-20% RAM**, **-25% lookups/adds** with 0 extra LUT memory! | Byte tokenizer lengthens Russian sequences vs 2K–4K BPE |
| **`slvDev/esp32-ai`** | **Per-Layer Embeddings (PLE)** on flash (`~450 B/tok`) + tiny dense core (`559K` SRAM) + 4-bit weights | Matches our `SD-embeddings` design (`pread` `193 µs` cold / `39–48 µs` cached on E171) | `esp32-ai` uses XIP flash & `ESP32-S3` vector ops; E171 reads `ext3` via `SDCC0` 16 MHz |
| **`microsoft/T-MAC`** | Lookup-table matmul replacing dequantization | **Scalar T-MAC LUT in 32 KiB D-cache** already gave us **`1.47–1.60×`** speedup on live E171 (`v2`) | Full `T-MAC` requires ARM NEON `tbl` / x86 `pshufb` |
| **`MambaLite-Micro`** (`2509.05488`) | Runtime-free pure-C Mamba, operator fusion, lifetime-aware layout (`-83%` peak RAM) | **`O(1)` state** avoids growing KV-cache on long telemetry/audio streams | Reported engine targets float MCU paths; E171 needs fixed-point SSM (`Q15`/`Q31`) |
| **`MobileLLM`** (`2402.14905`) | Deep-and-thin, embedding sharing, block-wise weight sharing (`loop_count`), GQA | Already implemented in `e171_moe.c` (`tied_head`, `GQA`, `loop_count`) | Looping trades linear latency for RAM |
| **`CMSIS-NN` / `micro-wake-word`** | `int8`/`int16` fixed-point conv/DSP kernels | Best match for audio/sensor workloads on `ARMv5TE` (`SMLABB`/`QADD`, `30.8 MMAC/s` measured) | Not designed for autoregressive text generation |

## 2. Training & Distillation Insights (Sub-30M Models)

1. **Use `AbsMedian`, not `AbsMean`, for small BitNet QAT (`arXiv:2407.09527`):**
   - Our current `train_moe_torch.py` uses `self.weight.abs().mean(dim=-1, keepdim=True)`.
   - *BitNet b1.58 Reloaded* specifically reports that **median** (`abs().median()`) stabilizes training on `100K–48M` networks and reduces outlier distortion — **high-ROI 1-line improvement** before real training!
   - It also notes doubling hidden width helps 1.58-bit small LMs compete with full precision.
2. **Constrained synthetic data beats internet dumps (`arXiv:2305.07759`):**
   - `1M–33M` models achieve grammatical coherence only on **narrow, clean, synthetic corpora** with a compact vocabulary (e.g., `2K–10K` tokens).
   - Fits our hardware cleanly: **sequence-level distillation** from a 7B/14B teacher into `e171-moe-llm` `6m` (training takes `< 1–2 h` on a single GPU; TinyStories notes `<= 30 h` even on a V100 for up to 33M).
3. **Budget-aware Russian tokenization:**
   - Byte-level (like `atome-lm`) eliminates embedding RAM completely, but Cyrillic UTF-8 is 2 bytes/char (~2× longer sequences). A **domain-specific 2K–4K BPE** (or `SD-embeddings` for input + `2K–4K` output head) is better for Russian command/status text.
4. **Always compare `INT8` vs `1.58-bit` on the exact same held-out dataset:**
   - Live E171 shows `6m INT8` (`6.20 MiB`, `7.46 tok/s`) already fits comfortably with `14.1 MiB` free RAM; `1.58-bit` only wins cleanly if it preserves task accuracy or enables jumping to `15m–30m` (`4.8 MiB` for `15m BitNet`).

## 3. Proven & Realistic Use Cases at `<= 32 MiB` RAM

| Tier | Model Class | Measured / Expected E171 Fit | High-Value Use Cases |
|---|---|---|---|
| **Tier 1 (Best ROI)** | Char n-gram / linear (`e171-cmd-router`) | **`39–115 µs/req`**, `40 KiB` (live) | RU/EN command routing, intent classification, MCP tool selection, zero hallucination |
| **Tier 2 (DSP Native)** | Fixed-point audio/sensor (`kissfft-dsp`, `MambaLite-Micro`-style SSM, `micro-wake-word`) | **`659 µs` / 256-pt FFT** (live); KWS/HAR proven at MCU scale | Wake-word detection, VAD/noise gate before cloud STT, vibration/RF/DIAG anomaly classification, cell telemetry sequence scoring |
| **Tier 3 (Generative Micro-LLM)** | `e171-moe-llm` `2m–6m` (or `15m BitNet`) + optional `SD-embeddings` | **`5.75–17.39 tok/s`** (live, synthetic weights) | Domain-locked status summaries, constrained template/JSON completion, offline synthetic demo / interactive protocol helper, tiny RAG formatter over `microSD` notes |
| **Tier 4 (Hybrid Gateway)** | `tinybot` / `e171-mcp` + cloud/LAN LLM | Live (`12` MCP tools, `17.7–21.1 MiB` free) | Local filtering/DSP/storage on E171, open-ended reasoning offloaded over USB |

## 4. Counterevidence, Limitations & Gaps
- **Synthetic weights ≠ quality:** Our E171 `tok/s` benchmarks measure compute/memory speed only; actual RU/EN generation quality at `2m–15m` (especially `1.58-bit` MoE) is **unverified until trained**.
- **Direct page captures unavailable:** Proxy `501` prevented verbatim snapshots of GitHub/arXiv; exact hyperparameters from full papers (e.g., exact group size in `esp32-ai`, exact cycle counts in `MambaLite-Micro`) should be double-checked when implementing a specific port.
- **No direct Russian TinyStories benchmark opened** in this bounded pass.
