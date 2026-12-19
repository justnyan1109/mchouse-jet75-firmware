#!/usr/bin/env python3
"""Turn the linked raw image into the OTA image for tools/glw_flash.py.

Layout comes from the board profile boards/<board>/board.h (BOARD_* numeric macros):
  - app code+data: BOARD_APP_BASE .. BOARD_IMAGE_CODE_MAX
  - info page:     BOARD_IMAGE_INFO_PAGE (BOARD_IMAGE_INFO_LEN bytes, copied from the stock image)
  - flag chunk:    BOARD_BOOTFLAG_PAGE (BOARD_IMAGE_FLAG_CHUNK_LEN bytes); byte0 = BOARD_BOOTFLAG_BYTE
                   (bit0 = 0 -> native bootloader boots our app after succRom; bit0 = 1 -> Upgrader)
  - total image length: BOARD_BOOTFLAG_PAGE - BOARD_APP_BASE + BOARD_IMAGE_FLAG_CHUNK_LEN

Alongside the full Upgrader image, mkimage writes a compact self-OTA package
(<output without .bin>.ota, magic "J75O" v1): 16-byte header
  "J75O" u32 | version u16=1 | header_size u16=16 | raw_len u32 | raw_crc32 u32
followed by raw_len bytes of the linked raw code. It is used by tools/ota_cli.py and
cfgd POST /api/ota; the firmware stages it in free flash and applies it via a RAM
routine. When raw_len exceeds BOARD_OTA_STAGE_MAX, only the full .bin is produced.

The stock V1.16 update image is NOT redistributed: put your own copy at
firmware/stock/update_jet75II.bin or pass --stock PATH (or STOCK_IMAGE env).
The info page copied from it is required for a production image; without it a
warning is printed (fine for CI/compile-only checks).
"""
import hashlib, os, re, struct, sys, zlib

HERE = os.path.dirname(os.path.abspath(__file__))
DEFAULT_STOCK = os.path.normpath(os.path.join(HERE, '..', 'stock', 'update_jet75II.bin'))
STOCK_V116_SHA256 = '5f2d85621ef24b38858bebf8797361309885c4b987aba4e84e0abd533bed7a4a'
STOCK_V116_SIZE = 147712


def atomic_write(path, data):
    tmp = path + '.tmp'
    with open(tmp, 'wb') as f:
        f.write(data)
    os.replace(tmp, path)


def parse_board_header(path):
    vals = {}
    for line in open(path, encoding='utf-8', errors='replace'):
        m = re.match(r'^\s*#define\s+(BOARD_[A-Z0-9_]+)\s+(.+?)\s*(?:/\*.*)?$', line)
        if not m:
            continue
        name, val = m.group(1), m.group(2).strip()
        if name.endswith('_LEN') or name in ('BOARD_BOOTFLAG_BYTE',):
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
    args = list(sys.argv[1:])
    board = os.path.join(HERE, '..', 'boards', 'jet75ii', 'board.h')
    stock = os.environ.get('STOCK_IMAGE', DEFAULT_STOCK)
    allow_other_stock = False
    i = 0
    while i < len(args):
        if args[i] == '--board':
            if i + 1 >= len(args):
                raise SystemExit('mkimage: --board requires a path')
            board = args[i + 1]; del args[i:i + 2]
        elif args[i] == '--stock':
            if i + 1 >= len(args):
                raise SystemExit('mkimage: --stock requires a path')
            stock = args[i + 1]; del args[i:i + 2]
        elif args[i] == '--allow-other-stock':
            allow_other_stock = True; del args[i]
        else:
            i += 1
    if len(args) != 2:
        print(__doc__)
        return 2
    src, dst = args[0], args[1]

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
        print('ERROR: BOARD_IMAGE_CODE_MAX 0x%X != flag offset 0x%X' % (code_max, flag_off))
        return 2
    if flag_byte & 1:
        print('ERROR: BOARD_BOOTFLAG_BYTE 0x%02X has bit0 set (would boot into Upgrader)' % flag_byte)
        return 2

    if not os.path.isfile(src):
        print('ERROR: raw input %s not found' % src)
        return 2
    with open(src, 'rb') as f:
        raw = f.read()
    if len(raw) == 0:
        print('ERROR: empty raw image %s' % src)
        return 2
    if len(raw) > code_max:
        print('ERROR: firmware code+data %d bytes exceeds 0x%X (would overlap flag page)' % (len(raw), code_max))
        return 2
    img = bytearray(image_len)
    img[0:len(raw)] = raw
    info_copied = False
    if os.path.isfile(stock):
        with open(stock, 'rb') as f:
            st = f.read()
        if len(st) != STOCK_V116_SIZE:
            print('ERROR: stock image %s has size %d (expected V1.16 %d)' % (stock, len(st), STOCK_V116_SIZE))
            return 2
        sha = hashlib.sha256(st).hexdigest()
        if sha != STOCK_V116_SHA256 and not allow_other_stock:
            print('ERROR: stock image SHA-256 %s does not match V1.16 (%s); use --allow-other-stock to override' %
                  (sha, STOCK_V116_SHA256))
            return 2
        if len(st) >= info_off + info_len:
            img[info_off:info_off + info_len] = st[info_off:info_off + info_len]
            info_copied = True
    if not info_copied:
        print('WARN: stock image %s not found/short; info page left zero' % stock)
        print('      (put official V1.16 update_jet75II.bin there or pass --stock PATH for a production image)')
    img[flag_off] = flag_byte
    atomic_write(dst, bytes(img))
    print('mkimage: raw=%d bytes -> image=%d bytes (0x%X), info page @0x%X %s, flag chunk @0x%X = 0x%02X, raw sha256=%s'
          % (len(raw), len(img), len(img), info_off, 'copied' if info_copied else 'ZERO',
             flag_off, flag_byte, hashlib.sha256(raw).hexdigest()[:16]))
    print('mkimage: image sha256=%s' % hashlib.sha256(img).hexdigest())

    ota_path = os.path.splitext(dst)[0] + '.ota'
    stage_max = resolve(b, 'BOARD_OTA_STAGE_MAX') if 'BOARD_OTA_STAGE_MAX' in b else 0
    if stage_max and len(raw) <= stage_max:
        crc = zlib.crc32(raw) & 0xffffffff
        hdr = struct.pack('<4sHHII', b'J75O', 1, 16, len(raw), crc)
        atomic_write(ota_path, hdr + raw)
        print('mkimage: OTA package %s (%d bytes = 16-byte header + %d raw, crc32=0x%08X, stage max=%d)'
              % (ota_path, len(hdr) + len(raw), len(raw), crc, stage_max))
        if stage_max - len(raw) < 4096:
            print('mkimage: WARN OTA budget low: %d bytes free of %d' % (stage_max - len(raw), stage_max))
    else:
        if os.path.exists(ota_path):
            os.remove(ota_path)
        print('mkimage: WARN raw=%d exceeds OTA stage max=%d (or macro missing); .ota not written'
              % (len(raw), stage_max))
    return 0


if __name__ == '__main__':
    sys.exit(main())
