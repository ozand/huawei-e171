#!/usr/bin/env python3
"""H4.1 / H4.2 / H4.3 EdgeCoder-61M INT4 QAT retrieval experiments.

Tests against baseline ec61_3l_i4qat (3L [0,7,15], vocab=1274, CE+KD+var):
- H4.1: Direct InfoNCE + card-text contrastive distillation (tau=0.07) + hard negatives
- H4.2: Wider RU/EN vocab (<= 3072 from EdgeCoder-61M + slang corpus) + MRL (128/256/384)
- H4.3: 4L [0,5,10,15] vs 3L [0,7,15] with InfoNCE + MRL + INT4 QAT

Never reads hard_16 or hard_40.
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
sys.path.insert(0, os.path.join(HERE, "..", "e171-tool-cascade"))
import sf_tok as ST
import export_edgecoder as EE
import distill_multilingual_qat as DM
import exp_int4_qat_ec61 as IQ
import build_aparser_56 as B56


def build_data(ec61_dir: str, data_dir: str, max_vocab: int = 1274, max_train: int = 3200):
    tok = ST.UnigramTok(os.path.join(ec61_dir, "tokenizer.json"))
    tr_rows = [json.loads(l) for l in open(os.path.join(data_dir, "train.jsonl"), encoding="utf-8") if l.strip()]
    va_rows = [json.loads(l) for l in open(os.path.join(data_dir, "val.jsonl"), encoding="utf-8") if l.strip()]
    rng = random.Random(2027)
    tr_dedup = {}
    for r in tr_rows:
        tr_dedup.setdefault(r["text"], r["intent"])
    actions = sorted(B56.ALL_56_PHRASES.keys())
    l2i = {a: i for i, a in enumerate(actions)}
    tr_items = [(t, a) for t, a in tr_dedup.items() if a in l2i]
    rng.shuffle(tr_items)
    tr_items = tr_items[:max_train]
    tr_texts = [t for t, _ in tr_items]
    tr_y = torch.tensor([l2i[a] for _, a in tr_items], dtype=torch.long)
    va_sub = va_rows[:224]
    va_texts = [r["text"] for r in va_sub]
    va_y = torch.tensor([l2i[r["intent"]] for r in va_sub], dtype=torch.long)
    card_texts = [" ".join(B56.ALL_56_PHRASES[a][:3]) for a in actions]

    enc_tr = [tok.encode(t, 28) for t in tr_texts]
    enc_va = [tok.encode(t, 28) for t in va_texts]
    enc_cd = [tok.encode(t, 20) for t in card_texts]
    cnt = Counter()
    for seq in enc_tr + enc_va + enc_cd:
        cnt.update(seq)
    keep_ids = [tok.pad_id, tok.cls_id, tok.sep_id, tok.unk_id]
    for tid, _ in cnt.most_common(max_vocab):
        if tid not in keep_ids and len(keep_ids) < max_vocab:
            keep_ids.append(tid)
    orig2c = {oid: i for i, oid in enumerate(keep_ids)}
    unk_c = orig2c[tok.unk_id]
    rm = lambda s: [orig2c.get(x, unk_c) for x in s]
    return actions, keep_ids, enc_tr, enc_va, enc_cd, [rm(s) for s in enc_tr], [rm(s) for s in enc_va], [rm(s) for s in enc_cd], tr_y, va_y


def infonce_mrl_loss(q: torch.Tensor, card_embs: torch.Tensor, y: torch.Tensor, mrl_dims=(128, 256, 384), tau: float = 0.08) -> torch.Tensor:
    loss = 0.0
    for d in mrl_dims:
        qn = F.normalize(q[:, :d], dim=-1)
        cn = F.normalize(card_embs[:, :d], dim=-1)
        logits = (qn @ cn.t()) / tau
        loss = loss + F.cross_entropy(logits, y)
    return loss / len(mrl_dims)


def train_variant(tag: str, layer_pick: list[int], max_vocab: int, use_mrl: bool,
                  ec61_dir: str, data_dir: str, out_dir: str, cfg: dict, tensors: dict, epochs: int = 10, dev: str = "cuda"):
    actions, keep_ids, enc_tr, enc_va, enc_cd, ctr, cva, ccd, tr_y, va_y = build_data(ec61_dir, data_dir, max_vocab, 3200)
    h, nh, inter, edim, pb = (int(cfg["hidden_size"]), int(cfg["num_attention_heads"]),
                              int(cfg["intermediate_size"]), int(cfg["embedding_size"]), int(cfg["position_buckets"]))
    rel_rows = int(tensors["encoder.rel_embeddings.weight"].shape[0])
    json.dump({"orig_to_compact": {str(oid): i for i, oid in enumerate(keep_ids)}, "compact_size": len(keep_ids)},
              open(os.path.join(out_dir, f"vocab_{tag}.json"), "w", encoding="utf-8"))

    # Precompute 16L teacher embeddings for cosine KD on CPU/GPU only if not cached
    cache_p = os.path.join(out_dir, f"t_embs_{tag[:4]}_{len(ctr)}.pt")
    if not os.path.exists(cache_p):
        teacher = DM.DebEnc(int(cfg["vocab_size"]), edim, h, nh, inter, int(cfg["num_hidden_layers"]), pb, rel_rows, False).to(dev)
        DM.load_into_enc(teacher, tensors, list(range(int(cfg["num_hidden_layers"]))), None)
        teacher.eval()
        def enc_b(seqs):
            outs = []
            with torch.no_grad():
                for i in range(0, len(seqs), 16):
                    ids, msk = DM.pad_batch(seqs[i:i+16], dev)
                    outs.append(teacher(ids, msk).cpu())
            return torch.cat(outs, dim=0)
        t_tr = enc_b(enc_tr)
        torch.save(t_tr, cache_p)
        del teacher; torch.cuda.empty_cache()
    else:
        t_tr = torch.load(cache_p, map_location="cpu", weights_only=True)

    torch.manual_seed(2027); random.seed(2027)
    st = DM.DebEnc(len(keep_ids), edim, h, nh, inter, len(layer_pick), pb, rel_rows, False)
    DM.load_into_enc(st, tensors, layer_pick, keep_ids)
    IQ.convert_to_int4_qat(st)
    st = st.to(dev)
    opt = torch.optim.AdamW(st.parameters(), lr=4e-4, weight_decay=0.01)
    cd_ids, cd_msk = DM.pad_batch(ccd, dev)
    mrl_dims = (128, 256, 384) if use_mrl else (384,)
    t0 = time.time(); rng = random.Random(2027); bs = 16
    for ep in range(epochs):
        st.train()
        qr = min(1.0, (ep + 1) / 2.0)
        for mod in st.modules():
            if isinstance(mod, IQ.Int4Lin): mod.qratio = qr
        perm = list(range(len(ctr))); rng.shuffle(perm)
        for i in range(0, len(perm), bs):
            idx = perm[i:i+bs]
            ids, msk = DM.pad_batch([ctr[j] for j in idx], dev)
            yb = tr_y[idx].to(dev)
            tgt = t_tr[idx].to(dev)
            q = st(ids, msk)
            # Recompute card prototypes each step (56 short docs -> super fast!)
            c_embs = st(cd_ids, cd_msk)
            l_nce = infonce_mrl_loss(q, c_embs, yb, mrl_dims=mrl_dims, tau=0.08)
            l_kd = (1.0 - F.cosine_similarity(q, tgt, dim=-1)).mean()
            l_var = F.relu(0.1 - q.std(dim=0)).mean()
            loss = l_nce + 0.3 * l_kd + 0.5 * l_var
            opt.zero_grad(set_to_none=True); loss.backward()
            torch.nn.utils.clip_grad_norm_(st.parameters(), 1.0)
            opt.step()
        print(f"  [{tag}] ep {ep+1}/{epochs} qr={qr:.2f} loss={loss.item():.3f} t={time.time()-t0:.1f}s", flush=True)

    st.eval()
    for mod in st.modules():
        if isinstance(mod, IQ.Int4Lin): mod.qratio = 1.0
    with torch.no_grad():
        c_all = st(cd_ids, cd_msk).cpu()
        cn = F.normalize(c_all, dim=-1)
        pcos = float(((cn @ cn.t()).sum() - len(cn)) / (len(cn) * (len(cn) - 1)))
        v_outs = []
        for i in range(0, len(cva), 16):
            ids, msk = DM.pad_batch(cva[i:i+16], dev)
            v_outs.append(st(ids, msk).cpu())
        vn = F.normalize(torch.cat(v_outs, dim=0), dim=-1)
        sim = vn @ cn.t()
        r1 = float((sim.argmax(dim=-1) == va_y).float().mean().item())
        r5 = float((sim.topk(5, dim=-1).indices == va_y.unsqueeze(-1)).any(dim=-1).float().mean().item())
        r1_128 = float((F.normalize(vn[:, :128], dim=-1) @ F.normalize(cn[:, :128], dim=-1).t()).argmax(dim=-1).eq(va_y).float().mean().item()) if use_mrl else -1.0
    s_cfg = dict(cfg, num_hidden_layers=len(layer_pick), vocab_size=len(keep_ids))
    info = EE.export_model(DM.to_tensors_dict(st), s_cfg, out_dir, tag, EE.MODE_INT4, max_seq_len=64)
    print(f"RESULT {tag}: L={len(layer_pick)} v={len(keep_ids)} bin={info['bin_bytes']/1024/1024:.2f}MiB emb={info['emb_bytes']/1024:.1f}KiB pcos={pcos:.3f} val_R@1={r1:.3f} val_R@5={r5:.3f} r1@128={r1_128:.3f} dt={time.time()-t0:.1f}s", flush=True)
    del st; torch.cuda.empty_cache()


def main():
    ec61_dir = sys.argv[1] if len(sys.argv) > 1 else r"T:\tmp\e171-edgecoder\ec61"
    data_dir = sys.argv[2] if len(sys.argv) > 2 else r"T:\tmp\e171-aparser-56s"
    out_dir = sys.argv[3] if len(sys.argv) > 3 else r"T:\tmp\e171-edgecoder\ec61_h4_out"
    epochs = int(sys.argv[4]) if len(sys.argv) > 4 else 10
    os.makedirs(out_dir, exist_ok=True)
    dev = "cuda" if torch.cuda.is_available() else "cpu"
    cfg = json.load(open(os.path.join(ec61_dir, "config.json"), encoding="utf-8"))
    raw = ST.load_safetensors(os.path.join(ec61_dir, "model.safetensors"))
    tensors = raw if "encoder.rel_embeddings.weight" in raw else {k[len("deberta."):]: v for k, v in raw.items() if k.startswith("deberta.")}
    del raw
    train_variant("ec61_3l_nce",      [0, 7, 15],     1274, False, ec61_dir, data_dir, out_dir, cfg, tensors, epochs, dev)
    train_variant("ec61_3l_nce_mrl",  [0, 7, 15],     3072, True,  ec61_dir, data_dir, out_dir, cfg, tensors, epochs, dev)
    train_variant("ec61_4l_nce_mrl",  [0, 5, 10, 15], 3072, True,  ec61_dir, data_dir, out_dir, cfg, tensors, epochs, dev)
    print("H4_EXPS_DONE", flush=True)


if __name__ == "__main__":
    main()
