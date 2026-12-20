#!/usr/bin/env python3
"""Client for the Jet75-II custom firmware (stage 1 PoC): VID 0x41E4 PID 0x211C, usage page 0xFF00,
64-byte reports (no report id). Protocol: request [cmd, args...] -> reply [cmd|0x80, status, payload]."""
import hid, sys, time, argparse

VID, PID = 0x41E4, 0x211C

def find_dev():
    for d in hid.enumerate():
        if d['vendor_id'] == VID and d['product_id'] == PID and d.get('usage_page') == 0xFF00:
            return d
    return None

def xfer(cmd, payload=b'', timeout=1.0):
    info = find_dev()
    if not info:
        raise SystemExit('custom device 0x41E4:0x211C not found')
    if len(payload) > 63:
        return 'payload too long (max 63 bytes)'
    dev = hid.device(); dev.open_path(info['path'])
    try:
        req = [cmd] + list(payload) + [0] * (64 - 1 - len(payload))
        n = dev.write([0x00] + req)
        if n is None or n <= 0:
            return 'HID write failed'
        t0 = time.time()
        while time.time() - t0 < timeout:
            r = dev.read(64, 50)
            if r and bytes(r)[0] == (cmd | 0x80):
                return bytes(r)
        return None
    except OSError as e:
        return ('OSError: %s' % e)
    finally:
        try: dev.close()
        except Exception: pass

def main():
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest='cmd', required=True)
    sub.add_parser('info')
    p = sub.add_parser('ping'); p.add_argument('hex', nargs='?', default='00112233445566778899aabbccddeeff')
    p = sub.add_parser('read'); p.add_argument('addr'); p.add_argument('len', nargs='?', type=int, default=16)
    p = sub.add_parser('sensor'); p.add_argument('first', nargs='?', type=int, default=0); p.add_argument('count', nargs='?', type=int, default=16); p.add_argument('--raw', action='store_true')
    p = sub.add_parser('depth'); p.add_argument('first', nargs='?', type=int, default=0); p.add_argument('count', nargs='?', type=int, default=16)
    p = sub.add_parser('base'); p.add_argument('first', nargs='?', type=int, default=0); p.add_argument('count', nargs='?', type=int, default=16)
    sub.add_parser('dbg')
    sub.add_parser('enter-boot')
    sub.add_parser('reboot')
    a = ap.parse_args()
    if a.cmd == 'info':
        r = xfer(0x01)
        print('raw:', r[:64].hex(' ') if isinstance(r, bytes) else r)
        if isinstance(r, bytes): print('text:', r[2:].split(b'\0')[0].decode('ascii', 'replace'))
    elif a.cmd == 'ping':
        # protocol: request byte 1 is reserved, payload starts at byte 2 and is echoed at reply bytes 2..
        r = xfer(0x02, b'\x00' + bytes.fromhex(a.hex))
        print('raw:', r[:64].hex(' ') if isinstance(r, bytes) else r)
    elif a.cmd == 'read':
        addr = int(a.addr, 0); ln = a.len
        out = b''
        while ln > 0:
            n = min(48, ln)
            r = xfer(0x10, bytes([addr & 0xff, (addr >> 8) & 0xff, (addr >> 16) & 0xff, (addr >> 24) & 0xff, n]))
            if not isinstance(r, bytes):
                print('ERR', r); return 1
            print('%08x: %s (status %d)' % (addr, r[2:2 + n].hex(' '), r[1]))
            if r[1] != 0:
                print('ERR status %d' % r[1])
                return 1
            addr += n; ln -= n
    elif a.cmd == 'sensor':
        first = a.first; count = a.count; vals = []
        op = 0x21 if a.raw else 0x20
        while count > 0:
            n = min(24, count)
            r = xfer(op, bytes([first & 0xff, n]))
            if not isinstance(r, bytes) or r[1] != 0:
                print('ERR', r); return 1
            for i in range(n):
                vals.append(r[2 + 2 * i] | (r[3 + 2 * i] << 8))
            first += n; count -= n
        for i in range(0, len(vals), 10):
            print(' '.join('%3d:%-4d' % (a.first + j, vals[j]) for j in range(i, min(i + 10, len(vals)))))
    elif a.cmd in ('depth', 'base'):
        first = a.first; count = a.count; vals = []
        op = 0x23 if a.cmd == 'depth' else 0x24
        while count > 0:
            n = min(24, count)
            r = xfer(op, bytes([first & 0xff, n]))
            if not isinstance(r, bytes) or r[1] != 0:
                print('ERR', r); return 1
            for i in range(n):
                vals.append(r[2 + 2 * i] | (r[3 + 2 * i] << 8))
            first += n; count -= n
        for i in range(0, len(vals), 10):
            print(' '.join('%3d:%-4d' % (a.first + j, vals[j]) for j in range(i, min(i + 10, len(vals)))))
    elif a.cmd == 'dbg':
        r = xfer(0x22)
        if isinstance(r, bytes) and r[1] == 0:
            names = ['scans', 'errors', 'dma_cfgr', 'dma_cntr', 'dma_intfr', 'adc1_statr', 'adc1_ctlr2',
                     'adc1_rdata', 'adc2_ctlr2', 'adc1_rsqr1', 'tim4_cnt', 'adc2_statr|tim4_ctlr1']
            for i, nm in enumerate(names):
                v = r[2 + 4 * i] | (r[3 + 4 * i] << 8) | (r[4 + 4 * i] << 16) | (r[5 + 4 * i] << 24)
                print('%-22s 0x%08x' % (nm, v))
        else:
            print('ERR', r)
    elif a.cmd == 'enter-boot':
        r = xfer(0xFE, timeout=0.3)
        print('enter-boot reply:', r[:8].hex(' ') if isinstance(r, bytes) else r)
        time.sleep(2.0)
        for d in hid.enumerate():
            if d['vendor_id'] == 0x41E4:
                print('now: %04x:%04x %r usage=%04x:%04x' % (d['vendor_id'], d['product_id'], d.get('product_string'), d['usage_page'], d['usage']))
    elif a.cmd == 'reboot':
        r = xfer(0xFD, timeout=0.3)
        print('reboot reply:', r[:8].hex(' ') if isinstance(r, bytes) else r)

if __name__ == '__main__':
    sys.exit(main() or 0)
