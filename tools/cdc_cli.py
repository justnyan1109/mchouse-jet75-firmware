#!/usr/bin/env python3
"""Host tool + reusable link library for the Jet75-II custom firmware CDC ACM channel.

The supplemental USB CDC virtual COM port (VID 0x41E4 / PID 0x211C, interface 3+4) carries a
compact binary frame protocol independent of the HID config interface:

    A5 5A | type u8 | len u16 LE | payload[len] | crc16 LE (CCITT-FALSE over type+len+payload)

Host requests (bit7 = 0) get a response with type | 0x80 whose payload starts with a status byte
(0 = OK, 1 = bad args, 2 = unknown command). Unsolicited depth telemetry uses type 0xB0.

Commands:
  info                         device info string (version, key count, build)
  status                       debug counters/flags (calibration, settings, stream, live, frames)
  ping [TEXT] [--count N] [--size N]   echo test with round-trip timing
  depth|raw|base [--first N --count N]  one-shot array snapshot (80 values by default)
  stream [--hz 250] [--seconds 2] [--csv PATH]  high-rate depth telemetry (CSV optional)
  light [--mode rainbow|wave|breathe|solid] [--fps 60] [--seconds 5] [--color R,G,B]
        host-side RGB animation sent at full bulk speed (PC-offloaded lighting)
  bench [--count 100] [--size 64]       ping benchmark

Requires: pip install pyserial
"""
import argparse
import csv
import json
import math
import struct
import sys
import time

import serial
import serial.tools.list_ports

CDC_VID = 0x41E4
CDC_PID = 0x211C
MAGIC = b'\xA5\x5A'
MAX_PAYLOAD = 240

# request types (host -> device); responses use type | 0x80 with a status byte first
REQ_PING = 0x01
REQ_INFO = 0x02
REQ_STATUS = 0x03
REQ_DEPTH = 0x10
REQ_RAW = 0x11
REQ_BASE = 0x12
REQ_STREAM_DEPTH = 0x13
REQ_HOST_FRAME = 0x14
FRAME_DEPTH_TELEMETRY = 0xB0

ST_OK = 0
ST_BAD_ARGS = 1
ST_UNKNOWN_CMD = 2

STATUS_FLAG_NAMES = [
    'calibrated', 'settings_ok', 'streaming', 'host_live', 'usb_ready',
]


def crc16(data):
    """CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF)."""
    crc = 0xFFFF
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            if crc & 0x8000:
                crc = ((crc << 1) ^ 0x1021) & 0xFFFF
            else:
                crc = (crc << 1) & 0xFFFF
    return crc


def encode_frame(ftype, payload=b''):
    payload = bytes(payload)
    if len(payload) > MAX_PAYLOAD:
        raise ValueError('payload too large (%d > %d)' % (len(payload), MAX_PAYLOAD))
    head = bytes([ftype, len(payload) & 0xFF, (len(payload) >> 8) & 0xFF])
    body = head + payload
    return MAGIC + body + struct.pack('<H', crc16(body))


def find_port():
    matches = []
    for p in serial.tools.list_ports.comports():
        if p.vid == CDC_VID and p.pid == CDC_PID:
            matches.append(p.device)
    if not matches:
        raise SystemExit('Jet75 CDC COM port not found (VID %04X PID %04X). '
                         'Pass --port COMx.' % (CDC_VID, CDC_PID))
    return matches[0]


