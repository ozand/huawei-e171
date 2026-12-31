# Model Hub — Browser AI Research Snapshot (`surf-cli`, 2026-12-31)

Bounded read-only discovery via `surf session=e171-model-research` against live Hugging Face `transformers.js` and `gliner` ONNX listings.

> [!NOTE]
> These candidates are **discovered, not yet wired or load-tested** in `Model Hub v2.0.0`. Verify exact `onnx/*.onnx` filenames, license, and runtime class (`pipeline`, `AutoModelForImageTextToText`, `gliner`, `kokoro-js`, etc.) before promoting into `catalog.json`.

## 1. OCR, Tables, Charts & Document Parsing
- **`onnx-community/granite-docling-258M-ONNX`** — IBM Granite Docling 258M (`Image-Text-to-Text`, `2.14k`, Oct 2025): full document layout, tables, equations, reading order to DocTags/Markdown.
- **`Xenova/table-transformer-structure-recognition-v1.1-all`** — newer v1.1-all (`Object Detection`, `566` vs `328` for v1.0).
- **`Xenova/table-transformer-structure-recognition-v1.1-fin`** — financial table structure (`65`).
- **`northlight-ai/chart-to-table-multilingual-small`** — charts → table (`0.3B`, multilingual, `77`, updated ~1 mo ago).
- **`tpendragon/chandra-ocr-2-ONNX`** (`103`, updated 24d ago) and **`wolfofbackstreet/GLM-OCR-ONNX-q4f16`** (`33`, Jun 2026) — candidate WebGPU OCR VLMs.
- **`onnx-community/Florence-2-large-ft`** (`2.78k`, May 2025) — larger VLM/OCR twin to `Florence-2-base-ft`.

## 2. GLiNER, PII Masking & Security Guards
- **`knowledgator/gliner-pii-edge-v1.0`** (`48.7k`, updated 10d ago) — compact edge PII extractor.
- **`onnx-community/gliner_multi_pii-v1`** (`1.68k`) — multilingual PII masking (needs `gliner.js` engine check).
- **`onnx-community/GLiNER2.5-Decide-ONNX`** (`1.23k`, Oct 2026) — GLiNER decision/classification.
- **`Horizon-Labs/prompt-injection-guard-base`** (`0.3B`, `7.43k`, updated 22d ago) — browser prompt-injection guard.
- **`Horizon-Labs/pii-redactor-small`** (`0.1B`, `2.1k`, Nov 2026) — `token-classification` PII redactor.

## 3. Embeddings & Rerankers (synergy with `e171-mini-qmd`)
- **`onnx-community/granite-embedding-97m-multilingual-r2-ONNX`** (`97M`, `98k`, Jun 2026) — fast RU/EN embeddings.
- **`onnx-community/embeddinggemma-2-ONNX`** (`277k`, Oct 2026) — modern compact embeddings.
- **`jinaai/jina-reranker-v2-base-multilingual`** (`0.3B`, `643k`, Oct 2025) — multilingual reranker.
- **`Alibaba-NLP/gte-reranker-modernbert-base`** (`0.1B`, `922k`, Jul 2025) — ModernBERT EN reranker.
- **`nomic-ai/nomic-embed-text-v1.5`** (`0.1B`, `8.43M`, Apr 2026) and **`Xenova/all-MiniLM-L6-v2`** (`8.33M`).

## 4. Next-Gen VLM & Image Segmentation
- **`onnx-community/LFM2.5-VL-450M-ONNX`** (`3.16k`, Oct 2026) — ultra-light multimodal VLM.
- **`onnx-community/gemma-3n-E2B-it-ONNX`** (`2.39k`, Mar 2026) — multimodal Gemma 3n E2B (for discrete GPUs like RTX 3090 Ti).
- **`briaai/RMBG-1.4`** (`44.1M`, `185k`) and **`briaai/RMBG-2.0`** (`0.2B`, `159k`) — background removal (`image-segmentation`).

## 5. Audio — STT & TTS
- **STT:** **`onnx-community/whisper-large-v3-turbo`** (`108k`, updated 3d ago — ideal on RTX 3090 Ti WebGPU), **`onnx-community/whisper-small`** (`300k`), **`onnx-community/whisper-base_timestamped`** (`134k`).
- **TTS:** **`onnx-community/Kokoro-82M-v1.0-ONNX-timestamped`** (`25.5k`), **`onnx-community/Supertonic-TTS-2-ONNX`** (`6.37k`, Jan 2026), **`onnx-community/phonon-31m-en-ONNX`** (`31M`, `2.57k`, updated 15d ago).

## Recommended Next Additions for `Model Hub v3`
1. Upgrade `table-transformer-structure-recognition` → **`v1.1-all`**.
2. Add **`granite-docling-258M-ONNX`**, **`chart-to-table-multilingual-small`**, **`whisper-large-v3-turbo`**, **`briaai/RMBG-1.4`**, **`granite-embedding-97m-multilingual-r2-ONNX`**, **`jina-reranker-v2-base-multilingual`**, **`gliner-pii-edge-v1.0`**, and **`prompt-injection-guard-base`** (each behind a verified engine handler).
