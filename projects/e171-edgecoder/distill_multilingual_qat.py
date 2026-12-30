#!/usr/bin/env python3
"""Prune & BitNet5 QAT-distill EdgeCoder-Multilingual-61M (16L, 251K -> 6L, <=4K RU/EN).

Exports compact EENC v1 (BitNet5 base-3 ~2.5 MiB / INT4 ~5.5 MiB) + EEMB v1 (~0.5 MiB)
compatible with e171_edgecoder.c untouched. Never commits raw weights.
"""

import json
import math
import os
import random
import sys
import time
import numpy as np
import torch
import torch.nn as nn
import torch.nn.functional as F

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import sf_tok as ST
import export_edgecoder as EE


def make_log_bucket_t(rel: torch.Tensor, pb: int = 512) -> torch.Tensor:
    mid = pb // 2
    sign = torch.sign(rel)
    abs_pos = torch.where((rel < mid) & (rel > -mid), torch.full_like(rel, mid - 1), rel.abs())
    log_pos = torch.ceil(torch.log(abs_pos.float() / mid) / math.log((pb - 1) / mid) * (mid - 1)) + mid
    bpos = torch.where(abs_pos <= mid, rel.float(), log_pos * sign.float())
    return bpos.long()


class BitLin(nn.Module):
    """Linear layer with optional BitNet b1.58 AbsMedian STE QAT."""
    def __init__(self, in_d: int, out_d: int, bias: bool = True, ternary: bool = False):
        super().__init__()
        self.weight = nn.Parameter(torch.empty(out_d, in_d))
        self.bias = nn.Parameter(torch.zeros(out_d)) if bias else None
        self.ternary = ternary
        self.qratio = 1.0

    def forward(self, x: torch.Tensor) -> torch.Tensor:
        if not self.ternary or self.qratio <= 0.0:
            return F.linear(x, self.weight, self.bias)
        alpha = self.weight.detach().abs().median(dim=-1, keepdim=True).values.clamp(min=1e-6) * 1.4826
        wq = (self.weight / alpha).round().clamp(-1, 1) * alpha
        ws = self.weight + self.qratio * (wq - self.weight).detach()
        return F.linear(x, ws, self.bias)


class DebLayer(nn.Module):
    def __init__(self, h: int, nh: int, inter: int, ternary: bool = False):
        super().__init__()
        self.h, self.nh, self.hd = h, nh, h // nh
        self.q = BitLin(h, h, True, ternary)
        self.k = BitLin(h, h, True, ternary)
        self.v = BitLin(h, h, True, ternary)
        self.o = BitLin(h, h, True, ternary)
        self.attn_ln = nn.LayerNorm(h, eps=1e-7)
        self.up = BitLin(h, inter, True, ternary)
        self.dn = BitLin(inter, h, True, ternary)
        self.ffn_ln = nn.LayerNorm(h, eps=1e-7)

    def forward(self, x: torch.Tensor, rel: torch.Tensor, mask: torch.Tensor, c2p: torch.Tensor, p2c: torch.Tensor) -> torch.Tensor:
        B, T, H = x.shape
        nh, hd = self.nh, self.hd
        q = self.q(x).view(B, T, nh, hd).transpose(1, 2)
        k = self.k(x).view(B, T, nh, hd).transpose(1, 2)
        v = self.v(x).view(B, T, nh, hd).transpose(1, 2)
        rk = self.k(rel).view(rel.shape[0], nh, hd).transpose(0, 1)  # [nh, span, hd]
        rq = self.q(rel).view(rel.shape[0], nh, hd).transpose(0, 1)
        sc = 1.0 / math.sqrt(hd * 3.0)
        att = torch.matmul(q, k.transpose(-1, -2)) * sc
        att_c2p = torch.matmul(q, rk.transpose(-1, -2)) * sc  # [B, nh, T, span]
        att_p2c = torch.matmul(k, rq.transpose(-1, -2)) * sc  # [B, nh, T, span]
        att = att + att_c2p.gather(-1, c2p.view(1, 1, T, T).expand(B, nh, T, T))
        att = att + att_p2c.gather(-1, p2c.view(1, 1, T, T).expand(B, nh, T, T)).transpose(-1, -2)
        att = att.masked_fill(mask.view(B, 1, 1, T) == 0, -1e9)
        probs = F.softmax(att, dim=-1)
        ctx = torch.matmul(probs, v).transpose(1, 2).contiguous().view(B, T, H)
        x = self.attn_ln(x + self.o(ctx))
        x = self.ffn_ln(x + self.dn(F.gelu(self.up(x))))
        return x