class CdcLink:
    """Reusable framed CDC link (import this from other host-side scripts)."""

    def __init__(self, port=None, timeout=0.01):
        self.port = port or find_port()
        self.ser = serial.Serial(self.port, baudrate=115200, timeout=timeout, write_timeout=2)
        self.buf = bytearray()
        self.bad_frames = 0

    def close(self):
        try:
            self.ser.close()
        except Exception:
            pass

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()

    def send_frame(self, ftype, payload=b''):
        frame = encode_frame(ftype, payload)
        self.ser.write(frame)
        return len(frame)

    def _extract(self):
        frames = []
        buf = self.buf
        while True:
            idx = buf.find(MAGIC)
            if idx < 0:
                if len(buf) > 1:
                    del buf[:-1]
                break
            if idx:
                del buf[:idx]
            if len(buf) < 5:
                break
            ln = buf[3] | (buf[4] << 8)
            if ln > MAX_PAYLOAD:
                del buf[0]
                continue
            total = 5 + ln + 2
            if len(buf) < total:
                break
            frame = bytes(buf[:total])
            got = frame[-2] | (frame[-1] << 8)
            if got != crc16(frame[2:5 + ln]):
                self.bad_frames += 1
                del buf[0]
                continue
            frames.append((frame[2], frame[5:5 + ln]))
            del buf[:total]
        return frames

    def _read_more(self):
        n = self.ser.in_waiting
        if n:
            self.buf.extend(self.ser.read(n))
            return
        b = self.ser.read(1)
        if b:
            self.buf.extend(b)
            n = self.ser.in_waiting
            if n:
                self.buf.extend(self.ser.read(n))

    def poll(self):
        frames = self._extract()
        if frames:
            return frames
        self._read_more()
        return self._extract()

    def request(self, req_type, payload=b'', timeout=0.5, want_type=None):
        self.send_frame(req_type, payload)
        want = (req_type | 0x80) if want_type is None else want_type
        deadline = time.perf_counter() + timeout
        while time.perf_counter() < deadline:
            for t, p in self.poll():
                if t == want:
                    if not p:
                        raise RuntimeError('empty response for 0x%02X' % req_type)
                    return p[0], p[1:]
        raise TimeoutError('no response for request 0x%02X' % req_type)

    def status(self):
        st, data = self.request(REQ_STATUS)
        if st != ST_OK or len(data) < 36:
            raise RuntimeError('STATUS failed: status=%d len=%d' % (st, len(data)))
        flags, errors, scans, uptime, stream_hz, _res, rx, txd, crc, host = struct.unpack_from(
            '<IIIIHHIIII', data, 0)
        return {
            'flags': flags,
            'flag_names': [n for i, n in enumerate(STATUS_FLAG_NAMES) if flags & (1 << i)],
            'calibrated': bool(flags & 1),
            'settings_ok': bool(flags & 2),
            'streaming': bool(flags & 4),
            'host_live': bool(flags & 8),
            'usb_ready': bool(flags & 16),
            'sensor_errors': errors,
            'scans': scans,
            'uptime_ms': uptime,
            'stream_hz': stream_hz,
            'frames_rx': rx,
            'tx_drops': txd,
            'crc_errors': crc,
            'host_frames': host,
        }


def _check_status(st, what):
    if st != ST_OK:
        raise RuntimeError('%s failed: device status %d' % (what, st))


def _array_cmd(link, req_type, first, count, name):
    if first < 0 or count < 1 or first + count > 80:
        raise SystemExit('bad range: first=%d count=%d (need 0..80)' % (first, count))
    st, data = link.request(req_type, bytes([first, count]))
    _check_status(st, name)
    if len(data) < count * 2:
        raise RuntimeError('%s: short reply (%d bytes)' % (name, len(data)))
    vals = list(struct.unpack_from('<%dH' % count, data, 0))
    print(json.dumps(vals))
    return vals


def cmd_info(link, args):
    st, data = link.request(REQ_INFO)
    _check_status(st, 'INFO')
    print(data.decode('ascii', 'replace'))


def cmd_status(link, args):
    print(json.dumps(link.status(), indent=2))


def _ping(link, payload, count=1):
    rtts = []
    for _ in range(count):
        t0 = time.perf_counter()
        st, data = link.request(REQ_PING, payload)
        rtts.append((time.perf_counter() - t0) * 1000.0)
        _check_status(st, 'PING')
        if data != payload:
            raise RuntimeError('PING echo mismatch: got %r' % (data[:16],))
    return rtts


