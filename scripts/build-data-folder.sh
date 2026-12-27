#!/bin/sh
# Copyright (C) 2026 0xweird0
# https://github.com/0xweird0/sm-t585-linux
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
OUT=${OUT:-$ROOT/out}
export TZ=UTC
DAY=${BUILD_DAY:-$(date +%Y-%m-%d)}
D=$OUT/data-linux
T=$ROOT/tools
rm -rf "$D"
mkdir -p "$D/modules" "$D/images" "$D/charging"
cp -r "$OUT"/modules/lib/modules/* "$D/modules/"
rm -f "$D"/modules/*/build "$D"/modules/*/source
cp -r "$ROOT/installer" "$D/installer"
cp "$ROOT/installer/bootmenu.conf.example" "$D/"
rm "$D/installer/bootmenu.conf.example"

F=$D/installer/files
C=$F/common
put() { install -D -m "$1" "$2" "$3"; }
put 755 "$T/audio/gtaxllte-audio-init.sh" "$C/usr/local/bin/gtaxllte-audio-init.sh"
put 755 "$T/swap/t585-swap" "$C/usr/local/sbin/t585-swap"
put 755 "$T/clock/t585-clock" "$C/usr/local/sbin/t585-clock"
put 644 "$T/video/t585-video.sh" "$C/etc/profile.d/t585-video.sh"
put 755 "$T/modem/modemd-mbim.py" "$C/usr/local/lib/t585-modem/modemd-mbim.py"
put 644 "$T/camera/51-camera-sides.conf" "$C/etc/wireplumber/wireplumber.conf.d/51-camera-sides.conf"
put 644 "$T/camera/GstVP8Enc.prs" "$C/etc/skel/.local/share/gstreamer-1.0/presets/GstVP8Enc.prs"
put 644 "$T/camera/90_t585-camera.gschema.override" "$C/usr/share/glib-2.0/schemas/90_t585-camera.gschema.override"
put 644 "$T/debian/50-bluetooth-music-only.conf" "$C/etc/wireplumber/wireplumber.conf.d/50-bluetooth-music-only.conf"
put 644 "$T/debian/90-usb-gadget.conf" "$C/etc/NetworkManager/conf.d/90-usb-gadget.conf"
put 600 "$T/debian/usb-to-pc.nmconnection" "$C/etc/NetworkManager/system-connections/usb-to-pc.nmconnection"
put 644 "$T/audio/gtaxllte-audio-init.service" "$F/systemd/etc/systemd/system/t585-audio.service"
put 644 "$T/swap/t585-swap.service" "$F/systemd/etc/systemd/system/t585-swap.service"
put 644 "$T/clock/t585-clock.service" "$F/systemd/etc/systemd/system/t585-clock.service"
put 644 "$T/video/51-t585-video.conf" "$F/systemd/etc/environment.d/51-t585-video.conf"
put 644 "$T/modem/t585-modem.service" "$F/systemd/etc/systemd/system/t585-modem.service"
put 755 "$ROOT/installer/openrc/t585-audio" "$F/openrc/etc/init.d/t585-audio"
put 755 "$ROOT/installer/openrc/t585-swap" "$F/openrc/etc/init.d/t585-swap"
put 755 "$ROOT/installer/openrc/t585-clock" "$F/openrc/etc/init.d/t585-clock"
put 755 "$ROOT/installer/openrc/t585-modem" "$F/openrc/etc/init.d/t585-modem"
put 755 "$ROOT/installer/openrc/t585-sound" "$F/openrc/usr/local/bin/t585-sound"
put 644 "$ROOT/installer/openrc/t585-sound.desktop" "$F/openrc/etc/xdg/autostart/t585-sound.desktop"
rm -r "$D/installer/openrc"
for v in 1.6 musl; do
	put 644 "$T/camera/spa/$v/v4l2/libspa-v4l2.so" "$D/installer/camera/$v/v4l2/libspa-v4l2.so"
done
put 644 "$T/camera/spa/COPYING" "$D/installer/camera/COPYING"
put 644 "$T/camera/50-t585-camera.conf" "$D/installer/camera/50-t585-camera.conf"
mkdir -p "$D/installer/firmware"
cp -r "$ROOT/initramfs/vendor/firmware/." "$D/installer/firmware/"
for t in ${THEMES:-}; do cp "$t" "$D/charging/"; done

tar -C "$OUT" --owner=0 --group=0 --sort=name --mtime="$DAY" --transform='s,^data-linux,linux,' \
	-czf "$OUT/data-linux.tar.gz" data-linux
ls -l "$OUT/data-linux.tar.gz"
