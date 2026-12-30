# `e171-dsp-anomaly` — Fixed-Point `ARMv5TE` Q15 Signal & Telemetry Anomaly Classifier

Zero-`float`, zero-`libm` 2-layer `Q15` MLP (`SMLABB`/`SMLATT` accelerated) for
classifying `kissfft` Q15 spectral summaries or `diag-telemetry` radio windows
(`RSSI`, `RSCP`, `Ec/Io`, jitter, drop rate) directly on Huawei E171.

## Classes (`4`)
- `normal` — nominal spectrum / stable link
- `tone_spike` — narrowband carrier / interference spike
- `wideband_noise` — elevated broadband noise floor
- `signal_drop` — sudden signal collapse / fade

## Files
- `train_anomaly.py` — stdlib-only synthetic dataset + trainer + `EANM` v1 exporter (`B2` scaled by `s1 * s2`) + Python↔C parity check.
- `e171_anomaly.c` — standalone `Q15` inference engine (`--bench` + feature vector CLI; live `18 µs/frame` via `MCPC_RUN` COBS).
- `e171_fft_anomaly.c` — real 256-pt `kissfft` Q15 → 12 spectral features → `EANM` v1 `SMLABB` MLP (`dump` mode + 40-sample unseen benchmark).
- `import_diag_windows.py` — converts `diag-telemetry` JSONL (`rssi_dbm` / `csq_rssi`) into 12-feature Q15 windows (`--diag`) and trains `anomaly_fft.bin` from real `kissfft` Q15 dumps (`--train-fft`).

## Quick Check & Live Results
```bash
python3 train_anomaly.py /tmp/anomaly.bin /tmp/val_anomaly.jsonl
gcc -O2 -Wall -Wextra -Werror e171_anomaly.c -o /tmp/e171_anomaly
python3 train_anomaly.py --verify /tmp/anomaly.bin /tmp/e171_anomaly /tmp/val_anomaly.jsonl
```
- `e171-fft-anomaly /apps/anomaly_fft.bin` (`712 B` model trained on 80 real `kissfft` Q15 dumps, `80/80` train fit): live on `CD1E153M` (`3-3.3.2`) — **`FFT_ANOM_OK acc=40/40 fft_feat_us=795 mlp_us=24 total_us=819`** (`1,221 frames/s`).
- `e171-anomaly` via `e171-mcp --mode cobs` (`dsp_anomaly`): **`ANOM_BENCH label=normal iters=500 total_us=9308 per_frame_us=18 mem_free_kb=15008`**.
- `diag-telemetry` live radio capture note: `AT+CPIN?` returned `+CME ERROR: 13`, `AT^SYSINFO:1,0,1,5,255,,4`, `AT+CSQ` returned `+CME ERROR: 13` (no SIM inserted on test unit); `import_diag_windows.py --diag` is smoke-tested on synthetic CSQ JSONL (`DIAG_WINDOWS count=3`).
