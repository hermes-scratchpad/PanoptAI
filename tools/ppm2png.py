#!/usr/bin/env python3
"""PPM (P6) -> PNG, nur Stdlib (kein PIL/ImageMagick nötig).

Usage: ppm2png.py IN.ppm [OUT.png]
"""
import struct, sys, zlib


def ppm_to_png(src: str, dst: str) -> None:
    data = open(src, 'rb').read()
    pos, toks = 2, []
    while len(toks) < 3:
        while data[pos:pos + 1].isspace():
            pos += 1
        s = pos
        while not data[pos:pos + 1].isspace():
            pos += 1
        toks.append(int(data[s:pos]))
    pos += 1
    w, h, _maxv = toks
    raw = data[pos:pos + w * h * 3]
    if len(raw) < w * h * 3:
        raise SystemExit(f"{src}: zu wenig Pixeldaten ({len(raw)} von {w*h*3})")
    rb = w * 3
    scan = b''.join(b'\x00' + raw[y * rb:(y + 1) * rb] for y in range(h))

    def chunk(typ: bytes, d: bytes) -> bytes:
        c = struct.pack('>I', len(d)) + typ + d
        return c + struct.pack('>I', zlib.crc32(typ + d) & 0xffffffff)

    png = (b'\x89PNG\r\n\x1a\n'
           + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0))
           + chunk(b'IDAT', zlib.compress(scan, 9))
           + chunk(b'IEND', b''))
    open(dst, 'wb').write(png)


if __name__ == '__main__':
    if len(sys.argv) < 2:
        raise SystemExit(__doc__)
    src = sys.argv[1]
    dst = sys.argv[2] if len(sys.argv) > 2 else src.rsplit('.', 1)[0] + '.png'
    ppm_to_png(src, dst)
    print(f"{src} -> {dst}")