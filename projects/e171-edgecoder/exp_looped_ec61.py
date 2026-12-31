#!/usr/bin/env python3
"""Controlled experiment: recursive/looped weight sharing on EdgeCoder-61M INT4.

Reuses DebEnc/data pipeline from distill_multilingual_qat.py (DRY).
Compares 3L (1x), 3x2 block-repeat, 3x2 stack-repeat, and 2x3 stack-repeat
against the 6L INT4 baseline (acc56=0.888, unseen_r@1=0.625, 5.69 MiB).
"""

import json
import os
import random
import sys
import time
from collections import Counter

import torch
import torch.nn as nn
import torch.nn.functional as F

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import sf_tok as ST
import export_edgecoder as EE
import distill_multilingual_qat as DM


def forward_looped(enc: DM.DebEnc, ids: torch.Tensor, mask: torch.Tensor,
                   loop_count: int = 1, loop_style: str = "block") -> torch.Tensor:
    B, T = ids.shape
    x = enc.emb_ln(enc.embed_proj(enc.word_emb(ids)))
    span = 2 * T - 1
    rbase = enc.pb - (T - 1)
    ridx = torch.arange(rbase, rbase + span, device=ids.device).clamp(0, enc.rel_rows - 1)
    rel = enc.enc_ln(enc.rel_emb(ridx))
    pos = torch.arange(T, device=ids.device)
    diff = pos[:, None] - pos[None, :]
    c2p = (diff + (T - 1)).clamp(0, span - 1)
    p2c = (-diff + (T - 1)).clamp(0, span - 1).transpose(0, 1)
    if loop_style == "stack":
        for _ in range(loop_count):
            for ly in enc.layers:
                x = ly(x, rel, mask, c2p, p2c)
    else:
        for ly in enc.layers:
            for _ in range(loop_count):
                x = ly(x, rel, mask, c2p, p2c)
    m = mask.unsqueeze(-1).float()
    return (x * m).sum(dim=1) / m.sum(dim=1).clamp(min=1.0)


def enc_all_looped(mod: DM.DebEnc, seqs, dev: str, bs: int = 16,
                   loop_count: int = 1, loop_style: str = "block") -> torch.Tensor:
    outs = []
    with torch.no_grad():
        for i in range(0, len(seqs), bs):
            ids, msk = DM.pad_batch(seqs[i : i + bs], dev)
            outs.append(forward_looped(mod, ids, msk, loop_count, loop_style).cpu())
    return torch.cat(outs, dim=0)


def build_dataset(ec61_dir: str, data_dir: str, cfg: dict):
    tok = ST.UnigramTok(os.path.join(ec61_dir, "tokenizer.json"))
    tr_rows = [json.loads(l) for l in open(os.path.join(data_dir, "train.jsonl"), encoding="utf-8") if l.strip()]
    va_rows = [json.loads(l) for l in open(os.path.join(data_dir, "val.jsonl"), encoding="utf-8") if l.strip()]
    rng = random.Random(2026)
    tr_dedup = {}
    for r in tr_rows:
        tr_dedup.setdefault(r["text"], r["intent"])
    all_lbls = sorted(set(tr_dedup.values()))
    l2i = {lb: idx for idx, lb in enumerate(all_lbls)}
    tr_items = list(tr_dedup.items())
    rng.shuffle(tr_items)
    tr_items = tr_items[:2000]
    tr_texts = [t for t, _ in tr_items]
    tr_y = torch.tensor([l2i[lb] for _, lb in tr_items], dtype=torch.long)
    va_sub = va_rows[:224]
    va_texts = [r["text"] for r in va_sub]
    va_y = torch.tensor([l2i[r["intent"]] for r in va_sub], dtype=torch.long)

    all_u = [x for trip in DM.UNSEEN_PAIRS for x in trip]
    enc_tr = [tok.encode(t, 28) for t in tr_texts]
    enc_va = [tok.encode(t, 28) for t in va_texts]
    enc_u = [tok.encode(t, 28) for t in all_u]
    cnt = Counter()
    for seq in enc_tr + enc_va + enc_u:
        cnt.update(seq)
    keep_ids = [tok.pad_id, tok.cls_id, tok.sep_id, tok.unk_id]
    for tid, _ in cnt.most_common(4096):
        if tid not in keep_ids and len(keep_ids) < 4096:
            keep_ids.append(tid)
    orig2c = {oid: i for i, oid in enumerate(keep_ids)}
    unk_c = orig2c[tok.unk_id]
    remap = lambda s: [orig2c.get(x, unk_c) for x in s]
    return (keep_ids, all_lbls, tr_y, va_y, enc_tr, enc_va, enc_u,
            [remap(s) for s in enc_tr], [remap(s) for s in enc_va], [remap(s) for s in enc_u])


