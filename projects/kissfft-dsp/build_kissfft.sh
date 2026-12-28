#!/usr/bin/env bash
set -euo pipefail
ROOT=/work
KF=$ROOT/src/kissfft
OUT=$ROOT/out
ART=$OUT/artifacts
mkdir -p "$ART"

CC=arm-linux-gnueabi-gcc
STRIP=arm-linux-gnueabi-strip
CFLAGS="-march=armv5te -mtune=arm926ej-s -marm -mfloat-abi=soft -O3 -static -I$KF"

$CC $CFLAGS -DUSE_Q15 -DFIXED_POINT=16 -o "$ART/kissfft-bench-q15" \
    "$ROOT/work/bench_kissfft.c" "$KF/kiss_fft.c" -lm
$CC $CFLAGS -o "$ART/kissfft-bench-f32" \
    "$ROOT/work/bench_kissfft.c" "$KF/kiss_fft.c" -lm

$STRIP "$ART/kissfft-bench-q15" "$ART/kissfft-bench-f32"
ls -lh "$ART/kissfft-bench-q15" "$ART/kissfft-bench-f32"
arm-linux-gnueabi-readelf -A "$ART/kissfft-bench-q15" | head -n 12
sha256sum "$ART/kissfft-bench-q15" "$ART/kissfft-bench-f32"
