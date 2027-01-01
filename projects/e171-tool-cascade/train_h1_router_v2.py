#!/usr/bin/env python3
"""H1.1 / H1.2 / H1.3 router_56 GPU trainer (word+bigram+char + margin stats).

Reuses train_router.py FNV-1a and ERTR v1 format (pad0 bit 0 = word+bigram x2).
Never reads hard_16 or hard_40 during training.
"""

import json
import os
import struct
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "e171-cmd-router"))

import torch
import torch.nn.functional as F
import train_router as R


def extract_buckets_v2(text: str, n_buckets: int, use_words: bool = True) -> list[int]:
    bk = R.extract_buckets(text, n_buckets)
    if use_words:
        norm = " ".join(text.lower().strip().split())
        words = norm.split()
        prev = ""
        for w in words:
            wb = w.encode("utf-8")
            hw = (R.fnv1a_32(wb) ^ 0x57310001) % n_buckets
            bk.append(hw); bk.append(hw)
            if prev:
                pb = (prev + " " + w).encode("utf-8")
                hb = (R.fnv1a_32(pb) ^ 0x57320002) % n_buckets
                bk.append(hb); bk.append(hb)
            prev = w
    return bk


def train_and_export(train_rows, val_rows, out_path, n_buckets=8192, use_words=False, epochs=35, device="cuda"):
    labels = sorted({r["intent"] for r in train_rows})
    l2i = {l: i for i, l in enumerate(labels)}
    nc = len(labels)
    t0 = time.time()
    X_tr = torch.zeros((len(train_rows), n_buckets), dtype=torch.float32)
    y_tr = torch.zeros(len(train_rows), dtype=torch.long)
    for i, r in enumerate(train_rows):
        b = extract_buckets_v2(r["text"], n_buckets, use_words)
        y_tr[i] = l2i[r["intent"]]
        if b:
            inv = 1.0 / len(b)
            for k in b:
                X_tr[i, k] += inv
    X_tr, y_tr = X_tr.to(device), y_tr.to(device)
    W = torch.zeros((nc, n_buckets), device=device, requires_grad=True)
    Bvec = torch.zeros(nc, device=device, requires_grad=True)
    opt = torch.optim.AdamW([W, Bvec], lr=0.05, weight_decay=1e-4)
    bs = 128; n = len(train_rows)
    for _ in range(epochs):
        perm = torch.randperm(n, device=device)
        for s in range(0, n, bs):
            idx = perm[s:s+bs]
            loss = F.cross_entropy(X_tr[idx] @ W.t() + Bvec, y_tr[idx])
            opt.zero_grad(set_to_none=True); loss.backward(); opt.step()

    W_cpu = W.detach().cpu().tolist()
    B_cpu = Bvec.detach().cpu().tolist()
    max_lbl = 32
    scale = max(max(max(abs(v) for v in row) for row in W_cpu), max(abs(v) for v in B_cpu), 1e-6)
    q15 = lambda x: max(-32767, min(32767, int(round((x / scale) * 16384.0))))
    flags = 1 if use_words else 0
    with open(out_path, "wb") as f:
        f.write(struct.pack("<6I", R.MAGIC, R.VERSION, n_buckets, nc, max_lbl, flags))
        for lb in labels:
            raw = lb.encode("utf-8")[: max_lbl - 1]
            f.write(raw + b"\x00" * (max_lbl - len(raw)))
        f.write(struct.pack(f"<{nc}i", *(q15(b) for b in B_cpu)))
        for row in W_cpu:
            f.write(struct.pack(f"<{n_buckets}h", *(q15(v) for v in row)))
        kb = f.tell() / 1024.0

    # Exact quantized validation + margin distribution
    with open(out_path, "rb") as f:
        _, _, nb, nc2, ml, fl = struct.unpack("<6I", f.read(24))
        lbls = [f.read(ml).split(b"\x00", 1)[0].decode("utf-8") for _ in range(nc2)]
        bq = list(struct.unpack(f"<{nc2}i", f.read(nc2 * 4)))
        Wq = [list(struct.unpack(f"<{nb}h", f.read(nb * 2))) for _ in range(nc2)]
    ok = 0; m_ok, m_bad = [], []
    for r in val_rows:
        bk = extract_buckets_v2(r["text"], nb, bool(fl & 1))
        cnt = max(1, len(bk))
        sc = [bq[c] * cnt + sum(Wq[c][k] for k in bk) for c in range(nc2)]
        best = max(range(nc2), key=lambda i: sc[i])
        s2 = sorted(sc, reverse=True)
        mgn = s2[0] - s2[1]
        if lbls[best] == r["intent"]:
            ok += 1; m_ok.append(mgn)
        else:
            m_bad.append(mgn)
    print(f"ROUTER {os.path.basename(out_path)}: nb={n_buckets} words={use_words} kb={kb:.1f} val={ok}/{len(val_rows)} ({ok/len(val_rows):.3f}) mgn_ok={sorted(m_ok)[len(m_ok)//2] if m_ok else 0} mgn_bad={sorted(m_bad)[len(m_bad)//2] if m_bad else 0} dt={time.time()-t0:.1f}s", flush=True)


if __name__ == "__main__":
    data_dir = sys.argv[1] if len(sys.argv) > 1 else r"T:\tmp\e171-aparser-56s"
    out_dir = sys.argv[2] if len(sys.argv) > 2 else r"T:\tmp\e171-h1-out"
    os.makedirs(out_dir, exist_ok=True)
    dev = "cuda" if torch.cuda.is_available() else "cpu"
    tr = [json.loads(l) for l in open(os.path.join(data_dir, "train.jsonl"), encoding="utf-8") if l.strip()]
    va = [json.loads(l) for l in open(os.path.join(data_dir, "val.jsonl"), encoding="utf-8") if l.strip()]
    train_and_export(tr, va, os.path.join(out_dir, "r56s_8k.bin"), 8192, False, 35, dev)
    train_and_export(tr, va, os.path.join(out_dir, "r56s_8k_wb.bin"), 8192, True, 35, dev)
    train_and_export(tr, va, os.path.join(out_dir, "r56s_16k_wb.bin"), 16384, True, 35, dev)
