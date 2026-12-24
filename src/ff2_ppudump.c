/*
 * Final Fantasy II -- field capture + PPU field dumps (Phase 2 measuring, Phase 4 layers).
 *
 * The field's picture is drawn after the field by replaying each line's recorded register
 * effects; the engine's replay observer (snes_beam_frame_driver_draw_ppu_frame_observed)
 * sees exactly the state each line 1..224 is drawn with. The capture keeps the registers
 * of every line and the memories as on the last VISIBLE line: FFMQ uploads the next
 * field's maps, tiles, palette and sprite table in the forced-blank lines at the bottom,
 * so the end-of-field memories are NOT what was drawn (Dec 9 lesson).
 * VRAM is copied at the first visible line and again only when the PPU's VRAM write
 * counter moved (flag bit 2), so a capture costs one 64 KB copy per field.
 *
 * FF2_PPUDUMP=<folder>: the capture of every 60th field and of every field whose setup
 * changes (BGMODE/TM/TS/CGADSUB) is written to <folder>/f<frame>.ppu (version 2; at most
 * FF2_PPUDUMP_MAX, default 600, ~330 KB each). tools/ppudump_survey.py reads them (same "FFMQPPU1" format as FFMQ):
 *   "FFMQPPU1" u32 version(2) u32 frame u32 line_bytes(64) u32 lines(224)
 *   lines x 64 registers per drawn line 1..224 (layout in PutLine)
 *   u16 cgram[256], u16 oam[256], u8 highOam[32]   as on the last visible line
 *   u8 flags (bit0 CGRAM, bit1 OAM, bit2 VRAM changed between visible lines)
 *   u16 vram[32768]                                  as on the last visible line
 *   u32 pitch, u32 rows(240), u32 renderFlags, rows x pitch picture bytes (B,G,R,X)
 *   "WRAM" u32 size, the game's whole memory $7E:0000-$7F:FFFF at that moment (since Dec 24, for the widescreen)
 * Nothing here changes guest state.
 */
#include "ff2_ppudump.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "beam_frame_driver.h"
#include "common_rtl.h"   /* g_ppu */
#include "snes/ppu.h"
#include "snes/snes.h"

static int s_checked, s_dump_on, s_max = 600, s_written, s_every = 60;
static char s_dir[900];
static unsigned s_last_dump_frame = ~0u;
static uint32_t s_last_setup = ~0u;

static Ff2Field s_field;
static uint16_t s_cgram1[256], s_oam1[256];
static uint8_t s_high1[32];
static uint32_t s_vram_count;

static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { put16(p, (uint16_t)v); put16(p + 2, (uint16_t)(v >> 16)); }

/* 64 bytes: the registers that decide a drawn line. */
static void PutLine(uint8_t *q, const Ppu *p)
{
    memset(q, 0, FF2_FIELD_LINE_BYTES);
    q[0] = p->inidisp; q[1] = p->obsel; q[2] = p->bgmode; q[3] = p->mosaic;
    for (int i = 0; i < 4; i++) q[4 + i] = p->bgXsc[i];
    put16(q + 8, p->bgTileAdr);
    q[10] = p->m7sel; q[11] = p->setini;
    for (int i = 0; i < 4; i++) { put16(q + 12 + 2 * i, p->hScroll[i]); put16(q + 20 + 2 * i, p->vScroll[i]); }
    for (int i = 0; i < 8; i++) put16(q + 28 + 2 * i, (uint16_t)p->m7matrix[i]);
    put16(q + 44, p->fixedColor);
    put32(q + 46, p->windowsel);
    q[50] = p->window1left; q[51] = p->window1right; q[52] = p->window2left; q[53] = p->window2right;
    put16(q + 54, p->wbgobjlog);
    q[56] = p->screenEnabled[0]; q[57] = p->screenEnabled[1];
    q[58] = p->screenWindowed[0]; q[59] = p->screenWindowed[1];
    q[60] = p->cgadsub; q[61] = p->cgwsel;
    q[62] = p->oamaddl; q[63] = p->oamaddh;
}

static void Observer(const struct Ppu *p, unsigned line, void *context)
{
    (void)context;
    if (line < 1 || line > FF2_FIELD_LINES) return;
    PutLine(s_field.lines[line - 1], p);
    if (p->inidisp & 0x80) return;              /* forced blank: nothing drawn */
    const uint16_t *vram = p->renderVram ? p->renderVram : p->vram;
    if (s_field.visible_lines++ == 0) {
        memcpy(s_cgram1, p->cgram, sizeof s_cgram1);
        memcpy(s_oam1, p->oam, sizeof s_oam1);
        memcpy(s_high1, p->highOam, sizeof s_high1);
        memcpy(s_field.vram, vram, sizeof s_field.vram);
        s_vram_count = p->vramWriteCount;
    } else if (p->vramWriteCount != s_vram_count) {
        memcpy(s_field.vram, vram, sizeof s_field.vram);
        s_vram_count = p->vramWriteCount;
        s_field.flags |= 4;
    }
    memcpy(s_field.cgram, p->cgram, sizeof s_field.cgram);
    memcpy(s_field.oam, p->oam, sizeof s_field.oam);
    memcpy(s_field.high, p->highOam, sizeof s_field.high);
}

