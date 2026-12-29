# ADR-002: Prioritize E171 software/runtimes and defer Cardputer ADV integration

**Status**: Accepted
**Date**: 2026-12-28
**Authors**: ozand, Antigravity
**Supersedes**: None
**Related**: ADR-001, `#15`, `#16`, `#18`, `#19`, `#20`, `#21`

## Context
`e171-sidecar-proto` (zero-dependency `#![no_std]` `COBS` + `CRC16-CCITT` crate)
is extracted, unit-tested (`3/3`), cross-checked with `sidecar_proto.py` (`0xfbdf`),
and verified live on E171 via `rust-armv5te` (`820 KiB` static, `34.1 µs`/rt).
No `esp-rs` Cardputer ADV firmware project exists yet in this repo, while the E171
itself still needs cohesive runtime tooling across Python (`MicroPython v1.24.1`),
Rust (`armv5te-unknown-linux-gnueabi`), and lightweight Java (`JVM` / `Jazelle DBX` probe).

## Decision
1. **Defer** Cardputer ADV (`esp-rs`) sidecar wiring to a tracked backlog issue.
   Keep `projects/cardputer-sidecar/e171-sidecar-proto/` stable as the shared wire contract.
2. **Focus** active work on E171 software tooling and runtimes: Python (`MicroPython`),
   Rust (static `armv5te`), and evaluating a lightweight Java runtime (`JamVM` or minimal JVM,
   plus safe userspace check of `Jazelle DBX` given `JIDR=0x64100004`).
Non-goal: building ESP32 firmware or designing direct Cardputer-to-E171 hardware wiring now.

## Alternatives Considered
- **Start Cardputer ADV (`esp-rs`) integration immediately:** pulls work into a second
  board/toolchain before E171 has a convenient way to run and swap programs (rejected for now).
- **Standardize on a single runtime only (e.g., C or MicroPython):** simplifies packaging,
  but gives up Rust's shared `no_std` crate safety and skips testing lightweight JVM/`Jazelle` (rejected).

## Consequences
- *What gets easier:* faster iteration on E171-only apps, benchmarks, and reusable `microSD` launch tooling.
- *What gets harder:* cross-device `ESP32 ↔ E171` integration remains unverified on real ESP32 hardware.
- *What does not change:* dual-mode RAM-boot (ADR-001) and the `64 B`-chunked `COBS`/`CRC16` wire format.

## Test Contract
| Claim in Decision | Test | Currently |
|---|---|---|
| Shared `no_std` crate matches Python `CRC16` and passes unit tests | `cargo test` + `sidecar_proto.py` (`0xfbdf`, 3/3 each) | passing |
| `e171-rust-probe` links shared crate and runs on E171 | `projects/rust-armv5te/test_rust_ram.py` (`task-3451`) | passing |
| Lightweight JVM runs `.class` on E171 within `~21 MiB` RAM | [`#20`](https://github.com/ozand/huawei-e171/issues/20) | not yet written |
| Unified app runner launches Python/Rust/Java without rebuilding `zImage` | [`#21`](https://github.com/ozand/huawei-e171/issues/21) | not yet written |
| Cardputer ADV (`esp-rs`) integration deferred cleanly | [`#19`](https://github.com/ozand/huawei-e171/issues/19) | deferred |

## References
- [e171-sidecar-proto](../../projects/cardputer-sidecar/e171-sidecar-proto/), [PROTOCOL.md](../../projects/cardputer-sidecar/PROTOCOL.md)
- [KB E171-006](../../kb/lessons/E171-006-userspace-cp14-probe-and-nosudo-ext3-rootfs.md) (`JIDR=0x64100004`)

## Addendum (2026-12-28)
Implemented and verified live on Huawei E171 (RAM-only, `task-3601`, `task-3768`):
- `#21` [`projects/e171-runtime/`](../../projects/e171-runtime/): single `zImage-runtime` (`2.7 MiB`, `SD=1`, `~19.2 MiB` free) + `e171ctl.py` + expanded `MicroPython v1.24.1` (`935 KiB`, `EXTRA_FEATURES`) + expanded `e171-rust-probe` (`828 KiB`, CLI).
- `#20` [`projects/e171-java/`](../../projects/e171-java/): static `mini_jvm` (`885 KiB` + `480 KiB` trimmed `jvm-lib`, aligned fields, `java_debug=0`, sync GC) runs real `javac --release 8` `.class` (`HelloE171` `19 ms`, `E171Bench` `crc16=0xfbdf` `3,993 ms`, `E171_JVM_RET=0`). Hardware `Jazelle DBX` deferred.

## Addendum (2026-12-29)
Deferred item [`#19`](https://github.com/ozand/huawei-e171/issues/19) is now **completed and verified on real hardware** (closed):
- Dedicated private repo [`ozand/e171-cardputer-sidecar`](https://github.com/ozand/e171-cardputer-sidecar) (`main` @ `7bfd01b`, local `t:\Code\esp32\e171-cardputer-sidecar\`) reuses `e171-sidecar-proto` verbatim (`#![no_std]`, zero heap, zero duplicated COBS/CRC16).
- Flashed `92,704 B` `esp-hal 1.3.0` (`UsbSerialJtag`) firmware to real Cardputer ADV (`esp32s3 v0.2`, MAC `3c:0f:02:e9:6e:d8`), passing `8/8` standalone self-tests and live 3-way roundtrip (`PING`, `153 B` `CRC -> 0xfbdf`, `FFT -> PEAK_BIN=17`, bad-CRC reject `-32700`, clean recovery & `REBOOT -> 12d1:1436`).
