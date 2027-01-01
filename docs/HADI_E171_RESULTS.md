# HADI Loop Live Verification Results on Huawei E171 (`CD1E153M`)

All quality and latency numbers below were measured **directly on live Huawei E171 (`CD1E153M`, `ARM926EJ-S` / `ARMv5TE`, 32 MiB RAM, Linux 6.1.119 `-march=armv5te`, zero-float)** via `zImage-hadi-ec` (`4.7 MiB`) and `zImage-hadi-r` (`7.1 MiB`), using RAM-only boot (`ADR-001`, NAND untouched).

## Evaluation Sets

- **`hard_16`** (`idx 0..15`): regression set of 16 realistic colloquial/OOD RU/EN queries (0 train/val overlap).
- **`hard_40`** (`idx 16..55`): strictly disjoint blind set (24 RU + 16 EN, verified 0 overlap with `train`, `val`, and `hard_16` via [build_hard_eval.py](../projects/e171-tool-cascade/build_hard_eval.py)). Never used in training prompts, synonym tables, or hard negatives.
- **`hard_56`**: combined (`hard_16` + `hard_40`).

## Summary Table — All 4 Approaches (Live `CD1E153M`)

| Approach / Model | Artifact | Bench / Pure | Wall (fork+load) | `hard_16` T1 / T5 | Blind `hard_40` T1 / T5 | `hard_56` T1 / T5 | Min `MemFree` |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `r0` (`router_56` base) | `898 KiB` | `183 µs` | `87.9 ms` | `10/16 (62.5%)` / — | `23/40 (57.5%)` / — | `33/56 (58.9%)` / — | `13.6 MiB` |
| `r1` (`r56s_8k`, H1.1) | `898 KiB` | `183 µs` | `88.2 ms` | **`11/16 (68.8%)`** / — | `28/40 (70.0%)` / — | `39/56 (69.6%)` / — | `13.6 MiB` |
| **`r2` (`r56s_8k_wb`, H1.2)** | **`898 KiB`** | **`213 µs`** | **`88.3 ms`** | **`11/16 (68.8%)`** / — | **`29/40 (72.5%)`** / — | **`40/56 (71.4%)`** / — | `13.6 MiB` |
| `r3` (`r56s_16k_wb`, H1.2) | `1.75 MiB` | `244 µs` | `154.8 ms` | `11/16 (68.8%)` / — | `28/40 (70.0%)` / — | `39/56 (69.6%)` / — | `12.7 MiB` |
| `mini-QMD v1` (`BM25`) | `48.6 KiB` | `122 µs` | `19.5 ms` | `5/16 (31.2%)` / `8/16 (50.0%)` | — *(prev baseline)* | `miss=5/16` | `15.3 MiB` |
| `QM2 no4g` (H2.2 w/o 4g) | `78.5 KiB` | `1,281 µs` | — | `9/16 (56.2%)` / `13/16 (81.2%)` | `21/40 (52.5%)` / `32/40 (80.0%)` | `30/56 (53.6%)` / `45/56 (80.4%)` (`miss=1`) | — |
| `QM2 nosyn` (H2.1 stem+4g) | `78.5 KiB` | `442 µs` | — | `10/16 (62.5%)` / `14/16 (87.5%)` | `19/40 (47.5%)` / `35/40 (87.5%)` | `29/56 (51.8%)` / **`49/56 (87.5%)`** (`miss=0`) | — |
| **`QM2 full` (H2.1+H2.2)** | **`78.5 KiB`** | **`1,404 µs`** | **`27.5 ms`** | `10/16 (62.5%)` / `14/16 (87.5%)` | **`22/40 (55.0%)`** / **`35/40 (87.5%)`** | **`32/56 (57.1%)`** / **`49/56 (87.5%)`** (`miss=0`) | `14.0 MiB` |
| `ec61_3l_i4qat` (base) | `3.06 MiB` + `159 KiB` | `3.95 s` | `4.21 s` | `8/16 (50.0%)` / `11/16 (68.8%)` | — *(prev baseline)* | — | `11.9 MiB` |
| `ECVEC ec61_3l_nce_mrl` | `3.06 MiB` + `256 KiB` | `3.90 s` | `4.15 s` | `10/16 (62.5%)` / `14/16 (87.5%)` | `19/40 (47.5%)` / `31/40 (77.5%)` | `29/56 (51.8%)` / `45/56 (80.4%)` | `14.0 MiB` |
| **`ECHYB hybrid_rrf` (H2.3)** | `3.06 MiB` + `78.5 KiB` | `3.90 s` + `27.5 ms` | — | **`11/16 (68.8%)`** / `14/16 (87.5%)` | `21/40 (52.5%)` / **`35/40 (87.5%)`** | **`32/56 (57.1%)`** / **`49/56 (87.5%)`** | `14.0 MiB` |
| `r2 → qm2_bm25f` (`20%` gate) | `976.5 KiB` | **`5.6 ms` avg** | — | — | **`29/40 (72.5%)`** | **`41/56 (73.2%)`** | `13.6 MiB` |
| `r2 → echyb` (`20%` gate) | `4.2 MiB` | `765.5 ms` avg | — | — | `29/40 (72.5%)` | `41/56 (73.2%)` | `14.0 MiB` |

