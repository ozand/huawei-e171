#!/usr/bin/env python3
"""Score live CD1E153M logs produced by hadirun_all (zImage-hadi-r / zImage-hadi-ec).

Splits every metric into hard_16 (idx 0..15, regression), blind hard_40 (16..55),
and combined hard_56. Computes H1.3 margin-gate curves and H3.1/H3.3 JSON validity.
"""
import json
import os
import re
import statistics
import sys


def split_stats(rows, ok_fn):
    def calc(sub):
        if not sub:
            return "0/0 (0.0%)"
        k = sum(1 for r in sub if ok_fn(r))
        return f"{k}/{len(sub)} ({100.0 * k / len(sub):.1f}%)"
    h16 = [r for r in rows if r["idx"] < 16]
    h40 = [r for r in rows if r["idx"] >= 16]
    return calc(h16), calc(h40), calc(rows)


def parse_logs(paths):
    data = {"rt": {}, "qm2": {}, "moe": {}, "moe5": [], "ecvec": [], "echyb": [], "enc_bench": [], "rt_bench": []}
    cur = ""
    for path in paths:
        if not os.path.exists(path):
            continue
        with open(path, encoding="utf-8", errors="replace") as f:
            for raw in f:
                line = raw.strip()
                if line.startswith("### RUN "):
                    cur = line[8:]
                    continue
                if line.startswith("ROUTER_BENCH "):
                    data["rt_bench"].append((cur, line))
                elif line.startswith("ENC_BENCH "):
                    data["enc_bench"].append(line)
                elif line.startswith("RT "):
                    p = line.split()
                    if len(p) >= 6:
                        m = re.search(r"/apps/(\w+)\.bin", cur)
                        tag = m.group(1) if m else "r?"
                        data["rt"].setdefault(tag, []).append({
                            "idx": int(p[1]), "gold": p[2], "wall_us": int(p[3]),
                            "mgn": int(p[4]), "pred": p[5],
                        })
                elif line.startswith("QM2 "):
                    m = re.match(r"QM2 (\d+) (\S+) (\d+) \[us=(\d+)\]\s*(.*)", line)
                    if m:
                        cands = [c for c in m.group(5).strip().split(",") if c]
                        qtag = "nosyn" if "--nosyn" in cur else ("no4g" if "--no4g" in cur else "full")
                        data["qm2"].setdefault(qtag, []).append({
                            "idx": int(m.group(1)), "gold": m.group(2),
                            "wall_us": int(m.group(3)), "pure_us": int(m.group(4)),
                            "cands": cands,
                        })
                elif line.startswith("ECVEC ") or line.startswith("ECHYB "):
                    m = re.match(r"(ECVEC|ECHYB) (\d+) (\S+) ec_us=(\d+) qm_us=(\d+) (.*?)\s*\|\s*(.*)", line)
                    if m:
                        cands = [c for c in m.group(7).strip().split(",") if c]
                        mem_m = re.search(r"mem_free_kb=(\d+)", m.group(6))
                        tot_m = re.search(r"total_us=(\d+)", m.group(6))
                        key = "ecvec" if m.group(1) == "ECVEC" else "echyb"
                        data[key].append({
                            "idx": int(m.group(2)), "gold": m.group(3),
                            "ec_us": int(m.group(4)), "qm_us": int(m.group(5)),
                            "pure_us": int(tot_m.group(1)) if tot_m else int(m.group(4)),
                            "mem_kb": int(mem_m.group(1)) if mem_m else -1,
                            "cands": cands,
                        })
                elif line.startswith("MOE5 "):
                    m = re.match(r"MOE5 (\d+) (\S+) rt_us=(\d+) moe_us=(\d+) top5=(\S+) (.*)", line)
                    if m:
                        rest = m.group(6)
                        gm = re.search(r"GEN=(.*?)\|PROMPT_TOKS=", rest)
                        data["moe5"].append({
                            "idx": int(m.group(1)), "gold": m.group(2),
                            "rt_us": int(m.group(3)), "moe_us": int(m.group(4)),
                            "top5": m.group(5).split(","), "gen": gm.group(1) if gm else "",
                        })
                elif line.startswith("MOE "):
                    m = re.match(r"MOE (\d+) (\S+) (\d+) (.*)", line)
                    if m:
                        mm = re.search(r"/apps/(\w+)\.bin\s+(\d+)", cur)
                        tag = f"{mm.group(1)}_t{mm.group(2)}" if mm else "m?"
                        rest = m.group(4)
                        gm = re.search(r"GEN=(.*?)\|PROMPT_TOKS=", rest)
                        tm = re.search(r"TOKS=(\d+)", rest)
                        dm = re.search(r"DECODE_US=(\d+)", rest)
                        mem_m = re.search(r"MEM_FREE_KB=(\d+)", rest)
                        gen = gm.group(1) if gm else ""
                        data["moe"].setdefault(tag, []).append({
                            "idx": int(m.group(1)), "gold": m.group(2),
                            "wall_us": int(m.group(3)), "gen": gen,
                            "toks": int(tm.group(1)) if tm else 0,
                            "dec_us": int(dm.group(1)) if dm else 0,
                            "mem_kb": int(mem_m.group(1)) if mem_m else -1,
                        })
    return data


