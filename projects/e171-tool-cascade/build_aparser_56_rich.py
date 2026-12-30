#!/usr/bin/env python3
"""Rich 56-method A-Parser API v2 RU/EN dataset (combinatorial paraphrases, strict held-out val)."""

import json
import os
import random
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import build_aparser_assets as BA
import build_aparser_56 as B56

# Verb synonyms split strictly between train and val (no exact template leakage!)
SHOW_TR = ("show", "list", "get", "display", "покажи", "выведи", "дай", "список")
SHOW_VA = ("fetch", "print", "получи", "посмотреть")
MAKE_TR = ("create", "add", "new", "make", "создай", "добавь", "новый", "заведи")
MAKE_VA = ("start", "spawn", "сделай", "сформируй")
DEL_TR = ("delete", "remove", "drop", "clear", "удали", "убери", "очисти", "сотри")
DEL_VA = ("wipe", "erase", "почисти", "уничтожь")
UPD_TR = ("update", "save", "set", "edit", "обнови", "сохрани", "задай", "измени")
UPD_VA = ("modify", "change", "поменяй", "перезапиши")
CHK_TR = ("check", "status", "info", "state", "проверь", "статус", "инфо", "состояние")
CHK_VA = ("inspect", "describe", "проверка", "сводка")

# (action, noun_tr, noun_va, verb_kind)
SPECS_56 = [
    ("server.ping", ("ping", "ping aparser", "health", "пинг", "пинг апарсера", "связь сервер"), ("heartbeat", "alive", "пинг сервера", "отклик апарсера"), None),
    ("server.info", ("server info", "aparser version", "queue stats", "инфо сервера", "версия апарсера", "очередь апарсера"), ("daemon status", "server telemetry", "статистика апарсера", "данные сервера"), None),
    ("server.update", ("aparser update", "server upgrade", "апарсер", "обновление сервера"), ("latest release", "версию апарсера"), "UPD"),
    ("server.restart", ("restart aparser", "reboot server", "restart daemon", "перезапусти апарсер", "рестарт сервера"), ("reload aparser", "перезагрузка парсера"), None),
    ("config.get", ("config", "settings", "configuration", "конфиг", "настройки", "конфигурацию"), ("global config", "параметры конфига"), "SHOW"),
    ("config.update", ("config", "settings", "main config", "конфиг", "настройки", "основной конфиг"), ("global settings", "параметры системы"), "UPD"),
    ("config.updateAdvanced", ("advanced config", "expert settings", "расширенный конфиг", "продвинутые настройки"), ("low level config", "экспертный конфиг"), "UPD"),
    ("requests.run", ("{p} {q}", "one request {p} {q}", "quick parse {p} {q}", "быстрый запрос {p} {q}", "спарси {p} {q}"), ("execute {p} {q}", "выполни {p} по {q}"), None),
    ("requests.batch", ("batch {p} {q}", "bulk parse {p} {q}", "пакетный запрос {p} {q}", "массовый парсинг {p} {q}"), ("multi request {p} {q}", "батч парсинг {p} {q}"), None),
    ("parserTest.start", ("parser test {p} {q}", "debug parser {p} {q}", "тест парсера {p} {q}", "отладка парсера {p} {q}"), ("test run {p} {q}", "прогон парсера {p} {q}"), "MAKE"),
    ("parserTest.getState", ("parser test state", "test progress", "статус теста парсера", "прогресс теста"), ("debug state", "ход отладки парсера"), "CHK"),
    ("parserTest.stop", ("stop parser test", "abort parser test", "останови тест парсера", "прерви тест парсера"), ("cancel debug test", "отмени отладку парсера"), None),
    ("templates.test", ("template syntax", "template render", "тест шаблона", "проверку шаблона"), ("template output", "рендер темплейта"), "CHK"),
    ("templates.getTools", ("template tools", "template helpers", "инструменты шаблонов", "функции шаблонизатора"), ("template funcs", "хелперы шаблонов"), "SHOW"),
    ("templates.setTools", ("template tools", "template helpers", "инструменты шаблонов", "функции шаблонов"), ("custom tools", "хелперы шаблонизатора"), "UPD"),
    ("tasks.list", ("tasks", "all tasks", "active jobs", "задачи", "все задания", "активные задачи"), ("queue jobs", "текущую очередь задач"), "SHOW"),
    ("tasks.create", ("task {p} {q}", "job {p} {q}", "задачу {p} {q}", "задание {p} {q}"), ("parse job {p} {q}", "новую задачу {p} {q}"), "MAKE"),
    ("tasks.get", ("task {id}", "job {id}", "задачу {id}", "задание {id}"), ("task state {id}", "статус задания {id}"), "CHK"),
    ("tasks.getBatch", ("tasks batch", "multiple tasks", "батч задач", "несколько задач"), ("group of tasks", "пачку задач"), "SHOW"),
    ("tasks.getConfig", ("task config {id}", "task settings {id}", "конфиг задачи {id}", "настройки задачи {id}"), ("job params {id}", "параметры задания {id}"), "SHOW"),
    ("tasks.update", ("task {id}", "job {id}", "задачу {id}", "задание {id}"), ("task options {id}", "параметры задачи {id}"), "UPD"),
    ("tasks.control", ("{cmd} task {id}", "task {id} {cmd}", "{cmd_ru} задачу {id}", "задача {id} {cmd_ru}"), ("control {cmd} {id}", "команда {cmd_ru} для {id}"), None),
    ("tasks.move", ("move task {id}", "reorder task {id}", "priority task {id}", "передвинь задачу {id}", "порядок задачи {id}"), ("shift job {id}", "смени приоритет {id}"), None),
    ("tasks.clearCompleted", ("completed tasks", "done jobs", "finished tasks", "завершенные задачи", "готовые задачи"), ("archived jobs", "выполненные задания"), "DEL"),
    ("tasks.getResults", ("results {id}", "task results {id}", "output {id}", "результаты задачи {id}", "выгрузку {id}"), ("exported rows {id}", "итоги задачи {id}"), "SHOW"),
    ("tasks.getResultsLink", ("results link {id}", "download url {id}", "ссылку на результат {id}", "url выгрузки {id}"), ("export link {id}", "ссылку скачать {id}"), "SHOW"),
    ("tasks.deleteResults", ("results {id}", "task output {id}", "результаты задачи {id}", "выгрузку задачи {id}"), ("saved output {id}", "файлы итога {id}"), "DEL"),
    ("tasks.listLogged", ("logged tasks", "tasks with logs", "задачи с логами", "логируемые задачи"), ("journaled jobs", "список задач с журналом"), "SHOW"),
    ("tasks.getLogs", ("task logs {id}", "log {id}", "логи задачи {id}", "журнал задачи {id}"), ("error log {id}", "вывод логов {id}"), "SHOW"),
    ("parsers.list", ("parsers", "available parsers", "парсеры", "доступные парсеры"), ("all modules", "модули парсеров"), "SHOW"),
    ("parsers.getInfo", ("parser {p}", "parser details {p}", "парсер {p}", "описание парсера {p}"), ("module info {p}", "сведения о {p}"), "CHK"),
    ("parsers.getAccounts", ("parser accounts {p}", "accounts {p}", "аккаунты парсера {p}", "учетки {p}"), ("auth accounts {p}", "профили {p}"), "SHOW"),
    ("parsers.listFiles", ("parser files {p}", "parser scripts {p}", "файлы парсера {p}", "скрипты {p}"), ("code files {p}", "файлы модуля {p}"), "SHOW"),
    ("parsers.readFile", ("read parser file {p} {f}", "open script {p} {f}", "прочитай файл парсера {p} {f}", "открой скрипт {p} {f}"), ("view code {p} {f}", "покажи исходник {p} {f}"), None),
    ("parsers.writeFile", ("write parser file {p} {f}", "save script {p} {f}", "запиши файл парсера {p} {f}", "сохрани скрипт {p} {f}"), ("overwrite code {p} {f}", "обнови исходник {p} {f}"), None),
    ("parsers.create", ("custom parser {p}", "parser {p}", "свой парсер {p}", "новый парсер {p}"), ("user module {p}", "кастомный парсер {p}"), "MAKE"),
    ("parsers.delete", ("custom parser {p}", "parser {p}", "парсер {p}", "кастомный парсер {p}"), ("module {p}", "свой модуль {p}"), "DEL"),
    ("presets.list", ("presets", "all presets", "пресеты", "все пресеты"), ("saved presets", "доступные пресеты"), "SHOW"),
    ("presets.get", ("preset details", "single preset", "пресет", "детали пресета"), ("preset body", "конфигурацию пресета"), "SHOW"),
    ("presets.set", ("preset", "preset config", "пресет", "настройки пресета"), ("new preset values", "данные пресета"), "UPD"),
    ("presets.delete", ("preset", "saved preset", "пресет", "старый пресет"), ("preset item", "ненужный пресет"), "DEL"),
    ("presets.rename", ("rename preset", "change preset name", "переименуй пресет", "смени имя пресета"), ("new preset title", "новое название пресета"), None),
    ("presets.setCategory", ("preset category", "preset folder", "категорию пресета", "папку пресета"), ("group for preset", "раздел пресета"), "UPD"),
    ("proxies.list", ("proxies", "proxy list", "прокси", "список прокси"), ("proxy pool", "пул прокси"), "SHOW"),
    ("proxies.listCheckers", ("proxy checkers", "checkers", "чекеры прокси", "чекеры"), ("all checkers", "список чекеров"), "SHOW"),
    ("proxies.setCheckerEnabled", ("enable proxy checker", "disable proxy checker", "включи чекер прокси", "выключи чекер прокси"), ("toggle checker state", "переключи чекер прокси"), None),
    ("proxies.restartChecker", ("restart proxy checker", "reload checker", "перезапусти чекер прокси", "рестарт чекера"), ("reboot proxy checker", "перезагрузи чекер"), None),
    ("proxies.setCheckerPreset", ("checker preset", "proxy checker preset", "пресет чекера", "пресет чекера прокси"), ("checker config", "конфиг чекера прокси"), "UPD"),
    ("proxies.deleteCheckerPreset", ("checker preset", "proxy checker preset", "пресет чекера", "пресет чекера прокси"), ("checker profile", "профиль чекера"), "DEL"),
    ("scheduler.list", ("schedule", "scheduler", "scheduled jobs", "расписание", "планировщик"), ("cron list", "задачи по расписанию"), "SHOW"),
    ("scheduler.upsert", ("schedule job", "scheduled task", "расписание", "задачу в планировщик"), ("cron entry", "запись расписания"), "MAKE"),
    ("scheduler.setActive", ("enable schedule {id}", "disable schedule {id}", "включи расписание {id}", "выключи расписание {id}"), ("toggle schedule {id}", "активируй расписание {id}"), None),
    ("scheduler.delete", ("schedule {id}", "scheduled job {id}", "расписание {id}", "запись расписания {id}"), ("cron {id}", "задачу планировщика {id}"), "DEL"),
    ("files.list", ("files", "result files", "файлы", "файлы результатов"), ("output directory", "список выгрузок"), "SHOW"),
    ("files.writeQuery", ("write query file {f}", "save queries {f}", "запиши файл запросов {f}", "сохрани запросы в {f}"), ("store query list {f}", "заполни файл {f}"), None),
    ("files.readResult", ("read result file {f}", "open output {f}", "прочитай файл результатов {f}", "открой файл {f}"), ("fetch file {f}", "выгрузи файл {f}"), None),
]

