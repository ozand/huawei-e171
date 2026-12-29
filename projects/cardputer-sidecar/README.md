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

1. **Completed (`#19`, `task-4282`, 2026-12-29):** live 3-way roundtrip via host bridge (`ozx1nano`) between **Cardputer ADV** (`ESP32-S3`, MAC `3c:0f:02:e9:6e:d8`, `esp-hal 1.3.0`, `92,704 B` `#![no_std]` firmware in `t:\Code\esp32\e171-cardputer-sidecar\esp32s3-fw\`) and **Huawei E171** (`e171-mcp --mode cobs`): `PING` (`44 B -> 40 B -> ACK:PING_OK`), `CRC` (`153 B -> 99 B -> ACK:CRC_0XFBDF`), `FFT` (`93 B -> 183 B -> ACK:FFT_BIN17`), bad-CRC rejection on both sides (`ERR:CRC`, `ERR:TRUNC`, `ERR:OVF` / `-32700`), clean recovery and `REBOOT -> 12d1:1436`.
2. Optional later step: direct hardware UART / USB Host connection on Cardputer ADV (plus display/keyboard UI).
