#!/usr/bin/env python3
"""Get/set/play keyboard macros over the Jet75-II custom vendor HID protocol.

Usage:
  python tools/macro_cli.py caps
  python tools/macro_cli.py info [slot]
  python tools/macro_cli.py get SLOT [--raw]
  python tools/macro_cli.py set SLOT NAME STEPS.json
  python tools/macro_cli.py play SLOT
  python tools/macro_cli.py stop

STEPS.json is a JSON list, e.g. for Ctrl+C:
  [
    {"op":"key","down":true,"usage":6,"mods":1},
    {"op":"key","down":false,"usage":6,"mods":1}
  ]
Step kinds:
  {"op":"key","down":true|false,"usage":HID_usage_0_127,"mods":0..255}
  {"op":"delay","ms":1..65535}
  {"op":"consumer","down":true|false,"usage":16bit}   e.g. 0xE9 volume up
  {"op":"system","down":true|false,"usage":16bit}
  {"op":"mouse","buttons":0..31?,"dx":-128..127?,"dy":-128..127?,"wheel":-128..127?}
Keymap binding: action [0x60, slot, mode] where mode 0=hold loop, 1=toggle, 2=once.
Requires: pip install hid
"""
import json, os, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import custom_hid

SLOTS = 8
MAX_STEPS = 32
NAME_LEN = 16
DEF_SIZE = 276

OP_END, OP_KEY, OP_DELAY, OP_CONSUMER, OP_SYSTEM, OP_MOUSE = 0, 1, 2, 3, 4, 5


def _s8(v):
    v &= 0xFF
    return v - 256 if v >= 128 else v


def _xfer_ok(cmd, payload=b'', timeout=1.0):
    r = custom_hid.xfer(cmd, payload, timeout)
    if not isinstance(r, bytes):
        raise SystemExit('HID error: %r' % (r,))
    if r[1] != 0:
        raise SystemExit('device status %d for cmd 0x%02x' % (r[1], cmd))
    return r


def caps():
    r = _xfer_ok(0x5B)
    return {'slots': r[2], 'max_steps': r[3], 'def_size': r[4] | (r[5] << 8), 'name_len': r[6]}


def get_raw(slot):
    out = bytearray()
    off = 0
    while off < DEF_SIZE:
        n = min(59, DEF_SIZE - off)
        r = _xfer_ok(0x56, bytes([slot, off & 0xFF, (off >> 8) & 0xFF, n]))
        out += r[2:2 + n]
        off += n
    return bytes(out)


def decode_steps(raw):
    count = raw[0]
    steps = []
    for i in range(min(count, MAX_STEPS)):
        b = raw[20 + 8 * i: 28 + 8 * i]
        op, flags, a, bb = b[0], b[1], b[2], b[3]
        x, y, wheel, _aux = b[4], b[5], b[6], b[7]
        if op == OP_KEY:
            steps.append({'op': 'key', 'down': bool(flags & 1), 'usage': a, 'mods': bb})
        elif op == OP_DELAY:
            steps.append({'op': 'delay', 'ms': a | (bb << 8)})
        elif op == OP_CONSUMER:
            steps.append({'op': 'consumer', 'down': bool(flags & 1), 'usage': a | (bb << 8)})
        elif op == OP_SYSTEM:
            steps.append({'op': 'system', 'down': bool(flags & 1), 'usage': a | (bb << 8)})
        elif op == OP_MOUSE:
            step = {'op': 'mouse'}
            if flags & 1:
                step['buttons'] = a & 0x1F
            if flags & 2:
                step['dx'] = _s8(x)
                step['dy'] = _s8(y)
            if flags & 4:
                step['wheel'] = _s8(wheel)
            steps.append(step)
        else:
            steps.append({'op': 'end'})
    return steps


