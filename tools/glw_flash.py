#!/usr/bin/env python3
"""GLW bootloader flasher + settings backup/restore for MCHOSE Jet75-II (CH32V307).

Protocol (verified against MCHOSE HUB JS + live device, see REPORT.md sections 4/4k/4l):
  normal app  MI_1 : 64-byte reports (report id 0), GLW framing [55 cmd 00 csum size off_lo off_hi 00 data...]
  Upgrader         : 512-byte reports (report id 0), raw frames:
      erase : 81 07 E4 41 1B 21 00
      write : 80 20 <addr32 LE> <32 bytes>
      verify: 82 20 <addr32 LE> <32 bytes>   (reply flag byte1: 1 on address change -> resend, 0 on repeat)
      end   : 83 01 00 00 00
      succ  : 84 01 00 00 00  (reboots into app)
  Replies: 512 bytes, byte[0]==0, byte[1]==0 -> ok, byte[1]==1 -> retry/resend.

Recovery model (see REPORT.md 4l/6a): the bootloader lives at flash 0x0-0x4FFF, never touched by
erase/write; FuncConfig slot0 byte0 (flash 0x08020100) bit0 = "stay/enter Upgrader on boot".
Erased flash at that address is 0x39 (bit0=1), so a power loss/reboot between erase and the write of
chunk 0x1B100 boots back into Upgrader (0x41E4:0x211B). Once chunk 0x1B100 (0x50, bit0=0) is written,
all code/vectors/.data are already in flash and the app boots.

Usage examples:
  python glw_flash.py status
  python glw_flash.py preflight update_jet75II.bin
  python glw_flash.py backup  --dir ..\backups\v117
  python glw_flash.py flash   --image update_jet75II.bin --backup-dir ..\backups\v117 --yes
  python glw_flash.py restore --dir ..\backups\v117
  python glw_flash.py enter | exit
"""
import argparse, hashlib, json, os, sys, time, datetime

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import hid
from glw_hid import GlwDev, enum, PID_NORM, PID_BOOT, VID

DEFAULT_IMAGE = os.path.join(HERE, '..', 'firmware', 'stock', 'update_jet75II.bin')
EXPECTED_SHA256 = '5f2d85621ef24b38858bebf8797361309885c4b987aba4e84e0abd533bed7a4a'
EXPECTED_SIZE = 147712
UPGRADER_VID, UPGRADER_PID = VID, PID_BOOT
ERASE_BODY = [0x81, 0x07, UPGRADER_VID & 0xff, (UPGRADER_VID >> 8) & 0xff,
              UPGRADER_PID & 0xff, (UPGRADER_PID >> 8) & 0xff, 0x00]

def u32(v): return [v & 0xff, (v >> 8) & 0xff, (v >> 16) & 0xff, (v >> 24) & 0xff]
def log(msg): print('[%s] %s' % (time.strftime('%H:%M:%S'), msg), flush=True)

class FlashError(RuntimeError):
    pass

def wait_for(pid, timeout):
    t0 = time.time()
    while time.time() - t0 < timeout:
        if enum(pid):
            return round(time.time() - t0, 2)
        time.sleep(0.05)
    return None

# ---------------------------------------------------------------------------------------------
# custom firmware support (own protocol, VID 0x41E4 / PID 0x211C, usage page 0xFF00)
CUSTOM_PID = 0x211C
FLAG_OFF = 0x1B100

def enum_custom():
    return [d for d in hid.enumerate() if d['vendor_id'] == VID and d['product_id'] == CUSTOM_PID]

def custom_xfer(cmd, payload=b'', timeout=0.5):
    devs = [d for d in enum_custom() if d.get('usage_page') == 0xFF00]
    if not devs:
        raise FlashError('custom device 0x41E4:0x211C not found')
    dev = hid.device(); dev.open_path(devs[0]['path'])
    try:
        req = [cmd] + list(payload) + [0] * (64 - 1 - len(payload))
        dev.write([0x00] + req[:64])
        t0 = time.time()
        while time.time() - t0 < timeout:
            r = dev.read(64, 50)
            if r and (bytes(r)[0] | 0x80) == (cmd | 0x80):
                return bytes(r)
        return None
    finally:
        try: dev.close()
        except Exception: pass

