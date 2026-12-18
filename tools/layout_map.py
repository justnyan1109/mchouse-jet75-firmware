#!/usr/bin/env python3
"""Validate the physical keyboard layout map against cfgd and the firmware keymap.

The canonical coordinate layout lives in cfgd/profiles/jet75ii.layout.json:
  keys: 80 entries {label, i, x, y, w, h} on a 16u x 6u grid, top-to-bottom rows.
  i is the firmware scan index (0..79), not the HID keymap slot directly:
  ADC1 keys (even i) match the stock keymap index, ADC2 keys (odd i) sit one rank
  later in scan order and map to keymap index (i - 2) mod 80 (`scan_to_key()` in
  firmware/src/keys.c).

The tool checks:
  - 80 unique scan indices 0..79, unique labels, positive sizes, no overlaps and
    all keys inside the declared units grid;
  - the compact cfgd profile layout (`ui.layout` rows with gaps/widths) matches the
    coordinate map key-for-key;
  - every label matches the default layer-0 HID action in firmware/src/keys_map.inc
    through the firmware `scan_to_key()` permutation.

Usage:
  python tools/layout_map.py
  python tools/layout_map.py --layout path/to/keyboard-layout.json
  python tools/layout_map.py --apply-profile      # sync ui.layout from --layout
"""
import argparse
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, ".."))
DEFAULT_LAYOUT = os.path.join(ROOT, "cfgd", "profiles", "jet75ii.layout.json")
DEFAULT_PROFILE = os.path.join(ROOT, "cfgd", "profiles", "jet75ii.json")
DEFAULT_KEYS_MAP = os.path.join(ROOT, "firmware", "src", "keys_map.inc")
EPS = 1e-6

HID_USAGE_TO_LABEL = {
    0x04: "A", 0x05: "B", 0x06: "C", 0x07: "D", 0x08: "E", 0x09: "F",
    0x0A: "G", 0x0B: "H", 0x0C: "I", 0x0D: "J", 0x0E: "K", 0x0F: "L",
    0x10: "M", 0x11: "N", 0x12: "O", 0x13: "P", 0x14: "Q", 0x15: "R",
    0x16: "S", 0x17: "T", 0x18: "U", 0x19: "V", 0x1A: "W", 0x1B: "X",
    0x1C: "Y", 0x1D: "Z",
    0x1E: "1", 0x1F: "2", 0x20: "3", 0x21: "4", 0x22: "5", 0x23: "6",
    0x24: "7", 0x25: "8", 0x26: "9", 0x27: "0",
    0x28: "Enter", 0x29: "Esc", 0x2A: "Backspace", 0x2B: "Tab", 0x2C: "Space",
    0x2D: "-", 0x2E: "=", 0x2F: "[", 0x30: "]", 0x31: "\\", 0x33: ";",
    0x34: "'", 0x35: "`", 0x36: ",", 0x37: ".", 0x38: "/", 0x39: "Caps",
    0x3A: "F1", 0x3B: "F2", 0x3C: "F3", 0x3D: "F4", 0x3E: "F5", 0x3F: "F6",
    0x40: "F7", 0x41: "F8", 0x42: "F9", 0x43: "F10", 0x44: "F11", 0x45: "F12",
    0x4A: "Home", 0x4B: "PgUp", 0x4C: "Del", 0x4E: "PgDn",
    0x4F: "\u2192", 0x50: "\u2190", 0x51: "\u2193", 0x52: "\u2191",
}
MOD_BIT_TO_LABEL = {
    0x01: "LCtrl", 0x02: "LShift", 0x04: "LAlt", 0x08: "Win",
    0x10: "RCtrl", 0x20: "RShift", 0x40: "RAlt", 0x80: "RWin",
}


def load_json(path):
    with open(path, encoding="utf-8-sig") as f:
        return json.load(f)


def coords_from_any(path):
    """Accept the canonical coordinate layout, a cfgd profile, or compact rows."""
    d = load_json(path)
    if isinstance(d, dict) and isinstance(d.get("keys"), list):
        units = d.get("units") or {}
        width = float(units.get("width", 16))
        height = float(units.get("height", 6))
        keys = []
        for k in d["keys"]:
            keys.append({
                "label": k.get("label"),
                "i": int(k["i"]),
                "x": float(k["x"]),
                "y": float(k["y"]),
                "w": float(k.get("w", 1)),
                "h": float(k.get("h", 1)),
            })
        return keys, width, height
    if isinstance(d, dict) and isinstance(d.get("ui"), dict) and isinstance(d["ui"].get("layout"), list):
        rows = d["ui"]["layout"]
    elif isinstance(d, list):
        rows = d
    else:
        raise ValueError("unsupported layout JSON (expected {keys:[...]} or ui.layout rows)")
    keys = compact_rows_to_coords(rows)
    return keys, 16.0, float(max((k["y"] + k["h"] for k in keys), default=6))


