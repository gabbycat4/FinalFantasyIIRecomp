/*
 * Final Fantasy II -- battle fast-forward (Dec 15 2026, from FFMQ's ffmq_ff.c).
 *
 * Battles run k guest fields per shown field (engine fork: SnesDesktopHostGame.fields_per_step; the
 * sound plays k x faster). Comfort row "Battle speed": Normal / 2x / 3x (FF2_BATTLE_SPEED=1|2|3).
 * Everything outside battles runs at normal speed.
 *
 * The whole battle is fast, menus too (user's pick, Dec 15). FF2's battles run in real time (enemies act
 * while the player chooses), so FF2_FF_MENUS=0 = normal speed while there is something to choose: the
 * white glove cursor is on the screen (command, spell, item, target), until 30 fields after it is
 * gone (it disappears for ~20 fields between a command and its list).
 *
 * Measured (motion1-3, dump2): battle screen = mode 1, TM $1F (the menu screens are mode 0), and $0685
 * = 1 from the encounter to the return to the map. Glove = OAM slots 0-5 with tile $14A; parked at
 * x < 0 when not used; shown in every menu / target picture of dump2, never outside battles.
 */
#include "ff2_ff.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "common_rtl.h"     /* g_ram, g_ppu */
#include "snes/ppu.h"

enum { HOLD = 30 };

static int s_run, s_hold;
static unsigned long long s_fast, s_menu;

static int Speed(void)
{
    const char *e = getenv("FF2_BATTLE_SPEED");
    const int k = e && *e ? atoi(e) : 1;
    return k < 1 ? 1 : k > 3 ? 3 : k;
}

static int GloveShown(void)
{
    for (int s = 0; s < 6; s++) {
        const unsigned xy = g_ppu->oam[s * 2], ta = g_ppu->oam[s * 2 + 1];
        if ((ta & 0x1ff) == 0x14a && (xy >> 8) < 224 && !((g_ppu->highOam[s >> 2] >> ((s & 3) * 2)) & 1)) return 1;
    }
    return 0;
}

static void Report(void)
{
    fprintf(stderr, "[ff2_ff] battle fast-forward: %llu shown fields fast, %llu at normal speed for the menus\n",
            s_fast, s_menu);
}

int Ff2FF_FieldsPerStep(void)
{
    static int once, menus;
    if (!once) {
        const char *e = getenv("FF2_FF_MENUS");
        once = 1; menus = !(e && e[0] == '0');
        atexit(Report);
    }
    const int battle = g_ppu && (g_ppu->bgmode & 7) == 1 && g_ppu->screenEnabled[0] == 0x1f && g_ram[0x0685];
    if (!battle) { s_run = 0; s_hold = 0; return 1; }
    if (s_run < 2 && ++s_run < 2) return 1;
    const int k = Speed();
    if (!menus) {
        if (GloveShown()) s_hold = HOLD;
        else if (s_hold > 0) s_hold--;
        if (s_hold > 0) { if (k > 1) ++s_menu; return 1; }
    }
    if (k > 1) ++s_fast;
    return k;
}
