#!/usr/bin/env bash
set -euo pipefail

ROOT=/work
PROJ=$ROOT/work/rust-armv5te
OUT=$ROOT/out
ART=$OUT/artifacts
TARGET=armv5te-unknown-linux-gnueabi
mkdir -p "$ART"

CARGO_TARGET_ARMV5TE_UNKNOWN_LINUX_GNUEABI_LINKER=arm-linux-gnueabi-gcc \
RUSTFLAGS="-C target-feature=+crt-static -C link-arg=-static -C target-cpu=arm926ej-s" \
    cargo build --release --target "$TARGET" \
    --manifest-path "$PROJ/Cargo.toml" \
    --target-dir "$OUT/rust-target"

cp "$OUT/rust-target/$TARGET/release/e171-sidecar-probe" "$ART/e171-rust-probe"
ls -lh "$ART/e171-rust-probe"
arm-linux-gnueabi-readelf -h "$ART/e171-rust-probe" | grep -E "Class:|Machine:|Type:"
arm-linux-gnueabi-readelf -A "$ART/e171-rust-probe" | head -n 12
arm-linux-gnueabi-readelf -d "$ART/e171-rust-probe" 2>/dev/null | head -n 5 || true
sha256sum "$ART/e171-rust-probe"
