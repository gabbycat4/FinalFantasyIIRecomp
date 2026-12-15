#!/usr/bin/env python3
"""Group the events of an FF2_FLASH_LOG recording. usage: python3 tools/ff2_flashes.py build-port/flash1.csv [sheet.png]
One line per group: fields, brightness range, number of up/down swings, registers and palettes involved, shakes."""
import csv, struct, sys, zlib, os
rows = list(csv.DictReader(open(sys.argv[1])))
ev, grp = [], []
for i, r in enumerate(rows):
    if i and int(r['thumb']):
        if grp and i - grp[-1] > 20: ev.append(grp); grp = []
        grp.append(i)
if grp: ev.append(grp)
for n, g in enumerate(ev):
    a, b = max(g[0] - 1, 0), g[-1]; R = rows[a:b + 1]; L = [float(r['luma']) for r in R]
    d = [y - x for x, y in zip(L, L[1:]) if abs(y - x) >= 3]; sw = sum(1 for x, y in zip(d, d[1:]) if x * y < 0)
    st = lambda k: '/'.join(sorted({r[k] for r in R})[:6])
    sh = {k: len({r[k] for r in R}) for k in ('h1', 'v1', 'h2', 'v2')}
    pal = 0
    for r in R[1:]: pal |= int(r['palettes'], 16)
    print(f"{n:3d} frame {R[0]['frame']}-{R[-1]['frame']} battle {st('battle')} mode {st('mode')} luma {min(L):.0f}..{max(L):.0f} "
          f"swings {sw} white {max(float(r['white']) for r in R):.2f} ini {st('inidisp')} math {st('cgadsub')} fix {st('fixcol')} "
          f"mosaic {st('mosaic')} palettes {pal:04x} scroll values {sh} quake {st('quake')}")
if len(sys.argv) > 2:
    W, H = 64, 56; b = open(sys.argv[1] + '.thumbs', 'rb').read(); S = 4 + W * H * 3
    T = [b[i:i + S] for i in range(0, len(b) - S + 1, S)][:600]; C = 20
    rowsn = (len(T) + C - 1) // C; img = bytearray(rowsn * H * C * W * 3)
    for k, t in enumerate(T):
        for y in range(H):
            o = ((k // C * H + y) * C * W + k % C * W) * 3; img[o:o + W * 3] = t[4 + y * W * 3:4 + (y + 1) * W * 3]
    raw = b''.join(b'\0' + bytes(img[y * C * W * 3:(y + 1) * C * W * 3]) for y in range(rowsn * H))
    c = lambda t, d: struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d))
    open(sys.argv[2], 'wb').write(b'\x89PNG\r\n\x1a\n' + c(b'IHDR', struct.pack('>IIBBBBB', C * W, rowsn * H, 8, 2, 0, 0, 0)) + c(b'IDAT', zlib.compress(raw)) + c(b'IEND', b''))
    print('frames of the sheet, left to right:', [struct.unpack_from('<I', t)[0] for t in T][:60], '...')
