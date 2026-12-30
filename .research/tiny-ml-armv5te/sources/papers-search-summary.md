# Source Notes — Papers (`search_web` Summary)

- **Canonical URLs referenced:**
  - `https://arxiv.org/abs/2407.09527` — *BitNet b1.58 Reloaded: State-of-the-art Performance Also on Smaller Networks* (Nielsen & Schneider-Kamp)
  - `https://arxiv.org/abs/2509.05488` — *MambaLite-Micro: Memory-Optimized Mamba Inference on MCUs* (Xu et al.)
  - `https://arxiv.org/abs/2305.07759` — *TinyStories: How Small Can Language Models Be and Still Speak Coherent English?* (Eldan & Li)
  - `https://arxiv.org/abs/2402.14905` — *MobileLLM: Optimizing Sub-billion Parameter Language Models for On-Device Use Cases* (Meta)
  - `https://arxiv.org/abs/2402.17764` — *The Era of 1-bit LLMs: All Large Language Models are in 1.58 Bits* (Ma et al.)
- **Access date:** 2026-12-30
- **Engine:** `search_web` tool
- **Fidelity:** `partial` (`search-summary` only — direct `arxiv.org` fetch failed with local proxy `501`).

## Key Reported Facts (from `search_web` summaries)
- **BitNet b1.58 Reloaded (`arXiv:2407.09527`):** Evaluates 1.58-bit QAT on small language (`TinyStories`) and vision (MNIST, CIFAR-10/100) models from **100K to 48M** parameters. Key change: **median** of absolute weights (*AbsMedian*) instead of *AbsMean* reduces outlier sensitivity on small networks. Small 1.58-bit LMs achieve SOTA when hidden layer sizes are doubled; small vision models match/beat 16-bit full precision at the same size.
- **MambaLite-Micro (`arXiv:2509.05488`):** Pure-C, runtime-free Mamba inference engine compiled directly into MCU firmware (`ESP32-S3`, `STM32H7`). Uses handcrafted fused C kernels and lifetime-aware memory layout to cut peak RAM by **83.0%**, with average numerical error `1.7e-5` vs PyTorch and **100% classification consistency** on **Keyword Spotting (KWS)** and **Human Activity Recognition (HAR)**.
- **TinyStories (`arXiv:2305.07759`):** Demonstrates `1M–33M` parameter GPT-style models trained on a restricted synthetic vocabulary (e.g., ~10K tokens, context 256–512) produce coherent grammar. Reported configs include ~1M (8L, `d=64`), ~8M (8L, `d=256`), ~33M (8L, `d=512`). All core models train from scratch in `<= 30 h` on a single V100 GPU.
- **MobileLLM (`arXiv:2402.14905`):** For sub-billion SLMs, **deep-and-thin** layouts beat wide-and-shallow; **embedding sharing** and **immediate block-wise weight sharing** (`MobileLLM-LS`) improve accuracy without increasing parameter count; GQA shrinks memory bandwidth.
- **Base-3 ternary packing math:** `3^5 = 243 <= 256`, so 5 trits pack into 1 byte (**1.6 bits/trit**, ~99.06% of `log2(3) = 1.585` entropy limit) vs 2 bits/trit (4 trits/byte).
