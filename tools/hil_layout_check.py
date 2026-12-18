#!/usr/bin/env python3
"""Guided HIL check of the physical-key -> sensor scan-index mapping.

Reads the canonical physical layout from cfgd/profiles/jet75ii.layout.json (fallback:
cfgd/profiles/jet75ii.json ui.layout; each item's `i` is the sensor scan index expected
for that labelled key), then prompts for keys in order and watches GET_KEYDEPTH (0x23).
If the ADC DMA stream ever rotates by one word (the old "asd -> guo" / layout-shift bug),
the observed scan index differs from the layout index and the check fails with the exact
key and offset.  Static consistency with the cfgd profile and firmware default keymap is
checked offline by `python tools/layout_map.py`.

Usage:
  python tools/hil_layout_check.py                 # QWERTY rows + digits
  python tools/hil_layout_check.py --keys QASD     # custom key list (layout labels)
  python tools/hil_layout_check.py --timing 20     # timeout per key, seconds
"""
import argparse
import json
import os
import sys
import time

import hid

VID, PID = 0x41E4, 0x211C
VENDOR_USAGE_PAGE = 0xFF00
CMD_GET_KEYDEPTH = 0x23

DEFAULT_KEYS = list("QWERTYUIOPASDFGHJKLZXCVBNM1234567890")


def load_layout():
    here = os.path.dirname(os.path.abspath(__file__))
    coord_path = os.path.join(here, "..", "cfgd", "profiles", "jet75ii.layout.json")
    mapping = {}
    if os.path.isfile(coord_path):
        data = json.load(open(coord_path, encoding="utf-8"))
        for item in data.get("keys", []):
            mapping.setdefault(item["label"], item["i"])
        return mapping
    path = os.path.join(here, "..", "cfgd", "profiles", "jet75ii.json")
    prof = json.load(open(path, encoding="utf-8"))
    for row in prof["ui"]["layout"]:
        for item in row:
            if "label" in item:
                mapping.setdefault(item["label"], item["i"])
    return mapping


def open_device():
    for d in hid.enumerate():
        if d["vendor_id"] == VID and d["product_id"] == PID and d.get("usage_page") == VENDOR_USAGE_PAGE:
            dev = hid.device()
            dev.open_path(d["path"])
            return dev
    raise SystemExit("keyboard 0x41E4:0x211C (vendor HID) not found")


def depth_request(dev, first, count):
    req = [CMD_GET_KEYDEPTH, first, count] + [0] * (64 - 3)
    dev.write([0x00] + req)
    t0 = time.time()
    while time.time() - t0 < 0.25:
        r = dev.read(64, 20)
        if r and r[0] == (CMD_GET_KEYDEPTH | 0x80):
            return [r[2 + 2 * i] | (r[3 + 2 * i] << 8) for i in range(count)]
    raise RuntimeError("no GET_KEYDEPTH reply")


def read_depths(dev):
    vals = []
    for first in (0, 20, 40, 60):
        vals.extend(depth_request(dev, first, 20))
    return vals


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--keys", default="".join(DEFAULT_KEYS),
                    help="layout labels to check in order (default: QWERTY rows + digits)")
    ap.add_argument("--threshold", type=int, default=300, help="depth threshold (default 300)")
    ap.add_argument("--timeout", type=float, default=15.0, help="seconds to wait per key (default 15)")
    args = ap.parse_args()

    layout = load_layout()
    labels = []
    for ch in args.keys:
        cand = [ch, ch.upper(), ch.lower()]
        lab = next((c for c in cand if c in layout), None)
        if lab is None:
            raise SystemExit("unknown layout label: %r" % ch)
        labels.append(lab)

    dev = open_device()
    failures = []
    print("Guided layout check: %d keys. Press each prompted key fully and release it." % len(labels))
    try:
        for label in labels:
            expected = layout[label]
            print("Press key: %-4s (expect scan %2d) ... " % (label, expected), end="", flush=True)
            t0 = time.time()
            seen = []
            while time.time() - t0 < args.timeout:
                depths = read_depths(dev)
                hot = [i for i, v in enumerate(depths) if v >= args.threshold]
                if hot:
                    seen = hot
                    break
                time.sleep(0.01)
            if not seen:
                print("TIMEOUT")
                failures.append((label, expected, "timeout"))
                continue
            # wait for release so the next key starts clean
            t1 = time.time()
            while time.time() - t1 < 3.0:
                depths = read_depths(dev)
                if not any(v >= args.threshold // 2 for v in depths):
                    break
                time.sleep(0.01)
            ok = seen == [expected]
            if ok:
                print("ok (scan %d)" % expected)
            else:
                off = ", ".join("%+d" % (s - expected) for s in seen)
                print("FAIL: observed scan %s (offset %s)" % (seen, off))
                failures.append((label, expected, seen))
    finally:
        try:
            dev.close()
        except Exception:
            pass

    if failures:
        print("\nFAILED %d/%d keys:" % (len(failures), len(labels)))
        for f in failures:
            print("  %-4s expected %s observed %s" % (f[0], f[1], f[2]))
        return 1
    print("\nOK: all %d keys hit their layout scan indices (no ADC/DMA stream shift)." % len(labels))
    return 0


if __name__ == "__main__":
    sys.exit(main())
