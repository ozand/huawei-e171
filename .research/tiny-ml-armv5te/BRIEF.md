# Research Brief — Tiny ML / Micro-LLM Optimization, Training & Use Cases for ARMv5TE (32 MiB RAM)

- **Mode:** Operational project research (bounded engineering decision support).
- **Project:** `huawei-e171` (`CD1E153M` / `MSM6290`, `ARM926EJ-S` / `ARMv5TE`, no FPU/NEON, 32 KiB I/D-cache, `~21.7 MiB` free RAM in Linux 6.1.119 RAM-boot, `SDCC0` 16 MHz, `CDC ACM`).
- **As-of date:** 2026-12-30.
- **Audience:** Repository owner deciding next steps after live hardware benchmarks of `e171-cmd-router` (`39–115 µs/req`) and `e171-moe-llm` (`4.9–17.4 tok/s` on synthetic weights).

## Decision / Questions
1. **Inference & optimization projects:** Which open-source repos/techniques optimize tiny LLMs, SSMs, or TinyML models on low-memory / no-FPU / no-SIMD CPUs (32 MiB RAM, ARMv5/ARM9/Cortex-M/ESP32-S3)?
2. **Training & distillation:** What works for training/distilling sub-30M models (`INT8`, `1.58-bit` ternary, `Sparse MoE`, `Looped` weight sharing, tiny char-ngram classifiers), especially without exceeding `12–24 GB` VRAM (`RTX 3060` / `RTX 3090 Ti`)?
3. **Use cases:** Which real-world on-device tasks deliver reliable value at `2M–15M` parameters or `< 1 MiB` classic TinyML/DSP?

## Scope & Exclusions
- **Include:** Primary GitHub repos, arXiv papers, official docs accessible publicly.
- **Exclude:** Market sizing, cloud-only LLM serving, models requiring `> 32 MiB` RAM in full residency, `QDSP4000` / `MDSP` proprietary DSP toolchains, modifying the live modem.

## Sufficiency / Stop Criteria
- At least 2–3 opened primary sources per subquestion (captured in `sources/`).
- Clear separation between verified source claims, our live E171 measurements, and hypotheses.
- Actionable recommendation linking directly to `projects/e171-cmd-router/` and `projects/e171-moe-llm/`.
