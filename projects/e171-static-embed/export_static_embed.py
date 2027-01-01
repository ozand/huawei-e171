#!/usr/bin/env python3
"""Export Model2Vec / Potion safetensors into EEMB v1 + ESLT v1 (zero-RAM pread()).

Pure Python stdlib (no torch/numpy/safetensors required).
Usage:
  export_static_embed.py <model_dir> <out_prefix> --dim 128 --ru 8000 --en 8000
"""
import argparse
import json
import os
import struct

EEMB_MAGIC = 0x45454D42  # "EEMB" (shared with ADR-005 e171-edgecoder)
ESLT_MAGIC = 0x45534C54  # "ESLT" sorted (fnv1a_32, row_id) table
SPIECE_SP = "\u2581"


def fnv1a_32(s: str) -> int:
    h = 0x811C9DC5
    for b in s.encode("utf-8"):
        h ^= b
        h = (h * 0x01000193) & 0xFFFFFFFF
    return h


def is_ru_tok(tok: str) -> bool:
    t = tok.replace(SPIECE_SP, "")
    if not t:
        return False
    has_ru = False
    for c in t:
        o = ord(c)
        if (0x0410 <= o <= 0x044F) or c in "ёЁ":
            has_ru = True
        elif o < 128 or c in "-_'":
            pass
        else:
            return False
    return has_ru


def is_en_tok(tok: str) -> bool:
    t = tok.replace(SPIECE_SP, "")
    if not t:
        return False
    return all(ord(c) < 128 for c in t) and any(c.isalnum() for c in t)


def select_tokens(vocab, ru_limit: int, en_limit: int):
    """Select lowercase-deduped top RU & EN tokens from BGE-M3 + extra vocab."""
    seen_hash = {}
    chosen = []  # (orig_id, norm_tok)
    ru_cnt = 0
    en_cnt = 0
    collisions = 0
    # Pass 1: pure BGE-M3 ordered by frequency (<250002), then pass 2: extra words
    order = sorted(range(min(250002, len(vocab))), key=lambda i: -float(vocab[i][1]))
    if len(vocab) > 250002:
        order.extend(range(250002, len(vocab)))
    for i in order:
        if ru_cnt >= ru_limit and en_cnt >= en_limit:
            break
        raw_t = vocab[i][0]
        if raw_t.startswith("[") and raw_t.endswith("]"):
            continue
        is_ru = is_ru_tok(raw_t)
        is_en = (not is_ru) and is_en_tok(raw_t)
        if is_ru and ru_cnt >= ru_limit:
            continue
        if is_en and en_cnt >= en_limit:
            continue
        if not is_ru and not is_en:
            continue
        norm = raw_t.lower().replace("ё", "е")
        h = fnv1a_32(norm)
        if h in seen_hash:
            collisions += (seen_hash[h] != norm)
            continue
        seen_hash[h] = norm
        chosen.append((i, h))
        if is_ru:
            ru_cnt += 1
        else:
            en_cnt += 1
    return chosen, ru_cnt, en_cnt, collisions


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("model_dir")
    ap.add_argument("out_prefix")
    ap.add_argument("--dim", type=int, default=128)
    ap.add_argument("--ru", type=int, default=8000)
    ap.add_argument("--en", type=int, default=8000)
    args = ap.parse_args()

    tok_path = os.path.join(args.model_dir, "tokenizer.json")
    sf_path = os.path.join(args.model_dir, "model.safetensors")
    vocab = json.load(open(tok_path, encoding="utf-8"))["model"]["vocab"]
    chosen, ru_cnt, en_cnt, cols = select_tokens(vocab, args.ru, args.en)
    n_vocab = len(chosen)
    dim = args.dim
    stride = (dim + 3) & ~3

    with open(sf_path, "rb") as sf:
        hlen = struct.unpack("<Q", sf.read(8))[0]
        hdr = json.loads(sf.read(hlen))
        meta = hdr["embeddings"]
        orig_vocab, orig_dim = meta["shape"]
        assert 1 <= dim <= orig_dim, f"dim={dim} > orig_dim={orig_dim}"
        base_off = 8 + hlen + meta["data_offsets"][0]
        # Pass 1: estimate robust clip scale (99.9th percentile abs value)
        sample_abs = []
        step = max(1, n_vocab // 1000)
        for idx in range(0, n_vocab, step):
            oi = chosen[idx][0]
            sf.seek(base_off + oi * orig_dim * 4)
            vals = struct.unpack(f"<{dim}f", sf.read(dim * 4))
            sample_abs.extend(abs(v) for v in vals)
        sample_abs.sort()
        clip = sample_abs[min(len(sample_abs) - 1, int(len(sample_abs) * 0.999))]
        if clip < 1e-6:
            clip = 1.0
        scale = clip / 127.0
        scale_q24 = max(1, int(round(scale * (1 << 24))))
        inv_s = 127.0 / clip

        os.makedirs(os.path.dirname(args.out_prefix) or ".", exist_ok=True)
        eemb_p = args.out_prefix + ".eemb"
        htbl_p = args.out_prefix + ".htbl"
        pad = b"\x00" * (stride - dim)
        with open(eemb_p, "wb") as ef:
            ef.write(struct.pack("<4I", EEMB_MAGIC, n_vocab, dim, scale_q24))
            for oi, _ in chosen:
                sf.seek(base_off + oi * orig_dim * 4)
                vals = struct.unpack(f"<{dim}f", sf.read(dim * 4))
                row = bytearray(dim)
                for j, v in enumerate(vals):
                    q = int(round(v * inv_s))
                    row[j] = (127 if q > 127 else (-127 if q < -127 else q)) & 0xFF
                ef.write(row)
                if pad:
                    ef.write(pad)

    pairs = sorted((h, row_id) for row_id, (_, h) in enumerate(chosen))
    with open(htbl_p, "wb") as hf:
        hf.write(struct.pack("<4I", ESLT_MAGIC, len(pairs), 0, 0))
        for h, rid in pairs:
            hf.write(struct.pack("<2I", h, rid))

    print(
        f"EXPORT_OK vocab={n_vocab} (ru={ru_cnt} en={en_cnt} cols={cols}) "
        f"dim={dim} clip={clip:.4f} scale_q24={scale_q24} "
        f"eemb={os.path.getsize(eemb_p)}B htbl={os.path.getsize(htbl_p)}B"
    )


if __name__ == "__main__":
    main()
