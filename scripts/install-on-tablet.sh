#!/bin/sh
# SPDX-License-Identifier: GPL-2.0
# Copyright (C) 2026 0xweird0
# https://github.com/0xweird0/sm-t585-linux

HERE=$(cd "$(dirname "$0")" && pwd)
L=${L:-/data/linux}
B=${B:-/dev/block/$(grep -lx PARTNAME=BOOT /sys/class/block/mmcblk0p*/uevent 2>/dev/null |
	sed 's,/uevent$,,; s,.*/,,' | head -n 1)}
CONF=$L/bootmenu.conf

die() { echo; echo "$*" >&2; exit 1; }
sum() { sha256sum "$1" | cut -d' ' -f1; }
is_ours() { head -c 2048 "$1" | grep -q 'printk\.devkmsg=on'; }

echo "=================================="
echo "  SM-T585 LINUX  by 0xweird0"
echo "  github.com/0xweird0/sm-t585-linux"
echo "=================================="
echo
echo "== Checks"
[ "$(id -u)" = 0 ] || die "Run it as root: su -c 'sh $0'"
model="$(getprop ro.product.device) $(getprop ro.boot.bootloader)"
case $model in
gtaxllte* | *" T585"*) ;;
*) die "This is '$model', not an SM-T585 (gtaxllte). Nothing was changed." ;;
esac
grep -q ' /data ' /proc/mounts || mount /data 2>/dev/null
data=$(grep ' /data ' /proc/mounts | head -n 1)
[ -n "$data" ] || die "/data cannot be opened. See docs/PROBLEMS.md. Nothing was changed."
case "$data $(getprop ro.crypto.type)" in
/dev/block/dm-* | *" file")
	die "/data is encrypted, so the boot menu could not read it. See docs/PROBLEMS.md. Nothing was changed." ;;
*" /data ext4 "*) ;;
*) die "/data is not ext4, so the boot menu could not read it. See docs/PROBLEMS.md. Nothing was changed." ;;
esac
[ -b "$B" ] || die "No BOOT partition found. Nothing was changed."
for p in /sys/class/power_supply/battery/capacity /sys/class/power_supply/*/capacity; do
	[ -r "$p" ] && { level=$(cat "$p"); break; }
done
[ "${level:-0}" -ge 30 ] || die "Battery: ${level:-?} %. Charge it to 30 % or more first."
cd "$HERE" || exit 1
for f in boot.img data-linux.tar.gz SHA256SUMS; do [ -s $f ] || die "$HERE/$f is missing."; done
for f in boot.img data-linux.tar.gz; do
	[ "$(sum $f)" = "$(sed -n "s/^\([0-9a-f]*\)  $f\$/\1/p" SHA256SUMS)" ] || die "$f is damaged. Copy it again."
done
size=$(wc -c < boot.img)
[ "$size" -le 33554432 ] || die "boot.img is too large."
[ "$(df -k "${L%/*}" | awk 'END { print $(NF - 2) }')" -gt 200000 ] || die "Less than 200 MB free."
echo "SM-T585, battery $level %, files are complete"

echo "== Files to $L"
mkdir -p "$L/images" "$L/charging" "$L/modules" || exit 1
rm -rf "$L/.new"
mkdir "$L/.new" && tar xzf data-linux.tar.gz -C "$L/.new" || die "Could not unpack."
N=$L/.new/linux
rm -rf "$L/installer" && mv "$N/installer" "$L/installer" || exit 1
for d in "$N"/modules/*; do
	rm -rf "$L/modules/${d##*/}" && mv "$d" "$L/modules/" || exit 1
done
for f in "$N"/charging/*.anim; do
	[ ! -e "$f" ] || [ -e "$L/charging/${f##*/}" ] || mv "$f" "$L/charging/"
done
mv "$N/bootmenu.conf.example" "$L/"
rm -rf "$L/.new"
chown -R 0:0 "$L/installer" "$L/modules"

if [ -e "$CONF" ]; then
	echo "Your settings stay: $CONF"
else
	( umask 077; cat "$L/bootmenu.conf.example" > "$CONF" )
	echo "Settings: $CONF"
fi

echo "== Backup of BOOT"
A=$L/BOOT-android-current.img
if is_ours "$B"; then
	echo "The boot menu is there already: this is an update."
	OLD=$L/BOOT-before-update.img
	[ -e "$A" ] || echo "Note: there is no Android backup, $A"
else
	[ ! -e "$A" ] || cmp -s "$A" "$B" || mv "$A" "$L/BOOT-android-old.img"
	OLD=$A
fi
[ "$OLD" = "$A" ] && [ -e "$A" ] || dd if="$B" of="$OLD" bs=1048576 2>/dev/null
cmp "$B" "$OLD" || die "The backup is not the same as BOOT. BOOT was not changed."
echo "Saved as $OLD"

echo "== Boot image"
dd if=boot.img of="$B" bs=1048576 2>/dev/null
sync
echo 3 2>/dev/null > /proc/sys/vm/drop_caches
if [ "$(head -c "$size" "$B" | sha256sum | cut -d' ' -f1)" != "$(sum boot.img)" ]; then
	echo "Reading it back gave something else. Putting the old one back."
	dd if="$OLD" of="$B" bs=1048576 2>/dev/null; sync
	cmp "$B" "$OLD" && die "The old one is back. Nothing is broken, but it was not installed."
	die "DO NOT RESTART. Write $OLD to BOOT with TWRP or Odin first."
fi
echo
echo "Done. Restart: the boot menu comes."
echo "Then: Reboot to recovery, and back up only Boot, with the name: linux"
echo
echo "Help: github.com/0xweird0/sm-t585-linux"
