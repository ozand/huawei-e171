#!/usr/bin/env bash
set -euo pipefail

ROOT=/work
MJ=$ROOT/src/mini_jvm/mini_jvm
JAVA=$ROOT/work/e171-java
ART=$ROOT/out/artifacts
PATCHED=$ROOT/out/minijvm-patched
mkdir -p "$ART" "$PATCHED"

cp "$MJ/jvm/class.c" "$PATCHED/class_e171.c"
cp "$MJ/jvm/jvm.c" "$PATCHED/jvm_e171.c"
cp "$MJ/jvm/jvm_util.c" "$PATCHED/jvm_util_e171.c"
cp "$MJ/jvm/garbage.c" "$PATCHED/garbage_e171.c"

python3 - "$PATCHED" <<'PY'
import os, sys
d = sys.argv[1]

# 1. Align static/instance field offsets & pad class lengths to 8 B (ARMv5TE).
p = os.path.join(d, "class_e171.c")
s = open(p).read()
s = s.replace(
    "        if (f[i].access_flags & ACC_STATIC) {//静态变量\n            f[i].offset = static_len;\n            static_len += width;\n        } else {//实例变量\n            f[i].offset = instance_len;\n            instance_len += width;\n        }",
    "        if (f[i].access_flags & ACC_STATIC) {\n            if (width > 1) static_len = (static_len + width - 1) & ~(width - 1);\n            f[i].offset = static_len;\n            static_len += width;\n        } else {\n            if (width > 1) instance_len = (instance_len + width - 1) & ~(width - 1);\n            f[i].offset = instance_len;\n            instance_len += width;\n        }", 1)
s = s.replace("clazz->field_static_len = static_len;", "clazz->field_static_len = (static_len + 7) & ~7;")
s = s.replace("clazz->field_instance_len = clazz->field_instance_start + instance_len;",
              "clazz->field_instance_len = (clazz->field_instance_start + instance_len + 7) & ~7;")
open(p, "w").write(s)

# 2. Disable JDWP debug socket server on E171.
p = os.path.join(d, "jvm_e171.c")
s = open(p).read().replace("jdwp_start_server();", "/* JDWP disabled on E171 */")
open(p, "w").write(s)

# 3. Route jvm_printf to stdout & use memcpy in field accessors (ARMv5TE-safe).
p = os.path.join(d, "jvm_util_e171.c")
s = open(p).read().replace("vfprintf(stderr, format, vp);", "vfprintf(stdout, format, vp);")
for a, b in [
    ("*((s32 *) ptr) = v;", "memcpy(ptr, &v, sizeof(v));"),
    ("*((__refer *) ptr) = v;", "memcpy(ptr, &v, sizeof(v));"),
    ("*((s64 *) ptr) = v;", "memcpy(ptr, &v, sizeof(v));"),
    ("*((s16 *) ptr) = v;", "memcpy(ptr, &v, sizeof(v));"),
    ("*((s8 *) ptr) = v;", "memcpy(ptr, &v, sizeof(v));"),
    ("*((f64 *) ptr) = v;", "memcpy(ptr, &v, sizeof(v));"),
    ("*((f32 *) ptr) = v;", "memcpy(ptr, &v, sizeof(v));"),
    ("return *((s32 *) ptr);", "s32 v; memcpy(&v, ptr, sizeof(v)); return v;"),
    ("return *((__refer *) ptr);", "__refer v; memcpy(&v, ptr, sizeof(v)); return v;"),
    ("return *((s16 *) ptr);", "s16 v; memcpy(&v, ptr, sizeof(v)); return v;"),
    ("return *((s8 *) ptr);", "s8 v; memcpy(&v, ptr, sizeof(v)); return v;"),
    ("return *((s64 *) ptr);", "s64 v; memcpy(&v, ptr, sizeof(v)); return v;"),
    ("return *((f32 *) ptr);", "f32 v; memcpy(&v, ptr, sizeof(v)); return v;"),
    ("return *((f64 *) ptr);", "f64 v; memcpy(&v, ptr, sizeof(v)); return v;"),
]:
    s = s.replace(a, b)
open(p, "w").write(s)

# 4. Run GC synchronously (avoid static-glibc ARMv5 pthread SIGABRT).
p = os.path.join(d, "garbage_e171.c")
s = open(p).read()
s = s.replace("s32 rc = pthread_create(&collector->_garbage_thread, &attr, collect_thread_run, NULL);",
              "s32 rc = 0; collector->_garbage_thread_status = GARBAGE_THREAD_DEAD;")
s = s.replace("while (collector->_garbage_thread_status != GARBAGE_THREAD_DEAD) {", "while (0) {")
open(p, "w").write(s)
PY

SRCS=$(find "$MJ/jvm" "$MJ/utils" -name "*.c" \
    ! -name "class.c" ! -name "jvm.c" ! -name "jvm_util.c" ! -name "garbage.c" \
    ! -name "os_win.c" ! -name "miniz.c" ! -name "*_test.c" \
    ! -name "memleak*" ! -name "example.c" ! -name "phashtable.c" | sort)

arm-linux-gnueabi-gcc -std=gnu99 -Os -fno-strict-aliasing -fsigned-char \
    -march=armv5te -mtune=arm926ej-s -marm -mfloat-abi=soft \
    -I"$MJ" -I"$MJ/jvm" -I"$MJ/utils" -I"$MJ/utils/cmem" -I"$MJ/utils/miniz" \
    -D__JVM_OS_LINUX__=1 -D__JVM_LITTLE_ENDIAN__=1 \
    -static -o "$ART/e171-jvm" "$JAVA/e171_jvm_main.c" \
    "$PATCHED/class_e171.c" "$PATCHED/jvm_e171.c" \
    "$PATCHED/jvm_util_e171.c" "$PATCHED/garbage_e171.c" $SRCS -lpthread -lm

arm-linux-gnueabi-strip "$ART/e171-jvm"
ls -lh "$ART/e171-jvm"
sha256sum "$ART/e171-jvm"