def run_exp(tag, layer_pick, loop_count, loop_style, lr, epochs, bs, dev, cfg, tensors, ds, t_embs, out_dir):
    keep_ids, all_lbls, tr_y, va_y, _, _, _, ctr, cva, cu = ds
    t_tr, t_va = t_embs
    h, nh, inter, edim, pb = (int(cfg["hidden_size"]), int(cfg["num_attention_heads"]),
                              int(cfg["intermediate_size"]), int(cfg["embedding_size"]), int(cfg["position_buckets"]))
    rel_rows = int(tensors["encoder.rel_embeddings.weight"].shape[0])
    rng = random.Random(2026)
    torch.manual_seed(2026)
    if dev == "cuda":
        torch.cuda.manual_seed_all(2026)
    st = DM.DebEnc(len(keep_ids), edim, h, nh, inter, len(layer_pick), pb, rel_rows, False).to(dev)
    DM.load_into_enc(st, tensors, layer_pick, keep_ids)
    cls_head = nn.Linear(h, len(all_lbls)).to(dev)
    opt = torch.optim.AdamW(list(st.parameters()) + list(cls_head.parameters()), lr=lr, weight_decay=0.01)
    t0 = time.time()
    for _ in range(epochs):
        st.train()
        perm = list(range(len(ctr)))
        rng.shuffle(perm)
        for i in range(0, len(perm), bs):
            idx = perm[i : i + bs]
            ids, msk = DM.pad_batch([ctr[j] for j in idx], dev)
            tgt = t_tr[idx].to(dev)
            yb = tr_y[idx].to(dev)
            pred = forward_looped(st, ids, msk, loop_count, loop_style)
            loss_kd = (1.0 - F.cosine_similarity(pred, tgt, dim=-1)).mean()
            loss_ce = F.cross_entropy(cls_head(F.normalize(pred, dim=-1) * 10.0), yb)
            loss_var = F.relu(0.1 - pred.std(dim=0)).mean()
            loss = loss_ce + 0.5 * loss_kd + 1.0 * loss_var
            opt.zero_grad(set_to_none=True)
            loss.backward()
            torch.nn.utils.clip_grad_norm_(st.parameters(), 1.0)
            opt.step()
    st.eval()
    sv = enc_all_looped(st, cva, dev, bs, loop_count, loop_style)
    su = enc_all_looped(st, cu, dev, bs, loop_count, loop_style)
    svn = F.normalize(sv, dim=-1)
    pair_cos = float(((svn @ svn.t()).sum() - len(svn)) / (len(svn) * (len(svn) - 1)))
    cos_va = float(F.cosine_similarity(sv, t_va, dim=-1).mean().item())
    r1 = (DM.eval_retrieval(su[1::3], su[0::3]) + DM.eval_retrieval(su[0::3], su[2::3])) * 0.5
    with torch.no_grad():
        acc56 = float((cls_head(svn.to(dev)).argmax(dim=-1).cpu() == va_y).float().mean().item())
    s_cfg = dict(cfg, num_hidden_layers=len(layer_pick), vocab_size=len(keep_ids))
    info = EE.export_model(DM.to_tensors_dict(st), s_cfg, out_dir, tag, EE.MODE_INT4, max_seq_len=64)
    # Also report simulated INT4 cosine on val via dequantizing exported weights
    dt = time.time() - t0
    cfg_s = f"{len(layer_pick)}x{loop_count}({loop_style[:3]})"
    row = (tag, cfg_s, f"{info['bin_bytes']/1024/1024:.2f}", f"{info['emb_bytes']/1024:.1f}",
           f"{cos_va:.4f}", f"{pair_cos:.3f}", f"{acc56:.3f}", f"{r1:.3f}", f"{dt:.1f}")
    print(f"RESULT {tag}: cfg={cfg_s} bin={row[2]} MiB emb={row[3]} KiB cos_t={row[4]} pair_cos={row[5]} acc56={row[6]} unseen_r@1={row[7]} dt={row[8]}s", flush=True)
    del st, cls_head
    if dev == "cuda":
        torch.cuda.empty_cache()
    return row


