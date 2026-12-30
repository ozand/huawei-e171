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
- `train_anomaly.py` — stdlib-only synthetic dataset + trainer + `EANM` v1 exporter + Python↔C parity check.
- `e171_anomaly.c` — standalone `Q15` inference engine (`--bench` + feature vector CLI).

## Quick Check
```bash
python3 train_anomaly.py /tmp/anomaly.bin /tmp/val_anomaly.jsonl
gcc -O2 -Wall -Wextra -Werror e171_anomaly.c -o /tmp/e171_anomaly
python3 train_anomaly.py --verify /tmp/anomaly.bin /tmp/e171_anomaly /tmp/val_anomaly.jsonl
```
