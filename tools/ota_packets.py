#!/usr/bin/env python3
"""Offline generator of MCHOSE QHW keyboard bootloader HID packets.

Reconstructed from MCHOSE HUB renderer JS (QHW keyboard SDK, command 0x09F5).
Does NOT talk to any device. Produces the exact report payloads that the app
would send to the bootloader for Jet75-II (boot PID 0x41E4:0x211B).

Report ID: 77 (0x4D). Payload: 63 bytes.
  header: [version=1, flags=3, length, cmd_lo, cmd_hi, bizCode=0, seq]
  data  : [type, ...]
  tail  : xor of all bytes after header[0] (i.e. data[1:] of full frame)
  frame padded with zeros up to 63 bytes on the wire.
"""
import sys, zlib, json, argparse

REPORT_ID = 77
MAX_PACKET_LENGTH = 63
HEADER_LEN = 7
CMD = 0x09F5
TYPE_SYNC_INFO, TYPE_TRANSFORM, TYPE_DONE = 0, 1, 2
SEQ = 0

def u16(v): return [v & 0xff, (v >> 8) & 0xff]
def u32(v): return [v & 0xff, (v >> 8) & 0xff, (v >> 16) & 0xff, (v >> 24) & 0xff]

def build_frame(data, seq=None):
    global SEQ
    if seq is None:
        seq = SEQ; SEQ = (SEQ + 1) & 0xff
    hdr = [1, 3, len(data) & 0xff, CMD & 0xff, (CMD >> 8) & 0xff, 0, seq & 0xff]
    body = hdr + list(data)
    chk = 0
    for b in body[1:]:
        chk ^= b
    frame = body + [chk]
    assert len(frame) <= MAX_PACKET_LENGTH
    return [REPORT_ID] + frame + [0] * (MAX_PACKET_LENGTH - len(frame))

def make_packets(fw: bytes, fwver: int = 0):
    max_data = MAX_PACKET_LENGTH - HEADER_LEN - 1   # 55
    chunk_size = max_data - 5                        # 50 (type1 + idx u16 + len u16)
    nchunks = (len(fw) + chunk_size - 1) // chunk_size
    packets = []
    # SYNC_INFO
    sync = [TYPE_SYNC_INFO] + u32(len(fw)) + u16(fwver) + u16(nchunks) + u16(chunk_size)
    packets.append(build_frame(sync))
    # TRANSFORM
    crc = 0
    for idx in range(nchunks):
        chunk = fw[idx*chunk_size:(idx+1)*chunk_size]
        # JS: W(chunk, 11 - 5, 0) pads only if len < 6
        if len(chunk) < 6:
            chunk = chunk + bytes(6 - len(chunk))
        crc = zlib.crc32(chunk, crc) & 0xffffffff
        data = [TYPE_TRANSFORM] + u16(idx) + u16(len(chunk)) + list(chunk)
        packets.append(build_frame(data))
    # DONE: CRC32 array reversed (crc-32 lib -> big-endian bytes)
    done = [TYPE_DONE, (crc >> 24) & 0xff, (crc >> 16) & 0xff, (crc >> 8) & 0xff, crc & 0xff]
    packets.append(build_frame(done))
    return packets, chunk_size, nchunks, crc

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('firmware')
    ap.add_argument('--fwver', type=lambda x: int(x, 0), default=0)
    ap.add_argument('--json', help='dump packets to JSON')
    a = ap.parse_args()
    fw = open(a.firmware, 'rb').read()
    packets, cs, nch, crc = make_packets(fw, a.fwver)
    print(f'firmware={len(fw)} bytes, chunk_size={cs}, chunks={nch}, packets={len(packets)}, crc32={crc:#010x}')
    for i in (0, 1, len(packets)-1):
        print(f'packet[{i}] ({len(packets[i])}): ' + ' '.join(f'{b:02x}' for b in packets[i]))
    if a.json:
        json.dump({'report_id': REPORT_ID, 'packets': packets}, open(a.json, 'w'))

if __name__ == '__main__':
    main()
