#!/usr/bin/env python3
"""Build ECDX v1 OpenAPI card index (all 56 A-Parser v2 methods) + RU/EN dataset."""

import json
import os
import random
import struct
import sys

ECDX_MAGIC = 0x45434458
ECDX_VERSION = 1
KEY_LEN = 32

# 16 core A-Parser API v2 actions for tool-calling training
CORE_SPECS = [
    ("server.ping", ["ping", "ping aparser", "is aparser alive", "check server", "health check",
                     "пинг", "пинг апарсер", "проверь сервер", "апарсер жив", "проверка связи",
                     "ping server", "живой ли парсер"],
     None, lambda a: '{"action":"server.ping"}'),
    ("server.info", ["server info", "aparser status", "show version", "active tasks count", "queue stats",
                     "инфо сервера", "статус апарсера", "версия апарсера", "состояние сервера", "очередь задач",
                     "system info", "статистика сервера"],
     None, lambda a: '{"action":"server.info"}'),
    ("server.restart", ["restart aparser", "restart server", "reboot aparser",
                        "перезапусти апарсер", "рестарт сервера", "перезагрузка апарсера",
                        "restart daemon", "перезапусти парсер"],
     None, lambda a: '{"action":"server.restart"}'),
    ("config.get", ["get config", "show settings", "read config", "current config",
                    "покажи конфиг", "настройки апарсера", "прочитай конфигурацию", "текущий конфиг",
                    "dump config", "параметры конфига"],
     None, lambda a: '{"action":"config.get"}'),
    ("requests.run", ["run {p} for {q}", "quick parse {p} {q}", "search {p} {q}", "one request {p} {q}",
                      "быстрый запрос {p} {q}", "спарси {p} {q}", "запусти {p} по {q}", "поиск {p} {q}",
                      "проверь {p} {q}", "execute {p} {q}"],
     ("SE::Google", "SE::Bing", "HTML::LinkExtractor", "Net::DNS"),
     lambda a: f'{{"action":"requests.run","data":{{"parser":"{a[0]}","query":"{a[1]}"}}}}'),
    ("tasks.list", ["list tasks", "show tasks", "all tasks", "active jobs", "queue list",
                    "список задач", "покажи задачи", "все задания", "активные задачи", "что в очереди",
                    "get tasks", "текущие задачи"],
     None, lambda a: '{"action":"tasks.list"}'),
    ("tasks.create", ["create task {p} {q}", "new task {p} {q}", "add task {p} {q}", "queue {p} {q}",
                      "создай задачу {p} {q}", "добавь задачу {p} {q}", "новая задача {p} {q}", "поставь в очередь {p} {q}",
                      "schedule task {p} {q}", "заведи задание {p} {q}"],
     ("SE::Google", "SE::Bing", "HTML::LinkExtractor", "Net::DNS"),
     lambda a: f'{{"action":"tasks.create","data":{{"parser":"{a[0]}","query":"{a[1]}"}}}}'),
    ("tasks.get", ["task status {id}", "get task {id}", "check task {id}", "info task {id}",
                   "статус задачи {id}", "покажи задачу {id}", "проверь задачу {id}", "инфо задачи {id}",
                   "state of task {id}", "данные задачи {id}"],
     "ID", lambda a: f'{{"action":"tasks.get","data":{{"taskId":{a}}}}}'),
    ("tasks.control", ["{cmd} task {id}", "task {id} {cmd}", "set task {id} {cmd}",
                       "{cmd_ru} задачу {id}", "задача {id} {cmd_ru}", "выполни {cmd_ru} для {id}",
                       "apply {cmd} on {id}", "сделай {cmd_ru} задаче {id}"],
     "CTRL", lambda a: f'{{"action":"tasks.control","data":{{"taskId":{a[0]},"command":"{a[1]}"}}}}'),
    ("tasks.getResults", ["results for task {id}", "get results {id}", "show output {id}",
                          "результаты задачи {id}", "выгрузка задачи {id}", "покажи результат {id}",
                          "fetch results {id}", "итог задачи {id}"],
     "ID", lambda a: f'{{"action":"tasks.getResults","data":{{"taskId":{a}}}}}'),
    ("tasks.clearCompleted", ["clear completed tasks", "clean done tasks", "remove finished",
                              "очисти завершенные", "удали готовые задачи", "почисти историю задач",
                              "cleanup tasks", "убрать завершенные задачи"],
     None, lambda a: '{"action":"tasks.clearCompleted"}'),
    ("parsers.list", ["list parsers", "available parsers", "show parsers",
                      "список парсеров", "какие парсеры есть", "покажи парсеры",
                      "all parsers", "доступные парсеры"],
     None, lambda a: '{"action":"parsers.list"}'),
    ("presets.list", ["list presets", "show presets", "available presets",
                      "список пресетов", "покажи пресеты", "все пресеты",
                      "get presets", "доступные пресеты"],
     None, lambda a: '{"action":"presets.list"}'),
    ("proxies.list", ["list proxies", "show proxies", "proxy status",
                      "список прокси", "покажи прокси", "статус прокси",
                      "get proxies", "активные прокси"],
     None, lambda a: '{"action":"proxies.list"}'),
    ("scheduler.list", ["list schedule", "show scheduler", "scheduled jobs",
                        "список расписания", "покажи планировщик", "задачи по расписанию",
                        "get scheduler", "график задач"],
     None, lambda a: '{"action":"scheduler.list"}'),
    ("files.list", ["list files", "show files", "result files",
                    "список файлов", "покажи файлы", "файлы результатов",
                    "get files", "какие файлы есть"],
     None, lambda a: '{"action":"files.list"}'),
]

