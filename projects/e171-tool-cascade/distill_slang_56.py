#!/usr/bin/env python3
"""Distill colloquial, slang, indirect-goal, and typo RU/EN paraphrases (H1.1).

Reuses distill_qwen_56 helpers and judge_qwen LiteLLM client (key strictly in memory).
Saves resumable raw_slang.jsonl in T:\\tmp\\e171-aparser-56s\\.
Does NOT read hard_16 or hard_40.
"""

import json
import os
import random
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import distill_qwen_56 as DQ
import judge_qwen as JQ
import build_aparser_assets as BA
import build_aparser_56 as B56


def add_mild_typos_ru_en(text: str, rng: random.Random) -> str:
    """Apply 1 realistic keyboard/colloquial perturbation without corrupting placeholders."""
    repl = [
        ("пожалуйста ", ""), ("please ", ""), ("ё", "е"), ("что ", "че "),
        ("сейчас ", "щас "), ("задачу", "таск"), ("задачи", "таска"),
        ("результаты", "резы"), ("настройки", "конфиг"), ("проверь", "глянь"),
        ("удали", "снеси"), ("покажи", "скинь"), ("останови", "тормози"),
        ("перезапусти", "рестартни"), ("configuration", "config"), ("settings", "cfg"),
    ]
    out = text
    rng.shuffle(repl)
    changed = 0
    for a, b in repl:
        if a in out.lower() and changed < 2:
            idx = out.lower().find(a)
            out = out[:idx] + b + out[idx + len(a):]
            changed += 1
    out = " ".join(out.split())
    if changed == 0 and len(out) > 10:
        # Mild adjacent char swap inside a non-placeholder alpha word
        words = out.split()
        cands = [i for i, w in enumerate(words) if len(w) >= 5 and w.isalpha()]
        if cands:
            wi = rng.choice(cands)
            w = words[wi]
            p = rng.randint(1, len(w) - 3)
            words[wi] = w[:p] + w[p + 1] + w[p] + w[p + 2:]
            out = " ".join(words)
    return out


def generate_slang(out_dir: str, limit: int = 0) -> dict[str, dict]:
    os.makedirs(out_dir, exist_ok=True)
    cache_path = os.path.join(out_dir, "raw_slang.jsonl")
    done: dict[str, dict] = {}
    if os.path.exists(cache_path):
        for line in open(cache_path, encoding="utf-8"):
            if line.strip():
                obj = json.loads(line)
                done[obj["action"]] = obj

    key = JQ.read_key()
    meta = DQ.load_method_meta()
    sys_msg = (
        "Generate natural, informal, colloquial user requests for an A-Parser API v2 method. "
        "Include casual dev slang, indirect goal descriptions (describe WHAT the user wants without naming the API method), "
        "short chat phrases, and synonyms. Do NOT start with 'please' or 'пожалуйста'. "
        "Return ONLY JSON: {\"ru\": [8 strings], \"en\": [8 strings]}."
    )
    todo = [m for m in meta if m[0] not in done]
    if limit > 0:
        todo = todo[:limit]
    print(f"SLANG_START cached={len(done)} todo={len(todo)}", flush=True)
    for idx, (act, hint) in enumerate(todo, 1):
        req = DQ.required_placeholders(act)
        ph_note = f"EVERY phrase MUST contain EXACT placeholders: {sorted(req)}." if req else "Do NOT use curly-brace placeholders."
        if act == "tasks.control":
            ph_note = "EVERY phrase MUST contain {id} and {cmd} (or {cmd_ru} for Russian)."
        user_msg = f"Method: {act}\nMeaning: {hint}\nPlaceholders: {ph_note}\nReturn 8 diverse informal Russian + 8 diverse informal English phrases."
        for att in range(3):
            try:
                data, dt, _ = JQ.chat_json(key, sys_msg, user_msg, max_tokens=4096, temp=0.75, timeout=180)
                ru_ok = [c for x in data.get("ru", []) if (c := DQ.clean_phrase(x, act, req))]
                en_ok = [c for x in data.get("en", []) if (c := DQ.clean_phrase(x, act, req))]
                if len(ru_ok) >= 4 and len(en_ok) >= 4:
                    rec = {"action": act, "ru": ru_ok[:8], "en": en_ok[:8]}
                    done[act] = rec
                    with open(cache_path, "a", encoding="utf-8") as f:
                        f.write(json.dumps(rec, ensure_ascii=False) + "\n")
                    print(f"  [{idx}/{len(todo)}] {act}: ru={len(rec['ru'])} en={len(rec['en'])} ({dt:.1f}s)", flush=True)
                    break
            except Exception as e:
                print(f"  [{idx}/{len(todo)}] {act} retry {att+1}: {e}", flush=True)
                time.sleep(1.5)
    return done