def custom_get_info():
    r = custom_xfer(0x01)
    if not r: return None
    return r[2:].split(b'\0')[0].decode('ascii', 'replace')

def custom_enter_boot():
    try:
        custom_xfer(0xFE, timeout=0.3)
    except Exception:
        pass
    return wait_for(PID_BOOT, 15.0)

def wait_any_app(timeout=15.0):
    t0 = time.time()
    while time.time() - t0 < timeout:
        if enum(PID_NORM): return ('stock', round(time.time() - t0, 2))
        if enum_custom(): return ('custom', round(time.time() - t0, 2))
        time.sleep(0.05)
    return (None, None)

def watch_after_succ(timeout=12.0):
    """After succRom the device reboots. Track: disappeared -> custom app / stock app / Upgrader again.
    Returns (kind, seconds). kind is 'custom' (0x211C), 'stock' (0x211A), 'upgrader' (0x211B reappeared
    after disappearing = bootloader rejected app or app reset back into Upgrader) or None."""
    t0 = time.time(); absent_since = None
    while time.time() - t0 < timeout:
        nb = len(enum(PID_BOOT)); ns = len(enum(PID_NORM)); nc = len(enum_custom())
        if nb == 0 and ns == 0 and nc == 0:
            if absent_since is None:
                absent_since = time.time()
        elif nb > 0:
            if absent_since is not None:
                dt = round(time.time() - absent_since, 2)
                log('after succRom: device re-appeared as UPGRADER after %.2f s (reboot -> bootloader)' % dt)
                return ('upgrader', dt)
        elif nc > 0:
            dt = round(time.time() - t0, 2)
            log('after succRom: custom device 0x41E4:0x211C appeared after %.2f s' % dt)
            return ('custom', dt)
        elif ns > 0:
            dt = round(time.time() - t0, 2)
            log('after succRom: stock device 0x41E4:0x211A appeared after %.2f s' % dt)
            return ('stock', dt)
        time.sleep(0.02)
    return (None, None)

def enter_boot():
    """Send GLW enterBoot packet on normal MI_1; returns seconds until Upgrader appears or None."""
    info = None
    for d in enum(PID_NORM):
        if d.get('interface_number') == 1 and d['usage_page'] == 1 and d['usage'] == 0:
            info = d; break
    if not info:
        raise FlashError('normal MI_1 device 0x41E4:0x211A not found')
    dev = hid.device(); dev.open_path(info['path'])
    try:
        frame = [0x5F, 0x06, 0x00, 0x52, 0x01, 0x00, 0x00, 0x00, 0x51, 0x00, 0xAA, 0xBB] + [0] * 52
        n = dev.write([0x00] + frame)
        log('enterBoot packet sent (write=%d)' % n)
    finally:
        try: dev.close()
        except Exception: pass
    return wait_for(PID_BOOT, 15.0)

