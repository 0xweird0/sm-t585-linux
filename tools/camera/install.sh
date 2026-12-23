#!/bin/sh
# Copyright (C) 2026 0xweird0
# https://github.com/0xweird0/sm-t585-linux
set -e
H=$(getent passwd "$1" | cut -d: -f6); [ -d "$H" ] || { echo "which user?"; exit 1; }
W=/etc/wireplumber/wireplumber.conf.d/51-camera-sides.conf; P=$H/.local/share/gstreamer-1.0/presets/GstVP8Enc.prs
[ "$2" = remove ] && { rm -f "$W" "$P"; echo removed; exit; }
cd "$(dirname "$0")"
[ ! -e "$P" ] || cmp -s GstVP8Enc.prs "$P" || { echo "$P is there already, not touched"; exit 1; }
install -D -m 644 51-camera-sides.conf "$W"
for d in .local .local/share .local/share/gstreamer-1.0 .local/share/gstreamer-1.0/presets; do [ -d "$H/$d" ] || install -d -o "$1" -g "$1" "$H/$d"; done
install -m 644 -o "$1" -g "$1" GstVP8Enc.prs "$P"
echo installed