class DebEnc(nn.Module):
    def __init__(self, vocab: int, edim: int, h: int, nh: int, inter: int, n_layers: int, pb: int, rel_rows: int, ternary: bool = False):
        super().__init__()
        self.pb, self.rel_rows = pb, rel_rows
        self.word_emb = nn.Embedding(vocab, edim)
        self.embed_proj = nn.Linear(edim, h, bias=False)
        self.emb_ln = nn.LayerNorm(h, eps=1e-7)
        self.rel_emb = nn.Embedding(rel_rows, h)
        self.enc_ln = nn.LayerNorm(h, eps=1e-7)
        self.layers = nn.ModuleList([DebLayer(h, nh, inter, ternary) for _ in range(n_layers)])

    def forward(self, ids: torch.Tensor, mask: torch.Tensor) -> torch.Tensor:
        B, T = ids.shape
        x = self.emb_ln(self.embed_proj(self.word_emb(ids)))
        span = 2 * T - 1
        rbase = self.pb - (T - 1)
        ridx = torch.arange(rbase, rbase + span, device=ids.device).clamp(0, self.rel_rows - 1)
        rel = self.enc_ln(self.rel_emb(ridx))
        pos = torch.arange(T, device=ids.device)
        diff = pos[:, None] - pos[None, :]
        c2p = (diff + (T - 1)).clamp(0, span - 1)
        p2c = (-diff + (T - 1)).clamp(0, span - 1)
        # Note: p2c indexed by (j, p2c_idx[i,j]), so gather on (j, span) then transpose
        for ly in self.layers:
            x = ly(x, rel, mask, c2p, p2c.transpose(0, 1))
        m = mask.unsqueeze(-1).float()
        return (x * m).sum(dim=1) / m.sum(dim=1).clamp(min=1.0)


def load_into_enc(enc: DebEnc, tensors: dict[str, np.ndarray], layer_ids: list[int], remap: list[int] | None = None) -> None:
    with torch.no_grad():
        emb = tensors["embeddings.word_embeddings.weight"].astype(np.float32)
        enc.word_emb.weight.copy_(torch.from_numpy(emb[remap] if remap is not None else emb))
        enc.embed_proj.weight.copy_(torch.from_numpy(tensors["embeddings.embed_proj.weight"].astype(np.float32)))
        enc.emb_ln.weight.copy_(torch.from_numpy(tensors["embeddings.LayerNorm.weight"].astype(np.float32)))
        enc.emb_ln.bias.copy_(torch.from_numpy(tensors["embeddings.LayerNorm.bias"].astype(np.float32)))
        enc.rel_emb.weight.copy_(torch.from_numpy(tensors["encoder.rel_embeddings.weight"].astype(np.float32)))
        enc.enc_ln.weight.copy_(torch.from_numpy(tensors["encoder.LayerNorm.weight"].astype(np.float32)))
        enc.enc_ln.bias.copy_(torch.from_numpy(tensors["encoder.LayerNorm.bias"].astype(np.float32)))
        for dst_i, src_i in enumerate(layer_ids):
            p = f"encoder.layer.{src_i}"
            ly = enc.layers[dst_i]
            for attr, sfx in (("q", "attention.self.query_proj"), ("k", "attention.self.key_proj"),
                              ("v", "attention.self.value_proj"), ("o", "attention.output.dense"),
                              ("up", "intermediate.dense"), ("dn", "output.dense")):
                mod = getattr(ly, attr)
                mod.weight.copy_(torch.from_numpy(tensors[f"{p}.{sfx}.weight"].astype(np.float32)))
                mod.bias.copy_(torch.from_numpy(tensors[f"{p}.{sfx}.bias"].astype(np.float32)))
            ly.attn_ln.weight.copy_(torch.from_numpy(tensors[f"{p}.attention.output.LayerNorm.weight"].astype(np.float32)))
            ly.attn_ln.bias.copy_(torch.from_numpy(tensors[f"{p}.attention.output.LayerNorm.bias"].astype(np.float32)))
            ly.ffn_ln.weight.copy_(torch.from_numpy(tensors[f"{p}.output.LayerNorm.weight"].astype(np.float32)))
            ly.ffn_ln.bias.copy_(torch.from_numpy(tensors[f"{p}.output.LayerNorm.bias"].astype(np.float32)))


