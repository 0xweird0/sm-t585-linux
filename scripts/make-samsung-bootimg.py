#!/usr/bin/env python3
# Copyright (C) 2026 0xweird0
# https://github.com/0xweird0/sm-t585-linux
import argparse
import hashlib
import struct
import subprocess
from pathlib import Path

PAGE = 2048
MAX_BOOT = 32 * 1024 * 1024
DEFAULT_OS_VERSION = 0x14000172


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--kernel", required=True)
    parser.add_argument("--ramdisk", required=True)
    parser.add_argument("--qcdt", required=True)
    parser.add_argument("--output", required=True)
    parser.add_argument("--cmdline", required=True)
    parser.add_argument("--template", default=None)
    parser.add_argument("--os-version", type=lambda s: int(s, 0), default=DEFAULT_OS_VERSION)
    args = parser.parse_args()

    kernel = Path(args.kernel).read_bytes()
    ramdisk = Path(args.ramdisk).read_bytes()
    qcdt = Path(args.qcdt).read_bytes()
    if len(qcdt) % PAGE:
        qcdt += b"\x00" * (PAGE - len(qcdt) % PAGE)

    out = Path(args.output)
    base = out.with_suffix(".base.img")
    subprocess.run(
        [
            "mkbootimg",
            "--kernel", args.kernel,
            "--ramdisk", args.ramdisk,
            "--cmdline", args.cmdline,
            "--base", "0x10000000",
            "--kernel_offset", "0x00008000",
            "--ramdisk_offset", "0x01000000",
            "--second_offset", "0x00f00000",
            "--tags_offset", "0x00000100",
            "--pagesize", str(PAGE),
            "--header_version", "0",
            "--output", str(base),
        ],
        check=True,
    )

    img = bytearray(base.read_bytes())
    if img[:8] != b"ANDROID!":
        raise SystemExit("mkbootimg did not produce an Android boot header")
    if args.template:
        template = Path(args.template)
        if not template.exists():
            raise SystemExit(f"template not found: {template}")
        ref = template.read_bytes()
        img[44:48] = ref[44:48]
    else:
        struct.pack_into("<I", img, 44, args.os_version & 0xFFFFFFFF)
    struct.pack_into("<I", img, 8, len(kernel))
    struct.pack_into("<I", img, 16, len(ramdisk))
    struct.pack_into("<I", img, 28, 0x10F00000)
    struct.pack_into("<I", img, 40, len(qcdt))
    if len(img) % PAGE:
        img += b"\x00" * (PAGE - len(img) % PAGE)
    img += qcdt
    img += b"SEANDROIDENFORCE"

    if len(img) > MAX_BOOT:
        raise SystemExit(f"boot image is {len(img)} bytes, exceeds {MAX_BOOT}")
    out.write_bytes(img)
    base.unlink()
    print(f"wrote {out} ({len(img)} bytes)")
    print(f"sha256 {hashlib.sha256(img).hexdigest()}")


if __name__ == "__main__":
    main()