def main():
    ec61_dir = sys.argv[1] if len(sys.argv) > 1 else r"T:\tmp\e171-edgecoder\ec61"
    data_dir = sys.argv[2] if len(sys.argv) > 2 else r"T:\tmp\e171-aparser-56q"
    out_dir = sys.argv[3] if len(sys.argv) > 3 else r"T:\tmp\e171-edgecoder\ec61_loop_out"
    epochs = int(sys.argv[4]) if len(sys.argv) > 4 else 8
    os.makedirs(out_dir, exist_ok=True)
    dev = "cuda" if torch.cuda.is_available() else "cpu"
    bs = 16
    if dev == "cuda":
        free_b, _ = torch.cuda.mem_get_info()
        print(f"CUDA free={free_b/1024/1024:.0f} MiB", flush=True)
        if free_b < 1400 * 1024 * 1024:
            bs = 8
    cfg = json.load(open(os.path.join(ec61_dir, "config.json"), encoding="utf-8"))
    raw = ST.load_safetensors(os.path.join(ec61_dir, "model.safetensors"))
    tensors = raw if "encoder.rel_embeddings.weight" in raw else {
        k[len("deberta."):]: v for k, v in raw.items() if k.startswith("deberta.")
    }
    del raw
    ds = build_dataset(ec61_dir, data_dir, cfg)
    keep_ids, _, _, _, enc_tr, enc_va, enc_u, _, _, _ = ds
    print(f"DATASET vocab={len(keep_ids)} tr={len(enc_tr)} va={len(enc_va)} dev={dev} bs={bs}", flush=True)

    cache_p = os.path.join(out_dir, "teacher_embs.pt")
    if os.path.exists(cache_p):
        obj = torch.load(cache_p, map_location="cpu", weights_only=True)
        t_tr, t_va, t_acc = obj["t_tr"], obj["t_va"], obj["t_acc"]
        print(f"TEACHER_CACHED unseen_r@1={t_acc:.3f}", flush=True)
    else:
        t_dev = "cpu"
        if dev == "cuda":
            free_b, _ = torch.cuda.mem_get_info()
            if free_b >= 1100 * 1024 * 1024:
                t_dev = "cuda"
        h, nh, inter, edim, pb = (int(cfg["hidden_size"]), int(cfg["num_attention_heads"]),
                                  int(cfg["intermediate_size"]), int(cfg["embedding_size"]), int(cfg["position_buckets"]))
        rel_rows = int(tensors["encoder.rel_embeddings.weight"].shape[0])
        teacher = DM.DebEnc(int(cfg["vocab_size"]), edim, h, nh, inter,
                            int(cfg["num_hidden_layers"]), pb, rel_rows, False).to(t_dev)
        DM.load_into_enc(teacher, tensors, list(range(int(cfg["num_hidden_layers"]))), None)
        teacher.eval()
        t_bs = 8 if t_dev == "cuda" else 16
        t_tr = enc_all_looped(teacher, enc_tr, t_dev, t_bs)
        t_va = enc_all_looped(teacher, enc_va, t_dev, t_bs)
        t_u = enc_all_looped(teacher, enc_u, t_dev, t_bs)
        t_acc = (DM.eval_retrieval(t_u[1::3], t_u[0::3]) + DM.eval_retrieval(t_u[0::3], t_u[2::3])) * 0.5
        torch.save({"t_tr": t_tr, "t_va": t_va, "t_acc": t_acc}, cache_p)
        print(f"TEACHER_16L ({t_dev}) unseen_r@1={t_acc:.3f}", flush=True)
        del teacher
        if dev == "cuda":
            torch.cuda.empty_cache()

    specs = [
        ("ec61_3l_i4",     [0, 7, 15], 1, "block", 4e-4),
        ("ec61_3x2blk_i4", [0, 7, 15], 2, "block", 4e-4),
        ("ec61_3x2stk_i4", [0, 7, 15], 2, "stack", 4e-4),
        ("ec61_2x3stk_i4", [0, 15],    3, "stack", 4e-4),
    ]
    rows = []
    for tag, lp, lc, ls, lr in specs:
        rows.append(run_exp(tag, lp, lc, ls, lr, epochs, bs, dev, cfg, tensors, ds, (t_tr, t_va), out_dir))
    tsv_p = os.path.join(out_dir, "results_loop.tsv")
    with open(tsv_p, "w", encoding="utf-8") as f:
        f.write("exp\tcfg\tbin_mib\temb_kib\tcos_vs_teacher\tpair_cos\tacc56\tunseen_r1\ttrain_s\n")
        for r in rows:
            f.write("\t".join(r) + "\n")
    print(f"LOOP_EXP_DONE -> {tsv_p}", flush=True)


if __name__ == "__main__":
    main()
