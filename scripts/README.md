# Scripts Index

All scripts are tracked without built binaries (`zImage`, `.dtb`, `.bin`, `.img`,
raw dumps, or logs). Keep existing `stage1/`–`stage5/` paths stable because
issues `#1`–`#11` and `kb/lessons/E171-*.md` reference them.

| Path | Purpose |
|---|---|
| `e171_dmss.py` | Minimal stdlib DMSS/HDLC helper (pass explicit `TARGET_USB`, e.g. `3-3.3.2`) |
| `stage1/` | Bare-metal ARMv5 RAM marker (`marker.S`, `run_stage1.py`) |
| `stage2/` | Linux 6.1.119 RAM boot (`build_stage2.sh`, `e171_boot_stub.S`, `e171-cd1e153m-probe.dts`, `e171-ramlog-msm.c`, `e171-ret-msm.S`, `run_stage2.py` with `--ensure-dmss` / `--read-tag`) |
| `stage3/` | `SDCC0` + `GPIO 83` RO microSD driver (`e171-mmc-msm.c`, `e171-sdcc-probe.c`, `build_stage3.sh`) |
| `stage4/` | Stage 4 WDT decompression fix + `AF_UNIX` health-check service (`build_stage4.sh`, `e171-init-s4.c`, `e171-sha256.h`) |
| `stage5/e171-dsp-test.c`, `e171-init-s5.c`, `build_stage5.sh` | ARMv5TE DSP benchmark (`2.23×`) & safe `fork()`+`pipe()` Jazelle `JIDR` probe |
| `stage5/e171-probe-usb-nand.c` | Read-only MMIO probe for `HSUSB0/1` and `EBI2 NAND` (`0x60000300`) |
| `stage5/e171-hsusb-acm.c`, `build_stage5_usb.sh`, `test_live_usb.py` | Live ChipIdea `tdi_4x` USB `CDC ACM` (`0525:a4a7` → `/dev/ttyACM*`) |
| `stage5/Dockerfile.busybox`, `build_rootfs.sh`, `write_microsd_rootfs.sh` | Static ARMv5TE `BusyBox 1.36.1` `ext3` rootfs builder & guarded owner writer |
| `stage5/e171-bb-launcher.c`, `build_stage5_bb.sh` | Native BusyBox execution check inside initramfs |
| `stage5/e171-sdroot-launcher.c`, `build_stage5_sdroot.sh` | `3.2 KiB` initramfs launcher executing BusyBox directly off microSD `e171-root` |
| `backup/` | Strictly read-only 128 MiB NAND backup (`e171-nand-backup.c`, `build_nand_backup.sh`, `dump_nand_host.py`) |
| `stage6/` | `0:AMSS` persistent-Linux candidate tested **in RAM only** (`e171_nand_stub.S`, `e171-s6-init.c`, `e171-hsusb-acm-s6.c`, `build_stage6.sh`, `pack_amss_elf.py`, `test_stage6_ram.py`) — AMSS writes **disarmed** |
| `stage7/` | Static `ARMv5TE` `MicroPython v1.24.1` (`839 KiB`, `json`/`time`/`gc`/`mpz`), chunked `CDC ACM` transport (`e171-hsusb-acm-s7.c`), `tinybot.py` tool agent (`list_dir`, `read_file`, `free_mem`, `uptime`, `calc`, `note_save`), OpenAI-compatible serial proxy (`tinybot_proxy.py`), and live RAM test (`build_micropython.sh`, `e171-s7-init.c`, `build_stage7_mpy.sh`, `test_micropython_ram.py`) |
