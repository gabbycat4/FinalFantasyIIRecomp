/*
 * Final Fantasy II -- widescreen, step 2 (Dec 24 2026): RECORD AND PROVE.
 * Plan: ~/Projects/FF2_widescreen_plan.txt (sections 2a and 8).
 *
 * The wide picture of towns and caves will take its sides from the game's map in WRAM. With
 * FF2_WIDE_CHECK=1 this file proves that map on every field: BG1's part of the 256 px the game shows is
 * rebuilt from it and compared, tile word by tile word, with video memory. Main thread, guest idle.
 * Off by default; nothing on the screen changes and no guest state is written.
 *
 * A field counts as
 *   now       the map in memory as it is now rebuilds the picture,
 *   proven    only the last map that was right does (Mystic Quest: at a door memory already holds the next map),
 *   WRONG     neither, but most tiles agree,
 *   other     neither, by far (another kind of screen).
 * The first field of every WRONG / other stretch is saved with FF2_PPUDUMP on, for offline work.
 */
#include "ff2_wide.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common_rtl.h"            /* g_ram */

void Ff2Wide_Capture(Ff2Map *m)
{
    memcpy(m->tiles, g_ram + 0x15C71, sizeof m->tiles);
    memcpy(m->words, g_ram + 0x14800, sizeof m->words);
    /* 11 bits: left of the map's edge the game stores 2048 - n (moon map: 2016 = -32) */
    m->x = (((g_ram[0x65A] | g_ram[0x65B] << 8) + 1024) & 2047) - 1024;
    m->y = (((g_ram[0x65C] | g_ram[0x65D] << 8) + 1024) & 2047) - 1024;
    m->kind = g_ram[0x1700];
    m->number = g_ram[0x1702];
}

uint16_t Ff2Wide_TileWord(const Ff2Map *m, int X, int Y, int c)
{
    const unsigned id = m->tiles[((unsigned)(Y & 63) << 8) | (unsigned)(X & 255)] & 0x7f;
    const uint8_t *w = &m->words[256 * c + 2 * id];
    return (uint16_t)(w[0] | w[1] << 8);
}

/* ---- the check ---------------------------------------------------------------------- */
typedef struct { int n, bad, x0, y0, x1, y1; uint16_t want, have; } Result;
enum { kNow, kProven, kWrong, kOther, kClasses };
static const char *const kName[kClasses] = {"right", "right with the last proven map", "WRONG", "another screen"};

static int s_on = -1, s_lines;
static unsigned s_frame = ~0u;
static Ff2Map s_map, s_good;
static int s_good_ok, s_good_hs, s_good_vs;    /* scroll registers that belong to s_good.x / .y */
static int s_class = -1;
static unsigned s_from;
static unsigned long long s_n[kClasses], s_battle, s_split, s_off0, s_off2, s_off16, s_offmore;
static unsigned s_longest_proven;
static uint8_t s_maps[256];

static uint16_t VWord(const Ff2Field *f, unsigned sc, int tx, int ty)
{
    const unsigned wide = sc & 1;
    const unsigned a = ((sc & 0xfcu) << 8) + ((ty & 32) && (sc & 2) ? (wide ? 0x800u : 0x400u) : 0) +
                       ((tx & 32) && wide ? 0x400u : 0) + (unsigned)(ty & 31) * 32 + (unsigned)(tx & 31);
    return f->vram[a & 0x7fff];
}

