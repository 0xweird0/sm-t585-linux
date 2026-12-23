#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
# Copyright (C) 2026 0xweird0
# https://github.com/0xweird0/sm-t585-linux
"""Save the boot image of an SM-T585 on the PC, and write it back.

  python3 boot-backup.py backup           tablet in TWRP, USB cable connected
  python3 boot-backup.py restore [FILE]   tablet in the rescue shell or in TWRP

Without FILE, restore writes boot-android.img from the current folder.
"""
import hashlib
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import time

TABLET = (os.environ.get("TABLET", "10.55.0.2"), 4444)
MAX = 33554432
ANDROID, LINUX = "boot-android.img", "boot-linux.img"
KEPT = "/data/linux/BOOT-android-current.img"

FIND = r"""
B=${B:-/dev/block/$(grep -lx PARTNAME=BOOT /sys/class/block/mmcblk0p*/uevent 2>/dev/null | sed 's,/uevent$,,; s,.*/,,' | head -n 1)}
[ -b "$B" ] || B=/dev/${B##*/}
[ -b "$B" ] || { echo "ERROR no BOOT partition found"; exit 1; }
"""

WRITE = FIND + r"""
F=$1 SIZE=$2 SUM=$3 OLD=/tmp/t585-old-boot.img
sum() { head -c "$SIZE" "$1" | sha256sum | cut -d' ' -f1; }
fresh() { sync; echo 3 2>/dev/null > /proc/sys/vm/drop_caches; }
[ "$(sum "$F")" = "$SUM" ] || { echo "ERROR the file arrived damaged. Nothing was written."; exit 1; }
dd if="$B" of="$OLD" bs=1048576 2>/dev/null || { echo "ERROR BOOT cannot be read. Nothing was written."; exit 1; }
dd if="$F" of="$B" bs=1048576 2>/dev/null
fresh
if [ "$(sum "$B")" = "$SUM" ]; then rm -f "$OLD" "$F"; echo "WRITTEN"; exit 0; fi
dd if="$OLD" of="$B" bs=1048576 2>/dev/null
fresh
if cmp "$OLD" "$B" >/dev/null 2>&1; then echo "ERROR writing failed. The old boot image is back."; exit 1; fi
echo "ERROR writing failed. DO NOT RESTART the tablet. Run restore again."
exit 1
"""


def die(text):
    sys.exit("\n" + text)


def digest(data):
    return hashlib.sha256(data).hexdigest()


def is_linux(data):
    return b"printk.devkmsg=on" in data[:2048]


def check_image(data, name):
    if data[:8] != b"ANDROID!":
        die(f"{name} is not a boot image.")
    if len(data) > MAX:
        die(f"{name} is too large for the BOOT partition.")


class Adb:
    name = "adb"

    def __init__(self):
        self.root = None

    def run(self, *args, binary=False):
        r = subprocess.run(["adb", *args], stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        return r.stdout if binary else r.stdout.decode(errors="replace").strip()

    def find(self):
        """None if a usable tablet is connected, or the reason why not."""
        if not shutil.which("adb"):
            return "adb is not installed (Debian, Ubuntu: sudo apt install adb)."
        lines = [l.split() for l in self.run("devices").splitlines() if "\t" in l]
        if not lines:
            return "adb finds no tablet. Start TWRP and connect the USB cable."
        if len(lines) > 1:
            return "More than one device is connected. Leave only the tablet."
        if lines[0][1] == "unauthorized":
            return "Allow USB debugging on the tablet, or start TWRP."
        if lines[0][1] not in ("device", "recovery"):
            return f"adb says '{lines[0][1]}'. Unplug the cable and plug it in again."
        if self.run("shell", "id -u") == "0":
            self.root = False
        elif self.run("shell", "su -c 'id -u'") == "0":
            self.root = True
        else:
            return "No access to the boot image from here. Start TWRP and try again."
        model = self.run("shell", "getprop ro.product.device; getprop ro.boot.bootloader")
        if "gtaxllte" not in model and "T585" not in model:
            return "This is not an SM-T585 (it says: " + " ".join(model.split()) + ")."
        return None

    def script(self, text, *args):
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, "t585-boot.sh")
            with open(path, "w", newline="\n") as f:
                f.write(text)
            to = self.folder() + "/t585-boot.sh"
            self.run("push", path, to)
        cmd = " ".join(["sh", to, *args])
        out = self.run("shell", f"su -c '{cmd}'" if self.root else cmd)
        self.run("shell", f"rm -f {to}")
        return out

    def folder(self):
        return "/data/local/tmp" if self.root else "/tmp"

    def read(self, path):
        """The bytes of a file or partition on the tablet, checked."""
        copy = self.folder() + "/t585-copy.img"
        out = self.script(FIND + f"""
F={path}
[ "$F" = BOOT ] && F=$B
[ -e "$F" ] || {{ echo "ERROR missing"; exit 1; }}
cat "$F" > {copy} || {{ echo "ERROR cannot read $F"; exit 1; }}
chmod 644 {copy}
echo "SUM $(sha256sum {copy} | cut -d' ' -f1)"
""")
        if "SUM " not in out:
            return None
        with tempfile.TemporaryDirectory() as d:
            here = os.path.join(d, "copy.img")
            self.run("pull", copy, here)
            data = open(here, "rb").read() if os.path.exists(here) else b""
        self.script(f"rm -f {copy}\n")
        if digest(data) != out.split("SUM ")[1].split()[0]:
            die("The copy is not the same as on the tablet. Try another cable or USB port.")
        return data

    def write(self, data):
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, "new.img")
            with open(path, "wb") as f:
                f.write(data)
            to = self.folder() + "/t585-new-boot.img"
            self.run("push", path, to)
        text = WRITE.replace("OLD=/tmp/", f"OLD={self.folder()}/")
        return self.script(text, to, str(len(data)), digest(data))

    def restart(self):
        self.run("reboot")


