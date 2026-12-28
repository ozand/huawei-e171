# Installing & Running Linux 6.1.119 on Huawei E171

Step-by-step reproducible guide for **Huawei E171 (`CD1E153M VER A RF`, `MSM6290`)**.
Read [`HARDWARE.md`](./HARDWARE.md) and [`BACKUP_AND_RECOVERY.md`](./BACKUP_AND_RECOVERY.md) first.

> **Important:** Do **not** flash internal NAND without a verified full 128 MiB
> read-only backup (`#13`). All commands below run Linux safely from RAM while
> keeping the stock bootloader (`OEMSBL`) and `DMSS 12d1:1001` recovery intact.

## 1. Prerequisites (Linux host, tested on Fedora 45)

- Huawei E171 (`CD1E153M`), connected directly or through a **powered** short hub
  (avoid long unpowered hub cascades; see Issue `#2`).
- Operator user in the `dialout` group (for `/dev/ttyUSB*` and `/dev/ttyACM*`).
- `podman` (or Docker) and Python 3.
- Cached sources under `~/.cache/e171-stage2/src/`: `linux-6.1.119`, `busybox-1.36.1`.
- Optional: dedicated 2 GiB microSD card (**all data on it will be erased** when
  writing the rootfs image).

Identify your exact sysfs USB path (never rely on `/dev/ttyUSB*` numbering alone):

```bash
ls -d /sys/bus/usb/devices/*/idVendor | xargs grep -H 12d1
# Example used in this repo: E171_USB=3-3.3.2
```

Verify board revision on the PC UI AT interface (`12d1:1436`, interface `1.4`):

```bash
python3 scripts/stage2/run_stage2.py --ensure-dmss --read-tag 0x01f00000
```

## 2. Build the ARMv5TE Toolchain Containers

- Kernel build image: `localhost/e171-linux-build:1` (Debian bookworm + `gcc-arm-linux-gnueabi`).
- BusyBox image (adds `libc6-dev-armel-cross` + `bzip2`):

```bash
podman build -t localhost/e171-busybox-build:1 \
  -f scripts/stage5/Dockerfile.busybox scripts/stage5
```

> On SELinux hosts (Fedora), mount work directories under `$HOME/.cache/...`,
> never `/tmp:...:Z`.

## 3. Build & Boot the BusyBox 1.36.1 microSD Rootfs (Recommended)

1. Build static ARMv5TE `BusyBox 1.36.1` and pack `e171-rootfs-ext3.img` (`16 MiB`, no `sudo` needed):

```bash
podman run --rm -v "$HOME/.cache/e171-stage2:/work:Z" \
  localhost/e171-busybox-build:1 bash /work/work/build_rootfs.sh
```

2. Write `e171-rootfs-ext3.img` to your **dedicated** test microSD card (interactive `sudo` + sysfs/size checks):

```bash
E171_USB=3-3.3.2 sudo bash scripts/stage5/write_microsd_rootfs.sh \
  "$HOME/.cache/e171-stage2/out/artifacts/e171-rootfs-ext3.img" /dev/sdb
```

3. Build the minimal kernel (`3.2 KiB` initramfs launcher, **no** BusyBox inside `zImage`):

```bash
podman run --rm -v "$HOME/.cache/e171-stage2:/work:Z" \
  localhost/e171-linux-build:1 bash /work/work/build_stage5_sdroot.sh
```

4. Boot Linux 6.1.119 from RAM (executes `/bin/sh` directly off microSD `e171-root`, `ro,noload`):

```bash
E171_USB=3-3.3.2 python3 scripts/stage2/run_stage2.py --ensure-dmss
```

Expected output includes `SDROOT_EXEC_OK`, `e171`, `Linux (none) 6.1.119-e171-sdroot armv5tejl`,
`Mem: ~22032 kB free`, `SDROOT_WAITSTAT=0`, and a clean return to `OEMSBL`.

## 4. Test the Live USB CDC-ACM Console (`0525:a4a7` → `/dev/ttyACM*`)

```bash
podman run --rm -v "$HOME/.cache/e171-stage2:/work:Z" \
  localhost/e171-linux-build:1 bash /work/work/build_stage5_usb.sh
```

Launch `run_stage2.py --ensure-dmss` alongside `scripts/stage5/test_live_usb.py`.
The modem re-enumerates as `0525:a4a7` (`Huawei-E171-Linux` / `Linux-6.1.119-Live`),
binds `cdc_acm` (`/dev/ttyACM*`, no `sudo` needed), responds to `PING`, `UNAME`,
`ECHO <msg>`, and cleanly WDT-resets back to `12d1:1436` on `QUIT`.

## 5. Return to Stock Mode

From DMSS (`12d1:1001`), send `RESET` (`0x0a`) with explicit target USB path:

```bash
E171_USB=3-3.3.2 python3 -c '
import os, sys; sys.path.insert(0, "scripts")
import e171_dmss as D; D.TARGET_USB = os.environ["E171_USB"]
fd = D.open_raw(D.find_tty("12d1:1001", "2"))
try: print([f.hex() for f in D.hdlc_decode(D.transact(fd, D.hdlc_encode(b"\x0a"), 1.5))])
finally: os.close(fd)
'
```

## Troubleshooting

See [`kb/README.md`](../kb/README.md) for verified fixes:
- Watchdog reset during LZO decompression (`~390 ms`) → [`E171-004`](../kb/lessons/E171-004-msm6290-oemsbl-wdt-lzo-decompress.md)
- Timer IRQ stalls after first boot → [`E171-001`](../kb/lessons/E171-001-msm6290-irq-vec-rd-latches-in-service.md)
- `SYS_NANOSLEEP` returns immediately → [`E171-002`](../kb/lessons/E171-002-linux-arm32-allnoconfig-nanosleep-time64.md)
- USB `ttyUSB*` races / `EAGAIN` → [`E171-003`](../kb/lessons/E171-003-usb-dmss-tty-bind-and-eagain-retry.md)
- ChipIdea `tdi_4x` enumeration `-110` → [`E171-005`](../kb/lessons/E171-005-chipidea-tdi4x-hsusb-live-cdc-acm.md)
