/* Final Fantasy II -- widescreen: the game's town / dungeon map as it stands in WRAM. */
#pragma once
#include <stdint.h>
#include "ff2_ppudump.h"

typedef struct Ff2Map {
    uint8_t tiles[0x4000];         /* $7F:5C71  one byte per 16x16 tile, 256 columns x 64 rows */
    uint8_t words[0x400];          /* $7F:4800  tile words: 4 corners x 128 ids (256 bytes per corner) */
    int x, y;                      /* $065A, $065C: the view's map position (px) */
    uint8_t kind, number;          /* $1700 (3 = town / dungeon), $1702 */
} Ff2Map;

void Ff2Wide_Capture(Ff2Map *m);   /* guest idle, same moment as the field's capture */
/* The tile word for corner c (0 1 / 2 3) of map tile X, Y (any X, Y: the map wraps). */
uint16_t Ff2Wide_TileWord(const Ff2Map *m, int X, int Y, int c);
/* STEP 5: where the sides of a town / dungeon picture come from. now = the map in memory at this field; hs, vs = BG1's scroll.
 * Returns 1 when it (or the last map that was exactly right: at a door memory already holds the next one) rebuilds the picture's
 * middle, but for a few tiles (an open door is drawn into video memory only). Builder thread. */
typedef struct Ff2View { const Ff2Map *map; int x, y, bad; } Ff2View;     /* map px at the screen's left edge / register line 0 */
int Ff2Wide_Locate(const Ff2Field *f, const Ff2Map *now, int hs, int vs, Ff2View *v);
/* STEP 2, measurement only (FF2_WIDE_CHECK=1): rebuild every town field's middle from the map and compare. */
void Ff2Wide_Check(const Ff2Field *f);
