#!/usr/bin/env python3
"""Train 3-level A-Parser cascade (ByteBPE + router + bitnet5 loop2 vs int8)."""

import json
import math
import os
import random
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "e171-moe-llm"))
sys.path.insert(0, os.path.join(HERE, "..", "e171-cmd-router"))

import torch
import torch.nn.functional as F
import bpe_e171 as B
import train_moe_torch as M
import train_router as R
import slot_extract as SE


def load_jsonl(path: str) -> list[dict]:
    with open(path, encoding="utf-8") as f:
        return [json.loads(line) for line in f if line.strip()]


def parse_action(text: str) -> str | None:
    try:
        return json.loads(text).get("action")
    except Exception:
        return None


def encode_ex(tok: B.ByteBPE, row: dict, max_seq: int = 112):
    p_ids = [B.BOS_ID] + tok.encode(f"U: {row['text']}\nA: ")
    a_ids = tok.encode(row["target"]) + [B.EOS_ID]
    ids = (p_ids + a_ids)[:max_seq]
    tgts = ([-100] * max(0, len(p_ids) - 1) + a_ids)[: len(ids) - 1]
    return ids[:-1], tgts, len(row["target"].encode("utf-8")), p_ids


def eval_moe(model, tok, val_rows, device, max_seq=112):
    model.eval()
    tloss, ttoks, tbytes = 0.0, 0, 0
    with torch.no_grad():
        for r in val_rows:
            inp, tgt, nb, _ = encode_ex(tok, r, max_seq)
            if not any(t != -100 for t in tgt):
                continue
            x = torch.tensor([inp], dtype=torch.long, device=device)
            y = torch.tensor([tgt], dtype=torch.long, device=device)
            logits = model(x)
            nv = int((y != -100).sum().item())
            tloss += float(F.cross_entropy(logits.view(-1, logits.size(-1)), y.view(-1), ignore_index=-100, reduction="sum").item())
            ttoks += nv
            tbytes += nb
        bpb = B.nats_to_bpb(tloss / max(1, ttoks), ttoks, tbytes)
        sub = val_rows[:168]
        exact = exact_slotted = act_ok = 0
        for r in sub:
            _, _, _, p_ids = encode_ex(tok, r, max_seq)
            cur = list(p_ids[: max_seq - 44])
            g = []
            for _ in range(44):
                if len(cur) >= max_seq:
                    break
                nxt = int(model(torch.tensor([cur], dtype=torch.long, device=device))[0, -1].argmax().item())
                if nxt in (B.EOS_ID, B.PAD_ID):
                    break
                g.append(nxt); cur.append(nxt)
            pred = tok.decode(g)
            if pred == r["target"]:
                exact += 1
            act = parse_action(pred)
            if act == r["intent"]:
                act_ok += 1
                merged = SE.merge_slots(act, r["text"], json.loads(pred))
                if json.dumps(merged, ensure_ascii=False, separators=(",", ":")) == r["target"]:
                    exact_slotted += 1
    return bpb, act_ok / len(sub), exact / len(sub), exact_slotted / len(sub)


