# `cardputer-sidecar` — Cardputer ADV ↔ Huawei E171 Bridge

Sidecar protocol specification and reference codec connecting Cardputer ADV
(`ESP32`, ~18 KB free heap) to Huawei E171 (`Linux 6.1.119`, ~21 MiB free RAM,
`microSD`, `ARMv5TE` DSP, `MicroPython`).

- Spec: [`PROTOCOL.md`](PROTOCOL.md)
- Python codec + self-tests: [`sidecar_proto.py`](sidecar_proto.py)
- Shared Rust `#![no_std]` crate (zero dependencies): [`e171-sidecar-proto/`](e171-sidecar-proto/)
  - Exposes `MAX_CHUNK`, `ProtoError`, `crc16_ccitt`, `cobs_max_encoded_len`, `cobs_encode`, `cobs_decode`, streaming zero-scratch `encode_frame`, `decode_frame`, `chunks64`.
  - Consumed by [`../rust-armv5te/`](../rust-armv5te/) and ready for `ESP32` / `Cardputer ADV` (`esp-rs`).
- Issue: [#18](https://github.com/ozand/huawei-e171/issues/18)

## Verify

```bash
python3 projects/cardputer-sidecar/sidecar_proto.py
cargo test --manifest-path projects/cardputer-sidecar/e171-sidecar-proto/Cargo.toml
```

Verified (`2026-12-28`, `task-3437`):
- Python `unittest`: **`3/3` pass** (`0.001 s`), cross-check `crc16_ccitt` **`0xfbdf` exact match** (`wire_len=40`, `chunks=1`).
- Rust `cargo test`: **`3/3` pass** (`0.00 s`); `#![no_std]` `armv5te-unknown-linux-gnueabi` lib check OK (`0.18 s`).

## Integration Path

1. Prototype over host bridge (`ozx1nano` forwarding Cardputer USB/UART ↔ E171 `/dev/ttyACM*`).
2. Reuse `e171-hsusb-acm-s7.c` chunked framing (already verified live with `tinybot` in `#15`).
3. Optional later step: direct hardware UART / USB Host connection on Cardputer ADV.
