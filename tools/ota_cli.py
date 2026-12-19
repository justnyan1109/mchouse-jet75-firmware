#!/usr/bin/env python3
"""Safe self-OTA over HID for the Jet75-II custom firmware.

Uploads a compact .j75ota package (J75O v1 produced by firmware/tools/mkimage.py
alongside build/jet75_fw.bin) using vendor commands 0x65/0x66/0x67:
  - the firmware stages the raw code in free flash pages, checking every page;
  - OTA_FINISH recomputes CRC32 from staging flash; on mismatch/bad size nothing
    in the app region is touched and the old firmware keeps running;
  - after validation it sets the trial boot flag, acknowledges, and a RAM-resident
    apply routine erases/programs/verifies each app page, clears the flag and resets.
If apply fails the device stays in the native Upgrader (0x41E4:0x211B); recover with
`python tools/glw_flash.py flash --image firmware/build/jet75_fw.bin --allow-any-image --no-backup --yes`.

Usage:
  python tools/ota_cli.py firmware/build/jet75_fw.ota
  python tools/ota_cli.py firmware/build/jet75_fw.ota --verify
  python tools/ota_cli.py firmware/build/jet75_fw.ota --check
"""
import argparse
import os
import struct
import sys
import time
import zlib

import hid

VID = 0x41E4
PID_CUSTOM = 0x211C
PID_UPGRADER = 0x211B
USAGE_PAGE = 0xFF00

CMD_GET_INFO = 0x01
CMD_READ_FLASH = 0x10
CMD_OTA_BEGIN = 0x65
CMD_OTA_DATA = 0x66
CMD_OTA_FINISH = 0x67
OTA_STAGE_MAX = 56320


def log(msg):
    print(msg, flush=True)


def load_package(path):
    data = open(path, "rb").read()
    if len(data) < 16 or data[:4] != b"J75O":
        raise SystemExit("%s: not a J75O .ota package (build with make -C firmware to create jet75_fw.ota)" % path)
    magic, ver, hdr_size, raw_len, crc = struct.unpack_from("<4sHHII", data, 0)
    if ver != 1 or hdr_size != 16:
        raise SystemExit("%s: unsupported J75O version/header (%d/%d)" % (path, ver, hdr_size))
    raw = data[16:]
    if raw_len == 0 or raw_len > OTA_STAGE_MAX:
        raise SystemExit("%s: raw_len=%d out of range (1..%d)" % (path, raw_len, OTA_STAGE_MAX))
    if len(raw) != raw_len:
        raise SystemExit("%s: package length mismatch (header raw_len=%d, payload=%d)" % (path, raw_len, len(raw)))
    got = zlib.crc32(raw) & 0xFFFFFFFF
    if got != crc:
        raise SystemExit("%s: CRC32 mismatch (header 0x%08X, data 0x%08X)" % (path, crc, got))
    return raw, crc


def enum_pid(pid):
    return [d for d in hid.enumerate()
            if d.get("vendor_id") == VID and d.get("product_id") == pid]


def wait_any(timeout):
    """Wait until a custom or Upgrader device appears (returns pid or None)."""
    t0 = time.time()
    while time.time() - t0 < timeout:
        c = enum_pid(PID_CUSTOM)
        if c and any(d.get("usage_page") == USAGE_PAGE for d in c):
            return PID_CUSTOM
        if enum_pid(PID_UPGRADER):
            return PID_UPGRADER
        time.sleep(0.05)
    return None


