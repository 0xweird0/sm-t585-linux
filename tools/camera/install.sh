#!/bin/sh
# Copyright (C) 2026 0xweird0
# https://github.com/0xweird0/sm-t585-linux
set -e
H=$(getent passwd "$1" | cut -d: -f6); [ -d "$H" ] || { echo "which user?"; exit 1; }
W=/etc/wireplumber/wireplumber.conf.d/51-camera-sides.conf; P=$H/.local/share/gstreamer-1.0/presets/GstVP8Enc.prs
S=/usr/share/glib-2.0/schemas; D=/usr/local/lib/t585/spa
units="/etc/systemd/user/pipewire.service.d /etc/systemd/user/wireplumber.service.d"
schemas() { ! command -v glib-compile-schemas > /dev/null || glib-compile-schemas $S 2> /dev/null || true; }
if [ "$2" = remove ]; then
	rm -f "$W" "$P" $S/90_t585-camera.gschema.override
	for u in $units; do rm -f "$u/50-t585-camera.conf"; done
	rm -rf "$D"; schemas
	echo "removed, restart the tablet"; exit
fi
cd "$(dirname "$0")"
[ ! -e "$P" ] || cmp -s GstVP8Enc.prs "$P" || { echo "$P is there already, not touched"; exit 1; }
install -D -m 644 51-camera-sides.conf "$W"
for d in .local .local/share .local/share/gstreamer-1.0 .local/share/gstreamer-1.0/presets; do [ -d "$H/$d" ] || install -d -o "$1" -g "$(id -gn "$1")" "$H/$d"; done
install -m 644 -o "$1" -g "$(id -gn "$1")" GstVP8Enc.prs "$P"
[ ! -d $S ] || { install -m 644 90_t585-camera.gschema.override $S/; schemas; }

# PipeWire's camera part has to fit its version and the C library
v=$(pipewire --version 2> /dev/null | sed -n 's/^Compiled with libpipewire //p')
kind=
case $v in 1.6.*) kind=1.6 ;; esac
if [ -e /lib/ld-musl-aarch64.so.1 ]; then
	[ "$kind" = 1.6 ] && kind=musl || kind=
fi
if [ -n "$kind" ]; then
	install -D -m 644 spa/$kind/v4l2/libspa-v4l2.so $D/v4l2/libspa-v4l2.so
	install -m 644 spa/COPYING $D/
	if [ -d /run/systemd/system ]; then
		for u in $units; do install -D -m 644 50-t585-camera.conf "$u/50-t585-camera.conf"; done
	else
		echo "Start PipeWire with SPA_PLUGIN_DIR=$D:/usr/lib/spa-0.2"
	fi
elif [ "${v#1.4.}" = "$v" ]; then
	echo "PipeWire ${v:-?} is not known here: it keeps its own camera part, videos can stutter"
fi
echo "installed, restart the tablet"
