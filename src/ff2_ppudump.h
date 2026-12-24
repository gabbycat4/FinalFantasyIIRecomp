/* Final Fantasy II -- field capture (what each line was drawn from) and the
 * FF2_PPUDUMP field dumps for the Phase 4 layer builder. */
#pragma once
#include <stdint.h>

#define FF2_FIELD_LINES 224
#define FF2_FIELD_LINE_BYTES 64

/* One drawn field: the registers of drawn lines 1..224 (layout: PutLine in ff2_ppudump.c)
 * and the memories as on the LAST VISIBLE line (FFMQ uploads the next field's maps, tiles,
 * palette and sprites in the forced-blank lines at the bottom). */
typedef struct Ff2Field {
    unsigned frame;
    int visible_lines;                 /* lines not in forced blank */
    uint8_t flags;                     /* bit0 CGRAM, bit1 OAM, bit2 VRAM changed between visible lines */
    uint8_t lines[FF2_FIELD_LINES][FF2_FIELD_LINE_BYTES];
    uint16_t cgram[256], oam[256];
    uint8_t high[32];
    uint16_t vram[0x8000];
    const uint8_t *pic;                /* the drawn picture (B,G,R,X), row 0 = line 1 */
    uint32_t pitch, render_flags;
} Ff2Field;

/* Draws the field like snes_beam_frame_driver_draw_ppu_frame(). Captures it when
 * want_capture is set or a dump is due (FF2_PPUDUMP=<folder>); returns the capture
 * (valid until the next call) or NULL. */
const Ff2Field *Ff2PpuDump_DrawFrame(int want_capture);
void Ff2PpuDump_Save(const Ff2Field *f);     /* an extra dump of the field just drawn (FF2_PPUDUMP on) */
