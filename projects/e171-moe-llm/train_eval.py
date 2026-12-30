#!/usr/bin/env python3
"""autoresearch-style fixed-budget trainer & comparator for E171 models.

Trains & compares on the EXACT same RU/EN split and ByteBPE tokenizer:
  1. e171-cmd-router (char n-gram Q15 linear classifier)
  2. e171-moe-llm INT8 (Sparse MoE + GQA)
  3. e171-moe-llm BITNET_T5 (5 trits/byte base-3 + AbsMedian QAT)
Logs metrics (val_bpb, cmd_acc, exact_json, size_kb, train_s) to results.tsv.
"""

import json
import os
import random
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "e171-cmd-router"))

import torch
import torch.nn.functional as F
import bpe_e171 as B
import train_moe_torch as M
import train_router as R


def load_jsonl(path: str) -> list[dict]:
    with open(path, encoding="utf-8") as f:
        return [json.loads(line) for line in f if line.strip()]


def parse_cmd(text: str) -> str | None:
    try:
        obj = json.loads(text)
        return obj.get("cmd")
    except Exception:
        return None


def encode_example(tok: B.ByteBPE, row: dict, max_seq: int = 80):
    prompt = f"U: {row['text']}\nA: "
    ans = row["target"]
    p_ids = [B.BOS_ID] + tok.encode(prompt)
    a_ids = tok.encode(ans) + [B.EOS_ID]
    ids = (p_ids + a_ids)[:max_seq]
    # Predict target only on answer tokens (SFT masking)
    targets = [-100] * max(0, len(p_ids) - 1) + a_ids
    targets = targets[: len(ids) - 1]
    inp = ids[:-1]
    n_bytes = len(ans.encode("utf-8"))
    return inp, targets, n_bytes, p_ids


def eval_moe(model: M.E171MoeModel, tok: B.ByteBPE, val_rows: list[dict], device: str, max_seq: int = 80):
    model.eval()
    total_loss = 0.0
    total_toks = 0
    total_bytes = 0
    with torch.no_grad():
        for r in val_rows:
            inp, tgt, nb, _ = encode_example(tok, r, max_seq)
            if not any(t != -100 for t in tgt):
                continue
            x = torch.tensor([inp], dtype=torch.long, device=device)
            y = torch.tensor([tgt], dtype=torch.long, device=device)
            logits = model(x)
            n_valid = int((y != -100).sum().item())
            loss = F.cross_entropy(logits.view(-1, logits.size(-1)), y.view(-1), ignore_index=-100, reduction="sum")
            total_loss += float(loss.item())
            total_toks += n_valid
            total_bytes += nb
        bpb = B.nats_to_bpb(total_loss / max(1, total_toks), total_toks, total_bytes)

        # Greedy generation accuracy on first 80 held-out val samples
        sub = val_rows[:80]
        exact = 0
        cmd_ok = 0
        for r in sub:
            _, _, _, p_ids = encode_example(tok, r, max_seq)
            cur = list(p_ids[: max_seq - 24])
            gen_ids = []
            for _ in range(28):
                if len(cur) >= max_seq:
                    break
                x = torch.tensor([cur], dtype=torch.long, device=device)
                nxt = int(model(x)[0, -1].argmax().item())
                if nxt in (B.EOS_ID, B.PAD_ID):
                    break
                gen_ids.append(nxt)
                cur.append(nxt)
            pred = tok.decode(gen_ids)
            if pred == r["target"]:
                exact += 1
            if parse_cmd(pred) == parse_cmd(r["target"]):
                cmd_ok += 1
    return bpb, cmd_ok / len(sub), exact / len(sub)


