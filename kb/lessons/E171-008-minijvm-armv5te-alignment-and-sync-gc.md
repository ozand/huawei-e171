---
id: E171-008
title: "mini_jvm on ARMv5TE: unaligned field ldr rotation, java_debug=1 NULL deref, and sync GC"
category: runtime
tags: [armv5te, arm926, java, mini_jvm, alignment, sigsegv, sigabrt, pthread, initramfs]
severity: medium
status: active
created: 2026-12-28
updated: 2026-12-28
environment:
  os: Linux 6.1.119 (ARM926EJ-S, allnoconfig + ALIGNMENT_TRAP=y) / glibc 2.36 static
error_signatures:
  - "[EXIT wstat=0x0000000b]"
  - "[CRASH sig=0x00000006 addr=0x00000016 pc=0x00053c18"
  - "target '.../CollectionsheckedList.class' given more than once"
---

# mini_jvm on ARMv5TE: unaligned field ldr rotation, java_debug=1 NULL deref, and sync GC

## Symptom
**verified:**
1. `mini_jvm` (`e171-jvm`, `885 KiB` static ARMv5TE) passed ASan/UBSan on x86_64 cleanly (`E171_JVM_RET=0`), yet crashed on E171 with `SIGSEGV` (`0x0b`) inside `PrintStream.write(String)` at `invokevirtual OutputStreamWriter.write(String)`.
2. After disabling `jdwp_start_server()`, `mini_jvm` crashed on `SIGSEGV` / `SIGABRT` (`sp=0xb6e32e60`, pthread stack).
3. Linux `usr/Makefile` mangled `$` in inner-class filenames (e.g., `Collections$CheckedList.class` -> `CollectionsheckedList.class`) when listed in `INITRAMFS_SOURCE`.

## Root Cause
- **Unaligned field layout:** `mini_jvm`'s `class.c` packs `boolean trouble` (1 B) at offset `0` and `OutputStreamWriter charOut` (4 B ref) at offset `1`, and leaves `field_instance_len` unaligned. On ARMv5TE without `UM_FIXUP` (`echo 2 > /proc/cpu/alignment`), `ldr` rotates bytes silently, so `charOut != null` passes and `invokevirtual` dereferences a garbage pointer.
- **`java_debug = 1` default:** `global.c` enables `java_debug = 1`; skipping `jdwp_start_server()` left `jdwpserver.clients == NULL`, crashing `collect_thread_run()` (`if (java_debug && jdwpserver.clients->length)`).
- **Static pthread GC:** Background GC thread triggered `pthread_kill(SIGABRT)` inside static glibc 2.36 ARMv5.

## Resolution
- **verified (`task-3768`):** Align field offsets to `width` and pad `field_static_len` / `field_instance_len` to 8 B (`class.c`), use `memcpy` in `jvm_util.c` field accessors, enable `echo 2 > /proc/cpu/alignment` in `e171-rt-init.c`, set `java_debug = 0` before `execute()`, and run GC synchronously (skip background `pthread_create` in `garbage.c`). Trim `jvm-lib` to `java/lang` + `java/io` + `com` + `Vector.class` + `Enumeration.class` (`480 KiB`, zero `$` names) and clear `usr/initramfs_data.cpio` on rebuild.
- Result: `HelloE171.class` (`JAVA_HELLO_E171_OK`, `42`, `19 ms`) and `E171Bench.class` (`JAVA_MINIJVM_OK crc16=0xfbdf iters=1000 total_ms=3993`) both returned **`E171_JVM_RET=0`** (`gc obj: 8474->0`).

## Prevention
- On ARMv5TE Linux, always check `/proc/cpu/alignment` (`User faults: 2 (fixup)`) when porting untrusted C VMs or parsers.
- Never embed filenames containing `$` in Kbuild `INITRAMFS_SOURCE` lists.
