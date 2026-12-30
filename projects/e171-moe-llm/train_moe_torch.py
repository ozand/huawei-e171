#!/usr/bin/env python3
"""PyTorch Sparse-MoE + GQA + BitLinear QAT model & EMOE v1 exporter.

Fixes draft pitfalls: per-row Q16.16 scales, tail-safe packing, and
file-size reporting inside the open context manager.
Requires PyTorch (run in CUDA venv on RTX 3090 Ti or omarchy RTX 3060).
"""

import struct
import torch
import torch.nn as nn
import torch.nn.functional as F

EMOE_MAGIC = 0x454D4F45
EEMB_MAGIC = 0x45454D42
VERSION = 1
MODE_INT8 = 0
MODE_BITNET = 1     # 2-bit: 4 trits/byte
MODE_BITNET_T5 = 2  # base-3: 5 trits/byte (1.6 b/w)


def float_to_q16(val: float) -> int:
    return max(-2147483648, min(2147483647, int(round(val * 65536.0))))


class RMSNorm(nn.Module):
    def __init__(self, dim: int, eps: float = 1e-6):
        super().__init__()
        self.eps = eps
        self.weight = nn.Parameter(torch.ones(dim))

    def forward(self, x: torch.Tensor) -> torch.Tensor:
        return x * torch.rsqrt(x.pow(2).mean(-1, keepdim=True) + self.eps) * self.weight


class QuantLinear(nn.Linear):
    """Supports INT8 QAT and BitNet b1.58 ternary QAT (AbsMedian per arXiv:2407.09527)."""
    def __init__(self, in_features: int, out_features: int, mode: int = MODE_INT8,
                 scale_mode: str = "median"):
        super().__init__(in_features, out_features, bias=False)
        self.mode = mode
        self.scale_mode = scale_mode
        self.quant_ratio = 1.0

    def _ternary_alpha(self, w: torch.Tensor) -> torch.Tensor:
        if self.scale_mode == "median":
            return w.abs().median(dim=-1, keepdim=True).values.clamp_(min=1e-5)
        return w.abs().mean(dim=-1, keepdim=True).clamp_(min=1e-5)

    def forward(self, x: torch.Tensor) -> torch.Tensor:
        if self.quant_ratio <= 0.0:
            return F.linear(x, self.weight)
        xs = 127.0 / x.abs().amax(dim=-1, keepdim=True).clamp_(min=1e-5)
        xq = (x * xs).round().clamp_(-127, 127) / xs
        if self.mode in (MODE_BITNET, MODE_BITNET_T5):
            alpha = self._ternary_alpha(self.weight)
            wq = (self.weight / alpha).round().clamp_(-1, 1) * alpha
        else:
            ws = 127.0 / self.weight.abs().amax(dim=-1, keepdim=True).clamp_(min=1e-5)
            wq = (self.weight * ws).round().clamp_(-127, 127) / ws
        r = self.quant_ratio
        return F.linear(x + r * (xq - x).detach(), self.weight + r * (wq - self.weight).detach())


class ExpertSwiGLU(nn.Module):
    def __init__(self, dim: int, hidden_dim: int, mode: int):
        super().__init__()
        self.w1 = QuantLinear(dim, hidden_dim, mode)
        self.w2 = QuantLinear(hidden_dim, dim, mode)
        self.w3 = QuantLinear(dim, hidden_dim, mode)

    def forward(self, x: torch.Tensor) -> torch.Tensor:
        return self.w2(F.silu(self.w1(x)) * self.w3(x))


