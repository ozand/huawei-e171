#!/usr/bin/env python3
"""Generate compact RU/EN E171 command->JSON dataset with held-out val splits."""

import json
import os
import random
import sys

# (intent, list of (template, arg_values_or_None, json_fn))
TEMPLATES = [
    ("sys_status", [
        "status", "system status", "show status", "device info", "how is the modem",
        "статус", "статус системы", "покажи статус", "состояние модема", "как дела у устройства",
        "инфо о системе", "информация о системе", "сводка по устройству", "check status",
    ], None, lambda _: '{"cmd":"info"}'),
    ("mem_free", [
        "free memory", "show ram", "how much ram", "memory usage", "available memory",
        "свободная память", "сколько памяти", "покажи озу", "остаток ram", "проверь память",
        "сколько озу свободно", "статус памяти", "free ram", "meminfo",
    ], None, lambda _: '{"cmd":"sh","c":"free"}'),
    ("uptime", [
        "uptime", "how long running", "time since boot", "show uptime",
        "аптайм", "сколько работает", "время работы", "покажи аптайм", "как давно запущен",
    ], None, lambda _: '{"cmd":"sh","c":"uptime"}'),
    ("ping_ok", [
        "ping", "are you alive", "test link", "check connection", "echo test",
        "пинг", "ты жив", "проверь связь", "тест канала", "проверка связи",
    ], None, lambda _: '{"cmd":"ping"}'),
    ("diag_cell", [
        "signal quality", "show rssi", "cell tower info", "modem diag", "csq level",
        "уровень сигнала", "качество сигнала", "покажи rssi", "покажи вышку", "диагностика модема",
        "параметры сети", "вышка связи", "cell id", "телеметрия соты",
    ], None, lambda _: '{"cmd":"diag","q":"cell"}'),
    ("dsp_fft", [
        "run fft {a}", "fft {a}", "compute spectrum {a}", "fft benchmark {a}", "kissfft {a}",
        "запусти бпф {a}", "посчитай бпф {a}", "спектр сигнала {a}", "бпф на {a}", "выполни fft {a}",
        "спектральный анализ {a}", "анализ спектра {a}",
    ], ["128", "256", "512", "1024"], lambda a: f'{{"cmd":"fft","n":{a}}}'),
    ("fs_list", [
        "list {a}", "ls {a}", "show files in {a}", "what is in {a}", "dir {a}",
        "список файлов {a}", "покажи файлы в {a}", "что лежит в {a}", "содержимое {a}", "файлы в {a}",
    ], ["/mnt", "/tmp", "/apps", "/runtimes", "/bin"], lambda a: f'{{"cmd":"ls","path":"{a}"}}'),
    ("reboot_stock", [
        "reboot", "restart device", "reboot to amss", "back to stock", "reset modem",
        "перезагрузи", "перезагрузи модем", "перезапуск", "верни в сток", "штатный режим",
        "сброс wdt", "выйти в amss", "ребут модема",
    ], None, lambda _: '{"cmd":"reboot","to":"amss"}'),
]

PREFIXES = ["", "please ", "пожалуйста ", "can you ", "можешь ", "нужно ", "hey "]
SUFFIXES = ["", "?", ".", " now", " сейчас", " pls", " срочно"]
TYPO_MAP = {"а": "о", "е": "и", "т": "д", "s": "z", "o": "0"}


def maybe_typo(text: str, rng: random.Random) -> str:
    if rng.random() > 0.15 or len(text) < 4:
        return text
    idxs = [i for i, ch in enumerate(text) if ch in TYPO_MAP]
    if not idxs:
        return text
    i = rng.choice(idxs)
    return text[:i] + TYPO_MAP[text[i]] + text[i + 1 :]


def build_split(rng: random.Random, n: int, split_mode: str):
    """split_mode='train' uses first ~75% of phrases; 'val' mixes held-out phrases + variations."""
    rows = []
    for _ in range(n):
        intent, phrases, args, json_fn = rng.choice(TEMPLATES)
        cut = max(1, int(len(phrases) * 0.75))
        pool = phrases[:cut] if split_mode == "train" else phrases[cut:]
        base = rng.choice(pool)
        arg = rng.choice(args) if args else None
        q = base.format(a=arg) if arg else base
        if split_mode == "val":
            q = rng.choice(["", "пожалуйста ", "please "]) + q + rng.choice(["", "?"])
            if rng.random() < 0.25:
                q = q.upper()
        else:
            q = rng.choice(PREFIXES) + q + rng.choice(SUFFIXES)
            q = maybe_typo(q, rng)
            if rng.random() < 0.15:
                q = q.upper()
        rows.append({"intent": intent, "text": q.strip(), "target": json_fn(arg)})
    return rows


def write_jsonl(path: str, rows: list[dict]) -> None:
    with open(path, "w", encoding="utf-8") as f:
        for r in rows:
            f.write(json.dumps(r, ensure_ascii=False) + "\n")


if __name__ == "__main__":
    out_dir = sys.argv[1] if len(sys.argv) > 1 else r"T:\tmp\e171-e2e"
    os.makedirs(out_dir, exist_ok=True)
    rng = random.Random(2026)
    train_rows = build_split(rng, 2400, "train")
    val_rows = build_split(rng, 320, "val")
    write_jsonl(os.path.join(out_dir, "train.jsonl"), train_rows)
    write_jsonl(os.path.join(out_dir, "val.jsonl"), val_rows)
    # Plain text corpus for BPE training (train split only!)
    with open(os.path.join(out_dir, "bpe_corpus.txt"), "w", encoding="utf-8") as f:
        for r in train_rows:
            f.write(f"U: {r['text']}\nA: {r['target']}\n")
    print(f"DATASET_OK train={len(train_rows)} val={len(val_rows)} -> {out_dir}")
