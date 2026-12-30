#!/usr/bin/env python3
"""Export knowledgator/EdgeCoder-31M (or pruned Multilingual-61M) to EENC v1 + EEMB v1.

Formats (little-endian, 4-byte aligned, zero-float on C side):
- EEMB v1 (microSD pread() embeddings):
    hdr[4]: magic=0x45454D42 ("EEMB"), vocab_size, emb_dim, scale_q16
    rows:   int8[vocab_size * pad4(emb_dim)]
- EENC v1 (in-RAM DeBERTa-v2 backbone):
    hdr[12]: magic=0x45454E43 ("EENC"), version=1, weight_mode(0=i8,1=i4,2=t5),
             n_layers, hidden_size, emb_dim, n_heads, inter_size,
             pos_buckets, rel_rows, max_seq_len, flags(0)
    tensors: embed_proj, emb_ln(w,b), rel_emb(INT8 + scale_q16), enc_ln(w,b),
             per-layer: q,k,v,o (w,b), attn_ln(w,b), ffn_up(w,b), ffn_dn(w,b), ffn_ln(w,b)
    Linear:  uint32 in_d, out_d, mode, stride_b; int32 row_scale_q16[out_d]; uint8 data[...]
    VecQ16:  int32 v[n] (Q16.16)
"""

import json
import math
import os
import struct
import sys
import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import sf_tok as ST

EEMB_MAGIC = 0x45454D42
EENC_MAGIC = 0x45454E43
EENC_VERSION = 1
MODE_INT8 = 0
MODE_INT4 = 1
MODE_BITNET_T5 = 2


def f2q16(x: float) -> int:
    return int(max(-2147483647, min(2147483647, round(float(x) * 65536.0))))


def write_q16_vec(f, arr: np.ndarray) -> None:
    vals = [f2q16(x) for x in arr.reshape(-1)]
    f.write(struct.pack(f"<{len(vals)}i", *vals))


def f2q24(x: float) -> int:
    return int(max(-2147483647, min(2147483647, round(float(x) * 16777216.0))))


def write_eemb(path: str, emb: np.ndarray) -> tuple[int, int]:
    """Write INT8 EEMB v1 file for microSD pread(); returns (bytes, scale_q24)."""
    vocab, edim = emb.shape
    mx = float(np.max(np.abs(emb)))
    scale = mx / 127.0 if mx > 1e-12 else 1.0
    scale_q24 = max(1, f2q24(scale))
    q = np.clip(np.round(emb / (scale_q24 / 16777216.0)), -127, 127).astype(np.int8)
    stride = (edim + 3) & ~3
    if stride > edim:
        q = np.pad(q, ((0, 0), (0, stride - edim)))
    with open(path, "wb") as f:
        f.write(struct.pack("<4I", EEMB_MAGIC, vocab, edim, scale_q24))
        f.write(q.tobytes())
        return f.tell(), scale_q24