class MoELayer(nn.Module):
    def __init__(self, dim: int, hidden_dim: int, n_heads: int, n_kv_heads: int,
                 n_experts: int, mode: int):
        super().__init__()
        hdim = dim // n_heads
        kv_dim = hdim * n_kv_heads
        self.n_heads, self.n_kv_heads, self.hdim = n_heads, n_kv_heads, hdim
        self.attn_norm = RMSNorm(dim)
        self.wq = QuantLinear(dim, dim, mode)
        self.wk = QuantLinear(dim, kv_dim, mode)
        self.wv = QuantLinear(dim, kv_dim, mode)
        self.wo = QuantLinear(dim, dim, mode)
        self.ffn_norm = RMSNorm(dim)
        self.router = QuantLinear(dim, n_experts, MODE_INT8)
        self.experts = nn.ModuleList([ExpertSwiGLU(dim, hidden_dim, mode) for _ in range(n_experts)])

    def forward(self, x: torch.Tensor) -> torch.Tensor:
        B, T, D = x.shape
        h = self.attn_norm(x)
        q = self.wq(h).view(B, T, self.n_heads, self.hdim).transpose(1, 2)
        k = self.wk(h).view(B, T, self.n_kv_heads, self.hdim).transpose(1, 2)
        v = self.wv(h).view(B, T, self.n_kv_heads, self.hdim).transpose(1, 2)
        rep = self.n_heads // self.n_kv_heads
        k = k.repeat_interleave(rep, dim=1)
        v = v.repeat_interleave(rep, dim=1)
        att = F.scaled_dot_product_attention(q, k, v, is_causal=True)
        x = x + self.wo(att.transpose(1, 2).contiguous().view(B, T, D))

        hf = self.ffn_norm(x)
        probs = F.softmax(self.router(hf), dim=-1)
        top_idx = probs.argmax(dim=-1)
        out = torch.zeros_like(hf)
        for e_id, ex in enumerate(self.experts):
            mask = (top_idx == e_id)
            if mask.any():
                p = probs[..., e_id][mask].unsqueeze(-1)
                gate = 1.0 + (p - p.detach())  # forward=1.0 (matches C), grad->router
                out[mask] = ex(hf[mask]) * gate
        return x + out


class E171MoeModel(nn.Module):
    def __init__(self, vocab_size: int, dim: int = 256, hidden_dim: int = 384,
                 n_layers: int = 6, loop_count: int = 1, n_heads: int = 8,
                 n_kv_heads: int = 2, n_experts: int = 4, mode: int = MODE_BITNET,
                 tied_head: bool = False):
        super().__init__()
        self.cfg = dict(vocab_size=vocab_size, dim=dim, hidden_dim=hidden_dim,
                        n_layers=n_layers, loop_count=loop_count, n_heads=n_heads,
                        n_kv_heads=n_kv_heads, n_experts=n_experts, mode=mode,
                        tied_head=tied_head)
        self.tok_emb = nn.Embedding(vocab_size, dim)
        self.layers = nn.ModuleList([
            MoELayer(dim, hidden_dim, n_heads, n_kv_heads, n_experts, mode)
            for _ in range(n_layers)
        ])
        self.final_norm = RMSNorm(dim)
        self.lm_head = None if tied_head else QuantLinear(dim, vocab_size, MODE_INT8)

    def forward(self, idx: torch.Tensor) -> torch.Tensor:
        x = self.tok_emb(idx)
        for lw in self.layers:
            for _ in range(self.cfg["loop_count"]):
                x = lw(x)
        x = self.final_norm(x)
        if self.lm_head is None:
            return F.linear(x, self.tok_emb.weight)
        return self.lm_head(x)


def _pack_norm(mod: RMSNorm) -> bytes:
    w = mod.weight.detach().float().cpu()
    sc = max(float(w.abs().max().item()) / 127.0, 1e-8)
    q = (w / sc).round().clamp(-127, 127).to(torch.int8).numpy()
    pad = (len(q) + 3) & ~3
    buf = bytearray(4 + pad)
    struct.pack_into("<i", buf, 0, float_to_q16(sc))
    for i, v in enumerate(q):
        buf[4 + i] = int(v) & 0xFF
    return bytes(buf)


