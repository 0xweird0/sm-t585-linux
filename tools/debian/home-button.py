#!/usr/bin/python3
# Copyright (C) 2026 0xweird0
# https://github.com/0xweird0/sm-t585-linux
import os
import select
import time
from evdev import AbsInfo, InputDevice, UInput, ecodes as e, list_devices

HOME_KEYS = {e.KEY_HOMEPAGE, e.KEY_HOME}
HOLD_S = 0.28
STICKY_S = 2.0
SCROLL_PX = 32
LOG = "/tmp/home-button.log"


def log(msg):
    ts = time.strftime("%H:%M:%S")
    try:
        with open(LOG, "a") as f:
            f.write(f"{ts} {msg}\n")
    except OSError:
        pass


def find_dev(substr):
    for path in list_devices():
        dev = InputDevice(path)
        if substr.lower() in (dev.name or "").lower():
            return dev
    raise SystemExit("input device not found: " + substr)


def main():
    keys = find_dev("gpio keys")
    ts = find_dev("stmfts")
    ax = ts.absinfo(e.ABS_X)
    ay = ts.absinfo(e.ABS_Y)
    log(f"gpio={keys.path} ts={ts.path} abs=({ax.min}-{ax.max},{ay.min}-{ay.max})")

    kbd = UInput({e.EV_KEY: [e.KEY_LEFTMETA]}, name="home-button-key")
    rels = [e.REL_X, e.REL_Y, e.REL_WHEEL, e.REL_HWHEEL]
    if hasattr(e, "REL_WHEEL_HI_RES"):
        rels.append(e.REL_WHEEL_HI_RES)
    if hasattr(e, "REL_HWHEEL_HI_RES"):
        rels.append(e.REL_HWHEEL_HI_RES)
    ptr = UInput(
        {
            e.EV_KEY: [e.BTN_LEFT, e.BTN_RIGHT, e.BTN_MIDDLE],
            e.EV_REL: rels,
            e.EV_ABS: [
                (e.ABS_X, AbsInfo(value=0, min=ax.min, max=ax.max, fuzz=0, flat=0, resolution=12)),
                (e.ABS_Y, AbsInfo(value=0, min=ay.min, max=ay.max, fuzz=0, flat=0, resolution=12)),
            ],
        },
        name="home-button-ptr",
        input_props=[e.INPUT_PROP_POINTER],
    )

    home_down = False
    home_t = 0.0
    armed_until = 0.0
    used_mod = False
    grabbed = False
    x = ax.min
    y = ay.min

    slot = 0
    slots = {}
    last_mid = None
    acc_y = 0.0
    acc_x = 0.0

    def grab_ts(on):
        nonlocal grabbed
        if on and not grabbed:
            try:
                ts.grab()
                grabbed = True
                log("grab ok")
            except OSError as err:
                log(f"grab fail {err}")
        elif (not on) and grabbed:
            try:
                ts.ungrab()
            except OSError:
                pass
            grabbed = False
            log("ungrab")

    def right_click():
        ptr.write(e.EV_ABS, e.ABS_X, x)
        ptr.write(e.EV_ABS, e.ABS_Y, y)
        ptr.syn()
        ptr.write(e.EV_KEY, e.BTN_RIGHT, 1)
        ptr.syn()
        time.sleep(0.03)
        ptr.write(e.EV_KEY, e.BTN_RIGHT, 0)
        ptr.syn()
        log(f"right-click at {x},{y}")

    def super_key():
        kbd.write(e.EV_KEY, e.KEY_LEFTMETA, 1)
        kbd.syn()
        kbd.write(e.EV_KEY, e.KEY_LEFTMETA, 0)
        kbd.syn()
        log("overview")

    def wheel(dy, dx):
        if dy:
            ptr.write(e.EV_REL, e.REL_WHEEL, dy)
            if hasattr(e, "REL_WHEEL_HI_RES"):
                ptr.write(e.EV_REL, e.REL_WHEEL_HI_RES, dy * 120)
        if dx:
            ptr.write(e.EV_REL, e.REL_HWHEEL, dx)
            if hasattr(e, "REL_HWHEEL_HI_RES"):
                ptr.write(e.EV_REL, e.REL_HWHEEL_HI_RES, dx * 120)
        if dy or dx:
            ptr.syn()

    def midpoint():
        pts = [xy for xy in slots.values() if xy[0] is not None and xy[1] is not None]
        if len(pts) < 2:
            return None
        return (sum(p[0] for p in pts) / len(pts), sum(p[1] for p in pts) / len(pts))

    def armed(now):
        if home_down and (now - home_t) >= HOLD_S:
            return True
        return now < armed_until

    try:
        while True:
            r, _, _ = select.select([keys.fd, ts.fd], [], [], 0.15)
            now = time.monotonic()
            if home_down and not used_mod and (now - home_t) >= HOLD_S:
                if armed_until < now:
                    armed_until = now + STICKY_S
                    grab_ts(True)
                    log("armed sticky")

            if keys.fd in r:
                for ev in keys.read():
                    if ev.type != e.EV_KEY or ev.code not in HOME_KEYS:
                        continue
                    log(f"home code={ev.code} value={ev.value}")
                    if ev.value in (1, 2):
                        if not home_down:
                            home_down = True
                            used_mod = False
                            home_t = now
                            grab_ts(True)
                            log("home down")
                    elif ev.value == 0:
                        was_down = home_down
                        held = now - home_t
                        home_down = False
                        grab_ts(False)
                        log(f"home up held={held:.3f} used={used_mod}")
                        if was_down and (not used_mod) and held < HOLD_S:
                            super_key()
                        elif was_down and not used_mod and held >= HOLD_S:
                            armed_until = now + STICKY_S
                            log("sticky after hold")

            if ts.fd in r:
                for ev in ts.read():
                    if ev.type == e.EV_KEY and ev.code in (e.KEY_BACK, e.KEY_MENU):
                        name = "back" if ev.code == e.KEY_BACK else "recents"
                        log(f"{name} value={ev.value}")
                        if ev.code == e.KEY_MENU and ev.value == 1:
                            super_key()
                        continue
                    if ev.type == e.EV_ABS:
                        if ev.code == e.ABS_MT_SLOT:
                            slot = ev.value
                            slots.setdefault(slot, [None, None])
                        elif ev.code == e.ABS_MT_TRACKING_ID:
                            if ev.value < 0:
                                slots.pop(slot, None)
                                last_mid = None
                                acc_x = acc_y = 0.0
                            else:
                                slots.setdefault(slot, [None, None])
                        elif ev.code == e.ABS_MT_POSITION_X:
                            slots.setdefault(slot, [None, None])
                            slots[slot][0] = ev.value
                            x = ev.value
                        elif ev.code == e.ABS_MT_POSITION_Y:
                            slots.setdefault(slot, [None, None])
                            slots[slot][1] = ev.value
                            y = ev.value
                        elif ev.code == e.ABS_X:
                            x = ev.value
                        elif ev.code == e.ABS_Y:
                            y = ev.value

                    n_fingers = len(slots)
                    if n_fingers >= 2 and not grabbed:
                        mid = midpoint()
                        if mid and last_mid:
                            ddx = mid[0] - last_mid[0]
                            ddy = mid[1] - last_mid[1]
                            acc_x += ddx
                            acc_y += ddy
                            wy = 0
                            wx = 0
                            while acc_y >= SCROLL_PX:
                                acc_y -= SCROLL_PX
                                wy -= 1
                            while acc_y <= -SCROLL_PX:
                                acc_y += SCROLL_PX
                                wy += 1
                            while acc_x >= SCROLL_PX:
                                acc_x -= SCROLL_PX
                                wx += 1
                            while acc_x <= -SCROLL_PX:
                                acc_x += SCROLL_PX
                                wx -= 1
                            if wy or wx:
                                wheel(wy, wx)
                        if mid:
                            last_mid = mid
                    elif n_fingers < 2:
                        last_mid = None
                        acc_x = acc_y = 0.0

                    is_tap = (
                        ev.type == e.EV_KEY and ev.code == e.BTN_TOUCH and ev.value == 1
                    ) or (
                        ev.type == e.EV_ABS
                        and ev.code == e.ABS_MT_TRACKING_ID
                        and ev.value >= 0
                    )
                    if is_tap and armed(now) and n_fingers <= 1:
                        used_mod = True
                        armed_until = 0.0
                        right_click()
    finally:
        grab_ts(False)
        kbd.close()
        ptr.close()


if __name__ == "__main__":
    try:
        os.remove(LOG)
    except OSError:
        pass
    log("start")
    main()