/* px, py: map position of the screen's left edge / of register line 0 (picture row y shows py + y + 1) */
static Result Compare(const Ff2Field *f, const Ff2Map *m, unsigned sc, int hs, int vs, int px, int py, int ya, int yb)
{
    Result r = {0, 0, 99, 99, -1, -1, 0, 0};
    if ((hs ^ px) & 7 || (vs ^ py) & 7) { r.n = r.bad = 1; return r; }
    const int ex = (px - hs) >> 3, ey = (py - vs) >> 3;
    for (int ty = (vs + 1 + ya) >> 3; ty <= (vs + 1 + yb) >> 3; ty++)
        for (int tx = hs >> 3; tx <= (hs + 255) >> 3; tx++) {
            const int mx = tx + ex, my = ty + ey;
            const uint16_t want = Ff2Wide_TileWord(m, mx >> 1, my >> 1, (my & 1) * 2 + (mx & 1));
            const uint16_t have = VWord(f, sc, tx, ty);
            r.n++;
            if (want == have) continue;
            const int cx = tx - (hs >> 3), cy = ty - ((vs + 1) >> 3);
            if (!r.bad++) { r.want = want; r.have = have; }
            if (cx < r.x0) r.x0 = cx;
            if (cx > r.x1) r.x1 = cx;
            if (cy < r.y0) r.y0 = cy;
            if (cy > r.y1) r.y1 = cy;
        }
    return r;
}

static int Near(int d, int mod) { d &= mod - 1; return d >= mod / 2 ? d - mod : d; }

int Ff2Wide_Locate(const Ff2Field *f, const Ff2Map *now, int hs, int vs, Ff2View *v)
{
    static Ff2Map good;
    static int ok, ghs, gvs;
    int ya = -1, yb = -1;
    for (int y = 0; y < FF2_FIELD_LINES; y++)
        if (!(f->lines[y][0] & 0x80)) { if (ya < 0) ya = y; yb = y; }
    if (ya < 0 || (now->kind != 3 && !ok)) return 0;       /* (leaving a town: the game already says "world map" behind the curtain) */
    const unsigned sc = f->lines[ya][4];
    hs &= 0x3ff; vs &= 0x3ff;
    v->map = now;
    v->x = now->x + Near(hs - now->x, 512);
    v->y = now->y + Near(vs - now->y, 256);
    Result r = {1, 1 << 20, 0, 0, 0, 0, 0, 0};
    if (now->kind == 3) r = Compare(f, now, sc, hs, vs, v->x, v->y, ya, yb);
    v->bad = r.bad;
    int n = r.n;
    if (!r.bad) { good = *now; good.x = v->x; good.y = v->y; ghs = hs; gvs = vs; ok = 1; return 1; }
    if (ok) {
        const int gx = good.x + Near(hs - ghs, 512), gy = good.y + Near(vs - gvs, 256);
        const Result g = Compare(f, &good, sc, hs, vs, gx, gy, ya, yb);
        if (g.n > 1 && g.bad < r.bad) {
            good.x = gx; good.y = gy; ghs = hs; gvs = vs;
            v->map = &good; v->x = gx; v->y = gy; v->bad = g.bad; n = g.n;
        }
    }
    return v->bad * 8 < n;
}

static void EndClass(unsigned frame)
{
    if (s_class == kProven && frame - s_from > s_longest_proven) s_longest_proven = frame - s_from;
    if (s_class > kNow && s_lines < 400) {
        fprintf(stderr, "[ff2_wide] ... %s for %u fields\n", kName[s_class], frame - s_from);
        s_lines++;
    }
}

static void Report(void)
{
    EndClass(s_frame + 1);
    int maps = 0;
    for (int i = 0; i < 256; i++) maps += s_maps[i];
    fprintf(stderr, "[ff2_wide] town / dungeon fields (BG1 rebuilt from the game's map): %llu right, %llu right with the last "
                    "proven map (longest %u fields), %llu WRONG, %llu another screen; %d different maps\n",
            s_n[kNow], s_n[kProven], s_longest_proven, s_n[kWrong], s_n[kOther], maps);
    fprintf(stderr, "[ff2_wide] $065A / $065C against the picture's scroll: equal %llu, 1-2 px %llu, 3-16 px %llu, more %llu; "
                    "not looked at: battles %llu, split scroll %llu\n",
            s_off0, s_off2, s_off16, s_offmore, s_battle, s_split);
}

