#!/usr/bin/env python3
"""Build EQMD v1 mini-QMD index (BM25 Q16.16 + INT8 EdgeCoder vec + context + #docid).

Inspired by tobi/qmd v2.9.0; zero-float, 4-byte aligned, pread()-friendly for Huawei E171.
"""

import hashlib
import json
import math
import os
import re
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "e171-edgecoder"))
sys.path.insert(0, os.path.join(HERE, "..", "e171-tool-cascade"))

EQMD_MAGIC = 0x45514D44  # "EQMD"
EQMD_VERSION = 1

DOMAIN_CTX = {
    "server": "server: health, info, update, restart",
    "config": "config: global and advanced settings",
    "requests": "requests: run single or batch parse",
    "parserTest": "parserTest: live parser debugging",
    "templates": "templates: render test & helpers",
    "tasks": "tasks: queue, control, results, logs",
    "parsers": "parsers: list, info, accounts, scripts",
    "presets": "presets: saved configs & categories",
    "proxies": "proxies: pool & checker presets",
    "scheduler": "scheduler: recurring cron tasks",
    "files": "files: queries & results storage",
}

TOK_RE = re.compile(r"[A-Za-zА-Яа-яЁё0-9_]+")


def fnv1a_32(s: str) -> int:
    h = 0x811C9DC5
    for b in s.lower().encode("utf-8"):
        h ^= b
        h = (h * 0x01000193) & 0xFFFFFFFF
    return h


def tokenize(text: str) -> list[str]:
    # Split camelCase/dots too so "tasks.getResultsLink" yields "tasks", "get", "results", "link"
    s = re.sub(r"([a-z])([A-Z])", r"\1 \2", text)
    return [t.lower() for t in TOK_RE.findall(s) if len(t) >= 2]


def quantize_l2_i8(vec: list[float]) -> bytes:
    nrm = math.sqrt(sum(x * x for x in vec)) + 1e-12
    q = [max(-127, min(127, int(round((x / nrm) * 127.0)))) for x in vec]
    pad = (4 - (len(q) % 4)) % 4
    q.extend([0] * pad)
    return struct.pack(f"<{len(q)}b", *q)


def build_eqmd(docs: list[dict], out_path: str, vec_dim: int = 0, vecs_i8: list[bytes] | None = None) -> dict:
    """docs: list of {action, domain, ctx, index_text, body}."""
    n = len(docs)
    tok_lists = [tokenize(d["index_text"]) for d in docs]
    avgdl = sum(len(tl) for tl in tok_lists) / max(1, n)
    k1, b = 1.5, 0.75

    # Build inverted index keyed by FNV-1a uint32 hash (exact match with C)
    inv: dict[int, list[tuple[int, int]]] = {}
    df: dict[int, int] = {}
    tf_docs: list[dict[int, int]] = []
    for di, tl in enumerate(tok_lists):
        tf: dict[int, int] = {}
        for t in tl:
            h = fnv1a_32(t)
            tf[h] = tf.get(h, 0) + 1
        tf_docs.append(tf)
        for h in tf:
            df[h] = df.get(h, 0) + 1
    for di, tf in enumerate(tf_docs):
        dl = len(tok_lists[di])
        for h, cnt in tf.items():
            idf = math.log(1.0 + (n - df[h] + 0.5) / (df[h] + 0.5))
            score = idf * (cnt * (k1 + 1.0)) / (cnt + k1 * (1.0 - b + b * dl / max(1.0, avgdl)))
            inv.setdefault(h, []).append((di, max(1, int(round(score * 65536.0)))))

    sorted_hashes = sorted(inv.keys())
    term_bytes = bytearray()
    post_bytes = bytearray()
    post_idx = 0
    for h in sorted_hashes:
        plist = inv[h]
        term_bytes += struct.pack("<3I", h, post_idx, len(plist))
        for di, sc in plist:
            post_bytes += struct.pack("<2I", di, sc)
        post_idx += len(plist)

    hdr_sz = 32
    doc_table_sz = n * 88
    term_off = hdr_sz + doc_table_sz
    post_off = term_off + len(term_bytes)
    vec_off = post_off + len(post_bytes)
    vec_blob = b"".join(vecs_i8) if (vec_dim > 0 and vecs_i8) else b""
    body_off = vec_off + len(vec_blob)

    doc_entries = bytearray()
    body_blob = bytearray()
    cur_boff = body_off
    for d in docs:
        did = hashlib.sha1(d["action"].encode("utf-8")).hexdigest()[:6]
        did_b = did.encode("ascii")[:11].ljust(12, b"\x00")
        act_b = d["action"].encode("utf-8")[:31].ljust(32, b"\x00")
        ctx_b = d["ctx"].encode("utf-8")[:35].ljust(36, b"\x00")
        bb = d["body"].encode("utf-8")
        doc_entries += did_b + act_b + ctx_b + struct.pack("<2I", cur_boff, len(bb))
        body_blob += bb
        cur_boff += len(bb)

    with open(out_path, "wb") as f:
        f.write(struct.pack("<8I", EQMD_MAGIC, EQMD_VERSION, n, vec_dim,
                            len(sorted_hashes), post_idx, post_off, vec_off))
        f.write(doc_entries)
        f.write(term_bytes)
        f.write(post_bytes)
        f.write(vec_blob)
        f.write(body_blob)
        sz = f.tell()
    return {"docs": n, "terms": len(sorted_hashes), "postings": post_idx, "vec_dim": vec_dim, "bytes": sz}


