#!/usr/bin/env python3
"""Automated HID smoke test for the Jet75-II custom firmware (no key presses needed).

Checks the healthy baseline after flashing: firmware identity/version, trial flag cleared,
PING echo, flash READ, sensor scan progress/error counters, LED I2C error counter, lighting
state/flags, keymap read, profile slot validity, macro capabilities and per-key colour read.

Usage:
  python tools/hil_smoke.py
  python tools/hil_smoke.py --expect-version "jet75-fw 0.3"
"""
import argparse
import os
import re
import struct
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import custom_hid  # noqa: E402


def xf(cmd, payload=b"", timeout=0.8, expect_status=0):
    r = custom_hid.xfer(cmd, payload, timeout)
    if not isinstance(r, bytes):
        raise RuntimeError("xfer 0x%02X failed: %r" % (cmd, r))
    if r[0] != (cmd | 0x80):
        raise RuntimeError("bad reply cmd 0x%02X for request 0x%02X" % (r[0], cmd))
    if expect_status is not None and r[1] != expect_status:
        raise RuntimeError("command 0x%02X status %d (expected %d)" % (cmd, r[1], expect_status))
    return r


def u32(b, off):
    return struct.unpack_from("<I", b, off)[0]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--expect-version", default="jet75-fw 0.3", help="expected GET_INFO prefix")
    args = ap.parse_args()

    results = []

    def check(name, fn):
        try:
            detail = fn()
            results.append((True, name, detail or "ok"))
            print("PASS  %-28s %s" % (name, detail or ""))
        except Exception as e:
            results.append((False, name, str(e)))
            print("FAIL  %-28s %s" % (name, e))

    # 1) GET_INFO: command 0x01, ASCII "jet75-fw <ver> <date> <time> bf=<0|1>"
    def c_info():
        last = None
        for _ in range(12):
            r = xf(0x01)
            text = r[2:].split(b"\0", 1)[0].decode("latin1", "replace")
            last = text
            m = re.search(r"\bbf=(\d)", text)
            if m and m.group(1) == "0":
                if not text.startswith(args.expect_version):
                    raise RuntimeError("%r does not start with %r" % (text, args.expect_version))
                return text
            time.sleep(0.25)
        raise RuntimeError("bf=0 not reached; last info: %r" % (last,))

    check("GET_INFO + version + bf=0", c_info)

    # 2) PING 0x02: request bytes 2..57 echoed at reply bytes 2..
    def c_ping():
        data = bytes(range(0x10, 0x20))
        r = xf(0x02, b"\x00" + data)
        if r[2:2 + len(data)] != data:
            raise RuntimeError("echo mismatch: %s" % r[2:2 + len(data)].hex())
        return "echo ok"

    check("PING", c_ping)

    # 3) READ_FLASH 0x10: read 16 bytes at app base 0x08005000
    def c_read():
        r = xf(0x10, bytes([0x00, 0x50, 0x00, 0x08, 16]))
        if len(r) < 18:
            raise RuntimeError("short reply")
        return r[2:6].hex() + "..."

    check("READ_FLASH app base", c_read)

    # 4) Sensor scan progress + zero conversion timeouts (GET_SENSOR_DBG 0x22)
    def c_sensor():
        a = xf(0x22)
        va = struct.unpack_from("<12I", a, 2)
        time.sleep(0.3)
        b = xf(0x22)
        vb = struct.unpack_from("<12I", b, 2)
        delta = (vb[0] - va[0]) & 0xFFFFFFFF
        if delta < 20:
            raise RuntimeError("scan counter stalled (delta=%d)" % delta)
        if vb[1] != 0:
            raise RuntimeError("sensor_errors=%d" % vb[1])
        return "scans +%d in 0.3s, errors=0" % delta

    check("Hall scan + errors", c_sensor)

    # 5) GET_KEYSTATE 0x38: [2] calibrated, [3] settings loaded
    def c_keystate():
        r = xf(0x38)
        if r[2] != 1:
            raise RuntimeError("not calibrated (flag=%d)" % r[2])
        if r[3] != 1:
            raise RuntimeError("settings not loaded (flag=%d)" % r[3])
        return "calibrated=1 settings_loaded=1"

    check("key engine state", c_keystate)

    # 6) GET_LEDSTATS 0x3B: frames u32, I2C errors u32
    def c_leds():
        r = xf(0x3B)
        frames = u32(r, 2)
        errs = u32(r, 6)
        if errs != 0:
            raise RuntimeError("I2C errors=%d (frames=%d)" % (errs, frames))
        return "frames=%d errors=0" % frames

    check("LED transport stats", c_leds)

    # 7) GET_LIGHTING 0x40: [2] effect [3] brightness [4] speed [11] count [12] flags
    def c_lighting():
        r = xf(0x40)
        eff, bright, speed, count, flags = r[2], r[3], r[4], r[11], r[12]
        if count < 9:
            raise RuntimeError("effects_count=%d (<9)" % count)
        if not (0 <= eff < count) or bright > 100 or speed > 100 or flags > 7:
            raise RuntimeError("bad state: effect=%d bright=%d speed=%d count=%d flags=%d" %
                               (eff, bright, speed, count, flags))
        # flags=8 must be rejected with status 4 without changing the active flags
        xf(0x49, bytes([8]), expect_status=4)
        if xf(0x40)[12] != flags:
            raise RuntimeError("rejected flags write changed state")
        return "effect=%d bright=%d speed=%d count=%d flags=%d (guard ok)" % (eff, bright, speed, count, flags)

    check("GET_LIGHTING", c_lighting)

    # 8) GET_LIGHT_PERKEY 0x42: 4 colours
    def c_perkey():
        r = xf(0x42, bytes([0, 4]))
        if len(r) < 14:
            raise RuntimeError("short reply")
        return r[2:5].hex() + " ..."

    check("GET_LIGHT_PERKEY", c_perkey)

    # 9) GET_KEYMAP 0x32 layer 0 first key
    def c_keymap():
        r = xf(0x32, bytes([0, 0, 4]))
        if len(r) < 14:
            raise RuntimeError("short reply")
        acts = [list(r[2 + 3 * i:5 + 3 * i]) for i in range(4)]
        return "layer0[0..3]=%s" % acts

    check("GET_KEYMAP layer 0", c_keymap)

    # 10) Profiles 0x5C: one active slot (r[2]) which must be valid (r[3]); other slots
    # may be valid too (8 independent profile slots are a normal feature).
    def c_profiles():
        r0 = xf(0x5C, bytes([0]))
        active = r0[2]
        if active > 7:
            raise RuntimeError("bad active slot %d" % active)
        valid_slots = []
        for slot in range(8):
            r = xf(0x5C, bytes([slot]))
            if r[2] != active:
                raise RuntimeError("active marker mismatch: slot %d reports %d (expected %d)" % (slot, r[2], active))
            if r[3]:
                valid_slots.append(slot)
        if active not in valid_slots or xf(0x5C, bytes([active]))[3] != 1:
            raise RuntimeError("active slot %d is not valid (valid=%s)" % (active, valid_slots))
        return "active slot=%d valid=%s" % (active, valid_slots)

    check("profiles metadata", c_profiles)

    # 11) Macro capabilities 0x5B: 8 slots, 32 steps, 276-byte def, 16-byte name
    def c_macros():
        r = xf(0x5B)
        slots, steps = r[2], r[3]
        def_size = r[4] | (r[5] << 8)
        name_len = r[6]
        if (slots, steps, def_size, name_len) != (8, 32, 276, 16):
            raise RuntimeError("caps=%s" % ((slots, steps, def_size, name_len),))
        return "8 slots x 32 steps"

    check("MACRO_CAPS", c_macros)

    # 12) Virtual axes 0x51: 4 x 10-byte configs, all fields in valid ranges
    def c_axes():
        r = xf(0x51)
        if len(r) < 42:
            raise RuntimeError("short reply")
        enabled = 0
        for i in range(4):
            c = r[2 + 10 * i:12 + 10 * i]
            e, src, tgt, crv, inv, mx = c[0], c[1], c[2], c[3], c[4], c[5]
            dz = c[6] | (c[7] << 8)
            rng = c[8] | (c[9] << 8)
            if e > 1 or (src >= 80 and src != 255) or tgt > 6 or crv > 3 or inv > 1:
                raise RuntimeError("bad axis %d fields: %s" % (i, list(c)))
            if not (1 <= mx <= 127 and dz <= 1600 and 1 <= rng <= 1600):
                raise RuntimeError("bad axis %d range: dz=%d rng=%d mx=%d" % (i, dz, rng, mx))
            if e and rng <= dz:
                raise RuntimeError("enabled axis %d invalid range (dz=%d rng=%d)" % (i, dz, rng))
            enabled += e
        return "4 axes valid (%d enabled)" % enabled

    check("GET_AXES", c_axes)

    # 13) OTA 0x65..0x67: bad begin size rejected, capabilities sane, incomplete session rejected
    def c_ota():
        xf(0x65, struct.pack("<II", 0, 0), expect_status=4)
        r = xf(0x65, struct.pack("<II", 256, 0))
        max_size = r[2] | (r[3] << 8) | (r[4] << 16) | (r[5] << 24)
        chunk = r[6]
        if max_size != 56320 or chunk != 56:
            raise RuntimeError("caps max=%d chunk=%d" % (max_size, chunk))
        xf(0x67, b"", expect_status=4)  # incomplete staged image -> status 4, old fw running
        return "max=%d chunk=%d, bad/incomplete sessions rejected" % (max_size, chunk)

    check("OTA protocol guards", c_ota)

    # 14) USB polling mode 0x68: active mode index + HS/FS bInterval + nominal HS rate
    def c_usb_poll():
        r = xf(0x68)
        mode, hs, fs = r[2], r[3], r[4]
        hz = r[5] | (r[6] << 8)
        hz_tab = [8000, 4000, 2000, 1000, 500, 250]
        hs_tab = [1, 2, 3, 4, 5, 6]
        fs_tab = [1, 1, 1, 1, 2, 4]
        if mode >= 6:
            raise RuntimeError("bad mode %d" % mode)
        if (hs, fs, hz) != (hs_tab[mode], fs_tab[mode], hz_tab[mode]):
            raise RuntimeError("mode %d mismatch hs=%d fs=%d hz=%d" % (mode, hs, fs, hz))
        return "mode=%d %d Hz HS bInterval=%d FS bInterval=%d" % (mode, hz, hs, fs)

    check("GET_USB_POLL", c_usb_poll)

    failed = [x for x in results if not x[0]]
    print("\n%d/%d checks passed" % (len(results) - len(failed), len(results)))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