void Ff2Wide_Check(const Ff2Field *f)
{
    if (s_on < 0) {
        const char *e = getenv("FF2_WIDE_CHECK");
        s_on = e && *e && strcmp(e, "0");
        if (s_on) {
            atexit(Report);
            fprintf(stderr, "[ff2_wide] map check ON: every town field is rebuilt from the game's map (nothing on screen changes)\n");
        }
    }
    if (!s_on || !f || f->frame == s_frame) return;
    s_frame = f->frame;
    if (!f->visible_lines || g_ram[0x1700] != 3) return;
    int ya = -1, yb = -1, split = 0;
    for (int y = 0; y < FF2_FIELD_LINES; y++) {
        const uint8_t *l = f->lines[y];
        if (l[0] & 0x80) continue;
        if (ya < 0) ya = y;
        split |= memcmp(l + 12, f->lines[ya] + 12, 2) || memcmp(l + 20, f->lines[ya] + 20, 2);
        yb = y;
    }
    if (ya < 0) return;
    const uint8_t *l = f->lines[ya];
    if ((l[2] & 7) != 1 || !(l[56] & 1)) return;             /* menus are mode 0 */
    if (l[56] & 8) { ++s_battle; return; }                   /* battles: TM bit 3 */
    if (split) { ++s_split; return; }
    Ff2Wide_Capture(&s_map);
    const unsigned sc = l[4];
    const int hs = (l[12] | l[13] << 8) & 0x3ff, vs = (l[20] | l[21] << 8) & 0x3ff;
    /* video memory repeats every 512 x 256 px; which repeat it is, $065A / $065C say */
    const int dx = Near(hs - s_map.x, 512), dy = Near(vs - s_map.y, 256);
    const int px = s_map.x + dx, py = s_map.y + dy;
    const Result r = Compare(f, &s_map, sc, hs, vs, px, py, ya, yb);
    int cls, held = -1, gx = 0, gy = 0;
    if (!r.bad) {
        cls = kNow;
        const int off = abs(dx) > abs(dy) ? abs(dx) : abs(dy);
        if (!off) ++s_off0; else if (off <= 2) ++s_off2; else if (off <= 16) ++s_off16; else ++s_offmore;
        s_maps[s_map.number] = 1;
        s_good = s_map; s_good.x = px; s_good.y = py; s_good_hs = hs; s_good_vs = vs; s_good_ok = 1;
    } else {
        if (s_good_ok) {
            gx = s_good.x + Near(hs - s_good_hs, 512); gy = s_good.y + Near(vs - s_good_vs, 256);
            const Result g = Compare(f, &s_good, sc, hs, vs, gx, gy, ya, yb);
            held = g.bad;
            if (g.n == 1) held = -1;
        }
        if (!held) { cls = kProven; s_good.x = gx; s_good.y = gy; s_good_hs = hs; s_good_vs = vs; }
        else cls = r.bad * 2 < r.n || (held > 0 && held * 2 < r.n) ? kWrong : kOther;
    }
    ++s_n[cls];
    if (cls == s_class) return;
    EndClass(f->frame);
    s_class = cls; s_from = f->frame;
    if (cls == kNow) return;
    if (s_lines < 400) {
        fprintf(stderr, "[ff2_wide] field %u map %02x: %s; %d of %d tiles differ (last proven map: %d), columns %d-%d rows %d-%d, "
                        "first: map %04x video %04x; scroll %d,%d memory %d,%d bright %d mosaic %02x\n",
                f->frame, s_map.number, kName[cls], r.bad, r.n, held, r.x0, r.x1, r.y0, r.y1, r.want, r.have,
                hs, vs, s_map.x, s_map.y, l[0] & 15, l[3]);
        s_lines++;
    }
    if (cls >= kWrong) Ff2PpuDump_Save(f);
}