def cmd_ping(link, args):
    if args.count < 1:
        raise SystemExit('--count must be >= 1')
    if args.text == '':
        raise SystemExit('ping text must not be empty')
    text = (args.text or 'ping').encode('utf-8')
    size = args.size if args.size else len(text)
    if size < 1 or size > 64:
        raise SystemExit('ping payload must be 1..64 bytes')
    payload = (text * ((size + len(text) - 1) // len(text)))[:size]
    rtts = _ping(link, payload, args.count)
    print(json.dumps({'ok': args.count, 'bytes': len(payload),
                      'min_ms': round(min(rtts), 3), 'avg_ms': round(sum(rtts) / len(rtts), 3),
                      'max_ms': round(max(rtts), 3)}))


def cmd_bench(link, args):
    if args.count < 1:
        raise SystemExit('--count must be >= 1')
    size = max(1, min(64, args.size))
    payload = bytes((i * 37 + 11) & 0x7F for i in range(size))
    rtts = _ping(link, payload, args.count)
    print(json.dumps({'ok': args.count, 'bytes': size,
                      'min_ms': round(min(rtts), 3), 'avg_ms': round(sum(rtts) / len(rtts), 3),
                      'max_ms': round(max(rtts), 3)}))


def cmd_depth(link, args):
    _array_cmd(link, REQ_DEPTH, args.first, args.count, 'DEPTH')


def cmd_raw(link, args):
    _array_cmd(link, REQ_RAW, args.first, args.count, 'RAW')


def cmd_base(link, args):
    _array_cmd(link, REQ_BASE, args.first, args.count, 'BASE')


def _stream_off(link):
    try:
        link.request(REQ_STREAM_DEPTH, b'\x00\x00', timeout=1.0)
    except Exception:
        pass


def cmd_stream(link, args):
    hz = max(0, min(1000, args.hz))
    st, data = link.request(REQ_STREAM_DEPTH, struct.pack('<H', hz))
    _check_status(st, 'STREAM_DEPTH')
    actual_hz = struct.unpack_from('<H', data, 0)[0] if len(data) >= 2 else 0
    if hz == 0:
        print(json.dumps({'active': False, 'actual_hz': 0}))
        return
    writer = None
    f = None
    if args.csv:
        f = open(args.csv, 'w', newline='', encoding='utf-8')
        writer = csv.writer(f)
        writer.writerow(['scan', 'time_ms'] + ['k%d' % i for i in range(80)])
    frames = 0
    max_depth = 0
    t0 = time.perf_counter()
    try:
        while args.seconds <= 0 or (time.perf_counter() - t0) < args.seconds:
            for t, p in link.poll():
                if t != FRAME_DEPTH_TELEMETRY or len(p) != 168:
                    continue
                scan, ms = struct.unpack_from('<II', p, 0)
                depths = struct.unpack_from('<80H', p, 8)
                frames += 1
                md = max(depths)
                if md > max_depth:
                    max_depth = md
                if writer:
                    writer.writerow([scan, ms] + list(depths))
    except KeyboardInterrupt:
        pass
    finally:
        _stream_off(link)
        if f:
            f.close()
    elapsed = max(1e-6, time.perf_counter() - t0)
    print(json.dumps({'frames': frames, 'requested_hz': hz, 'actual_hz': actual_hz,
                      'measured_hz': round(frames / elapsed, 1), 'max_depth': max_depth,
                      'csv': args.csv or None}))


def _hsv(h, s, v):
    h = (h % 360.0) / 60.0
    i = int(h) % 6
    f = h - int(h)
    p = v * (1 - s)
    q = v * (1 - s * f)
    t = v * (1 - s * (1 - f))
    if i == 0:
        r, g, b = v, t, p
    elif i == 1:
        r, g, b = q, v, p
    elif i == 2:
        r, g, b = p, v, t
    elif i == 3:
        r, g, b = p, q, v
    elif i == 4:
        r, g, b = t, p, v
    else:
        r, g, b = v, p, q
    return int(max(0, min(255, round(r * 255)))), int(max(0, min(255, round(g * 255)))), \
        int(max(0, min(255, round(b * 255))))


def _light_frame(mode, t, color, brightness):
    v = brightness / 100.0
    out = bytearray(240)
    for i in range(80):
        if mode == 'solid':
            r, g, b = color
        elif mode == 'rainbow':
            r, g, b = _hsv(i * 4.5 + t * 120.0, 1.0, v)
        elif mode == 'wave':
            phase = (i % 10) * 0.55 + (i // 10) * 0.32 - t * 3.0
            level = (math.sin(phase) + 1.0) * 0.5
            r, g, b = _hsv(190.0 + level * 60.0, 0.85, v * (0.15 + 0.85 * level))
        else:  # breathe
            level = 0.5 + 0.5 * math.sin(t * 2.0 * math.pi * 0.5)
            r, g, b = _hsv(200.0, 0.8, v * (0.1 + 0.9 * level))
        out[3 * i] = r
        out[3 * i + 1] = g
        out[3 * i + 2] = b
    return bytes(out)


def cmd_light(link, args):
    mode = args.mode
    fps = max(1, min(240, args.fps))
    if mode == 'solid':
        try:
            parts = [int(x) for x in args.color.split(',')]
            if len(parts) != 3:
                raise ValueError
            color = tuple(max(0, min(255, p)) for p in parts)
        except ValueError:
            raise SystemExit('--color must be R,G,B (0..255)')
    else:
        color = (0, 0, 0)
    brightness = max(0, min(100, args.brightness))
    before = link.status()
    period = 1.0 / fps
    t0 = time.perf_counter()
    next_t = t0
    sent = 0
    interrupted = False
    try:
        while args.seconds <= 0 or (time.perf_counter() - t0) < args.seconds:
            t = time.perf_counter() - t0
            link.send_frame(REQ_HOST_FRAME, _light_frame(mode, t, color, brightness))
            sent += 1
            next_t += period
            delay = next_t - time.perf_counter()
            if delay > 0:
                time.sleep(delay)
            else:
                next_t = time.perf_counter()
    except KeyboardInterrupt:
        interrupted = True
    elapsed = max(1e-6, time.perf_counter() - t0)
    after = link.status()
    print(json.dumps({
        'mode': mode, 'fps_target': fps, 'frames_sent': sent,
        'measured_fps': round(sent / elapsed, 1), 'seconds': round(elapsed, 3),
        'host_frames_applied': after['host_frames'] - before['host_frames'],
        'host_live_active': after['host_live'], 'interrupted': interrupted,
    }))


def main():
    ap = argparse.ArgumentParser(description='Jet75-II custom firmware CDC ACM host tool')
    ap.add_argument('--port', help='COM port (default: auto-detect VID 41E4 PID 211C)')
    sub = ap.add_subparsers(dest='cmd', required=True)

    sub.add_parser('info', help='device info string').set_defaults(func=cmd_info)
    sub.add_parser('status', help='debug status/counters').set_defaults(func=cmd_status)

    p = sub.add_parser('ping', help='echo test with round-trip timing')
    p.add_argument('text', nargs='?', default='ping')
    p.add_argument('--count', type=int, default=1)
    p.add_argument('--size', type=int, default=0, help='payload size 1..64 bytes')
    p.set_defaults(func=cmd_ping)

    p = sub.add_parser('bench', help='ping benchmark')
    p.add_argument('--count', type=int, default=100)
    p.add_argument('--size', type=int, default=64)
    p.set_defaults(func=cmd_bench)

    for name, func in (('depth', cmd_depth), ('raw', cmd_raw), ('base', cmd_base)):
        p = sub.add_parser(name, help='one-shot %s snapshot' % name)
        p.add_argument('--first', type=int, default=0)
        p.add_argument('--count', type=int, default=80)
        p.set_defaults(func=func)

    p = sub.add_parser('stream', help='high-rate depth telemetry')
    p.add_argument('--hz', type=int, default=250)
    p.add_argument('--seconds', type=float, default=2.0)
    p.add_argument('--csv', help='write all frames to CSV')
    p.set_defaults(func=cmd_stream)

    p = sub.add_parser('light', help='host-side RGB animation')
    p.add_argument('--mode', choices=['rainbow', 'wave', 'breathe', 'solid'], default='rainbow')
    p.add_argument('--fps', type=int, default=60)
    p.add_argument('--seconds', type=float, default=5.0, help='0 = until Ctrl+C')
    p.add_argument('--color', default='0,200,255', help='R,G,B for solid mode')
    p.add_argument('--brightness', type=int, default=100)
    p.set_defaults(func=cmd_light)

    args = ap.parse_args()
    link = CdcLink(args.port)
    try:
        rc = args.func(link, args)
        return rc if isinstance(rc, int) else 0
    finally:
        link.close()


if __name__ == '__main__':
    sys.exit(main())
