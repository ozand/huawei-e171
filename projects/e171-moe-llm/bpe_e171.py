#!/usr/bin/env python3
"""Minimal minbpe-style byte-level BPE (stdlib-only) with ETOK v1 binary export."""

import math
import struct
import sys

ETOK_MAGIC = 0x45544F4B  # "ETOK"
ETOK_VERSION = 1
PAD_ID, BOS_ID, EOS_ID = 0, 1, 2
BASE_OFFSET = 3


def _count_pairs(seqs: list[list[int]]) -> dict[tuple[int, int], int]:
    counts: dict[tuple[int, int], int] = {}
    for s in seqs:
        for i in range(len(s) - 1):
            p = (s[i], s[i + 1])
            counts[p] = counts.get(p, 0) + 1
    return counts


def _merge_seq(s: list[int], pair: tuple[int, int], new_id: int) -> list[int]:
    out = []
    i = 0
    n = len(s)
    while i < n:
        if i + 1 < n and s[i] == pair[0] and s[i + 1] == pair[1]:
            out.append(new_id)
            i += 2
        else:
            out.append(s[i])
            i += 1
    return out


class ByteBPE:
    def __init__(self, merges: list[tuple[int, int]] | None = None):
        self.merges: list[tuple[int, int]] = merges or []
        self.ranks: dict[tuple[int, int], int] = {p: i for i, p in enumerate(self.merges)}
        self.vocab_size = BASE_OFFSET + 256 + len(self.merges)
        self._dec: list[bytes] = [b"", b"", b""] + [bytes([i]) for i in range(256)]
        for a, b in self.merges:
            self._dec.append(self._dec[a] + self._dec[b])

    def train(self, texts: list[str], vocab_size: int = 512) -> None:
        n_merges = vocab_size - (BASE_OFFSET + 256)
        seqs = [[b + BASE_OFFSET for b in t.encode("utf-8")] for t in texts]
        self.merges = []
        for i in range(n_merges):
            counts = _count_pairs(seqs)
            if not counts:
                break
            best_pair, best_cnt = max(counts.items(), key=lambda kv: (kv[1], -kv[0][0], -kv[0][1]))
            if best_cnt < 2:
                break
            new_id = BASE_OFFSET + 256 + i
            self.merges.append(best_pair)
            seqs = [_merge_seq(s, best_pair, new_id) for s in seqs]
        self.__init__(self.merges)

    def encode(self, text: str) -> list[int]:
        ids = [b + BASE_OFFSET for b in text.encode("utf-8")]
        while len(ids) >= 2:
            best_r = None
            best_p = None
            for i in range(len(ids) - 1):
                p = (ids[i], ids[i + 1])
                r = self.ranks.get(p)
                if r is not None and (best_r is None or r < best_r):
                    best_r = r
                    best_p = p
            if best_p is None:
                break
            ids = _merge_seq(ids, best_p, BASE_OFFSET + 256 + best_r)
        return ids

    def decode(self, ids: list[int]) -> str:
        raw = b"".join(self._dec[i] for i in ids if BASE_OFFSET <= i < self.vocab_size)
        return raw.decode("utf-8", errors="replace")

    def save(self, path: str) -> None:
        with open(path, "wb") as f:
            f.write(struct.pack("<4I", ETOK_MAGIC, ETOK_VERSION, self.vocab_size, len(self.merges)))
            for a, b in self.merges:
                f.write(struct.pack("<2H", a, b))

    @classmethod
    def load(cls, path: str) -> "ByteBPE":
        with open(path, "rb") as f:
            magic, ver, vs, nm = struct.unpack("<4I", f.read(16))
            assert magic == ETOK_MAGIC and ver == ETOK_VERSION
            merges = [struct.unpack("<2H", f.read(4)) for _ in range(nm)]
        tok = cls(merges)
        assert tok.vocab_size == vs
        return tok


def nats_to_bpb(mean_loss_nats: float, n_tokens: int, n_utf8_bytes: int) -> float:
    if n_utf8_bytes <= 0:
        return 0.0
    return (mean_loss_nats * n_tokens) / (math.log(2.0) * n_utf8_bytes)


if __name__ == "__main__":
    if len(sys.argv) == 4 and sys.argv[1] == "--train":
        texts = [line.rstrip("\n") for line in open(sys.argv[2], encoding="utf-8") if line.strip()]
        tok = ByteBPE()
        tok.train(texts, vocab_size=512)
        tok.save(sys.argv[3])
        print(f"ETOK_SAVED vocab={tok.vocab_size} merges={len(tok.merges)} -> {sys.argv[3]}")