def encode_step(s):
    op_name = s.get('op', 'end')
    if op_name == 'key':
        flags = 1 if s.get('down', True) else 0
        a = int(s.get('usage', 0)) & 0xFF
        b = int(s.get('mods', 0)) & 0xFF
        return bytes([OP_KEY, flags, a, b, 0, 0, 0, 0])
    if op_name == 'delay':
        ms = max(0, min(65535, int(s.get('ms', 0))))
        return bytes([OP_DELAY, 0, ms & 0xFF, (ms >> 8) & 0xFF, 0, 0, 0, 0])
    if op_name in ('consumer', 'system'):
        op = OP_CONSUMER if op_name == 'consumer' else OP_SYSTEM
        flags = 1 if s.get('down', True) else 0
        u = int(s.get('usage', 0)) & 0xFFFF
        return bytes([op, flags, u & 0xFF, (u >> 8) & 0xFF, 0, 0, 0, 0])
    if op_name == 'mouse':
        flags = 0
        buttons = 0
        dx = dy = wheel = 0
        if 'buttons' in s:
            flags |= 1
            buttons = int(s['buttons']) & 0x1F
        if 'dx' in s or 'dy' in s:
            flags |= 2
            dx = max(-128, min(127, int(s.get('dx', 0)))) & 0xFF
            dy = max(-128, min(127, int(s.get('dy', 0)))) & 0xFF
        if 'wheel' in s:
            flags |= 4
            wheel = max(-128, min(127, int(s['wheel']))) & 0xFF
        return bytes([OP_MOUSE, flags, buttons, 0, dx, dy, wheel, 0])
    raise SystemExit('unknown step op: %r' % op_name)


def encode_slot(name, steps):
    if len(steps) > MAX_STEPS:
        raise SystemExit('too many steps (max %d)' % MAX_STEPS)
    nb = name.encode('utf-8')
    if len(nb) > NAME_LEN:
        raise SystemExit('name too long: %d bytes (max %d bytes UTF-8)' % (len(nb), NAME_LEN))
    raw = bytearray(DEF_SIZE)
    raw[0] = len(steps)
    raw[4:4 + len(nb)] = nb
    for i, s in enumerate(steps):
        raw[20 + 8 * i: 28 + 8 * i] = encode_step(s)
    return bytes(raw)


def set_raw(slot, raw):
    assert len(raw) == DEF_SIZE
    off = 0
    while off < DEF_SIZE:
        n = min(59, DEF_SIZE - off)
        _xfer_ok(0x57, bytes([slot, off & 0xFF, (off >> 8) & 0xFF, n]) + raw[off:off + n])
        off += n
    _xfer_ok(0x58)


def info(slot=None):
    out = []
    for s in ([slot] if slot is not None else range(SLOTS)):
        raw = get_raw(s)
        name = raw[4:20].split(b'\0')[0].decode('utf-8', 'replace')
        out.append({'slot': s, 'count': raw[0], 'name': name, 'steps': decode_steps(raw)})
    return out


def main():
    ap = __import__('argparse').ArgumentParser(description='Jet75-II keyboard macro CLI')
    sub = ap.add_subparsers(dest='cmd', required=True)
    sub.add_parser('caps')
    p = sub.add_parser('info'); p.add_argument('slot', nargs='?', type=int)
    p = sub.add_parser('get'); p.add_argument('slot', type=int); p.add_argument('--raw', action='store_true')
    p = sub.add_parser('set'); p.add_argument('slot', type=int); p.add_argument('name'); p.add_argument('steps_json')
    p = sub.add_parser('play'); p.add_argument('slot', type=int)
    sub.add_parser('stop')
    a = ap.parse_args()
    if a.cmd == 'caps':
        print(json.dumps(caps()))
    elif a.cmd == 'info':
        for d in info(a.slot):
            print('slot %d: %r (%d steps)' % (d['slot'], d['name'], d['count']))
            if d['steps']:
                print(' ', json.dumps(d['steps'], ensure_ascii=False))
    elif a.cmd == 'get':
        raw = get_raw(a.slot)
        print(raw.hex() if a.raw else json.dumps({'slot': a.slot,
              'name': raw[4:20].split(b'\0')[0].decode('utf-8', 'replace'),
              'steps': decode_steps(raw)}, ensure_ascii=False, indent=1))
    elif a.cmd == 'set':
        with open(a.steps_json, encoding='utf-8') as fh:
            steps = json.load(fh)
        if isinstance(steps, dict):
            if 'steps' in steps:
                a.name = steps.get('name', a.name)
                steps = steps['steps']
        raw = encode_slot(a.name, steps)
        set_raw(a.slot, raw)
        print('slot %d saved (%d steps, name %r)' % (a.slot, len(steps), a.name))
    elif a.cmd == 'play':
        _xfer_ok(0x59, bytes([a.slot]))
        print('slot %d play-once triggered' % a.slot)
    elif a.cmd == 'stop':
        _xfer_ok(0x5A)
        print('all macros stopped')
    return 0


if __name__ == '__main__':
    sys.exit(main())
