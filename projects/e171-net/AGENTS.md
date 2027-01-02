# AGENTS.md — `projects/e171-net`

## Live Hardware & Tunnel Safety
- Before rebooting or booting `zImage-net` on `3-3.3.2`, check `pgrep -af run_stage2` and `fuser -v /dev/ttyUSB*` on `ozx1nano`. Never kill or interrupt another active session's process.
- `e171-hsusb-ncm.c` enforces `SAFETY_TIMEOUT_S = 180U`. Booting via `e171_net_boot.py` alone does **not** arm `KEEP`: immediately call authenticated `GET /api/status` (or `/api/diag`) after HTTP comes up. Calling only `/api/apps` or `/apps/*` leaves the 180 s reset armed.
- If `http://127.0.0.1:18080/` shows `Main_Login.asp` (`ASUS Login`) instead of E171, check `lsusb` on `ozx1nano` first: when `169.254.7.2` disappears from USB, `ozx1nano` routes the forwarded IP through default gateway `192.168.1.1`.

## Model Hub Product Defaults
- **RU-first priority:** sort Russian-capable models first (`RU + Laptop first`) and keep Russian labels/toggle (`RU` default). Mark non-RU TTS models clearly (`no RU`).
- **Hardware target:** optimize defaults and diagnostics for **CPU and laptop AMD/Intel integrated GPUs (`<= 400 MB`, `q4f16`/`q8`)**, not discrete desktop GPUs. Flag `> 400 MB` models as `Heavy` with pre-load confirmation.
- **Simplified UX:** keep one primary `Load` button with automatic GPU/CPU backend selection, plain-language fit badges, and `localStorage` GPU-failure memory. Per-card `GPU | CPU` toggles stay hidden behind an opt-in checkbox in `Tools`.
- **Zero-CDN & privacy:** zero external CDN requests on startup (lazy `import()` on click only). Never hardcode personal Tailscale hostnames (`*.ts.net`) inside bundled UI assets.

## Model Engine & UI Verification Gate
- Before adding a model to `catalog.json`, verify live Hugging Face `config.json` `model_type`, exact `onnx/*.onnx` filenames, and CDN ESM exports (`gliner` -> `gliner.js`, `Florence-2` -> `Florence2ForConditionalGeneration`, `Kokoro` -> `kokoro-js`, `lfm2_vl`/`gradium_phonon_tts` -> `@huggingface/transformers@4.4.0`, `idefics3`/`lfm2_vl` -> `vlm_chat`).
- Never use substring-only slug matching against Cache Storage URLs (e.g., `whisper-tiny` collides with `whisper-tiny.en`); match full `m.id` or boundary-delimited segments.
- Before committing UI changes, pass:
  1. `NODE_USE_ENV_PROXY=0 node --check` on modified JS / extracted `<script>`
  2. `python projects/e171-net/test_mock.py`
  3. `.agents\skills\impeccable\scripts\impeccable.cmd detect --json` on file and live mock URL (`0` findings target)
  4. Visual browser QA (`0` console errors, `0` startup CDN requests, desktop + `390x844` mobile)