class Upgrader:
    def __init__(self):
        bl = enum(PID_BOOT)
        if not bl:
            raise FlashError('Upgrader 0x41E4:0x211B not present')
        self.info = bl[0]
        self.dev = hid.device(); self.dev.open_path(self.info['path'])
        self._drain(0.15)

    def _drain(self, ms=50):
        t0 = time.time()
        while (time.time() - t0) * 1000 < ms:
            if not self.dev.read(512, 5):
                break

    def close(self):
        try: self.dev.close()
        except Exception: pass

    def _send(self, body):
        assert len(body) <= 512
        frame = [0x00] + list(body) + [0] * (512 - len(body))
        return self.dev.write(frame)

    def _recv(self, timeout):
        deadline = time.time() + timeout
        while True:
            left = deadline - time.time()
            if left <= 0:
                return None
            r = self.dev.read(512, max(1, int(left * 1000)))
            if r:
                rb = bytes(r)
                if len(rb) >= 2 and rb[0] == 0:
                    return rb

    def xfer(self, body, timeout=0.35):
        """send frame, wait for a report with byte0==0; return (rb, dt_ms) or (None, dt_ms)."""
        t0 = time.time()
        self._send(body)
        rb = self._recv(timeout)
        return rb, round((time.time() - t0) * 1000, 1)

    def erase(self, wait_min=5.2, wait_max=16.0, erase_resend=True):
        t0 = time.time()
        last = None
        for attempt in range(3):
            self._send(ERASE_BODY)
            log('eraseRom sent [%s] (attempt %d)' % (' '.join('%02X' % b for b in ERASE_BODY), attempt + 1))
            rb = self._recv(wait_max if attempt == 0 else 12.0)
            if rb is None:
                log('eraseRom: no reply within timeout (treating as busy erasing; waiting fixed window)')
                break
            last = rb
            log('eraseRom reply: %s (after %.2fs)' % (' '.join('%02X' % b for b in rb[:8]), time.time() - t0))
            if rb[1] == 0:
                break
            if not erase_resend:
                break
            time.sleep(0.1)
        while time.time() - t0 < wait_min:
            time.sleep(0.05)
        log('erase wait finished (%.2fs)' % (time.time() - t0))
        return last

    def write_chunks(self, fw, chunk_retries=8, progress_every=512):
        n = len(fw) // 32
        t0 = time.time(); retries = 0
        for i in range(n):
            body = [0x80, 32] + u32(i * 32) + list(fw[i * 32:(i + 1) * 32])
            ok = False
            for attempt in range(chunk_retries):
                try:
                    rb, dt = self.xfer(body, timeout=0.35 if i else 0.8)
                except OSError as e:
                    rb, dt = None, 0; time.sleep(0.05)
                if rb is not None and rb[1] == 0:
                    ok = True
                    if attempt: retries += 1
                    break
                time.sleep(0.01)
            if not ok:
                raise FlashError('write chunk %d (addr %#x) failed after %d attempts' % (i, i * 32, chunk_retries))
            if (i + 1) % progress_every == 0 or i == n - 1:
                el = time.time() - t0
                log('write %d/%d chunks (%.1f%%) %.1fs' % (i + 1, n, 100.0 * (i + 1) / n, el))
        log('write phase done: %d chunks, %.1fs, chunks-with-retry=%d' % (n, time.time() - t0, retries))
        return retries

    def verify_chunks(self, fw, tries=6, progress_every=512):
        n = len(fw) // 32
        t0 = time.time(); flag1_count = 0; resends = 0; failures = []
        for i in range(n):
            body = [0x82, 32] + u32(i * 32) + list(fw[i * 32:(i + 1) * 32])
            got0 = False
            for attempt in range(tries):
                try:
                    rb, dt = self.xfer(body, timeout=0.35)
                except OSError:
                    rb = None
                if rb is not None and rb[1] == 0:
                    got0 = True
                    if attempt: resends += 1
                    break
                if rb is not None and rb[1] == 1:
                    flag1_count += 1
                time.sleep(0.002)
            if not got0:
                failures.append(i)
            if (i + 1) % progress_every == 0 or i == n - 1:
                log('verify %d/%d (%.1f%%) %.1fs' % (i + 1, n, 100.0 * (i + 1) / n, time.time() - t0))
        log('verify phase done: %.1fs, flag1 replies=%d, resends=%d, chunks without 00 ack=%d'
            % (time.time() - t0, flag1_count, resends, len(failures)))
        if failures:
            log('WARNING verify failures at chunk indices: %s' % failures[:20])
        return failures

    def end_rom(self):
        rb, dt = self.xfer([0x83, 0x01, 0x00, 0x00, 0x00], timeout=0.6)
        log('endRom reply: %s' % ((' '.join('%02X' % b for b in rb[:8])) if rb else None))
        time.sleep(0.1)

    def succ_rom(self):
        try:
            self._send([0x84, 0x01, 0x00, 0x00, 0x00])
            log('succRom sent')
        except OSError as e:
            log('succRom write exception (device may reboot): %r' % (e,))
            return
        try:
            rb = self._recv(1.0)
            if rb: log('succRom reply: %s' % ' '.join('%02X' % b for b in rb[:8]))
        except OSError as e:
            log('succRom read exception (expected on reboot): %r' % (e,))

