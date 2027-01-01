#!/usr/bin/env python3
"""Build EQMD v1 mini-QMD v2 index (H2.1/H2.2/H2.3).

Adds lightweight RU/EN suffix stemming, salted char 4-gram fallback, static
domain bilingual synonyms (no hard_16/hard_40 leak), BM25F field boost
(action x2.5, body/phrases x1.0), and optional custom INT8 vectors.
"""

import hashlib
import json
import math
import os
import re
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "e171-tool-cascade"))
import build_mini_qmd as BM

# Standard bilingual dev synonyms (independent of hard_16 / hard_40!)
SYN_GROUPS = [
    ("task", "tasks", "job", "jobs", "задач", "таск", "задан"),
    ("proxy", "proxies", "прокси", "прокс"),
    ("config", "cfg", "setting", "settings", "конфиг", "настройк", "параметр"),
    ("log", "logs", "logged", "лог", "логи", "журнал"),
    ("preset", "presets", "пресет", "шаблон"),
    ("template", "templates", "шаблон", "рендер", "render"),
    ("result", "results", "output", "результат", "итог", "вывод"),
    ("file", "files", "path", "файл", "путь"),
    ("schedule", "scheduler", "cron", "план", "расписан", "крон"),
    ("parser", "parsers", "парсер", "модул"),
    ("restart", "reboot", "перезапуст", "рестарт", "перезагруз"),
    ("delete", "remove", "clear", "wipe", "удал", "очист", "сброс", "убр"),
    ("ping", "status", "health", "alive", "пинг", "статус", "состоян", "доступ"),
    ("info", "version", "инфо", "верси", "сведен"),
    ("update", "upgrade", "обнов", "апгрейд"),
    ("pause", "stop", "resume", "start", "control", "пауз", "стоп", "запуст", "продолж", "управл"),
    ("list", "show", "get", "список", "покаж", "получ", "дай"),
    ("create", "new", "add", "созд", "добав", "нов"),
    ("rename", "переименов"),
    ("move", "перемест", "сдвин"),
    ("batch", "пакет", "групп"),
    ("checker", "чек", "проверк"),
    ("account", "accounts", "аккаунт", "учет"),
    ("link", "download", "url", "ссылк", "скач"),
    ("query", "queries", "запрос"),
    ("test", "debug", "тест", "отлад"),
    ("enable", "disable", "active", "включ", "выключ", "отключ", "актив"),
]

SYN_MAP: dict[str, list[str]] = {}
for grp in SYN_GROUPS:
    canon = grp[0]
    for tok in grp:
        SYN_MAP.setdefault(tok, []).append(canon)


RU_SFX = ("ами", "ями", "ого", "ему", "ыми", "ими", "ить", "ать", "ешь", "ишь",
          "тся", "ая", "яя", "ое", "ее", "ые", "ие", "ов", "ев", "ей", "ам",
          "ям", "ах", "ях", "ом", "ем", "ой", "ы", "и", "а", "я", "у", "ю", "е", "о")
EN_SFX = ("ing", "ers", "ed", "es", "s")


def stem_tok(tok: str) -> str:
    t = tok.lower().replace("ё", "е")
    is_ru = any("\u0400" <= c <= "\u04ff" for c in t)
    if is_ru:
        for sfx in RU_SFX:
            if t.endswith(sfx) and len(t) - len(sfx) >= 3:
                return t[: -len(sfx)]
    else:
        for sfx in EN_SFX:
            if t.endswith(sfx) and len(t) - len(sfx) >= 3:
                return t[: -len(sfx)]
    return t


def expand_term_hashes(tok: str) -> list[tuple[int, float]]:
    """Return (fnv1a_hash, weight) pairs: exact, stem, prefix-synonym, and salted 4-grams."""
    out: list[tuple[int, float]] = []
    low = tok.lower().replace("ё", "е")
    st = stem_tok(low)
    out.append((BM.fnv1a_32(low), 1.0))
    if st != low:
        out.append((BM.fnv1a_32(st) ^ 0x55550001, 0.85))
    else:
        out.append((BM.fnv1a_32(st) ^ 0x55550001, 0.85))
    # Synonym match by prefix (matches any Russian inflection without pymorphy!)
    for pref, canons in SYN_MAP.items():
        if low.startswith(pref) or st.startswith(pref):
            for c in canons:
                out.append((BM.fnv1a_32(c) ^ 0x33330001, 0.7))
    # Salted char 4-grams (catch typos & partial roots)
    if len(low) >= 4:
        for i in range(len(low) - 3):
            out.append((BM.fnv1a_32(low[i : i + 4]) ^ 0xA5A50001, 0.25))
    return out