def train_moe_run(name: str, mode: int, lr: float, steps: int, tok: B.ByteBPE,
                  train_rows: list[dict], val_rows: list[dict], out_dir: str,
                  device: str = "cpu", max_seq: int = 80, batch_size: int = 32,
                  dim: int = 128, hidden_dim: int = 192, n_layers: int = 3,
                  loop_count: int = 1, n_experts: int = 4, scale_mode: str = "median",
                  seed: int = 42):
    torch.manual_seed(seed)
    random.seed(seed)
    net = M.E171MoeModel(
        vocab_size=tok.vocab_size, dim=dim, hidden_dim=hidden_dim, n_layers=n_layers,
        loop_count=loop_count, n_heads=4, n_kv_heads=2, n_experts=n_experts,
        mode=mode, tied_head=True,
    ).to(device)
    for mod in net.modules():
        if isinstance(mod, M.QuantLinear) and mod.mode in (M.MODE_BITNET, M.MODE_BITNET_T5):
            mod.scale_mode = scale_mode
    n_params = sum(p.numel() for p in net.parameters())
    opt = torch.optim.AdamW(net.parameters(), lr=lr, betas=(0.9, 0.95), weight_decay=0.01)

    encoded = [encode_example(tok, r, max_seq) for r in train_rows]
    t0 = time.time()
    warmup = max(1, int(steps * 0.15))
    for step in range(1, steps + 1):
        net.train()
        ratio = min(1.0, step / warmup) if mode in (M.MODE_BITNET, M.MODE_BITNET_T5) else 1.0
        for mod in net.modules():
            if isinstance(mod, M.QuantLinear):
                mod.quant_ratio = ratio
        batch = random.sample(encoded, batch_size)
        mlen = max(len(b[0]) for b in batch)
        xs = torch.full((batch_size, mlen), B.PAD_ID, dtype=torch.long, device=device)
        ys = torch.full((batch_size, mlen), -100, dtype=torch.long, device=device)
        for i, (inp, tgt, _, _) in enumerate(batch):
            xs[i, : len(inp)] = torch.tensor(inp, dtype=torch.long, device=device)
            ys[i, : len(tgt)] = torch.tensor(tgt, dtype=torch.long, device=device)
        import math
        cur_lr = lr * (0.1 + 0.9 * 0.5 * (1.0 + math.cos(math.pi * step / steps)))
        for pg in opt.param_groups:
            pg["lr"] = cur_lr
        opt.zero_grad(set_to_none=True)
        logits = net(xs)
        loss = F.cross_entropy(logits.view(-1, logits.size(-1)), ys.view(-1), ignore_index=-100)
        loss.backward()
        torch.nn.utils.clip_grad_norm_(net.parameters(), 1.0)
        opt.step()
        if step % max(1, steps // 4) == 0 or step == steps:
            print(f"  [{name}] step {step}/{steps} loss={loss.item():.4f} qratio={ratio:.2f} dt={time.time()-t0:.1f}s", flush=True)

    train_s = time.time() - t0
    bpb, cmd_acc, exact_acc = eval_moe(net, tok, val_rows, device, max_seq)
    bin_path = os.path.join(out_dir, f"model_{name}.bin")
    M.export_emoe(net, bin_path, max_seq_len=max_seq)
    size_kb = os.path.getsize(bin_path) / 1024.0
    print(f"RESULT {name}: params={n_params} size_kb={size_kb:.1f} val_bpb={bpb:.4f} cmd_acc={cmd_acc:.3f} exact_json={exact_acc:.3f} train_s={train_s:.1f}", flush=True)
    return (name, f"m={mode},d={dim},l={n_layers}x{loop_count},e={n_experts},{scale_mode}",
            n_params, f"{size_kb:.1f}", f"{bpb:.4f}", f"{cmd_acc:.3f}", f"{exact_acc:.3f}", f"{train_s:.1f}")


def main():
    out_dir = sys.argv[1] if len(sys.argv) > 1 else r"T:\tmp\e171-e2e"
    steps = int(sys.argv[2]) if len(sys.argv) > 2 else 350
    device = "cuda" if torch.cuda.is_available() else "cpu"
    print(f"DEVICE={device}" + (f" ({torch.cuda.get_device_name(0)})" if device == "cuda" else ""), flush=True)
    train_rows = load_jsonl(os.path.join(out_dir, "train.jsonl"))
    val_rows = load_jsonl(os.path.join(out_dir, "val.jsonl"))
    tok = B.ByteBPE.load(os.path.join(out_dir, "tok.bin"))

    # 1. Baseline: e171-cmd-router on exact same split
    t0 = time.time()
    r_train = [(r["intent"], r["text"]) for r in train_rows]
    labels, W, Bvec = R.train_softmax(r_train, epochs=40, lr=0.4)
    r_path = os.path.join(out_dir, "router.bin")
    R.export_bin(r_path, labels, W, Bvec)
    r_ok = sum(1 for r in val_rows if R.py_predict(r_path, r["text"])[0] == r["intent"])
    r_acc = r_ok / len(val_rows)
    r_kb = os.path.getsize(r_path) / 1024.0
    r_dt = time.time() - t0
    print(f"RESULT router: size_kb={r_kb:.1f} intent_acc={r_acc:.3f} train_s={r_dt:.1f}", flush=True)

    # 2. Focused autoresearch sweep (same split, same seed, fixed budget)
    configs = [
        ("int8_d128",          M.MODE_INT8,      2.0e-3, dict(dim=128, hidden_dim=192, n_layers=3, loop_count=1, n_experts=4, scale_mode="mean")),
        ("bitnet5_d128_mean",  M.MODE_BITNET_T5, 3.5e-3, dict(dim=128, hidden_dim=192, n_layers=3, loop_count=1, n_experts=4, scale_mode="mean")),
        ("bitnet5_d128_med",   M.MODE_BITNET_T5, 3.5e-3, dict(dim=128, hidden_dim=192, n_layers=3, loop_count=1, n_experts=4, scale_mode="median")),
        ("bitnet5_d128_loop2", M.MODE_BITNET_T5, 3.0e-3, dict(dim=128, hidden_dim=192, n_layers=3, loop_count=2, n_experts=4, scale_mode="median")),
        ("bitnet5_d192_med",   M.MODE_BITNET_T5, 3.0e-3, dict(dim=192, hidden_dim=288, n_layers=3, loop_count=1, n_experts=4, scale_mode="median")),
        ("bitnet5_d128_6e",    M.MODE_BITNET_T5, 3.5e-3, dict(dim=128, hidden_dim=192, n_layers=3, loop_count=1, n_experts=6, scale_mode="median")),
    ]
    rows_tsv = [("router", "char_ngram_q15", len(labels) * R.N_BUCKETS, f"{r_kb:.1f}", "-", f"{r_acc:.3f}", "-", f"{r_dt:.1f}")]
    for name, mode, lr, kw in configs:
        rows_tsv.append(train_moe_run(name, mode, lr, steps, tok, train_rows, val_rows, out_dir, device=device, **kw))

    tsv_path = os.path.join(out_dir, "results_gpu.tsv")
    with open(tsv_path, "w", encoding="utf-8") as f:
        f.write("exp\tcfg\tparams\tsize_kb\tval_bpb\tcmd_acc\texact_json\ttrain_s\n")
        for row in rows_tsv:
            f.write("\t".join(map(str, row)) + "\n")
    print(f"TSV_SAVED -> {tsv_path}", flush=True)


if __name__ == "__main__":
    main()
