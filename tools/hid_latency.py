#!/usr/bin/env python3
"""Measure host-observed HID report latency for the current USB polling mode.

The tool opens the vendor config interface (0xFF00:0001) and the gamepad HID collection
(0x0001:0x0005) of 0x41E4:0x211C. The gamepad collection shares EP4 (same bInterval as the
keyboard EP3) and is readable by hidapi on Windows without OS keyboard/mouse exclusivity.
It injects a gamepad X pulse via INJECT_GAMEPAD (0x6A), timestamps the report delivered
back by the host for press/release, and reports stats (min/avg/p50/p95, milliseconds) plus
the current GET_USB_POLL mode.

Notes:
  * latency includes vendor command delivery (EP1 OUT polled at 1 ms), firmware processing
    and the EP4 polling interval; the 1 ms config-channel floor remains part of the path;
  * use custom_hid.py/cfgd API to change polling mode (0=8 kHz .. 5=250 Hz) and wait for
    re-enumeration before measuring.

Usage:
  python tools/hid_latency.py --samples 40
  python tools/hid_latency.py --samples 40 --json
"""
import argparse
import json
import os
import statistics
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import hid  # noqa: E402
import custom_hid  # noqa: E402

VID = 0x41E4
PID = 0x211C
CMD_INJECT_GAMEPAD = 0x6A
CMD_GET_USB_POLL = 0x68
GAMEPAD_USAGE = 0x05


def find_path(usage_page, usage=None):
    for d in hid.enumerate():
        if d.get("vendor_id") != VID or d.get("product_id") != PID:
            continue
        if d.get("usage_page") != usage_page:
            continue
        if usage is not None and d.get("usage") != usage:
            continue
        return d["path"]
    return None


def open_dev(usage_page, usage=None):
    path = find_path(usage_page, usage)
    if not path:
        raise SystemExit("HID interface usage_page=0x%04X usage=%r not found (device disconnected?)"
                         % (usage_page, usage))
    dev = hid.device()
    dev.open_path(path)
    return dev


def gamepad_x(report):
    """Return X axis (signed byte) from a report-id-6 gamepad report, or None."""
    if not report:
        return None
    data = bytes(report)
    if len(data) >= 5 and data[0] == 6:
        x = data[1]
    elif len(data) >= 4:
        x = data[0]
    else:
        return None
    return x - 256 if x >= 128 else x


def drain(dev, max_reads=50):
    # hidapi on Windows may block indefinitely with timeout=0 on some collections: use 1 ms.
    for _ in range(max_reads):
        r = dev.read(64, 1)
        if not r:
            break


def read_until_x(dev, nonzero, deadline):
    while time.perf_counter() < deadline:
        left_ms = max(1, int((deadline - time.perf_counter()) * 1000))
        r = dev.read(64, min(10, left_ms))
        if not r:
            continue
        x = gamepad_x(r)
        if x is not None and ((x != 0) == nonzero):
            return bytes(r), time.perf_counter()
    return None, time.perf_counter()


def send_inject(vendor, pressed):
    # 0x6A INJECT_GAMEPAD: req[1..4]=X,Y,Z,Rz int8 -> report id 6 on EP4
    payload = bytes([40, 0, 0, 0]) if pressed else bytes([0, 0, 0, 0])
    req = [CMD_INJECT_GAMEPAD] + list(payload) + [0] * (64 - 1 - len(payload))
    vendor.write([0x00] + req[:64])


def read_poll_info():
    r = custom_hid.xfer(CMD_GET_USB_POLL, b"", 0.8)
    if not isinstance(r, bytes) or r[1] != 0:
        return None
    return {
        "mode": r[2],
        "hs_interval": r[3],
        "fs_interval": r[4],
        "hz": r[5] | (r[6] << 8),
    }


def stats(values):
    if not values:
        return {}
    s = sorted(values)
    p95 = s[min(len(s) - 1, int(round(0.95 * (len(s) - 1))))]
    return {
        "min": round(min(s), 3),
        "avg": round(statistics.mean(s), 3),
        "p50": round(statistics.median(s), 3),
        "p95": round(p95, 3),
        "max": round(max(s), 3),
    }


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--samples", type=int, default=30, help="press/release pairs (default 30)")
    ap.add_argument("--timeout", type=float, default=0.2, help="per-report timeout seconds")
    ap.add_argument("--json", action="store_true", help="print JSON only")
    args = ap.parse_args()

    if args.samples < 1:
        raise SystemExit('--samples must be >= 1')
    poll = read_poll_info()
    vendor = None
    pad = None
    try:
        vendor = open_dev(0xFF00, 0x01)
        pad = open_dev(0x01, GAMEPAD_USAGE)
        drain(pad)
        press_ms = []
        release_ms = []
        t0 = time.perf_counter()
        for i in range(args.samples):
            t_send = time.perf_counter()
            send_inject(vendor, True)
            rep, t_got = read_until_x(pad, True, t_send + args.timeout)
            if rep is None:
                raise SystemExit("timeout waiting for gamepad press report on sample %d" % i)
            press_ms.append((t_got - t_send) * 1000.0)
            time.sleep(0.003)
            t_rel = time.perf_counter()
            send_inject(vendor, False)
            rep, t_got = read_until_x(pad, False, t_rel + args.timeout)
            if rep is None:
                raise SystemExit("timeout waiting for gamepad release report on sample %d" % i)
            release_ms.append((t_got - t_rel) * 1000.0)
            time.sleep(0.004)
        elapsed = time.perf_counter() - t0
    finally:
        try:
            if vendor is not None: vendor.close()
        except Exception: pass
        try:
            if pad is not None: pad.close()
        except Exception: pass

    result = {
        "poll": poll,
        "samples": len(press_ms),
        "seconds": round(elapsed, 3),
        "press_ms": stats(press_ms),
        "release_ms": stats(release_ms),
    }
    if args.json:
        print(json.dumps(result, ensure_ascii=False, indent=2))
    else:
        if poll:
            print("poll mode %d: %d Hz (HS bInterval=%d, FS bInterval=%d)"
                  % (poll["mode"], poll["hz"], poll["hs_interval"], poll["fs_interval"]))
        else:
            print("poll mode: unavailable (GET_USB_POLL failed)")
        print("samples: %d in %.2fs" % (len(press_ms), elapsed))
        print("press latency ms:   min %.3f avg %.3f p50 %.3f p95 %.3f max %.3f"
              % (result["press_ms"]["min"], result["press_ms"]["avg"], result["press_ms"]["p50"],
                 result["press_ms"]["p95"], result["press_ms"]["max"]))
        print("release latency ms: min %.3f avg %.3f p50 %.3f p95 %.3f max %.3f"
              % (result["release_ms"]["min"], result["release_ms"]["avg"], result["release_ms"]["p50"],
                 result["release_ms"]["p95"], result["release_ms"]["max"]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
