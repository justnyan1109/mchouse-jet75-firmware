#!/usr/bin/env python3
"""Offline builder of GLW-SDK bootloader HID frames for MCHOSE Jet75-II (safe, no device I/O).

Reconstructed from MCHOSE HUB renderer JS (module 70040 class Z) and verified:
  - enterBoot frame on normal MI_1 (64-byte report, report id 0) actually switches the
    keyboard into `Jet75-II Upgrader` (0x41E4:0x211B).
  - upgrader HID reports are 512 bytes (report id 0) per its 34-byte report descriptor.

Frames are placed at offset 0 of a zero-padded report. `--pad 64` (normal / default) or
`--pad 512` (upgrader). For hidapi writes prepend 0x00 report-id byte yourself.
"""
import sys, argparse

VID, PID_BOOT = 0x41E4, 0x211B

def u16(v): return [v & 0xff, (v >> 8) & 0xff]
def u32(v): return [v & 0xff, (v >> 8) & 0xff, (v >> 16) & 0xff, (v >> 24) & 0xff]
def pad(frame, n):
    assert len(frame) <= n, (len(frame), n)
    return bytes(list(frame) + [0] * (n - len(frame)))

def frames(fw: bytes, padlen=512, vid=VID, pid=PID_BOOT):
    out = []
    out.append(('enter', pad([0x5F,0x06,0x00,0x52,0x01,0x00,0x00,0x00,0x51,0x00,0xAA,0xBB], 64)))
    out.append(('erase', pad([0x81,0x07] + u16(vid) + u16(pid) + [0x00], padlen)))
    n = (len(fw) + 31) // 32
    for i in range(n):
        chunk = fw[i*32:(i+1)*32]
        out.append((f'write:{i}', pad([0x80, len(chunk)] + u32(i*32) + list(chunk), padlen)))
    for i in range(n):
        chunk = fw[i*32:(i+1)*32]
        out.append((f'check:{i}', pad([0x82, len(chunk)] + u32(i*32) + list(chunk), padlen)))
    out.append(('end', pad([0x83,0x01,0x00,0x00,0x00], padlen)))
    out.append(('succ', pad([0x84,0x01,0x00,0x00,0x00], padlen)))
    return out

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('firmware')
    ap.add_argument('--pad', type=int, default=512)
    a = ap.parse_args()
    fw = open(a.firmware, 'rb').read()
    fr = frames(fw, a.pad)
    nchunks = (len(fw) + 31) // 32
    print(f'firmware {len(fw)} bytes, pad {a.pad}, chunks {nchunks}, total frames {len(fr)}')
    for name in ['enter', 'erase', 'write:0', 'write:1', f'write:{nchunks-1}', 'check:0', 'end', 'succ']:
        for nm, data in fr:
            if nm == name:
                print(f'{nm:14s} {data[:40].hex(" ")}{" ..." if len(data) > 40 else ""}')
                break
if __name__ == '__main__':
    main()
