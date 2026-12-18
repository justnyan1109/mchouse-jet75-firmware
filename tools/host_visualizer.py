#!/usr/bin/env python3
"""Host-fed keyboard lighting visualizers: audio (VU), CPU load, temperature.

Two output sinks:
  --sink cdc   (default) build 80-key RGB frames from the cfgd profile layout and send
               them over the USB CDC bulk channel with HOST_FRAME (247-byte frame per
               update, hundreds of fps possible); after frames stop the keyboard returns
               to its built-in lighting effect (~1 s timeout).
  --sink cfgd  POST normalised 0..1 metrics to cfgd's /api/scripts/host endpoint so a
               Lua script (cfgd/scripts/audio_vu.lua, cpu_load.lua, temp_heat.lua)
               renders them inside cfgd at ~25 fps using ctx.host.audio/cpu/temp.

Providers:
  --mode cpu                  Windows GetSystemTimes / Linux /proc/stat (stdlib only)
  --mode temp [--temp-file F | --temp-cmd CMD]   thermal sysfs, psutil, Windows WMI fallback,
                              or a custom command/file printing degrees Celsius
  --mode audio --wav FILE     loop a 16-bit PCM WAV file (stdlib only)
  --mode audio                live microphone via optional `sounddevice` (+numpy)

Examples:
  python tools/host_visualizer.py --mode cpu --seconds 10
  python tools/host_visualizer.py --mode temp --temp-cmd "powershell -NoProfile -Command ..."
  python tools/host_visualizer.py --mode audio --wav tone.wav --seconds 5
  python tools/host_visualizer.py --mode cpu --sink cfgd --token-file cfgd/token.txt --seconds 10

Requires: pip install pyserial (CDC sink); sounddevice+numpy only for live microphone.
"""
import argparse
import ctypes
import glob
import json
import math
import os
import re
import struct
import subprocess
import sys
import threading
import time
import wave
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)


def clamp(x, lo=0.0, hi=1.0):
    return lo if x < lo else (hi if x > hi else x)


def hsv(h, s, v):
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
    return int(round(clamp(r) * 255)), int(round(clamp(g) * 255)), int(round(clamp(b) * 255))


def load_layout(path=None):
    """Map stock LED matrix index -> approximate physical position from ui.layout."""
    if not path:
        path = os.path.join(HERE, '..', 'cfgd', 'profiles', 'jet75ii.json')
    prof = json.load(open(path, encoding='utf-8'))
    out = []
    for row_i, row in enumerate(prof['ui']['layout']):
        x = 0.0
        for it in row:
            if 'gap' in it:
                x += float(it['gap'])
                continue
            w = float(it.get('w', 1))
            scan = int(it.get('i', -1))
            if 0 <= scan < 80:
                mat = ((scan + 78) % 80) if (scan & 1) else scan
                out.append((mat, clamp(x, 0.0, 15.99), row_i))
            x += w
    return out


def color_key(x, y, level, t, mode, bright):
    rows = 6.0
    bar = clamp(level * rows - (5 - y))
    if bar > 0:
        if mode == 'audio':
            wave = 0.86 + 0.14 * math.sin(x * 0.8 + t * 7.0)
            v = clamp((0.35 + 0.65 * bar) * wave * bright)
            return hsv(130 - 130 * bar, 0.9, v)
        if mode == 'cpu':
            shimmer = 0.90 + 0.10 * math.sin(t * 4.0 + x * 0.45)
            v = clamp((0.35 + 0.65 * bar) * shimmer * bright)
            return hsv(200 - 200 * bar, 0.88, v)
        # temperature
        alarm = (level >= 0.88 or bar >= 0.99) and (math.sin(t * 2 * math.pi * 4.0) > 0)
        if alarm:
            return hsv(0, 0.95, bright)
        v = clamp((0.35 + 0.65 * bar) * bright)
        return hsv(220 - 220 * bar, 0.85, v)
    base = (2, 4, 10) if mode != 'temp' else (2, 4, 9)
    return base


