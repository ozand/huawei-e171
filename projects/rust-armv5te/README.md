# `rust-armv5te` — Static Rust (`armv5te-unknown-linux-gnueabi`) on E171

Minimal static Rust binary proving official Tier-2 `armv5te-unknown-linux-gnueabi`
support on **Huawei E171** (`CD1E153M` / `MSM6290`, `Linux 6.1.119`, RAM-boot).
Depends on the shared zero-dependency `#![no_std]` crate
[`e171-sidecar-proto`](../cardputer-sidecar/e171-sidecar-proto/) (same
`COBS` + `CRC16-CCITT` framing used by [`../cardputer-sidecar/`](../cardputer-sidecar/PROTOCOL.md)
and ready for `ESP32` / `Cardputer ADV` via [`esp-rs`](https://github.com/esp-rs)).

## Files

- [`Dockerfile.rust`](Dockerfile.rust) — derived image `localhost/e171-rust-build:1` (`rustup` minimal + `armv5te-unknown-linux-gnueabi` on top of `e171-busybox-build:1`).
- [`Cargo.toml`](Cargo.toml) + [`src/main.rs`](src/main.rs) — probe binary depending on `e171-sidecar-proto` (`opt-level = "z"`, `lto = true`, `panic = "abort"`, `strip = true`).
- [`build_rust.sh`](build_rust.sh) — builds static `e171-rust-probe` (`+crt-static`, `target-cpu=arm926ej-s`).
- [`e171-rust-init.c`](e171-rust-init.c), [`build_rust_zimage.sh`](build_rust_zimage.sh), [`test_rust_ram.py`](test_rust_ram.py) — live RAM runner over `/dev/ttyACM*`.

## Verified Live Results (`task-3437`, `task-3451`, 2026-12-28)

- Toolchain: `rustc 1.101.0` (`cargo 1.101.0`), build time **`3.75 s`**.
- Binary: **`820 KiB`**, `ELF32 ARM`, `Tag_CPU_arch: v5TE`, **`There is no dynamic section`**.
  - `SHA-256: 682ea3925a18513a5f30c495f89a86a98105bd34beb799a0bda5c29ae7e85065`
- Live run on E171 (`zImage-rust` `2.2 MiB`, RAM-only, zero NAND writes):
  - `RUST_ARMV5TE_OK arch=arm crc16=0xfbdf cobs_ok=1 zero_ok=1 iters=1000 total_us=34118 enc_len=8 chunks=1`
  - **Throughput:** `34.1 µs` per full `encode_frame` + `decode_frame` (including `CRC16-CCITT` verification and zero-scratch streaming encode).
  - Python cross-check (`sidecar_proto.py`): `py_crc16=0xfbdf match=True`, `wire_len=40`, `chunks=1`.
  - Clean `REBOOT` -> `12d1:1436`.
