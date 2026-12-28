# `rust-armv5te` — Static Rust (`armv5te-unknown-linux-gnueabi`) on E171

Minimal static Rust binary proving official Tier-2 `armv5te-unknown-linux-gnueabi`
support on **Huawei E171** (`CD1E153M` / `MSM6290`, `Linux 6.1.119`, RAM-boot).
Validates `COBS` + `CRC16-CCITT` framing compatible with
[`../cardputer-sidecar/`](../cardputer-sidecar/PROTOCOL.md) — ready to be shared
as a `no_std` crate with `ESP32` / `Cardputer ADV` via [`esp-rs`](https://github.com/esp-rs).

## Files

- [`Dockerfile.rust`](Dockerfile.rust) — derived image `localhost/e171-rust-build:1` (`rustup` minimal + `armv5te-unknown-linux-gnueabi` on top of `e171-busybox-build:1`).
- [`Cargo.toml`](Cargo.toml) + [`src/main.rs`](src/main.rs) — zero-dependency Rust probe (`opt-level = "z"`, `lto = true`, `panic = "abort"`, `strip = true`).
- [`build_rust.sh`](build_rust.sh) — builds static `e171-rust-probe` (`+crt-static`, `target-cpu=arm926ej-s`).
- [`e171-rust-init.c`](e171-rust-init.c), [`build_rust_zimage.sh`](build_rust_zimage.sh), [`test_rust_ram.py`](test_rust_ram.py) — live RAM runner over `/dev/ttyACM*`.

## Verified Live Results (`task-3385`, `task-3391`, 2026-12-28)

- Toolchain: `rustc 1.101.0` (`cargo 1.101.0`), build time **`3.79 s`**.
- Binary: **`816 KiB`**, `ELF32 ARM`, `Tag_CPU_arch: v5TE`, **`There is no dynamic section`**.
  - `SHA-256: a11b084f2654c729c29e73ba3d705614629e07e86f134404cd097bdb57f8fd07`
- Live run on E171 (`zImage-rust` `2.2 MiB`, RAM-only, zero NAND writes):
  - `RUST_ARMV5TE_OK arch=arm crc16=0xfbdf cobs_ok=1 zero_ok=1 iters=1000 total_us=13488 enc_len=8`
  - **Throughput:** `13.5 µs` per COBS encode+decode roundtrip.
  - Clean `REBOOT` -> `12d1:1436`.