def compact_rows_to_coords(rows):
    keys = []
    for y, row in enumerate(rows):
        x = 0.0
        for item in row:
            if "gap" in item:
                x += float(item["gap"])
                continue
            if "label" not in item or "i" not in item:
                continue
            w = float(item.get("w", 1))
            h = float(item.get("h", 1))
            keys.append({
                "label": item["label"],
                "i": int(item["i"]),
                "x": round(x, 6),
                "y": float(y),
                "w": w,
                "h": h,
            })
            x += w
    return keys


def coords_to_compact_rows(keys, width, height):
    rows = []
    for y in range(int(round(height))):
        row_keys = sorted((k for k in keys if abs(k["y"] - y) < EPS), key=lambda k: k["x"])
        row = []
        cursor = 0.0
        for k in row_keys:
            if k["x"] - cursor > EPS:
                gap = round(k["x"] - cursor, 6)
                row.append({"gap": int(gap) if abs(gap - round(gap)) < EPS else gap})
            w = round(k["w"], 6)
            item = {"label": k["label"], "i": k["i"],
                    "w": int(w) if abs(w - round(w)) < EPS else w}
            row.append(item)
            cursor = k["x"] + k["w"]
        if width - cursor > EPS:
            gap = round(width - cursor, 6)
            row.append({"gap": int(gap) if abs(gap - round(gap)) < EPS else gap})
        rows.append(row)
    return rows


def validate_coords(keys, width, height):
    errors = []
    if len(keys) != 80:
        errors.append("expected 80 keys, got %d" % len(keys))
    seen_i = {}
    seen_label = {}
    for k in keys:
        label = k.get("label")
        if not isinstance(label, str) or not label:
            errors.append("key with empty/non-string label: %r" % (k,))
            continue
        if not (0 <= k["i"] <= 79):
            errors.append("key %r has scan index %d outside 0..79" % (label, k["i"]))
        if k["i"] in seen_i:
            errors.append("duplicate scan index %d: %r and %r" % (k["i"], seen_i[k["i"]], label))
        seen_i[k["i"]] = label
        if label in seen_label:
            errors.append("duplicate label %r (scan %d and %d)" % (label, seen_label[label], k["i"]))
        seen_label[label] = k["i"]
        if k["w"] <= 0 or k["h"] <= 0:
            errors.append("key %r has non-positive size %.3fx%.3f" % (label, k["w"], k["h"]))
        if k["x"] < -EPS or k["y"] < -EPS:
            errors.append("key %r has negative position (%.3f, %.3f)" % (label, k["x"], k["y"]))
        if k["x"] + k["w"] > width + EPS or k["y"] + k["h"] > height + EPS:
            errors.append("key %r extends outside %.1fx%.1f grid" % (label, width, height))
    missing = sorted(set(range(80)) - set(seen_i))
    if missing:
        errors.append("missing scan indices: %s" % missing)
    for a in range(len(keys)):
        for b in range(a + 1, len(keys)):
            ka, kb = keys[a], keys[b]
            ox = min(ka["x"] + ka["w"], kb["x"] + kb["w"]) - max(ka["x"], kb["x"])
            oy = min(ka["y"] + ka["h"], kb["y"] + kb["h"]) - max(ka["y"], kb["y"])
            if ox > EPS and oy > EPS:
                errors.append("keys %r and %r overlap by %.3fx%.3f" % (ka["label"], kb["label"], ox, oy))
    return errors


def compare_key_lists(a, b, a_name, b_name):
    errors = []
    ma = {k["i"]: k for k in a}
    mb = {k["i"]: k for k in b}
    for i in sorted(set(ma) | set(mb)):
        if i not in ma:
            errors.append("%s missing scan index %d (%s)" % (a_name, i, mb[i]["label"]))
            continue
        if i not in mb:
            errors.append("%s missing scan index %d (%s)" % (b_name, i, ma[i]["label"]))
            continue
        ka, kb = ma[i], mb[i]
        if ka["label"] != kb["label"]:
            errors.append("scan %d label: %s=%r, %s=%r" % (i, a_name, ka["label"], b_name, kb["label"]))
        for field in ("x", "y", "w", "h"):
            if abs(ka[field] - kb[field]) > EPS:
                errors.append("scan %d (%s) %s: %s=%.4f, %s=%.4f"
                              % (i, ka["label"], field, a_name, ka[field], b_name, kb[field]))
    return errors