def render_frame(keys, level, t, mode, brightness):
    buf = bytearray(240)
    bright = brightness / 100.0
    for mat, x, y in keys:
        r, g, b = color_key(x, y, level, t, mode, bright)
        buf[3 * mat] = r
        buf[3 * mat + 1] = g
        buf[3 * mat + 2] = b
    return bytes(buf)


# ---------------- metric providers ----------------

class CPULoad:
    def __init__(self):
        self.last = None
        self.next_at = 0.0
        self.value = 0.0
        self.win = None
        if os.name == 'nt':
            class FILETIME(ctypes.Structure):
                _fields_ = [('lo', ctypes.c_uint32), ('hi', ctypes.c_uint32)]

            self.win = ctypes.windll.kernel32
            self.FILETIME = FILETIME

    def _sample_win(self):
        idle, kernel, user = self.FILETIME(), self.FILETIME(), self.FILETIME()
        if not self.win.GetSystemTimes(ctypes.byref(idle), ctypes.byref(kernel), ctypes.byref(user)):
            return None
        def q(ft):
            return (ft.hi << 32) | ft.lo
        return q(idle), q(kernel) + q(user)

    def _sample_linux(self):
        with open('/proc/stat', 'r') as f:
            parts = f.readline().split()
        vals = [int(x) for x in parts[1:9]]
        idle = vals[3] + (vals[4] if len(vals) > 4 else 0)
        total = sum(vals)
        return idle, total

    def _sample(self):
        return self._sample_win() if os.name == 'nt' else self._sample_linux()

    def read(self, now):
        if self.last is None:
            self.last = self._sample()
            return 0.0
        if now < self.next_at:
            return self.value
        self.next_at = now + 0.20
        cur = self._sample()
        if cur is None or self.last is None:
            return self.value
        di = cur[0] - self.last[0]
        dt = cur[1] - self.last[1]
        self.last = cur
        if dt > 0:
            self.value = clamp(1.0 - di / dt)
        return self.value


class TempMonitor:
    def __init__(self, args):
        self.args = args
        self.value = None
        self.lock = threading.Lock()
        self.stop = False
        self.source = self._pick_source()
        if self._sample_once() is None:
            raise SystemExit('temperature source unavailable; pass --temp-file PATH or --temp-cmd CMD')
        t = threading.Thread(target=self._loop, daemon=True)
        t.start()

    def _pick_source(self):
        a = self.args
        if a.temp_file:
            return lambda: self._from_file(a.temp_file)
        if a.temp_cmd:
            return lambda: self._from_cmd(a.temp_cmd)
        if os.name != 'nt':
            zones = sorted(glob.glob('/sys/class/thermal/thermal_zone*/temp'))
            if zones:
                return lambda: self._from_sysfs(zones)
            try:
                import psutil
                if hasattr(psutil, 'sensors_temperatures'):
                    def from_ps():
                        temps = psutil.sensors_temperatures() or {}
                        for entries in temps.values():
                            if entries:
                                return float(entries[0].current)
                        return None
                    return from_ps
            except Exception:
                pass
            return lambda: None
        try:
            import psutil
            if hasattr(psutil, 'sensors_temperatures'):
                def from_ps():
                    temps = psutil.sensors_temperatures() or {}
                    for entries in temps.values():
                        if entries:
                            return float(entries[0].current)
                    return None
                return from_ps
        except Exception:
            pass
        ps = ('$t=(Get-CimInstance -Namespace root/wmi -ClassName MSAcpi_ThermalZoneTemperature '
              '-ErrorAction SilentlyContinue | Select-Object -First 1 -ExpandProperty CurrentTemperature); '
              'if ($t) { [math]::Round(($t/10)-273.15, 2) }')
        return lambda: self._from_cmd('powershell -NoProfile -Command "' + ps + '"')

    @staticmethod
    def _parse(text):
        m = re.search(r'[-+]?\d+(?:[.,]\d+)?', text)
        return float(m.group(0).replace(',', '.')) if m else None

    def _from_file(self, path):
        try:
            return self._parse(open(path, encoding='utf-8', errors='replace').read())
        except Exception:
            return None

    def _from_cmd(self, cmd):
        try:
            out = subprocess.check_output(cmd, shell=True, timeout=3, stderr=subprocess.DEVNULL)
            return self._parse(out.decode('utf-8', 'replace'))
        except Exception:
            return None

    def _from_sysfs(self, zones):
        for p in zones:
            try:
                v = float(open(p).read().strip())
                return v / 1000.0 if v > 200 else v
            except Exception:
                pass
        return None

    def _sample_once(self):
        v = self.source()
        if v is not None:
            with self.lock:
                self.value = v
        return v

    def _loop(self):
        while not self.stop:
            time.sleep(self.args.temp_interval)
            try:
                self._sample_once()
            except Exception:
                pass

    def read(self):
        with self.lock:
            return self.value


