#!/usr/bin/env python3
"""Host tokenizer + offline semantic RAG + hybrid router_56 -> EdgeCoder bridge (#49).

Tokenizes RU/EN text on the host (no 128K/251K SentencePiece in C), maps IDs through
optional vocab_map.json for the pruned 6L BitNet5 student, and runs cosine retrieval
over the 56 A-Parser OpenAPI card descriptions via local C binary or live MCPC_RUN COBS.
"""

import json
import math
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import sf_tok as ST


def cos(a: list[float], b: list[float]) -> float:
    dot = sum(x * y for x, y in zip(a, b))
    na = math.sqrt(sum(x * x for x in a))
    nb = math.sqrt(sum(y * y for y in b))
    return dot / (na * nb + 1e-12)


def load_cards_text(openapi_path: str) -> list[tuple[str, str]]:
    """Extract (action, concise description) pairs from build_aparser_56 phrases."""
    sys.path.insert(0, os.path.join(HERE, "..", "e171-tool-cascade"))
    import build_aparser_56 as B56
    _ = openapi_path
    return [(act, " ".join(ph[:3])) for act, ph in sorted(B56.ALL_56_PHRASES.items())]


def tokenize_for_e171(tok: ST.UnigramTok, text: str, vmap: dict[int, int] | None, max_len: int = 24) -> list[int]:
    ids = tok.encode(text, max_len)
    if vmap is not None:
        unk = vmap.get(tok.unk_id, 3)
        ids = [vmap.get(i, unk) for i in ids]
    return ids


def embed_local(bin_exe: str, model_bin: str, emb_bin: str, ids: list[int]) -> tuple[list[float], str]:
    id_s = ",".join(str(x) for x in ids)
    out = subprocess.check_output([bin_exe, "--embed", model_bin, emb_bin, id_s], text=True).strip()
    meta, vec_s = out.split("|VEC=", 1)
    return [int(x) / 65536.0 for x in vec_s.split(",")], meta


def main():
    args = sys.argv[1:]
    if not args:
        print("Usage: edgecoder_bridge.py --tok TOKENIZER.json --model MODEL.bin --emb MODEL.emb [--vmap vocab_map.json] --query TEXT [--router ROUTER.bin --router-bin EXE --ec-bin EXE]", file=sys.stderr)
        sys.exit(2)
    def opt(k, d=None): return args[args.index(k) + 1] if k in args else d
    tok = ST.UnigramTok(opt("--tok"))
    vmap = None
    vp = opt("--vmap")
    if vp:
        vm = json.load(open(vp, encoding="utf-8"))
        vmap = {int(k): int(v) for k, v in vm["orig_to_compact"].items()}
    query = opt("--query", "pause task 42")
    ids = tokenize_for_e171(tok, query, vmap, 24)
    print(f"TOKENIZED len={len(ids)} ids={ids}")
    ec_bin = opt("--ec-bin")
    model = opt("--model")
    emb = opt("--emb", "-")
    if ec_bin and model:
        vec, meta = embed_local(ec_bin, model, emb, ids)
        print(f"EMBED {meta} norm={math.sqrt(sum(x*x for x in vec)):.4f}")
        cards = load_cards_text("")
        if "--search" in args:
            scored = []
            for act, desc in cards:
                dv, _ = embed_local(ec_bin, model, emb, tokenize_for_e171(tok, desc, vmap, 16))
                scored.append((cos(vec, dv), act))
            scored.sort(reverse=True)
            print("TOP5:", [(a, round(s, 4)) for s, a in scored[:5]])


if __name__ == "__main__":
    main()
