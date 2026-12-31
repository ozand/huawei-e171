#!/usr/bin/env python3
"""Controlled INT4 QAT ablation for looped EdgeCoder-61M (3x1, 3x2 stack, 2x3 stack).

Matches export_edgecoder.py per-row symmetric INT4 ([-7..7], STE) during training.
Reuses model/data helpers from exp_looped_ec61.py and distill_multilingual_qat.py (DRY).
"""

import json
import os
import random
import struct
import sys
import time

import torch
import torch.nn as nn
import torch.nn.functional as F

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import sf_tok as ST
import export_edgecoder as EE
import distill_multilingual_qat as DM
import exp_looped_ec61 as EL


class Int4Lin(nn.Module):
    """Per-row symmetric INT4 ([-7..7]) STE QAT matching export_edgecoder.py."""
    def __init__(self, in_d: int, out_d: int, bias: bool = True):
        super().__init__()
        self.weight = nn.Parameter(torch.empty(out_d, in_d))
        self.bias = nn.Parameter(torch.zeros(out_d)) if bias else None
        self.qratio = 1.0

    def forward(self, x: torch.Tensor) -> torch.Tensor:
        if self.qratio <= 0.0:
            return F.linear(x, self.weight, self.bias)
        mx = self.weight.detach().abs().max(dim=-1, keepdim=True).values.clamp(min=1e-8)
        sc = mx / 7.0
        wq = (self.weight / sc).round().clamp(-7.0, 7.0) * sc
        ws = self.weight + self.qratio * (wq - self.weight).detach()
        return F.linear(x, ws, self.bias)


def convert_to_int4_qat(enc: DM.DebEnc) -> None:
    """Replace linear layers inside encoder blocks with Int4Lin preserving weights."""
    for ly in enc.layers:
        for attr in ("q", "k", "v", "o", "up", "dn"):
            old = getattr(ly, attr)
            nl = Int4Lin(old.weight.shape[1], old.weight.shape[0], old.bias is not None)
            with torch.no_grad():
                nl.weight.copy_(old.weight)
                if old.bias is not None:
                    nl.bias.copy_(old.bias)
            setattr(ly, attr, nl)


def patch_eenc_flags(bin_path: str, flags: int) -> None:
    with open(bin_path, "r+b") as f:
        f.seek(44)
        f.write(struct.pack("<I", flags))