VERBS = {
    "SHOW": (SHOW_TR, SHOW_VA),
    "MAKE": (MAKE_TR, MAKE_VA),
    "DEL": (DEL_TR, DEL_VA),
    "UPD": (UPD_TR, UPD_VA),
    "CHK": (CHK_TR, CHK_VA),
}
PFX = ("", "please ", "пожалуйста ", "need ", "нужно ", "can you ", "можешь ")
SFX = ("", "?", ".", " now", " сейчас", " pls")


def gen_rich(rng: random.Random, n_per_method: int, split: str) -> list[dict]:
    rows = []
    p_pool = B56.PARSERS_TR if split == "train" else B56.PARSERS_VA
    q_pool = B56.Q_TR if split == "train" else B56.Q_VA
    f_pool = B56.FILES_TR if split == "train" else B56.FILES_VA
    id_pool = B56.IDS_TR if split == "train" else B56.IDS_VA
    for action, n_tr, n_va, vk in SPECS_56:
        nouns = n_tr if split == "train" else n_va
        for _ in range(n_per_method):
            noun = rng.choice(nouns)
            if vk is not None:
                vpool = VERBS[vk][0] if split == "train" else VERBS[vk][1]
                # Keep verb/noun language aligned when possible
                is_ru = any("\u0400" <= ch <= "\u04ff" for ch in noun)
                lang_vs = [v for v in vpool if any("\u0400" <= ch <= "\u04ff" for ch in v) == is_ru] or list(vpool)
                tmpl = f"{rng.choice(lang_vs)} {noun}"
            else:
                tmpl = noun
            # Also occasionally include explicit API action name (real user/MCP style)
            if split == "train" and rng.random() < 0.08:
                tmpl = f"{action} {noun}" if "{" in noun else action
            cmd, cmd_ru = rng.choice(B56.CTRL_M)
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
            rows.append({"intent": action, "text": text.strip(), "target": B56.build_target(action, slots)})
    rng.shuffle(rows)
    return rows


if __name__ == "__main__":
    out_dir = sys.argv[1] if len(sys.argv) > 1 else r"T:\tmp\e171-aparser-56r"
    openapi = sys.argv[2] if len(sys.argv) > 2 else r"T:\tmp\e171-aparser\openapi.json"
    os.makedirs(out_dir, exist_ok=True)
    assert len(SPECS_56) == 56, len(SPECS_56)
    BA.build_cards_bin(openapi, os.path.join(out_dir, "cards.bin"))
    rng = random.Random(2026)
    tr = gen_rich(rng, 220, "train")
    va = gen_rich(rng, 16, "val")
    BA.write_jsonl(os.path.join(out_dir, "train.jsonl"), tr)
    BA.write_jsonl(os.path.join(out_dir, "val.jsonl"), va)
    with open(os.path.join(out_dir, "bpe_corpus.txt"), "w", encoding="utf-8") as f:
        for r in tr:
            f.write(f"U: {r['text']}\nA: {r['target']}\n")
    print(f"RICH_56_OK methods=56 train={len(tr)} val={len(va)} -> {out_dir}")