class CustomDev:
    def __init__(self, timeout=1.0):
        self.timeout = timeout
        self.dev = None
        self.open()

    def open(self):
        devs = [d for d in enum_pid(PID_CUSTOM) if d.get("usage_page") == USAGE_PAGE]
        if not devs:
            raise RuntimeError("custom device 0x41E4:0x211C not found")
        self.dev = hid.device()
        self.dev.open_path(devs[0]["path"])

    def close(self):
        if self.dev is not None:
            try:
                self.dev.close()
            except Exception:
                pass
            self.dev = None

    def reopen(self):
        self.close()
        time.sleep(0.05)
        self.open()

    def xfer(self, cmd, payload=b"", timeout=None):
        if self.dev is None:
            self.open()
        req = [cmd] + list(payload) + [0] * (64 - 1 - len(payload))
        self.dev.write([0x00] + req[:64])
        t0 = time.time()
        deadline = timeout if timeout is not None else self.timeout
        while time.time() - t0 < deadline:
            r = self.dev.read(64, 50)
            if r and bytes(r)[0] == (cmd | 0x80):
                return bytes(r)
        raise TimeoutError("no reply to command 0x%02X" % cmd)


def get_info(dev, timeout=0.5):
    r = dev.xfer(CMD_GET_INFO, b"", timeout=timeout)
    if r[1] != 0:
        return None
    return r[2:].split(b"\0", 1)[0].decode("latin1", "replace")