def margin_gate(rows, fracs=(0.2, 0.3, 0.4)):
    ordered = sorted(rows, key=lambda r: r["mgn"])
    errs = [r for r in rows if r["pred"] != r["gold"]]
    out = []
    for f in fracs:
        k = max(1, int(round(len(rows) * f)))
        flagged = set(r["idx"] for r in ordered[:k])
        caught = sum(1 for r in errs if r["idx"] in flagged)
        pct = 100.0 * caught / len(errs) if errs else 100.0
        out.append(f"{int(f*100)}%->{caught}/{len(errs)}({pct:.0f}%)")
    return " ".join(out)


def parse_action(gen_str, valid_actions):
    m = re.search(r'"action":"([^"]*)"', gen_str)
    act = m.group(1) if m else ""
    is_json = False
    try:
        json.loads(gen_str)
        is_json = True
    except Exception:
        pass
    return act, (act in valid_actions), is_json


def main():
    if len(sys.argv) < 2:
        print("Usage: score_hadi_live.py <log1.txt> [log2.txt ...] [--actions actions_56.txt]")
        return 2
    act_path = r"T:\tmp\e171-h3-out\actions_56.txt"
    logs = []
    args = sys.argv[1:]
    i = 0
    while i < len(args):
        if args[i] == "--actions" and i + 1 < len(args):
            act_path = args[i + 1]; i += 2
        else:
            logs.append(args[i]); i += 1
    valid = set(open(act_path, encoding="utf-8").read().splitlines()) if os.path.exists(act_path) else set()
    d = parse_logs(logs)
    for cur, line in d["rt_bench"]:
        print(f"RT_BENCH [{cur}]: {line}")
    for line in d["enc_bench"]:
        print(f"ENC_BENCH: {line}")
    for tag, rows in sorted(d["rt"].items()):
        s16, s40, s56 = split_stats(rows, lambda r: r["pred"] == r["gold"])
        ok_m = [r["mgn"] for r in rows if r["pred"] == r["gold"]]
        bad_m = [r["mgn"] for r in rows if r["pred"] != r["gold"]]
        print(f"RT {tag}: h16={s16} h40={s40} h56={s56} wall_med={int(statistics.median(r['wall_us'] for r in rows))}us")
        print(f"   mgn_ok_med={int(statistics.median(ok_m)) if ok_m else 0} mgn_bad_med={int(statistics.median(bad_m)) if bad_m else 0} gate[{margin_gate(rows)}]")
    for qtag, rows in sorted(d["qm2"].items()):
        t1 = split_stats(rows, lambda r: bool(r["cands"]) and r["cands"][0] == r["gold"])
        t5 = split_stats(rows, lambda r: r["gold"] in r["cands"][:5])
        miss = sum(1 for r in rows if not r["cands"])
        print(f"QM2 {qtag}: T1 h16={t1[0]} h40={t1[1]} h56={t1[2]} | T5 h16={t5[0]} h40={t5[1]} h56={t5[2]} miss={miss}/{len(rows)} pure_med={int(statistics.median(r['pure_us'] for r in rows))}us")
    for key, label in (("ecvec", "ECVEC pure_ec3l"), ("echyb", "ECHYB hybrid_rrf")):
        if d[key]:
            rows = d[key]
            t1 = split_stats(rows, lambda r: bool(r["cands"]) and r["cands"][0] == r["gold"])
            t5 = split_stats(rows, lambda r: r["gold"] in r["cands"][:5])
            mems = [r["mem_kb"] for r in rows if r["mem_kb"] > 0]
            print(f"{label}: T1 h16={t1[0]} h40={t1[1]} h56={t1[2]} | T5 h16={t5[0]} h40={t5[1]} h56={t5[2]} ec_med={int(statistics.median(r['pure_us'] for r in rows))}us qm_med={int(statistics.median(r['qm_us'] for r in rows))}us mf_min={min(mems) if mems else -1}KB")
    if d["moe5"]:
        rows = d["moe5"]
        parsed = [(r, *parse_action(r["gen"], valid)) for r in rows]
        rt_t1 = sum(1 for r in rows if r["top5"] and r["top5"][0] == r["gold"])
        rt_t5 = sum(1 for r in rows if r["gold"] in r["top5"])
        ok = sum(1 for r, a, _, _ in parsed if a == r["gold"])
        inv = sum(1 for _, _, va, _ in parsed if not va)
        print(f"MOE5 H3.2 (r1_top5->ms): rt_t1={rt_t1}/{len(rows)} rt_t5={rt_t5}/{len(rows)} moe5_act={ok}/{len(rows)} invalid_act={inv}/{len(rows)}")
    for tag, rows in sorted(d["moe"].items()):
        parsed = [(r, *parse_action(r["gen"], valid)) for r in rows]
        ok = sum(1 for r, a, _, _ in parsed if a == r["gold"])
        inv = sum(1 for _, _, va, _ in parsed if not va)
        js_ok = sum(1 for _, _, _, ij in parsed if ij)
        toks = sum(r["toks"] for r in rows)
        decs = sum(r["dec_us"] for r in rows)
        tps = (1e6 * toks / decs) if decs > 0 else 0.0
        print(f"MOE {tag}: act={ok}/{len(rows)} invalid_act={inv}/{len(rows)} valid_json={js_ok}/{len(rows)} tok/s={tps:.1f}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
