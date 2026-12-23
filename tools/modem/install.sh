#!/bin/sh
# SPDX-License-Identifier: GPL-2.0
# Copyright (C) 2026 0xweird0
# https://github.com/0xweird0/sm-t585-linux
set -e
L=/usr/local/lib/t585-modem
M=/lib/modules/$(uname -r)/extra/t585-modem
U=/etc/systemd/system/t585-modem.service

[ "$(id -u)" = 0 ] || { echo "run it as root"; exit 1; }
if [ "$1" = remove ]; then
	systemctl disable --now t585-modem.service || true
	rm -f "$U" "$M/wwan.ko" "$M/t585-modem.ko" "$L/modemd-mbim.py"
	depmod
	systemctl daemon-reload
	exit
fi
tr '\0' '\n' < /proc/device-tree/compatible | grep -qx samsung,gtaxllte ||
	{ echo "this is not an SM-T585"; exit 1; }
for c in python3 mmcli modprobe; do
	command -v "$c" > /dev/null || { echo "$c is missing"; exit 1; }
done
for f in modemd-mbim.py t585-modem.service; do
	[ -s "$f" ] || { echo "$f is missing"; exit 1; }
done
if [ -s t585-modem.ko ] && [ -s wwan.ko ]; then
	[ "$(modinfo -F vermagic ./t585-modem.ko | cut -d' ' -f1)" = "$(uname -r)" ] ||
		{ echo "t585-modem.ko is for another kernel"; exit 1; }
	install -d "$M"
	install -m 644 wwan.ko t585-modem.ko "$M/"
	depmod
fi
modinfo t585-modem > /dev/null 2>&1 ||
	{ echo "this kernel has no t585-modem module"; exit 1; }
install -d "$L"
install -m 755 modemd-mbim.py "$L/"
install -m 644 t585-modem.service "$U"
systemctl daemon-reload
systemctl enable t585-modem.service
echo "installed, starts at every boot. Start it now: systemctl start t585-modem"
