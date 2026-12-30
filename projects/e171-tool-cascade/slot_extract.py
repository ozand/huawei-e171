#!/usr/bin/env python3
"""Deterministic slot extractor for A-Parser API v2 free-form arguments.

Copies verbatim IDs, parser names (Domain::Name), commands, booleans, and
queries from user text so small E171 models never hallucinate unseen args.
"""

import re

PARSER_RE = re.compile(r"\b([A-Za-z0-9_]+::[A-Za-z0-9_]+)\b")
INT_RE = re.compile(r"\b(\d{1,8})\b")
QUOTED_RE = re.compile(r'["\']([^"\']+)["\']')
PATH_RE = re.compile(r"\b([A-Za-z0-9_./-]+\.(?:txt|csv|json|js|pm|xml|log))\b", re.I)

CMD_RULES = [
    ("pause", ("pause", "пауз", "приостанов")),
    ("resume", ("resume", "продолж", "возобнов", "старт")),
    ("stop", ("stop", "останов", "стоп", "прерв")),
    ("delete", ("delete", "remove", "удал", "сотр")),
]

BOOL_FALSE = ("disable", "deactivate", "off", "false", "выключ", "отключ", "выруб", "деактив")
BOOL_TRUE = ("enable", "on", "true", "включ", "актив")


def extract_slots(text: str) -> dict:
    low = text.lower()
    slots: dict = {}
    pm = PARSER_RE.search(text)
    if pm:
        slots["parser"] = pm.group(1)
    im = INT_RE.search(text)
    if im:
        slots["int_id"] = int(im.group(1))
    qm = QUOTED_RE.search(text)
    if qm:
        slots["query"] = qm.group(1)
    elif pm:
        tail = text[pm.end() :].strip(" ?.,:")
        tail = re.sub(r"^(?:for|по|query|запрос)\s+", "", tail, flags=re.I).strip()
        if tail:
            slots["query"] = tail
    fm = PATH_RE.search(text)
    if fm:
        slots["file"] = fm.group(1)
    for cmd, keys in CMD_RULES:
        if any(k in low for k in keys):
            slots["command"] = cmd
            break
    if any(k in low for k in BOOL_FALSE):
        slots["bool_val"] = False
    elif any(k in low for k in BOOL_TRUE):
        slots["bool_val"] = True
    return slots


def merge_slots(action: str, text: str, base_payload: dict | None = None) -> dict:
    """Merge verbatim extracted slots into an A-Parser API v2 request payload."""
    slots = extract_slots(text)
    data = dict((base_payload or {}).get("data") or {})

    if action in ("tasks.get", "tasks.getConfig", "tasks.getResults", "tasks.getResultsLink",
                  "tasks.deleteResults", "tasks.getLogs", "tasks.update"):
        if "int_id" in slots:
            data["taskId"] = slots["int_id"]
    elif action == "tasks.control":
        if "int_id" in slots:
            data["taskId"] = slots["int_id"]
        if "command" in slots:
            data["command"] = slots["command"]
    elif action == "tasks.move":
        if "int_id" in slots:
            data["taskId"] = slots["int_id"]
    elif action in ("requests.run", "requests.batch", "tasks.create", "parserTest.start"):
        if "parser" in slots:
            data["parser"] = slots["parser"]
        if "query" in slots:
            data["query"] = slots["query"]
    elif action in ("parsers.getInfo", "parsers.getAccounts", "parsers.listFiles",
                    "parsers.readFile", "parsers.writeFile", "parsers.create", "parsers.delete"):
        if "parser" in slots:
            data["parser"] = slots["parser"]
        if "file" in slots:
            data["file"] = slots["file"]
    elif action == "proxies.setCheckerEnabled":
        if "bool_val" in slots:
            data["enabled"] = slots["bool_val"]
    elif action == "scheduler.setActive":
        if "int_id" in slots:
            data["scheduleId"] = slots["int_id"]
        if "bool_val" in slots:
            data["active"] = slots["bool_val"]
    elif action == "scheduler.delete":
        if "int_id" in slots:
            data["scheduleId"] = slots["int_id"]
    elif action == "tasks.getBatch":
        ids = [int(x) for x in INT_RE.findall(text)]
        if ids:
            data["taskIds"] = ids
    elif action == "parserTest.getState":
        um = re.search(r"\b([A-Za-z0-9_-]{8,})\b", text)
        if um and "::" not in um.group(1):
            data.setdefault("uid", um.group(1))
    elif action == "presets.get":
        low = text.lower()
        if "parser" in slots:
            data.setdefault("kind", "parser")
            data.setdefault("parser", slots["parser"])
        elif "конфиг" in low or "config" in low:
            data.setdefault("kind", "config")
        else:
            data.setdefault("kind", "task")
        if "query" in slots:
            data.setdefault("preset", slots["query"])
    elif action == "presets.list":
        low = text.lower()
        if "parser" in slots:
            data.setdefault("kind", "parser")
            data.setdefault("parser", slots["parser"])
        elif "конфиг" in low or "config" in low:
            data.setdefault("kind", "config")
        else:
            data.setdefault("kind", "task")
    elif action == "files.list":
        low = text.lower()
        if "запрос" in low or "quer" in low:
            data.setdefault("root", "queries")
        else:
            data.setdefault("root", "results")
    elif action in ("files.readResult", "files.writeQuery"):
        if "file" in slots:
            data["path"] = slots["file"]

    out = {"action": action}
    if data:
        out["data"] = data
    return out