### `bitnet5_loop2_56` (`e171-moe-v6`, `454.5 KiB`, `hard_16`)

| Variant | `act` Accuracy | `invalid_act` | `valid_json` | Speed | Note |
| --- | --- | --- | --- | --- | --- |
| `m0_t0` (base, no Trie) | `2/16 (12.5%)` | `3/16` | `15/16` | `33.8 tok/s` | Hallucinated method names, `77→7`, `19→18` |
| `m0_t1` (base + Trie 56, H3.1) | `2/16 (12.5%)` | **`0/16`** | `0/16` | `17.5 tok/s` | Duplicate `"` suffix after byte-Trie lock |
| **`ms_t1` (slang `56s` + Trie, H3.3)** | **`9/16 (56.2%)`** | **`0/16`** | `0/16` | `20.1 tok/s` | **4.5× lift** from colloquial distill; fixed `19`, still `77→7` |
| `mt_t1` (placeholders + Trie, H3.3) | `5/16 (31.2%)` | **`0/16`** | `0/16` | `18.5 tok/s` | Placeholder targets hurt action accuracy |
| `moe5` (`r1_top5 → ms`, H3.2) | `9/16 (56.2%)` | **`0/16`** | — | — | Degrades `r1` (`11/16 → 9/16`) |

## HADI Verdicts (All 12 Hypotheses)

| ID | Verdict | Key Live `CD1E153M` Evidence & Decision |
| --- | --- | --- |
| **H1.1** | **Accepted** | Colloquial distill raised `hard_40` **`+12.5 pp`** (`23→28/40`) and twin pairs `13→17/26 (+15.4 pp)` at same `898 KiB` / `183 µs`. |
| **H1.2** | **Accepted (`8K`), Rejected (`16K`)** | Word unigrams+bigrams in `8K` (`r2`) hit best single-model score: **`40/56 (71.4%)`**, `hard_40 = 29/40 (72.5%)`, `213 µs`. `16K` (`r3`) dropped to `39/56` at `2×` size. |
| **H1.3** | **Accepted** | `r2` margin separates errors **`6.54×`** (`83,657` vs `12,785`); `30%` calls catch `11/16 (69%)` errors. Cascade `r2 → qm2_bm25f` (`20%` gate) reaches **`41/56 (73.2%)` in `5.6 ms` avg** (`137×` faster than `r2 → echyb` at same `41/56`). |
| **H2.1** | **Accepted** | RU/EN stemmer + char 4-grams dropped `miss` from `5/16` to **`0/56`**, doubled `hard_16` `TOP-1` (`5→10/16`), `TOP-5 = 49/56 (87.5%)` (`442 µs` pure). Dropping 4-grams (`no4g`) hurt `TOP-1`/`TOP-5` and reintroduced `1` miss. |
| **H2.2** | **Accepted** | 27 bilingual synonym groups + `BM25F action×2.5` lifted blind `hard_40` `TOP-1` `19→22/40 (+7.5 pp)` (`32/56` overall, `1.4 ms` pure). Pure `QM2 full` matches `ECHYB` and beats `pure_ec3l` (`32/56` vs `29/56`). |
| **H2.3** | **Accepted** | Weighted `RRF` (`wb=1, wv=2, k=30`) on live `ec61_3l_nce_mrl` fixed old `k=60` regression (`8→7/16`): `hard_16` `11/16` (> both `10/16`), `hard_56` `32/56` T1 / `49/56` T5 (`≥ max(QM2, ec3l)`). |
| **H3.1** | **Partial** | Byte-Trie eliminated hallucinated method names (`invalid_act 3/16 → 0/16`), **but** unlocking after `"action":"<name>"` triggered duplicate `"` suffixes (`valid_json=0/16`) and dropped `tok/s` (`33.8→17.5`). Fix suffix locking or retire `BitNet5`. |
| **H3.2** | **Rejected** | `r1_top5 → ms` scored `9/16`, worse than standalone `r1` (`11/16`). Drop `BitNet5` from method selection; use `r2` + `QM2` + deterministic `slot_extract.py`. |
| **H3.3** | **Partial (slang yes, placeholders no)** | Colloquial data jumped `ms_t1` `2/16 → 9/16 (4.5×)` and fixed `19`, yet `77→7` remained; `<INT>/<FILE>` placeholders lowered `act` to `5/16`. Prefer regex slot extraction. |
| **H4.1** | **Accepted** | InfoNCE + hard negatives lifted `hard_16` `8→10/16` T1 (`+12.5 pp`), `11→14/16` T5 (`+18.7 pp`) at same `3.06 MiB`. |
| **H4.2** | **Accepted** | `2,047` vocab + MRL cut `<unk>` and dropped `n=8` latency `2.61 → 2.57 s`, `n=16` `5.33 → 5.25 s`, `14.0 MiB` min `MemFree`. |
| **H4.3** | **Rejected (asm micro-opt)** | 32-bit `ldr` INT4 loop yielded only **`1.5%`** speedup (`1.016×`, far below `1.3×` gate). Do not pursue hand-written asm or `4L` (`~3.9 MiB`); `3L` stays optimal. |

