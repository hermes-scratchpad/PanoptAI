#!/usr/bin/env python3
"""BMP (24/32-Bit, BI_RGB/BI_BITFIELDS) -> PNG, nur Python-Stdlib.

SDL_SaveBMP() (Wrapper SaveScreenshot) schreibt 24- oder 32-Bit-BMPs
(Zeilen bottom-up, BGR(A)-Bytes pro Pixel). Ausgabe: PNG (RGB) für die
Bildbetrachtung (vision_analyze).

Usage: bmp2png.py quelle.bmp [ziel.png]
"""
import struct
import sys
import zlib
from pathlib import Path


def bmp_to_rgb_rows(data: bytes):
    if data[:2] != b'BM':
        raise ValueError('keine BMP-Datei (fehlende BM-Magie)')
    data_off = struct.unpack_from('<I', data, 10)[0]
    width, height = struct.unpack_from('<ii', data, 18)[0:2]
    bpp = struct.unpack_from('<H', data, 28)[0]
    comp = struct.unpack_from('<I', data, 30)[0]
    if bpp not in (24, 32) or comp not in (0, 3):
        raise ValueError(f'nicht unterstütztes BMP (comp={comp}, bpp={bpp})')
    if comp == 3:
        # BI_BITFIELDS: Farbmasken hinter dem DIB-Header (V4/V5, Offset 54/58/62)
        rmask = struct.unpack_from('<I', data, 54)[0]
        gmask = struct.unpack_from('<I', data, 58)[0]
        bmask = struct.unpack_from('<I', data, 62)[0]

        def byte_of(m: int) -> int:
            # saubere 8-Bit-Maske der Form 0xFF << k erwartet
            k = m.bit_length() - 8 if m else -1
            if k < 0 or m != (0xFF << k):
                raise ValueError(f'unerwartete Farbmaske {m:#010x}')
            return k // 8

        rb, gb, bb = byte_of(rmask), byte_of(gmask), byte_of(bmask)
    else:
        # BI_RGB: 24bpp = B,G,R-Bytes; 32bpp = B,G,R,X
        rb, gb, bb = 2, 1, 0
    top_down = height < 0
    height = abs(height)
    stride = (width * (bpp // 8) + 3) & ~3
    ch = bpp // 8
    rows = []
    for y in range(height):
        sy = y if top_down else height - 1 - y
        off = data_off + sy * stride
        row = data[off:off + width * ch]
        out = bytearray(width * 3)
        # BMP speichert BGR(A); PNG braucht RGB (Alpha ignorieren -
        # Spiel-Screenshots sind deckend)
        out[0::3] = row[rb::ch]  # R
        out[1::3] = row[gb::ch]  # G
        out[2::3] = row[bb::ch]  # B
        rows.append(bytes(out))
    return width, height, rows


def write_png(path: Path, width: int, height: int, rows) -> None:
    raw = b''.join(b'\x00' + r for r in rows)  # pro Zeile Filter 0 (None)

    def chunk(tag: bytes, payload: bytes) -> bytes:
        body = tag + payload
        return (struct.pack('>I', len(payload)) + body
                + struct.pack('>I', zlib.crc32(body) & 0xFFFFFFFF))

    png = (b'\x89PNG\r\n\x1a\n'
           + chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 2, 0, 0, 0))
           + chunk(b'IDAT', zlib.compress(raw, 6))
           + chunk(b'IEND', b''))
    path.write_bytes(png)


def main() -> int:
    if len(sys.argv) < 2:
        print(__doc__, file=sys.stderr)
        return 1
    src = Path(sys.argv[1])
    dst = Path(sys.argv[2]) if len(sys.argv) > 2 else src.with_suffix('.png')
    width, height, rows = bmp_to_rgb_rows(src.read_bytes())
    write_png(dst, width, height, rows)
    print(f'{src} -> {dst} ({width}x{height})')
    return 0


if __name__ == '__main__':
    sys.exit(main())