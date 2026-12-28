#!/usr/bin/env bash
set -euo pipefail

ROOT=/work
MPY=$ROOT/src/micropython
OUT=$ROOT/out
ART=$OUT/artifacts
VDIR=$OUT/mpy-variant-e171
mkdir -p "$ART" "$VDIR"

cat > "$VDIR/mpconfigvariant.mk" <<'EOF'
FROZEN_MANIFEST =

MICROPY_PY_BTREE = 0
MICROPY_PY_FFI = 0
MICROPY_PY_SOCKET = 0
MICROPY_PY_THREAD = 0
MICROPY_PY_TERMIOS = 0
MICROPY_PY_SSL = 0
MICROPY_USE_READLINE = 0

MICROPY_VFS_FAT = 0
MICROPY_VFS_LFS1 = 0
MICROPY_VFS_LFS2 = 0
EOF

cat > "$VDIR/mpconfigvariant.h" <<'EOF'
// MicroPython ARMv5TE expanded runtime variant for Huawei E171 (#21)
#define MICROPY_CONFIG_ROM_LEVEL (MICROPY_CONFIG_ROM_LEVEL_EXTRA_FEATURES)

// Disable native emitters.
#define MICROPY_EMIT_X86 (0)
#define MICROPY_EMIT_X64 (0)
#define MICROPY_EMIT_THUMB (0)
#define MICROPY_EMIT_ARM (0)

// Keep RAM overhead small while enabling arbitrary-precision ints & soft float (needed by modtime).
#define MICROPY_LONGINT_IMPL (MICROPY_LONGINT_IMPL_MPZ)
#define MICROPY_FLOAT_IMPL (MICROPY_FLOAT_IMPL_DOUBLE)
#define MICROPY_FLOAT_USE_NATIVE_FLT16 (0)
#define MICROPY_PY_BUILTINS_COMPLEX (0)

#define MICROPY_ALLOC_QSTR_CHUNK_INIT (64)
#define MICROPY_ALLOC_PARSE_RULE_INIT (8)
#define MICROPY_ALLOC_PARSE_RULE_INC  (8)
#define MICROPY_ALLOC_PARSE_RESULT_INIT (8)
#define MICROPY_ALLOC_PARSE_RESULT_INC (8)
#define MICROPY_ALLOC_PARSE_CHUNK_INIT (64)

#define MICROPY_ENABLE_COMPILER (1)
#define MICROPY_ENABLE_EXTERNAL_IMPORT (1)
#define MICROPY_HELPER_REPL (1)
#define MICROPY_STREAMS_POSIX_API (1)
#define MICROPY_ERROR_REPORTING (MICROPY_ERROR_REPORTING_DETAILED)
#define MICROPY_DEBUG_PRINTERS (1)
#define MICROPY_KBD_EXCEPTION (1)

// Core modules for tinybot
#define MICROPY_PY_GC (1)
#define MICROPY_PY_GC_COLLECT_RETVAL (1)
#define MICROPY_PY_JSON (1)
#define MICROPY_PY_JSON_SEPARATORS (1)
#define MICROPY_PY_TIME (1)
#define MICROPY_PY_TIME_TIME_TIME_NS (1)
#define MICROPY_PY_TIME_CUSTOM_SLEEP (1)
#define MICROPY_PY_TIME_INCLUDEFILE "ports/unix/modtime.c"
#define MICROPY_PY_SYS (1)
#define MICROPY_PY_SYS_STDFILES (1)
#define MICROPY_PY_OS (1)
#define MICROPY_PY_IO (1)
#define MICROPY_PY_ERRNO (1)
#define MICROPY_PY_BUILTINS_STR_SPLITLINES (1)
EOF

rm -rf "$OUT/mpy-build-e171"
make -C "$MPY/ports/unix" \
    VARIANT_DIR="$VDIR" \
    BUILD="$OUT/mpy-build-e171" \
    CROSS_COMPILE=arm-linux-gnueabi- \
    CC=arm-linux-gnueabi-gcc \
    LD=arm-linux-gnueabi-gcc \
    AR=arm-linux-gnueabi-ar \
    STRIP=arm-linux-gnueabi-strip \
    CFLAGS_EXTRA="-march=armv5te -mtune=arm926ej-s -marm -mfloat-abi=soft -Os" \
    LDFLAGS_EXTRA="-static" \
    -j"$(nproc)"

cp "$OUT/mpy-build-e171/micropython" "$ART/micropython-rt"
arm-linux-gnueabi-strip "$ART/micropython-rt"
ls -lh "$ART/micropython-rt"
if command -v file >/dev/null 2>&1; then file "$ART/micropython-rt"; fi
arm-linux-gnueabi-readelf -A "$ART/micropython-rt" | head -n 20
sha256sum "$ART/micropython-rt"