def build_v2_index(out_path: str, cards_vec_json: str, syn_h_path: str) -> dict:
    import build_aparser_56 as B56
    cards_vec = json.load(open(cards_vec_json, encoding="utf-8"))
    actions = sorted(B56.ALL_56_PHRASES.keys())
    docs = []
    for act in actions:
        ph = B56.ALL_56_PHRASES[act]
        dom = act.split(".", 1)[0]
        ctx = BM.DOMAIN_CTX.get(dom, dom)
        act_toks = BM.tokenize(act.replace(".", " "))
        body_toks = BM.tokenize(" ".join(ph) + " " + ctx)
        body = f"{act}\n{ctx}\n" + " | ".join(ph[:3])
        docs.append({"action": act, "domain": dom, "ctx": ctx, "act_toks": act_toks, "body_toks": body_toks, "body": body})

    n = len(docs)
    k1, b = 1.5, 0.75
    tf_docs: list[dict[int, float]] = []
    doc_lens = []
    df: dict[int, int] = {}
    for d in docs:
        tf: dict[int, float] = {}
        # BM25F field boosting: action x2.5, phrases/context x1.0
        for field_w, toks in ((2.5, d["act_toks"]), (1.0, d["body_toks"])):
            for t in toks:
                for h, wt in expand_term_hashes(t):
                    tf[h] = tf.get(h, 0.0) + field_w * wt
        tf_docs.append(tf)
        doc_lens.append(len(d["act_toks"]) + len(d["body_toks"]))
        for h in tf:
            df[h] = df.get(h, 0) + 1
    avgdl = sum(doc_lens) / max(1, n)
    inv: dict[int, list[tuple[int, int]]] = {}
    for di, tf in enumerate(tf_docs):
        dl = doc_lens[di]
        for h, wtf in tf.items():
            idf = math.log(1.0 + (n - df[h] + 0.5) / (df[h] + 0.5))
            sc = idf * (wtf * (k1 + 1.0)) / (wtf + k1 * (1.0 - b + b * dl / max(1.0, avgdl)))
            inv.setdefault(h, []).append((di, max(1, int(round(sc * 65536.0)))))

    sorted_hashes = sorted(inv.keys())
    term_b, post_b, pidx = bytearray(), bytearray(), 0
    for h in sorted_hashes:
        pl = inv[h]
        term_b += struct.pack("<3I", h, pidx, len(pl))
        for di, sc in pl:
            post_b += struct.pack("<2I", di, sc)
        pidx += len(pl)

    vecs_i8 = [BM.quantize_l2_i8([float(x) for x in cards_vec[a]]) for a in actions]
    vec_dim = len(cards_vec[actions[0]])
    hdr_sz, doc_sz = 32, n * 88
    post_off = hdr_sz + doc_sz + len(term_b)
    vec_off = post_off + len(post_b)
    vec_blob = b"".join(vecs_i8)
    body_off = vec_off + len(vec_blob)
    doc_b, body_b, cur = bytearray(), bytearray(), body_off
    for d in docs:
        did = hashlib.sha1(d["action"].encode("utf-8")).hexdigest()[:6]
        bb = d["body"].encode("utf-8")
        doc_b += did.encode("ascii").ljust(12, b"\x00") + d["action"].encode("utf-8")[:31].ljust(32, b"\x00") + d["ctx"].encode("utf-8")[:35].ljust(36, b"\x00") + struct.pack("<2I", cur, len(bb))
        body_b += bb; cur += len(bb)
    os.makedirs(os.path.dirname(out_path) or ".", exist_ok=True)
    with open(out_path, "wb") as f:
        f.write(struct.pack("<8I", BM.EQMD_MAGIC, BM.EQMD_VERSION, n, vec_dim, len(sorted_hashes), pidx, post_off, vec_off))
        f.write(doc_b); f.write(term_b); f.write(post_b); f.write(vec_blob); f.write(body_b)
        sz = f.tell()

    # Export single-source-of-truth synonym table header for C
    with open(syn_h_path, "w", encoding="utf-8") as f:
        f.write("/* Auto-generated by build_mini_qmd_v2.py — do not edit manually. */\n")
        f.write("typedef struct { const char *pref; uint32_t canon_h; } SynEntry;\n")
        f.write("static const SynEntry QMD_SYNS[] = {\n")
        for pref, canons in sorted(SYN_MAP.items()):
            for c in canons:
                ch = BM.fnv1a_32(c) ^ 0x33330001
                f.write(f'    {{"{pref}", 0x{ch:08X}u}},\n')
        f.write("};\n")
        f.write("#define QMD_SYN_COUNT (sizeof(QMD_SYNS) / sizeof(QMD_SYNS[0]))\n")
    syn_txt = os.path.splitext(out_path)[0] + ".syn"
    with open(syn_txt, "w", encoding="utf-8") as f:
        for pref, canons in sorted(SYN_MAP.items()):
            for c in canons:
                ch = BM.fnv1a_32(c) ^ 0x33330001
                f.write(f"{pref}\t0x{ch:08X}\n")
    return {"bytes": sz, "docs": n, "terms": len(sorted_hashes), "postings": pidx, "vec_dim": vec_dim, "syn_file": syn_txt}


if __name__ == "__main__":
    out_p = sys.argv[1] if len(sys.argv) > 1 else r"T:\tmp\e171-mini-qmd\aparser56_v2.qmdx"
    vec_p = sys.argv[2] if len(sys.argv) > 2 else r"T:\tmp\e171-edgecoder\ec61_loop_out\cards_ec3l.json"
    syn_h = sys.argv[3] if len(sys.argv) > 3 else os.path.join(HERE, "mini_qmd_syn.h")
    print("EQMD_V2_OK", build_v2_index(out_p, vec_p, syn_h))