def default_keymap_layer0(path):
    text = open(path, encoding="utf-8", errors="replace").read()
    triples = [tuple(int(v, 16) for v in m.split(","))
               for m in re.findall(r"\{((?:0x[0-9A-Fa-f]+,){2}0x[0-9A-Fa-f]+)\}", text)]
    if len(triples) < 80:
        raise ValueError("could not parse 80 layer-0 entries from %s" % path)
    return triples[:80]  # layer 0 of default_keymap[4][80][3]


def decode_action_label(action):
    ty, a, b = action
    if ty == 0x10:
        if a == 0:
            return HID_USAGE_TO_LABEL.get(b)
        if b == 0 and a in MOD_BIT_TO_LABEL:
            return MOD_BIT_TO_LABEL[a]
        mods = MOD_BIT_TO_LABEL.get(a, "mod%02x" % a)
        usage = HID_USAGE_TO_LABEL.get(b, "%02x" % b)
        return mods + "+" + usage
    if ty == 0xF0 and a == 0xFF:
        return "Fn"
    return "%02x:%02x:%02x" % action


def scan_to_key(k):
    # Must match firmware/src/keys.c: ADC1 (even scan) matches stock key order;
    # ADC2 (odd scan) values sit one rank later -> keymap index (k - 2) mod 80.
    return (k + 78) % 80 if (k & 1) else k


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--layout", default=DEFAULT_LAYOUT,
                    help="coordinate layout JSON (default: cfgd/profiles/jet75ii.layout.json)")
    ap.add_argument("--profile", default=DEFAULT_PROFILE,
                    help="cfgd profile JSON (default: cfgd/profiles/jet75ii.json)")
    ap.add_argument("--keys-map", default=DEFAULT_KEYS_MAP,
                    help="firmware default keymap include (default: firmware/src/keys_map.inc)")
    ap.add_argument("--skip-profile", action="store_true", help="do not compare with cfgd profile ui.layout")
    ap.add_argument("--skip-keymap", action="store_true", help="do not compare labels with firmware keys_map.inc")
    ap.add_argument("--apply-profile", action="store_true",
                    help="write ui.layout in --profile from --layout (only after layout validation passes)")
    args = ap.parse_args()

    errors = []
    try:
        keys, width, height = coords_from_any(args.layout)
    except Exception as e:
        print("ERROR: cannot load layout %s: %s" % (args.layout, e))
        return 2
    geo_errors = validate_coords(keys, width, height)
    errors.extend(geo_errors)
    print("layout: %s - %d keys on %.1fx%.1fu grid" % (args.layout, len(keys), width, height))

    if not args.skip_profile:
        try:
            prof = load_json(args.profile)
            profile_keys = compact_rows_to_coords(prof["ui"]["layout"])
        except Exception as e:
            errors.append("cannot load profile layout from %s: %s" % (args.profile, e))
            prof = None
            profile_keys = []
        if prof is not None:
            if args.apply_profile and not geo_errors:
                rows = coords_to_compact_rows(keys, width, height)
                prof["ui"]["layout"] = rows
                prof["ui"]["layout_width"] = int(round(width))
                with open(args.profile, "w", encoding="utf-8", newline="\n") as f:
                    json.dump(prof, f, ensure_ascii=False, indent=2)
                    f.write("\n")
                profile_keys = compact_rows_to_coords(rows)
                print("profile: updated ui.layout in %s" % args.profile)
            diff = compare_key_lists(keys, profile_keys, "layout", "profile")
            if diff:
                errors.extend(diff)
            else:
                print("profile: %s matches layout (%d keys)" % (args.profile, len(profile_keys)))

    if not args.skip_keymap:
        try:
            km = default_keymap_layer0(args.keys_map)
        except Exception as e:
            errors.append(str(e))
            km = None
        if km is not None:
            mismatches = []
            for k in sorted(keys, key=lambda x: x["i"]):
                expected = decode_action_label(km[scan_to_key(k["i"])])
                if expected != k["label"]:
                    mismatches.append((k["i"], k["label"], scan_to_key(k["i"]), expected))
            if mismatches:
                for i, lbl, j, exp in mismatches:
                    errors.append("scan %d label %r != firmware default action %r (keymap index %d)" % (i, lbl, exp, j))
            else:
                print("keymap: all 80 labels match default layer 0 via scan_to_key()")

    if errors:
        print("\nFAILED (%d problem%s):" % (len(errors), "" if len(errors) == 1 else "s"))
        for e in errors:
            print("  - " + e)
        return 1
    print("OK: layout map is consistent (80 keys, geometry valid, cfgd/profile/firmware match)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
