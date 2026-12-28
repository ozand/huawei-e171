# `tinybot` — nanobot-inspired MicroPython Agent on E171

Lightweight (~214 lines) alternative to full [`HKUDS/nanobot`](https://github.com/HKUDS/nanobot)
(which requires CPython 3.11+ and 45+ heavy packages like `pydantic`/`cryptography`/`tiktoken`
that cannot run on `ARMv5TE` MicroPython).

- **On-device agent:** [`tinybot.py`](tinybot.py) — 6 tools (`list_dir`, `read_file`,
  `free_mem`, `uptime`, `calc`, `note_save`). `calc` uses a recursive-descent parser
  (no `eval`), `note_save` writes to `/tmp` (`tmpfs`).
- **Host proxy:** [`tinybot_proxy.py`](tinybot_proxy.py) — bridges `/dev/ttyACM*`
  (chunked for the `64 B` `EP1 OUT` limit) to any OpenAI-compatible `/v1/chat/completions`
  endpoint via env vars (`OPENAI_BASE_URL`, `OPENAI_API_KEY`, `OPENAI_MODEL`), with a
  built-in `--mock` server when `OPENAI_BASE_URL` is unset.
- **Kernel/runtime build:** [`../../scripts/stage7/`](../../scripts/stage7/)
  (`build_micropython.sh`, `e171-hsusb-acm-s7.c`, `e171-s7-init.c`,
  `build_stage7_mpy.sh`, `test_micropython_ram.py`).

## Verified Live Run (`stage7_TINYBOT_LIVE2.log`, 2026-12-28)

- `micropython-armv5te`: **`839 KiB`** static (`json`, `time`, `gc`, `mpz`, `Tag_CPU_arch: v5TE`).
- `zImage-stage7-mpy`: **`2.3 MiB`** (RAM-boot only, zero NAND writes).
- Free RAM: **`21,128 kB`** (`gc_free=1,012,208 B`, `gc_alloc=12,304 B`).
- Tools verified: `free_mem`, `uptime`, `calc` (`1099511627783`), `note_save`,
  `read_file`, `list_dir` in **6.28 s** total (mock OpenAI endpoint).
- Safety check: `calc` rejected `_` (`{'error': 'bad char: _', 'action': 'error'}`).
- Clean `REBOOT` -> `12d1:1436`.
- Tracked in [Issue #15](https://github.com/ozand/huawei-e171/issues/15).
