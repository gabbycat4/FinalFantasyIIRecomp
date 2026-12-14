#!/usr/bin/env python3
"""Read an FFMQ_MOTION recording (src/ff2_motion.c) and report how the game moves.

usage: python3 tools/ff2_motion.py build-port/motion.bin [first_frame last_frame]

Reports
  1. scenes: runs of fields with the same BG mode / layers on
  2. per layer: how often the scroll changes (every field? every 2nd?), by how many
     pixels, and whether the field uses per-line scroll splits (HDMA)
  3. WRAM words that move exactly with a layer's scroll (camera candidates) and
     words that tick once per field / per step (tick candidates)
"""
import struct
import sys
from collections import Counter, defaultdict

LINES, WRAM, OAM = 225, 0x2000, 544


def load(path):
    data = open(path, "rb").read()
    assert data[:8] == b"FFMQMOT1", "not an FFMQ motion file"
    size = struct.unpack_from("<I", data, 12)[0]
    recs = []
    for off in range(16, len(data) - size + 1, size):
        r = data[off:off + size]
        f = {}
        f["frame"] = struct.unpack_from("<I", r, 0)[0]
        f["ini"], f["mode"], f["tm"], f["ts"], f["m7sel"], f["cgwsel"], f["cgadsub"], _ = r[4:12]
        f["h"] = struct.unpack_from("<4H", r, 12)
        f["v"] = struct.unpack_from("<4H", r, 20)
        f["m7"] = struct.unpack_from("<8H", r, 28)
        o = 44
        lh = struct.unpack_from("<%dH" % (LINES * 4), r, o); o += LINES * 8
        lv = struct.unpack_from("<%dH" % (LINES * 4), r, o); o += LINES * 8
        f["lh"] = [lh[y * 4:(y + 1) * 4] for y in range(LINES)]
        f["lv"] = [lv[y * 4:(y + 1) * 4] for y in range(LINES)]
        f["wram"] = r[o:o + WRAM]; o += WRAM
        f["oam"] = r[o:o + OAM]
        recs.append(f)
    return recs


def sdelta(a, b, mod=1024):
    d = (b - a) % mod
    return d - mod if d > mod // 2 else d


def scenes(recs):
    out, start = [], 0
    key = lambda f: (f["mode"] & 0x0f, f["tm"])
    for i in range(1, len(recs) + 1):
        if i == len(recs) or key(recs[i]) != key(recs[start]):
            out.append((recs[start]["frame"], recs[i - 1]["frame"], key(recs[start])))
            start = i
    return out


def layer_report(recs, layer, name):
    # Use the scroll the MIDDLE line (112) was drawn with: robust to top/bottom splits.
    hs = [f["lh"][112][layer] for f in recs]
    vs = [f["lv"][112][layer] for f in recs]
    moves = [(sdelta(hs[i - 1], hs[i]), sdelta(vs[i - 1], vs[i])) for i in range(1, len(recs))]
    moving = [i for i, m in enumerate(moves) if m != (0, 0)]
    print(f"  {name}: fields that moved {len(moving)}/{len(moves)}")
    if not moving:
        return
    gaps = Counter(moving[i] - moving[i - 1] for i in range(1, len(moving)))
    steps = Counter(moves[i] for i in moving)
    print(f"    fields between moves: {dict(gaps.most_common(6))}")
    print(f"    move (dx,dy) per moving field: {dict(steps.most_common(8))}")
    split = sum(1 for f in recs if len({tuple((f['lh'][y][layer], f['lv'][y][layer])) for y in range(LINES)}) > 1)
    print(f"    fields with per-line scroll splits on this layer: {split}/{len(recs)}")


def camera_candidates(recs, layer):
    hs = [f["lh"][112][layer] for f in recs]
    vs = [f["lv"][112][layer] for f in recs]
    dh = [sdelta(hs[i - 1], hs[i]) for i in range(1, len(recs))]
    dv = [sdelta(vs[i - 1], vs[i]) for i in range(1, len(recs))]
    if not any(dh) and not any(dv):
        return
    for axis, d in (("x", dh), ("y", dv)):
        if not any(d):
            continue
        best = []
        for a in range(0, WRAM - 1, 1):
            w = [recs[i]["wram"][a] | recs[i]["wram"][a + 1] << 8 for i in range(len(recs))]
            wd = [sdelta(w[i - 1], w[i], 65536) for i in range(1, len(recs))]
            for lag in (0, 1, 2):
                same = sum(1 for i in range(lag, len(d)) if d[i] and wd[i - lag] == d[i])
                anyw = sum(1 for x in wd if x)
                if same >= max(3, sum(1 for x in d if x) * 0.8) and anyw <= sum(1 for x in d if x) * 1.5:
                    best.append((same, a, lag))
        best.sort(reverse=True)
        print(f"    WRAM words moving with BG{layer + 1} {axis} (matches, $addr, lag fields): "
              + ", ".join(f"{s}@${a:04X}+{l}" for s, a, l in best[:8]))


def main():
    recs = load(sys.argv[1])
    if len(sys.argv) >= 4:
        lo, hi = int(sys.argv[2]), int(sys.argv[3])
        recs = [f for f in recs if lo <= f["frame"] <= hi]
    print(f"{len(recs)} fields, frames {recs[0]['frame']}..{recs[-1]['frame']}")
    print("scenes (first..last frame, (BG mode, TM)):")
    for a, b, k in scenes(recs):
        if b - a >= 10:
            print(f"  {a}..{b}  mode {k[0] & 7}{' +BG3prio' if k[0] & 8 else ''}  TM ${k[1]:02X}  ({b - a + 1} fields)")
    for a, b, k in scenes(recs):
        if b - a < 60:
            continue
        part = [f for f in recs if a <= f["frame"] <= b]
        print(f"\n== scene {a}..{b} mode {k[0] & 7} TM ${k[1]:02X}")
        for layer in range(3):
            if k[1] & (1 << layer):
                layer_report(part, layer, f"BG{layer + 1}")
                camera_candidates(part, layer)


if __name__ == "__main__":
    main()
