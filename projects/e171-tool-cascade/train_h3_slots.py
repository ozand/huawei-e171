#!/usr/bin/env python3
"""H3.3: train bitnet5_loop2 on colloquial 56s data with slot placeholders.

Replaces arbitrary numbers/files/parsers in targets with <INT>, <FILE>, <PARSER>
so BitNet5 base-3 never corrupts taskId (77->7) or filenames; slot_extract fills
real values from the original query at runtime.
Never reads hard_16 or hard_40.
"""

import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "e171-moe-llm"))

import torch
import bpe_e171 as B
import train_moe_torch as M
import train_cascade as TC


def to_placeholder_target(target_json: str) -> str:
    try:
        obj = json.loads(target_json)
    except Exception:
        return target_json
    d = obj.get("data")
    if isinstance(d, dict):
        if "taskId" in d: d["taskId"] = "<INT>"
        if "scheduleId" in d: d["scheduleId"] = "<INT>"
        if "file" in d: d["file"] = "<FILE>"
        if "path" in d: d["path"] = "<FILE>"
        if "parser" in d: d["parser"] = "<PARSER>"
    return json.dumps(obj, ensure_ascii=False, separators=(",", ":"))


def main():
    data_dir = sys.argv[1] if len(sys.argv) > 1 else r"T:\tmp\e171-aparser-56s"
    out_dir = sys.argv[2] if len(sys.argv) > 2 else r"T:\tmp\e171-h3-out"
    steps = int(sys.argv[3]) if len(sys.argv) > 3 else 1000
    os.makedirs(out_dir, exist_ok=True)
    dev = "cuda" if torch.cuda.is_available() else "cpu"

    tr = [json.loads(l) for l in open(os.path.join(data_dir, "train.jsonl"), encoding="utf-8") if l.strip()]
    va = [json.loads(l) for l in open(os.path.join(data_dir, "val.jsonl"), encoding="utf-8") if l.strip()]
    tr_tpl = [{"intent": r["intent"], "text": r["text"], "target": to_placeholder_target(r["target"])} for r in tr]
    va_tpl = [{"intent": r["intent"], "text": r["text"], "target": to_placeholder_target(r["target"])} for r in va]

    tok = B.ByteBPE.load(os.path.join(r"T:\tmp\e171-aparser-56q", "tok_56.bin"))
    print(f"H3.3 START dev={dev} train={len(tr)} steps={steps} vocab={tok.vocab_size}", flush=True)
    r_raw = TC.train_moe("bitnet5_loop2_56s", M.MODE_BITNET_T5, 3.0e-3, steps, tok, tr, va, out_dir, dev)
    r_tpl = TC.train_moe("bitnet5_loop2_56s_tpl", M.MODE_BITNET_T5, 3.0e-3, steps, tok, tr_tpl, va_tpl, out_dir, dev)
    print("H3.3_RAW:", r_raw, flush=True)
    print("H3.3_TPL:", r_tpl, flush=True)


if __name__ == "__main__":
    main()
