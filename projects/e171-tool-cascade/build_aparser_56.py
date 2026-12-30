#!/usr/bin/env python3
"""Generate RU/EN dataset covering ALL 56 official A-Parser API v2 methods."""

import json
import os
import random
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import build_aparser_assets as BA

# Natural RU/EN stem phrases per domain+method covering all 56 methods
ALL_56_PHRASES = {
    "server.ping": ["ping server", "ping aparser", "health check", "пинг апарсер", "проверь связь с сервером", "сервер жив"],
    "server.info": ["server info", "aparser status", "version info", "инфо сервера", "статус апарсера", "версия и очередь"],
    "server.update": ["update aparser", "check updates", "upgrade server", "обнови апарсер", "проверь обновления", "апдейт сервера"],
    "server.restart": ["restart aparser", "reboot server", "restart daemon", "перезапусти апарсер", "рестарт сервера", "перезагрузи парсер"],
    "config.get": ["get config", "show settings", "read config", "покажи конфиг", "настройки апарсера", "прочитай конфиг"],
    "config.update": ["update config", "change settings", "save config", "обнови конфиг", "измени настройки", "сохрани конфиг"],
    "config.updateAdvanced": ["update advanced config", "advanced settings", "edit expert config", "расширенный конфиг", "продвинутые настройки", "измени advanced конфиг"],
    "requests.run": ["run {p} {q}", "quick parse {p} {q}", "one request {p} {q}", "быстрый запрос {p} {q}", "спарси {p} {q}", "выполни {p} по {q}"],
    "requests.batch": ["batch run {p} {q}", "batch requests {p} {q}", "bulk parse {p} {q}", "пакетный запрос {p} {q}", "массовый парсинг {p} {q}", "батч {p} {q}"],
    "parserTest.start": ["start parser test {p} {q}", "test parser {p} {q}", "debug parser {p} {q}", "запусти тест парсера {p} {q}", "протестируй парсер {p} {q}", "отладка парсера {p} {q}"],
    "parserTest.getState": ["parser test state", "test progress", "status of parser test", "статус теста парсера", "прогресс теста", "состояние отладки парсера"],
    "parserTest.stop": ["stop parser test", "abort test", "cancel parser test", "останови тест парсера", "прерви тест", "отмени отладку парсера"],
    "templates.test": ["test template", "render template", "check template syntax", "проверь шаблон", "тест шаблона", "отрендери темплейт"],
    "templates.getTools": ["get template tools", "template helpers", "list template functions", "инструменты шаблонов", "функции шаблонизатора", "покажи tools шаблонов"],
    "templates.setTools": ["set template tools", "save template helpers", "update template tools", "сохрани инструменты шаблонов", "обнови tools шаблонов", "задай функции шаблонов"],
    "tasks.list": ["list tasks", "show all tasks", "active jobs", "список задач", "покажи задачи", "все задания в очереди"],
    "tasks.create": ["create task {p} {q}", "add task {p} {q}", "new job {p} {q}", "создай задачу {p} {q}", "добавь задачу {p} {q}", "новое задание {p} {q}"],
    "tasks.get": ["get task {id}", "task status {id}", "check task {id}", "статус задачи {id}", "покажи задачу {id}", "проверь задачу {id}"],
    "tasks.getBatch": ["get tasks batch", "batch task info", "multiple tasks state", "статус нескольких задач", "батч статус задач", "инфо по списку задач"],
    "tasks.getConfig": ["get task config {id}", "task settings {id}", "config of task {id}", "конфиг задачи {id}", "настройки задания {id}", "параметры задачи {id}"],
    "tasks.update": ["update task {id}", "edit task {id}", "modify job {id}", "обнови задачу {id}", "измени задачу {id}", "редактируй задание {id}"],
    "tasks.control": ["{cmd} task {id}", "task {id} {cmd}", "control task {id} {cmd}", "{cmd_ru} задачу {id}", "задача {id} {cmd_ru}", "управляй задачей {id} {cmd_ru}"],
    "tasks.move": ["move task {id}", "reorder task {id}", "change task priority {id}", "передвинь задачу {id}", "измени порядок задачи {id}", "приоритет задачи {id}"],
    "tasks.clearCompleted": ["clear completed tasks", "clean done jobs", "remove finished tasks", "очисти завершенные задачи", "удали готовые задачи", "почисти историю задач"],
    "tasks.getResults": ["get results {id}", "results for task {id}", "show output {id}", "результаты задачи {id}", "выгрузка задачи {id}", "покажи результат {id}"],
    "tasks.getResultsLink": ["results link {id}", "download url task {id}", "get export link {id}", "ссылка на результат {id}", "url выгрузки задачи {id}", "ссылка скачать {id}"],
    "tasks.deleteResults": ["delete results {id}", "remove output {id}", "wipe task results {id}", "удали результаты задачи {id}", "очисти выгрузку {id}", "сотри результат {id}"],
    "tasks.listLogged": ["list logged tasks", "tasks with logs", "logged jobs", "задачи с логами", "список логируемых задач", "где есть логи задач"],
    "tasks.getLogs": ["get logs task {id}", "show task log {id}", "task logs {id}", "логи задачи {id}", "покажи лог {id}", "журнал задачи {id}"],
    "parsers.list": ["list parsers", "available parsers", "all parsers", "список парсеров", "доступные парсеры", "покажи парсеры"],
    "parsers.getInfo": ["parser info {p}", "info about {p}", "describe parser {p}", "инфо парсера {p}", "описание {p}", "детали парсера {p}"],
    "parsers.getAccounts": ["parser accounts {p}", "accounts for {p}", "list accounts {p}", "аккаунты парсера {p}", "список аккаунтов {p}", "учетки для {p}"],
    "parsers.listFiles": ["list parser files {p}", "files of parser {p}", "parser scripts {p}", "файлы парсера {p}", "скрипты {p}", "список файлов {p}"],
    "parsers.readFile": ["read parser file {p} {f}", "open parser script {p} {f}", "show file {p} {f}", "прочитай файл парсера {p} {f}", "открой скрипт {p} {f}", "покажи код {p} {f}"],
    "parsers.writeFile": ["write parser file {p} {f}", "save parser script {p} {f}", "update file {p} {f}", "запиши файл парсера {p} {f}", "сохрани скрипт {p} {f}", "обнови код {p} {f}"],
    "parsers.create": ["create parser {p}", "new custom parser {p}", "add parser {p}", "создай парсер {p}", "новый свой парсер {p}", "добавь парсер {p}"],
    "parsers.delete": ["delete parser {p}", "remove custom parser {p}", "drop parser {p}", "удали парсер {p}", "убери кастомный парсер {p}", "сотри парсер {p}"],
    "presets.list": ["list presets", "show presets", "all presets", "список пресетов", "покажи пресеты", "все пресеты"],
    "presets.get": ["get preset", "show preset details", "read preset", "покажи пресет", "открой пресет", "детали пресета"],
    "presets.set": ["save preset", "set preset", "create preset", "сохрани пресет", "задай пресет", "создай пресет"],
    "presets.delete": ["delete preset", "remove preset", "drop preset", "удали пресет", "убери пресет", "сотри пресет"],
    "presets.rename": ["rename preset", "change preset name", "move preset name", "переименуй пресет", "смени имя пресета", "новое название пресета"],
    "presets.setCategory": ["set preset category", "move preset category", "preset folder", "категория пресета", "перенеси пресет в категорию", "папка пресета"],
    "proxies.list": ["list proxies", "show proxies", "proxy stats", "список прокси", "покажи прокси", "статус прокси"],
    "proxies.listCheckers": ["list proxy checkers", "show checkers", "available proxy checkers", "список чекеров прокси", "покажи чекеры", "все чекеры прокси"],
    "proxies.setCheckerEnabled": ["enable proxy checker", "disable proxy checker", "toggle checker", "включи чекер прокси", "выключи чекер прокси", "переключи чекер"],
    "proxies.restartChecker": ["restart proxy checker", "reload checker", "reboot proxy checker", "перезапусти чекер прокси", "рестарт чекера", "перезагрузи чекер"],
    "proxies.setCheckerPreset": ["set checker preset", "save proxy checker preset", "update checker preset", "сохрани пресет чекера", "задай пресет чекера прокси", "обнови пресет чекера"],
    "proxies.deleteCheckerPreset": ["delete checker preset", "remove proxy checker preset", "drop checker preset", "удали пресет чекера", "убери пресет чекера прокси", "сотри пресет чекера"],
    "scheduler.list": ["list schedule", "show scheduler", "scheduled tasks", "список расписания", "покажи планировщик", "задачи по расписанию"],
    "scheduler.upsert": ["upsert schedule", "create schedule job", "add scheduled task", "создай расписание", "добавь задачу в планировщик", "обнови расписание"],
    "scheduler.setActive": ["enable schedule {id}", "disable schedule {id}", "toggle schedule {id}", "включи расписание {id}", "выключи расписание {id}", "активируй расписание {id}"],
    "scheduler.delete": ["delete schedule {id}", "remove schedule {id}", "drop scheduled job {id}", "удали расписание {id}", "убери из планировщика {id}", "сотри расписание {id}"],
    "files.list": ["list files", "show result files", "dir files", "список файлов", "файлы результатов", "покажи файлы"],
    "files.writeQuery": ["write query file {f}", "save queries to {f}", "create query list {f}", "запиши файл запросов {f}", "сохрани запросы в {f}", "создай список {f}"],
    "files.readResult": ["read result file {f}", "open output file {f}", "download file {f}", "прочитай файл результатов {f}", "открой файл {f}", "выгрузка файла {f}"],
}