# --------------------------------------------------------------------------------------------
# settings backup / restore (normal mode, documented GLW commands)
# (name, read_cmd, write_cmd, offset, size, overlap_write)
def settings_regions():
    regs = [('base', 0x04, 0x0E, 0, 56, False)]
    for p in range(4):
        regs.append(('funcconfig_p%d' % p, 0x05, 0x06, 64 * p, 64, True))
    for p in range(4):
        regs.append(('colors_p%d' % p, 0x0A, 0x0B, 512 * p, 384, False))
    for p in range(4):
        for l in range(4):
            regs.append(('keymap_p%d_l%d' % (p, l), 0x08, 0x09, 512 * (4 * p + l), 512, False))
    regs.append(('macros', 0x0C, 0x0D, 0, 0x2000, False))
    for p in range(4):
        regs.append(('trigger_p%d' % p, 0xA0, 0xA1, 1024 * p, 1024, False))
        regs.append(('dks_p%d' % p, 0xA2, 0xA3, 768 * p, 768, False))
        regs.append(('mt_p%d' % p, 0xA4, 0xA5, 256 * p, 256, False))
        regs.append(('tgl_p%d' % p, 0xA6, 0xA7, 128 * p, 128, False))
        regs.append(('custom_p%d' % p, 0xF1, 0xF2, 1024 * p, 1024, False))
    return regs

def read_region(d, cmd, off, size, timeout=0.5):
    out = bytearray(); cur = 0
    while cur < size:
        n = min(56, size - cur)
        rb = d.cmd_raw(cmd, off + cur, n, timeout=timeout, retries=4)
        if rb is None or len(rb) < 8:
            raise RuntimeError('short reply header reading cmd %#x off %#x (got %s)' %
                               (cmd, off + cur, None if rb is None else len(rb)))
        got = rb[4]
        if got != n:
            raise RuntimeError('short read cmd %#x off %#x: got %d of %d bytes' %
                               (cmd, off + cur, got, n))
        if len(rb) < 8 + got:
            raise RuntimeError('truncated reply cmd %#x off %#x: %d < 8+%d' %
                               (cmd, off + cur, len(rb), got))
        out += rb[8:8 + got]
        cur += got
    if len(out) != size:
        raise RuntimeError('read_region size mismatch: %d != %d' % (len(out), size))
    return bytes(out)

def _wchunk(d, cmd, off, part, tries=4):
    """Write one packet; the device may reboot on report-rate change -> reopen and resend."""
    last = None
    for attempt in range(tries):
        try:
            d.cmd_write(cmd, off, part, timeout=1.0, retries=1)
            return
        except Exception as e:
            last = e
            log('  write cmd %#x off %#x: %r (device may have rebooted; reopening)' % (cmd, off, e))
            time.sleep(0.2)
            try:
                d.reopen()
            except Exception as e2:
                last = e2
    raise last

def write_region(d, cmd, off, data, overlap=False, chunk=56):
    if overlap and len(data) == 64 and cmd == 0x06:
        _wchunk(d, cmd, off + 0, data[0:56])
        time.sleep(0.03)
        _wchunk(d, cmd, off + 8, data[8:64])
        time.sleep(0.05)
        return
    cur = 0
    while cur < len(data):
        part = data[cur:cur + chunk]
        _wchunk(d, cmd, off + cur, part)
        cur += len(part)
        time.sleep(0.01)

