#!/usr/bin/env bash
set -euo pipefail

ROOT=/work
MPY=$ROOT/src/micropython
OUT=$ROOT/out
ART=$OUT/artifacts
mkdir -p "$ART"

# Build minimal static ARMv5TE unix port (no libffi/readline/ssl/threads)
make -C "$MPY/ports/unix" \
    VARIANT=minimal \
    BUILD="$OUT/mpy-build" \
    CROSS_COMPILE=arm-linux-gnueabi- \
    CC=arm-linux-gnueabi-gcc \
    LD=arm-linux-gnueabi-gcc \
    AR=arm-linux-gnueabi-ar \
    STRIP=arm-linux-gnueabi-strip \
    MICROPY_PY_GC=1 \
    CFLAGS_EXTRA="-march=armv5te -mtune=arm926ej-s -marm -mfloat-abi=soft -Os" \
    LDFLAGS_EXTRA="-static" \
    -j"$(nproc)"

cp "$OUT/mpy-build/micropython" "$ART/micropython-armv5te"
arm-linux-gnueabi-strip "$ART/micropython-armv5te"
ls -lh "$ART/micropython-armv5te"
file "$ART/micropython-armv5te" || true
arm-linux-gnueabi-readelf -A "$ART/micropython-armv5te" | head -n 20
sha256sum "$ART/micropython-armv5te"
