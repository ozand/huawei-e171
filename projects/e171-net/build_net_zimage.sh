#!/usr/bin/env bash
set -euo pipefail
export ARCH=arm
export CROSS_COMPILE=arm-linux-gnueabi-

ROOT=/work
KSRC=$ROOT/src/linux-6.1.119
NETD=$ROOT/work/e171-net
OUT=$ROOT/out
KBUILD=$OUT/kbuild-net
ART=$OUT/artifacts

test -f "$ART/e171-httpd"

${CROSS_COMPILE}gcc -Os -static -nostdlib -fno-stack-protector -fno-builtin \
    -march=armv5te -marm -Wl,--build-id=none \
    -o "$OUT/e171-net-init" "$NETD/e171-net-init.c"

OPT_MPY=""
test -f "$ART/micropython-rt" && OPT_MPY="file /bin/micropython $ART/micropython-rt 0755 0 0"
OPT_FFT=""
test -f "$ART/kissfft-bench-q15" && OPT_FFT="file /runtimes/kissfft-q15 $ART/kissfft-bench-q15 0755 0 0"
OPT_RS=""
test -f "$ART/e171-rust-probe" && OPT_RS="file /runtimes/e171-rust-probe $ART/e171-rust-probe 0755 0 0"
OPT_RTR=""
test -f "$ART/e171-router-v2" && OPT_RTR="file /runtimes/e171-router $ART/e171-router-v2 0755 0 0"

cat > "$OUT/initramfs_net.list" <<EOF
dir /bin 0755 0 0
dir /dev 0755 0 0
dir /runtimes 0755 0 0
dir /www 0755 0 0
nod /dev/console 0600 0 0 c 5 1
nod /dev/null 0666 0 0 c 1 3
nod /dev/e171log 0600 0 0 c 10 120
nod /dev/e171net 0600 0 0 c 10 122
file /bin/e171-httpd $ART/e171-httpd 0755 0 0
file /www/index.html $NETD/www/index.html 0644 0 0
$OPT_MPY
$OPT_FFT
$OPT_RS
$OPT_RTR
file /init $OUT/e171-net-init 0755 0 0
EOF

mkdir -p "$KBUILD"
if test ! -f "$KBUILD/.config"; then
    cp "$OUT/kbuild/.config" "$KBUILD/.config"
fi

# Restore shared drivers/clocksource/Makefile cleanly on exit
MK="$KSRC/drivers/clocksource/Makefile"
cp "$MK" "$OUT/clocksource_Makefile.bak"
trap 'cp "$OUT/clocksource_Makefile.bak" "$MK"; rm -f "$OUT/clocksource_Makefile.bak"' EXIT

install -m 0644 "$NETD/e171-hsusb-ecm.c" "$KSRC/drivers/clocksource/e171-hsusb-ecm.c"
sed -i '/e171-/d' "$MK"
printf '\nobj-y += e171-ramlog-msm.o e171-ret-msm.o e171-mmc-msm.o e171-hsusb-ecm.o\n' >> "$MK"

"$KSRC/scripts/config" --file "$KBUILD/.config" \
    --set-str LOCALVERSION -e171-net \
    --set-str INITRAMFS_SOURCE "$OUT/initramfs_net.list" \
    --enable NET \
    --enable INET \
    --enable NETDEVICES \
    --enable ETHERNET \
    --disable IPV6 \
    --disable WIRELESS \
    --disable WLAN \
    --disable NETFILTER \
    --disable NET_SCHED \
    --disable IP_MULTICAST \
    --disable INET_DIAG \
    --disable TCP_CONG_ADVANCED

make -C "$KSRC" O="$KBUILD" olddefconfig
make -C "$KSRC" O="$KBUILD" -j"$(nproc)" zImage
cp "$KBUILD/arch/arm/boot/zImage" "$ART/zImage-net"
ls -lh "$ART/zImage-net"
