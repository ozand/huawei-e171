# Projects on Huawei E171 (`CD1E153M` / `MSM6290`)

Dual-mode layout: stock `0:AMSS` stays intact on internal NAND (`#14` closed as
dual-mode Variant A), so the modem retains `AT`/`DIAG` radio telemetry while
RAM-boot runs `Linux 6.1.119`, `BusyBox 1.36.1`, `MicroPython v1.24.1`, and
`ARMv5TE` DSP workloads.

| Project | Issue | Mode | Status |
|---|---|---|---|
| [`tinybot/`](tinybot/) | [#15](https://github.com/ozand/huawei-e171/issues/15) | RAM-boot (`MicroPython` + `CDC ACM`) | Verified live (6/6 tools, mock OpenAI endpoint, `21.1 MiB` free) |
| [`kissfft-dsp/`](kissfft-dsp/) | [#16](https://github.com/ozand/huawei-e171/issues/16) | RAM-boot (`ARMv5TE` Q15 vs float) | Verified live (**`3.63×`** Q15 speedup, `659 µs` / 256-pt FFT) |
| [`diag-telemetry/`](diag-telemetry/) | [#17](https://github.com/ozand/huawei-e171/issues/17) | Stock `0:AMSS` (`12d1:1436`, `/dev/ttyUSB*`) | Verified live (`AT^HWVER`, `AT^SYSINFO`, `DIAG 0x00`/`0x7c`, PII redacted) |
| [`cardputer-sidecar/`](cardputer-sidecar/) | [#18](https://github.com/ozand/huawei-e171/issues/18) | `CDC ACM` COBS/JSON spec + Python codec + `no_std` Rust crate | Verified (Python `3/3`, Rust `cargo test` `3/3`, `64 B` chunk-safe) |
| [`rust-armv5te/`](rust-armv5te/) | — | RAM-boot (static Rust `armv5te` + `e171-sidecar-proto`) | Verified live (`820 KiB` static, `encode_frame`+`decode_frame` `34.1 µs`/rt) |
