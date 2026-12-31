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
USB_MODE=${E171_USB_MODE:-ncm}

test -f "$ART/e171-httpd"
if test "$USB_MODE" = "ncm"; then
    USB_SRC=e171-hsusb-ncm.c
    USB_OBJ=e171-hsusb-ncm.o
else
    USB_SRC=e171-hsusb-ecm.c
    USB_OBJ=e171-hsusb-ecm.o
fi
echo "[build] USB_MODE=$USB_MODE ($USB_SRC)"

${CROSS_COMPILE}gcc -Os -static -nostdlib -fno-stack-protector -fno-builtin \
    -march=armv5te -marm -Wl,--build-id=none \
    -o "$OUT/e171-net-init" "$NETD/e171-net-init.c"

OPT_MPY=""
test -f "$ART/micropython-rt" && OPT_MPY="file /bin/micropython $ART/micropython-rt 0755 0 0"
OPT_FFT=""
test -f "$ART/kissfft-bench-q15" && OPT_FFT="file /runtimes/kissfft-q15 $ART/kissfft-bench-q15 0755 0 0"
OPT_RS=""
test -f "$ART/e171-rust-probe" && OPT_RS="file /runtimes/e171-rust-probe $ART/e171-rust-probe 0755 0 0"
OPT_MCP=""
test -f "$ART/e171-mcp" && OPT_MCP="file /runtimes/e171-mcp $ART/e171-mcp 0755 0 0"
OPT_ANOM=""
test -f "$ART/e171-anomaly" && OPT_ANOM="file /runtimes/e171-anomaly $ART/e171-anomaly 0755 0 0"
OPT_RTR=""
test -f "$ART/e171-router-v2" && OPT_RTR="file /runtimes/e171-router $ART/e171-router-v2 0755 0 0"
OPT_PIN=""
if test -f "$OUT/e171_pin.txt"; then
    OPT_PIN="dir /etc 0755 0 0
file /etc/e171.pin $OUT/e171_pin.txt 0600 0 0"
fi

# Pre-gzip static UI assets into $OUT/www_gz (#36)
WWW_STAGE=$OUT/www_stage
rm -rf "$WWW_STAGE"
mkdir -p "$WWW_STAGE"
WWW_LIST=""
for f in index.html style.css boot-fetch.js wm.js app.js; do
    if test -f "$NETD/www/$f"; then
        cp "$NETD/www/$f" "$WWW_STAGE/$f"
        gzip -9 -k -f "$WWW_STAGE/$f"
        WWW_LIST+="file /www/$f $WWW_STAGE/$f 0644 0 0
file /www/$f.gz $WWW_STAGE/$f.gz 0644 0 0
"
    fi
done
# Pre-gzip built-in apps into /www/apps/<id>/ (/mnt/apps/<id>/ overrides at runtime)
if test -d "$NETD/apps"; then
    WWW_LIST+="dir /www/apps 0755 0 0
"
    for adir in "$NETD/apps"/*; do
        test -d "$adir" || continue
        aid=$(basename "$adir")
        mkdir -p "$WWW_STAGE/apps/$aid"
        WWW_LIST+="dir /www/apps/$aid 0755 0 0
"
        for af in "$adir"/*; do
            test -f "$af" || continue
            an=$(basename "$af")
            cp "$af" "$WWW_STAGE/apps/$aid/$an"
            gzip -9 -k -f "$WWW_STAGE/apps/$aid/$an"
            WWW_LIST+="file /www/apps/$aid/$an $WWW_STAGE/apps/$aid/$an 0644 0 0
file /www/apps/$aid/$an.gz $WWW_STAGE/apps/$aid/$an.gz 0644 0 0
"
        done
    done
fi
ls -lh "$WWW_STAGE"

cat > "$OUT/initramfs_net.list" <<EOF
dir /bin 0755 0 0
dir /dev 0755 0 0
dir /runtimes 0755 0 0
dir /www 0755 0 0
nod /dev/console 0600 0 0 c 5 1
nod /dev/null 0666 0 0 c 1 3
nod /dev/urandom 0666 0 0 c 1 9
nod /dev/e171log 0600 0 0 c 10 120
nod /dev/e171net 0600 0 0 c 10 122
file /bin/e171-httpd $ART/e171-httpd 0755 0 0
$WWW_LIST
$OPT_MPY
$OPT_FFT
$OPT_RS
$OPT_MCP
$OPT_ANOM
$OPT_RTR
$OPT_PIN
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

install -m 0644 "$NETD/$USB_SRC" "$KSRC/drivers/clocksource/$USB_SRC"
sed -i '/e171-/d' "$MK"
printf '\nobj-y += e171-ramlog-msm.o e171-ret-msm.o e171-mmc-msm.o %s\n' "$USB_OBJ" >> "$MK"

"$KSRC/scripts/config" --file "$KBUILD/.config" \
    --set-str LOCALVERSION -e171-net \
    --set-str INITRAMFS_SOURCE "$OUT/initramfs_net.list" \
    --enable NET \
    --enable INET \
    --enable IP_MULTICAST \
    --enable NETDEVICES \
    --enable ETHERNET \
    --disable IPV6 \
    --disable WIRELESS \
    --disable WLAN \
    --disable NETFILTER \
    --disable NET_SCHED \
    --disable INET_DIAG \
    --disable TCP_CONG_ADVANCED

make -C "$KSRC" O="$KBUILD" olddefconfig
make -C "$KSRC" O="$KBUILD" -j"$(nproc)" zImage
cp "$KBUILD/arch/arm/boot/zImage" "$ART/zImage-net"
ls -lh "$ART/zImage-net"
