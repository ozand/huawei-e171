#!/usr/bin/env python3
"""Build neutral repo-docs RU/EN RAG eval + hard_56 eval TSVs for e171_static_embed --sim."""
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(REPO, "projects", "e171-tool-cascade"))

DOCS = [
    ("adr-001", "docs/adr/ADR-001-dual-mode-ram-boot-over-nand-linux.md"),
    ("adr-002", "docs/adr/ADR-002-e171-runtimes-first-defer-cardputer-sidecar.md"),
    ("adr-003", "docs/adr/ADR-003-on-device-rust-mcp-server.md"),
    ("adr-004", "docs/adr/ADR-004-three-level-tool-cascade-bitnet5.md"),
    ("adr-005", "docs/adr/ADR-005-on-device-edgecoder-encoder.md"),
    ("adr-006", "docs/adr/ADR-006-platform-runtime-vs-aparser-bundle.md"),
    ("hadi",    "docs/HADI_E171_RESULTS.md"),
    ("mcp",     "projects/e171-mcp/README.md"),
    ("runtime", "projects/e171-runtime/README.md"),
    ("mqmd",    "projects/e171-mini-qmd/README.md"),
    ("router",  "projects/e171-cmd-router/README.md"),
    ("kissfft", "projects/kissfft-dsp/README.md"),
]

DOC_QUERIES = [
    ("adr-001", "можно ли прошивать Linux в NAND память модема"),
    ("adr-001", "why keep stock AMSS on NAND and boot RAM only"),
    ("adr-002", "какие языки рантаймы Python Rust Java запускаются на модеме"),
    ("adr-002", "why defer Cardputer ADV hardware sidecar integration"),
    ("adr-003", "как работает сервер MCP JSON-RPC на Rust поверх COBS"),
    ("adr-003", "on-device Rust MCP server CRC16 framing"),
    ("adr-004", "трёхуровневый каскад инструментов BitNet5 base-3 и карточки"),
    ("adr-004", "three level tool cascade ECDX pread"),
    ("adr-005", "энкодер EdgeCoder DeBERTa-v2 INT4 и EEMB embeddings"),
    ("adr-005", "on-device DeBERTa encoder active span relative attention"),
    ("adr-006", "почему чистый zImage-runtime отделили от приватных моделей"),
    ("adr-006", "separate reusable runtime image from private aparser bundle"),
    ("hadi",    "итоги 12 гипотез HADI на живом модеме слепой тест hard_40"),
    ("hadi",    "live hardware benchmark verdicts router margin gate"),
    ("mcp",     "список инструментов e171-mcp tool_cascade qmd_search"),
    ("runtime", "утилита e171ctl.py загрузка скриптов по USB CDC ACM"),
    ("mqmd",    "гибридный поиск BM25 плюс векторы RRF и pread"),
    ("router",  "быстрый классификатор команд символьные n-граммы Q15"),
    ("kissfft", "быстрое преобразование Фурье FFT Q15 с фиксированной точкой"),
    ("kissfft", "256-point fixed-point spectral analysis ARMv5TE"),
]


def clean_md(text: str, limit: int = 800) -> str:
    text = re.sub(r"[`*_#>\[\]|]+", " ", text)
    text = re.sub(r"\(https?://[^)]+\)", " ", text)
    text = re.sub(r"\([^)]+\.md\)", " ", text)
    text = re.sub(r"\s+", " ", text).strip()
    return text[:limit]


def main():
    out_dir = sys.argv[1] if len(sys.argv) > 1 else r"T:\tmp\e171-static-embed"
    os.makedirs(out_dir, exist_ok=True)
    # 1. Neutral repo-docs RAG TSVs
    with open(os.path.join(out_dir, "docs_corpus.tsv"), "w", encoding="utf-8") as cf:
        for did, rel in DOCS:
            raw = open(os.path.join(REPO, rel), encoding="utf-8").read()
            cf.write(f"{did}\t{clean_md(raw)}\n")
    with open(os.path.join(out_dir, "docs_queries.tsv"), "w", encoding="utf-8") as qf:
        for did, q in DOC_QUERIES:
            qf.write(f"{did}\t{q}\n")
    # 2. hard_56 vs 56 A-Parser method descriptions
    import build_aparser_56 as B56
    with open(os.path.join(out_dir, "ap56_corpus.tsv"), "w", encoding="utf-8") as cf:
        for act in sorted(B56.ALL_56_PHRASES.keys()):
            txt = act.replace(".", " ") + " " + " ".join(B56.ALL_56_PHRASES[act][:6])
            cf.write(f"{act}\t{clean_md(txt, 600)}\n")
    with open(os.path.join(out_dir, "ap56_hard56.tsv"), "w", encoding="utf-8") as qf:
        for line in open(r"T:\tmp\e171-edgecoder\ec61_h4_out\hard_56_mrl.tsv", encoding="utf-8"):
            p = line.rstrip("\r\n").split("\t")
            if len(p) >= 4:
                qf.write(f"{p[0]}\t{p[3]}\n")
    print(f"EVAL_SETS_OK docs={len(DOCS)} doc_q={len(DOC_QUERIES)} ap56=56 -> {out_dir}")


if __name__ == "__main__":
    main()