def build_aparser_docs(openapi_path: str) -> list[dict]:
    import build_aparser_56 as B56
    data = json.load(open(openapi_path, encoding="utf-8"))
    props_by_act: dict[str, dict] = {}
    schemas = data.get("components", {}).get("schemas", {})
    for sc in schemas.values():
        if isinstance(sc, dict):
            act = (sc.get("properties") or {}).get("action", {}).get("const")
            if act:
                props_by_act[act] = sc.get("properties") or {}
    # Fallback: read from paths['/API/v2'] examples if present
    docs = []
    for act in sorted(B56.ALL_56_PHRASES.keys()):
        dom = act.split(".", 1)[0]
        ctx = DOMAIN_CTX.get(dom, f"{dom}: A-Parser API")
        phrases = " ".join(B56.ALL_56_PHRASES[act])
        props = props_by_act.get(act, {})
        ex = (props.get("data") or {}).get("example") if isinstance(props.get("data"), dict) else None
        keys = list(ex.keys()) if isinstance(ex, dict) else []
        ex_s = json.dumps(ex, ensure_ascii=False, separators=(",", ":")) if ex is not None else "{}"
        body = f"POST /API/v2 | {ctx}\naction={act} | keys={','.join(keys) or 'none'}\nexample={ex_s}\naliases={phrases}\n"
        index_text = f"{act} {dom} {' '.join(keys)} {phrases}"
        docs.append({"action": act, "domain": dom, "ctx": ctx, "index_text": index_text, "body": body})
    return docs


def main():
    openapi_path = sys.argv[1] if len(sys.argv) > 1 else r"T:\tmp\e171-aparser\openapi.json"
    out_path = sys.argv[2] if len(sys.argv) > 2 else r"T:\tmp\e171-mini-qmd\aparser56.qmdx"
    ec_vec_json = sys.argv[3] if len(sys.argv) > 3 else ""
    os.makedirs(os.path.dirname(out_path) or ".", exist_ok=True)
    docs = build_aparser_docs(openapi_path)
    vec_dim = 0
    vecs_i8 = None
    if ec_vec_json and os.path.exists(ec_vec_json):
        vmap = json.load(open(ec_vec_json, encoding="utf-8"))
        first = next(iter(vmap.values()))
        vec_dim = len(first)
        vecs_i8 = [quantize_l2_i8(vmap[d["action"]]) for d in docs]
    info = build_eqmd(docs, out_path, vec_dim=vec_dim, vecs_i8=vecs_i8)
    print("EQMD_OK", json.dumps(info), "->", out_path)


if __name__ == "__main__":
    main()
