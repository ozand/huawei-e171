#!/usr/bin/env python3
"""Minimal NumPy DeBERTa-v2 encoder forward pass (matches HF share_att_key=True + p2c/c2p)."""

import math
import numpy as np


def make_log_bucket(rel_pos: np.ndarray, position_buckets: int = 512, max_position: int = 512) -> np.ndarray:
    """Exact HuggingFace DeBERTa-v2 make_log_bucket_position."""
    mid = position_buckets // 2
    sign = np.sign(rel_pos)
    abs_pos = np.where((rel_pos < mid) & (rel_pos > -mid), mid - 1, np.abs(rel_pos))
    log_pos = np.ceil(np.log(abs_pos / mid) / math.log((max_position - 1) / mid) * (mid - 1)) + mid
    bucket_pos = np.where(abs_pos <= mid, rel_pos.astype(np.float64), log_pos * sign)
    return bucket_pos.astype(np.int64)


def layernorm(x: np.ndarray, w: np.ndarray, b: np.ndarray, eps: float = 1e-7) -> np.ndarray:
    mu = x.mean(axis=-1, keepdims=True)
    var = ((x - mu) ** 2).mean(axis=-1, keepdims=True)
    return (x - mu) / np.sqrt(var + eps) * w + b


def gelu(x: np.ndarray) -> np.ndarray:
    return 0.5 * x * (1.0 + np.vectorize(math.erf)(x / math.sqrt(2.0)))


def softmax(x: np.ndarray) -> np.ndarray:
    m = x.max(axis=-1, keepdims=True)
    e = np.exp(x - m)
    return e / e.sum(axis=-1, keepdims=True)


def dequant_linear_sim(w: np.ndarray, mode: str) -> np.ndarray:
    if mode == "fp32":
        return w
    if mode == "int8":
        qmax = 127.0
    elif mode == "int4":
        qmax = 7.0
    else:
        raise ValueError(mode)
    out = np.empty_like(w)
    for r in range(w.shape[0]):
        mx = float(np.max(np.abs(w[r])))
        sc = max(mx / qmax, 1e-8)
        sq = max(1, int(round(sc * 16777216.0))) / 16777216.0
        out[r] = np.clip(np.round(w[r] / sq), -qmax, qmax) * sq
    return out


def forward_deberta(tensors: dict[str, np.ndarray], cfg: dict, token_ids: list[int], qmode: str = "fp32") -> np.ndarray:
    """Return mean-pooled hidden vector [hidden_size] for token_ids."""
    n = len(token_ids)
    n_layers = int(cfg["num_hidden_layers"])
    hdim = int(cfg["hidden_size"])
    n_heads = int(cfg["num_attention_heads"])
    hd = hdim // n_heads
    pb = int(cfg["position_buckets"])
    max_pos = pb  # matches config position_buckets=512, max_relative_positions=-1

    emb_w = tensors["embeddings.word_embeddings.weight"].astype(np.float32)
    if qmode != "fp32":
        mx = float(np.max(np.abs(emb_w)))
        sq = max(1, int(round((mx / 127.0) * 16777216.0))) / 16777216.0
        x_emb = np.clip(np.round(emb_w[token_ids] / sq), -127, 127) * sq
    else:
        x_emb = emb_w[token_ids]

    ep = dequant_linear_sim(tensors["embeddings.embed_proj.weight"].astype(np.float32), "int8" if qmode != "fp32" else "fp32")
    x = x_emb @ ep.T
    x = layernorm(x, tensors["embeddings.LayerNorm.weight"].astype(np.float32),
                  tensors["embeddings.LayerNorm.bias"].astype(np.float32))

    rel_w = tensors["encoder.rel_embeddings.weight"].astype(np.float32)
    if qmode != "fp32":
        rel_w = dequant_linear_sim(rel_w, "int8")
    rel_w = layernorm(rel_w, tensors["encoder.LayerNorm.weight"].astype(np.float32),
                      tensors["encoder.LayerNorm.bias"].astype(np.float32))

    pos = np.arange(n)
    rel = pos[:, None] - pos[None, :]
    bpos = make_log_bucket(rel, pb, max_pos)
    c2p_idx = np.clip(bpos + pb, 0, rel_w.shape[0] - 1)
    p2c_idx = np.clip(-bpos + pb, 0, rel_w.shape[0] - 1)
    scale = 1.0 / math.sqrt(hd * 3.0)

    for l in range(n_layers):
        p = f"encoder.layer.{l}"
        wq = dequant_linear_sim(tensors[f"{p}.attention.self.query_proj.weight"].astype(np.float32), qmode)
        bq = tensors[f"{p}.attention.self.query_proj.bias"].astype(np.float32)
        wk = dequant_linear_sim(tensors[f"{p}.attention.self.key_proj.weight"].astype(np.float32), qmode)
        bk = tensors[f"{p}.attention.self.key_proj.bias"].astype(np.float32)
        wv = dequant_linear_sim(tensors[f"{p}.attention.self.value_proj.weight"].astype(np.float32), qmode)
        bv = tensors[f"{p}.attention.self.value_proj.bias"].astype(np.float32)
        wo = dequant_linear_sim(tensors[f"{p}.attention.output.dense.weight"].astype(np.float32), qmode)
        bo = tensors[f"{p}.attention.output.dense.bias"].astype(np.float32)

        q = (x @ wq.T + bq).reshape(n, n_heads, hd).transpose(1, 0, 2)
        k = (x @ wk.T + bk).reshape(n, n_heads, hd).transpose(1, 0, 2)
        v = (x @ wv.T + bv).reshape(n, n_heads, hd).transpose(1, 0, 2)
        # share_att_key=True: project rel_emb with k and q weights
        rk = (rel_w @ wk.T + bk).reshape(-1, n_heads, hd).transpose(1, 0, 2)
        rq = (rel_w @ wq.T + bq).reshape(-1, n_heads, hd).transpose(1, 0, 2)

        scores = (q @ k.transpose(0, 2, 1)) * scale
        c2p_all = (q @ rk.transpose(0, 2, 1)) * scale
        p2c_all = (k @ rq.transpose(0, 2, 1)) * scale
        for i in range(n):
            for j in range(n):
                scores[:, i, j] += c2p_all[:, i, c2p_idx[i, j]]
                scores[:, i, j] += p2c_all[:, j, p2c_idx[i, j]]
        att = softmax(scores)
        ctx = (att @ v).transpose(1, 0, 2).reshape(n, hdim)
        x = layernorm(x + ctx @ wo.T + bo,
                      tensors[f"{p}.attention.output.LayerNorm.weight"].astype(np.float32),
                      tensors[f"{p}.attention.output.LayerNorm.bias"].astype(np.float32))

        wu = dequant_linear_sim(tensors[f"{p}.intermediate.dense.weight"].astype(np.float32), qmode)
        bu = tensors[f"{p}.intermediate.dense.bias"].astype(np.float32)
        wd = dequant_linear_sim(tensors[f"{p}.output.dense.weight"].astype(np.float32), qmode)
        bd = tensors[f"{p}.output.dense.bias"].astype(np.float32)
        h = gelu(x @ wu.T + bu)
        x = layernorm(x + h @ wd.T + bd,
                      tensors[f"{p}.output.LayerNorm.weight"].astype(np.float32),
                      tensors[f"{p}.output.LayerNorm.bias"].astype(np.float32))
    return x.mean(axis=0)
