/*
 * Final Fantasy II -- fewer random battles (Dec 15 2026).
 *
 * How the game decides ($00:8951, our V1.1 ROM): every step, counter $0686 + 1; when it wraps,
 * $17EF + $11. The table $14:EE00 holds the numbers 0..255 once each, shuffled; a battle starts when
 * (table[$0686] + $17EF) & 255 is below the area's rate. So the rate is exactly the number of battles
 * in 256 steps. Rates: $0E:C300 world map (64 squares), $C340 underworld, $C341 moon, $C342 the 512
 * towns / dungeon rooms (0 = none). Values 4-10, and 63 in 4 rooms.
 *
 * The setting scales those 578 bytes in the LOADED ROM image (compiled and interpreted code both read
 * them from there). 0 stays 0, anything else stays at least 1. The ROM file, saves and save states are
 * not touched. Bosses and story battles do not use the rates.
 */
#include "ff2_encounters.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common_rtl.h"

#define RATES 0x0EC300u
enum { NRATES = 64 + 1 + 1 + 512, RATE_SUM = 1641 };

static uint8_t s_orig[NRATES];
static int s_state;                 /* 0 not looked at yet, 1 ready, -1 not our table: never touched */
static int s_percent = 100;
static unsigned s_steps, s_battles, s_since;
static int s_last_step = -1, s_last_battle = -1;

static int Wanted(void)
{
    const char *e = getenv("FF2_ENCOUNTERS");
    const int v = e && *e ? atoi(e) : 100;
    return v == 50 || v == 25 ? v : 100;
}

static void Report(void)
{
    if (s_steps)
        fprintf(stderr, "[ff2_encounters] %u steps, %u battles started (setting at the end: %d%%)\n",
                s_steps, s_battles, s_percent);
}

static int Prepare(void)
{
    if (s_state) return s_state > 0;
    const uint8_t *rate = RomPtr(RATES), *code = RomPtr(0x008978u);
    static const uint8_t kCode[4] = {0xBF, 0x00, 0xC3, 0x0E};      /* LDA $0EC300,X */
    unsigned sum = 0;
    if (rate) for (int i = 0; i < NRATES; i++) sum += rate[i];
    if (!rate || !code || memcmp(code, kCode, 4) || sum != RATE_SUM) {
        s_state = -1;
        fprintf(stderr, "[ff2_encounters] the rate table is not the expected one: random battles unchanged\n");
        return 0;
    }
    memcpy(s_orig, rate, NRATES);
    atexit(Report);
    s_state = 1;
    return 1;
}

void Ff2Encounters_Changed(void)
{
    if (!Prepare()) return;
    const int pct = Wanted();
    if (pct == s_percent) return;
    uint8_t *rate = RomPtr(RATES);
    for (int i = 0; i < NRATES; i++) {
        const int v = (s_orig[i] * pct + 50) / 100;
        rate[i] = (uint8_t)(!s_orig[i] ? 0 : v < 1 ? 1 : v);
    }
    s_percent = pct;
    fprintf(stderr, "[ff2_encounters] random battles at %d%% (world map: %d in 256 steps, the game's own is %d)\n",
            pct, rate[0], s_orig[0]);
}

void Ff2Encounters_AfterFrame(void)
{
    if (!s_state) Ff2Encounters_Changed();          /* first field: the ROM is loaded */
    if (s_state < 0) return;
    const int step = g_ram[0x0686], battle = g_ram[0x0685] != 0;
    if (s_last_step >= 0 && ((step - s_last_step) & 255) == 1) { ++s_steps; ++s_since; }
    if (s_last_battle == 0 && battle) {
        ++s_battles;
        fprintf(stderr, "[ff2_encounters] battle %u after %u steps (%d%%)\n", s_battles, s_since, s_percent);
        s_since = 0;
    }
    s_last_step = step; s_last_battle = battle;
}
