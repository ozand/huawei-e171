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
| [`e171-runtime/`](e171-runtime/) | [#21](https://github.com/ozand/huawei-e171/issues/21) | Unified `zImage-runtime` (`4.1 MiB`) + `e171ctl.py` + `e171-moe-v5` | Verified live (`SD=1`, `13.6–14.2 MiB` free w/ 56-method cascade & all runtimes) |
| [`e171-java/`](e171-java/) | [#20](https://github.com/ozand/huawei-e171/issues/20) | RAM-boot Java 8 (`mini_jvm` `885 KiB` + `480 KiB` lib, sync GC) | Verified live (`HelloE171` `19 ms`, `E171Bench` `crc16=0xfbdf` `3,993 ms`, `RET=0`) |
| [`e171-mcp/`](e171-mcp/) | [#23](https://github.com/ozand/huawei-e171/issues/23), [#24](https://github.com/ozand/huawei-e171/issues/24) | On-device Rust MCP (`--mode line`/`cobs` + `/mnt/cards.bin` fallback) + `e171_mcp_host.py` | Verified live (`12` tools via `MCPC_RUN` COBS `>64 B` + bad-CRC `-32700`, `13.6–14.2 MiB` free) |
| [`e171-cmd-router/`](e171-cmd-router/) | [#30](https://github.com/ozand/huawei-e171/issues/30) | RAM-boot (`fastText`-style char n-gram Q15 classifier, zero `float`) | Verified live (`64.3 KiB` 8-class RU/EN, `67.2%` held-out acc, `39–115 µs/req`, `PARITY_OK max_diff=0`) |
| [`e171-moe-llm/`](e171-moe-llm/) | [#31](https://github.com/ozand/huawei-e171/issues/31) | RAM-boot (`Sparse MoE top_k=1` + `GQA` + `INT8` / `BitNet5` base-3 `T-MAC` + `ByteBPE`, zero `float`) | Verified live (`1.1M` trained: `313 KiB` `bitnet5` **`44.6 tok/s`**, judge **`1.150/2.0`** > `int8` `1.100`; synth `15m`: **`6.31 tok/s`**) |
| [`e171-tool-cascade/`](e171-tool-cascade/) | [#32](https://github.com/ozand/huawei-e171/issues/32) | RAM-boot 3-level A-Parser API v2 cascade (`router_56` + `bitnet5 loop2` + `slot_extract` + `ECDX` 56-card `pread()`) | Verified live (**56/56** Qwen3.8-distilled: `router_56` **`90.7%`** action / **`87.2%`** slotted, judge **`1.567/2.0`**; `bitnet5` **`69.0%`** / **`65.5%`** slotted, `13.6–13.9 tok/s`; cards `488 µs`) |
| [`e171-dsp-anomaly/`](e171-dsp-anomaly/) | [#33](https://github.com/ozand/huawei-e171/issues/33) | RAM-boot (`ARMv5TE` Q15 `SMLABB` 2-layer MLP + live 256-pt `kissfft` Q15 frontend, zero `float`) | Verified live (`712 B` `EANM`, **`18 µs/frame`**; `e171-fft-anomaly`: **`40/40`** unseen, **`819 µs`** total = `795 µs` FFT+feat + `24 µs` MLP) |
| [`e171-edgecoder/`](e171-edgecoder/) | [#46](https://github.com/ozand/huawei-e171/issues/46), [#47](https://github.com/ozand/huawei-e171/issues/47), [#48](https://github.com/ozand/huawei-e171/issues/48), [#49](https://github.com/ozand/huawei-e171/issues/49) | RAM-boot zero-`float` `ARMv5TE` DeBERTa-v2 (`EENC v1` + `EEMB v1` `pread()`, `SMLABB`/`T-MAC`) + `e171-mcp` `enc_embed` | Verified live (`503 KiB` bin; `31M` `INT4` `7.44 MiB` `10.3 s` `n=8`, `7.0 MiB` free; `61M->6L` `INT4` **`5.69 MiB`** **`acc56=0.888`**, **`unseen_r@1=0.625`** vs `0.188`; `6L` `BitNet5` `2.71 MiB` **`2.86 s`** live `13.3 MiB` free, collapsed QAT) |