class AudioSource:
    def __init__(self, args, fps):
        self.args = args
        self.fps = fps
        self.sd_stream = None
        self.mic_level = 0.0
        self.lock = threading.Lock()
        if args.wav:
            self.wav = wave.open(args.wav, 'rb')
            self.ch = self.wav.getnchannels()
            self.width = self.wav.getsampwidth()
            self.rate = self.wav.getframerate()
            self.isfile = True
            if self.width not in (1, 2):
                raise SystemExit('--wav supports 8-bit or 16-bit PCM (got sample width %d)' % self.width)
            self.chunk = max(1, int(self.rate / max(1, fps)))
        else:
            try:
                import sounddevice as sd
                import numpy as np
            except Exception as e:
                raise SystemExit('live microphone requires sounddevice+numpy (%s); '
                                 'pass --wav FILE or use --sink cfgd with an external audio meter' % e)
            def cb(indata, frames, time_info, status):
                x = indata[:, 0].astype('float32') / 32768.0
                rms = float(np.sqrt(np.mean(x * x))) if len(x) else 0.0
                with self.lock:
                    self.mic_level = clamp(rms * 2.0)
            self.sd_stream = sd.InputStream(samplerate=16000, channels=1, dtype='int16',
                                            blocksize=800, callback=cb)
            self.sd_stream.start()
            self.isfile = False

    def read(self):
        if not self.isfile:
            with self.lock:
                return self.mic_level
        frames = self.wav.readframes(self.chunk)
        if not frames:
            self.wav.rewind()
            frames = self.wav.readframes(self.chunk)
        if not frames:
            return 0.0
        if self.width == 1:
            vals = [(b - 128) / 128.0 for b in frames]
        else:
            n = len(frames) // 2
            vals = [v / 32768.0 for v in struct.unpack('<%dh' % n, frames[:n * 2])]
        if self.ch > 1:
            # average channels
            stride = self.ch
            vals = [sum(vals[i:i + stride]) / stride for i in range(0, len(vals) - stride + 1, stride)]
        if not vals:
            return 0.0
        rms = math.sqrt(sum(v * v for v in vals) / len(vals))
        return clamp(rms)

    def close(self):
        if self.sd_stream is not None:
            try:
                self.sd_stream.stop()
                self.sd_stream.close()
            except Exception:
                pass
        if getattr(self, 'wav', None) is not None:
            try:
                self.wav.close()
            except Exception:
                pass


# ---------------- sinks ----------------