static void Open(void)
{
    s_checked = 1;
    const char *dir = getenv("FF2_PPUDUMP");
    if (!dir || !*dir) return;
    snprintf(s_dir, sizeof s_dir, "%s", dir);
    const char *m = getenv("FF2_PPUDUMP_MAX");
    if (m && *m) s_max = atoi(m);
    const char *e = getenv("FF2_PPUDUMP_EVERY");
    if (e && atoi(e) > 0) s_every = atoi(e);
    s_dump_on = 1;
    fprintf(stderr, "[ff2_ppudump] saving PPU fields to %s (every %dth field and scene changes, "
                    "at most %d)\n", s_dir, s_every, s_max);
}

static void Write(const Ff2Field *c)
{
    char path[1024];
    snprintf(path, sizeof path, "%s/f%06u.ppu", s_dir, c->frame);
    FILE *f = fopen(path, "wb");
    if (!f) {
        fprintf(stderr, "[ff2_ppudump] cannot write %s (does the folder exist?)\n", path);
        s_dump_on = 0;
        return;
    }
    uint8_t hdr[24] = {'F','F','M','Q','P','P','U','1'};
    put32(hdr + 8, 2); put32(hdr + 12, c->frame);
    put32(hdr + 16, FF2_FIELD_LINE_BYTES); put32(hdr + 20, FF2_FIELD_LINES);
    fwrite(hdr, 1, sizeof hdr, f);
    fwrite(c->lines, 1, sizeof c->lines, f);
    fwrite(c->cgram, 2, 256, f);
    fwrite(c->oam, 2, 256, f);
    fwrite(c->high, 1, 32, f);
    fwrite(&c->flags, 1, 1, f);
    fwrite(c->vram, 2, 0x8000, f);
    uint8_t pr[12];
    const uint32_t rows = 240;
    put32(pr, c->pitch); put32(pr + 4, rows); put32(pr + 8, c->render_flags);
    fwrite(pr, 1, 12, f);
    if (c->pic) fwrite(c->pic, 1, (size_t)c->pitch * rows, f);
    uint8_t wh[8] = {'W', 'R', 'A', 'M'};
    put32(wh + 4, 0x20000);
    fwrite(wh, 1, sizeof wh, f);
    fwrite(g_ram, 1, 0x20000, f);
    fclose(f);
    if (++s_written >= s_max) {
        fprintf(stderr, "[ff2_ppudump] %d fields saved; stopping\n", s_written);
        s_dump_on = 0;
    }
}

/* Save this field too, if a dump folder is open and it is not saved yet. */
void Ff2PpuDump_Save(const Ff2Field *f)
{
    if (!s_dump_on || f->frame == s_last_dump_frame) return;
    s_last_dump_frame = f->frame;
    Write(f);
}

const Ff2Field *Ff2PpuDump_DrawFrame(int want_capture)
{
    if (!s_checked) Open();
    const Ppu *p = g_ppu;
    if (!p) { snes_beam_frame_driver_draw_ppu_frame(); return NULL; }
    const unsigned frame = (unsigned)snes_frame_counter;
    const uint32_t setup = (uint32_t)p->bgmode | (uint32_t)p->screenEnabled[0] << 8 |
                           (uint32_t)p->screenEnabled[1] << 16 | (uint32_t)p->cgadsub << 24;
    const int dump = s_dump_on && frame != s_last_dump_frame &&
                     (frame % (unsigned)s_every == 0 || setup != s_last_setup);
    if (!dump && !want_capture) {
        snes_beam_frame_driver_draw_ppu_frame();
        return NULL;
    }
    s_field.frame = frame;
    s_field.visible_lines = 0;
    s_field.flags = 0;
    snes_beam_frame_driver_draw_ppu_frame_observed(Observer, NULL);
    if (s_field.visible_lines) {
        if (memcmp(s_cgram1, s_field.cgram, sizeof s_cgram1)) s_field.flags |= 1;
        if (memcmp(s_oam1, s_field.oam, sizeof s_oam1) || memcmp(s_high1, s_field.high, sizeof s_high1))
            s_field.flags |= 2;
    } else {
        /* All forced blank: the end-of-field memories (nothing was drawn from them). */
        memcpy(s_field.cgram, p->cgram, sizeof s_field.cgram);
        memcpy(s_field.oam, p->oam, sizeof s_field.oam);
        memcpy(s_field.high, p->highOam, sizeof s_field.high);
        memcpy(s_field.vram, p->renderVram ? p->renderVram : p->vram, sizeof s_field.vram);
    }
    s_field.pic = p->renderBuffer;
    s_field.pitch = p->renderPitch;
    s_field.render_flags = p->renderFlags;
    if (dump) {
        s_last_dump_frame = frame;
        s_last_setup = setup;
        Write(&s_field);
    }
    return &s_field;
}
