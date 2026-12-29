#!/usr/bin/env python3
"""Pure-stdlib char n-gram (3..5) command router trainer, exporter & parity test."""

import json
import math
import struct
import subprocess
import sys

MAGIC = 0x45525452  # "ERTR"
VERSION = 1
N_BUCKETS = 4096    # compact default; raise to 16384 for larger datasets
MIN_N, MAX_N = 3, 5


def fnv1a_32(data: bytes) -> int:
    h = 0x811C9DC5
    for b in data:
        h ^= b
        h = ((h * 0x01000193) & 0xFFFFFFFF)
    return h


def extract_buckets(text: str, n_buckets: int = N_BUCKETS) -> list[int]:
    """UTF-8 byte-safe lowercase + space-padded char n-grams -> hashed buckets."""
    norm = " " + " ".join(text.lower().strip().split()) + " "
    chars = list(norm)
    out = []
    for n in range(MIN_N, MAX_N + 1):
        if len(chars) < n:
            continue
        for i in range(len(chars) - n + 1):
            gram = "".join(chars[i : i + n]).encode("utf-8")
            out.append(fnv1a_32(gram) % n_buckets)
    return out


def load_dataset(path: str) -> list[tuple[str, str]]:
    rows = []
    with open(path, "r", encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if not line:
                continue
            obj = json.loads(line)
            rows.append((obj["intent"], obj["text"]))
    return rows


def train_softmax(rows: list[tuple[str, str]], epochs: int = 120, lr: float = 0.5):
    labels = sorted({lbl for lbl, _ in rows})
    lbl_to_id = {lbl: i for i, lbl in enumerate(labels)}
    n_cls = len(labels)
    W = [[0.0] * N_BUCKETS for _ in range(n_cls)]
    B = [0.0] * n_cls
    samples = [(lbl_to_id[lbl], extract_buckets(txt)) for lbl, txt in rows]

    for _ in range(epochs):
        for y, buckets in samples:
            if not buckets:
                continue
            inv = 1.0 / len(buckets)
            logits = [
                B[c] + sum(W[c][b] for b in buckets) * inv
                for c in range(n_cls)
            ]
            m = max(logits)
            exps = [math.exp(v - m) for v in logits]
            z = sum(exps)
            for c in range(n_cls):
                grad = (exps[c] / z) - (1.0 if c == y else 0.0)
                B[c] -= lr * grad * 0.1
                step = lr * grad * inv
                for b in buckets:
                    W[c][b] -= step
    return labels, W, B


def export_bin(path: str, labels: list[str], W, B) -> None:
    n_cls = len(labels)
    max_lbl = 32
    max_w = max(max(abs(v) for v in row) for row in W)
    max_b = max(abs(v) for v in B)
    scale = max(max_w, max_b, 1e-6)
    q15 = lambda x: max(-32767, min(32767, int(round((x / scale) * 16384.0))))

    with open(path, "wb") as f:
        f.write(struct.pack("<6I", MAGIC, VERSION, N_BUCKETS, n_cls, max_lbl, 0))
        for lbl in labels:
            raw = lbl.encode("utf-8")[: max_lbl - 1]
            f.write(raw + b"\x00" * (max_lbl - len(raw)))
        f.write(struct.pack(f"<{n_cls}i", *(q15(b) for b in B)))
        for row in W:
            f.write(struct.pack(f"<{N_BUCKETS}h", *(q15(v) for v in row)))
        size_kb = f.tell() / 1024.0
    print(f"Exported {path}: {n_cls} classes, {N_BUCKETS} buckets, {size_kb:.1f} KiB")


def py_predict(bin_path: str, text: str) -> tuple[str, list[int]]:
    with open(bin_path, "rb") as f:
        magic, ver, nb, nc, max_lbl, _ = struct.unpack("<6I", f.read(24))
        assert magic == MAGIC and ver == VERSION
        labels = [f.read(max_lbl).split(b"\x00", 1)[0].decode("utf-8") for _ in range(nc)]
        bias = list(struct.unpack(f"<{nc}i", f.read(nc * 4)))
        W = [list(struct.unpack(f"<{nb}h", f.read(nb * 2))) for _ in range(nc)]
    buckets = extract_buckets(text, nb)
    cnt = max(1, len(buckets))
    scores = [bias[c] * cnt + sum(W[c][b] for b in buckets) for c in range(nc)]
    best = max(range(nc), key=lambda i: scores[i])
    return labels[best], scores


def verify_parity(bin_path: str, c_bin: str, data_path: str) -> None:
    rows = load_dataset(data_path)
    extra = [
        ("sys_status", "СТАТУС ПАМЯТИ"),
        ("dsp_fft", "БПФ СИГНАЛА 256"),
        ("diag_cell", "RSSI вышки"),
    ]
    max_diff = 0
    for expected, text in rows + extra:
        py_lbl, py_scores = py_predict(bin_path, text)
        out = subprocess.check_output([c_bin, bin_path, text], text=True).strip()
        parts = out.split("|")
        c_lbl = parts[0]
        c_scores = [int(x) for x in parts[1].split(",")]
        assert c_lbl == py_lbl, f"Label mismatch on {text!r}: py={py_lbl} c={c_lbl}"
        diff = max(abs(a - b) for a, b in zip(py_scores, c_scores))
        max_diff = max(max_diff, diff)
        assert diff == 0, f"Score mismatch on {text!r}: py={py_scores} c={c_scores}"
    print(f"PARITY_OK samples={len(rows) + len(extra)} max_diff={max_diff}")


def main() -> None:
    if len(sys.argv) == 5 and sys.argv[1] == "--verify":
        verify_parity(sys.argv[2], sys.argv[3], sys.argv[4])
        return
    if len(sys.argv) != 3:
        print("Usage: train_router.py <intents.jsonl> <out.bin>", file=sys.stderr)
        print("   or: train_router.py --verify <out.bin> <c_bin> <intents.jsonl>", file=sys.stderr)
        sys.exit(2)
    rows = load_dataset(sys.argv[1])
    labels, W, B = train_softmax(rows)
    export_bin(sys.argv[2], labels, W, B)


if __name__ == "__main__":
    main()