class CfgdSink:
    def __init__(self, args):
        self.url = args.url.rstrip('/')
        token = args.token
        if not token:
            paths = [args.token_file] if args.token_file else []
            paths += [os.path.join(HERE, '..', 'cfgd', 'token.txt'), 'token.txt']
            for p in paths:
                if p and os.path.exists(p):
                    token = open(p, encoding='utf-8').read().strip()
                    break
        if not token:
            raise SystemExit('cfgd API token not found; pass --token or --token-file')
        self.token = token
        self.last_sent = 0.0

    def send(self, mode, level, now):
        if now - self.last_sent < 0.04:
            return False
        self.last_sent = now
        body = json.dumps({mode: round(level, 4)}).encode()
        req = urllib.request.Request(self.url + '/api/scripts/host', data=body,
                                     headers={'Content-Type': 'application/json',
                                              'X-CFGD-Token': self.token})
        try:
            with urllib.request.urlopen(req, timeout=1.0) as resp:
                resp.read()
            return True
        except Exception as e:
            raise RuntimeError('cfgd host feed failed: %s' % e)

    def close(self):
        pass


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--mode', choices=['cpu', 'temp', 'audio'], required=True)
    ap.add_argument('--sink', choices=['cdc', 'cfgd'], default='cdc')
    ap.add_argument('--fps', type=int, default=30)
    ap.add_argument('--seconds', type=float, default=0.0, help='0 = until Ctrl+C')
    ap.add_argument('--brightness', type=int, default=90)
    ap.add_argument('--port', help='CDC COM port (default auto-detect VID 41E4 PID 211C)')
    ap.add_argument('--layout', help='cfgd profile JSON for CDC layout mapping')
    ap.add_argument('--url', default='http://127.0.0.1:8756', help='cfgd base URL (--sink cfgd)')
    ap.add_argument('--token', help='cfgd API token (default read token.txt)')
    ap.add_argument('--token-file', help='path to cfgd token.txt')
    ap.add_argument('--gain', type=float, default=1.5, help='audio sensitivity multiplier')
    ap.add_argument('--wav', help='loop this 8/16-bit PCM WAV file (audio mode)')
    ap.add_argument('--temp-file', help='file containing temperature in Celsius')
    ap.add_argument('--temp-cmd', help='shell command printing temperature in Celsius')
    ap.add_argument('--temp-interval', type=float, default=1.5)
    ap.add_argument('--min-temp', type=float, default=30.0)
    ap.add_argument('--max-temp', type=float, default=85.0)
    args = ap.parse_args()
    fps = max(1, min(240, args.fps))
    brightness = max(0, min(100, args.brightness))

    provider = None
    keys = None
    link = None
    sink = None
    sink_cfgd = None
    before = None
    if args.mode == 'cpu':
        provider = CPULoad()
    elif args.mode == 'temp':
        provider = TempMonitor(args)
    else:
        provider = AudioSource(args, fps)

    try:
        if args.sink == 'cfgd':
            sink_cfgd = CfgdSink(args)
        else:
            from cdc_cli import CdcLink, REQ_HOST_FRAME
            keys = load_layout(args.layout)
            link = CdcLink(args.port)
            before = link.status()
        period = 1.0 / fps
        t0 = time.perf_counter()
        next_t = t0
        sent = 0
        interrupted = False
        try:
            while args.seconds <= 0 or (time.perf_counter() - t0) < args.seconds:
                now = time.perf_counter()
                t = now - t0
                if args.mode == 'temp':
                    raw = provider.read()
                    level = clamp((raw - args.min_temp) / max(1e-6, args.max_temp - args.min_temp)) if raw is not None else 0.0
                elif args.mode == 'audio':
                    level = clamp(provider.read() * args.gain)
                else:
                    level = provider.read(now)
                if args.sink == 'cfgd':
                    sink_cfgd.send(args.mode, level, now)
                else:
                    link.send_frame(REQ_HOST_FRAME, render_frame(keys, level, t, args.mode, brightness))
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
        if args.sink == 'cfgd':
            summary = {'mode': args.mode, 'sink': 'cfgd', 'seconds': round(elapsed, 3),
                       'interrupted': interrupted}
        else:
            after = link.status()
            frames = after['host_frames'] - before['host_frames']
            summary = {'mode': args.mode, 'sink': 'cdc', 'fps_target': fps,
                       'frames_sent': sent, 'measured_fps': round(sent / elapsed, 1),
                       'seconds': round(elapsed, 3), 'host_frames_applied': frames,
                       'host_live_active': after['host_live'], 'interrupted': interrupted}
        print(json.dumps(summary))
        return 0
    finally:
        if provider is not None and hasattr(provider, 'close'):
            provider.close()
        if provider is not None and hasattr(provider, 'stop'):
            provider.stop = True
        if sink_cfgd is not None:
            sink_cfgd.close()
        if link is not None:
            link.close()


if __name__ == '__main__':
    sys.exit(main())
