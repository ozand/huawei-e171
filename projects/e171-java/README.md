# `e171-java` — Lightweight Java 8 JVM (`mini_jvm`) on E171 (`#20`)

Static **`ARMv5TE`** build of [`mikeXwang/mini_jvm`](https://github.com/mikeXwang/mini_jvm)
(BSD, pure C, CLDC 1.1 classlib, Java 5–8 `.class` format, GC, `2 MiB` heap cap)
running real `javac --release 8` bytecode live on **Huawei E171** (`Linux 6.1.119`, RAM-boot).

## JVM Candidate Comparison (`armv5te` + `~21 MiB` RAM)

| Candidate | Binary Size | Classlib Size | Status / Notes |
|---|---|---|---|
| `JamVM` + `GNU Classpath` | `~200–500 KiB` | `10–30 MiB` | Full JVM, but classlib too heavy for RAM-only initramfs. |
| [`bonede/c-jvm`](https://github.com/bonede/c-jvm) | tiny (`212 KiB` src) | none | Educational toy (`get_u2` lacks `<< 8`; no `System.out.println(String)`). |
| **[`mikeXwang/mini_jvm`](https://github.com/mikeXwang/mini_jvm)** | **`885 KiB` static** | **`480 KiB`** trimmed (`java/lang`+`io`+`com`+`Vector`) | **Selected.** Runs real `javac --release 8` `.class` with GC (`objs: 8474 -> 0`). |

## Verified Live Results on E171 (`task-3768`, 2026-12-28)

- Binary: **`885 KiB`** static `ARMv5TE` (`SHA-256: 07c6f57820d63708ea904a84ced5e1efe6c34d7d3c15dab54f1dd9d00f22508d`).
- `HelloE171.class`: `JAVA_HELLO_E171_OK`, `42`, `spent 19 ms`, `gc obj: 8321->0`, **`E171_JVM_RET=0`**.
- `E171Bench.class` (`1,000`× `CRC16-CCITT`): **`JAVA_MINIJVM_OK crc16=0xfbdf iters=1000 total_ms=3993 acc=0`**, `JAVA_FREE_MEM=2097152`, `gc obj: 8474->0`, **`E171_JVM_RET=0`**.

### Cross-Runtime Benchmark (`CRC16-CCITT = 0xfbdf`, `1,000` iters, live E171)

| Runtime | Static Size | Time (`1,000` iters) | Relative vs Rust |
|---|---|---|---|
| Rust (`e171-rust-probe`, full COBS+CRC16 rt) | `828 KiB` | **`59.5 ms`** | `1×` |
| MicroPython `v1.24.1` (`EXTRA_FEATURES`) | `935 KiB` | `~2,603 ms` | `~44×` |
| Java 8 (`mini_jvm`, sync GC) | `885 KiB` (+`480 KiB` lib) | `3,993 ms` | `~67×` |

## ARMv5TE Porting Fixes (`KB E171-008`)

1. Aligned field offsets (`width`, class padded to 8 B) in `class.c` + `memcpy` field accessors in `jvm_util.c` + `echo 2 > /proc/cpu/alignment` (`UM_FIXUP`) to avoid ARMv5 rotating unaligned `ldr` (`PrintStream.charOut`).
2. Disabled JDWP (`jdwp_start_server()`) and set `java_debug = 0` before `execute()` so GC never dereferences `jdwpserver.clients == NULL`.
3. Synchronous GC (no background GC `pthread_create`) to avoid static-glibc ARMv5 pthread `SIGABRT`.

## `Jazelle DBX` Assessment

Prior safe userspace probe (`KB E171-006`) read `CP14 JIDR=0x64100004` (`WAITSTAT=0`)
and executed `bxj r12` without `SIGILL` (fallback when `JMCR.JE==0`). Mainline Linux
has no Jazelle subsystem and ARM kept CP14 setup specs proprietary; experimental
open-source efforts (`SonoSooS/libjz`, `neuschaefer/jzvm`) exist, so hardware DBX
is **deferred** in favor of working software `mini_jvm` (`E171_JVM_RET=0`).
