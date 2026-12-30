#!/usr/bin/env python3
"""Distill diverse RU/EN paraphrases for all 56 A-Parser v2 methods via LiteLLM.

Reads API key strictly in memory from read-litellm-api-key.ps1 (never prints/stores it).
Supports resumable batching via raw_batches.jsonl cache.
"""

import json
import os
import random
import re
import subprocess
import sys
import time
import urllib.error
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import build_aparser_assets as BA
import build_aparser_56 as B56

ENDPOINT = "https://litellm.ayga.tech/v1/chat/completions"
MODEL = os.environ.get("E171_TEACHER_MODEL", "un/qwen3.8-27b-gguf")
import judge_qwen as JQ

PH_RE = re.compile(r"\{[a-z_]+\}")

# Required slot placeholders per action (strict validation so slot_extract & target stay valid)
def required_placeholders(action: str) -> set[str]:
    if action in ("requests.run", "requests.batch", "tasks.create", "parserTest.start"):
        return {"{p}", "{q}"}
    if action in ("tasks.get", "tasks.getConfig", "tasks.update", "tasks.move",
                  "tasks.getResults", "tasks.getResultsLink", "tasks.deleteResults",
                  "tasks.getLogs", "scheduler.setActive", "scheduler.delete"):
        return {"{id}"}
    if action == "tasks.control":
        return {"{id}", "{cmd}"}
    if action in ("parsers.getInfo", "parsers.getAccounts", "parsers.listFiles",
                  "parsers.create", "parsers.delete"):
        return {"{p}"}
    if action in ("parsers.readFile", "parsers.writeFile"):
        return {"{p}", "{f}"}
    if action in ("files.writeQuery", "files.readResult"):
        return {"{f}"}
    return set()


def clean_phrase(phrase: str, action: str, req: set[str]) -> str | None:
    p = " ".join(str(phrase).strip().split())
    if not p or len(p) > 80:
        return None
    found = set(PH_RE.findall(p))
    # Accept {cmd_ru} as equivalent to {cmd} for tasks.control
    if action == "tasks.control":
        if not (found & {"{cmd}", "{cmd_ru}"}) or "{id}" not in found:
            return None
        if found - {"{id}", "{cmd}", "{cmd_ru}"}:
            return None
    else:
        if found != req:
            return None
    return p


def load_method_meta() -> list[tuple[str, str]]:
    """Return all 56 (action, short_hint) pairs from build_aparser_56."""
    hints = {
        "tasks.get": "status/details of one task by taskId (not config/results/logs)",
        "tasks.getConfig": "settings/config of one task by taskId",
        "tasks.getResults": "actual parsed results/output rows of taskId",
        "tasks.getResultsLink": "download URL/link for results of taskId",
        "tasks.deleteResults": "delete saved output/results of taskId",
        "tasks.getLogs": "execution/error log lines of taskId",
        "parsers.readFile": "read source code/script file {f} inside parser {p}",
        "parsers.writeFile": "write/overwrite script file {f} inside parser {p}",
        "files.writeQuery": "write input queries file {f} on server",
        "files.readResult": "read output result file {f} from server",
        "presets.set": "save/update preset body",
        "presets.setCategory": "change folder/category of a preset",
        "scheduler.setActive": "enable or disable schedule {id} (bool)",
        "proxies.setCheckerEnabled": "enable or disable proxy checker (bool)",
    }
    return [(act, hints.get(act, ", ".join(B56.ALL_56_PHRASES[act][:2]))) for act in sorted(B56.ALL_56_PHRASES.keys())]


def generate_batches(out_dir: str, batch_size: int = 4, limit_batches: int = 0) -> dict[str, dict]:
    os.makedirs(out_dir, exist_ok=True)
    cache_path = os.path.join(out_dir, "raw_batches.jsonl")
    done: dict[str, dict] = {}
    if os.path.exists(cache_path):
        for line in open(cache_path, encoding="utf-8"):
            if line.strip():
                obj = json.loads(line)
                done[obj["action"]] = obj

    key = JQ.read_key()
    methods = load_method_meta()
    todo = [(a, h) for a, h in methods if a not in done]
    print(f"DISTILL total=56 cached={len(done)} todo={len(todo)} batch_size={batch_size} model={MODEL}", flush=True)

    sys_p = (
        "You generate diverse, realistic user commands (short, natural, everyday phrasing, "
        "including imperatives, questions, informal dev slang) in Russian and English for "
        "routing to A-Parser HTTP API v2 methods. Do NOT include the exact API method name. "
        "Keep EVERY required placeholder verbatim (e.g. {id}, {p}, {q}, {f}, {cmd}, {cmd_ru}). "
        "Keep internal reasoning brief, then return strict JSON ONLY: "
        '{"methods":{"<action>":{"ru":["..."],"en":["..."]}}}'
    )

    n_run = 0
    with open(cache_path, "a", encoding="utf-8") as cf:
        for i in range(0, len(todo), batch_size):
            if limit_batches and n_run >= limit_batches:
                break
            chunk = todo[i : i + batch_size]
            lines = []
            for act, hint in chunk:
                req = sorted(required_placeholders(act))
                if act == "tasks.control":
                    ph_txt = "RU MUST use {cmd_ru} and {id}; EN MUST use {cmd} and {id}"
                else:
                    ph_txt = f"MUST use EXACT placeholders: {req}" if req else "NO placeholders allowed"
                lines.append(f"- {act} ({hint}) | {ph_txt} | give 10 distinct RU + 10 distinct EN")
            user_p = "Generate short commands (2-7 words each) for:\n" + "\n".join(lines)
            for attempt in range(3):
                try:
                    obj, dt, usage = JQ.chat_json(key, sys_p, user_p, max_tokens=6144, temp=0.7 + 0.1 * attempt, timeout=240)
                    break
                except Exception as e:
                    print(f"  retry {attempt+1} on {[a for a,_ in chunk]}: {e}", flush=True)
                    if attempt == 2:
                        raise
            m_out = obj.get("methods") if isinstance(obj.get("methods"), dict) else obj
            if not any(a in m_out for a, _ in chunk):
                # Fallback: flatten one level if model wrapped under another key
                flat = {}
                for v in obj.values():
                    if isinstance(v, dict):
                        flat.update(v)
                m_out = flat
            kept_info = []
            for act, _ in chunk:
                req = required_placeholders(act)
                entry = m_out.get(act) or {}
                ru = list(dict.fromkeys(x for p in entry.get("ru", []) if (x := clean_phrase(p, act, req))))
                en = list(dict.fromkeys(x for p in entry.get("en", []) if (x := clean_phrase(p, act, req))))
                if ru or en:
                    rec = {"action": act, "ru": ru, "en": en}
                    done[act] = rec
                    cf.write(json.dumps(rec, ensure_ascii=False) + "\n")
                kept_info.append(f"{act}:{len(ru)}/{len(en)}")
            cf.flush()
            n_run += 1
            print(f"  batch {n_run} ({dt:.1f}s, tok={usage.get('completion_tokens')}) " + " ".join(kept_info), flush=True)
    return done


