#!/usr/bin/env bash
set -euo pipefail
export ARCH=arm
export CROSS_COMPILE=arm-linux-gnueabi-

ROOT=/work
KSRC=$ROOT/src/linux-6.1.119
OUT=$ROOT/out
INITRAMFS_LIST=$OUT/initramfs_sdroot.list

arm-linux-gnueabi-gcc -O2 -static -nostdlib -ffreestanding \
    -march=armv5te -mcpu=arm926ej-s \
    -o "$OUT/e171-sdroot-launcher" "$ROOT/work/e171-sdroot-launcher.c"
ls -lh "$OUT/e171-sdroot-launcher"

# Notice: NO BusyBox inside initramfs — /bin/sh runs 100% from microSD!
cat > "$INITRAMFS_LIST" <<EOF
dir /dev 0755 0 0
dir /proc 0755 0 0
dir /sys 0755 0 0
dir /run 0755 0 0
dir /mnt 0755 0 0
nod /dev/console 0600 0 0 c 5 1
nod /dev/null 0666 0 0 c 1 3
nod /dev/e171log 0600 0 0 c 240 0
file /init $OUT/e171-sdroot-launcher 0755 0 0
EOF

sed -i '/e171-/d' "$KSRC/drivers/clocksource/Makefile"
printf '\nobj-y += e171-ramlog-msm.o e171-ret-msm.o e171-mmc-msm.o\n' >> "$KSRC/drivers/clocksource/Makefile"

"$KSRC/scripts/config" --file "$OUT/kbuild/.config" \
    --set-str LOCALVERSION -e171-sdroot \
    --set-str INITRAMFS_SOURCE "$INITRAMFS_LIST"
make -C "$KSRC" O="$OUT/kbuild" olddefconfig
make -C "$KSRC" O="$OUT/kbuild" -j"$(nproc)" zImage
cp "$OUT/kbuild/arch/arm/boot/zImage" "$OUT/artifacts/zImage"
ls -lh "$OUT/artifacts/zImage"
sha256sum "$OUT/rootfs/busybox-build/busybox"
