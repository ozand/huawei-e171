# `kissfft-dsp` — Static `ARMv5TE` Q15 vs Soft-Float FFT Benchmark

Cross-compiled [`mborgerding/kissfft`](https://github.com/mborgerding/kissfft)
benchmark comparing fixed-point **Q15 (`int16_t`)** against **soft-float (`float`)**
on **Huawei E171** (`ARM926EJ-S`, `ARMv5TE`, no FPU, `Linux 6.1.119`, RAM-boot).

## Files

- [`bench_kissfft.c`](bench_kissfft.c) — 256-point FFT of sine wave at bin 17 (200 iterations).
- [`build_kissfft.sh`](build_kissfft.sh) — builds static `kissfft-bench-q15` (`523 KiB`) and `kissfft-bench-f32` (`527 KiB`), `Tag_CPU_arch: v5TE`.
- [`e171-kissfft-init.c`](e171-kissfft-init.c) + [`build_kissfft_zimage.sh`](build_kissfft_zimage.sh) — packages both into RAM-only `zImage-kissfft` (`2.1 MiB`).
- [`test_kissfft_ram.py`](test_kissfft_ram.py) — live runner over `/dev/ttyACM*` (`0525:a4a7`).

## Verified Live Results (`task-3318`, 2026-12-28, [Issue #16](https://github.com/ozand/huawei-e171/issues/16))

| Mode | `NFFT` | `ITERS` | `PEAK_BIN` | `TOTAL_US` | `PER_FFT_US` | Throughput |
|---|---|---|---|---|---|---|
| **Q15 (`int16_t`)** | `256` | `200` | `17` (`MATCH=1`) | **`131,927`** | **`659 µs`** | **`~1,517 FFT/s`** |
| Soft-float (`f32`) | `256` | `200` | `17` (`MATCH=1`) | `479,278` | `2,396 µs` | `~417 FFT/s` |

- **Measured speedup:** **`3.63×`** faster in Q15 fixed-point.
- Clean `REBOOT` -> `12d1:1436`. Zero NAND writes.