def build_dataset(done: dict[str, dict], out_dir: str, openapi_path: str, n_train_per_method: int = 240, n_val_per_method: int = 16) -> None:
    BA.build_cards_bin(openapi_path, os.path.join(out_dir, "cards.bin"))
    rng = random.Random(2026)
    tr_rows, va_rows = [], []
    pfx_tr = ("", "please ", "пожалуйста ", "нужно ", "можешь ", "can you ")
    sfx_tr = ("", "?", ".", " сейчас", " now")
    for act in sorted(B56.ALL_56_PHRASES.keys()):
        rec = done.get(act, {"ru": [], "en": []})
        ru_q = list(rec["ru"])
        en_q = list(rec["en"])
        rng.shuffle(ru_q)
        rng.shuffle(en_q)
        # Hold out 2 Qwen RU + 2 Qwen EN strictly for val (zero template overlap!)
        val_tmpls = (ru_q[:2] if len(ru_q) >= 4 else []) + (en_q[:2] if len(en_q) >= 4 else [])
        tr_tmpls = (ru_q[2:] if len(ru_q) >= 4 else ru_q) + (en_q[2:] if len(en_q) >= 4 else en_q)
        # Add clean seed phrases ONLY to train (and to val only as fallback if Qwen gave <2)
        tr_tmpls = list(dict.fromkeys(tr_tmpls + B56.ALL_56_PHRASES[act]))
        if not val_tmpls:
            val_tmpls = list(B56.ALL_56_PHRASES[act][:2])

        for split, tmpls, cnt, target_list in [
            ("train", tr_tmpls, n_train_per_method, tr_rows),
            ("val", val_tmpls, n_val_per_method, va_rows),
        ]:
            p_pool = B56.PARSERS_TR if split == "train" else B56.PARSERS_VA
            q_pool = B56.Q_TR if split == "train" else B56.Q_VA
            f_pool = B56.FILES_TR if split == "train" else B56.FILES_VA
            id_pool = B56.IDS_TR if split == "train" else B56.IDS_VA
            for _ in range(cnt):
                tmpl = rng.choice(tmpls)
                if split == "train" and rng.random() < 0.06:
                    tmpl = act
                cmd, cmd_ru = rng.choice(B56.CTRL_M)
                low = tmpl.lower()
                active = any(k in low for k in ("включ", "enable", "актив", "start", "on "))
                if any(k in low for k in ("выключ", "отключ", "disable", "off", "деактив")):
                    active = False
                slots = {"p": rng.choice(p_pool), "q": rng.choice(q_pool), "f": rng.choice(f_pool),
                         "id": rng.choice(id_pool), "cmd": cmd, "cmd_ru": cmd_ru, "active": active}
                text = tmpl.format(**slots)
                if split == "train":
                    text = rng.choice(pfx_tr) + text + rng.choice(sfx_tr)
                    if rng.random() < 0.12:
                        text = text.upper()
                else:
                    text = rng.choice(["", "пожалуйста ", "please "]) + text + rng.choice(["", "?"])
                target_list.append({"intent": act, "text": text.strip(), "target": B56.build_target(act, slots)})
    rng.shuffle(tr_rows)
    rng.shuffle(va_rows)
    BA.write_jsonl(os.path.join(out_dir, "train.jsonl"), tr_rows)
    BA.write_jsonl(os.path.join(out_dir, "val.jsonl"), va_rows)
    with open(os.path.join(out_dir, "bpe_corpus.txt"), "w", encoding="utf-8") as f:
        for r in tr_rows:
            f.write(f"U: {r['text']}\nA: {r['target']}\n")
    print(f"DISTILL_DATASET_OK methods=56 train={len(tr_rows)} val={len(va_rows)} -> {out_dir}", flush=True)


if __name__ == "__main__":
    out_dir = sys.argv[1] if len(sys.argv) > 1 else r"T:\tmp\e171-aparser-56q"
    openapi = sys.argv[2] if len(sys.argv) > 2 else r"T:\tmp\e171-aparser\openapi.json"
    limit = int(sys.argv[3]) if len(sys.argv) > 3 else 0
    done = generate_batches(out_dir, batch_size=2, limit_batches=limit)
    if len(done) == 56:
        build_dataset(done, out_dir, openapi)