def _pack_linear(mod: QuantLinear) -> bytes:
    w = mod.weight.detach().float().cpu()
    out_d, in_d = w.shape
    mode = mod.mode
    if mode == MODE_BITNET_T5:
        stride = (((in_d + 4) // 5) + 3) & ~3
    elif mode == MODE_BITNET:
        stride = ((in_d + 15) & ~15) // 4
    else:
        stride = (in_d + 3) & ~3
    buf = bytearray(struct.pack("<4I", in_d, out_d, mode, stride))
    scales = []
    rows = []
    for r in range(out_d):
        row = w[r]
        if mode in (MODE_BITNET, MODE_BITNET_T5):
            raw_sc = row.abs().median().item() if mod.scale_mode == "median" else row.abs().mean().item()
            sc = max(float(raw_sc), 1e-8)
            q = (row / sc).round().clamp(-1, 1).to(torch.int8).tolist()
        else:
            sc = max(float(row.abs().max().item()) / 127.0, 1e-8)
            q = (row / sc).round().clamp(-127, 127).to(torch.int8).tolist()
        scales.append(float_to_q16(sc))
        rows.append(q)
    buf += struct.pack(f"<{out_d}i", *scales)
    for q in rows:
        rb = bytearray(stride)
        if mode == MODE_BITNET_T5:
            n_groups = (in_d + 4) // 5
            for g in range(n_groups):
                b = 0
                mult = 1
                for k in range(5):
                    idx = g * 5 + k
                    d = (q[idx] + 1) if idx < in_d else 1
                    b += d * mult
                    mult *= 3
                rb[g] = b
        elif mode == MODE_BITNET:
            for i, v in enumerate(q):
                rb[i // 4] |= (3 if v == -1 else (1 if v == 1 else 0)) << ((i % 4) * 2)
        else:
            for i, v in enumerate(q):
                rb[i] = int(v) & 0xFF
        buf += rb
    return bytes(buf)


@torch.no_grad()
def export_emoe(model: E171MoeModel, model_path: str, emb_path: str | None = None,
                max_seq_len: int = 256) -> None:
    model.eval()
    c = model.cfg
    ext_emb = 1 if emb_path else 0
    tied = 1 if (c["tied_head"] and not ext_emb) else 0
    if ext_emb and c["tied_head"]:
        raise ValueError("Cannot use tied_head=True with external .emb file")

    emb = model.tok_emb.weight.detach().float().cpu()
    emb_sc = max(float(emb.abs().max().item()) / 127.0, 1e-8)
    emb_q = (emb / emb_sc).round().clamp(-127, 127).to(torch.int8).tolist()
    row_st = (c["dim"] + 3) & ~3

    with open(model_path, "wb") as f:
        f.write(struct.pack(
            "<16I", EMOE_MAGIC, VERSION, c["mode"], ext_emb, c["dim"],
            c["hidden_dim"], c["n_layers"], c["loop_count"], c["n_heads"],
            c["n_kv_heads"], c["n_experts"], 1, c["vocab_size"], max_seq_len, tied, 0,
        ))
        if not ext_emb:
            f.write(struct.pack("<i", float_to_q16(emb_sc)))
            for row in emb_q:
                rb = bytearray(row_st)
                for i, v in enumerate(row):
                    rb[i] = int(v) & 0xFF
                f.write(rb)
        if not tied:
            f.write(_pack_linear(model.lm_head))
        for lw in model.layers:
            f.write(_pack_norm(lw.attn_norm))
            for mod in (lw.wq, lw.wk, lw.wv, lw.wo):
                f.write(_pack_linear(mod))
            f.write(_pack_norm(lw.ffn_norm))
            f.write(_pack_linear(lw.router))
            for ex in lw.experts:
                for mod in (ex.w1, ex.w2, ex.w3):
                    f.write(_pack_linear(mod))
        f.write(_pack_norm(model.final_norm))
        total_kb = f.tell() / 1024.0
    print(f"Exported {model_path}: {total_kb:.1f} KiB")
    if ext_emb:
        with open(emb_path, "wb") as ef:
            ef.write(struct.pack("<4I", EEMB_MAGIC, c["vocab_size"], c["dim"],
                                 float_to_q16(emb_sc) & 0xFFFFFFFF))
            for row in emb_q:
                rb = bytearray(row_st)
                for i, v in enumerate(row):
                    rb[i] = int(v) & 0xFF
                ef.write(rb)
            emb_kb = ef.tell() / 1024.0
        print(f"Exported external emb {emb_path}: {emb_kb:.1f} KiB")
