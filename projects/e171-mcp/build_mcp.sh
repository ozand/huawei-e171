#!/usr/bin/env bash
set -euo pipefail

ROOT=/work
PROJ=$ROOT/work/e171-mcp
OUT=$ROOT/out
ART=$OUT/artifacts
TARGET=armv5te-unknown-linux-gnueabi
mkdir -p "$ART"

CARGO_TARGET_ARMV5TE_UNKNOWN_LINUX_GNUEABI_LINKER=arm-linux-gnueabi-gcc \
RUSTFLAGS="-C target-feature=+crt-static -C link-arg=-static -C target-cpu=arm926ej-s" \
    cargo build --release --target "$TARGET" \
    --manifest-path "$PROJ/Cargo.toml" \
    --target-dir "$OUT/rust-mcp-target"

cp "$OUT/rust-mcp-target/$TARGET/release/e171-mcp" "$ART/e171-mcp"
ls -lh "$ART/e171-mcp"
arm-linux-gnueabi-readelf -h "$ART/e171-mcp" | grep -E "Class:|Machine:|Type:"
arm-linux-gnueabi-readelf -A "$ART/e171-mcp" | head -n 10
arm-linux-gnueabi-readelf -d "$ART/e171-mcp" 2>/dev/null | head -n 5 || true
sha256sum "$ART/e171-mcp"
