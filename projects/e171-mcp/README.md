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
  - `dsp_fft` — runs `/runtimes/kissfft-q15` (`ARMv5TE` fixed-point Q15 256-pt FFT, `659 µs`/FFT).
  - `sh_run` — runs `/mnt/bin/sh -c <cmd>` (`BusyBox` on `microSD`).
- **Host adapter:** [`e171_mcp_host.py`](e171_mcp_host.py) unifies `12d1:1436` (`e171_state`, `modem_probe` raw), `12d1:1001` (`e171_boot_linux`), and `0525:a4a7` (`e171_reboot_modem` + transparent forwarding of all 8 device tools and resources).
- **Live `--mode cobs` test:** [`test_mcp_cobs_ram.py`](test_mcp_cobs_ram.py).

## MCP Client Config Example (stdio over SSH)

```json
{
  "mcpServers": {
    "huawei-e171": {
      "command": "ssh",
      "args": [
        "-o", "BatchMode=yes", "ozx1nano",
        "E171_USB=3-3.3.2 python3 /home/ozand/.cache/e171-stage2/work/e171-mcp/e171_mcp_host.py"
      ]
    }
  }
}
```

## Verified Live Results (`task-3887`, `task-3892`, `task-3945`, `task-3951`, `task-3957`)

- `cargo test`: **`3/3` pass** (`0.00 s`).
- Binary: **`896 KiB`** static `ARMv5TE` (`Tag_CPU_arch: v5TE`, **`There is no dynamic section`**), built in **`4.99 s`**.
  - `SHA-256: 2ece0b6e793c04fba67b96b2bd56ff4a7294c97584cd9d5c4596577714ecd5ab`
- Live E171 (`test_mcp_ram.py`, **8/8 checks PASS**; `e171_mcp_host.py` both modes PASS; `COBS` `task-3957` PASS):
  - `e171_mcp_host.py` (`stock_amss` `12d1:1436`): `modem_probe` OK (raw output); `dsp_fft` returns clear `requires linux_rt` error.
  - `e171_mcp_host.py` (`linux_rt` `0525:a4a7`): `12` unified tools discovered; `MemFree: 17700 kB`, `MemAvailable: 16820 kB`; `dsp_fft` -> **`PEAK_BIN=17 EXPECT=17 MATCH=1 TOTAL_US=131988 PER_FFT_US=659`**.
  - `--mode cobs` (`MCPC:` base64 pipe):
    - `>64 B` frame (`wire_len=154`) `proto_crc16` -> **`0xfbdf`** (`isError: false`).
    - `dsp_fft` -> **`PEAK_BIN=17 MATCH=1 PER_FFT_US=659`**.
    - Corrupted CRC -> JSON-RPC **`-32700` `CrcMismatch { rx: 34263, calc: 41853 }`**.
  - `proto_encode("abc")`: `len=7 chunks=1 hex=06616263514a00`.
  - `py_eval("print(6*7)")`: `42`; `java_run("HelloE171")`: `JAVA_HELLO_E171_OK`, `42`, `E171_JVM_RET=0`.

## `ADR-006` Cascade Update (`15` Tools, Live `CD1E153M` 2027-01-01)

- Added **`qmd_search`** (calls universal `e171-mini-qmd-univ` with optional external `--syn-file`) and **`tool_cascade`** (`r2` → `QM2 full` fallback on low margin, default `margin_threshold=18000`, optional `ids` → `ec61_3l_nce_mrl` `hybrid_rrf`). Model lookups prefer `/mnt/apps/aparser/` (`microSD`) before `/apps/`.
- Binary: **`908 KiB`** static `ARMv5TE` (`no dynamic section`, `SHA-256: fad237560fb4fddecb8f00ba5e4f4344eef1be19e5aac01ee14b53ab60692434`), `cargo test: 4/4` pass.
- **Live `zImage-runtime` (`2.91 MiB`):** `/apps:` empty, `MemFree=14,684 kB`, `MCPC_RUN tools/list` **`0.31 s`** (`15` tools), `BAD_CRC -32700`, clean `12d1:1436`.
- **Live `zImage-aparser` (`5.55 MiB`, [`test_mcp_cascade_ram.py`](test_mcp_cascade_ram.py)):** `MemFree=15,468 kB`, `qmd_search` (`1,526 µs` pure, external `.syn`), `tool_cascade` fast-path (`"tier":"r2","action":"tasks.control","margin":114780`), low-margin fallback (**`"tier":"qm2","action":"config.get","router_top1":"config.update"`**), optional `hybrid_rrf` (`4.31 s`), `BAD_CRC -32700`, clean `12d1:1436`.
  - `unknown_tool("nope")`: `isError: true`; clean `REBOOT` -> `12d1:1436`.