def cmd_check(raw, crc):
    chunks = (len(raw) + 55) // 56
    log("J75O package OK: raw=%d bytes, crc32=0x%08X, chunks(56B)=%d, pages=%d"
        % (len(raw), crc, chunks, (len(raw) + 255) // 256))


def upload(dev, raw, crc, progress=True):
    size = len(raw)
    r = dev.xfer(CMD_OTA_BEGIN, struct.pack("<II", size, crc), timeout=1.0)
    if r[1] != 0:
        raise RuntimeError("OTA_BEGIN rejected with status %d" % r[1])
    max_size = struct.unpack_from("<I", r, 2)[0]
    max_chunk = r[6] if r[6] else 56
    if size > max_size:
        raise RuntimeError("image %d bytes exceeds device OTA stage max %d" % (size, max_size))
    chunk_size = min(56, max_chunk)
    log("OTA_BEGIN ok: size=%d, crc32=0x%08X, device max=%d, chunk=%d"
        % (size, crc, max_size, chunk_size))

    received = 0
    chunks = 0
    retries = 0
    t0 = time.time()
    next_report = 0.1
    while received < size:
        n = min(chunk_size, size - received)
        payload = struct.pack("<IB", received, n) + raw[received:received + n]
        resp = None
        for attempt in range(5):
            try:
                r = dev.xfer(CMD_OTA_DATA, payload, timeout=0.8)
                st = r[1]
                dev_recv = struct.unpack_from("<I", r, 2)[0]
                if st == 0 and dev_recv == received + n:
                    resp = (st, dev_recv)
                    break
                if dev_recv == received + n:
                    # chunk was accepted even though the status byte was not 0 (e.g. lost ack)
                    resp = (0, dev_recv)
                    break
                if st == 3:
                    raise RuntimeError("OTA_DATA flash/verify error at offset %d" % received)
                if dev_recv != received:
                    raise RuntimeError("OTA_DATA offset desync: host %d, device %d (status %d)"
                                       % (received, dev_recv, st))
                raise RuntimeError("OTA_DATA rejected status %d at offset %d" % (st, received))
            except (OSError, TimeoutError, RuntimeError) as e:
                if isinstance(e, RuntimeError) and ("flash" in str(e) or "desync" in str(e)):
                    raise
                if attempt == 4:
                    raise RuntimeError("OTA_DATA failed at offset %d: %s" % (received, e))
                retries += 1
                time.sleep(0.03)
                try:
                    dev.reopen()
                except Exception:
                    pass
        received += n
        chunks += 1
        frac = received / size
        if progress and frac >= next_report:
            el = time.time() - t0
            log("  upload %5.1f%% (%d/%d bytes) %.1fs" % (frac * 100.0, received, size, el))
            next_report = min(0.99, next_report + 0.2)
    log("upload done: %d chunks, %d retries, %.2fs; OTA_FINISH validation + apply..."
        % (chunks, retries, time.time() - t0))

    try:
        r = dev.xfer(CMD_OTA_FINISH, b"", timeout=1.5)
    except (OSError, TimeoutError):
        r = None  # device may reboot immediately; handled by wait_reboot
    if r is not None and r[1] != 0:
        raise RuntimeError("OTA_FINISH rejected with status %d (old firmware still running)" % r[1])
    if r is not None:
        pages = struct.unpack_from("<I", r, 2)[0]
        log("OTA_FINISH accepted: applying %d pages and rebooting" % pages)
    else:
        log("OTA_FINISH sent: waiting for reboot")


def wait_reboot(timeout=20.0):
    """Wait until custom firmware answers GET_INFO with bf=0; fail if Upgrader appears."""
    t0 = time.time()
    up_since = None
    last_info = None
    while time.time() - t0 < timeout:
        devs = [d for d in enum_pid(PID_CUSTOM) if d.get("usage_page") == USAGE_PAGE]
        if devs:
            d = None
            try:
                d = CustomDev(timeout=0.6)
                info = get_info(d, timeout=0.6)
                if info and info.startswith("jet75-fw"):
                    last_info = info
                    if " bf=0" in info:
                        return "custom", info, time.time() - t0
            except Exception:
                pass
            finally:
                if d is not None:
                    d.close()
        if enum_pid(PID_UPGRADER):
            if up_since is None:
                up_since = time.time()
            elif time.time() - up_since > 1.0:
                return "upgrader", None, time.time() - t0
        else:
            up_since = None
        time.sleep(0.15)
    return None, last_info, time.time() - t0


def verify_flash(dev, raw):
    addr = 0x08005000
    got = bytearray()
    t0 = time.time()
    while len(got) < len(raw):
        n = min(48, len(raw) - len(got))
        payload = struct.pack("<IB", addr + len(got), n)
        r = dev.xfer(CMD_READ_FLASH, payload, timeout=0.8)
        if len(r) < 2 + n:
            raise RuntimeError("short READ_FLASH reply at 0x%08X: %d < %d bytes" %
                               (addr + len(got), len(r), 2 + n))
        if r[1] != 0:
            raise RuntimeError("READ_FLASH status %d at 0x%08X" % (r[1], addr + len(got)))
        got += r[2:2 + n]
    if bytes(got) != raw:
        for i in range(len(raw)):
            if got[i] != raw[i]:
                raise RuntimeError("flash verify mismatch at offset %d (0x%08X): got 0x%02X expected 0x%02X"
                                   % (i, addr + i, got[i], raw[i]))
    log("verify ok: %d bytes at 0x08005000 match package in %.1fs" % (len(raw), time.time() - t0))


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("image", help="path to .ota package (e.g. firmware/build/jet75_fw.ota)")
    ap.add_argument("--check", action="store_true", help="only validate the package file, no device I/O")
    ap.add_argument("--verify", action="store_true", help="after reboot read back app flash and compare with package")
    ap.add_argument("--timeout", type=float, default=20.0, help="reboot wait timeout in seconds (default 20)")
    args = ap.parse_args()

    raw, crc = load_package(args.image)
    cmd_check(raw, crc)
    if args.check:
        return 0

    dev = CustomDev(timeout=1.0)
    try:
        info = get_info(dev)
        log("device: %s" % info)
        upload(dev, raw, crc)
    except Exception as e:
        log("OTA failed: %s" % e)
        return 1
    finally:
        dev.close()

    kind, info, dt = wait_reboot(args.timeout)
    if kind == "custom":
        log("rebooted into custom firmware in %.1fs: %s" % (dt, info))
        if args.verify:
            try:
                d2 = CustomDev(timeout=1.0)
                try:
                    verify_flash(d2, raw)
                finally:
                    d2.close()
            except Exception as e:
                log("verify failed: %s" % e)
                return 1
        return 0
    if kind == "upgrader":
        log("OTA apply failed: device is in native Upgrader 0x41E4:0x211B after %.1fs." % dt)
        log("Recover with: python tools/glw_flash.py flash --image firmware/build/jet75_fw.bin --allow-any-image --no-backup --yes")
        return 2
    log("OTA timeout after %.1fs waiting for custom firmware (last info: %r)" % (dt, info))
    return 1


if __name__ == "__main__":
    sys.exit(main())