class Rescue:
    name = "the rescue shell"

    def find(self):
        try:
            self.s = socket.create_connection(TABLET, 4)
        except OSError:
            return "The rescue shell does not answer over USB."
        self.s.settimeout(90)
        out = self.command("cat /proc/device-tree/compatible | tr '\\000' ' '; id -u")
        if "gtaxllte" not in out:
            return "The device at the USB address is not an SM-T585."
        return None

    def until(self, mark):
        got = b""
        while mark not in got:
            part = self.s.recv(65536)
            if not part:
                die("The connection was lost. Connect the cable again and repeat.")
            got += part
        return got.split(mark)[0].decode(errors="replace").strip()

    def command(self, text):
        self.s.sendall((text + "; echo END''MARK\n").encode())
        return self.until(b"ENDMARK\n")

    def put(self, data, path):
        self.s.sendall(f"echo RE''ADY; head -c {len(data)} > {path}; echo END''MARK\n".encode())
        self.until(b"READY\n")
        self.s.sendall(data)
        self.until(b"ENDMARK\n")

    def write(self, data):
        self.put(WRITE.encode(), "/tmp/t585-boot.sh")
        self.put(data, "/tmp/t585-new-boot.img")
        return self.command("sh /tmp/t585-boot.sh /tmp/t585-new-boot.img "
                            f"{len(data)} {digest(data)}")

    def restart(self):
        self.s.sendall(b"sync; busybox reboot -f || reboot -f\n")
        time.sleep(1)


def save(data, name):
    if os.path.exists(name):
        if open(name, "rb").read() == data:
            print(f"{name} is already here, and it is the same.")
            return
        base, end = os.path.splitext(name)
        name = f"{base}-{time.strftime('%Y%m%d-%H%M%S')}{end}"
    with open(name + ".part", "wb") as f:
        f.write(data)
        f.flush()
        os.fsync(f.fileno())
    os.replace(name + ".part", name)
    with open(name + ".sha256", "w", newline="\n") as f:
        f.write(f"{digest(data)}  {os.path.basename(name)}\n")
    print(f"Saved: {os.path.abspath(name)}")


def backup():
    tablet = Adb()
    problem = tablet.find()
    if problem:
        die(problem)
    print("Reading the boot image ...")
    data = tablet.read("BOOT")
    if data is None:
        die("The boot image could not be read.")
    check_image(data, "The boot image of the tablet")
    if not is_linux(data):
        save(data, ANDROID)
    else:
        print("The boot menu is already on this tablet.")
        save(data, LINUX)
        old = tablet.read(KEPT)
        if old is None:
            die(f"There is no Android backup on the tablet ({KEPT}).\n"
                f"Only {LINUX} was saved.")
        check_image(old, KEPT)
        if is_linux(old):
            die(f"{KEPT} is not from Android. Only {LINUX} was saved.")
        save(old, ANDROID)
    print("\nKeep these files on the PC. To write Android back:\n"
          "  python3 boot-backup.py restore")


def restore(name):
    if not os.path.exists(name):
        die(f"{name} is not in this folder. Go to the folder with your backup,\n"
            "or name the file: python3 boot-backup.py restore FILE")
    data = open(name, "rb").read()
    check_image(data, name)
    if os.path.exists(name + ".sha256"):
        if open(name + ".sha256").read().split()[:1] != [digest(data)]:
            die(f"{name} is damaged: it is not the same as when it was saved.")
    else:
        print(f"Note: there is no {name}.sha256, so damage cannot be noticed.")
    reasons = []
    for tablet in (Rescue(), Adb()):
        problem = tablet.find()
        if not problem:
            break
        reasons.append(problem)
    else:
        die("No tablet found.\n- " + "\n- ".join(reasons))
    kind = "Linux boot menu" if is_linux(data) else "Android"
    print(f"Tablet found with {tablet.name}. File: {name} ({kind})")
    if input("Write it to BOOT? Type yes: ").strip().lower() != "yes":
        die("Nothing was changed.")
    print("Writing. Do not unplug the cable ...")
    out = tablet.write(data)
    if "WRITTEN" not in out:
        die(out or "No answer from the tablet. DO NOT RESTART it. Run restore again.")
    print("Done, and checked. The tablet restarts.")
    tablet.restart()


def main():
    args = sys.argv[1:]
    if args == ["backup"]:
        backup()
    elif args[:1] == ["restore"] and len(args) < 3:
        restore(args[1] if len(args) == 2 else ANDROID)
    else:
        sys.exit(__doc__.strip())


if __name__ == "__main__":
    try:
        main()
    except (KeyboardInterrupt, EOFError):
        die("Stopped.")
    except OSError as e:
        die(f"Stopped: {e}")