## Production Recommendation (`CD1E153M`)

1. **Primary cascade (default):** **`r2` (`r56s_8k_wb.bin`, `898 KiB`) → `QM2 full` (`78.5 KiB`) on lowest-margin `20%`** (`41/56 = 73.2%`, **`5.6 ms` avg**, `13.6 MiB` free) + deterministic `slot_extract.py` for numeric/file arguments.
2. **Semantic fallback (when latency `~3.9 s` is acceptable):** `ec61_3l_nce_mrl` + `QM2 full` (`hybrid_rrf`, `wb=1, wv=2, k=30`, `49/56 = 87.5%` `TOP-5`).
3. **Retire `BitNet5` (`e171-moe`) from A-Parser tool selection** (keep as a research artifact; `r2` + `QM2` is strictly more accurate and `~500×` faster).

## Reproducibility

- Images: `zImage-hadi-ec` (`4.7 MiB`), `zImage-hadi-r` (`7.1 MiB`), `CONFIG_ARCH_MULTI_V5=y`, `CONFIG_CPU_ARM926T=y`, `# CONFIG_VFP is not set`.
- Runner/scorer: [run_hadi_live.py](../projects/e171-tool-cascade/run_hadi_live.py), [score_hadi_live.py](../projects/e171-tool-cascade/score_hadi_live.py), [hadirun_all.c](../projects/e171-tool-cascade/hadirun_all.c).
- Raw commits: `8b9f0a5`, `28804c1`, `745cf98`.

## Shared `11/56` Error Analysis (`r2` + `QM2 full`)

Across `hard_56`, **11/56** queries missed `TOP-1` on both `r2` and `QM2 full` (`#01, #04, #15` in `hard_16`; `8` in blind `hard_40`):
- **`8/11`** were already inside **`QM2 full` `TOP-5`**, and **`2/11`** (`requests.run`, `scheduler.setActive`) were solved **`TOP-1`** by `ECHYB hybrid_rrf`.
- **`6/11`** had low `r2` margin (`3,053–14,138 < 18,000`), confirming margin-gated escalation catches the majority of ambiguous queries.
- Root-cause categories (no `hard_40` wording fed back into training):
  1. Intra-family action pairs (`parserTest.{getState,start,stop}`, `tasks.{get,getBatch,getLogs}`, `scheduler.{setActive,upsert}`, `requests.{run,batch}`).
  2. Broad colloquial lifecycle/cleanup/alias synonyms not yet covered in the static 27-group list.
  3. Ambiguous multi-domain requests requiring semantic vector tie-breaking (`ec61_3l_nce_mrl`).
