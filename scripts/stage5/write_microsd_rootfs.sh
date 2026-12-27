#!/usr/bin/env bash
# Safe owner-invoked script to write e171-rootfs-ext3.img to the dedicated 2 GiB microSD.
# NEVER run blindly — verifies sysfs path, unmounted state, and size before writing.
set -euo pipefail

IMG="${1:-/home/ozand/.cache/e171-stage2/out/artifacts/e171-rootfs-ext3.img}"
DEV="${2:-/dev/sdb}"
EXPECTED_USB="${E171_USB:-3-3.3.2}"

test -f "$IMG" || { echo "missing image: $IMG"; exit 1; }
test -b "$DEV" || { echo "missing block device: $DEV"; exit 1; }

NAME="$(basename "$DEV")"
SYSPATH="$(readlink -f "/sys/block/$NAME")"
echo "Device: $DEV -> $SYSPATH"
echo "$SYSPATH" | grep -q "/$EXPECTED_USB/" || { echo "REFUSED: $DEV is not under USB path $EXPECTED_USB"; exit 1; }

if mount | grep -q "^$DEV"; then
    echo "REFUSED: $DEV is mounted"; exit 1
fi

SZ="$(blockdev --getsize64 "$DEV")"
echo "Size: $SZ bytes"
# Must be ~1.5..2.5 GiB (dedicated 2 GiB test card)
if [ "$SZ" -lt 1500000000 ] || [ "$SZ" -gt 2500000000 ]; then
    echo "REFUSED: unexpected device size $SZ"; exit 1
fi

read -r -p "Type YES to overwrite $DEV ($SYSPATH) with $IMG: " ANS
[ "$ANS" = "YES" ] || { echo "Aborted."; exit 1; }

dd if="$IMG" of="$DEV" bs=1M conv=fsync status=progress
sync
blkid "$DEV"
echo "DONE: rootfs written to $DEV (resize2fs optional)."
