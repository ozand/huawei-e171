#!/usr/bin/env python3
"""Build a 100% domain-agnostic EQMD v1 index (zero A-Parser synonyms!)
combining BM25F (RU/EN stem + char 4-grams) with e171-static-embed INT8 vectors.
"""
import hashlib
import math
import os
import re
import struct
import subprocess
import sys

EQMD_MAGIC = 0x45514D44
EQMD_VERSION = 1
RU_SFX = ("ами", "ями", "ого", "ему", "ыми", "ими", "ить", "ать", "ешь", "ишь",
          "тся", "ая", "яя", "ое", "ее", "ые", "ие", "ов", "ев", "ей", "ам",
          "ям", "ах", "ях", "ом", "ем", "ой", "ы", "и", "а", "я", "у", "ю", "е", "о")
EN_SFX = ("ing", "ers", "ed", "es", "s")


def fnv1a_32(s: str) -> int:
    h = 0x811C9DC5
    for b in s.encode("utf-8"):
        h ^= b
        h = (h * 0x01000193) & 0xFFFFFFFF
    return h


def tokenize(s: str) -> list[str]:
    return [t for t in re.findall(r"[a-zA-Z0-9_\u0400-\u04ff]+", s.lower().replace("ё", "е")) if len(t) >= 2]


def stem_tok(t: str) -> str:
    sfx_list = RU_SFX if any("\u0400" <= c <= "\u04ff" for c in t) else EN_SFX
    for sfx in sfx_list:
        if t.endswith(sfx) and len(t) - len(sfx) >= 3:
            return t[: -len(sfx)]
    return t


def expand_no_syn(tok: str) -> list[tuple[int, float]]:
    st = stem_tok(tok)
    out = [(fnv1a_32(tok), 1.0), (fnv1a_32(st) ^ 0x55550001, 0.85)]
    if len(tok) >= 4:
        for i in range(len(tok) - 3):
            out.append((fnv1a_32(tok[i : i + 4]) ^ 0xA5A50001, 0.25))
    return out


def q16_to_i8(vals: list[int]) -> bytes:
    nrm = max(1, math.isqrt(sum(v * v for v in vals)))
    dim = len(vals)
    stride = (dim + 3) & ~3
    b = bytearray(stride)
    for j, v in enumerate(vals):
        q = int(v * 127 / nrm)
        b[j] = (127 if q > 127 else (-127 if q < -127 else q)) & 0xFF
    return bytes(b)


def main():
    if len(sys.argv) < 6:
        print("Usage: build_docs_qmdx.py <corpus.tsv> <semb_bin> <m.eemb> <m.htbl> <out.qmdx>")
        return 2
    corp_p, semb_bin, eemb_p, htbl_p, out_p = sys.argv[1:6]
    docs = []
    for line in open(corp_p, encoding="utf-8"):
        p = line.rstrip("\r\n").split("\t", 1)
        if len(p) == 2:
            docs.append((p[0], p[1]))
    n = len(docs)
    k1, b = 1.5, 0.75
    tf_docs, dls, df = [], [], {}
    for did, txt in docs:
        tf: dict[int, float] = {}
        t_id = tokenize(did.replace("-", " "))
        t_bd = tokenize(txt)
        for fw, toks in ((2.5, t_id), (1.0, t_bd)):
            for t in toks:
                for h, wt in expand_no_syn(t):
                    tf[h] = tf.get(h, 0.0) + fw * wt
        tf_docs.append(tf)
        dls.append(len(t_id) + len(t_bd))
        for h in tf:
            df[h] = df.get(h, 0) + 1
    avgdl = sum(dls) / max(1, n)
    inv: dict[int, list[tuple[int, int]]] = {}
    for di, tf in enumerate(tf_docs):
        for h, wtf in tf.items():
            idf = math.log(1.0 + (n - df[h] + 0.5) / (df[h] + 0.5))
            sc = idf * (wtf * (k1 + 1.0)) / (wtf + k1 * (1.0 - b + b * dls[di] / max(1.0, avgdl)))
            inv.setdefault(h, []).append((di, max(1, int(round(sc * 65536.0)))))
    sh = sorted(inv.keys())
    term_b, post_b, pidx = bytearray(), bytearray(), 0
    for h in sh:
        pl = inv[h]
        term_b += struct.pack("<3I", h, pidx, len(pl))
        for di, sc in pl:
            post_b += struct.pack("<2I", di, sc)
        pidx += len(pl)
    vecs = []
    for did, txt in docs:
        out = subprocess.check_output([semb_bin, "--embed", eemb_p, htbl_p, f"{did} {txt}"]).decode("utf-8")
        vals = [int(x) for x in out.split("|VEC=", 1)[1].strip().split(",")]
        vecs.append(q16_to_i8(vals))
    vec_dim = len(vals)
    vec_blob = b"".join(vecs)
    hdr_sz, doc_sz = 32, n * 88
    post_off = hdr_sz + doc_sz + len(term_b)
    vec_off = post_off + len(post_b)
    body_off = vec_off + len(vec_blob)
    doc_b, body_b, cur = bytearray(), bytearray(), body_off
    for did, txt in docs:
        bb = txt.encode("utf-8")
        short_id = hashlib.sha1(did.encode("utf-8")).hexdigest()[:6]
        doc_b += short_id.encode("ascii").ljust(12, b"\x00") + did.encode("utf-8")[:31].ljust(32, b"\x00") + b"docs".ljust(36, b"\x00") + struct.pack("<2I", cur, len(bb))
        body_b += bb; cur += len(bb)
    with open(out_p, "wb") as f:
        f.write(struct.pack("<8I", EQMD_MAGIC, EQMD_VERSION, n, vec_dim, len(sh), pidx, post_off, vec_off))
        f.write(doc_b); f.write(term_b); f.write(post_b); f.write(vec_blob); f.write(body_b)
    print(f"DOCS_QMDX_OK docs={n} terms={len(sh)} postings={pidx} vec_dim={vec_dim} bytes={os.path.getsize(out_p)}")


if __name__ == "__main__":
    raise SystemExit(main())
