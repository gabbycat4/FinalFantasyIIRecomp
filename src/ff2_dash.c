/*
 * Final Fantasy II -- DASH (Dec 15 2026): hold X (the SNES B button, unused while walking) and the hero
 * walks 2 px per field instead of 1, in towns, dungeons and on the world map. Comfort row "Dash";
 * FF2_DASH=b (X on a PS pad, default) | l (L1) | r (R1) | 0 (off).
 *
 * How FF2 walks (read from the ROM, checked with motion1-3): the game has four speeds. $06AC = index:
 * $00:AAF4 = 1, 2, 4, 8 px per field and $00:AAF0 = 15, 7, 3, 1 = the mask of the field counter $067B at
 * which a step of 16 px ends. On foot 0, hovercraft and chocobo 1, black chocobo 2, airships 3 (table
 * $00:830C). When ($067B & mask) is 0 the player routines ($00:A723 towns and dungeons, $00:A966 world map)
 * read the pad and store the direction of the next step in $06AB (0 = stand).
 *
 * So the speed is picked as the game stores $06AB for the hero on foot ($1704 = 0): 1 while the button is
 * held, else 0, and the counter restarts with it. A step never changes speed on the way and always
 * ends on the grid; steps, random battles and doors count per tile as always. Scripted walking ($06B1
 * set) and every other writer of $06AB stay at the game's speed.
 */
#include "ff2_dash.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cpu_state.h"          /* cpu_set_wram_store_filter (fork), g_interp816_cur_pc */
#include "common_cpu_infra.h"   /* g_snes, g_last_recomp_func */
#include "common_rtl.h"         /* g_ram */
#include "snes/snes.h"

static volatile int s_want;
static unsigned long long s_steps, s_walks, s_refused;
static unsigned s_held[12];      /* walking on foot: fields each pad button was held */
extern const char *g_last_recomp_func;

/* bits of the pad word: B 0, Y 1, Select 2, Start 3, Up .. Right 4-7, A 8, X 9, L 10, R 11 */
static uint32_t Button(void)
{
    const char *e = getenv("FF2_DASH");
    switch (e && *e ? e[0] : 'b') {
    case '0': return 0;
    case 'l': return 1u << 10;
    case 'r': return 1u << 11;
    default: return 1u << 0;
    }
}

static int FromPlayer(void)
{
    /* Dec 15 (first test: 0 tiles dashed, 65 walked): g_interp816_cur_pc is only set by the interpreter and
     * never cleared, so compiled code sees the last INTERPRETED address. Either sign is enough. */
    const uint32_t pc = g_interp816_cur_pc;
    if ((pc >= 0x00A723u && pc < 0x00A822u) || (pc >= 0x00A966u && pc < 0x00AA5Fu)) return 1;
    const char *n = g_last_recomp_func;
    return n && (!strncmp(n, "bank_00_A723", 12) || !strncmp(n, "bank_00_A966", 12));
}

/* emulation thread, as the guest stores $06AB */
static uint8_t Direction(uint32_t off, uint8_t dir)
{
    (void)off;
    if (g_ram[0x1704] || g_ram[0x06AC] > 1) return dir;          /* a vehicle has its own speed */
    const int dash = s_want && dir >= 1 && dir <= 4 && !g_ram[0x06B1] && FromPlayer();
    if (dir) { if (dash) ++s_steps; else ++s_walks; }
    if (dir && s_want && !dash && ++s_refused <= 5)
        fprintf(stderr, "[ff2_dash] not dashed: direction %d stored by %s (pc %06X), scripted %d\n", dir,
                g_last_recomp_func ? g_last_recomp_func : "?", (unsigned)g_interp816_cur_pc, g_ram[0x06B1]);
    if (g_ram[0x06AC] != dash) {
        g_ram[0x06AC] = (uint8_t)dash;
        g_ram[0x067B] = 0;
    }
    return dir;
}

static void Report(void)
{
    static const char *const kName[12] = {"B", "Y", "Select", "Start", "Up", "Down", "Left", "Right", "A", "X", "L", "R"};
    fprintf(stderr, "[ff2_dash] %llu tiles dashed, %llu walked, %llu refused; fields held while walking:",
            s_steps, s_walks, s_refused);
    for (int i = 0; i < 12; i++)
        if ((i < 4 || i > 7) && s_held[i]) fprintf(stderr, " SNES %s %u", kName[i], s_held[i]);
    fprintf(stderr, "\n");
}

void Ff2Dash_BeforeField(void)
{
    static int once;
    if (!once) {
        once = 1;
        cpu_set_wram_store_filter(0x06AB, Direction);
        atexit(Report);
    }
    const uint32_t b = Button();
    const uint32_t pad = g_snes ? g_snes->input1_currentState : 0;
    s_want = (pad & b) != 0;
    if (!g_ram[0x1704] && g_ram[0x06AB])
        for (int i = 0; i < 12; i++) s_held[i] += (pad >> i) & 1;
}
