#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
# Copyright (C) 2026 0xweird0
# https://github.com/0xweird0/sm-t585-linux
"""Tests starting, waiting and the restart-loop guard. Needs no tablet."""
import importlib.util, os, socket, struct, sys, tempfile, threading, time
sys.dont_write_bytecode = True
here = os.path.dirname(os.path.abspath(__file__))
s = importlib.util.spec_from_file_location("m", here + "/modemd-mbim.py")
m = importlib.util.module_from_spec(s); s.loader.exec_module(m)
bad = 0

def check(what, good):
    global bad
    bad += not good
    print("ok  " if good else "FAIL", what, flush=True)

def code(f, *a):
    try:
        f(*a)
    except SystemExit as e:
        return e.code

m.STATE = tempfile.mkdtemp()
m.UNFINISHED = m.STATE + "/unfinished-starts"
check("first start is allowed", code(m.count_start) is None)
check("second start after a freeze is allowed", code(m.count_start) is None)
check("third one is left out", code(m.count_start) == m.FINAL)
check("the one after that is allowed again", code(m.count_start) is None)
m.finished()
check("a good start clears the count", not os.path.exists(m.UNFINISHED))
open(m.UNFINISHED, "w").close()
check("a damaged count does no harm", code(m.count_start) is None)

late = m.STATE + "/late"
threading.Timer(.5, lambda: open(late, "w").close()).start()
check("waits for a late partition", code(m.wait_for, late, 5) is None)
check("a partition that never comes ends it", code(m.wait_for, late + "x", .3) == m.FINAL)

def run(talk, answer, steady):
    m.ANSWER_TIME, m.STEADY_TIME = answer, steady
    ours, theirs = socket.socketpair(socket.AF_UNIX, socket.SOCK_SEQPACKET)
    rfs, keep = socket.socketpair()
    host, keep2 = socket.socketpair()
    said = []
    t = m.Translator(ours.fileno(), rfs.fileno(), host.fileno())
    threading.Thread(target=talk, args=(theirs,), daemon=True).start()
    t1 = time.monotonic()
    out = t.run(lambda: said.append(time.monotonic() - t1))
    return out, said, time.monotonic() - t1

def up_then_gone(after):
    def talk(s):
        s.send(struct.pack("<HBBBBBB", 8, 1, 0, 1, 1, 3, 0))
        time.sleep(after)
        s.close()
    return talk

out, said, took = run(lambda s: time.sleep(9), .5, .5)
check("a silent modem ends it, to be started again", out == 1 and not said and took < 2)
out, said, took = run(up_then_gone(1.2), .5, .5)
check("a good start is reported once", out == 1 and len(said) == 1 and .4 < said[0] < .9)
out, said, took = run(up_then_gone(.2), 3, 3)
check("a modem that goes away early is noticed", out == 1 and not said and took < 1)
print("%d failed" % bad, flush=True)
os._exit(bool(bad))
