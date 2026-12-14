#!/usr/bin/env python3
"""Phase 2 widescreen/battle/Mode 7 questions from FF2_PPUDUMP folders (FFMQPPU1 v2).
usage: python3 tools/ff2_dumpinfo.py <dumpdir>"""
import struct, sys, glob
from collections import Counter
LB, NL = 64, 224
def load(fn):
    b = open(fn, 'rb').read()
    assert b[:8] == b'FFMQPPU1'
    ver, frame, lb, nl = struct.unpack_from('<4I', b, 8)
    o = 24; lines = [b[o + i*lb:o + (i+1)*lb] for i in range(nl)]; o += lb*nl
    o += 512 + 512 + 32 + 1
    vram = struct.unpack_from('<32768H', b, o)
    return frame, lines, vram
def u16(l, o): return struct.unpack_from('<H', l, o)[0]
def s16(l, o): return struct.unpack_from('<h', l, o)[0]
prev = None
for fn in sorted(glob.glob(sys.argv[1] + '/*.ppu')):
    frame, L, vram = load(fn)
    vis = [l for l in L if not (l[0] & 0x80)]
    if not vis: prev = None; continue
    l = vis[len(vis)//2]; mode = l[2] & 7
    key = (mode, l[56])
    out = f"{frame:6d} m{mode} TM{l[56]:02x} TS{l[57]:02x} cgwsel{l[61]:02x} cgadsub{l[60]:02x} mos{l[3]:02x} win{l[58]:02x}/{l[59]:02x}"
    if mode == 7:
        mats = Counter(tuple(s16(x, 28 + 2*i) for i in range(4)) for x in vis)
        out += f" m7sel{l[10]:02x} matrices/field {len(mats)} first {list(mats)[0]} XY {s16(l,36)},{s16(l,38)} HV {u16(l,40)},{u16(l,42)}"
    else:
        sc = [l[4+i] for i in range(3)]
        out += " sc " + " ".join(f"BG{i+1}@{(s>>2)*0x400:04x}w{'64' if s&1 else '32'}x{'64' if s&2 else '32'}" for i, s in enumerate(sc))
        out += " scroll " + " ".join(f"{u16(l,12+2*i)},{u16(l,20+2*i)}" for i in range(3))
        if prev and prev[0] == key:
            ch = []
            for i in range(2):
                s = sc[i]; base = (s >> 2) * 0x400; n = 0x400 * (1 + (s & 1)) * (1 + ((s >> 1) & 1))
                ch.append(sum(1 for a in range(base, min(base+n, 0x8000)) if vram[a] != prev[1][a]))
            out += f" | tilemap words changed since last dump BG1 {ch[0]} BG2 {ch[1]}"
    print(out)
    prev = (key, vram)
