#!/usr/bin/env bash
set -euo pipefail
export ARCH=arm
export CROSS_COMPILE=arm-linux-gnueabi-

ROOT=/work
BB_SRC=$ROOT/src/busybox-1.36.1
OUT=$ROOT/out/rootfs
BB_BUILD=$OUT/busybox-build
STAGE=$OUT/tree
IMG=$ROOT/out/artifacts/e171-rootfs-ext3.img
TARBALL=$ROOT/out/artifacts/e171-rootfs.tar.gz

rm -rf "$BB_BUILD" "$STAGE"
mkdir -p "$BB_BUILD" "$STAGE" "$ROOT/out/artifacts" /tmp/bb-shims
if ! command -v bzip2 >/dev/null 2>&1; then
    printf '#!/bin/sh\ncat\n' > /tmp/bb-shims/bzip2
    chmod +x /tmp/bb-shims/bzip2
    export PATH="/tmp/bb-shims:$PATH"
fi

# 1. Minimal static ARMv5TE BusyBox 1.36.1
make -C "$BB_SRC" O="$BB_BUILD" allnoconfig >/dev/null
python3 - "$BB_BUILD/.config" <<'PY'
import sys, re
p = sys.argv[1]
want = {
    "CONFIG_STATIC": "y",
    "CONFIG_BUSYBOX": "y",
    "CONFIG_BBCONFIG": "n",
    "CONFIG_FEATURE_COMPRESS_BBCONFIG": "n",
    "CONFIG_CROSS_COMPILER_PREFIX": '"arm-linux-gnueabi-"',
    "CONFIG_EXTRA_CFLAGS": '"-march=armv5te -mcpu=arm926ej-s -O2"',
    "CONFIG_ASH": "y",
    "CONFIG_SH_IS_ASH": "y",
    "CONFIG_SH_IS_NONE": "n",
    "CONFIG_ASH_INTERNAL_GLOB": "y",
    "CONFIG_FEATURE_SH_MATH": "y",
    "CONFIG_FEATURE_EDITING": "y",
    "CONFIG_CAT": "y", "CONFIG_CP": "y", "CONFIG_MV": "y", "CONFIG_RM": "y",
    "CONFIG_LN": "y", "CONFIG_LS": "y", "CONFIG_MKDIR": "y", "CONFIG_RMDIR": "y",
    "CONFIG_CHMOD": "y", "CONFIG_ECHO": "y", "CONFIG_PRINTF": "y", "CONFIG_TEST": "y",
    "CONFIG_TRUE": "y", "CONFIG_FALSE": "y", "CONFIG_SLEEP": "y",
    "CONFIG_MOUNT": "y", "CONFIG_UMOUNT": "y", "CONFIG_UNAME": "y",
    "CONFIG_DMESG": "y", "CONFIG_PS": "y", "CONFIG_FREE": "y", "CONFIG_DF": "y",
    "CONFIG_DU": "y", "CONFIG_GREP": "y", "CONFIG_SED": "y", "CONFIG_HEAD": "y",
    "CONFIG_TAIL": "y", "CONFIG_WC": "y", "CONFIG_SHA256SUM": "y",
    "CONFIG_INIT": "y", "CONFIG_POWEROFF": "y", "CONFIG_REBOOT": "y", "CONFIG_HALT": "y",
    "CONFIG_SYNC": "y", "CONFIG_ID": "y", "CONFIG_WHOAMI": "y", "CONFIG_HOSTNAME": "y",
    "CONFIG_DATE": "y", "CONFIG_UPTIME": "y", "CONFIG_STAT": "y", "CONFIG_TOUCH": "y",
    "CONFIG_MKNOD": "y",
}
lines = open(p).read().splitlines()
out, seen = [], set()
for ln in lines:
    m = re.match(r"^(?:# )?(CONFIG_[A-Z0-9_]+)(?:=| is not set)", ln)
    if m and m.group(1) in want:
        k = m.group(1)
        if k not in seen:
            seen.add(k)
            out.append(f"# {k} is not set" if want[k] == "n" else f"{k}={want[k]}")
    else:
        out.append(ln)
for k, v in want.items():
    if k not in seen:
        out.append(f"# {k} is not set" if v == "n" else f"{k}={v}")
open(p, "w").write("\n".join(out) + "\n")
PY
yes "" | make -C "$BB_SRC" O="$BB_BUILD" oldconfig >/dev/null || true
grep -q '^CONFIG_ASH=y' "$BB_BUILD/.config"
grep -q '^CONFIG_STATIC=y' "$BB_BUILD/.config"
make -C "$BB_SRC" O="$BB_BUILD" -j"$(nproc)" busybox
arm-linux-gnueabi-strip "$BB_BUILD/busybox"
arm-linux-gnueabi-readelf -A "$BB_BUILD/busybox" | grep -q 'Tag_CPU_arch: v5TE'
ls -lh "$BB_BUILD/busybox"

# 2. Populate minimal rootfs tree
mkdir -p "$STAGE"/{bin,sbin,etc/init.d,proc,sys,dev,run,tmp,mnt,root}
install -m 0755 "$BB_BUILD/busybox" "$STAGE/bin/busybox"
for cmd in sh ash cat cp mv rm ln ls mkdir rmdir chmod echo printf test true false sleep \
           mount umount uname dmesg ps free df du grep sed head tail wc sha256sum \
           sync id whoami hostname date uptime stat touch mknod; do
    ln -sf busybox "$STAGE/bin/$cmd"
done
for cmd in init poweroff reboot halt; do
    ln -sf ../bin/busybox "$STAGE/sbin/$cmd"
done

cat > "$STAGE/etc/inittab" <<'EOF'
::sysinit:/etc/init.d/rcS
::askfirst:-/bin/sh
::shutdown:/bin/umount -a -r
EOF

cat > "$STAGE/etc/init.d/rcS" <<'EOF'
#!/bin/sh
mount -t proc proc /proc
mount -t sysfs sysfs /sys
mount -t devtmpfs devtmpfs /dev 2>/dev/null || true
mount -t tmpfs tmpfs /run
mount -t tmpfs tmpfs /tmp
hostname e171
echo "=== E171_BUSYBOX_ROOTFS_READY ==="
uname -a
free
EOF
chmod +x "$STAGE/etc/init.d/rcS"

cat > "$STAGE/etc/hostname" <<'EOF'
e171
EOF

# 3. Pack tarball + ext3 image (no sudo or loop mount needed if mke2fs -d exists)
tar -C "$STAGE" -czf "$TARBALL" .
ls -lh "$TARBALL"
sha256sum "$TARBALL"

if command -v mke2fs >/dev/null 2>&1; then
    truncate -s 16M "$IMG"
    mke2fs -t ext3 -L e171-root -d "$STAGE" -F "$IMG"
    ls -lh "$IMG"
    sha256sum "$IMG"
else
    echo "NOTE: mke2fs not present in container; create ext3 image on host with:"
    echo "  truncate -s 16M e171-rootfs-ext3.img && mke2fs -t ext3 -L e171-root -d <tree> -F e171-rootfs-ext3.img"
fi
