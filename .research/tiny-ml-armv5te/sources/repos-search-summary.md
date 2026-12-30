# Source Notes — `search_web` Summary (Direct Fetch Blocked by Local Proxy)

- **Canonical URLs referenced:**
  - `https://github.com/TilelliLab/atome-lm` (Apache-2.0)
  - `https://github.com/slvDev/esp32-ai`
  - `https://github.com/microsoft/T-MAC`
  - `https://github.com/karpathy/llama2.c`
  - `https://github.com/kroggen/mamba.c`
  - `https://github.com/Zhayr1/bitmamba.cpp`
  - `https://github.com/ARM-software/CMSIS-NN`
  - `https://github.com/OHF-Voice/micro-wake-word`
- **Access date:** 2026-12-30
- **Engine:** `search_web` tool
- **Fidelity:** `partial` (`search-summary` only — direct `urllib` fetch failed with local proxy `501 Unsupported method ('CONNECT')`; see `search-log/fetch-log.md`). Do not treat as verbatim page snapshots.

## Key Reported Facts (from `search_web` summaries)
- **TilelliLab/atome-lm:** Ternary weights `{-1, 0, +1}`, routed 3-pathway hybrid block (inspired by Hymba/MossNet), byte-level tokenizer, zero-heap C99 engine (~2.6 KB code), base-3 packing (5 trits/byte). Ships `60K` default and `944K` TinyStories (`atome_944k.bin`, ~272 KB). Verified bit-exact Python↔C99 parity on ARM Cortex-M3 (QEMU) and targets ESP32.
- **slvDev/esp32-ai:** ~28.9M total params (`14.9 MB`, 4-bit quantized) trained on TinyStories on ESP32-S3 (`9.5–9.88 tok/s`). Uses Per-Layer Embeddings (PLE): ~559K dense core in SRAM, ~25M lookup table memory-mapped in flash (~450 bytes read/token), remaining blocks/head in 8 MB PSRAM.
- **microsoft/T-MAC:** Lookup-table mixed-precision GEMM kernel library for 1–4 bit weights on CPUs/NPUs; eliminates dequantization overhead. Reported 2–4× speedup vs `llama.cpp` on NEON/AVX CPUs (requires `tbl`/`pshufb` vector ops for full kernel).
- **karpathy/llama2.c:** Minimal single-file C99 inference (`run.c`/`runq.c`) + PyTorch training & `Q8_0` export pipeline. Baseline community pattern for embedded ports.
- **kroggen/mamba.c & Zhayr1/bitmamba.cpp:** Minimal pure-C SSM inference (`O(1)` recurrent state, no growing KV-cache); BitMamba-2 combines 1.58-bit ternary linear layers with Mamba-2 (often hybrid float state).
- **ARM-software/CMSIS-NN:** Optimized `int8`/`int16` kernels for Cortex-M (often paired with TFLM).
- **OHF-Voice/micro-wake-word:** Open-source TensorFlow wake-word detector and synthetic sample pipeline for low-power MCUs (ESPHome / Home Assistant).
