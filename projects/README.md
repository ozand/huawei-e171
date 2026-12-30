# Projects on Huawei E171 (`CD1E153M` / `MSM6290`)

Dual-mode layout: stock `0:AMSS` stays intact on internal NAND (`#14` closed as
dual-mode Variant A), so the modem retains `AT`/`DIAG` radio telemetry while
RAM-boot runs `Linux 6.1.119`, `BusyBox 1.36.1`, `MicroPython v1.24.1`, and
`ARMv5TE` DSP workloads.

| Project | Issue | Mode | Status |
|---|---|---|---|
| [`tinybot/`](tinybot/) | [#15](https://github.com/ozand/huawei-e171/issues/15) | RAM-boot (`MicroPython` + `CDC ACM`) | Verified live (6/6 tools, mock OpenAI endpoint, `21.1 MiB` free) |
| [`kissfft-dsp/`](kissfft-dsp/) | [#16](https://github.com/ozand/huawei-e171/issues/16) | RAM-boot (`ARMv5TE` Q15 vs float) | Verified live (**`3.63×`** Q15 speedup, `659 µs` / 256-pt FFT) |
| [`diag-telemetry/`](diag-telemetry/) | [#17](https://github.com/ozand/huawei-e171/issues/17), [#25](https://github.com/ozand/huawei-e171/issues/25) | Stock `0:AMSS` (`12d1:1436`, `/dev/ttyUSB*`) | Verified live (`at_diag_probe.py` + `diag_logger.py` JSONL, raw) |
| [`cardputer-sidecar/`](cardputer-sidecar/) | [#18](https://github.com/ozand/huawei-e171/issues/18), [#19](https://github.com/ozand/huawei-e171/issues/19) | `CDC ACM` COBS/JSON spec + Python codec + `no_std` Rust crate | Verified live (`Cardputer ADV` `esp-rs` ↔ `E171` 3-way roundtrip, `0xfbdf`, `PEAK_BIN=17`) |
| [`rust-armv5te/`](rust-armv5te/) | — | RAM-boot (static Rust `armv5te` + `e171-sidecar-proto` CLI) | Verified live (`828 KiB` static, `probe`/`bench`/`crc16`/`encode`/`info`, `59.5 µs`/rt) |
| [`e171-runtime/`](e171-runtime/) | [#21](https://github.com/ozand/huawei-e171/issues/21) | Unified `zImage-runtime` (`2.7 MiB`) + `e171ctl.py` + `micropython-rt` (`935 KiB`) | Verified live (`SD=1`, `19.2 MiB` free, live `BUF_PUT64` `.py` upload, all 3 runtimes) |
| [`e171-java/`](e171-java/) | [#20](https://github.com/ozand/huawei-e171/issues/20) | RAM-boot Java 8 (`mini_jvm` `885 KiB` + `480 KiB` lib, sync GC) | Verified live (`HelloE171` `19 ms`, `E171Bench` `crc16=0xfbdf` `3,993 ms`, `RET=0`) |
| [`e171-mcp/`](e171-mcp/) | [#23](https://github.com/ozand/huawei-e171/issues/23), [#24](https://github.com/ozand/huawei-e171/issues/24) | On-device Rust MCP (`--mode line`/`cobs` + cascade + anomaly tools) + `e171_mcp_host.py` | Verified live (`12` unified tools incl. `tool_route`, `card_lookup`, `tool_gen`, `dsp_anomaly`; `18.3 MiB` free) |
| [`e171-cmd-router/`](e171-cmd-router/) | [#30](https://github.com/ozand/huawei-e171/issues/30) | RAM-boot (`fastText`-style char n-gram Q15 classifier, zero `float`) | Verified live (`64.3 KiB` 8-class RU/EN, `67.2%` held-out acc, `39–115 µs/req`, `PARITY_OK max_diff=0`) |
| [`e171-moe-llm/`](e171-moe-llm/) | [#31](https://github.com/ozand/huawei-e171/issues/31) | RAM-boot (`Sparse MoE top_k=1` + `GQA` + `INT8` / `BitNet5` base-3 `T-MAC` + `ByteBPE`, zero `float`) | Verified live (`1.1M` trained: `313 KiB` `bitnet5` **`44.6 tok/s`**, `val_bpb=0.1684`; synth `15m`: **`6.31 tok/s`**, `17.7 MiB` free; `SD pread` `193 µs` cold) |
| [`e171-tool-cascade/`](e171-tool-cascade/) | [#32](https://github.com/ozand/huawei-e171/issues/32) | RAM-boot 3-level A-Parser API v2 cascade (`router` + `bitnet5 loop2` + `slot_extract` + `ECDX` 56-card `pread()`) | Verified live (`16`-method: **`83.1%`** action / **`81.5%`** exact JSON slotted; `454.5 KiB` `bitnet5 loop2` **`17.6 tok/s`**; `56/56` cards `427–580 µs`; HTTP loopback OK) |
| [`e171-dsp-anomaly/`](e171-dsp-anomaly/) | [#33](https://github.com/ozand/huawei-e171/issues/33) | RAM-boot (`ARMv5TE` Q15 `SMLABB` 2-layer MLP, zero `float`) | Verified live (`712 B` model, `4/4` classes, **`18 µs/frame`** = **`55.6K frames/s`**, `PARITY_OK max_diff=0`, `18.3 MiB` free) |
| [`e171-cmd-router/`](e171-cmd-router/) | — | RAM-boot (`ARMv5TE` zero-`float` char n-gram router) | Verified live (`495 KiB` static + `40.2 KiB` model, `28/28` parity `max_diff=0`, **`37 µs/req`**, `20.8 MiB` free) |
| [`e171-moe-llm/`](e171-moe-llm/) | — | RAM-boot (zero-`float` Sparse MoE `INT8` / `BitNet b1.58` + SD emb) | Verified live (`511 KiB` static, `4/4` host + live `NEXT=16`/`11`, **`57.2 ms/tok`** `tiny` / **`116.5 ms/tok`** `6m` / **`173.2 ms/tok`** `15m`, SD `2.78 ms/row`) |
