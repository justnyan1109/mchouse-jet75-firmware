#!/usr/bin/env python3
"""Example mini-script using the cfgd HTTP API (standard library only).

Usage:
  python mini_script.py status [--port 8756]
  python mini_script.py ping [00112233]
  python mini_script.py read 0x08005000 16
  python mini_script.py write-raw 1 00
  python mini_script.py reboot
  python mini_script.py enter-boot
"""
import json, sys, urllib.request, urllib.error


def call(base, method, path, body=None):
    data = None if body is None else json.dumps(body).encode()
    req = urllib.request.Request(base + path, data=data, method=method,
                                 headers={'Content-Type': 'application/json'})
    try:
        with urllib.request.urlopen(req, timeout=10) as r:
            return r.status, json.loads(r.read().decode())
    except urllib.error.HTTPError as e:
        try:
            return e.code, json.loads(e.read().decode())
        except Exception:
            return e.code, {'ok': False, 'error': str(e)}


def main():
    args = [a for a in sys.argv[1:]]
    port = 8756
    if '--port' in args:
        i = args.index('--port')
        port = int(args[i + 1])
        del args[i:i + 2]
    if not args:
        print(__doc__)
        return 2
    base = 'http://127.0.0.1:%d' % port
    cmd = args[0]
    if cmd == 'status':
        code, j = call(base, 'GET', '/api/status')
        d = j.get('device', {})
        print('HTTP %d: profile=%s state=%s info=%r bootflag=%s' % (
            code, j.get('profile', {}).get('id'), d.get('state'), d.get('info'), d.get('bootflag')))
    elif cmd == 'ping':
        code, j = call(base, 'POST', '/api/ping', {'data': args[1] if len(args) > 1 else '0011223344556677'})
        print('HTTP %d: %s' % (code, json.dumps(j, ensure_ascii=False)))
    elif cmd == 'read':
        addr = args[1] if len(args) > 1 else '0x08005000'
        ln = int(args[2]) if len(args) > 2 else 16
        code, j = call(base, 'POST', '/api/read', {'addr': addr, 'len': ln})
        print('HTTP %d: %s' % (code, json.dumps(j)))
    elif cmd == 'write-raw':
        c = int(args[1], 0)
        data = args[2] if len(args) > 2 else ''
        code, j = call(base, 'POST', '/api/raw', {'cmd': c, 'data': data})
        print('HTTP %d: %s' % (code, json.dumps(j)))
    elif cmd == 'reboot':
        print(call(base, 'POST', '/api/reboot', {}))
    elif cmd == 'enter-boot':
        print(call(base, 'POST', '/api/enter_boot', {}))
    else:
        print('unknown command', cmd)
        return 2
    return 0


if __name__ == '__main__':
    sys.exit(main())
