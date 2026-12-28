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

- Toolchain: `rustc 1.101.0` (`cargo 1.101.0`), build time **`3.89 s`**.
- Binary: **`828 KiB`** (with CLI subcommands `probe`, `bench [N]`, `crc16 <text>`, `encode <text>`, `info`), `ELF32 ARM`, `Tag_CPU_arch: v5TE`, **`There is no dynamic section`**.
  - `SHA-256: 627cef810643162c143a9a0a5b529c5c89d372bd056427a68408c038a5acf17b`
- Live run on E171 (`zImage-runtime` `2.7 MiB`, RAM-only, zero NAND writes, `task-3601` / `task-3745`):
  - `info`: `rust-armv5te arch=arm ptr_bits=32 max_chunk=64 proto=e171-sidecar-proto/0.1.0`
  - `crc16 abc`: `0x514a` (matches Python `sidecar_proto.py`).
  - `bench 1000`: `RUST_ARMV5TE_OK arch=arm crc16=0xfbdf cobs_ok=1 zero_ok=1 iters=1000 total_us=59509 enc_len=8 chunks=1` (**`59.5 µs`** per full `encode_frame` + `decode_frame` roundtrip).
  - Clean `REBOOT` -> `12d1:1436`.
