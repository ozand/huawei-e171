# `diag-telemetry` — Passive `AT` / Qualcomm `DIAG` Probe (Stock `0:AMSS`)

Read-only telemetry probe running on `ozx1nano` against **stock `0:AMSS`**
(`12d1:1436`, `if4` = AT PC UI, `if3` = DIAG). **Zero NAND writes**, no RAM-boot,
and raw output for local research diagnostics (per `AGENTS.md`, do not commit
raw logs, dumps, or device identifiers to git).

## Verified Live Run (2026-12-28, [Issue #17](https://github.com/ozand/huawei-e171/issues/17))

```text
[usb] 3-3.3.2 = 12d1:1436
[tty] AT=/dev/ttyUSB3 DIAG=/dev/ttyUSB2
AT^HWVER     -> ^HWVER:"CD1E153M"
AT^SYSINFO   -> ^SYSINFO:1,0,1,5,255,,4   (sim_state=255: no SIM inserted; sys_mode=5 WCDMA)
AT+CSQ/COPS? -> +CME ERROR: 13            (expected without SIM card)
DIAG 0x00    -> len=55, build "Jun 21 2010 20:27:27 KPRBL"
DIAG 0x7c    -> len=30, build "11.126.85.00.00"
```

## Run

```bash
E171_USB=3-3.3.2 python3 projects/diag-telemetry/at_diag_probe.py
E171_USB=3-3.3.2 python3 projects/diag-telemetry/diag_logger.py --count 3 --interval 1.0
```

`diag_logger.py` ([`#25`](https://github.com/ozand/huawei-e171/issues/25)) reuses
`at_diag_probe.py` to emit bounded raw JSONL lines (verified live
`2026-12-28`, `task-3945`: `3/3` samples, `AT^HWVER="CD1E153M"`,
`AT^SYSINFO:1,0,1,3,255,,3`, `DIAG 0x00`/`0x7c`). Optionally pass `--out <path>`.

## Pairing With Full Passive Radio Parsers

With a SIM (or in areas with active 2G/GSM networks), the same `DIAG` port
(`/dev/ttyUSB2` above — verify via sysfs `3-3.3.2:*.3`!) works with:
- [`P1sec/QCSuper`](https://github.com/P1sec/QCSuper) — live 2G/3G `DIAG` to `PCAP`/`GSMTAP` (Wireshark).
- [`fgsect/scat`](https://github.com/fgsect/scat) — serving/neighbor cell parameters & RRC/NAS JSON/PCAP.
- [`moiji-mobile/diag-parser`](https://github.com/moiji-mobile/diag-parser) — lightweight C `DIAG` → `GSMTAP`.
- [`osmocom/osmo-qcdiag`](https://git.osmocom.org/osmo-qcdiag/) — Osmocom `QCDM`/`DIAG` reader.