def _rregion(d, cmd, off, size, tries=4):
    """Read region; tolerate a device reboot (reopen and retry)."""
    last = None
    for attempt in range(tries):
        try:
            return read_region(d, cmd, off, size)
        except Exception as e:
            last = e
            log('  read cmd %#x off %#x: %r (reopening)' % (cmd, off, e))
            time.sleep(0.2)
            try:
                d.reopen()
            except Exception as e2:
                last = e2
    raise last

def do_backup(dirpath, strict=False):
    if not dirpath:
        dirpath = os.path.join(HERE, '..', 'backups', time.strftime('backup_%Y%m%d_%H%M%S'))
    os.makedirs(dirpath, exist_ok=True)
    d = GlwDev()
    manifest = {'created': datetime.datetime.now().isoformat(timespec='seconds'), 'regions': {},
                'device_info': None, 'errors': []}
    try:
        try:
            info = read_region(d, 0x03, 0, 56)
            manifest['device_info'] = info.hex()
        except Exception as e:
            manifest['errors'].append('info: %r' % (e,))
        for name, rcmd, wcmd, off, size, overlap in settings_regions():
            try:
                data = read_region(d, rcmd, off, size)
                if len(data) != size:
                    raise RuntimeError('incomplete region: %d of %d bytes' % (len(data), size))
                manifest['regions'][name] = {'read_cmd': rcmd, 'write_cmd': wcmd, 'offset': off,
                                             'size': size, 'overlap': overlap, 'data': data.hex()}
                log('backup %-16s ok (%d bytes)' % (name, len(data)))
            except Exception as e:
                manifest['errors'].append('%s: %r' % (name, e))
                log('backup %-16s FAILED: %r' % (name, e))
    finally:
        d.close()
    path = os.path.join(dirpath, 'settings_backup.json')
    with open(path, 'w', encoding='utf-8') as fh:
        json.dump(manifest, fh, indent=1)
    log('settings backup saved: %s (regions ok=%d, errors=%d)' % (path, len(manifest['regions']), len(manifest['errors'])))
    if strict and manifest['errors']:
        raise RuntimeError('backup incomplete: %s' % '; '.join(manifest['errors'][:5]))
    return path

def load_backup(dirpath):
    path = dirpath if os.path.isfile(dirpath) else os.path.join(dirpath, 'settings_backup.json')
    with open(path, encoding='utf-8') as fh:
        return json.load(fh)

def do_restore(dirpath, only=None, verify=True):
    bk = load_backup(dirpath)
    # validate every selected region before the first flash write
    pre_errs = []
    for name, r in bk.get('regions', {}).items():
        if only and not any(name.startswith(o) for o in only):
            continue
        try:
            data = bytes.fromhex(r['data'])
            exp_size = int(r.get('size', len(data)))
            if len(data) != exp_size or len(data) == 0:
                pre_errs.append('%s: bad data size %d (expected %d)' % (name, len(data), exp_size))
        except Exception as e:
            pre_errs.append('%s: bad hex/data: %r' % (name, e))
    if pre_errs:
        log('restore aborted BEFORE writing: %s' % pre_errs[:5])
        return pre_errs
    d = GlwDev()
    errs = []
    try:
        for name, r in bk['regions'].items():
            if only and not any(name.startswith(o) for o in only):
                continue
            data = bytes.fromhex(r['data'])
            if name.startswith('funcconfig') and data and (data[0] & 1):
                log('restore %-16s SKIPPED: boot flag bit0 set in backup' % name)
                continue
            try:
                write_region(d, r['write_cmd'], r['offset'], data, overlap=r.get('overlap', False))
                status = 'ok'
                if verify:
                    back = _rregion(d, r['read_cmd'], r['offset'], len(data))
                    if len(back) != len(data):
                        status = 'MISMATCH'
                    elif name.startswith('funcconfig'):
                        exp = bytearray(data); exp[1] &= 0xfe  # firmware clears byte1 bit0 on 0x06
                        status = 'verified' if back == bytes(exp) else 'MISMATCH'
                    else:
                        status = 'verified' if back == data else 'MISMATCH'
                log('restore %-16s %s (%d bytes)' % (name, status, len(data)))
                if status == 'MISMATCH': errs.append(name)
            except Exception as e:
                errs.append('%s: %r' % (name, e))
                log('restore %-16s FAILED: %r' % (name, e))
        # Final lighting refresh: writing stored per-key colours (0x0B) while the effect is not static
        # makes the firmware set the RAM FuncConfig byte8 = 0 (static per-key preview, e.g. white WASD)
        # without touching flash. Re-sending FuncConfig of the active profile makes the 0x06 handler
        # see effect changed (0 -> stored effect) and call its lighting-apply routine.
        try:
            base = _rregion(d, 0x04, 0, 56)
            pos = base[0]; act = base[2 + pos] if pos < 4 else 0
            cfg = _rregion(d, 0x05, 64 * act, 64)
            if not (cfg[0] & 1):
                _wchunk(d, 0x06, 64 * act + 0, cfg[0:56])
                time.sleep(0.03)
                _wchunk(d, 0x06, 64 * act + 8, cfg[8:64])
                time.sleep(0.1)
                log('lighting refresh: re-applied FuncConfig p%d (effect byte8=%#x)' % (act, cfg[8]))
        except Exception as e:
            log('lighting refresh failed (non-fatal): %r' % (e,))
    finally:
        d.close()
    log('restore done; problems=%d %s' % (len(errs), errs[:5]))
    return errs

