# `e171-mcp` — On-Device Rust MCP (JSON-RPC 2.0) Server (`#23`)

Zero-external-dependency static **Rust** (`armv5te-unknown-linux-gnueabi`)
**Model Context Protocol (MCP)** server running directly on **Huawei E171**
(`Linux 6.1.119`, `zImage-runtime` `2.8 MiB`, `~18.1 MiB` free RAM).
Reuses [`../cardputer-sidecar/e171-sidecar-proto/`](../cardputer-sidecar/e171-sidecar-proto/)
(`COBS` + `CRC16-CCITT`).

- **ADR:** [`docs/adr/ADR-003-on-device-rust-mcp-server.md`](../../docs/adr/ADR-003-on-device-rust-mcp-server.md)
- **Issue:** [`#23`](https://github.com/ozand/huawei-e171/issues/23)

## Modes

- `--mode line` *(default)*: newline-delimited JSON-RPC 2.0 over stdin/stdout (used by `MCP_RUN` in `e171-runtime` or host/SSH piping).
- `--mode cobs`: `COBS(json || CRC16-CCITT_BE) || 0x00` frames over serial / `CDC ACM` (compatible with Cardputer ADV `esp-rs`).

## MCP Surface (`protocolVersion: "2024-11-05"`)

- **Methods:** `initialize`, `notifications/initialized`, `ping`, `resources/list`, `resources/read`, `tools/list`, `tools/call`.
- **Resources:** `e171://state` (arch, uptime, meminfo, `/proc/cpu/alignment`), `e171://runtimes` (`/runtimes`, `/apps`).
- **Tools:**
  - `e171_info`, `e171_list` — system status and directories.
  - `proto_crc16`, `proto_encode` — in-process `e171-sidecar-proto` (`COBS`/`CRC16`).
  - `py_eval` — executes `/bin/micropython -c <code>`.
  - `java_run` — runs a `.class` under `/runtimes/jvm-lib/` via `mini_jvm` (rejects `/`, `\`, `..`).
  - `sh_run` — runs `/mnt/bin/sh -c <cmd>` (`BusyBox` on `microSD`).

## Verified Live Results (`task-3887`, `task-3892`, 2026-12-29)

- `cargo test`: **`3/3` pass** (`0.00 s`).
- Binary: **`896 KiB`** static `ARMv5TE` (`Tag_CPU_arch: v5TE`, **`There is no dynamic section`**), built in **`4.94 s`**.
  - `SHA-256: f11086db14458f3bf6816d7801ffdecaaff9fbd01da17490b2b3e25e080192d7`
- Live E171 (`test_mcp_ram.py`, **8/8 checks PASS**, RAM-only, clean `REBOOT` -> `12d1:1436`):
  - `resources/read e171://state`: `MemFree: 18148 kB`, `MemAvailable: 17268 kB`, `User faults: 2 (fixup)`.
  - `proto_crc16`: **`0xfbdf`** (`isError: false`).
  - `proto_encode("abc")`: **`len=7 chunks=1 hex=06616263514a00`**.
  - `py_eval("print(6*7)")`: **`42`**.
  - `java_run("HelloE171")`: **`JAVA_HELLO_E171_OK`**, `42`, `spent 20 ms`, `E171_JVM_RET=0`.
  - `unknown_tool("nope")`: `isError: true`, `"unknown tool: nope"`.
