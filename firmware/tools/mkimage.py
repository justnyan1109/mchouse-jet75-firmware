#!/usr/bin/env python3
"""Turn the linked raw image into the OTA image for glw_flash.py.

Layout comes from the board profile boards/<board>/board.h (BOARD_* numeric macros):
  - app code+data: BOARD_APP_BASE .. BOARD_IMAGE_CODE_MAX
  - info page:     BOARD_IMAGE_INFO_PAGE (BOARD_IMAGE_INFO_LEN bytes, copied from the stock image)
  - flag chunk:    BOARD_BOOTFLAG_PAGE (BOARD_IMAGE_FLAG_CHUNK_LEN bytes); byte0 = BOARD_BOOTFLAG_BYTE
                   (bit0 = 0 -> native bootloader boots our app after succRom; bit0 = 1 -> Upgrader)
  - total image length: BOARD_BOOTFLAG_PAGE - BOARD_APP_BASE + BOARD_IMAGE_FLAG_CHUNK_LEN
"""
import hashlib, os, re, sys

HERE = os.path.dirname(os.path.abspath(__file__))
DEFAULT_STOCK = os.path.join(HERE, '..', '..', 'jet75', 'update_jet75II.bin')


def parse_board_header(path):
    vals = {}
    for line in open(path, encoding='utf-8', errors='replace'):
        m = re.match(r'^\s*#define\s+(BOARD_[A-Z0-9_]+)\s+(.+?)\s*(?:/\*.*)?$', line)
        if not m:
            continue
        name, val = m.group(1), m.group(2).strip()
        if name.endswith('_LEN') or name in ('BOARD_BOOTFLAG_BYTE',):
            # may reference other macros: resolve simple parenthesised sums later
            vals[name] = val
        elif re.match(r'^(0x[0-9A-Fa-f]+|[0-9]+)[uUlL]*$', val):
            vals[name] = int(re.sub(r'[uUlL]+$', '', val), 0)
    return vals


def resolve(vals, name):
    v = vals[name]
    if isinstance(v, int):
        return v
    expr = v
    for _ in range(8):
        for k, x in vals.items():
            if isinstance(x, int):
                expr = re.sub(r'\b%s\b' % k, str(x), expr)
        # strip C suffix / casts
        expr = re.sub(r'\b(0x[0-9A-Fa-f]+|[0-9]+)[uUlL]+\b', r'\1', expr)
        expr = re.sub(r'\(uint32_t\)|\(unsigned long\)|\(UL\)', '', expr)
        expr = expr.strip()
        while expr.startswith('(') and expr.endswith(')'):
            expr = expr[1:-1].strip()
        try:
            return int(eval(expr, {'__builtins__': {}}, {}))
        except Exception:
            continue
    raise SystemExit('mkimage: cannot resolve %s = %r' % (name, v))


def main():
    args = [a for a in sys.argv[1:]]
    board = os.path.join(HERE, '..', 'boards', 'jet75ii', 'board.h')
    while '--board' in args:
        i = args.index('--board')
        board = args[i + 1]
        del args[i:i + 2]
    if len(args) < 2:
        print(__doc__)
        return 2
    src, dst = args[0], args[1]
    stock = args[2] if len(args) > 2 else DEFAULT_STOCK

    b = parse_board_header(board)
    app_base = resolve(b, 'BOARD_APP_BASE')
    info_page = resolve(b, 'BOARD_IMAGE_INFO_PAGE')
    info_len = resolve(b, 'BOARD_IMAGE_INFO_LEN')
    flag_page = resolve(b, 'BOARD_BOOTFLAG_PAGE')
    flag_len = resolve(b, 'BOARD_IMAGE_FLAG_CHUNK_LEN')
    flag_byte = resolve(b, 'BOARD_BOOTFLAG_BYTE')
    code_max = resolve(b, 'BOARD_IMAGE_CODE_MAX')
    info_off = info_page - app_base
    flag_off = flag_page - app_base
    image_len = flag_off + flag_len
    if code_max != flag_off:
        print('WARN: BOARD_IMAGE_CODE_MAX 0x%X != flag offset 0x%X' % (code_max, flag_off))

    raw = open(src, 'rb').read()
    if len(raw) > code_max:
        print('ERROR: firmware code+data %d bytes exceeds 0x%X (would overlap flag page)' % (len(raw), code_max))
        return 2
    img = bytearray(image_len)
    img[0:len(raw)] = raw
    if os.path.isfile(stock) and len(open(stock, 'rb').read()) >= info_off + info_len:
        st = open(stock, 'rb').read()
        img[info_off:info_off + info_len] = st[info_off:info_off + info_len]
    else:
        print('WARN: stock image %s not found/short; info page left zero' % stock)
    img[flag_off] = flag_byte
    open(dst, 'wb').write(img)
    print('mkimage: raw=%d bytes -> image=%d bytes (0x%X), info page @0x%X copied, flag chunk @0x%X = 0x%02X, raw sha256=%s'
          % (len(raw), len(img), len(img), info_off, flag_off, flag_byte, hashlib.sha256(raw).hexdigest()[:16]))
    print('mkimage: image sha256=%s' % hashlib.sha256(img).hexdigest())
    return 0


if __name__ == '__main__':
    sys.exit(main())
