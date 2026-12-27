#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
# Copyright (C) 2026 0xweird0
# https://github.com/0xweird0/sm-t585-linux
"""Open the rescue shell of an SM-T585 on the PC, or go into one of its distros.

  python3 connect.py                      rescue shell over the USB cable
  python3 connect.py ADDRESS              over Wi-Fi (tap "Wi-Fi shell" on the tablet)
  python3 connect.py --distro [NAME]      into a distro, to repair it
  python3 connect.py ADDRESS --distro [NAME]

The tablet must show the rescue shell, not a running distro.
"""
import os
import re
import socket
import sys
import threading

USB, PORT = "10.55.0.2", 4444
IMAGES = "/mnt/data/linux/images"

SHELL = r"""
alias ll='ls -l'
alias reboot='sync; busybox reboot -f'
alias poweroff='sync; busybox poweroff -f'
alias recovery='sync; busybox reboot -f recovery'
"""

DISTRO = r"""
I=$1 N=${1##*/} M=/mnt/distro
N=${N%.img}
inside() { ls -l /proc/[0-9]*/root 2>/dev/null | awk -v m="$M" '$NF == m { split($(NF - 2), a, "/"); print a[3] }'; }
close() {
	p=$(inside)
	[ -z "$p" ] || { kill $p; sleep 2; p=$(inside); [ -z "$p" ] || { kill -9 $p; sleep 1; }; } 2>/dev/null
	for d in $(awk -v m="$M" '$2 == m || index($2, m "/") == 1 { print $2 }' /proc/mounts | sort -r); do
		umount "$d" || return 1
	done
	sync
}
[ -f "$I" ] || { echo "ERROR: $I is not there."; exit 1; }
[ -z "$(inside)" ] || { echo "ERROR: a distro is already open in another window. Leave it there with: exit"; exit 1; }
close || { echo "ERROR: $M is still in use. Restart the tablet and try again."; exit 1; }
if losetup -a | grep -qF "$N.img"; then
	echo "ERROR: $N is in use, maybe by the installer. Restart the tablet and try again."; exit 1
fi
mkdir -p $M
[ -e /dev/loop-control ] || mknod /dev/loop-control c 10 237
mount -t ext4 -o loop "$I" $M || { echo "ERROR: $N does not open. Its file may be damaged."; exit 1; }
if [ -e $M/bin/sh ] || [ -L $M/bin/sh ]; then
	mkdir -p $M/proc $M/sys $M/dev $M/run
	mount -t proc proc $M/proc && mount -o bind /sys $M/sys && mount -o bind /dev $M/dev &&
		mount -t tmpfs tmpfs $M/run || { echo "ERROR: $N could not be prepared."; close; exit 1; }
	[ ! -d /dev/pts ] || mount -o bind /dev/pts $M/dev/pts
	go() { chroot $M /usr/bin/env -i HOME=/root TERM=dumb LANG=C.UTF-8 PATH=/usr/sbin:/usr/bin:/sbin:/bin PS1="$N# " "$@"; }
	{ grep '^nameserver' /etc/resolv.conf 2>/dev/null || echo nameserver 1.1.1.1; } > /tmp/t585-dns
	go /bin/sh -c 'cd /etc; if [ -L resolv.conf ]; then mkdir -p "$(dirname "$(readlink resolv.conf)")"; fi
		[ -s resolv.conf ] || cat > resolv.conf' < /tmp/t585-dns
	echo "You are in $N, as root. No sudo needed. To leave and close it: exit"
	go /bin/sh -i
	trap '' PIPE HUP
	echo "Closing $N ..."
else
	echo "ERROR: there is no Linux in $N."
fi
cd /
if close; then echo "$N is closed. You can restart the tablet."
else echo "ERROR: $N is still in use. Type sync before you restart."; fi
"""


def die(text):
    sys.exit("\n" + text)