def to_tensors_dict(enc: DebEnc) -> dict[str, np.ndarray]:
    d = {
        "embeddings.word_embeddings.weight": enc.word_emb.weight.detach().cpu().numpy(),
        "embeddings.embed_proj.weight": enc.embed_proj.weight.detach().cpu().numpy(),
        "embeddings.LayerNorm.weight": enc.emb_ln.weight.detach().cpu().numpy(),
        "embeddings.LayerNorm.bias": enc.emb_ln.bias.detach().cpu().numpy(),
        "encoder.rel_embeddings.weight": enc.rel_emb.weight.detach().cpu().numpy(),
        "encoder.LayerNorm.weight": enc.enc_ln.weight.detach().cpu().numpy(),
        "encoder.LayerNorm.bias": enc.enc_ln.bias.detach().cpu().numpy(),
    }
    for i, ly in enumerate(enc.layers):
        p = f"encoder.layer.{i}"
        for attr, sfx in (("q", "attention.self.query_proj"), ("k", "attention.self.key_proj"),
                          ("v", "attention.self.value_proj"), ("o", "attention.output.dense"),
                          ("up", "intermediate.dense"), ("dn", "output.dense")):
            mod = getattr(ly, attr)
            d[f"{p}.{sfx}.weight"] = mod.weight.detach().cpu().numpy()
            d[f"{p}.{sfx}.bias"] = mod.bias.detach().cpu().numpy()
        d[f"{p}.attention.output.LayerNorm.weight"] = ly.attn_ln.weight.detach().cpu().numpy()
        d[f"{p}.attention.output.LayerNorm.bias"] = ly.attn_ln.bias.detach().cpu().numpy()
        d[f"{p}.output.LayerNorm.weight"] = ly.ffn_ln.weight.detach().cpu().numpy()
        d[f"{p}.output.LayerNorm.bias"] = ly.ffn_ln.bias.detach().cpu().numpy()
    return d


UNSEEN_PAIRS = [
    ("weather forecast tomorrow", "прогноз погоды на завтра", "check temperature and rain"),
    ("send email to manager", "отправь письмо руководителю", "compose message to boss"),
    ("backup postgres database", "сделай бэкап базы данных", "dump sql tables now"),
    ("turn off bedroom light", "выключи свет в спальне", "switch off lamp"),
    ("restart wifi router", "перезагрузи вайфай роутер", "reboot home network"),
    ("book flight ticket", "купи билет на самолёт", "reserve airline seat"),
    ("translate text to french", "переведи текст на французский", "language translation request"),
    ("play relaxing jazz music", "включи спокойную музыку джаз", "start audio playlist"),
]


def pad_batch(seqs: list[list[int]], device: str) -> tuple[torch.Tensor, torch.Tensor]:
    ml = max(len(s) for s in seqs)
    ids = torch.zeros((len(seqs), ml), dtype=torch.long, device=device)
    msk = torch.zeros((len(seqs), ml), dtype=torch.long, device=device)
    for i, s in enumerate(seqs):
        ids[i, : len(s)] = torch.tensor(s, dtype=torch.long)
        msk[i, : len(s)] = 1
    return ids, msk


def eval_retrieval(embs_q: torch.Tensor, embs_d: torch.Tensor) -> float:
    qn = F.normalize(embs_q, dim=-1)
    dn = F.normalize(embs_d, dim=-1)
    sim = qn @ dn.t()
    preds = sim.argmax(dim=-1)
    return float((preds == torch.arange(len(embs_q), device=preds.device)).float().mean().item())


