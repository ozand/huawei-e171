#!/usr/bin/env python3
"""Convert real diag-telemetry JSONL logs (RSSI/RSCP/EcIo/CSQ) into 12-feature Q15 windows
AND train anomaly_fft.bin from real kissfft Q15 dumped feature vectors."""

import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import train_anomaly as TA


def diag_jsonl_to_windows(path: str, win: int = 8) -> list[list[int]]:
    vals = []
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if not line:
                continue
            obj = json.loads(line)
            v = obj.get("rssi_dbm")
            if v is None:
                csq = obj.get("csq_rssi", -1)
                v = (-113 + 2 * csq) if 0 <= csq <= 31 else -120
            # Scale [-120..-50 dBm] -> [0..9000] Q15 feature range
            q = max(0, min(9000, int((v + 120) * 9000 / 70)))
            vals.append(q)
    out = []
    if len(vals) < win:
        return out
    for i in range(len(vals) - win + 1):
        w = vals[i : i + win]
        mean = sum(w) // win
        peak = max(w)
        mn = min(w)
        flat = (mn * 8000 // peak) if peak > 0 else 0
        delta = w[-1] - w[0]
        out.append(w + [mean, peak, flat, delta])
    return out


def train_from_fft_dump(dump_path: str, out_bin: str) -> None:
    l2i = {lb: i for i, lb in enumerate(TA.LABELS)}
    rows = []
    with open(dump_path, encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if not line:
                continue
            lb, vs = line.split("|", 1)
            rows.append((l2i[lb], [int(x) for x in vs.split(",")]))
    W1, B1, W2, B2 = TA.train_mlp(rows, epochs=60, lr=0.05)
    TA.export_eanm(out_bin, W1, B1, W2, B2)
    ok = sum(1 for y, x in rows if TA.py_predict(out_bin, x)[0] == TA.LABELS[y])
    print(f"FFT_TRAIN_OK n={len(rows)} acc={ok/len(rows):.3f} ({ok}/{len(rows)}) -> {out_bin}")


if __name__ == "__main__":
    if len(sys.argv) == 4 and sys.argv[1] == "--train-fft":
        train_from_fft_dump(sys.argv[2], sys.argv[3])
    elif len(sys.argv) == 3 and sys.argv[1] == "--diag":
        ws = diag_jsonl_to_windows(sys.argv[2])
        print(f"DIAG_WINDOWS count={len(ws)}")
        for w in ws[:3]:
            print(" ", w)
    else:
        print("Usage: import_diag_windows.py --train-fft <dump.txt> <out.bin>", file=sys.stderr)
        print("   or: import_diag_windows.py --diag <diag.jsonl>", file=sys.stderr)
        sys.exit(2)