def write_linear(f, w: np.ndarray, mode: int) -> None:
    """Write Linear [out_d, in_d] with per-row Q8.24 scale."""
    out_d, in_d = w.shape
    if mode == MODE_INT8:
        qmax = 127.0
        stride = (in_d + 3) & ~3
    elif mode == MODE_INT4:
        qmax = 7.0
        stride = (((in_d + 1) // 2) + 3) & ~3
    elif mode == MODE_BITNET_T5:
        qmax = 1.0
        stride = (((in_d + 4) // 5) + 3) & ~3
    else:
        raise ValueError(f"unknown mode {mode}")

    scales_q24 = np.zeros(out_d, dtype=np.int32)
    packed = np.zeros((out_d, stride), dtype=np.uint8)
    for r in range(out_d):
        row = w[r]
        if mode == MODE_BITNET_T5:
            alpha = float(np.median(np.abs(row))) * 1.4826  # AbsMedian scale
            if alpha < 1e-10:
                alpha = float(np.mean(np.abs(row)))
            sc = max(alpha, 1e-8)
            sq = max(1, f2q24(sc))
            scales_q24[r] = sq
            q = np.clip(np.round(row / (sq / 16777216.0)), -1, 1).astype(np.int32) + 1  # {0,1,2}
            n_grp = (in_d + 4) // 5
            if len(q) < n_grp * 5:
                q = np.pad(q, (0, n_grp * 5 - len(q)), constant_values=1)
            q5 = q.reshape(n_grp, 5)
            packed[r, :n_grp] = (q5[:, 0] + q5[:, 1] * 3 + q5[:, 2] * 9 + q5[:, 3] * 27 + q5[:, 4] * 81).astype(np.uint8)
        else:
            mx = float(np.max(np.abs(row)))
            sc = mx / qmax if mx > 1e-12 else 1e-8
            sq = max(1, f2q24(sc))
            scales_q24[r] = sq
            q = np.clip(np.round(row / (sq / 16777216.0)), -int(qmax), int(qmax)).astype(np.int8)
            if mode == MODE_INT8:
                packed[r, :in_d] = q.view(np.uint8)
            else:
                if in_d & 1:
                    q = np.pad(q, (0, 1))
                u = (q.astype(np.int32) + 8).astype(np.uint8)  # [1..15]
                packed[r, : len(u) // 2] = u[0::2] | (u[1::2] << 4)
    f.write(struct.pack("<4I", in_d, out_d, mode, stride))
    f.write(scales_q24.tobytes())
    f.write(packed.tobytes())


def export_model(tensors: dict[str, np.ndarray], cfg: dict, out_dir: str, prefix: str, mode: int, max_seq_len: int = 64) -> dict:
    """Export DeBERTa-v2 safetensors dict into <prefix>.emb + <prefix>_<mode>.bin."""
    os.makedirs(out_dir, exist_ok=True)
    emb = tensors["embeddings.word_embeddings.weight"].astype(np.float32)
    emb_path = os.path.join(out_dir, f"{prefix}.emb")
    emb_b, emb_sq = write_eemb(emb_path, emb)

    n_layers = int(cfg["num_hidden_layers"])
    hdim = int(cfg["hidden_size"])
    edim = int(cfg["embedding_size"])
    n_heads = int(cfg["num_attention_heads"])
    inter = int(cfg["intermediate_size"])
    pbuckets = int(cfg["position_buckets"])
    rel = tensors["encoder.rel_embeddings.weight"].astype(np.float32)
    rel_rows = int(rel.shape[0])

    tag = {MODE_INT8: "int8", MODE_INT4: "int4", MODE_BITNET_T5: "bitnet5"}[mode]
    bin_path = os.path.join(out_dir, f"{prefix}_{tag}.bin")
    with open(bin_path, "wb") as f:
        f.write(struct.pack(
            "<12I", EENC_MAGIC, EENC_VERSION, mode, n_layers, hdim, edim,
            n_heads, inter, pbuckets, rel_rows, max_seq_len, 0
        ))
        write_linear(f, tensors["embeddings.embed_proj.weight"].astype(np.float32), MODE_INT8)
        write_q16_vec(f, tensors["embeddings.LayerNorm.weight"].astype(np.float32))
        write_q16_vec(f, tensors["embeddings.LayerNorm.bias"].astype(np.float32))
        write_linear(f, rel, MODE_INT8)
        write_q16_vec(f, tensors["encoder.LayerNorm.weight"].astype(np.float32))
        write_q16_vec(f, tensors["encoder.LayerNorm.bias"].astype(np.float32))
        for l in range(n_layers):
            p = f"encoder.layer.{l}"
            for sfx in ("attention.self.query_proj", "attention.self.key_proj",
                        "attention.self.value_proj", "attention.output.dense"):
                write_linear(f, tensors[f"{p}.{sfx}.weight"].astype(np.float32), mode)
                write_q16_vec(f, tensors[f"{p}.{sfx}.bias"].astype(np.float32))
            write_q16_vec(f, tensors[f"{p}.attention.output.LayerNorm.weight"].astype(np.float32))
            write_q16_vec(f, tensors[f"{p}.attention.output.LayerNorm.bias"].astype(np.float32))
            write_linear(f, tensors[f"{p}.intermediate.dense.weight"].astype(np.float32), mode)
            write_q16_vec(f, tensors[f"{p}.intermediate.dense.bias"].astype(np.float32))
            write_linear(f, tensors[f"{p}.output.dense.weight"].astype(np.float32), mode)
            write_q16_vec(f, tensors[f"{p}.output.dense.bias"].astype(np.float32))
            write_q16_vec(f, tensors[f"{p}.output.LayerNorm.weight"].astype(np.float32))
            write_q16_vec(f, tensors[f"{p}.output.LayerNorm.bias"].astype(np.float32))
        bin_b = f.tell()

    return {"emb_path": emb_path, "emb_bytes": emb_b, "emb_scale_q24": emb_sq,
            "bin_path": bin_path, "bin_bytes": bin_b, "mode": tag}
