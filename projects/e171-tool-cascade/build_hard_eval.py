#!/usr/bin/env python3
"""Build strictly disjoint blind hard_40 OOD eval set (24 RU + 16 EN).

Checks zero overlap with train.jsonl, val.jsonl, and hard_16.json.
Never feed this file into training prompts, synonym tables, or hard negatives.
"""

import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "e171-edgecoder"))
import sf_tok as ST

HARD_40 = [
    ("config.get",                  "ru_col", "покажи текущие параметры конфига"),
    ("config.update",               "ru_col", "поменяй общую настройку числа потоков"),
    ("config.updateAdvanced",       "ru_col", "подкрути расширенные опции ядра"),
    ("files.list",                  "ru_col", "какие файлики лежат в папке результатов"),
    ("files.readResult",            "ru_col", "открой глянуть содержимое файла dump.csv"),
    ("files.writeQuery",            "ru_col", "залей список урлов в текстовик queries.txt"),
    ("parserTest.getState",         "ru_col", "добежал ли тестовый прогон парсера"),
    ("parserTest.start",            "ru_col", "прогони пробный тест экстрактора на строке"),
    ("parserTest.stop",             "ru_col", "оборви текущий тест парсера"),
    ("parsers.create",              "ru_col", "заведи новый кастомный модуль парсинга"),
    ("parsers.delete",              "ru_col", "выкини ненужный кастомный парсер"),
    ("parsers.getAccounts",         "ru_col", "какие учетки привязаны к парсеру яндекса"),
    ("parsers.getInfo",             "ru_col", "дай подробности и описание модуля гугл"),
    ("parsers.readFile",            "ru_col", "прочитай конфиг-файл внутри парсера"),
    ("parsers.writeFile",           "ru_col", "перезапиши словарь внутри модуля"),
    ("presets.get",                 "ru_col", "покажи содержимое сохраненного пресета"),
    ("presets.list",                "ru_col", "что вообще есть из готовых пресетов"),
    ("presets.rename",              "ru_col", "дай другое название этому шаблону настроек"),
    ("presets.set",                 "ru_col", "сохрани текущие параметры как пресет"),
    ("presets.setCategory",         "ru_col", "переложи пресет в другую папку категорий"),
    ("proxies.listCheckers",        "ru_col", "какие чекеры проксей вообще настроены"),
    ("proxies.setCheckerEnabled",   "ru_col", "выруби автопроверку прокси на время"),
    ("requests.run",                "ru_col", "дерни один разовый запрос через яндекс"),
    ("scheduler.delete",            "ru_col", "убери задачу из крона навсегда"),
    ("scheduler.setActive",         "en_col", "mute scheduled job 14 temporarily"),
    ("scheduler.upsert",            "en_col", "put a nightly recurring run on the calendar"),
    ("server.restart",              "en_col", "bounce the whole scraping daemon"),
    ("server.update",               "en_col", "upgrade the engine to the latest release"),
    ("tasks.clearCompleted",        "en_col", "clean out finished jobs from the queue"),
    ("tasks.create",                "en_col", "spin up a fresh crawl job for google"),
    ("tasks.deleteResults",         "en_col", "wipe saved output files for job 31"),
    ("tasks.get",                   "en_col", "inspect details of running job 12"),
    ("tasks.getBatch",              "en_col", "fetch status for jobs 4, 7 and 9 together"),
    ("tasks.getConfig",             "en_col", "show the exact settings job 22 runs with"),
    ("tasks.getLogs",               "en_col", "pull the console trace for failed job 63"),
    ("tasks.getResults",            "en_col", "grab collected rows produced by job 41"),
    ("tasks.list",                  "en_col", "what jobs are queued or running now"),
    ("tasks.listLogged",            "en_col", "which jobs have saved log files"),
    ("tasks.move",                  "en_col", "push job 8 to the top of the queue"),
    ("templates.test",              "en_col", "dry-run how this output template formats"),
]


def main():
    tok_path = sys.argv[1] if len(sys.argv) > 1 else r"T:\tmp\e171-edgecoder\ec61\tokenizer.json"
    vmap_path = sys.argv[2] if len(sys.argv) > 2 else r"T:\tmp\e171-edgecoder\ec61_out\vocab_map.json"
    data_dir = sys.argv[3] if len(sys.argv) > 3 else r"T:\tmp\e171-aparser-56q"
    hard16_path = sys.argv[4] if len(sys.argv) > 4 else r"T:\tmp\e171-edgecoder\ec61_loop_out\hard_16.json"
    out_prefix = sys.argv[5] if len(sys.argv) > 5 else r"T:\tmp\e171-edgecoder\ec61_loop_out\hard_40"

    tok = ST.UnigramTok(tok_path)
    vm = json.load(open(vmap_path, encoding="utf-8"))
    vmap = {int(k): int(v) for k, v in vm["orig_to_compact"].items()}
    unk = vmap.get(tok.unk_id, 3)
    enc = lambda t, ml=28: ",".join(str(vmap.get(i, unk)) for i in tok.encode(t, ml))

    seen = set()
    for fn in ("train.jsonl", "val.jsonl"):
        p = os.path.join(data_dir, fn)
        if os.path.exists(p):
            for l in open(p, encoding="utf-8"):
                if l.strip():
                    seen.add(json.loads(l)["text"].strip().lower())
    if os.path.exists(hard16_path):
        for r in json.load(open(hard16_path, encoding="utf-8")):
            seen.add(r["text"].strip().lower())

    rows = []
    for act, cat, txt in HARD_40:
        low = txt.strip().lower()
        assert low not in seen, f"Overlap detected: {txt}"
        rows.append({"intent": act, "cat": cat, "text": txt, "ids": enc(txt, 28)})
    json.dump(rows, open(out_prefix + ".json", "w", encoding="utf-8"), ensure_ascii=False, indent=2)
    with open(out_prefix + ".tsv", "w", encoding="utf-8") as f:
        for r in rows:
            f.write(f"{r['intent']}\t{r['cat']}\t{r['ids']}\t{r['text']}\n")
    print(f"HARD_40_OK count={len(rows)} ru={sum(1 for r in rows if r['cat'].startswith('ru'))} en={sum(1 for r in rows if r['cat'].startswith('en'))} -> {out_prefix}.{{json,tsv}}")


if __name__ == "__main__":
    main()