def build_augmented_dataset(base_dir: str, out_dir: str, done: dict[str, dict]) -> None:
    rng = random.Random(2027)
    base_tr = [json.loads(l) for l in open(os.path.join(base_dir, "train.jsonl"), encoding="utf-8") if l.strip()]
    base_va = [json.loads(l) for l in open(os.path.join(base_dir, "val.jsonl"), encoding="utf-8") if l.strip()]
    slang_rows = []
    # Reuse instantiate helpers from distill_qwen_56 / build_aparser_assets
    parsers = ["SE::Google", "SE::Yandex", "SE::Bing", "SE::DuckDuckGo", "HTML::LinkExtractor", "HTML::TextExtractor"]
    queries = ["docker", "aparser", "rust", "proxy", "linux", "embeddings"]
    files = ["report.csv", "dump.txt", "urls.txt", "queries.txt", "results.csv", "out.json"]
    cmds = [("pause", "пауза"), ("start", "запуск"), ("stop", "стоп"), ("resume", "продолжи")]
    for act, rec in sorted(done.items()):
        for lang, plist in (("ru", rec["ru"]), ("en", rec["en"])):
            for tmpl in plist:
                for k in range(3):
                    pid = rng.randint(1, 99)
                    p = rng.choice(parsers)
                    q = rng.choice(queries)
                    fn = rng.choice(files)
                    ce, cr = rng.choice(cmds)
                    txt = (tmpl.replace("{id}", str(pid)).replace("{p}", p)
                               .replace("{q}", q).replace("{f}", fn)
                               .replace("{cmd}", ce).replace("{cmd_ru}", cr))
                    if k == 2:
                        txt = add_mild_typos_ru_en(txt, rng)
                    obj = {"action": act}
                    if act in ("tasks.get", "tasks.getConfig", "tasks.update", "tasks.move",
                               "tasks.getResults", "tasks.getResultsLink", "tasks.deleteResults",
                               "tasks.getLogs", "scheduler.setActive", "scheduler.delete"):
                        obj["data"] = {"taskId": pid} if act.startswith("tasks.") else {"scheduleId": pid}
                    elif act == "tasks.control":
                        obj["data"] = {"taskId": pid, "command": ce}
                    slang_rows.append({"intent": act, "text": txt, "target": json.dumps(obj, ensure_ascii=False, separators=(",", ":"))})
    combined = list(base_tr) + slang_rows
    rng.shuffle(combined)
    with open(os.path.join(out_dir, "train.jsonl"), "w", encoding="utf-8") as f:
        for r in combined:
            f.write(json.dumps(r, ensure_ascii=False) + "\n")
    with open(os.path.join(out_dir, "val.jsonl"), "w", encoding="utf-8") as f:
        for r in base_va:
            f.write(json.dumps(r, ensure_ascii=False) + "\n")
    with open(os.path.join(out_dir, "bpe_corpus.txt"), "w", encoding="utf-8") as f:
        for r in combined:
            f.write(r["text"] + "\n")
    print(f"AUG_DONE base={len(base_tr)} slang={len(slang_rows)} total_train={len(combined)} val={len(base_va)} -> {out_dir}", flush=True)


if __name__ == "__main__":
    out_d = sys.argv[1] if len(sys.argv) > 1 else r"T:\tmp\e171-aparser-56s"
    base_d = sys.argv[2] if len(sys.argv) > 2 else r"T:\tmp\e171-aparser-56q"
    lim = int(sys.argv[3]) if len(sys.argv) > 3 else 0
    d = generate_slang(out_d, lim)
    if len(d) >= 56 or lim > 0:
        build_augmented_dataset(base_d, out_d, d)
