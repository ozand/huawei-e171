#!/usr/bin/env bash
set -euo pipefail
export ARCH=arm
export CROSS_COMPILE=arm-linux-gnueabi-

ROOT=/work
KSRC=$ROOT/src/linux-6.1.119
OUT=$ROOT/out
INITRAMFS_LIST=$OUT/initramfs_s4.list
mkdir -p "$OUT/kbuild" "$OUT/artifacts"

# 1. Compile freestanding ARM EABI Stage 3/4 PID 1 + AF_UNIX health-check service
arm-linux-gnueabi-gcc -O2 -static -nostdlib -ffreestanding \
    -march=armv5te -mcpu=arm926ej-s \
    -o "$OUT/e171-init-s4" "$ROOT/work/e171-init-s4.c"
ls -lh "$OUT/e171-init-s4"

# 2. Initramfs spec
cat > "$INITRAMFS_LIST" <<EOF
dir /dev 0755 0 0
dir /proc 0755 0 0
dir /sys 0755 0 0
dir /run 0755 0 0
dir /mnt 0755 0 0
nod /dev/console 0600 0 0 c 5 1
nod /dev/null 0666 0 0 c 1 3
nod /dev/e171log 0600 0 0 c 240 0
file /init $OUT/e171-init-s4 0755 0 0
EOF

# 3. Stage MSM6290 ramlog + RO SDCC0 MMC host
install -m 0644 "$ROOT/work/e171-ramlog-msm.c" "$KSRC/drivers/clocksource/e171-ramlog-msm.c"
install -m 0644 "$ROOT/work/e171-ret-msm.S" "$KSRC/drivers/clocksource/e171-ret-msm.S"
install -m 0644 "$ROOT/work/e171-mmc-msm.c" "$KSRC/drivers/clocksource/e171-mmc-msm.c"
sed -i '/e171-/d' "$KSRC/drivers/clocksource/Makefile"
printf '\nobj-y += e171-ramlog-msm.o e171-ret-msm.o e171-mmc-msm.o\n' >> "$KSRC/drivers/clocksource/Makefile"

# 4. Ensure MSM6290 WDT pet during LZO decompression (~390 ms HW WDT in OEMSBL)
python3 - <<'PY'
for path, marker, needle, insert in [
    (
        "/work/src/linux-6.1.119/arch/arm/boot/compressed/misc.c",
        "e171 MSM6290 WDT pet",
        '\tputstr("Uncompressing Linux...");',
        '\t*(volatile unsigned int *)0x8000540cUL = 1U; /* e171 MSM6290 WDT pet */\n',
    ),
    (
        "/work/src/linux-6.1.119/lib/decompress_unlzo.c",
        "e171 MSM6290 WDT pet",
        "\t\ttmp = dst_len;\n",
        "#ifdef PREBOOT\n\t\t*(volatile unsigned int *)0x8000540cUL = 1U; /* e171 MSM6290 WDT pet */\n#endif\n",
    ),
]:
    s = open(path).read()
    if marker not in s:
        assert needle in s, f"missing anchor in {path}"
        open(path, "w").write(s.replace(needle, insert + needle, 1))
PY

# 5. Build zImage (MMC_BLOCK + EXT4_FS RO + NET + UNIX; no INET/USB/PCI/MTD)
"$KSRC/scripts/config" --file "$OUT/kbuild/.config" \
    --set-str LOCALVERSION -e171-stage4 \
    --set-str INITRAMFS_SOURCE "$INITRAMFS_LIST" \
    -e MMC -e MMC_BLOCK -e EXT4_FS -e EXT4_USE_FOR_EXT2 \
    -e NET -e UNIX -d INET -d WIRELESS -d PCI -d MTD -d USB_SUPPORT \
    -d EXT4_DEBUG -d JBD2_DEBUG
make -C "$KSRC" O="$OUT/kbuild" olddefconfig
grep -q '^CONFIG_MMC_BLOCK=y' "$OUT/kbuild/.config"
grep -q '^CONFIG_EXT4_FS=y' "$OUT/kbuild/.config"
grep -q '^CONFIG_UNIX=y' "$OUT/kbuild/.config"
make -C "$KSRC" O="$OUT/kbuild" -j"$(nproc)" zImage
arm-linux-gnueabi-readelf -A "$OUT/kbuild/vmlinux" | grep -q 'Tag_CPU_arch: v5TE'
cp "$OUT/kbuild/arch/arm/boot/zImage" "$OUT/artifacts/zImage"
ls -lh "$OUT/artifacts/zImage"
