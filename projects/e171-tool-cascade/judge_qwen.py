#!/usr/bin/env python3
"""Independent LLM-as-a-judge evaluator using LiteLLM (un/qwen3.8-27b-gguf).

Reads API key strictly in memory from read-litellm-api-key.ps1 (never prints/stores it).
"""

import json
import os
import re
import subprocess
import sys
import time
import urllib.error
import urllib.request

ENDPOINT = "https://litellm.ayga.tech/v1/chat/completions"
MODEL = os.environ.get("E171_JUDGE_MODEL", "un/qwen3.8-27b-gguf")


def read_key() -> str:
    ps = os.path.join(os.environ["USERPROFILE"], r".pi\agent\scripts\read-litellm-api-key.ps1")
    key = subprocess.check_output(
        ["powershell.exe", "-NoProfile", "-NonInteractive", "-ExecutionPolicy", "Bypass", "-File", ps],
        text=True,
    ).strip()
    if not key:
        raise RuntimeError("LiteLLM API key is empty")
    return key


def extract_json_obj(text: str) -> dict:
    s = (text or "").strip()
    s = re.sub(r"^```(?:json)?\s*|\s*```$", "", s, flags=re.S).strip()
    i, j = s.find("{"), s.rfind("}")
    if i >= 0 and j > i:
        s = s[i : j + 1]
    return json.loads(s)


def chat_json(key: str, system: str, user: str, max_tokens: int = 1024, temp: float = 0.0, timeout: int = 180) -> tuple[dict, float, dict]:
    payload = {
        "model": MODEL,
        "messages": [
            {"role": "system", "content": system},
            {"role": "user", "content": user},
        ],
        "temperature": temp,
        "max_tokens": max_tokens,
    }
    req = urllib.request.Request(
        ENDPOINT,
        data=json.dumps(payload).encode("utf-8"),
        headers={"Authorization": f"Bearer {key}", "Content-Type": "application/json"},
    )
    t0 = time.perf_counter()
    with urllib.request.urlopen(req, timeout=timeout) as r:
        body = json.loads(r.read().decode("utf-8"))
    dt = time.perf_counter() - t0
    msg = body["choices"][0]["message"]
    content = msg.get("content") or ""
    if not content:
        raise RuntimeError(f"empty content (finish={body['choices'][0].get('finish_reason')}, usage={body.get('usage')})")
    return extract_json_obj(content), dt, body.get("usage") or {}


def judge_items(items: list[dict], out_path: str, mode: str = "aparser") -> list[dict]:
    key = read_key()
    if mode == "aparser":
        sys_p = (
            "You are a strict semantic judge for A-Parser HTTP API v2 tool calls. "
            "Score each item: 2=exact semantic match (right action and args), "
            "1=acceptable alternative action or missing minor arg, 0=wrong action or wrong/hallucinated args. "
            "Keep internal reasoning brief. "
            'Return JSON ONLY: {"scores":[{"id":0,"score":2,"action_ok":true,"args_ok":true,"reason":"short"}]}'
        )
    else:
        sys_p = (
            "You are a strict semantic judge for an embedded modem command assistant (JSON output). "
            "Score each item: 2=valid JSON and right command/args for the query, "
            "1=minor format issue or close command, 0=wrong command or broken/hallucinated output. "
            "Keep internal reasoning brief. "
            'Return JSON ONLY: {"scores":[{"id":0,"score":2,"action_ok":true,"args_ok":true,"reason":"short"}]}'
        )
    results = [None] * len(items)
    todo = []
    for idx, it in enumerate(items):
        if it["pred"] == it["gold"]:
            results[idx] = {**it, "score": 2, "action_ok": True, "args_ok": True, "reason": "exact_match"}
        else:
            todo.append((idx, it))
    batch_sz = 3
    for start in range(0, len(todo), batch_sz):
        batch = todo[start : start + batch_sz]
        lines = [f'{k}. query="{it["query"]}" | gold={it["gold"]} | pred={it["pred"]}' for k, (_, it) in enumerate(batch)]
        for att in range(3):
            try:
                obj, dt, usage = chat_json(key, sys_p, "\n".join(lines), max_tokens=4096, temp=0.05 * att, timeout=180)
                break
            except Exception as e:
                print(f"    retry {att+1}: {e}", flush=True)
                if att == 2:
                    obj, dt, usage = {"scores": []}, 0.0, {}
        by_id = {int(s["id"]): s for s in obj.get("scores", []) if "id" in s}
        for k, (orig_idx, it) in enumerate(batch):
            sc = by_id.get(k, {"score": -1, "action_ok": False, "args_ok": False, "reason": "missing"})
            results[orig_idx] = {**it, **sc}
        print(f"  judged mismatch {min(start + batch_sz, len(todo))}/{len(todo)} (exact_auto={len(items)-len(todo)}, {dt:.1f}s, tok={usage.get('completion_tokens')})", flush=True)
    with open(out_path, "w", encoding="utf-8") as f:
        for r in results:
            f.write(json.dumps(r, ensure_ascii=False) + "\n")
    valid = [r for r in results if r["score"] >= 0]
    avg = sum(r["score"] for r in valid) / max(1, len(valid))
    s2 = sum(1 for r in valid if r["score"] == 2)
    s1 = sum(1 for r in valid if r["score"] >= 1)
    aok = sum(1 for r in valid if r.get("action_ok"))
    print(f"JUDGE_SUMMARY mode={mode} n={len(valid)} mean_score={avg:.3f}/2.0 score2={s2/max(1,len(valid)):.3f} score>=1={s1/max(1,len(valid)):.3f} action_ok={aok/max(1,len(valid)):.3f}", flush=True)
    return results


if __name__ == "__main__":
    in_path, out_path = sys.argv[1], sys.argv[2]
    mode = sys.argv[3] if len(sys.argv) > 3 else "aparser"
    rows = [json.loads(l) for l in open(in_path, encoding="utf-8") if l.strip()]
    judge_items(rows, out_path, mode=mode)
