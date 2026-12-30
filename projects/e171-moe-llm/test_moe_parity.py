#!/usr/bin/env python3
"""Stdlib-only exporter & Python<->C parity test for e171_moe (INT8 + BitNet)."""

import math
import random
import struct
import subprocess
import sys

EMOE_MAGIC = 0x454D4F45
EEMB_MAGIC = 0x45454D42
VERSION = 1
MODE_INT8 = 0
MODE_BITNET = 1
MODE_BITNET_T5 = 2


def clamp_i32(v: int) -> int:
    return max(-2147483648, min(2147483647, v))


def clamp_i8(v: int) -> int:
    return max(-127, min(127, v))


def c_div(a: int, b: int) -> int:
    return int(a / b) if (a >= 0) == (b >= 0) else -int(abs(a) // abs(b))


def isqrt_u64(n: int) -> int:
    return math.isqrt(n)


def mul_q16_pair(acc: int, row_sc: int, x_sc: int) -> int:
    t = acc * x_sc
    hi = t >> 16
    lo = t & 0xFFFF
    return clamp_i32(hi * row_sc + ((lo * row_sc) >> 16))


def exp_neg_q16(x_q16: int) -> int:
    if x_q16 >= 0:
        return 65536
    if x_q16 <= -10 * 65536:
        return 0
    y = (x_q16 * 94548) >> 16
    k = (-y) >> 16
    f = (-y) & 0xFFFF
    if k >= 16:
        return 0
    term = 45426 - ((f * 15743) >> 16)
    frac = 65536 - ((f * term) >> 16)
    return max(0, frac) >> k


def silu_q16(x: int) -> int:
    if x <= -8 * 65536:
        return 0
    if x >= 8 * 65536:
        return x
    if x >= 0:
        e = exp_neg_q16(-x)
        sig = (65536 * 65536) // (65536 + e)
    else:
        e = exp_neg_q16(x)
        sig = (e * 65536) // (65536 + e)
    return clamp_i32((x * sig) >> 16)


def softmax_q16(xs: list[int]) -> list[int]:
    mx = max(xs)
    es = [exp_neg_q16(v - mx) for v in xs]
    s = sum(es)
    if s <= 0:
        return [65536 // len(xs)] * len(xs)
    return [(e * 65536) // s for e in es]


def pack_linear(in_dim: int, out_dim: int, mode: int, rows, row_scales):
    buf = bytearray()
    if mode == MODE_BITNET_T5:
        stride = (((in_dim + 4) // 5) + 3) & ~3
    elif mode == MODE_BITNET:
        stride = ((in_dim + 15) & ~15) // 4
    else:
        stride = (in_dim + 3) & ~3
    buf += struct.pack("<4I", in_dim, out_dim, mode, stride)
    buf += struct.pack(f"<{out_dim}i", *row_scales)
    for r in rows:
        row_b = bytearray(stride)
        if mode == MODE_BITNET_T5:
            n_groups = (in_dim + 4) // 5
            for g in range(n_groups):
                b, mult = 0, 1
                for k in range(5):
                    idx = g * 5 + k
                    d = (r[idx] + 1) if idx < in_dim else 1
                    b += d * mult
                    mult *= 3
                row_b[g] = b
        elif mode == MODE_BITNET:
            for i, w in enumerate(r):
                enc = 3 if w == -1 else (1 if w == 1 else 0)
                row_b[i // 4] |= enc << ((i % 4) * 2)
        else:
            for i, w in enumerate(r):
                row_b[i] = w & 0xFF
        buf += row_b
    return bytes(buf)


def pack_norm(scale_q16: int, w: list[int]) -> bytes:
    pad = (len(w) + 3) & ~3
    b = bytearray(4 + pad)
    struct.pack_into("<i", b, 0, scale_q16)
    for i, v in enumerate(w):
        b[4 + i] = v & 0xFF
    return bytes(b)


def make_rand_model(rng: random.Random, mode: int, ext_emb: int, tied: int,
                    dim=14, hdim=13, n_layers=2, loops=2, n_h=2, n_kvh=1,
                    n_exp=3, vocab=12, max_seq=8):
    kv_dim = (dim // n_h) * n_kvh
    def rand_norm():
        return (rng.randint(20000, 70000), [rng.randint(-40, 40) for _ in range(dim)])
    def rand_lin(in_d, out_d, m):
        sc = [rng.randint(200, 8000) for _ in range(out_d)]
        if m in (MODE_BITNET, MODE_BITNET_T5):
            rows = [[rng.choice([-1, 0, 1]) for _ in range(in_d)] for _ in range(out_d)]
        else:
            rows = [[rng.randint(-40, 40) for _ in range(in_d)] for _ in range(out_d)]
        return {"in": in_d, "out": out_d, "mode": m, "sc": sc, "rows": rows}
    emb_sc = rng.randint(200, 2000)
    emb = [[rng.randint(-40, 40) for _ in range(dim)] for _ in range(vocab)]
    lm_head = None if tied else rand_lin(dim, vocab, MODE_INT8)
    layers = []
    for _ in range(n_layers):
        layers.append({
            "attn_norm": rand_norm(),
            "wq": rand_lin(dim, dim, mode),
            "wk": rand_lin(dim, kv_dim, mode),
            "wv": rand_lin(dim, kv_dim, mode),
            "wo": rand_lin(dim, dim, mode),
            "ffn_norm": rand_norm(),
            "router": rand_lin(dim, n_exp, MODE_INT8),
            "experts": [{
                "w1": rand_lin(dim, hdim, mode),
                "w2": rand_lin(hdim, dim, mode),
                "w3": rand_lin(dim, hdim, mode),
            } for _ in range(n_exp)],
        })
    return {
        "cfg": (EMOE_MAGIC, VERSION, mode, ext_emb, dim, hdim, n_layers, loops,
                n_h, n_kvh, n_exp, 1, vocab, max_seq, tied, 0),
        "emb_sc": emb_sc, "emb": emb, "lm_head": lm_head,
        "layers": layers, "final_norm": rand_norm(),
    }


def write_model(m, model_path: str, emb_path: str | None) -> None:
    cfg = m["cfg"]
    ext_emb, dim, vocab, tied = cfg[3], cfg[4], cfg[12], cfg[14]
    row_st = (dim + 3) & ~3
    with open(model_path, "wb") as f:
        f.write(struct.pack("<16I", *cfg))
        if not ext_emb:
            f.write(struct.pack("<i", m["emb_sc"]))
            for row in m["emb"]:
                rb = bytearray(row_st)
                for i, v in enumerate(row):
                    rb[i] = v & 0xFF
                f.write(rb)
        if not tied:
            lh = m["lm_head"]
            f.write(pack_linear(lh["in"], lh["out"], lh["mode"], lh["rows"], lh["sc"]))
        for lw in m["layers"]:
            f.write(pack_norm(*lw["attn_norm"]))
            for k in ("wq", "wk", "wv", "wo"):
                ln = lw[k]
                f.write(pack_linear(ln["in"], ln["out"], ln["mode"], ln["rows"], ln["sc"]))
            f.write(pack_norm(*lw["ffn_norm"]))
            rt = lw["router"]
            f.write(pack_linear(rt["in"], rt["out"], rt["mode"], rt["rows"], rt["sc"]))
            for ex in lw["experts"]:
                for k in ("w1", "w2", "w3"):
                    ln = ex[k]
                    f.write(pack_linear(ln["in"], ln["out"], ln["mode"], ln["rows"], ln["sc"]))
        f.write(pack_norm(*m["final_norm"]))
    if ext_emb and emb_path:
        with open(emb_path, "wb") as ef:
            ef.write(struct.pack("<4I", EEMB_MAGIC, vocab, dim, m["emb_sc"] & 0xFFFFFFFF))
            for row in m["emb"]:
                rb = bytearray(row_st)
                for i, v in enumerate(row):
                    rb[i] = v & 0xFF
                ef.write(rb)


def rmsnorm_q16(x: list[int], norm) -> list[int]:
    sc, w = norm
    dim = len(x)
    sum_sq = sum((v >> 8) * (v >> 8) for v in x)
    mean_sq = (sum_sq // dim) + 1
    rms = max(1, isqrt_u64(mean_sq))
    out = []
    for i in range(dim):
        n = c_div(x[i] << 8, rms)
        out.append(clamp_i32((n * w[i] * sc) >> 16))
    return out


def quantize_act(x: list[int]) -> tuple[list[int], int]:
    mx = max(abs(v) for v in x)
    if mx == 0:
        return [0] * len(x), 0
    sc = max(1, (mx + 126) // 127)
    return [clamp_i8(c_div(v, sc)) for v in x], clamp_i32(sc)


def matmul_lin(xq: list[int], xs: int, ln) -> list[int]:
    out = []
    for r_idx, row in enumerate(ln["rows"]):
        acc = sum(w * a for w, a in zip(row, xq))
        out.append(mul_q16_pair(acc, ln["sc"][r_idx], xs))
    return out


def py_forward(m, tokens: list[int]) -> list[int]:
    cfg = m["cfg"]
    dim, n_h, n_kvh, loops, max_seq = cfg[4], cfg[8], cfg[9], cfg[7], cfg[13]
    n_layers, tied = cfg[6], cfg[14]
    hdim = dim // n_h
    kv_mul = n_h // n_kvh
    inv_sqrt = 65536 // isqrt_u64(hdim)
    total_steps = n_layers * loops
    k_cache = [[None] * max_seq for _ in range(total_steps)]
    v_cache = [[None] * max_seq for _ in range(total_steps)]

    logits = []
    for pos, tok in enumerate(tokens):
        x = [clamp_i32(w * m["emb_sc"]) for w in m["emb"][tok]]
        step = 0
        for l in range(n_layers):
            lw = m["layers"][l]
            for _ in range(loops):
                xb = rmsnorm_q16(x, lw["attn_norm"])
                xq, xs = quantize_act(xb)
                q = matmul_lin(xq, xs, lw["wq"])
                k = matmul_lin(xq, xs, lw["wk"])
                v = matmul_lin(xq, xs, lw["wv"])
                k_cache[step][pos] = k
                v_cache[step][pos] = v
                att_out = [0] * dim
                for h in range(n_h):
                    kvh = h // kv_mul
                    scores = []
                    for t in range(pos + 1):
                        dot = sum((q[h * hdim + i] * k_cache[step][t][kvh * hdim + i]) >> 16 for i in range(hdim))
                        scores.append(clamp_i32((dot * inv_sqrt) >> 16))
                    probs = softmax_q16(scores)
                    for t in range(pos + 1):
                        a = probs[t]
                        for i in range(hdim):
                            idx = h * hdim + i
                            att_out[idx] = clamp_i32(att_out[idx] + ((a * v_cache[step][t][kvh * hdim + i]) >> 16))
                xq, xs = quantize_act(att_out)
                xb2 = matmul_lin(xq, xs, lw["wo"])
                x = [clamp_i32(a + b) for a, b in zip(x, xb2)]
                xb = rmsnorm_q16(x, lw["ffn_norm"])
                xq, xs = quantize_act(xb)
                rlog = matmul_lin(xq, xs, lw["router"])
                best_e = max(range(len(rlog)), key=lambda i: rlog[i])
                ex = lw["experts"][best_e]
                hb = matmul_lin(xq, xs, ex["w1"])
                hb2 = matmul_lin(xq, xs, ex["w3"])
                hb = [clamp_i32((silu_q16(a) * b) >> 16) for a, b in zip(hb, hb2)]
                hq, hs = quantize_act(hb)
                xb2 = matmul_lin(hq, hs, ex["w2"])
                x = [clamp_i32(a + b) for a, b in zip(x, xb2)]
                step += 1
        xb = rmsnorm_q16(x, m["final_norm"])
        xq, xs = quantize_act(xb)
        if tied:
            logits = [mul_q16_pair(sum(w * a for w, a in zip(row, xq)), m["emb_sc"], xs) for row in m["emb"]]
        else:
            logits = matmul_lin(xq, xs, m["lm_head"])
    return logits


def run_case(c_bin: str, label: str, mode: int, ext_emb: int, tied: int, seed: int, **kw):
    rng = random.Random(seed)
    m = make_rand_model(rng, mode, ext_emb, tied, **kw)
    mp = f"/tmp/e171_moe_{label}.bin"
    ep = f"/tmp/e171_moe_{label}.emb" if ext_emb else "-"
    write_model(m, mp, None if not ext_emb else ep)
    toks = [1, 5, 3, 9]
    py_logits = py_forward(m, toks)
    py_next = max(range(len(py_logits)), key=lambda i: py_logits[i])
    out = subprocess.check_output([c_bin, mp, ep, ",".join(map(str, toks))], text=True).strip()
    next_part, log_part = out.split("|")
    c_next = int(next_part.split("=")[1])
    c_logits = [int(v) for v in log_part.split("=")[1].split(",")]
    max_diff = max(abs(a - b) for a, b in zip(py_logits, c_logits))
    assert c_next == py_next and max_diff == 0, f"{label} FAIL: next {py_next} vs {c_next}, max_diff={max_diff}\npy={py_logits}\nc ={c_logits}"
    print(f"PARITY_OK case={label} next={c_next} max_diff={max_diff}")


if __name__ == "__main__":
    if len(sys.argv) != 2:
        print("Usage: test_moe_parity.py <e171_moe_bin>", file=sys.stderr)
        sys.exit(2)
    run_case(sys.argv[1], "int8_tied_loop2", MODE_INT8, 0, 1, 42)
    run_case(sys.argv[1], "bitnet_ext_emb_loop2", MODE_BITNET, 1, 0, 1337)
    # Multi-tile (>64 in_dim) & odd dimensions to exercise T-MAC LUT + tail + packed tied head
    run_case(sys.argv[1], "bitnet_tmac_multitile", MODE_BITNET, 1, 0, 2026,
             dim=70, hdim=73, n_layers=2, loops=1, n_h=2, n_kvh=1, n_exp=3, vocab=20, max_seq=8)
    run_case(sys.argv[1], "int8_tied_packed_wide", MODE_INT8, 0, 1, 777,
             dim=70, hdim=73, n_layers=2, loops=1, n_h=2, n_kvh=1, n_exp=3, vocab=20, max_seq=8)
    # Base-3 (5 trits/byte) small fallback + multi-tile (>80 in_dim) odd dims
    run_case(sys.argv[1], "bitnet_t5_small", MODE_BITNET_T5, 0, 1, 55,
             dim=14, hdim=13, n_layers=2, loops=2, n_h=2, n_kvh=1, n_exp=3, vocab=12, max_seq=8)
    run_case(sys.argv[1], "bitnet_t5_multitile", MODE_BITNET_T5, 1, 0, 909,
             dim=86, hdim=83, n_layers=2, loops=1, n_h=2, n_kvh=1, n_exp=3, vocab=20, max_seq=8)