class Tablet:
    def __init__(self, address):
        self.wifi = address != USB
        try:
            self.s = socket.create_connection((address, PORT), 5)
        except OSError:
            if self.wifi:
                die(f"No answer from {address}. On the tablet: open the rescue shell and tap\n"
                    "Wi-Fi shell. The address is at the top. The PC must be in the same Wi-Fi.")
            die("No answer over USB. Open the rescue shell in the boot menu and connect the\n"
                "cable. Over Wi-Fi: tap Wi-Fi shell, then python3 connect.py ADDRESS")
        self.s.settimeout(20)
        if "gtaxllte" not in self.command("cat /proc/device-tree/compatible | tr '\\000' ' '"):
            die("This device is not an SM-T585.")

    def until(self, mark):
        got = b""
        while mark not in got:
            part = self.s.recv(65536)
            if not part:
                die("The connection was lost.")
            got += part
        return got.split(mark)[0].decode(errors="replace").strip()

    def command(self, text):
        self.s.sendall((text + "; echo END''MARK\n").encode())
        return self.until(b"ENDMARK\n")

    def put(self, text, path):
        data = text.encode()
        self.s.sendall(f"echo RE''ADY; head -c {len(data)} > {path}; echo END''MARK\n".encode())
        self.until(b"READY\n")
        self.s.sendall(data)
        self.until(b"ENDMARK\n")

    def talk(self, start):
        """Give the keyboard to the tablet until its shell ends."""
        self.s.settimeout(None)
        self.s.sendall((start + "\n").encode())
        ended = threading.Event()

        def show():
            try:
                while True:
                    part = self.s.recv(65536)
                    if not part:
                        break
                    sys.stdout.buffer.write(part)
                    sys.stdout.buffer.flush()
            except OSError:
                pass
            ended.set()
            if not leaving.is_set():
                print("\nDisconnected.", flush=True)
                os._exit(0)

        leaving = threading.Event()
        threading.Thread(target=show, daemon=True).start()
        try:
            for line in sys.stdin:
                self.s.sendall(line.encode())
        except KeyboardInterrupt:
            print()
        except OSError:
            pass
        leaving.set()
        try:
            self.s.shutdown(socket.SHUT_WR)
        except OSError:
            pass
        if not ended.wait(20):
            die("A command is still running on the tablet. Wait for it before you restart.")
        print("\nDisconnected.")


def choose(tablet, name):
    out = tablet.command(f"ls {IMAGES}/")
    found = [f[:-4] for f in out.split() if re.fullmatch(r"[\w.+-]+\.img", f)]
    if not found:
        die("There is no distro on this tablet.")
    if name:
        name = name[:-4] if name.endswith(".img") else name
        if name not in found:
            die(f"{name} is not on this tablet. There is: " + ", ".join(found))
        return name
    if len(found) == 1:
        return found[0]
    for n, f in enumerate(found, 1):
        print(f"  {n}  {f}")
    answer = input("Which one? Number: ").strip()
    if not answer.isdigit() or not 1 <= int(answer) <= len(found):
        die("Nothing was opened.")
    return found[int(answer) - 1]


def main():
    args, address, distro, name = sys.argv[1:], USB, False, None
    if args and not args[0].startswith("-"):
        address = args.pop(0)
    if args and args[0] == "--distro" and len(args) < 3:
        distro, name = True, args[1] if len(args) == 2 else None
        args = []
    if args:
        sys.exit(__doc__.strip())
    tablet = Tablet(address)
    if distro:
        name = choose(tablet, name)
        tablet.put(DISTRO, "/tmp/t585-distro.sh")
        tablet.talk(f"exec sh /tmp/t585-distro.sh {IMAGES}/{name}.img 2>&1")
    else:
        tablet.put(SHELL, "/tmp/t585-shell.rc")
        print("Connected to the rescue shell. You are root: be careful. To leave: exit", flush=True)
        tablet.talk("ENV=/tmp/t585-shell.rc PS1='rescue# ' exec sh -i 2>&1")


if __name__ == "__main__":
    try:
        main()
    except (KeyboardInterrupt, EOFError):
        die("Stopped.")
    except OSError as e:
        die(f"Stopped: {e}")