def run_qat(tag, layer_pick, loop_count, loop_style, lr, epochs, bs, dev, cfg, tensors, ds, t_embs, out_dir):
    keep_ids, all_lbls, tr_y, va_y, _, _, _, ctr, cva, cu = ds
    t_tr, t_va = t_embs
    h, nh, inter, edim, pb = (int(cfg["hidden_size"]), int(cfg["num_attention_heads"]),
                              int(cfg["intermediate_size"]), int(cfg["embedding_size"]), int(cfg["position_buckets"]))
    rel_rows = int(tensors["encoder.rel_embeddings.weight"].shape[0])
    rng = random.Random(2026)
    torch.manual_seed(2026)
    if dev == "cuda":
        torch.cuda.manual_seed_all(2026)
    st = DM.DebEnc(len(keep_ids), edim, h, nh, inter, len(layer_pick), pb, rel_rows, False)
    DM.load_into_enc(st, tensors, layer_pick, keep_ids)
    convert_to_int4_qat(st)
    st = st.to(dev)
    cls_head = nn.Linear(h, len(all_lbls)).to(dev)
    opt = torch.optim.AdamW(list(st.parameters()) + list(cls_head.parameters()), lr=lr, weight_decay=0.01)
    t0 = time.time()
    for ep in range(epochs):
        st.train()
        qr = min(1.0, (ep + 1) / 2.0)
        for mod in st.modules():
            if isinstance(mod, Int4Lin):
                mod.qratio = qr
        perm = list(range(len(ctr)))
        rng.shuffle(perm)
        for i in range(0, len(perm), bs):
            idx = perm[i : i + bs]
            ids, msk = DM.pad_batch([ctr[j] for j in idx], dev)
            tgt = t_tr[idx].to(dev)
            yb = tr_y[idx].to(dev)
            pred = EL.forward_looped(st, ids, msk, loop_count, loop_style)
            loss_kd = (1.0 - F.cosine_similarity(pred, tgt, dim=-1)).mean()
            loss_ce = F.cross_entropy(cls_head(F.normalize(pred, dim=-1) * 10.0), yb)
            loss_var = F.relu(0.1 - pred.std(dim=0)).mean()
            loss = loss_ce + 0.5 * loss_kd + 1.0 * loss_var
            opt.zero_grad(set_to_none=True)
            loss.backward()
            torch.nn.utils.clip_grad_norm_(st.parameters(), 1.0)
            opt.step()
        print(f"  [{tag}] ep {ep+1}/{epochs} qr={qr:.2f} loss={loss.item():.3f} t={time.time()-t0:.1f}s", flush=True)
    st.eval()
    for mod in st.modules():
        if isinstance(mod, Int4Lin):
            mod.qratio = 1.0
    sv = EL.enc_all_looped(st, cva, dev, bs, loop_count, loop_style)
    su = EL.enc_all_looped(st, cu, dev, bs, loop_count, loop_style)
    svn = F.normalize(sv, dim=-1)
    pair_cos = float(((svn @ svn.t()).sum() - len(svn)) / (len(svn) * (len(svn) - 1)))
    cos_va = float(F.cosine_similarity(sv, t_va, dim=-1).mean().item())
    r1 = (DM.eval_retrieval(su[1::3], su[0::3]) + DM.eval_retrieval(su[0::3], su[2::3])) * 0.5
    with torch.no_grad():
        acc56 = float((cls_head(svn.to(dev)).argmax(dim=-1).cpu() == va_y).float().mean().item())
    s_cfg = dict(cfg, num_hidden_layers=len(layer_pick), vocab_size=len(keep_ids))
    info = EE.export_model(DM.to_tensors_dict(st), s_cfg, out_dir, tag, EE.MODE_INT4, max_seq_len=64)
    flags = 0 if loop_count == 1 else (loop_count | ((1 if loop_style == "stack" else 0) << 8))
    if flags:
        patch_eenc_flags(info["bin_path"], flags)
    dt = time.time() - t0
    cfg_s = f"{len(layer_pick)}x{loop_count}({loop_style[:3]},f={flags})"
    row = (tag, cfg_s, f"{info['bin_bytes']/1024/1024:.2f}", f"{info['emb_bytes']/1024:.1f}",
           f"{cos_va:.4f}", f"{pair_cos:.3f}", f"{acc56:.3f}", f"{r1:.3f}", f"{dt:.1f}")
    print(f"RESULT {tag}: cfg={cfg_s} bin={row[2]} MiB cos_t={row[4]} pair_cos={row[5]} acc56={row[6]} unseen_r@1={row[7]} dt={row[8]}s", flush=True)
    del st, cls_head
    if dev == "cuda":
        torch.cuda.empty_cache()
    return row


def main():
    ec61_dir = sys.argv[1] if len(sys.argv) > 1 else r"T:\tmp\e171-edgecoder\ec61"
    data_dir = sys.argv[2] if len(sys.argv) > 2 else r"T:\tmp\e171-aparser-56q"
    out_dir = sys.argv[3] if len(sys.argv) > 3 else r"T:\tmp\e171-edgecoder\ec61_loop_out"
    epochs = int(sys.argv[4]) if len(sys.argv) > 4 else 8
    dev = "cuda" if torch.cuda.is_available() else "cpu"
    print(f"START dev={dev} epochs={epochs}", flush=True)
    cfg = json.load(open(os.path.join(ec61_dir, "config.json"), encoding="utf-8"))
    raw = ST.load_safetensors(os.path.join(ec61_dir, "model.safetensors"))
    tensors = raw if "encoder.rel_embeddings.weight" in raw else {
        k[len("deberta."):]: v for k, v in raw.items() if k.startswith("deberta.")
    }
    del raw
    ds = EL.build_dataset(ec61_dir, data_dir, cfg)
    obj = torch.load(os.path.join(out_dir, "teacher_embs.pt"), map_location="cpu", weights_only=True)
    t_embs = (obj["t_tr"], obj["t_va"])
    specs = [
        ("ec61_3l_i4qat",     [0, 7, 15], 1, "block", 4e-4),
        ("ec61_3x2stk_i4qat", [0, 7, 15], 2, "stack", 4e-4),
        ("ec61_2x3stk_i4qat", [0, 15],    3, "stack", 4e-4),
    ]
    rows = [run_qat(tag, lp, lc, ls, lr, epochs, 16, dev, cfg, tensors, ds, t_embs, out_dir)
            for tag, lp, lc, ls, lr in specs]
    tsv_p = os.path.join(out_dir, "results_i4qat.tsv")
    with open(tsv_p, "w", encoding="utf-8") as f:
        f.write("exp\tcfg\tbin_mib\temb_kib\tcos_vs_teacher\tpair_cos\tacc56\tunseen_r1\ttrain_s\n")
        for r in rows:
            f.write("\t".join(r) + "\n")
    print(f"I4QAT_DONE -> {tsv_p}", flush=True)


if __name__ == "__main__":
    main()