# --------------------------------------------------------------------------------------------
def cmd_status(args):
    n = enum(PID_NORM); b = enum(PID_BOOT); c = enum_custom()
    log('normal 0x41E4:0x211A collections=%d ; Upgrader 0x41E4:0x211B collections=%d ; custom 0x41E4:0x211C collections=%d' % (len(n), len(b), len(c)))
    if c:
        try:
            log('custom fw GET_INFO: %r' % (custom_get_info(),))
        except Exception as e:
            log('custom fw GET_INFO failed: %r' % (e,))
    if n:
        try:
            d = GlwDev()
            try:
                info = read_region(d, 0x03, 0, 56)
                vel = int.from_bytes(info[0:2], 'little')
                log('app getInfo: version=0x%04X (%d.%02d) build=%r' % (vel, vel >> 8, vel & 0xff, info[2:].split(b'\0')[0]))
                base = read_region(d, 0x04, 0, 56)
                log('base info: %s' % base[:8].hex(' '))
                for p in range(4):
                    c = read_region(d, 0x05, 64 * p, 64)
                    log('FuncConfig p%d: %s' % (p, c[:16].hex(' ')))
            finally:
                d.close()
        except Exception as e:
            log('normal mode read failed: %r' % (e,))
    if b:
        try:
            dev = hid.device(); dev.open_path(b[0]['path'])
            desc = bytes(dev.get_report_descriptor()); dev.close()
            log('Upgrader present; report descriptor len=%d %s' % (len(desc), desc.hex(' ')))
        except Exception as e:
            log('Upgrader present; descriptor read failed: %r' % (e,))
    return 0

def cmd_enter(args):
    if enum(PID_BOOT):
        log('Upgrader already present'); return 0
    dt = enter_boot()
    log('Upgrader appeared after %s s' % dt)
    return 0 if dt is not None else 1

def cmd_exit(args):
    if enum(PID_NORM):
        log('normal device already present'); return 0
    if not enum(PID_BOOT):
        log('neither normal nor Upgrader present'); return 1
    u = Upgrader(); u.succ_rom(); u.close()
    dt = wait_for(PID_NORM, 15.0)
    log('normal device appeared after succRom: %s s' % dt)
    return 0 if dt is not None else 1

def load_image(path):
    fw = open(path, 'rb').read()
    sha = hashlib.sha256(fw).hexdigest()
    return fw, sha

