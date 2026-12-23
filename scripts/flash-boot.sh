#!/bin/sh
# Copyright (C) 2026 0xweird0
# https://github.com/0xweird0/sm-t585-linux
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." 2>/dev/null && pwd || echo .)
IMG=${1:-}
DEV=${2:-/dev/block/by-name/BOOT}

usage() {
    echo "usage: $0 <boot.img> [device]   (default device: /dev/block/by-name/BOOT)" >&2
    exit 1
}

[ -n "$IMG" ] || usage
[ -f "$IMG" ] || { echo "not a file: $IMG" >&2; exit 1; }
[ -b "$DEV" ] || { echo "not a block device: $DEV" >&2; exit 1; }
[ "$(id -u)" -eq 0 ] || { echo "must run as root (Android: su -c '...')" >&2; exit 1; }

SIZE=$(wc -c < "$IMG" | tr -d ' ')
[ "$SIZE" -gt 0 ] || { echo "empty image" >&2; exit 1; }
[ "$SIZE" -le 33554432 ] || { echo "image is larger than 32 MiB ($SIZE bytes)" >&2; exit 1; }

mkdir -p "$ROOT/out"
BACKUP=${BACKUP:-$ROOT/out/boot-backup-$(date +%Y%m%d-%H%M%S).img}
echo "Backing up $DEV to $BACKUP ..."
dd if="$DEV" of="$BACKUP" bs=4096 2>/dev/null || { echo "backup failed; aborting" >&2; exit 1; }
echo "Backup saved: $BACKUP ($(wc -c < "$BACKUP" | tr -d ' ') bytes)"

if [ "${YES:-0}" != 1 ]; then
    printf 'Write %s (%s bytes) to %s? Type YES: ' "$IMG" "$SIZE" "$DEV"
    read -r ans
    [ "$ans" = YES ] || { echo "aborted" >&2; exit 1; }
fi

dd if="$IMG" of="$DEV" bs=4096 conv=fsync 2>/dev/null || { echo "write failed" >&2; exit 1; }

BLOCKS=$(( (SIZE + 4095) / 4096 ))
A=$(sha256sum "$IMG" | awk '{print $1}')
B=$(dd if="$DEV" bs=4096 count="$BLOCKS" 2>/dev/null | head -c "$SIZE" | sha256sum | awk '{print $1}')
if [ "$A" != "$B" ]; then
    echo "read-back mismatch: image=$A device=$B" >&2
    echo "restore with: dd if=$BACKUP of=$DEV bs=4096" >&2
    exit 1
fi
echo "Wrote and verified $DEV (sha256 $A). Reboot when ready."