PARSERS_TR = ("SE::Google", "SE::Bing", "HTML::LinkExtractor", "Net::DNS")
PARSERS_VA = ("SE::Yandex", "SE::DuckDuckGo", "HTML::TextExtractor")
FILES_TR = ("queries.txt", "results.csv", "custom.js", "list.txt")
FILES_VA = ("docker_out.csv", "new_urls.txt", "dump.json")
Q_TR = ("seo", "python", "news", "shop", "rust", "linux")
Q_VA = ("docker", "modem", "aparser", "music")
IDS_TR = (7, 12, 18, 25, 42, 55, 64, 99)
IDS_VA = (11, 23, 37, 71, 88)
CTRL_M = (("pause", "пауза"), ("resume", "продолжи"), ("stop", "останови"), ("delete", "удали"))
PFX = ("", "please ", "пожалуйста ", "need ", "нужно ")
SFX = ("", "?", ".", " now", " сейчас")


def build_target(action: str, slots: dict) -> str:
    data = {}
    if action in ("requests.run", "requests.batch", "tasks.create", "parserTest.start"):
        data = {"parser": slots["p"], "query": slots["q"]}
    elif action in ("tasks.get", "tasks.getConfig", "tasks.update", "tasks.move",
                    "tasks.getResults", "tasks.getResultsLink", "tasks.deleteResults", "tasks.getLogs"):
        data = {"taskId": slots["id"]}
    elif action == "tasks.control":
        data = {"taskId": slots["id"], "command": slots["cmd"]}
    elif action in ("parsers.getInfo", "parsers.getAccounts", "parsers.listFiles", "parsers.create", "parsers.delete"):
        data = {"parser": slots["p"]}
    elif action in ("parsers.readFile", "parsers.writeFile"):
        data = {"parser": slots["p"], "file": slots["f"]}
    elif action == "scheduler.setActive":
        data = {"scheduleId": slots["id"], "active": slots["active"]}
    elif action == "scheduler.delete":
        data = {"scheduleId": slots["id"]}
    elif action in ("files.writeQuery", "files.readResult"):
        data = {"file": slots["f"]}
    obj = {"action": action}
    if data:
        obj["data"] = data
    return json.dumps(obj, ensure_ascii=False, separators=(",", ":"))


