#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
# Copyright (C) 2026 0xweird0
# https://github.com/0xweird0/sm-t585-linux
"""Runs mbimcli against the translator with a pretend modem. Needs no tablet."""
import importlib.util, os, pty, socket, struct, subprocess, sys, threading, tty
sys.dont_write_bytecode = True
here = os.path.dirname(os.path.abspath(__file__))
s = importlib.util.spec_from_file_location("m", here + "/modemd-mbim.py")
m = importlib.util.module_from_spec(s); s.loader.exec_module(m)

ours, theirs = socket.socketpair(socket.AF_UNIX, socket.SOCK_SEQPACKET)
rfs, _keep = socket.socketpair()
master, slave = pty.openpty(); tty.setraw(slave); tty.setraw(master)

def modem():
    def out(cmd, kind, d):
        theirs.send(struct.pack("<HBBBBB", 7 + len(d), 1, 0, cmd >> 8, cmd & 255, kind) + d)
    out(0x0101, 3, b"\0")
    out(0x050c, 3, b"\x0a" + bytes.fromhex("98020000000000000010"))
    out(0x0501, 3, b"\x82\0")
    while True:
        r = theirs.recv(4096)
        if not r: return
        cmd, kind, d = r[4] << 8 | r[5], r[6], r[7:]
        assert len(r) == struct.unpack_from("<H", r)[0]
        if cmd == 0x0a02: out(cmd, 2, b"\x0f001010000000001")
        elif cmd == 0x0a03: out(cmd, 2, b"\x01\x0f490154203237518")
        elif cmd == 0x0107:
            out(cmd, 3, d[:1])
        elif cmd == 0x0d14:
            assert len(r) == 201
            out(0x0706, 3, b"\x51"); out(0x0805, 3, b"\x21\x01\x02" + bytes(16))
        elif cmd == 0x0803: out(cmd, 2, b"\x05\x02\x2100101#" + bytes(16))
        elif cmd == 0x0d04:
            assert len(r) == 112
            if d[0]:
                out(0x0d09, 3, b"\x01\x07\0" + bytes([10, 1, 2, 3, 10, 0, 0, 1, 10, 0, 0, 2]) + bytes(12))
            out(0x0d10, 3, bytes([1, 1 if d[0] else 3, 0, 0]))
        elif cmd == 0x0d01: assert len(r) == 134

t = m.Translator(ours.detach(), rfs.detach(), master)
threading.Thread(target=t.run, daemon=True).start()
threading.Thread(target=modem, daemon=True).start()
bad = 0
for a, want in (("--query-device-caps", "490154203237518"), ("--query-subscriber-ready-status", "initialized"),
          ("--set-radio-state=on", "on"), ("--query-registration-state", "home"), ("--query-signal-state", "16"),
          ("--query-packet-service-state", "attached"), ("--query-pin-state", "unlocked"), ("--query-pin-list", "PIN"),
          ("--query-home-provider", "00101"), ("--query-device-services", "basic-connect"),
          ("--connect=session-id=0,access-string=internet,ip-type=ipv4", "10.1.2.3"),
          ("--query-ip-configuration", "10.0.0.2"), ("--query-connection-state", "activated"),
          ("--disconnect=0", "deactivated"), ("--set-radio-state=off", "off")):
    r = subprocess.run(["timeout", "8", "mbimcli", "-d", os.ttyname(slave), a], capture_output=True, text=True)
    good = r.returncode == 0 and want in r.stdout
    bad += not good
    print("ok  " if good else "FAIL", a)
    if not good or "-v" in sys.argv: print((r.stdout + r.stderr)[-900:])
print("%d failed" % bad, flush=True); os._exit(bool(bad))