QUERIES_TRAIN = ["seo", "python", "news", "shop", "rust", "linux"]
QUERIES_VAL = ["docker", "modem", "aparser", "music"]
CTRL_MAP = [("pause", "пауза"), ("resume", "продолжи"), ("stop", "останови"), ("delete", "удали")]
IDS_TRAIN = [7, 12, 18, 25, 42, 55, 64, 99]
IDS_VAL = [11, 23, 37, 71, 88]
PREFIXES = ["", "please ", "пожалуйста ", "need ", "нужно ", "can you "]
SUFFIXES = ["", "?", ".", " now", " сейчас"]


def build_cards_bin(openapi_path: str, out_path: str) -> int:
    spec = json.load(open(openapi_path, encoding="utf-8"))
    one_of = spec["components"]["schemas"]["ApiV2Request"]["oneOf"]
    cards = []
    for entry in one_of:
        props = entry.get("properties", {})
        action = props.get("action", {}).get("const")
        if not action:
            continue
        domain = action.split(".", 1)[0]
        data_sch = props.get("data")
        ex = data_sch.get("example") if isinstance(data_sch, dict) else None
        keys = list(ex.keys()) if isinstance(ex, dict) else []
        ex_s = json.dumps(ex, ensure_ascii=False, separators=(",", ":")) if ex is not None else "{}"
        if len(ex_s) > 180:
            ex_s = ex_s[:177] + "..."
        text = f"POST /API/v2 | domain={domain} | keys={','.join(keys) or 'none'}\nexample={ex_s}"
        cards.append((action, text.encode("utf-8")))

    cards.sort(key=lambda kv: kv[0])
    hdr_sz = 12
    idx_sz = len(cards) * (KEY_LEN + 8)
    cur_off = hdr_sz + idx_sz
    entries = bytearray()
    payload = bytearray()
    for action, blob in cards:
        kb = action.encode("utf-8")[: KEY_LEN - 1]
        kb += b"\x00" * (KEY_LEN - len(kb))
        entries += kb + struct.pack("<2I", cur_off, len(blob))
        payload += blob
        cur_off += len(blob)

    with open(out_path, "wb") as f:
        f.write(struct.pack("<3I", ECDX_MAGIC, ECDX_VERSION, len(cards)))
        f.write(entries)
        f.write(payload)
        sz = f.tell()
    print(f"ECDX_OK cards={len(cards)} size_b={sz} index_b={hdr_sz + idx_sz} -> {out_path}")
    return len(cards)


def gen_split(rng: random.Random, n: int, split: str) -> list[dict]:
    rows = []
    q_pool = QUERIES_TRAIN if split == "train" else QUERIES_VAL
    id_pool = IDS_TRAIN if split == "train" else IDS_VAL
    for _ in range(n):
        action, phrases, arg_spec, json_fn = rng.choice(CORE_SPECS)
        cut = max(1, len(phrases) - 2)
        tmpl = rng.choice(phrases[:cut] if split == "train" else phrases[cut:])
        if isinstance(arg_spec, tuple):
            p = rng.choice(arg_spec)
            q = rng.choice(q_pool)
            text = tmpl.format(p=p, q=q)
            target = json_fn((p, q))
        elif arg_spec == "ID":
            tid = rng.choice(id_pool)
            text = tmpl.format(id=tid)
            target = json_fn(tid)
        elif arg_spec == "CTRL":
            tid = rng.choice(id_pool)
            cmd, cmd_ru = rng.choice(CTRL_MAP)
            text = tmpl.format(id=tid, cmd=cmd, cmd_ru=cmd_ru)
            target = json_fn((tid, cmd))
        else:
            text = tmpl
            target = json_fn(None)
        if split == "train":
            text = rng.choice(PREFIXES) + text + rng.choice(SUFFIXES)
            if rng.random() < 0.15:
                text = text.upper()
        else:
            text = rng.choice(["", "пожалуйста ", "please "]) + text + rng.choice(["", "?"])
            if rng.random() < 0.2:
                text = text.upper()
        rows.append({"intent": action, "text": text.strip(), "target": target})
    return rows


def write_jsonl(path: str, rows: list[dict]) -> None:
    with open(path, "w", encoding="utf-8") as f:
        for r in rows:
            f.write(json.dumps(r, ensure_ascii=False) + "\n")


if __name__ == "__main__":
    openapi_path = sys.argv[1] if len(sys.argv) > 1 else r"T:\tmp\e171-aparser\openapi.json"
    out_dir = sys.argv[2] if len(sys.argv) > 2 else r"T:\tmp\e171-aparser"
    os.makedirs(out_dir, exist_ok=True)
    build_cards_bin(openapi_path, os.path.join(out_dir, "cards.bin"))
    rng = random.Random(2026)
    train_rows = gen_split(rng, 4000, "train")
    val_rows = gen_split(rng, 480, "val")
    write_jsonl(os.path.join(out_dir, "train.jsonl"), train_rows)
    write_jsonl(os.path.join(out_dir, "val.jsonl"), val_rows)
    with open(os.path.join(out_dir, "bpe_corpus.txt"), "w", encoding="utf-8") as f:
        for r in train_rows:
            f.write(f"U: {r['text']}\nA: {r['target']}\n")
    print(f"DATASET_OK train={len(train_rows)} val={len(val_rows)} methods={len(CORE_SPECS)} -> {out_dir}")