def gen_56(rng: random.Random, n_per_method: int, split: str) -> list[dict]:
    rows = []
    p_pool = PARSERS_TR if split == "train" else PARSERS_VA
    q_pool = Q_TR if split == "train" else Q_VA
    f_pool = FILES_TR if split == "train" else FILES_VA
    id_pool = IDS_TR if split == "train" else IDS_VA
    for action, phrases in sorted(ALL_56_PHRASES.items()):
        # Strict held-out: 4 train phrases, 2 unseen val phrases per method (1 EN + 1 RU)
        pool = [phrases[0], phrases[1], phrases[3], phrases[4]] if split == "train" else [phrases[2], phrases[5]]
        for _ in range(n_per_method):
            tmpl = rng.choice(pool)
            cmd, cmd_ru = rng.choice(CTRL_M)
            active = ("включ" in tmpl or "enable" in tmpl) if ("enable" in tmpl or "disable" in tmpl or "включ" in tmpl or "выключ" in tmpl) else rng.choice((True, False))
            slots = {"p": rng.choice(p_pool), "q": rng.choice(q_pool), "f": rng.choice(f_pool),
                     "id": rng.choice(id_pool), "cmd": cmd, "cmd_ru": cmd_ru, "active": active}
            text = tmpl.format(**slots)
            if split == "train":
                text = rng.choice(PFX) + text + rng.choice(SFX)
                if rng.random() < 0.15:
                    text = text.upper()
            else:
                text = rng.choice(["", "пожалуйста ", "please "]) + text + rng.choice(["", "?"])
                if rng.random() < 0.2:
                    text = text.upper()
            rows.append({"intent": action, "text": text.strip(), "target": build_target(action, slots)})
    rng.shuffle(rows)
    return rows


if __name__ == "__main__":
    out_dir = sys.argv[1] if len(sys.argv) > 1 else r"T:\tmp\e171-aparser-56"
    openapi = sys.argv[2] if len(sys.argv) > 2 else r"T:\tmp\e171-aparser\openapi.json"
    os.makedirs(out_dir, exist_ok=True)
    assert len(ALL_56_PHRASES) == 56, f"Expected 56, got {len(ALL_56_PHRASES)}"
    BA.build_cards_bin(openapi, os.path.join(out_dir, "cards.bin"))
    rng = random.Random(2026)
    tr = gen_56(rng, 140, "train")
    va = gen_56(rng, 12, "val")
    BA.write_jsonl(os.path.join(out_dir, "train.jsonl"), tr)
    BA.write_jsonl(os.path.join(out_dir, "val.jsonl"), va)
    with open(os.path.join(out_dir, "bpe_corpus.txt"), "w", encoding="utf-8") as f:
        for r in tr:
            f.write(f"U: {r['text']}\nA: {r['target']}\n")
    print(f"DATASET_56_OK methods={len(ALL_56_PHRASES)} train={len(tr)} val={len(va)} -> {out_dir}")
