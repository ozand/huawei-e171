#!/usr/bin/env python3
"""Stdlib-only Q15 2-layer MLP trainer, EANM v1 exporter & C parity checker."""

import json
import math
import random
import struct
import subprocess
import sys

EANM_MAGIC = 0x45414E4D
EANM_VERSION = 1
LABELS = ["normal", "tone_spike", "wideband_noise", "signal_drop"]
IN_DIM = 12
HID_DIM = 16


def gen_frame(rng: random.Random, cls: int) -> list[int]:
    # 12 Q15-scaled features (0..10000): 8 spectrum bins + [energy, peak, flatness, delta]
    if cls == 0:  # normal
        bins = [rng.randint(800, 2200) for _ in range(8)]
        extra = [rng.randint(1200, 2400), rng.randint(1800, 2800), rng.randint(4500, 6500), rng.randint(-300, 300)]
    elif cls == 1:  # tone_spike
        k = rng.randint(0, 7)
        bins = [rng.randint(600, 1800) for _ in range(8)]
        bins[k] = rng.randint(6500, 9800)
        extra = [rng.randint(2500, 4200), bins[k], rng.randint(800, 2400), rng.randint(1500, 4500)]
    elif cls == 2:  # wideband_noise
        bins = [rng.randint(4500, 8200) for _ in range(8)]
        extra = [rng.randint(5500, 8500), rng.randint(6500, 9000), rng.randint(7000, 9500), rng.randint(800, 2500)]
    else:  # signal_drop
        bins = [rng.randint(50, 500) for _ in range(8)]
        extra = [rng.randint(100, 600), rng.randint(200, 700), rng.randint(2000, 5000), rng.randint(-6000, -2500)]
    return bins + extra


def train_mlp(rows, epochs=35, lr=0.05):
    rng = random.Random(42)
    W1 = [[rng.uniform(-0.3, 0.3) for _ in range(IN_DIM)] for _ in range(HID_DIM)]
    B1 = [0.0] * HID_DIM
    W2 = [[rng.uniform(-0.3, 0.3) for _ in range(HID_DIM)] for _ in range(len(LABELS))]
    B2 = [0.0] * len(LABELS)
    for _ in range(epochs):
        rng.shuffle(rows)
        for y, raw in rows:
            x = [v / 4096.0 for v in raw]
            z1 = [B1[i] + sum(W1[i][j] * x[j] for j in range(IN_DIM)) for i in range(HID_DIM)]
            h = [v if v > 0 else 0.0 for v in z1]
            logits = [B2[c] + sum(W2[c][i] * h[i] for i in range(HID_DIM)) for c in range(len(LABELS))]
            mx = max(logits)
            ex = [math.exp(v - mx) for v in logits]
            sm = sum(ex)
            dl = [ex[c] / sm - (1.0 if c == y else 0.0) for c in range(len(LABELS))]
            dh = [sum(W2[c][i] * dl[c] for c in range(len(LABELS))) * (1.0 if z1[i] > 0 else 0.0) for i in range(HID_DIM)]
            for c in range(len(LABELS)):
                B2[c] -= lr * dl[c]
                for i in range(HID_DIM):
                    W2[c][i] -= lr * dl[c] * h[i]
            for i in range(HID_DIM):
                B1[i] -= lr * dh[i]
                for j in range(IN_DIM):
                    W1[i][j] -= lr * dh[i] * x[j]
    return W1, B1, W2, B2