def train_moe(name, mode, lr, steps, tok, train_rows, val_rows, out_dir, device,
              dim=160, hidden_dim=240, n_layers=3, loop_count=2, n_experts=4, max_seq=112, bs=32):
    torch.manual_seed(42)
    random.seed(42)
    net = M.E171MoeModel(
        vocab_size=tok.vocab_size, dim=dim, hidden_dim=hidden_dim, n_layers=n_layers,
        loop_count=loop_count, n_heads=4, n_kv_heads=2, n_experts=n_experts,
        mode=mode, tied_head=True,
    ).to(device)
    np = sum(p.numel() for p in net.parameters())
    opt = torch.optim.AdamW(net.parameters(), lr=lr, betas=(0.9, 0.95), weight_decay=0.01)
    enc = [encode_ex(tok, r, max_seq) for r in train_rows]
    t0 = time.time()
    warmup = max(1, int(steps * 0.15))
    for step in range(1, steps + 1):
        net.train()
        ratio = min(1.0, step / warmup) if mode in (M.MODE_BITNET, M.MODE_BITNET_T5) else 1.0
        for mod in net.modules():
            if isinstance(mod, M.QuantLinear):
                mod.quant_ratio = ratio
        batch = random.sample(enc, bs)
        mlen = max(len(b[0]) for b in batch)
        xs = torch.full((bs, mlen), B.PAD_ID, dtype=torch.long, device=device)
        ys = torch.full((bs, mlen), -100, dtype=torch.long, device=device)
        for i, (inp, tgt, _, _) in enumerate(batch):
            xs[i, : len(inp)] = torch.tensor(inp, dtype=torch.long, device=device)
            ys[i, : len(tgt)] = torch.tensor(tgt, dtype=torch.long, device=device)
        cur_lr = lr * (0.1 + 0.9 * 0.5 * (1.0 + math.cos(math.pi * step / steps)))
        for pg in opt.param_groups:
            pg["lr"] = cur_lr
        opt.zero_grad(set_to_none=True)
        loss = F.cross_entropy(net(xs).view(-1, tok.vocab_size), ys.view(-1), ignore_index=-100)
        loss.backward()
        torch.nn.utils.clip_grad_norm_(net.parameters(), 1.0)
        opt.step()
        if step % max(1, steps // 4) == 0 or step == steps:
            print(f"  [{name}] step {step}/{steps} loss={loss.item():.4f} qratio={ratio:.2f} dt={time.time()-t0:.1f}s", flush=True)
    dt = time.time() - t0
    bpb, act_acc, exact, exact_sl = eval_moe(net, tok, val_rows, device, max_seq)
    bp = os.path.join(out_dir, f"model_{name}.bin")
    M.export_emoe(net, bp, max_seq_len=max_seq)
    kb = os.path.getsize(bp) / 1024.0
    print(f"RESULT {name}: params={np} size_kb={kb:.1f} val_bpb={bpb:.4f} act_acc={act_acc:.3f} exact_json={exact:.3f} exact_slotted={exact_sl:.3f} train_s={dt:.1f}", flush=True)
    return (name, f"m={mode},d={dim},l={n_layers}x{loop_count}", np, f"{kb:.1f}", f"{bpb:.4f}", f"{act_acc:.3f}", f"{exact:.3f}", f"{exact_sl:.3f}", f"{dt:.1f}")


def main():
    out_dir = sys.argv[1] if len(sys.argv) > 1 else r"T:\tmp\e171-aparser-56"
    steps = int(sys.argv[2]) if len(sys.argv) > 2 else 500
    only_b5 = "--only-bitnet5" in sys.argv
    device = "cuda" if torch.cuda.is_available() else "cpu"
    print(f"DEVICE={device}", flush=True)
    train_rows = load_jsonl(os.path.join(out_dir, "train.jsonl"))
    val_rows = load_jsonl(os.path.join(out_dir, "val.jsonl"))

    t0 = time.time()
    seen = list(dict.fromkeys(l.strip() for l in open(os.path.join(out_dir, "bpe_corpus.txt"), encoding="utf-8") if l.strip()))
    tok = B.ByteBPE()
    tok.train(seen[:1000], vocab_size=640)
    tok.save(os.path.join(out_dir, "tok.bin"))
    print(f"ETOK_OK vocab={tok.vocab_size} merges={len(tok.merges)} unique_used={min(len(seen),1000)} dt={time.time()-t0:.1f}s", flush=True)

    # Level 1: 56-class A-Parser router + slot-fill check on val
    t0 = time.time()
    labels, W, Bvec = R.train_softmax([(r["intent"], r["text"]) for r in train_rows], epochs=25, lr=0.45)
    rp = os.path.join(out_dir, "router.bin")
    R.export_bin(rp, labels, W, Bvec)
    ok = ok_sl = 0
    margins_ok, margins_bad = [], []
    for r in val_rows:
        pred, sc = R.py_predict(rp, r["text"])
        s2 = sorted(sc, reverse=True)
        mgn = s2[0] - s2[1]
        if pred == r["intent"]:
            ok += 1; margins_ok.append(mgn)
            merged = SE.merge_slots(pred, r["text"])
            if json.dumps(merged, ensure_ascii=False, separators=(",", ":")) == r["target"]:
                ok_sl += 1
        else:
            margins_bad.append(mgn)
    r_kb = os.path.getsize(rp) / 1024.0
    print(f"RESULT router: classes={len(labels)} size_kb={r_kb:.1f} act_acc={ok/len(val_rows):.3f} exact_slotted={ok_sl/len(val_rows):.3f} mgn_ok_med={sorted(margins_ok)[len(margins_ok)//2] if margins_ok else 0} mgn_bad_med={sorted(margins_bad)[len(margins_bad)//2] if margins_bad else 0} dt={time.time()-t0:.1f}s", flush=True)

    tsv = [("router", f"char_ngram_q15_{len(labels)}c", len(labels) * R.N_BUCKETS, f"{r_kb:.1f}", "-", f"{ok/len(val_rows):.3f}", "-", f"{ok_sl/len(val_rows):.3f}", f"{time.time()-t0:.1f}")]
    tsv.append(train_moe("bitnet5_loop2", M.MODE_BITNET_T5, 3.0e-3, steps, tok, train_rows, val_rows, out_dir, device))
    if not only_b5:
        tsv.append(train_moe("int8_loop2", M.MODE_INT8, 2.0e-3, steps, tok, train_rows, val_rows, out_dir, device))

    with open(os.path.join(out_dir, "results_cascade.tsv"), "w", encoding="utf-8") as f:
        f.write("exp\tcfg\tparams\tsize_kb\tval_bpb\tact_acc\texact_json\texact_slotted\ttrain_s\n")
        for row in tsv:
            f.write("\t".join(map(str, row)) + "\n")
    print("CASCADE_TRAIN_DONE", flush=True)


if __name__ == "__main__":
    main()
