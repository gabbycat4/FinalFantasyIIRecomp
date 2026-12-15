/*
 * Final Fantasy II -- flash and shake recorder (Dec 15 2026; measurement only, changes nothing).
 *
 * FF2_FLASH_LOG=<file>: one CSV line per field with what can make a flash or a shake: the picture's
 * mean brightness, its share of near-white pixels, how much it changed, the brightness / colour math /
 * fixed colour / mosaic registers, which of the 16 palettes changed, and the scroll of BG1-3. When the
 * picture jumps (mean brightness by 6 or more of 255, or a third of the pixels by a lot) or a
 * background shakes, a 64 x 56 picture of the field before and of the field goes to <file>.thumbs (u32
 * frame, then RGB; at most 3000). tools/ff2_flashes.py reads both. Needs the GPU layers (the capture).
 */
#include "ff2_flashlog.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common_rtl.h"     /* g_ram */

enum { TW = 64, TH = 56, MAXTHUMBS = 3000 };
static FILE *s_csv, *s_thumbs;
static int s_checked, s_nthumbs;
static uint8_t s_prev[112][128][3], s_cur[112][128][3];
static unsigned s_prev_frame, s_saved_frame = ~0u;
static int s_have;
static uint16_t s_cg[256];

static unsigned g16(const uint8_t *p) { return p[0] | (unsigned)p[1] << 8; }

static void Thumb(unsigned frame, uint8_t pic[112][128][3])
{
    if (s_nthumbs >= MAXTHUMBS || frame == s_saved_frame) return;
    uint8_t out[4 + TW * TH * 3];
    for (int i = 0; i < 4; i++) out[i] = (uint8_t)(frame >> (8 * i));
    for (int y = 0; y < TH; y++)
        for (int x = 0; x < TW; x++)
            for (int c = 0; c < 3; c++)
                out[4 + (y * TW + x) * 3 + c] = (uint8_t)((pic[y * 2][x * 2][c] + pic[y * 2][x * 2 + 1][c] +
                                                           pic[y * 2 + 1][x * 2][c] + pic[y * 2 + 1][x * 2 + 1][c]) / 4);
    fwrite(out, 1, sizeof out, s_thumbs);
    s_saved_frame = frame;
    ++s_nthumbs;
}

void Ff2FlashLog_Field(const Ff2Field *f)
{
    if (!s_checked) {
        s_checked = 1;
        const char *p = getenv("FF2_FLASH_LOG");
        if (!p || !*p) return;
        char t[1100];
        snprintf(t, sizeof t, "%s.thumbs", p);
        s_csv = fopen(p, "w"); s_thumbs = fopen(t, "wb");
        if (!s_csv || !s_thumbs) { fprintf(stderr, "[ff2_flashlog] cannot write %s\n", p); s_csv = NULL; return; }
        fprintf(s_csv, "frame,battle,running,map,mode,tm,luma,white,changed,inidisp,mosaic,cgwsel,cgadsub,fixcol,"
                       "palettes,h1,v1,h2,v2,h3,v3,quake,thumb\n");
        fprintf(stderr, "[ff2_flashlog] recording flashes and shakes to %s\n", p);
    }
    if (!s_csv || !f || !f->pic) return;
    const uint8_t *l = f->lines[60];                /* a line of the battle picture / the map */
    long sum = 0, white = 0, changed = 0;
    for (int y = 0; y < 112; y++)
        for (int x = 0; x < 128; x++) {
            const uint8_t *p = f->pic + (size_t)(y * 2) * f->pitch + (size_t)x * 8;
            const int r = p[2], g = p[1], b = p[0], lum = (r * 77 + g * 150 + b * 29) >> 8;
            uint8_t *o = s_prev[y][x], *c = s_cur[y][x];
            const int was = (o[0] * 77 + o[1] * 150 + o[2] * 29) >> 8;
            c[0] = (uint8_t)r; c[1] = (uint8_t)g; c[2] = (uint8_t)b;
            sum += lum; white += r > 200 && g > 200 && b > 200; changed += abs(lum - was) > 40;
        }
    const double luma = (double)sum / (112 * 128);
    static double was_luma;
    static unsigned was_scroll[6];
    unsigned pal = 0, sc[6];
    for (int i = 0; i < 256; i++) if (f->cgram[i] != s_cg[i]) pal |= 1u << (i >> 4);
    memcpy(s_cg, f->cgram, sizeof s_cg);
    for (int b = 0; b < 3; b++) { sc[2 * b] = g16(l + 12 + 2 * b); sc[2 * b + 1] = g16(l + 20 + 2 * b); }
    const int battle = g_ram[0x0685] != 0 && l[56] == 0x1f;
    int shake = 0;
    if (battle) for (int i = 0; i < 4; i++) shake |= sc[i] != was_scroll[i];
    const double jump = luma > was_luma ? luma - was_luma : was_luma - luma;
    const int event = s_have && (jump >= 6 || changed > 112 * 128 / 3 || shake || g_ram[0x06e3]);
    if (event) { Thumb(s_prev_frame, s_prev); Thumb(f->frame, s_cur); }
    fprintf(s_csv, "%u,%d,%d,%d,%d,%02x,%.2f,%.3f,%.3f,%02x,%02x,%02x,%02x,%04x,%04x,%u,%u,%u,%u,%u,%u,%d,%d\n",
            f->frame, battle, g_ram[0x0140], g_ram[0x1700], l[2] & 7, l[56], luma, (double)white / (112 * 128),
            (double)changed / (112 * 128), l[0], l[3], l[61], l[60], g16(l + 44), pal,
            sc[0], sc[1], sc[2], sc[3], sc[4], sc[5], g_ram[0x06e3], event);
    memcpy(s_prev, s_cur, sizeof s_prev);
    memcpy(was_scroll, sc, sizeof was_scroll);
    was_luma = luma; s_prev_frame = f->frame; s_have = 1;
}