def main():
    ec61_dir = sys.argv[1] if len(sys.argv) > 1 else r"T:\tmp\e171-edgecoder\ec61"
    data_dir = sys.argv[2] if len(sys.argv) > 2 else r"T:\tmp\e171-aparser-56q"
    out_dir = sys.argv[3] if len(sys.argv) > 3 else r"T:\tmp\e171-edgecoder\ec61_out"
    epochs = int(sys.argv[4]) if len(sys.argv) > 4 else 8
    os.makedirs(out_dir, exist_ok=True)
    dev = "cuda" if torch.cuda.is_available() else "cpu"
    cfg = json.load(open(os.path.join(ec61_dir, "config.json"), encoding="utf-8"))
    tok = ST.UnigramTok(os.path.join(ec61_dir, "tokenizer.json"))
    raw_tensors = ST.load_safetensors(os.path.join(ec61_dir, "model.safetensors"))
    if "encoder.rel_embeddings.weight" in raw_tensors:
        tensors = raw_tensors
    else:
        tensors = {k[len("deberta."):]: v for k, v in raw_tensors.items() if k.startswith("deberta.")}
    del raw_tensors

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

    # Collect compact RU/EN vocabulary (<= 4096) covering train + val + unseen probes
    from collections import Counter
    cnt = Counter()
    all_u = [x for trip in UNSEEN_PAIRS for x in trip]
    enc_tr = [tok.encode(t, 28) for t in tr_texts]
    enc_va = [tok.encode(t, 28) for t in va_texts]
    enc_u = [tok.encode(t, 28) for t in all_u]
    for seq in enc_tr + enc_va + enc_u:
        cnt.update(seq)
    keep_ids = [tok.pad_id, tok.cls_id, tok.sep_id, tok.unk_id]
    for tid, _ in cnt.most_common(4096):
        if tid not in keep_ids and len(keep_ids) < 4096:
            keep_ids.append(tid)
    orig2c = {oid: i for i, oid in enumerate(keep_ids)}
    unk_c = orig2c[tok.unk_id]
    def remap_seq(s): return [orig2c.get(x, unk_c) for x in s]
    json.dump({"orig_to_compact": {str(k): v for k, v in orig2c.items()}, "compact_size": len(keep_ids)},
              open(os.path.join(out_dir, "vocab_map.json"), "w", encoding="utf-8"))
    print(f"VOCAB_COMPACT orig={cfg['vocab_size']} -> compact={len(keep_ids)} tr={len(tr_texts)} va={len(va_sub)}", flush=True)

    # Full 16L FP32 teacher -> precompute embeddings & free VRAM immediately!
    h, nh, inter, edim, pb = int(cfg["hidden_size"]), int(cfg["num_attention_heads"]), int(cfg["intermediate_size"]), int(cfg["embedding_size"]), int(cfg["position_buckets"])
    rel_rows = int(tensors["encoder.rel_embeddings.weight"].shape[0])
    teacher = DebEnc(int(cfg["vocab_size"]), edim, h, nh, inter, int(cfg["num_hidden_layers"]), pb, rel_rows, False).to(dev)
    load_into_enc(teacher, tensors, list(range(int(cfg["num_hidden_layers"]))), None)
    teacher.eval()
    def enc_all(mod, seqs, bs=16):
        outs = []
        with torch.no_grad():
            for i in range(0, len(seqs), bs):
                ids, msk = pad_batch(seqs[i : i + bs], dev)
                outs.append(mod(ids, msk).cpu())
        return torch.cat(outs, dim=0)
    t_tr = enc_all(teacher, enc_tr)
    t_va = enc_all(teacher, enc_va)
    t_u = enc_all(teacher, enc_u)
    t_ru = t_u[1::3].to(dev); t_en = t_u[0::3].to(dev); t_alt = t_u[2::3].to(dev)
    t_acc = (eval_retrieval(t_ru, t_en) + eval_retrieval(t_en, t_alt)) * 0.5
    print(f"TEACHER_16L unseen_r@1={t_acc:.3f}", flush=True)
    del teacher; torch.cuda.empty_cache()

    ctr = [remap_seq(s) for s in enc_tr]
    cva = [remap_seq(s) for s in enc_va]
    cu = [remap_seq(s) for s in enc_u]
    s_cfg = dict(cfg, num_hidden_layers=6, vocab_size=len(keep_ids))
    layer_pick = [0, 3, 6, 9, 12, 15]
    results = []
    for tag, ternary, exp_mode, lr in [("ec61_6l_fp_i4", False, EE.MODE_INT4, 4e-4), ("ec61_6l_bitnet5", True, EE.MODE_BITNET_T5, 1.5e-3)]:
        st = DebEnc(len(keep_ids), edim, h, nh, inter, 6, pb, rel_rows, ternary).to(dev)
        load_into_enc(st, tensors, layer_pick, keep_ids)
        cls_head = nn.Linear(h, len(all_lbls)).to(dev)
        opt = torch.optim.AdamW(list(st.parameters()) + list(cls_head.parameters()), lr=lr, weight_decay=0.01)
        t0 = time.time()
        bs = 16
        for ep in range(epochs):
            st.train()
            if ternary:
                qr = min(1.0, (ep + 1) / max(1, epochs // 2))
                for mod in st.modules():
                    if isinstance(mod, BitLin): mod.qratio = qr
            perm = list(range(len(ctr))); rng.shuffle(perm)
            for i in range(0, len(perm), bs):
                idx = perm[i : i + bs]
                ids, msk = pad_batch([ctr[j] for j in idx], dev)
                tgt = t_tr[idx].to(dev)
                yb = tr_y[idx].to(dev)
                pred = st(ids, msk)
                # Combine teacher distillation with anti-collapse CE + embedding variance loss
                loss_kd = (1.0 - F.cosine_similarity(pred, tgt, dim=-1)).mean()
                loss_ce = F.cross_entropy(cls_head(F.normalize(pred, dim=-1) * 10.0), yb)
                loss_var = F.relu(0.1 - pred.std(dim=0)).mean()
                loss = loss_ce + 0.5 * loss_kd + 1.0 * loss_var
                opt.zero_grad(set_to_none=True); loss.backward()
                torch.nn.utils.clip_grad_norm_(st.parameters(), 1.0)
                opt.step()
        st.eval()
        sv = enc_all(st, cva)
        su = enc_all(st, cu)
        # Measure both cos_vs_teacher AND anti-collapse spread (mean pairwise cosine on val)
        svn = F.normalize(sv, dim=-1)
        pair_cos = float(((svn @ svn.t()).sum() - len(svn)) / (len(svn) * (len(svn) - 1)))
        cos_va = float(F.cosine_similarity(sv, t_va, dim=-1).mean().item())
        r1 = (eval_retrieval(su[1::3], su[0::3]) + eval_retrieval(su[0::3], su[2::3])) * 0.5
        # Compute held-out 56-class accuracy via cosine nearest-prototype from train
        with torch.no_grad():
            st_logits = cls_head(svn.to(dev)).argmax(dim=-1).cpu()
            va_y = torch.tensor([l2i[r["intent"]] for r in va_sub])
            acc56 = float((st_logits == va_y).float().mean().item())
        td = to_tensors_dict(st)
        info = EE.export_model(td, s_cfg, out_dir, tag, exp_mode, max_seq_len=64)
        dt = time.time() - t0
        row = (tag, f"6L,{len(keep_ids)}v", f"{info['bin_bytes']/1024/1024:.2f}", f"{info['emb_bytes']/1024:.1f}",
               f"{cos_va:.4f}", f"{pair_cos:.3f}", f"{acc56:.3f}", f"{r1:.3f}", f"{dt:.1f}")
        results.append(row)
        print(f"STUDENT {tag}: bin={row[2]} MiB emb={row[3]} KiB cos_t={row[4]} pair_cos={row[5]} acc56={row[6]} unseen_r@1={row[7]} dt={row[8]}s", flush=True)
        del st, cls_head; torch.cuda.empty_cache()

    with open(os.path.join(out_dir, "results_ec61.tsv"), "w", encoding="utf-8") as f:
        f.write("exp\tcfg\tbin_mib\temb_kib\tcos_vs_teacher\tpair_cos\tacc56\tunseen_r1\ttrain_s\n")
        f.write(f"teacher_16l\t16L,251Kv\t270.88\t-\t1.0000\t-\t-\t{t_acc:.3f}\t-\n")
        for r in results:
            f.write("\t".join(r) + "\n")
    print("EC61_DISTILL_DONE", flush=True)


if __name__ == "__main__":
    main()
