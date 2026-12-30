#!/usr/bin/env python3
"""GPU-accelerated trainer for 56-method A-Parser cascade (router_56 + bitnet5_loop2).

Uses PyTorch CUDA for BOTH the char n-gram linear router (exact ERTR v1 export,
~5s vs 288s pure Python) AND the bitnet5 base-3 loop2 MoE generator.
"""

import json
import math
import os
import random
import struct
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "e171-moe-llm"))
sys.path.insert(0, os.path.join(HERE, "..", "e171-cmd-router"))

import torch
import torch.nn.functional as F
import bpe_e171 as B
import train_moe_torch as M
import train_router as R
import slot_extract as SE


def train_router_gpu(train_rows, val_rows, out_path, n_buckets=8192, epochs=25, lr=1.5, device="cuda"):
    labels = sorted({r["intent"] for r in train_rows})
    l2i = {l: i for i, l in enumerate(labels)}
    nc = len(labels)
    t0 = time.time()
    # Precompute dense hashed bag-of-ngrams frequency vectors
    X_tr = torch.zeros((len(train_rows), n_buckets), dtype=torch.float32)
    y_tr = torch.zeros(len(train_rows), dtype=torch.long)
    for i, r in enumerate(train_rows):
        b = R.extract_buckets(r["text"], n_buckets)
        y_tr[i] = l2i[r["intent"]]
        if b:
            inv = 1.0 / len(b)
            for k in b:
                X_tr[i, k] += inv
    X_tr, y_tr = X_tr.to(device), y_tr.to(device)

    W = torch.zeros((nc, n_buckets), device=device, requires_grad=True)
    Bvec = torch.zeros(nc, device=device, requires_grad=True)
    opt = torch.optim.AdamW([W, Bvec], lr=0.05, weight_decay=1e-4)
    bs = 128
    n = len(train_rows)
    for ep in range(epochs):
        perm = torch.randperm(n, device=device)
        for s in range(0, n, bs):
            idx = perm[s : s + bs]
            logits = X_tr[idx] @ W.t() + Bvec
            loss = F.cross_entropy(logits, y_tr[idx])
            opt.zero_grad(set_to_none=True)
            loss.backward()
            opt.step()

    # Export exact ERTR v1 format (compatible with e171_router.c untouched!)
    W_cpu = W.detach().cpu().tolist()
    B_cpu = Bvec.detach().cpu().tolist()
    max_lbl = 32
    max_w = max(max(abs(v) for v in row) for row in W_cpu)
    max_b = max(abs(v) for v in B_cpu)
    scale = max(max_w, max_b, 1e-6)
    q15 = lambda x: max(-32767, min(32767, int(round((x / scale) * 16384.0))))
    with open(out_path, "wb") as f:
        f.write(struct.pack("<6I", R.MAGIC, R.VERSION, n_buckets, nc, max_lbl, 0))
        for lb in labels:
            raw = lb.encode("utf-8")[: max_lbl - 1]
            f.write(raw + b"\x00" * (max_lbl - len(raw)))
        f.write(struct.pack(f"<{nc}i", *(q15(b) for b in B_cpu)))
        for row in W_cpu:
            f.write(struct.pack(f"<{n_buckets}h", *(q15(v) for v in row)))
        kb = f.tell() / 1024.0

    # Exact quantized evaluation using exported .bin
    ok = ok_sl = 0
    m_ok, m_bad = [], []
    with open(out_path, "rb") as f:
        _, _, nb, nc2, ml, _ = struct.unpack("<6I", f.read(24))
        lbls = [f.read(ml).split(b"\x00", 1)[0].decode("utf-8") for _ in range(nc2)]
        bias_q = list(struct.unpack(f"<{nc2}i", f.read(nc2 * 4)))
        W_q = [list(struct.unpack(f"<{nb}h", f.read(nb * 2))) for _ in range(nc2)]
    for r in val_rows:
        bk = R.extract_buckets(r["text"], nb)
        cnt = max(1, len(bk))
        sc = [bias_q[c] * cnt + sum(W_q[c][k] for k in bk) for c in range(nc2)]
        best = max(range(nc2), key=lambda i: sc[i])
        s2 = sorted(sc, reverse=True)
        mgn = s2[0] - s2[1]
        if lbls[best] == r["intent"]:
            ok += 1; m_ok.append(mgn)
            if json.dumps(SE.merge_slots(lbls[best], r["text"]), ensure_ascii=False, separators=(",", ":")) == r["target"]:
                ok_sl += 1
        else:
            m_bad.append(mgn)
    dt = time.time() - t0
    print(f"RESULT router_{nc}c: buckets={n_buckets} size_kb={kb:.1f} act_acc={ok/len(val_rows):.3f} exact_slotted={ok_sl/len(val_rows):.3f} mgn_ok_med={sorted(m_ok)[len(m_ok)//2] if m_ok else 0} mgn_bad_med={sorted(m_bad)[len(m_bad)//2] if m_bad else 0} dt={dt:.1f}s", flush=True)
    return ok / len(val_rows), ok_sl / len(val_rows), kb, dt


def main():
    out_dir = sys.argv[1] if len(sys.argv) > 1 else r"T:\tmp\e171-aparser-56"
    steps = int(sys.argv[2]) if len(sys.argv) > 2 else 600
    n_buckets = int(sys.argv[3]) if len(sys.argv) > 3 else 8192
    device = "cuda" if torch.cuda.is_available() else "cpu"
    print(f"DEVICE={device} out={out_dir} steps={steps} buckets={n_buckets}", flush=True)
    tr = [json.loads(l) for l in open(os.path.join(out_dir, "train.jsonl"), encoding="utf-8") if l.strip()]
    va = [json.loads(l) for l in open(os.path.join(out_dir, "val.jsonl"), encoding="utf-8") if l.strip()]
    # Save router_56.bin (8192 buckets -> 896 KiB)
    r_acc, r_sl, r_kb, r_dt = train_router_gpu(tr, va, os.path.join(out_dir, "router_56.bin"),
                                               n_buckets=n_buckets, epochs=30, device=device)
    # Train ByteBPE + bitnet5_loop2 (reuse train_cascade helpers!)
    import train_cascade as TC
    seen = list(dict.fromkeys(l.strip() for l in open(os.path.join(out_dir, "bpe_corpus.txt"), encoding="utf-8") if l.strip()))
    tok = B.ByteBPE()
    tok.train(seen[:1200], vocab_size=640)
    tok.save(os.path.join(out_dir, "tok_56.bin"))
    print(f"ETOK_OK vocab={tok.vocab_size} merges={len(tok.merges)}", flush=True)
    row = TC.train_moe("bitnet5_loop2_56", M.MODE_BITNET_T5, 3.0e-3, steps, tok, tr, va, out_dir, device)
    with open(os.path.join(out_dir, "results_56.tsv"), "w", encoding="utf-8") as f:
        f.write("exp\tcfg\tparams\tsize_kb\tval_bpb\tact_acc\texact_json\texact_slotted\ttrain_s\n")
        f.write(f"router_56\tb={n_buckets}\t{56*n_buckets}\t{r_kb:.1f}\t-\t{r_acc:.3f}\t-\t{r_sl:.3f}\t{r_dt:.1f}\n")
        f.write("\t".join(map(str, row)) + "\n")
    print("TRAIN_56_DONE", flush=True)


if __name__ == "__main__":
    main()
