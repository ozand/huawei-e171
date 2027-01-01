# ADR-006: Separate Reusable `zImage-runtime` Platform from Private A-Parser Cascade Bundle (`r2 → QM2 full`)

**Status**: Accepted — Implemented
**Date**: 2027-01-01
**Authors**: ozand, Antigravity
**Supersedes**: None (refines `ADR-004` runtime default)
**Related**: `ADR-001`, `ADR-002`, `ADR-003`, `ADR-004`, `ADR-005`, [HADI_E171_RESULTS.md](../HADI_E171_RESULTS.md)

## Context
Two findings converged after live `CD1E153M` HADI testing (`zImage-hadi-ec` `4.7 MiB`, `zImage-hadi-r` `7.1 MiB`, commit `30c7b3d`):
1. **Architecture mixing:** `projects/e171-runtime/build_runtime_zimage.sh` silently auto-bundled private A-Parser models (`router_56.bin`, `tok_56.bin`, `cards.bin`, `model_bitnet5_loop2_56.bin`) directly into `zImage-runtime` (`2.8 MiB → 4.2 MiB`), and `e171-mini-qmd-v2` embeds domain-specific A-Parser synonyms in `mini_qmd_syn.h`. Adding `ec61_3l_nce_mrl` would push the shared platform image past `7.5 MiB` (longer `DMSS` upload, lower `MemFree`).
2. **Live cascade winner:** On blind `hard_40` + regression `hard_16` (`hard_56`), `r2` (`r56s_8k_wb.bin`, `898 KiB`, `213 µs`) → `QM2 full` (`78.5 KiB`, `1.4 ms` pure) on lowest-margin `20%` reached **`41/56 (73.2%)` at `5.6 ms` avg** (`137×` faster than `r2 → echyb` at identical accuracy). `BitNet5` (`e171-moe`) degraded `r1` (`11/16 → 9/16`) and suffered duplicate `"` suffixes after byte-Trie locking.

## Decision
1. **Clean platform image (`zImage-runtime`, default):** `build_runtime_zimage.sh` without flags packs **only** reusable, domain-agnostic engines (`micropython-rt`, `e171-rust-probe`, `e171-jvm`, `e171-mcp`, `kissfft-q15`, `e171-router-v3`/`v2`, `e171-edgecoder-v2`, `e171-card`, `e171-anomaly`, `e171-fft-anomaly`). It **never** auto-embeds `/apps/*.bin` or `e171-mini-qmd-v2` (while `mini_qmd_syn.h` remains compiled-in).
2. **Private A-Parser assets live outside `zImage-runtime`:**
   - Primary deployment: **`microSD` (`ro,noload`, `/mnt/apps/aparser/`)** — zero bytes in `zImage`, instant model swaps without kernel repack.
   - Optional RAM-only fallback: **`./build_runtime_zimage.sh --bundle aparser`** produces a separate local **`zImage-aparser`** (`initramfs_aparser.list`) containing `e171-mini-qmd-v2` and A-Parser models.
3. **Production cascade default for A-Parser:** `r2` (`r56s_8k_wb.bin`) → `QM2 full` (`78.5 KiB`) on lowest-margin `20%` + deterministic `slot_extract.py`. `ec61_3l_nce_mrl` stays available as an optional semantic fallback (`49/56 = 87.5%` `TOP-5`). `BitNet5` (`e171-moe`) is retired from A-Parser tool selection.
4. **Non-goals:** This ADR does **not** move `e171-mini-qmd-v2` synonyms into `.qmdx` yet (deferred until a second non-A-Parser corpus needs `mini-QMD`), does **not** modify NAND (`ADR-001`), and does **not** commit binary weights or `zImage` artifacts to git.

## Consequences
- **What gets easier:** `zImage-runtime` stays compact and domain-agnostic; A-Parser models (`976.5 KiB` combined) update on `microSD` without rebuilding the kernel; `build_runtime_zimage.sh` enforces `CONFIG_ARCH_MULTI_V5=y` / `CONFIG_CPU_ARM926T=y` / `# CONFIG_VFP is not set`.
- **What gets harder:** Running the A-Parser cascade without `microSD` requires passing `--bundle aparser` to build a separate `zImage-aparser`.
- **What does not change:** RAM-only boot (`ADR-001`), `e171-mcp` COBS protocol (`ADR-003`), `EENC`/`EEMB` format (`ADR-005`), and `.gitignore` exclusion of `*.bin` / `*.img`.

## Alternatives Considered
- **Keep bundling A-Parser models in `zImage-runtime`:** rejected — mixes private app data with the reusable platform image, wastes RAM, and slows every `DMSS` upload.
- **Upload `ec61_3l_nce_mrl` (`3.3 MiB`) via `e171ctl.py put`:** rejected — serial `BUF_PUT64` is slow for multi-MiB files (fine for small `78.5 KiB` `.qmdx` iteration only).
- **Keep `BitNet5` (`e171-moe`) as Level 2 reranker:** rejected — live `CD1E153M` `moe5` (`9/16`) trailed standalone `r1`/`r2` (`11/16`) and `r2 → QM2` (`5.6 ms` avg).

## Test Contract
| Claim in Decision | Test | Currently |
|---|---|---|
| `r2 → QM2 full` (`20%` gate) beats standalone `r2` on `hard_56` at `< 10 ms` avg | Live `CD1E153M` `zImage-hadi-r` (`30c7b3d`) | passing (`41/56 = 73.2%`, `5.6 ms` avg) |
| `BitNet5` `moe5` degrades `r1` on live hardware | Live `CD1E153M` `hra moe5` (`30c7b3d`) | passing (`9/16` vs `11/16`) |
| `build_runtime_zimage.sh` default emits clean `zImage-runtime` (`0` `/apps/*`, universal `e171-mini-qmd-univ`) | Live `CD1E153M` `zImage-runtime` (`2.91 MiB`, `SHA-256: 73f1c7bb...e885`) | passing (`/apps:` empty, `14.3 MiB` free, `15` MCP tools, `BAD_CRC -32700`) |
| `build_runtime_zimage.sh --bundle aparser` emits lean `zImage-aparser` with `e171-mcp` COBS cascade | Live `CD1E153M` `zImage-aparser` (`5.55 MiB`, `SHA-256: c8cac2a9...5235`) | passing (`15.1 MiB` free, `r2`, `qm2` rescue `config.update→config.get`, `hybrid_rrf`, `BAD_CRC -32700`) |
| `mini-QMD v2` loads synonyms externally via `--syn-file` (`-DQMD_NO_BUILTIN_SYN`) | `e171-mini-qmd-univ` (`495K`, `strings` check + live `qmd_search`) | passing (`CLEAN_ZERO_BUILTIN_SYN`, `1,526 µs` pure) |

## References
- [HADI_E171_RESULTS.md](../HADI_E171_RESULTS.md)
- [projects/e171-runtime/build_runtime_zimage.sh](../../projects/e171-runtime/build_runtime_zimage.sh)
- [projects/e171-mini-qmd/mini_qmd_syn.h](../../projects/e171-mini-qmd/mini_qmd_syn.h)
