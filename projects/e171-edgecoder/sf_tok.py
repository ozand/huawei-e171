#!/usr/bin/env python3
"""Zero-dependency .safetensors reader and HuggingFace Unigram tokenizer (DRY helper)."""

import json
import math
import struct


def load_safetensors(path: str):
    """Load all tensors from a .safetensors file as float32/native numpy arrays."""
    import numpy as np
    _DTYPES = {
        "F32": np.float32,
        "F16": np.float16,
        "I64": np.int64,
        "I32": np.int32,
        "I16": np.int16,
        "I8": np.int8,
        "U8": np.uint8,
    }
    with open(path, "rb") as f:
        hdr_len = struct.unpack("<Q", f.read(8))[0]
        header = json.loads(f.read(hdr_len).decode("utf-8"))
        base = 8 + hdr_len
        raw = f.read()
    out: dict[str, np.ndarray] = {}
    for name, info in header.items():
        if name == "__metadata__":
            continue
        dt = info["dtype"]
        s, e = info["data_offsets"]
        buf = raw[s:e]
        if dt == "BF16":
            u16 = np.frombuffer(buf, dtype=np.uint16)
            arr = (u16.astype(np.uint32) << 16).view(np.float32)
        else:
            arr = np.frombuffer(buf, dtype=_DTYPES[dt]).copy()
        out[name] = arr.reshape(info["shape"])
    return out


class UnigramTok:
    """Minimal pure-Python Unigram Viterbi tokenizer over HF tokenizer.json."""

    def __init__(self, tokenizer_json_path: str):
        data = json.load(open(tokenizer_json_path, encoding="utf-8"))
        model = data["model"]
        self.kind = model.get("type", "Unigram")
        self.unk_id = int(model.get("unk_id", 3))
        vocab = model.get("vocab", [])
        self.pieces: dict[str, tuple[int, float]] = {}
        self.id_to_piece: list[str] = []
        self.max_len = 1
        for idx, item in enumerate(vocab):
            if isinstance(item, list):
                p, sc = item[0], float(item[1])
            else:
                p, sc = str(item), -10.0
            self.id_to_piece.append(p)
            if p not in self.pieces or sc > self.pieces[p][1]:
                self.pieces[p] = (idx, sc)
            if len(p) > self.max_len:
                self.max_len = min(24, len(p))
        self.specials = {
            tok["content"]: int(tok["id"])
            for tok in data.get("added_tokens", [])
            if isinstance(tok, dict) and "content" in tok and "id" in tok
        }
        self.cls_id = self.specials.get("[CLS]", self.specials.get("<s>", 1))
        self.sep_id = self.specials.get("[SEP]", self.specials.get("</s>", 2))
        self.pad_id = self.specials.get("[PAD]", 0)

    def encode(self, text: str, max_len: int = 64) -> list[int]:
        s = "\u2581" + " ".join(text.strip().split()).replace(" ", "\u2581")
        n = len(s)
        best = [-1e18] * (n + 1)
        back: list[tuple[int, int]] = [(-1, self.unk_id)] * (n + 1)
        best[0] = 0.0
        for i in range(n):
            if best[i] < -1e17:
                continue
            limit = min(n, i + self.max_len)
            matched = False
            for j in range(i + 1, limit + 1):
                hit = self.pieces.get(s[i:j])
                if hit is not None:
                    matched = True
                    tid, sc = hit
                    cand = best[i] + sc
                    if cand > best[j]:
                        best[j] = cand
                        back[j] = (i, tid)
            if not matched:
                cand = best[i] - 20.0
                if cand > best[i + 1]:
                    best[i + 1] = cand
                    back[i + 1] = (i, self.unk_id)
        ids: list[int] = []
        pos = n
        while pos > 0:
            prev, tid = back[pos]
            ids.append(tid)
            pos = prev if prev >= 0 else pos - 1
        ids.reverse()
        return [self.cls_id] + ids[: max(1, max_len - 2)] + [self.sep_id]
