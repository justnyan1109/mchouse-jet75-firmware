#!/usr/bin/env python3
"""Minimal GLW vendor HID client (normal app mode, MI_1, 64-byte report id 0).

Framing (verified, per open-he-mchose docs + own tests):
 req : [0x55, cmd, xor=0, checksum, size, off_lo, off_hi, 0, data...] padded to 64
 checksum = sum(req[4 : 4+size+4+? ]) -> docs: sum of bytes 4..(size+7) & 0xff  (with zero padding)
 reply: [0xAA, cmd, xor, csum, size, off_lo, off_hi, 0, data...]
"""
import hid, time

VID, PID_NORM, PID_BOOT = 0x41E4, 0x211A, 0x211B

def enum(pid):
    return [d for d in hid.enumerate() if d['vendor_id'] == VID and d['product_id'] == pid]

def find_norm_mi1():
    for d in enum(PID_NORM):
        if d.get('interface_number') == 1 and d['usage_page'] == 1 and d['usage'] == 0:
            return d
    return None

class GlwDev:
    def __init__(self):
        info = find_norm_mi1()
        if not info:
            raise RuntimeError('normal MI_1 not found')
        self.dev = hid.device(); self.dev.open_path(info['path'])
        time.sleep(0.05)
        self._drain()

    def close(self):
        try: self.dev.close()
        except Exception: pass

    def reopen(self, timeout=12.0):
        """Close and wait for the normal device to (re)appear, e.g. after a report-rate reboot."""
        try: self.dev.close()
        except Exception: pass
        t0 = time.time()
        time.sleep(0.25)
        while time.time() - t0 < timeout:
            info = find_norm_mi1()
            if info:
                try:
                    dev = hid.device(); dev.open_path(info['path'])
                    self.dev = dev
                    time.sleep(0.25)
                    self._drain()
                    return True
                except Exception:
                    pass
            time.sleep(0.1)
        raise RuntimeError('normal device did not come back within %.1fs' % timeout)

    def _drain(self):
        while self.dev.read(64, 2):
            pass

    def _read_reply(self, cmd, timeout=0.6):
        t0 = time.time()
        while time.time() - t0 < timeout:
            r = self.dev.read(64, 20)
            if not r:
                continue
            rb = bytes(r)
            if len(rb) >= 8 and rb[0] == 0xAA and rb[1] == cmd:
                return rb
        return None

    def cmd_raw(self, cmd, off, size, data=None, timeout=0.6, retries=3):
        for attempt in range(retries):
            self._drain()
            q = [0x55, cmd, 0, 0, size & 0xff, off & 0xff, (off >> 8) & 0xff, 0]
            payload = list(data[:size]) if data else []
            q += payload
            q += [0] * (64 - len(q))
            q[3] = sum(q[4:8 + len(payload)]) & 0xff
            n = self.dev.write([0x00] + q)
            rb = self._read_reply(cmd, timeout)
            if rb is not None:
                return rb
        raise RuntimeError('no reply for cmd %#x off %#x size %#x' % (cmd, off, size))

    def cmd_write(self, cmd, off, data, timeout=1.0, retries=3):
        size = len(data)
        for attempt in range(retries):
            self._drain()
            q = [0x55, cmd, 0, 0, size & 0xff, off & 0xff, (off >> 8) & 0xff, 0] + list(data)
            q += [0] * (64 - len(q))
            # checksum: sum of bytes 4 .. (size+7) inclusive per docs -> indices 4..7+size
            q[3] = sum(q[4:8 + size]) & 0xff
            self.dev.write([0x00] + q)
            rb = self._read_reply(cmd, timeout)
            if rb is not None:
                return rb
        raise RuntimeError('no reply for write cmd %#x off %#x size %#x' % (cmd, off, size))

    def read(self, cmd, off, size):
        out = bytearray()
        cur = 0
        while cur < size:
            n = min(56, size - cur)
            rb = self.cmd_raw(cmd, off + cur, n)
            if rb is None or len(rb) < 8:
                raise RuntimeError('short reply header cmd %#x off %#x' % (cmd, off + cur))
            got = rb[4]
            if got != n:
                raise RuntimeError('short read cmd %#x off %#x: got %d of %d bytes' % (cmd, off + cur, got, n))
            if len(rb) < 8 + got:
                raise RuntimeError('truncated reply cmd %#x off %#x' % (cmd, off + cur))
            out += rb[8:8 + got]
            cur += got
        return bytes(out)

    def get_func_config(self, profile):
        return self.read(0x05, 64 * profile, 64)

    def set_func_config(self, profile, data64):
        assert len(data64) == 64
        # two overlapping 56-byte writes at offset 0 and offset 8 (within the profile's 64-byte slot)
        rb1 = self.cmd_write(0x06, 64 * profile + 0, data64[0:56])
        time.sleep(0.03)
        rb2 = self.cmd_write(0x06, 64 * profile + 8, data64[8:64])
        time.sleep(0.03)
        return rb1, rb2

if __name__ == '__main__':
    d = GlwDev()
    try:
        info = d.read(0x03, 0, 56)
        print('info:', info[:32].hex(' '), repr(info[:32]))
        base = d.read(0x04, 0, 56)
        print('base:', base.hex(' '))
        for p in range(4):
            c = d.get_func_config(p)
            print('cfg%d:' % p, c.hex(' '))
    finally:
        d.close()
