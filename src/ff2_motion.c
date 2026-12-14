/*
 * Final Fantasy II -- Phase 2 motion recorder (measurement only).
 *
 * Off unless FF2_MOTION=<file> is set. Then, after every simulated field, it
 * appends one binary record to <file> and one text line to <file>.txt:
 *   - the field's end-of-frame PPU state (INIDISP, BGMODE, TM/TS, BG1-4 scroll,
 *     Mode 7 matrix/centre/select),
 *   - the scroll registers each of lines 0..224 was DRAWN with (HDMA/raster
 *     splits included, via the engine's g_ppu_line_observer),
 *   - WRAM $0000-$1FFF (to find the camera, the step tick and the actors),
 *   - OAM (544 bytes).
 * Nothing here changes guest state. tools/ff2_motion.py reads the file (same format as FFMQ: magic "FFMQMOT1").
 *
 * Record layout (little endian), RECORD_BYTES each, after a 16-byte header
 * "FFMQMOT1" + u32 version + u32 record size:
 *   u32 frame
 *   u8  inidisp, bgmode, tm, ts, m7sel, cgwsel, cgadsub, pad
 *   u16 hscroll[4], vscroll[4]                 end of field
 *   u16 m7[8]                                  A B C D X Y HOFS VOFS
 *   u16 line_h[225][4], line_v[225][4]         as drawn
 *   u8  wram[0x2000]
 *   u8  oam[544]
 */
#include "ff2_motion.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common_rtl.h"
#include "snes/ppu.h"
#include "snes/snes.h"

#define LINES 225
#define WRAM_BYTES 0x2000
#define OAM_BYTES 544
#define RECORD_BYTES (4 + 8 + 16 + 16 + LINES * 8 * 2 + WRAM_BYTES + OAM_BYTES)

static FILE *s_bin, *s_txt;
static int s_checked;
static uint16_t s_line_h[LINES][4], s_line_v[LINES][4];
static unsigned s_lines_seen;

static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { put16(p, (uint16_t)v); put16(p + 2, (uint16_t)(v >> 16)); }

static void Ff2MotionLine(Ppu *ppu, int line)
{
    if (line < 0 || line >= LINES) return;
    memcpy(s_line_h[line], ppu->hScroll, sizeof s_line_h[line]);
    memcpy(s_line_v[line], ppu->vScroll, sizeof s_line_v[line]);
    s_lines_seen++;
}

static void Ff2MotionOpen(void)
{
    s_checked = 1;
    const char *path = getenv("FF2_MOTION");
    if (!path || !*path) return;
    s_bin = fopen(path, "wb");
    if (!s_bin) {
        fprintf(stderr, "[ff2_motion] cannot open %s\n", path);
        return;
    }
    char tpath[1024];
    snprintf(tpath, sizeof tpath, "%s.txt", path);
    s_txt = fopen(tpath, "w");
    uint8_t hdr[16] = {'F','F','M','Q','M','O','T','1'};
    put32(hdr + 8, 1);
    put32(hdr + 12, RECORD_BYTES);
    fwrite(hdr, 1, sizeof hdr, s_bin);
    g_ppu_line_observer = Ff2MotionLine;
    atexit(Ff2MotionClose);
    fprintf(stderr, "[ff2_motion] recording to %s (%u bytes a field)\n", path,
            (unsigned)RECORD_BYTES);
    if (s_txt)
        fprintf(s_txt, "# frame ini mode tm | BG1 h,v | BG2 h,v | BG3 h,v | per-line runs "
                       "BG1h BG1v BG2h BG2v BG3h BG3v | lines\n");
}

/* Number of runs of equal values down the screen (1 = constant all field). */
static int runs(int layer, int vert)
{
    int n = 1;
    for (int y = 1; y < LINES; y++) {
        uint16_t a = vert ? s_line_v[y - 1][layer] : s_line_h[y - 1][layer];
        uint16_t b = vert ? s_line_v[y][layer] : s_line_h[y][layer];
        if (a != b) n++;
    }
    return n;
}

void Ff2MotionAfterFrame(void)
{
    if (!s_checked) Ff2MotionOpen();
    if (!s_bin || !g_ppu) return;
    Ppu *p = g_ppu;
    static uint8_t rec[RECORD_BYTES];
    uint8_t *q = rec;
    put32(q, (uint32_t)snes_frame_counter); q += 4;
    *q++ = p->inidisp; *q++ = p->bgmode; *q++ = p->screenEnabled[0]; *q++ = p->screenEnabled[1];
    *q++ = p->m7sel; *q++ = p->cgwsel; *q++ = p->cgadsub; *q++ = 0;
    for (int i = 0; i < 4; i++) { put16(q, p->hScroll[i]); q += 2; }
    for (int i = 0; i < 4; i++) { put16(q, p->vScroll[i]); q += 2; }
    for (int i = 0; i < 8; i++) { put16(q, (uint16_t)p->m7matrix[i]); q += 2; }
    for (int y = 0; y < LINES; y++)
        for (int i = 0; i < 4; i++) { put16(q, s_line_h[y][i]); q += 2; }
    for (int y = 0; y < LINES; y++)
        for (int i = 0; i < 4; i++) { put16(q, s_line_v[y][i]); q += 2; }
    memcpy(q, g_ram, WRAM_BYTES); q += WRAM_BYTES;
    for (int i = 0; i < 0x100; i++) { put16(q, p->oam[i]); q += 2; }
    memcpy(q, p->highOam, 0x20); q += 0x20;
    fwrite(rec, 1, RECORD_BYTES, s_bin);
    if (s_txt)
        fprintf(s_txt, "%d %02x %02x %02x | %d,%d | %d,%d | %d,%d | %d %d %d %d %d %d | %u\n",
                snes_frame_counter, p->inidisp, p->bgmode, p->screenEnabled[0],
                p->hScroll[0], p->vScroll[0], p->hScroll[1], p->vScroll[1],
                p->hScroll[2], p->vScroll[2],
                runs(0, 0), runs(0, 1), runs(1, 0), runs(1, 1), runs(2, 0), runs(2, 1),
                s_lines_seen);
    s_lines_seen = 0;
}

void Ff2MotionClose(void)
{
    if (s_bin) { fclose(s_bin); s_bin = NULL; }
    if (s_txt) { fclose(s_txt); s_txt = NULL; }
    g_ppu_line_observer = NULL;
}
