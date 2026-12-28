# ADR-003: Run a lightweight MCP (JSON-RPC 2.0) server directly on E171 in Rust

**Status**: Accepted — Implemented
**Date**: 2026-12-29
**Authors**: ozand, Antigravity
**Supersedes**: None
**Related**: ADR-001, ADR-002, `#18`, `#19`, `#21`, `#22`

## Context
Huawei E171 runs `Linux 6.1.119` with `~19 MiB` free RAM (far more than typical
ESP32 heap) and already hosts `MicroPython v1.24.1`, static `Rust` (`e171-sidecar-proto`),
`mini_jvm` Java 8, and `BusyBox 1.36.1` inside `zImage-runtime` (`2.7 MiB`).
Currently host/agent callers use ad-hoc text commands (`INFO`, `LIST`, `BUF_PUT64`,
`RT_RUN`). Following the `esp-claw` pattern (`JSON-RPC 2.0` MCP with typed device
tools + dynamic script execution), an on-device MCP server makes E171 self-describing
to any peer (host PC, SSH session, Cardputer ADV / `esp-claw`, or local `tinybot`).

## Decision
Build **`projects/e171-mcp/`** as a zero-external-dependency static **Rust**
(`armv5te-unknown-linux-gnueabi`) **MCP JSON-RPC 2.0** server reusing
`projects/cardputer-sidecar/e171-sidecar-proto/` (`COBS` + `CRC16-CCITT`).
- Supports `--mode line` (newline-delimited JSON-RPC over stdin/stdout) and
  `--mode cobs` (`COBS(json || CRC16_BE) || 0x00` for `CDC ACM` / Cardputer).
- Exposes `initialize`, `ping`, `resources/list`, `resources/read` (`e171://state`,
  `e171://runtimes`), `tools/list`, and `tools/call` (`e171_info`, `e171_list`,
  `proto_crc16`, `proto_encode`, `py_eval`, `java_run`, `sh_run`).
- Non-goal: moving `DMSS` RAM-boot or `0:AMSS` `AT`/`DIAG` modem access onto the
  Linux process (those physically belong to external modes per ADR-001).

## Alternatives Considered
- **Host-only MCP server:** works for a single host, but leaves E171 itself using
  ad-hoc commands when connected to another host, Cardputer ADV, or local agent (rejected).
- **Heavy MCP SDK crate (`rmcp`/`tokio`/`serde`):** unnecessary RAM/binary/offline-build
  overhead for a constrained `armv5te` target (rejected; zero-dep Rust builds in ~4 s).

## Consequences
- *What gets easier:* any MCP-capable host/agent discovers E171 tools & resources cleanly.
- *What gets harder:* hand-rolled minimal JSON parsing covers only MCP request shapes;
  mode switching (`12d1:1436` <-> `0525:a4a7`) remains an external host wrapper concern.
- *What does not change:* ADR-001 dual-mode RAM-boot and `e171-sidecar-proto` wire format.

## Test Contract
| Claim in Decision | Test | Currently |
|---|---|---|
| `--mode line` & `--mode cobs` roundtrip MCP requests | `cargo test` in `projects/e171-mcp` | passing (`3/3`, `task-3887`) |
| `e171-mcp` links `e171-sidecar-proto` statically for `armv5te` | `build_mcp.sh` (`no dynamic section`) | passing (`896 KiB`, `f11086db...92d7`) |
| Live E171 executes `initialize`, `tools/list`, `resources/read`, `tools/call` | `test_mcp_ram.py` on `ozx1nano` | passing (`8/8`, `task-3892`) |

## References
- [ADR-001](ADR-001-dual-mode-ram-boot-over-nand-linux.md), [ADR-002](ADR-002-e171-runtimes-first-defer-cardputer-sidecar.md)
- [`e171-sidecar-proto`](../../projects/cardputer-sidecar/e171-sidecar-proto/), [`e171-runtime`](../../projects/e171-runtime/)
