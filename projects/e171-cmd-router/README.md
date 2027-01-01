# `e171-cmd-router` — Fast Fixed-Point Command & Intent Router

Ultra-lightweight `fastText`-style character n-gram (`3..5`) hash classifier
with `INT8`/`Q15` integer math (zero `float`, ARMv5TE `SMLABB`/`SMLATT` ready)
for Huawei E171 (`CD1E153M` / `MSM6290`).

## Hypothesis & Verification Contract
- **Hypothesis:** Char n-gram hashing (`16,384` buckets) + quantized linear head
  classifies Russian/English E171 commands in `< 1 ms` and `< 1 MiB` RAM with
  exact Python-to-C integer parity.
- **Control:** Pure-Python reference inference over the exported `.bin` weights.
- **Pass Criterion:** Host `gcc -O2 -Wall -Wextra -Werror` builds cleanly and
  C predictions/scores match the Python reference (`max_diff == 0`).

## Files
- `sample_intents.jsonl` — starter RU/EN command dataset (E171 / MCP intents).
- `train_router.py` — stdlib-only trainer, Q15/INT8 exporter (`ERTR` v1 `.bin`),
  and Python↔C parity checker.
- `e171_router.c` — standalone zero-`float` C engine (`mmap`/`fread` + CLI).

## Quick Check (Host)
```bash
python3 train_router.py sample_intents.jsonl /tmp/router.bin
gcc -O2 -Wall -Wextra -Werror e171_router.c -o /tmp/e171_router
python3 train_router.py --verify /tmp/router.bin /tmp/e171_router sample_intents.jsonl
```

## Cross-Compile (ARMv5TE)
```bash
arm-linux-gnueabi-gcc -O3 -march=armv5te -mtune=arm926ej-s \
  -mfloat-abi=soft -static e171_router.c -o e171_router-armv5te
```

## Verified Results (2026-12-30)
- **Host (`ozx1nano`, `gcc -O2 -Wall -Wextra -Werror`):** `router.bin` `40.2 KiB` (`5` classes, `4096` buckets), `PARITY_OK samples=28 max_diff=0`, `per_req_us=1` (1000 iters).
- **Live Huawei E171 (`3-3.3.2`, RAM-boot `zImage-ai-bench` `2.3 MiB`, `495 KiB` static `ARMv5TE` ELF, clean `REBOOT` → `12d1:1436`):**
  - `ROUTER_BENCH label=dsp_fft iters=1000 total_us=37475 per_req_us=37 mem_free_kb=21276 sink=1000`
  - `status` → `sys_status`, `reboot` → `reboot_stock`.

## H1 Upgrade (`e171-router-v3`, Live `CD1E153M` 2027-01-01)
- Added backward-compatible `pad0 & 1u` flag in `e171_router.c` (salted word unigrams + bigrams, `×2` weight).
- On `hard_56` (`hard_16` + strictly disjoint blind `hard_40`, `zImage-hadi-r` `7.1 MiB`, `898 KiB` model):
  - `r0` (base `router_56`): `33/56 (58.9%)`, `hard_40 = 23/40 (57.5%)`, `183 µs`.
  - `r1` (`r56s_8k`, colloquial distill): `39/56 (69.6%)`, `hard_40 = 28/40 (70.0%)`, `183 µs`.
  - **`r2` (`r56s_8k_wb`, word+bigram `8K`):** **`40/56 (71.4%)`**, **`hard_40 = 29/40 (72.5%)`**, **`213 µs`**, `6.54×` margin separation (`mgn_ok_med=83,657` vs `mgn_bad_med=12,785`).
  - `r3` (`r56s_16k_wb`, `1.75 MiB`): `39/56 (69.6%)`, rejected (keep `8K`).
- See [`docs/HADI_E171_RESULTS.md`](../../docs/HADI_E171_RESULTS.md) and [`ADR-006`](../../docs/adr/ADR-006-platform-runtime-vs-aparser-bundle.md).
