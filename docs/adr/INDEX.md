# Architecture Decision Records (ADR)

| Number | Title | Status | Date | Related |
|---|---|---|---|---|
| [ADR-001](ADR-001-dual-mode-ram-boot-over-nand-linux.md) | Keep stock `0:AMSS` on NAND and boot Linux via RAM only (dual-mode) | Accepted — Implemented | 2026-12-28 | `#13`, `#14`, `KB E171-007` |
| [ADR-002](ADR-002-e171-runtimes-first-defer-cardputer-sidecar.md) | Prioritize E171 software/runtimes (Python, Rust, lightweight Java) and defer Cardputer ADV integration | Accepted — Implemented (incl. `#19`) | 2026-12-28 | `#15`, `#16`, `#18`, `#19`, `#20`, `#21` |
| [ADR-003](ADR-003-on-device-rust-mcp-server.md) | Run a lightweight MCP (JSON-RPC 2.0) server directly on E171 in Rust | Accepted — Implemented | 2026-12-29 | `#23`, `#24`, `e171-sidecar-proto` |
| [ADR-004](ADR-004-three-level-tool-cascade-bitnet5.md) | 3-level tool cascade (`router` + `BitNet5 base-3 loop2` + `ECDX` `pread()`) | Accepted — Implemented (`#30`–`#32` closed) | 2026-12-30 | `#30`, `#31`, `#32`, `#33`, `ADR-001`..`003` |
| [ADR-005](ADR-005-on-device-edgecoder-encoder.md) | On-device `EdgeCoder` DeBERTa-v2 encoder (`EENC v1` + `EEMB v1` + `enc_embed`) | Accepted — Implemented (`#46`–`#49`) | 2026-12-30 | `#46`, `#47`, `#48`, `#49`, `ADR-001`, `ADR-003`, `ADR-004` |
| [ADR-006](ADR-006-platform-runtime-vs-aparser-bundle.md) | Separate reusable `zImage-runtime` platform from private A-Parser bundle (`r2 → QM2 full`) | Accepted — Implemented | 2027-01-01 | `ADR-001`..`005`, `HADI_E171_RESULTS.md` |

Numbers append only. Accepted ADRs are superseded by follow-on records, never rewritten in place.