def cmd_preflight(args):
    path = args.image or DEFAULT_IMAGE
    fw, sha = load_image(path)
    log('image: %s (%d bytes, %d chunks of 32)' % (os.path.abspath(path), len(fw), len(fw) // 32))
    log('sha256: %s' % sha)
    ok = True
    if len(fw) % 32: log('FAIL: size not multiple of 32'); ok = False
    if sha != EXPECTED_SHA256:
        log('WARN: sha256 differs from stock V1.16 (%s)' % EXPECTED_SHA256)
    if len(fw) != EXPECTED_SIZE:
        log('WARN: size differs from stock V1.16 (%d)' % EXPECTED_SIZE)
    n = enum(PID_NORM); b = enum(PID_BOOT)
    log('device: normal collections=%d, Upgrader collections=%d' % (len(n), len(b)))
    if not n and not b:
        log('FAIL: keyboard not found (neither 0x211A nor 0x211B)'); ok = False
    log('preflight %s' % ('OK' if ok else 'FAILED'))
    return 0 if ok else 1

def cmd_backup(args):
    do_backup(args.dir); return 0

def cmd_restore(args):
    errs = do_restore(args.dir, only=args.only)
    return 0 if not errs else 1

def cmd_flash(args):
    path = args.image or DEFAULT_IMAGE
    fw, sha = load_image(path)
    if len(fw) % 32 or not fw:
        log('FAIL: bad image size %d' % len(fw)); return 2
    is_stock = (sha == EXPECTED_SHA256)
    if not is_stock and not args.allow_any_image:
        log('FAIL: sha256 %s is not the known-good stock image; pass --allow-any-image to override' % sha); return 2
    if not is_stock and not getattr(args, 'skip_bootflag_check', False):
        # Native bootloader only leaves Upgrader when flash[0x08020100] bit0 == 0, i.e. file offset 0x1B100
        if len(fw) < FLAG_OFF + 0x20 or (fw[FLAG_OFF] & 1) != 0:
            log('FAIL: custom image must be padded to >= 0x%X with byte[0x%X] bit0=0 (the boot flag chunk); '
                'use firmware/tools/mkimage.py' % (FLAG_OFF + 0x20, FLAG_OFF)); return 2
    nchunks = len(fw) // 32
    n = enum(PID_NORM); b = enum(PID_BOOT); cdev = enum_custom()
    if args.dry_run:
        log('DRY RUN: image ok (%d bytes, %d chunks, sha256 %s, %s)' % (len(fw), nchunks, sha[:16], 'stock' if is_stock else 'custom'))
        log('device: normal=%d Upgrader=%d custom=%d' % (len(n), len(b), len(cdev)))
        return 0
    if not args.yes:
        log('Refusing to flash without --yes. Plan:')
        log('  image %s (%d chunks, %s), device normal=%d Upgrader=%d custom=%d'
            % (os.path.abspath(path), nchunks, 'stock' if is_stock else 'custom', len(n), len(b), len(cdev)))
        log('  eraseRom -> write %d chunks -> verify -> endRom -> succRom -> expect %s app'
            % (nchunks, 'stock V1.16' if is_stock else 'custom 0x41E4:0x211C'))
        return 3
    # settings backup first (only possible when the stock normal app is running)
    backup_path = None
    if n and not args.no_backup:
        try:
            backup_path = do_backup(args.backup_dir, strict=True)
        except Exception as e:
            log('settings backup failed: %r' % (e,))
            if not args.allow_no_backup:
                log('aborting (use --allow-no-backup to flash anyway)'); return 4
    # enter Upgrader
    if not enum(PID_BOOT):
        if enum_custom():
            dt = custom_enter_boot()
            log('custom ENTER_BOOT -> Upgrader after %s s' % dt)
        else:
            dt = enter_boot()
            log('enterBoot -> Upgrader after %s s' % dt)
        if dt is None:
            log('FAILED to enter Upgrader'); return 5
    else:
        log('Upgrader already present; using it')
    time.sleep(0.3)
    u = Upgrader()
    rc = 0
    try:
        # ---- erase ----
        u.erase()
        # ---- write ----
        u.write_chunks(fw)
        # ---- verify (protocol handshake dance) ----
        fails = u.verify_chunks(fw)
        if fails and not args.ignore_verify_failures:
            log('FAIL: verify dance did not complete for %d chunks; staying in Upgrader (not sending succRom)' % len(fails))
            log('You may re-run "flash" while the device is in Upgrader, or run "exit" to boot the existing app.')
            return 6
        # ---- finish ----
        u.end_rom()
        u.succ_rom()
        kind, dt = watch_after_succ(45.0)
        log('result after succRom: %s in %s s' % (kind, dt))
        if kind in (None, 'upgrader'):
            log('WARNING: app did not come up; device is in Upgrader (can re-flash or flash stock). current Upgrader=%d normal=%d custom=%d'
                % (len(enum(PID_BOOT)), len(enum(PID_NORM)), len(enum_custom())))
            return 7
        time.sleep(0.8)
        if kind == 'custom':
            ci = custom_get_info()
            log('POST-FLASH custom GET_INFO: %r' % (ci,))
            if ci:
                log('SUCCESS: custom firmware is running (0x41E4:0x211C)')
            else:
                log('WARNING: custom device present but GET_INFO gave no reply')
        else:
            d = GlwDev()
            try:
                info = read_region(d, 0x03, 0, 56)
                vel = int.from_bytes(info[0:2], 'little')
                log('POST-FLASH getInfo: version=0x%04X (%d.%02d) build=%r' % (vel, vel >> 8, vel & 0xff, info[2:].split(b'\0')[0]))
                if is_stock and vel == 0x0116:
                    log('SUCCESS: keyboard runs stock V1.16 (Aug 28 2025 image)')
                else:
                    log('WARNING: unexpected app after custom flash: version=0x%04X' % vel)
            finally:
                d.close()
        if backup_path:
            log('settings backup at %s ; restore later with: restore --dir "%s"' % (backup_path, os.path.dirname(backup_path)))
        if getattr(args, 'restore_after', False):
            if backup_path:
                do_restore(os.path.dirname(backup_path))
            else:
                log('restore-after requested but no backup was made in this run')
    except FlashError as e:
        log('FLASH ERROR: %s' % e)
        log('Device state: Upgrader=%d normal=%d. If Upgrader is present you can re-run flash or exit.' % (len(enum(PID_BOOT)), len(enum(PID_NORM))))
        rc = 8
    except Exception as e:
        log('UNEXPECTED ERROR: %r' % (e,))
        rc = 9
    finally:
        u.close()
    return rc

def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest='cmd', required=True)
    sub.add_parser('status')
    sub.add_parser('enter'); sub.add_parser('exit')
    p = sub.add_parser('preflight'); p.add_argument('image', nargs='?')
    p = sub.add_parser('backup'); p.add_argument('--dir')
    p = sub.add_parser('restore'); p.add_argument('--dir', required=True); p.add_argument('--only', nargs='*')
    p = sub.add_parser('flash')
    p.add_argument('--image', default=None)
    p.add_argument('--backup-dir', default=None)
    p.add_argument('--yes', action='store_true')
    p.add_argument('--dry-run', action='store_true')
    p.add_argument('--allow-any-image', action='store_true')
    p.add_argument('--skip-bootflag-check', action='store_true')
    p.add_argument('--no-backup', action='store_true')
    p.add_argument('--allow-no-backup', action='store_true')
    p.add_argument('--ignore-verify-failures', action='store_true')
    p.add_argument('--restore-after', action='store_true')
    a = ap.parse_args()
    return {'status': cmd_status, 'enter': cmd_enter, 'exit': cmd_exit, 'preflight': cmd_preflight,
            'backup': cmd_backup, 'restore': cmd_restore, 'flash': cmd_flash}[a.cmd](a)

if __name__ == '__main__':
    sys.exit(main())