def export_eanm(path: str, W1, B1, W2, B2) -> None:
    max_lbl = 24
    s1 = max(max(abs(v) for r in W1 for v in r), max(abs(v) for v in B1), 1e-6)
    s2 = max(max(abs(v) for r in W2 for v in r), max(abs(v) for v in B2), 1e-6)
    q1 = lambda x: max(-32767, min(32767, int(round((x / s1) * 4096.0))))
    q2 = lambda x: max(-32767, min(32767, int(round((x / s2) * 4096.0))))
    with open(path, "wb") as f:
        f.write(struct.pack("<6I", EANM_MAGIC, EANM_VERSION, IN_DIM, HID_DIM, len(LABELS), max_lbl))
        for lb in LABELS:
            b = lb.encode("utf-8")[: max_lbl - 1]
            f.write(b + b"\x00" * (max_lbl - len(b)))
        for r in W1:
            f.write(struct.pack(f"<{IN_DIM}h", *(q1(v) for v in r)))
        f.write(struct.pack(f"<{HID_DIM}i", *(q1(v) * 4096 for v in B1)))
        for r in W2:
            f.write(struct.pack(f"<{HID_DIM}h", *(q2(v) for v in r)))
        f.write(struct.pack(f"<{len(LABELS)}i", *(max(-2147483647, min(2147483647, int(round((v / (s1 * s2)) * 4096.0 * 4096.0)))) for v in B2)))
        sz = f.tell()
    print(f"EANM_OK classes={len(LABELS)} hid={HID_DIM} size_b={sz} -> {path}")


def py_predict(path: str, x: list[int]) -> tuple[str, list[int]]:
    with open(path, "rb") as f:
        mg, vr, ind, hd, nc, ml = struct.unpack("<6I", f.read(24))
        assert mg == EANM_MAGIC and vr == EANM_VERSION
        lbls = [f.read(ml).split(b"\x00", 1)[0].decode("utf-8") for _ in range(nc)]
        w1 = [list(struct.unpack(f"<{ind}h", f.read(ind * 2))) for _ in range(hd)]
        b1 = list(struct.unpack(f"<{hd}i", f.read(hd * 4)))
        w2 = [list(struct.unpack(f"<{hd}h", f.read(hd * 2))) for _ in range(nc)]
        b2 = list(struct.unpack(f"<{nc}i", f.read(nc * 4)))
    h = []
    for i in range(hd):
        acc = b1[i] + sum(w1[i][j] * x[j] for j in range(ind))
        y = acc >> 12
        h.append(max(-32768, min(32767, y)) if y > 0 else 0)
    sc = [b2[c] + sum(w2[c][i] * h[i] for i in range(hd)) for c in range(nc)]
    best = max(range(nc), key=lambda i: sc[i])
    return lbls[best], sc


def main():
    if len(sys.argv) == 5 and sys.argv[1] == "--verify":
        mpath, cbin, vpath = sys.argv[2], sys.argv[3], sys.argv[4]
        rows = [json.loads(l) for l in open(vpath, encoding="utf-8") if l.strip()]
        ok = max_diff = 0
        for r in rows:
            pl, psc = py_predict(mpath, r["x"])
            out = subprocess.check_output([cbin, mpath, ",".join(map(str, r["x"]))], text=True).strip()
            cl, csc_s = out.split("|", 1)
            csc = [int(v) for v in csc_s.split(",")]
            diff = max(abs(a - b) for a, b in zip(psc, csc))
            max_diff = max(max_diff, diff)
            assert pl == cl and diff == 0, f"Mismatch: py={pl} {psc} c={cl} {csc}"
            if cl == r["label"]:
                ok += 1
        print(f"ANOM_PARITY_OK n={len(rows)} acc={ok/len(rows):.3f} max_diff={max_diff}")
        return
    mpath = sys.argv[1] if len(sys.argv) > 1 else r"T:\tmp\e171-goal\anomaly.bin"
    vpath = sys.argv[2] if len(sys.argv) > 2 else r"T:\tmp\e171-goal\val_anomaly.jsonl"
    rng = random.Random(123)
    tr = [(c, gen_frame(rng, c)) for _ in range(300) for c in range(len(LABELS))]
    va = [(c, gen_frame(rng, c)) for _ in range(50) for c in range(len(LABELS))]
    W1, B1, W2, B2 = train_mlp(tr)
    export_eanm(mpath, W1, B1, W2, B2)
    with open(vpath, "w", encoding="utf-8") as f:
        for c, x in va:
            f.write(json.dumps({"label": LABELS[c], "x": x}) + "\n")
    ok = sum(1 for c, x in va if py_predict(mpath, x)[0] == LABELS[c])
    print(f"ANOM_VAL_OK acc={ok/len(va):.3f} ({ok}/{len(va)}) -> {vpath}")


if __name__ == "__main__":
    main()
