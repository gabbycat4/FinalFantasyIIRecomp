/*
 * Final Fantasy II -- Phase 4: the field as GPU layers.
 *
 * A general SNES picture -> layers builder for BG mode 1 (everything FFMQ shows outside the
 * Mode 7 title): from the captured field (ff2_ppudump.c: the registers of every drawn line,
 * the memories as on the last visible line) it builds
 *   - a backdrop layer (CGRAM 0, depth 0),
 *   - BG1..BG3 as scene layers, texels {SNES colour | 0x8000, depth << 12 | 0xfff} with the
 *     mode 1 priority order (incl. the BG3-on-top bit). RIGID (world-aligned, 16 px margin
 *     for what motion reveals) when the layer's scroll and on/off are the same on every
 *     visible line; else SCREEN-FIXED, each line with its own registers (BG3 HUD/text);
 *   - one sprite layer {colour, objlevel << 12 | OAM slot}, built like the engine's PPU
 *     (32 sprites / 34 slivers per line unless NoSpriteLimits, backwards fetch, rotation);
 *   - an overlay with the forced-blank lines (black).
 * The presenter (engine fork opengl.c, snesrecomp_gpu_layers_*) composes them on the
 * graphics card at the field's own position (in-between positions come in Phase 5).
 *
 * SELF-CHECK, every built field: the layers composed on the CPU with the presenter's rules
 * and converted like the engine (ppu_brightness_level) must equal the field's real picture
 * pixel for pixel; otherwise that field shows the plain picture. Offline, Dec 9: 160 of 160
 * buildable fields of a 2-3 minute session were exact (tools/layers/ff2_layers_check.c).
 * Refused (plain picture): not mode 1, mosaic, windows, colour math with layer bits, colour
 * window clipping to black, interlace/overscan, brightness/palette/OAM/VRAM changing during
 * the visible lines.
 *
 * Active when FF2_PPS > 60, and in TV mode (one picture per field; Dec 13) unless
 * FF2_TV_LAYERS=0 (FF2_LAYERS=0 turns it off everywhere). Everything runs on the main
 * thread: built after the field is drawn (guest idle), submitted by the draw hooks.
 */
#include "ff2_layers.h"
#include "ff2_latelog.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <math.h>
#include <pthread.h>
#include <semaphore.h>

#include "opengl.h"          /* engine fork: SnesGpuLayer, snesrecomp_gpu_layers_* */
#include "ff2_screen.h"
#include "ff2_wide.h"
#include "common_rtl.h"

#define NL FF2_FIELD_LINES
#define MARGIN 16
/* WIDESCREEN step 3 (Dec 24): the picture is WIDE = 342 px, 43 more on each side. The textures always have room
 * for it (screen x sits in column x + XOFF); with widescreen off, or on a screen that does not fill it yet, only the
 * part around the old 256 px is built and shown. See "widescreen" below. */
#define EXT 43
#define WIDE (256 + 2 * EXT)
#define XOFF (MARGIN + EXT)
#define LW (WIDE + 2 * MARGIN)
#define LH (NL + 2 * MARGIN)

extern uint8_t g_ram[];              /* common_rtl.h; main thread with the guest idle only */
typedef uint16_t Texel[2];
static unsigned long long s_lut_version, s_version;

static int s_valid;                 /* this field's layers passed the self-check */

/* Phase 5 glide: in-between positions. Each picture of a field shows the step from the
 * previous built field to this one at t = alpha + fields/pictures (240: 0.25, 0.5, 0.75, 1);
 * t = 1 is the field's own (self-checked) picture. Rigid BGs move by their own scroll change,
 * sprites in groups by their own OAM move (map objects with the camera, the hero and the HUD
 * not at all). Moves over 8 px (cuts, wraps) and fields after a refused one do not glide.
 * FF2_GLIDE=0 turns it off. */
#define MAX_GROUPS 12
#define GLIDE_MAX 8
#define NBG 4                       /* BG4 only in the menus (mode 0, see s_menu) */
/* Dec 10 (glide-jump2): building on the main thread between the field's join and its first
 * picture made that picture late (build + check 1.9 ms median, 3.6 ms p99, 5.2 max; fields
 * over ~3.7 ms lost a picture: the jump "stutter every ~10 s"). Now a HELPER THREAD builds
 * and self-checks each field into one of two BANKS while the main thread keeps presenting.
 * The field's first picture (t = 0) is the previous bank at its own final position (t = 1);
 * the next pictures (t = 0.25, 0.5, 0.75) wait for the helper (normally done long before).
 * One picture (4 ms at 240) more latency, the same positions. */
typedef struct {
    Texel bg[NBG][LH][LW], obj[LH][LW], grp[MAX_GROUPS][LH][LW], backdrop[NL][256];
    Texel wback[NL][WIDE];              /* widescreen: backdrop */
    uint32_t wover[NL][WIDE];           /* widescreen: overlay (black sides, blank lines) or a plain picture */
    uint32_t overlay[NL][256], lut[32768];
    /* FF2 airship: this field's Mode 7 plane, palette and zoom, laid out as the engine's MODE7 layer
     * wants it (opengl.h): VRAM, CGRAM at 0x8000, zoom x16 at 0x8100, previous zoom at 0x8200 */
    uint16_t m7[0x9B00];                 /* the plane, its colours, zooms (0x8100, 0x8200), 96 more columns of land (0x8300) */
    int lut_bright;
    unsigned long long lut_version;
} Bank;
static Bank s_bank[2];
static Texel (*s_bg)[LH][LW] = s_bank[0].bg, (*s_obj)[LW] = s_bank[0].obj,
             (*s_grp)[LH][LW] = s_bank[0].grp, (*s_backdrop)[256] = s_bank[0].backdrop;
static uint32_t (*s_overlay)[256] = s_bank[0].overlay, *s_lut = s_bank[0].lut;
static Bank *s_build;               /* the bank the helper builds into */
static Bank *s_prevbank;            /* the previous field's bank (read-only while building) */
static unsigned long long s_trail_copies;
static int s_helper_ok = -1;
static unsigned long long s_waits, s_waited_late;
static double s_wait_max;
static int s_grp_dx[MAX_GROUPS], s_grp_dy[MAX_GROUPS], s_ngrp;
/* Dec 10, Phase 5 step 2 (motion4 measurements):
 * STEADY CAMERA (FF2_STEADY_CAMERA=0 = off): the shown camera e trails the real camera c
 * (BG1's rigid scroll) by up to 1 px (built up at 1/8 of each move, released on a field
 * without a move; see UpdateCamera). A jump series moves 32 px in 33 fields (one field with no move as
 * each jump starts): shown, it moves 32/33 px every field. Walking (exactly 1 px/field) is
 * shown 1 px behind; a stop catches up within a field or two. Every world thing (rigid BGs
 * that move with BG1, all sprites except the still HUD at y >= 176) shifts by e - c.
 * RHYTHM GLIDE (FF2_RHYTHM_GLIDE=0 = off): an object that steps every P fields (P = 2..4,
 * learned per OAM slot from its world moves) has each step spread over P fields instead of
 * one: 4 px every 3rd field -> 1.33 px every field. The shown position trails by up to one
 * step (residual L, |L| <= 8 px, drained at |step| / P per field). */
static int s_steady = -1, s_rhythm = -1;
static int s_grp_hud[MAX_GROUPS];
static int s_grp_y[MAX_GROUPS], s_grp_x[MAX_GROUPS];   /* FF2 airship: a group's screen centre */
static int s_grp_air[MAX_GROUPS];   /* FF2 airship: a map sprite's own group (placed by AirProject) */
static int s_grp_size[MAX_GROUPS];  /* its size in px; its art is at the top left of s_grp (AirArt) */
static signed char s_slot_player[128];  /* FF2 airship: 1 = the player's airship (stays put while the view moves), 0 = on the map, -1 = not known */
static float s_grp_lp[MAX_GROUPS][2], s_grp_lc[MAX_GROUPS][2];
static float s_cam_lag_prev[2], s_cam_lag_cur[2];   /* shown - real camera, previous / this field */
static int s_cam_valid, s_cam_dc[2], s_cam_last[2];
static float s_cam_v[2];          /* EASED camera: shown camera speed (px/field) */
static int s_ease = -1;            /* FF2_CAMERA_EASE 0/1/2 */
static int s_bg_cam[NBG];                             /* rigid BG moves with the camera */
/* Dec 10 (user: the river water "flickers"; motion1/2: the water BG2 flows by itself 1 px every
 * 4 fields vertically and every 8 horizontally, while glide spread each 1 px over ONE field and
 * then held 3 or 7 - a step/hold rhythm on a fine pattern). BG FLOW: per rigid BG, its own move
 * (scroll move minus the camera move if it follows the camera) gets the same rhythm treatment
 * as sprites: the same gap twice (2-8 fields) -> spread over the gap (residual R = shown -
 * real scroll). FOLLOW: whether a BG moves with the camera is decided on fields where the
 * camera moves (same move = follows, no move = fixed) and kept; v1 used "same move this field",
 * so a flowing water BG lost the soft camera's lag (drifted against the land by up to 8 px). */
static int s_bg_follow[NBG] = {1, 1, 1, 1};
static int s_nocam;                 /* FFMQ battle screen (TM bit 3): no camera, BG1 moves on its own */
static float s_bg_rp[NBG][2], s_bg_rc[NBG][2], s_bg_ds[NBG][2];
static int s_bg_last[NBG][2], s_bg_gap[NBG][2], s_bg_p[NBG][2], s_bg_still_n[NBG];
/* Dec 11 CALM SHAKE (user: the Land Worm's Quake shakes the whole screen, "very blurry", wants
 * no shake). motion-worm: on battle screens the background BG2 jumps +5,+5 px for 4 fields and
 * back for 4, ~120 fields per Quake (BG1 enemies and sprites stay). On a battle screen (no
 * camera) a BG move of 2 px or more is a shake: it is cancelled into the residual (shown stays
 * where it was) and the residual is HELD (not drained) while shaking; 12 fields after the
 * last shake move any leftover drains normally. The field's own picture is still built and
 * self-checked at the real scroll. FF2_CALM_SHAKE=0 = show the shake. */
static int s_calm_shake = -1, s_bg_shake[NBG];
static unsigned s_shake_moves;
static float s_slot_l[128][2], s_slot_ds[128][2];
static int s_slot_last[128], s_slot_p[128], s_slot_gap[128];
static unsigned s_fieldno;
/* diagnostics: how much a world-still sprite's SHOWN map position changed this field */
static float s_slot_wpos[128][2];
static int s_slot_wok[128];
static float s_dbg_shift;
static int s_dbg_n, s_dbg_slot;
static unsigned long long s_steady_fields, s_rhythm_slots;
static uint8_t s_slot_group[128];
static int s_bg_dx[NBG], s_bg_dy[NBG];
typedef struct { int ok; int rigid[NBG], hs[NBG], vs[NBG], ww[NBG], wh[NBG]; uint32_t key[NBG]; int x[128], y[128], vis[128]; } Positions;
static Positions s_prev, s_cur;
/* MENUS (Dec 16, user's 240 fps video: choosing the bottom character for Equip is "a ton of motion blur", the top one
 * not; Magic too). The game's menus are BG mode 0 (four BGs of 4 colours, no colour math), were refused, and so moved
 * at 60 steps a second: the chosen character slides to the top in 40 fields, 0 / 2 / 4 px a field; in Magic
 * four layers move at once, up to 7 px. Every slide moves whole layers, so they glide like any other field.
 * No camera here, no calm shake, and no still softening (menus stay as sharp as they were). FF2_MENU_GLIDE=0 = off. */
static int s_menu, s_menu_on = -1;
static unsigned long long s_menu_fields, s_menu_moving;
/* A menu box that changes its size while it slides: the game moves an edge by redrawing it one tile (8 px) further
 * on, every field. Gliding the layer alone made that edge wobble (3 px back, then 8 forward), so the pictures in
 * between draw the box with its edges on the way: prev -> cur, 2 px a picture at 240. Only a layer with exactly ONE
 * box (window tiles $F7-$FE, filled with $FF) whose edges moved by at most one tile. */
typedef struct {
    int on;
    int cur[4], prev[4];             /* x0 y0 x1 y1 (x1, y1 exclusive), in this field's screen px */
    Texel art[24][24];               /* the nine window tiles */
} MenuBox;
static MenuBox s_box[NBG];
static int Wrap(int d, int m);
static int s_boxr[NBG][4], s_boxr_ok[NBG];   /* the last built field's box (its own screen px) */
static unsigned long long s_box_steps;
static int s_glide = -1;
/* Dec 11 Comfort menu: re-read the live switches (camera, rhythm glide, calm shake, still
 * softening) from their FF2_* variables. Main thread, guest frozen; the helper reads ints. */
static int s_still_reload;
/* PARALLAX (Dec 15, user: in a dungeon "the trees ... are on a separate layer ... scrolling at a different
 * time"): some towns and dungeons scroll BG2 at another speed than the ground. $00:F2AB, per map from $0FE4:
 * bits 6-7 set = BG2 has its own scroll ($C9 = 0, $1700 = 3); bit 2 / bit 1 = it follows the camera
 * horizontally / vertically (the other axis stays 0) at 1/2 (bits 6-7 = 1), 1 (2) or 2 (3) times its position,
 * rounded down. The soft camera's lag was added to it in full: trees at half speed ran ahead at every start,
 * stop and turn and slid back. Now BG2 is shown at factor x the SHOWN camera, fractions included. */
static float s_par[2];              /* this field's factor x, y; read by the main thread, guest idle */
static int s_par_on;
static float s_par_frac[2];         /* what the game's rounding dropped (0 or 0.5 px) */
static int s_par_ok;                /* BG2's registers of this field follow the rule */
static unsigned long long s_par_fields;
static int s_hold, s_calm_start = -1;   /* calm battle start (HoldField): fields held so far, 0 = not holding */
static unsigned s_holds;
static int s_fhold, s_calm_flash = -1;  /* calm map flashes (FlashHold): fields held in a row, 0 = not holding */
static unsigned s_flashes;
static unsigned long long s_quake_fields;

/* ---- widescreen (from Mystic Quest, Dec 23) -------------------------------------------------
 * EVERY picture is shown in the 342 frame, so that nothing on the screen ever changes its place or size by itself:
 * the world map (on foot, hovercraft, chocobo, airship) fills it; towns, battles, menus and the title sit in the
 * middle with black sides (until their steps). The middle 256 px are self-checked as before.
 *   s_wide     widescreen is on (Ff2Screen_Wide)
 *   s_wmap     this field fills the wide picture
 * World map: the 1024 x 1024 plane in video memory is right for 11 tiles and more on both sides (run-wide1), so the
 * sides are simply read from it; never from WRAM, which holds the next map one moment early.
 * A field that cannot be built as layers shows the plain picture in the middle with the LAST SIDES beside it
 * (s_side), so the sides never blink. */
static int s_wide = -1, s_wmap;
static int s_colx0 = -MARGIN, s_colx1 = 256 + MARGIN;     /* screen columns built for the BGs */
static uint16_t s_side[NL][WIDE];                         /* the last wide picture's sides: SNES colour | 0x8000, 0 = black */
static int s_side_ok, s_side_kind;                        /* kind: 1 world map, 2 battle, 3 town */
/* Step 4 (user, Dec 24).
 * BATTLES: the background is BG2, 32 x 18 tiles, no more scenery stored beside it. All 16 were read from the ROM (harness/bgs.py):
 *   most tile rows repeat (every 1, 2, 6 or 7 tiles) and simply go on; the others (trees, columns, rocks) start again after
 *   256 px without a visible seam; only the grassland's paths would be cut off: mirrored they close by themselves (her
 *   choice). Enemies, party and boxes stay where they are. FF2_WIDE_BATTLE=0 = black sides.
 * MENUS (mode 0: menu, shops, save / load, names): stretched over the full width, letters 1.24 x wider as in Mystic Quest.
 *   A menu is only entered out of black, so nothing on the screen ever jumps into the stretch. FF2_WIDE_MENU=0 = in the middle. */
/* Step 5: TOWNS, CASTLES, CAVES. BG1's sides (and the 16 px above and below that the soft camera needs) come from the game's map in
 * WRAM, everything on the old screen from video memory as before; BG2 holds its whole 512 x 512 picture in video memory, so it
 * is read further; BG3 (text) stays in the middle. Doors: the game closes a curtain (blank lines) over a picture that
 * falls into blocks (MOSAIC); such fields are built as layers now, blocks included. FF2_WIDE_TOWN=0 = black sides. */
static int s_town, s_town_on;
static Ff2Map s_map_now;                                  /* main thread, guest idle */
static Ff2View s_tview;
static int s_trow, s_trow_x, s_trow_y;                    /* BgRow: 0 video memory, 1 the sides / 2 the whole row from the map; screen x of the
                                                           * row's first px; the row's map px */
static unsigned long long s_w_towns, s_w_town_old, s_w_town_door, s_w_town_mosaic, s_w_town_lost, s_w_map_mosaic;
static int s_wbat, s_bat_on = -1, s_stretch_on, s_stretch, s_was_black = 1;
/* Step 4b (user, Dec 24: "should both of those be spread left and right?"; her choice A): the boxes below the scenery are
 * stretched like the menus. The picture is divided at line 140, which is black in every recorded battle. Always, for the
 * whole battle, so that the boxes never change their width (see Boxes). FF2_WIDE_BOXES=0 = as in step 4. */
#define BOXES_Y 140
static int s_boxes_on, s_boxes;
static unsigned long long s_w_boxes, s_w_boxes_not;
static unsigned long long s_w_battles, s_w_menus, s_w_bat_held, s_w_bat_lines, s_w_bat_mosaic;
static unsigned s_side_frame, s_side_shown;               /* built / last shown (held) at */
static unsigned long long s_w_maps, s_w_narrow, s_w_held, s_w_black, s_w_ships, s_w_bare;
static unsigned s_w_lost, s_cam_jumps;
static float s_cam_jump_max;
/* Copied on the main thread with the guest idle (Ff2Layers_AfterField); the builder reads it. */
static struct { uint8_t kind, ride, px, py, ship[16]; int fx; } s_world;   /* $1700, $1704, $1706/7, $1718-$1727, $0685 */
/* DAMAGE FLOORS (Dec 24, user's video of the cave west of the dwarves: "the screen flashes and it messes up"). $00:A65A: on
 * the first 8 of the 16 fields of every step on such a floor the game loads the map's 128 colours from $0BDB instead of
 * $0CDB ($06C4; $15:C6DB: inverted and halved; the crystal of the moon ship uses it too). FlashHold froze the picture for 6
 * fields, then took the red colours as the new normal and froze again. With map flashes on Calm such a field is now
 * built with the map's own colours: no flash, and the map glides on. The self-check cannot compare colours then; it
 * checks that every built colour always meets the same colour in the game's picture (the same shapes). */
static int s_recolour;              /* this field: built with the normal colours, f->pic has the inverted ones */
static uint16_t s_inv[128];         /* the inverted colours */
static unsigned long long s_recoloured;
/* The sprites of this field: the game's OAM, and on the world map parked ships further out than the game looks. */
static uint16_t s_oam[256];
static uint8_t s_ohigh[32];
void Ff2Layers_ComfortChanged(void)
{
    if (s_ease >= 0) {
        const char *ce = getenv("FF2_CAMERA_EASE");
        s_ease = ce && ce[0] >= '0' && ce[0] <= '2' ? ce[0] - '0' : 2;
    }
    if (s_rhythm >= 0) {
        const char *rg = getenv("FF2_RHYTHM_GLIDE");
        s_rhythm = s_glide > 0 && !(rg && rg[0] == '0');
    }
    if (s_calm_shake >= 0) {
        const char *e = getenv("FF2_CALM_SHAKE");
        s_calm_shake = e ? atoi(e) != 0 : 1;
    }
    s_calm_start = s_calm_flash = -1;
    s_still_reload = 1;
}
static unsigned long long s_glide_fields, s_glide_pictures, s_group_sum;
static int s_any_blank;             /* the overlay has pixels (blank lines, clip, edge strips) */
static unsigned s_bg_used;          /* BG layers with any texel */
static int s_scale;

/* stats */
static unsigned long long s_fields, s_built, s_exact, s_wrong, s_pictures, s_refused[12];
static const char *const kRefuse[12] = {"forced blank", "other BG mode", "mosaic", "windows",
    "colour math", "clip to black", "setini", "brightness changes", "palette changes",
    "OAM changes", "VRAM changes", "other"};
static int s_on = -1;
/* FF2_LAYERS=gl: OpenGL presenter only (no layers); =nosubmit: build + self-check but never
 * hand the layers to the presenter. For timing A/B tests. */
static int s_mode_nosubmit;
static double s_t_build, s_t_check, s_t_max;
static double Now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

static uint16_t g16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
#define R(y) (f->lines[y])
#define INIDISP(y) (R(y)[0])
#define OBSEL(y) (R(y)[1])
#define BGMODE(y) (R(y)[2])
#define MOSAIC(y) (R(y)[3])
#define BGXSC(y, b) (R(y)[4 + (b)])
#define BGTILE(y) g16(&R(y)[8])
#define HS(y, b) g16(&R(y)[12 + 2 * (b)])
#define VS(y, b) g16(&R(y)[20 + 2 * (b)])
#define TM(y) (R(y)[56])
#define TMW(y) (R(y)[58])
#define CGADSUB(y) (R(y)[60])
#define CGWSEL(y) (R(y)[61])
#define TS(y) (R(y)[57])
#define FIXCOL(y) g16(&R(y)[44])

static uint8_t level(unsigned c, unsigned l)
{
    unsigned v = (2u * c * l + 15u) / 30u;
    return (uint8_t)((v << 3) | (v >> 2));
}

static void UpdateLut(int bright)
{
    if (bright == s_build->lut_bright) return;
    s_build->lut_bright = bright;
    for (unsigned c = 0; c < 32768; c++)
        s_lut[c] = 0xff000000u | (uint32_t)level(c & 31, (unsigned)bright) << 16 |
                   (uint32_t)level((c >> 5) & 31, (unsigned)bright) << 8 | level((c >> 10) & 31, (unsigned)bright);
    s_build->lut_version = ++s_lut_version;
}

/* Mode 1 depth levels (larger = in front). OBJ levels 2, 4, 7, 10. */
static int BgDepth(int bg, int prio, int bg3top)
{
    if (s_menu) { static const uint8_t d[4][2] = {{8, 11}, {7, 10}, {2, 5}, {1, 4}}; return d[bg][prio]; }
    if (bg == 2) return prio ? (bg3top ? 11 : 3) : 1;
    if (bg == 1) return prio ? 8 : 5;
    return prio ? 9 : 6;
}
static const int kObjDepth[4] = {2, 4, 7, 10};
/* mode 0, back to front: 4L 3L S0 4H 3H S1 2L 1L S2 2H 1H S3 */
static const int kObjDepth0[4] = {3, 6, 9, 12};

/* Rigid when scroll and on/off are the same on every visible line. */
/* Rigid when scroll and on/off are the same on (nearly) every visible line. Dec 10 (battles:
 * the enemy layer BG1 bobs by its VOFS, but drawn line 1 keeps VOFS 0 -> the whole layer was
 * "screen-fixed": no glide at all, the Rocs stepped 1 px every 4 fields = the battle shake):
 * the scroll of at least 7/8 of the visible lines is the layer's; the few other lines are
 * built with their own registers at their screen rows (s_odd), exact at the field position. */
static uint8_t s_odd[NL];
static int Rigid(const Ff2Field *f, int bg, int *hs, int *vs)
{
    int first = -1, n = 0, ks = 0;
    int kh[8], kv[8], kc[8];
    for (int y = 0; y < NL; y++) {
        if (INIDISP(y) & 0x80) continue;
        if (first < 0) first = y;
        if ((TM(y) ^ TM(first)) & (1 << bg)) return 0;
        n++;
        int k = 0;
        while (k < ks && (kh[k] != HS(y, bg) || kv[k] != VS(y, bg))) k++;
        if (k == ks) { if (ks == 8) return 0; kh[k] = HS(y, bg); kv[k] = VS(y, bg); kc[k] = 0; ks++; }
        kc[k]++;
    }
    if (first < 0) return 0;
    int best = 0;
    for (int k = 1; k < ks; k++) if (kc[k] > kc[best]) best = k;
    if (kc[best] * 8 < n * 7) return 0;
    *hs = kh[best]; *vs = kv[best];
    for (int y = 0; y < NL; y++)
        s_odd[y] = !(INIDISP(y) & 0x80) && (HS(y, bg) != *hs || VS(y, bg) != *vs);
    return 1;
}

/* BG colour math against the fixed colour, like the engine's PPU (ppu.c line compose, the
 * !addSubscreen branch): add or subtract FIXCOL per channel, halved if CGADSUB bit 6, clamped.
 * Only reached when Refuse() let the field through (CGWSEL bit 1 clear, no window rule). */
static int BgMathOn(const Ff2Field *f, int y, int bg)
{
    return (CGADSUB(y) & (1 << bg)) && ((CGWSEL(y) >> 4) & 3) != 3 && !(CGWSEL(y) & 2);
}
static unsigned BgMath(const Ff2Field *f, int y, unsigned col)
{
    const unsigned cga = CGADSUB(y), c2 = FIXCOL(y) & 0x7fff;
    unsigned out = 0;
    for (int sh = 0; sh < 15; sh += 5) {
        int a = (int)((col >> sh) & 31), b = (int)((c2 >> sh) & 31), v;
        if (cga & 0x80) { v = a - b; if (v < 0) v = 0; }
        else v = a + b;
        if (cga & 0x40) v >>= 1;
        if (v > 31) v = 31;
        out |= (unsigned)v << sh;
    }
    return out;
}

/* BgMath for all 256 palette entries, cached per (field, CGADSUB, fixed colour): the cave
 * dims BG2 on every line, so one table per field replaces a per-pixel calculation. */
static const uint16_t *BgMathTable(const Ff2Field *f, int y)
{
    static uint16_t tab[256];
    static const Ff2Field *kf;
    static unsigned kframe = ~0u, kcga = ~0u, kfix = ~0u;
    const unsigned cga = CGADSUB(y), fix = FIXCOL(y) & 0x7fff;
    if (kf != f || kframe != f->frame || kcga != cga || kfix != fix) {
        for (int i = 0; i < 256; i++) tab[i] = (uint16_t)(BgMath(f, y, f->cgram[i] & 0x7fff) | 0x8000);
        kf = f; kframe = f->frame; kcga = cga; kfix = fix;
    }
    return tab;
}

/* One row of a BG, tile-wise like the PPU: one map entry and plane fetch per 8-pixel unit
 * (Dec 9: per-pixel decoding cost 4.6 ms a field on the main thread and broke the 240
 * rhythm; tile rows are ~3x faster and gave the same 160/160 exact fields offline). */
static int BgRow(const Ff2Field *f, int y, int bg, unsigned my, unsigned mx, int n, Texel *out)
{
    const int bpp = bg == 2 || s_menu ? 2 : 4;
    const int cgbase = s_menu ? bg * 32 : 0;             /* mode 0: 32 colours for each BG */
    const int big = (BGMODE(y) >> (4 + bg)) & 1;
    const unsigned ts = big ? 16 : 8;
    const unsigned wmask = (BGXSC(y, bg) & 1) ? 511 : 255, hmask = (BGXSC(y, bg) & 2) ? 511 : 255;
    const unsigned W = big ? wmask * 2 + 1 : wmask, H = big ? hmask * 2 + 1 : hmask;
    const unsigned base = (BGXSC(y, bg) & 0xfc) << 8;
    const unsigned tadr = ((BGTILE(y) >> (bg * 4)) & 0xf) << 12;
    const unsigned wide = BGXSC(y, bg) & 1;
    const int bg3top = (BGMODE(y) & 8) != 0;
    const unsigned myy = my & H, ty = myy / ts, pyin = myy % ts;
    const uint16_t *mtab = BgMathOn(f, y, bg) ? BgMathTable(f, y) : 0;
    const unsigned rowbase = base + ((ty & 32) ? (wide ? 0x800 : 0x400) : 0) + (ty & 31) * 32;
    int i = 0, any = 0;
    while (i < n) {
        const unsigned mxx = mx & W, tx = mxx / ts, pxin = mxx % ts;
        unsigned e = f->vram[(rowbase + ((tx & 32) ? 0x400 : 0) + (tx & 31)) & 0x7fff];
        if (s_trow) {
            const int left = s_trow_x + i - (int)(pxin & 7);             /* where this 8 px unit starts on the screen */
            if (s_trow == 2 || left <= -8 || left >= 256) {
                const int px = s_tview.x + s_trow_x + i;
                e = Ff2Wide_TileWord(s_tview.map, px >> 4, s_trow_y >> 4, ((s_trow_y >> 3) & 1) * 2 + ((px >> 3) & 1));
            }
        }
        const unsigned hflip = e & 0x4000;
        const unsigned py = (e & 0x8000) ? ts - 1 - pyin : pyin;
        const unsigned unit = pxin & ~7u;
        unsigned ch = e & 0x3ff;
        if (big) ch += ((hflip ? ts - 8 - unit : unit) >> 3) + ((py >> 3) << 4);
        const unsigned a = (tadr + (ch & 0x3ff) * (unsigned)(bpp * 4) + (py & 7)) & 0x7fff;
        const unsigned w0 = f->vram[a], w1 = bpp == 4 ? f->vram[(a + 8) & 0x7fff] : 0;
        const unsigned pal = (e >> 10) & 7;
        const uint16_t depth = (uint16_t)(BgDepth(bg, (e >> 13) & 1, bg3top) << 12 | 0xfff);
        for (unsigned k = pxin & 7; k < 8 && i < n; k++, i++, mx++) {
            const unsigned sh = hflip ? k : 7 - k;
            int c = (int)(((w0 >> sh) & 1) | (((w0 >> (8 + sh)) & 1) << 1));
            if (bpp == 4) c |= (int)((((w1 >> sh) & 1) << 2) | (((w1 >> (8 + sh)) & 1) << 3));
            if (!c) continue;
            const int ci = bpp == 4 ? (int)pal * 16 + c : cgbase + (int)pal * 4 + c;
            out[i][0] = (uint16_t)((f->cgram[ci] & 0x7fff) | 0x8000);
            if (mtab) out[i][0] = mtab[ci];
            out[i][1] = depth;
            any = 1;
        }
    }
    return any;
}

/* FF2 (Dec 14, Kaipo/Toroia water): colour math with the SUB SCREEN. Towns keep CGWSEL $02 (sub screen),
 * CGADSUB $43 (add, halve, BG1 + BG2), TS $11 (BG1 + OBJ): the rippling water layer BG2 is shown half
 * and half with BG1 under it (BG1 against itself = unchanged). Supported: sub-screen BGs = BG1 only
 * (OBJ on the sub screen allowed), math on BG1/BG2, add or subtract, halved or not. Baked into the
 * BG texels at the field's own position (BG1 is built first): BG2 texel = math(BG2, BG1 under it), or
 * + fixed colour without halving where BG1 is transparent (the engine: a backdrop sub pixel is the
 * fixed colour and is not halved). A sprite on the sub screen under the water is not in the bake:
 * the self-check then fails that field (plain picture) - rare. */
static int SubMathOk(const Ff2Field *f, int y)
{
    /* BG1's own math must be "add, halve" against itself (= unchanged, nothing to bake): its trailing
     * edges are copied from the previous field after building, so a non-identity bake would apply twice. */
    if ((CGADSUB(y) & 1) && (CGADSUB(y) & 0xc0) != 0x40) return 0;
    return (TS(y) & 0x0f) == 0x01 && !(CGADSUB(y) & 0x3c) && ((CGWSEL(y) >> 4) & 3) != 3;
}
static int SubMathOn(const Ff2Field *f, int y, int bg)
{
    return (CGWSEL(y) & 2) && (CGADSUB(y) & (1 << bg)) && ((CGWSEL(y) >> 4) & 3) != 3 && !(INIDISP(y) & 0x80);
}
static uint16_t SubMath(unsigned cga, unsigned a, unsigned b, int half)
{
    unsigned out = 0;
    for (int sh = 0; sh < 15; sh += 5) {
        int x = (int)((a >> sh) & 31), z = (int)((b >> sh) & 31), v;
        if (cga & 0x80) { v = x - z; if (v < 0) v = 0; }
        else v = x + z;
        if (half) v >>= 1;
        if (v > 31) v = 31;
        out |= (unsigned)v << sh;
    }
    return (uint16_t)(out | 0x8000);
}
static unsigned long long s_submath_fields;
static uint16_t s_bgraw[LH][LW];   /* BG2 colours before the bake (for WadeBake) */
static unsigned long long s_wade_px, s_wade_fields;
/* Dec 15 (plasma, Misty Cave: "the first cave is shaking a lot"): $0FE4 = $71, a mist over the WHOLE screen that
 * drifts 1 px per 8 fields, mixed half and half with the cave. The cave is inside the baked BG2 texels, so the
 * spread-out drift (up to 7/8 px) moved the cave's picture too and snapped it back 7.5 times a second. Where the
 * see-through layer lies over a detailed BG1 (a colour step to the next pixel on more than 1 in 32 of the screen's
 * pixels), BG2 is shown at the field's own position, moving only with BG1: the drift goes in the game's 1 px steps.
 * Water over plain water keeps the smooth drift. Kept until BG2's settings change (a new map). */
static int s_sub_lock;
static uint32_t s_sub_lock_key;
static unsigned long long s_sub_lock_fields;
static int ColourStep(unsigned a, unsigned b)
{
    return abs((int)(a & 31) - (int)(b & 31)) + abs((int)(a >> 5 & 31) - (int)(b >> 5 & 31)) +
           abs((int)(a >> 10 & 31) - (int)(b >> 10 & 31)) >= 4;
}
static void SubBake(const Ff2Field *f, int bg)
{
    int detail = 0;
    int on = 0;
    for (int y = 0; y < NL && !on; y++) on = SubMathOn(f, y, bg);
    if (!on) return;
    if (bg == 1) ++s_submath_fields;
    for (int ly = 0; ly < LH; ly++) {
        const int sy = ly - MARGIN;
        const int y = sy < 0 ? 0 : sy >= NL ? NL - 1 : sy;
        if (!SubMathOn(f, y, bg)) continue;
        const unsigned cga = CGADSUB(y), fix = FIXCOL(y) & 0x7fff;
        for (int lx = XOFF + s_colx0; lx < XOFF + s_colx1; lx++) {
            uint16_t *t = s_bg[bg][ly][lx];
            if (!(t[0] & 0x8000)) continue;
            if (bg == 1) s_bgraw[ly][lx] = t[0];
            const uint16_t *u = s_bg[0][ly][lx];       /* BG1 = the sub screen (bg 0: itself) */
            /* Dec 15 (user: "the water by that pillar ... is flickering a bit"; Baron castle): the water drifts 1 px
             * per 8 fields and is shown in between, up to 7/8 px off. The texel just behind the pillar's edge then
             * peeks out - mixed half with the PILLAR above it = a grey line, 7 times a second. Water hidden behind
             * BG1 is mixed with what lies under the visible water next to it instead (never seen at the field's
             * own position, so the picture there stays exact). */
            if (bg == 1 && (u[0] & 0x8000) && (u[1] >> 12) > (t[1] >> 12)) {
                static const signed char nb[8][2] = {{-1,0},{1,0},{0,-1},{0,1},{-1,-1},{1,-1},{-1,1},{1,1}};
                for (int k = 0; k < 8; k++) {
                    const int nx = lx + nb[k][0], ny = ly + nb[k][1];
                    if (nx < 0 || nx >= LW || ny < 0 || ny >= LH) continue;
                    const uint16_t *v = s_bg[0][ny][nx], *w = s_bg[1][ny][nx];
                    if (!(w[0] & 0x8000) || ((v[0] & 0x8000) && (v[1] >> 12) > (w[1] >> 12))) continue;
                    u = v;
                    break;
                }
            } else if (bg == 1 && sy >= 0 && sy < NL && lx >= XOFF && lx < XOFF + 255 &&
                       (u[0] & s_bg[0][ly][lx + 1][0] & 0x8000))
                detail += ColourStep(u[0], s_bg[0][ly][lx + 1][0]);
            if (u[0] & 0x8000) t[0] = SubMath(cga, t[0] & 0x7fff, u[0] & 0x7fff, (cga & 0x40) != 0);
            else t[0] = SubMath(cga, t[0] & 0x7fff, fix, 0);
        }
    }
    if (bg == 1) {
        const uint32_t key = s_cur.key[1] & 0x1fff;      /* (without the colour math: it changes in a fade) */
        if (!s_prev.ok || key != s_sub_lock_key) s_sub_lock = 0;
        s_sub_lock_key = key;
        if (detail * 32 > NL * 256) s_sub_lock = 1;
    }
}

/* FF2 (Dec 14): the WORLD MAP is Mode 7 with the identity matrix (A = D = 256, B = C = 0), one setting
 * for the whole field (walking, chocobo, hovercraft; Phase 2): the engine's mode 7 line
 * (ppu.c PpuDrawBackground_mode7) then shows plane pixel (x + M7HOFS, line + M7VOFS) mod 1024 -
 * an ordinary scrolling 1024x1024 layer. Built as BG1 (depth 3: between OBJ priority 0 and 1),
 * so camera, glide, still softening work there. Anything else in mode 7 (the airship's per-line
 * zoom, rotation, flips, EXTBG, M7SEL wrap modes, mixed modes in one field) is refused. */
#define M7(y, i) ((int16_t)g16(&R(y)[28 + 2 * (i)]))
static int M7Hs(const Ff2Field *f, int y) { return ((int16_t)(M7(y, 6) << 3)) >> 3; }
static int M7Vs(const Ff2Field *f, int y) { return ((int16_t)(M7(y, 7) << 3)) >> 3; }
static int FirstVisible(const Ff2Field *f)
{
    int y0 = 0;
    while (y0 < NL - 1 && (INIDISP(y0) & 0x80)) y0++;
    return y0;
}
static int Mode7FlatOk(const Ff2Field *f, int y)
{
    const int y0 = FirstVisible(f);
    if ((BGMODE(y0) & 7) != 7) return 0;                         /* mixed modes in one field */
    /* flat (A = D = 256) or the airship's per-line zoom: A = D > 0, no rotation (B = C = 0) */
    if (M7(y, 0) <= 0 || M7(y, 1) || M7(y, 2) || M7(y, 3) != M7(y, 0)) return 0;
    if (R(y)[10]) return 0;                                       /* M7SEL: wrap, no flips */
    if (R(y)[11] & 0x40) return 0;                                /* EXTBG */
    /* BG2-4 switched on in TM do not matter: mode 7 has only BG1 (+ OBJ) without EXTBG. Dec 16 (user: "when you go into
     * the menu and then you come out and you start running, it's all blurry"): the game comes back to the world map with
     * TM $17 (towns, menus) instead of $11 and may keep it; such fields were refused = 60 Hz, no softening. */
    if (CGWSEL(y) & 1) return 0;                                  /* direct colour */
    for (int i = 4; i < 8; i++) if (M7(y, i) != M7(y0, i)) return 0;   /* one setting per field */
    return 1;
}
static int Mode7Field(const Ff2Field *f) { return (BGMODE(FirstVisible(f)) & 7) == 7; }
static unsigned long long s_m7_fields, s_w_land;
static int Mode7Row(const Ff2Field *f, unsigned my, unsigned mx, int n, Texel *out)
{
    const uint16_t depth = (uint16_t)(3 << 12 | 0xfff);
    const unsigned yy = my & 1023;
    int any = 0;
    for (int i = 0; i < n; i++) {
        const unsigned x = (mx + (unsigned)i) & 1023;
        const unsigned tile = f->vram[((yy >> 3) * 128 + (x >> 3)) & 0x7fff] & 0xff;
        const unsigned pix = f->vram[(tile * 64 + (yy & 7) * 8 + (x & 7)) & 0x7fff] >> 8;
        if (!pix) continue;
        out[i][0] = (uint16_t)((f->cgram[pix] & 0x7fff) | 0x8000);
        out[i][1] = depth;
        any = 1;
    }
    return any;
}

/* FF2 (Dec 14): the AIRSHIP view = Mode 7 with one zoom per line (HDMA: A = D from 768 at the top to
 * 384 at the bottom, B = C = 0, one scroll/centre for the field; Phase 2). It cannot be a shifted
 * texture, so each picture is drawn on the CPU at native size from the field's plane with the
 * engine's own formula (ppu.c PpuDrawBackground_mode7) at an IN-BETWEEN scroll (and zoom, for
 * take-off and landing) between the previous and this field: AirRow(). At t = 1 it is exactly
 * the self-checked field. Submitted as a screen-sized scene layer, new texture each picture. */
typedef struct {
    int on, prev_ok;
    int scene;                  /* one zoom for the whole picture: a planet in space, not a flight */
    int h, v, x0, y0;           /* M7HOFS/VOFS/X/Y (13-bit signed) */
    int a[NL];                  /* zoom per drawn line (0 = blank line) */
    int ph, pv, pa[NL];         /* the previous field's scroll and zoom (prev_ok) */
    int px0, py0;               /* the previous field's centre */
    float za[NL];               /* SHOWN zoom per line at this field (AIR HEIGHT / SmoothZoom) */
    float pza[NL], rza[NL];     /* shown zoom at the previous field; the game's own zoom, smooth */
    double hv;                  /* shown height change this field (64 = ground to full height) */
    int dh, dv;                 /* real move since the previous field (wrapped) */
    double lag[2], plag[2];     /* AIR CAMERA: shown - real, this / previous field (map px) */
    double speed;               /* shown speed this field (map px per field, larger axis) */
    int land;                   /* the bank holds 96 more columns of land (0x8300) */
} AirParams;
static AirParams s_air, s_air_last;
static unsigned long long s_air_fields, s_air_gpu_pictures;
static int Sext13(int v) { return ((int16_t)(v << 3)) >> 3; }
static int AirClip(int c) { return (c & 0x2000) ? (c | ~1023) : (c & 1023); }
/* FF2 airship: where a point of the map shown at screen (x, y) by this field appears when the view is
 * shifted by (sx, sy) map px - the perspective projection, so map sprites stay on their spot. */
static int s_air_hd;            /* this picture's airship view is drawn by the graphics card (Submit) */
static double s_air_t = 1;      /* this picture's t */
static double ZoomAt(const AirParams *A, int y, int game)
{
    if (!s_air_hd) return A->a[y];
    return game ? A->rza[y] : A->pza[y] * (1.0 - s_air_t) + A->za[y] * s_air_t;
}
/* AIR HEIGHT (Dec 15, user: "really blurry when you land the ship and when you go into the sky"): taking
 * off and landing, the game changes the zoom table only every 4th field (4 height steps of 64 at once:
 * 15 jumps a second, up to 12 % of scale at the horizon), and rounds it down to steps of 8. Every table
 * recorded is 256 + n/64 x (full - 256) rounded down, n a multiple of 4; the airship rises 1 px per 4
 * steps, every 4 fields (12 of 12 ramps). So: read n from the top line, spread each jump over its 4
 * fields (T), let the shown height follow T with an eased speed (as the air camera), and draw the zoom
 * from the curve. After landing the view is drawn this way until the shown height is 0 as well. */
/* Dec 15 (the moon ship): the game keeps the table of every height in WRAM (17 heights, 512 bytes each:
 * $7F:0000 the airships, $7F:2200 the moon ship, which climbs to 1024..512 instead of 768..384). The table of
 * the full height is copied by the main thread (guest idle), its steps of 4 smoothed here. */
static uint16_t s_full_raw[NL];
static int s_whale;                 /* $1704 = 6: flying the moon ship */
static float s_full[NL];
static void AirFullPrepare(void)
{
    static uint16_t made_for[NL];
    if (!memcmp(made_for, s_full_raw, sizeof made_for) && s_full[0] > 0) return;
    memcpy(made_for, s_full_raw, sizeof made_for);
    int good = s_full_raw[0] > 400 && s_full_raw[0] < 4000 && s_full_raw[NL - 1] > 256;
    for (int y = 1; y < NL; y++) good &= s_full_raw[y] <= s_full_raw[y - 1];
    for (int y = 0; y < NL; y++) {
        const double q = y / 224.0;         /* (the airships' table as a cubic, if the memory is not it) */
        if (!good) { s_full[y] = (float)(766.127 + q * (-600.636 + q * (296.419 - 80.543 * q))); continue; }
        double s0 = 0, s1 = 0, s2 = 0, t0 = 0, t1 = 0;
        for (int k = -12; k <= 12; k++) {
            if (y + k < 0 || y + k >= NL) continue;
            const double w = 13 - abs(k), v = s_full_raw[y + k];
            s0 += w; s1 += w * k; s2 += w * k * k; t0 += w * v; t1 += w * v * k;
        }
        s_full[y] = (float)((t0 * s2 - t1 * s1) / (s0 * s2 - s1 * s1));
    }
}
static double AirFull(int y) { return s_full[y]; }
static double s_ht, s_he, s_hv;     /* T, the shown height, its speed (steps per field) */
static int s_h_model;               /* the last field's zoom followed the curve */
static float s_zlast[NL];           /* the last field's shown zoom (valid when that field was mode 7) */
/* n of this field's table, or -1 when it is not on the curve. */
static double AirHeight(const Ff2Field *f);
/* Dec 15: FF2's zoom table goes 768 -> 384 in steps of 4, so the map advances very unevenly from line to
 * line (0.1 and 1.5 map px side by side near the bottom). Hidden at native size; at output resolution it
 * would show as bands. A straight line fitted through the 12 lines each side (triangle weights) gives the
 * curve behind the steps. A line more than 6 from its fit (a real jump) keeps its own zoom. */
static void SmoothZoom(AirParams *A)
{
    for (int y = 0; y < NL; y++) {
        A->za[y] = (float)A->a[y];
        if (!A->a[y]) continue;
        double s0 = 0, s1 = 0, s2 = 0, t0 = 0, t1 = 0;
        for (int k = -12; k <= 12; k++) {
            if (y + k < 0 || y + k >= NL || !A->a[y + k]) continue;
            const double w = 13 - abs(k), v = A->a[y + k];
            s0 += w; s1 += w * k; s2 += w * k * k; t0 += w * v; t1 += w * v * k;
        }
        const double det = s0 * s2 - s1 * s1;
        const double fit = det > 1e-6 ? (t0 * s2 - t1 * s1) / det : t0 / s0;
        if (fabs(fit - A->a[y]) <= 6.0) A->za[y] = (float)fit;
    }
}
static double AirMapY(const AirParams *A, double y, int cv, int game)
{
    int y0 = (int)floor(y); if (y0 < 0) y0 = 0; if (y0 > NL - 2) y0 = NL - 2;
    const double f = y - y0;
    const double a0 = A->a[y0] > 0 ? ZoomAt(A, y0, game) : 256, a1 = A->a[y0 + 1] > 0 ? ZoomAt(A, y0 + 1, game) : a0;
    const double m0 = a0 * (double)(y0 + 1 + cv) / 256.0, m1 = a1 * (double)(y0 + 2 + cv) / 256.0;
    return m0 + (m1 - m0) * f;
}
static double AirZoom(const AirParams *A, double y, int game)
{
    int yi = (int)floor(y + 0.5); if (yi < 0) yi = 0; if (yi > NL - 1) yi = NL - 1;
    return A->a[yi] > 0 ? ZoomAt(A, yi, game) : 256;
}
static void AirProject(const AirParams *A, double x, double y, double sx, double sy, double *ox, double *oy)
{
    const int ch = AirClip(A->h - A->x0), cv = AirClip(A->v - A->y0);
    const double my = AirMapY(A, y, cv, 1) - sy;              /* the map row, in the shifted view's terms */
    double lo = -32, hi = NL + 32;                         /* AirMapY grows with y: bisect */
    for (int i = 0; i < 40; i++) { const double mid = (lo + hi) / 2; if (AirMapY(A, mid, cv, 0) < my) lo = mid; else hi = mid; }
    const double y1 = (lo + hi) / 2;
    const double mx = AirZoom(A, y, 1) * (x + ch) / 256.0 - sx;
    const double x1 = mx * 256.0 / AirZoom(A, y1, 0) - ch;
    *ox = x1 - x; *oy = y1 - y;
}

/* One line of the airship view at the field's own H/V/centre, the whole view moved by (sxq, syq) map px
 * in 1/256 (0, 0 = the engine's exact integer path). Dec 14 lesson: FF2 moves the CENTRE (M7X/M7Y) with
 * the scroll (H - X0 stays -120), and with a zoom the centre term moves the view 1:1 in map px while the
 * H term moves it by A/256 - shifting H alone made the in-betweens 1.5-3x too far (blur, then shaking). */
/* LAND BEYOND THE PLANE (step 7): the airship's top line is 1026 px wide on 342, and the soft camera trails up to 64 px more, but the
 * plane holds 1024 px (its columns are right from 488 px left of the centre to 511 right): the top corners showed land from the
 * other side. The world is in WRAM ($7F:5C71, 256 x 64 tiles around the party; 4 characters per tile at $7F:4800 + 128 c): 48
 * columns more on each side come from there (from the moon ship the top line is even 1368 px). The moon (kind 2) is only 1024 px wide: it does wrap. */
#define LAND_L 480
#define LAND_R 504
static struct { int ok; uint8_t tiles[0x4000], chars[0x200]; } s_land;     /* main thread, builder idle */
static const uint16_t *s_land_cols;                       /* AirRow: the columns, or NULL */
static void BuildLand(uint16_t *out, int x0)              /* x0: the view's centre in the plane, 0..1023 */
{
    const int left = (x0 & ~7) - LAND_L - 384, right = (x0 & ~7) + LAND_R;
    const int k = (int)floor((s_world.px * 16 + 8 - x0) / 1024.0 + 0.5) * 1024;          /* plane px -> world px */
    uint8_t *o = (uint8_t *)out;
    for (int y = 0; y < 128; y++) {
        const uint8_t *row = s_land.tiles + ((y >> 1) << 8);
        for (int c = 0; c < 96; c++) {
            const int x = (c < 48 ? left + 8 * c : right + 8 * (c - 48)) + k;
            *o++ = s_land.chars[((y & 1) * 2 + ((x >> 3) & 1)) * 128 + (row[(x >> 4) & 255] & 0x7f)];
        }
    }
}

static void AirRow(const uint16_t *vram, const uint16_t *cgram, int line, int a, int h, int v,
                   int x0, int y0, int sxq, int syq, int xa, int n, Texel *out)
{
    const uint16_t depth = (uint16_t)(3 << 12 | 0xfff);
    const int ch = AirClip(h - x0), cv = AirClip(v - y0);
    const uint32_t startx = (uint32_t)((a * ch) & ~63) + (uint32_t)(x0 * 256 + sxq);
    const uint32_t starty = (uint32_t)((a * line) & ~63) + (uint32_t)((a * cv) & ~63) +
                            (uint32_t)(y0 * 256 + syq);
    uint32_t xpos = startx + (uint32_t)(a * xa);          /* from screen x = xa on */
    const uint32_t ypos = starty;
    const int left = (x0 & ~7) - LAND_L, right = (x0 & ~7) + LAND_R;
    for (int x = 0; x < n; x++, xpos += (uint32_t)a) {
        unsigned tile = vram[((ypos >> 11 & 0x7f) * 128 + (xpos >> 11 & 0x7f)) & 0x7fff] & 0xff;
        if (s_land_cols) {
            const int px = (int32_t)xpos >> 8;
            const int col = px < left ? (px - left + 384) >> 3 : px >= right && px < right + 384 ? 48 + ((px - right) >> 3) : -1;
            if (col >= 0) tile = ((const uint8_t *)s_land_cols)[(ypos >> 11 & 0x7f) * 96 + (unsigned)col];
        }
        const unsigned pix = vram[(tile * 64 + (ypos >> 8 & 7) * 8 + (xpos >> 8 & 7)) & 0x7fff] >> 8;
        out[x][0] = pix ? (uint16_t)((cgram[pix] & 0x7fff) | 0x8000) : 0;
        out[x][1] = depth;
    }
}

static double AirHeight(const Ff2Field *f)
{
    const int y0 = FirstVisible(f);
    if (y0 > 2) return -1;
    AirFullPrepare();
    const double n = 64.0 * (M7(y0, 0) - 256) / (s_full_raw[0] > 400 && s_full_raw[0] < 4000 ? s_full_raw[0] - 256 : 512);
    if (n < 0 || n > 64) return -1;
    for (int y = y0; y < NL; y++)
        if (!(INIDISP(y) & 0x80) && fabs(256 + n / 64.0 * (AirFull(y) - 256) - M7(y, 0)) > 10.0) return -1;
    return n;
}
/* One field of the shown height; cont = the previous field was mode 7 too (else start at n). */
static void AirHeightStep(double n, int cont)
{
    if (n < 0) { s_h_model = 0; s_hv = 0; return; }
    if (!cont || !s_h_model) { s_ht = s_he = n; s_hv = 0; s_h_model = 1; return; }
    const double dn = n - s_ht;
    s_ht += dn > 1 ? 1 : dn < -1 ? -1 : dn;
    if (s_ease <= 0) { s_hv = s_ht - s_he; s_he = s_ht; return; }
    const double acc = s_ease >= 2 ? 0.125 : 0.25, d = s_ht - s_he, ad = fabs(d);
    const double vt = (d >= 0 ? 1 : -1) * acc * (-1.0 + sqrt(1.0 + 8.0 * ad / acc)) / 2.0;
    double w = vt;
    if (w > s_hv + acc) w = s_hv + acc;
    if (w < s_hv - acc) w = s_hv - acc;
    if (ad <= acc && fabs(s_hv) <= acc) w = d;
    s_hv = w; s_he += w;
    if (s_he < 0) { s_he = 0; s_hv = 0; }
}

static void BuildBg(const Ff2Field *f, int bg)
{
    memset(s_bg[bg], 0, sizeof s_bg[bg]);
    int hs = 0, vs = 0;
    const int m7 = Mode7Field(f);
    if ((m7 && bg) || (bg == 3 && !s_menu)) { s_cur.rigid[bg] = 0; s_cur.key[bg] = 0; return; }   /* mode 7: BG1 only */
    const int rigid = m7 ? 1 : Rigid(f, bg, &hs, &vs);
    if (m7 && !bg) {
        const int y0 = FirstVisible(f);
        int flat = 1;
        for (int y = 0; y < NL; y++) if (!(INIDISP(y) & 0x80) && M7(y, 0) != 256) flat = 0;
        const int cont = s_prev.ok && (s_prev.key[0] == 1u << 30 || s_prev.key[0] == 1u << 29);
        /* Dec 15 (flying to the moon): the trip through space is mode 7 with ONE zoom for all lines (a planet
         * growing or shrinking) and a sky of star sprites. Those are no map objects: sized by the zoom
         * like the parked hovercraft, each star became a big square. */
        int scene = !flat;
        for (int y = y0 + 1; y < NL; y++) if (!(INIDISP(y) & 0x80) && M7(y, 0) != M7(y0, 0)) scene = 0;
        const double hn = scene ? -1 : AirHeight(f);
        AirHeightStep(hn, cont);
        /* landed, but the shown view is still coming down: keep drawing it as the airship view */
        if (flat && cont && s_air_last.on && s_h_model && s_he > 0.02 &&
            Sext13(M7(y0, 6)) - Sext13(M7(y0, 4)) == s_air_last.h - s_air_last.x0 &&
            Sext13(M7(y0, 7)) - Sext13(M7(y0, 5)) == s_air_last.v - s_air_last.y0) flat = 0;
        else if (flat) {
            if (s_h_model) { s_ht = s_he = 0; s_hv = 0; }
            for (int y = 0; y < NL; y++) s_zlast[y] = 256;
        }
        if (!flat) {
            /* AIRSHIP: per-line zoom; built at the field's own position (screen part only, no
             * camera) for the self-check; the pictures are drawn by Submit with AirRow. */
            s_air.on = 1; s_air.scene = scene;
            s_air.h = Sext13(M7(y0, 6)); s_air.v = Sext13(M7(y0, 7));
            s_air.x0 = Sext13(M7(y0, 4)); s_air.y0 = Sext13(M7(y0, 5));
            for (int y = 0; y < NL; y++) s_air.a[y] = (INIDISP(y) & 0x80) || !(TM(y) & 1) ? 0 : M7(y, 0);
            s_air.prev_ok = s_prev.ok && s_air_last.on;
            if (s_air.prev_ok) {
                s_air.ph = s_air_last.h; s_air.pv = s_air_last.v;
                s_air.px0 = s_air_last.x0; s_air.py0 = s_air_last.y0;
                memcpy(s_air.pa, s_air_last.a, sizeof s_air.pa);
            }
            /* AIR CAMERA (Dec 14, user: "blur flash when the airship starts/stops, like the hero before
             * the soft camera"): the airship goes 0 -> 8 map px per field in one field. The SHOWN view
             * eases: its speed changes by at most `acc` per field (Camera Soft 0.5 = 16 fields to full
             * speed, Gentle 1, Instant = the real view) and brakes so it stops exactly on the real view
             * (braking curve, no overshoot). Trails ~60 px at full speed (the plane is good ~420 px out). */
            {
                static double e_lag[2], e_w[2];
                s_air.dh = s_air.dv = 0;
                if (s_air.prev_ok) {
                    /* the view moves with the CENTRE (see AirRow) */
                    int dh = (s_air.x0 - s_air.px0) & 1023, dv = (s_air.y0 - s_air.py0) & 1023;
                    if (dh >= 512) dh -= 1024;
                    if (dv >= 512) dv -= 1024;
                    s_air.dh = dh; s_air.dv = dv;
                }
                /* Dec 14 (air1.log): acc 0.5 swung the lag to 188 px when turning back (reset at 96 =
                 * the "jumps"). Now Soft 1.0 (8 fields), Gentle 2.0; braking against the real direction
                 * twice as quick; the lag capped at 64 (python model: reversal speed change <= 2 px). */
                const double acc0 = scene ? 0.0 : s_ease >= 2 ? 1.0 : s_ease == 1 ? 2.0 : 0.0;
                const int mv[2] = {s_air.dh, s_air.dv};
                s_air.speed = 0;
                for (int a = 0; a < 2; a++) {
                    s_air.plag[a] = e_lag[a];
                    const double acc = (e_w[a] * mv[a] < 0) ? 2.0 * acc0 : acc0;
                    if (!s_air.prev_ok || acc <= 0 || abs(mv[a]) > 32) { e_lag[a] = 0; e_w[a] = 0; s_air.plag[a] = 0; }
                    else {
                        /* in shown terms: shown += w; real += mv; lag = shown - real */
                        const double d = -(e_lag[a] - mv[a]);         /* real - shown before this step */
                        /* largest speed that can still brake to 0 at -acc per field within |d|:
                         * w + (w - acc) + ... = w (w / acc + 1) / 2 = |d| (no overshoot; checked offline) */
                        const double ad = fabs(d);
                        const double vt = (d >= 0 ? 1 : -1) * (ad > 0 ? acc * (-1.0 + sqrt(1.0 + 8.0 * ad / acc)) / 2.0 : 0.0);
                        double w = vt;
                        if (w > e_w[a] + acc) w = e_w[a] + acc;
                        if (w < e_w[a] - acc) w = e_w[a] - acc;
                        if (ad <= acc && fabs(e_w[a]) <= acc) w = d;  /* settle onto the real view */
                        double nl = e_lag[a] + w - mv[a];
                        if (nl > 64) { nl = 64; w = nl - e_lag[a] + mv[a]; }
                        if (nl < -64) { nl = -64; w = nl - e_lag[a] + mv[a]; }
                        e_w[a] = w;
                        e_lag[a] = nl;
                    }
                    s_air.lag[a] = e_lag[a];
                    if (fabs(e_w[a]) > s_air.speed) s_air.speed = fabs(e_w[a]);
                }
                if (acc0 <= 0 && s_air.prev_ok) s_air.speed = abs(s_air.dh) > abs(s_air.dv) ? abs(s_air.dh) : abs(s_air.dv);
            }
            if (s_h_model) {
                for (int y = 0; y < NL; y++) {
                    s_air.za[y] = (float)(256 + s_he / 64.0 * (AirFull(y) - 256));
                    s_air.rza[y] = (float)(256 + hn / 64.0 * (AirFull(y) - 256));
                }
                s_air.hv = s_hv;
            } else {
                SmoothZoom(&s_air);
                memcpy(s_air.rza, s_air.za, sizeof s_air.rza);
                s_air.hv = 0;
            }
            int step_ok = cont;                     /* a cut to another scale is not a zoom */
            if (scene && cont) {
                const double a = s_zlast[NL / 2], b = s_air.za[NL / 2];
                if (a > b * 1.5 || b > a * 1.5) step_ok = 0;
            }
            memcpy(s_air.pza, step_ok ? s_zlast : s_air.za, sizeof s_air.pza);
            memcpy(s_zlast, s_air.za, sizeof s_zlast);
            memcpy(s_build->m7, f->vram, sizeof f->vram);
            memcpy(s_build->m7 + 0x8000, f->cgram, sizeof f->cgram);
            for (int y = 0; y < 256; y++) {
                const int on = y < NL && s_air.a[y];
                s_build->m7[0x8100 + y] = on ? (uint16_t)fmin(s_air.za[y] * 16.0 + 0.5, 65535.0) : 0;
                s_build->m7[0x8200 + y] = on ? (uint16_t)fmin(s_air.pza[y] * 16.0 + 0.5, 65535.0) : 0;
            }
            s_air.land = !scene && s_land.ok;       /* in the old shape too: from the moon ship the GAME shows wrong land in the top right corner */
            if (s_air.land) { BuildLand(s_build->m7 + 0x8300, s_air.x0 & 1023); ++s_w_land; }
            s_land_cols = s_air.land ? s_build->m7 + 0x8300 : NULL;
            int any = 0;
            for (int sy = 0; sy < NL; sy++) {
                if (!s_air.a[sy]) continue;
                AirRow(f->vram, f->cgram, sy + 1, s_air.a[sy], s_air.h, s_air.v,
                       s_air.x0, s_air.y0, 0, 0, s_wmap ? -EXT : 0, s_wmap ? WIDE : 256, &s_bg[0][sy + MARGIN][s_wmap ? MARGIN : XOFF]);
                if (s_air.land) {        /* the moon ship sees 540 px to the right: the GAME shows wrong land in that corner. The self-check needs
                                          * its picture; what is shown (Submit) has the real land. */
                    s_land_cols = NULL;
                    AirRow(f->vram, f->cgram, sy + 1, s_air.a[sy], s_air.h, s_air.v, s_air.x0, s_air.y0, 0, 0, 0, 256, &s_bg[0][sy + MARGIN][XOFF]);
                    s_land_cols = s_build->m7 + 0x8300;
                }
                any = 1;
            }
            s_cur.rigid[0] = 0; s_cur.key[0] = 1u << 29;
            if (any) s_bg_used |= 1u;
            ++s_air_fields;
            return;
        }
        hs = M7Hs(f, y0) & 1023; vs = M7Vs(f, y0) & 1023;
        for (int y = 0; y < NL; y++) s_odd[y] = 0;
        ++s_m7_fields;
    }
    int any = 0;
    s_cur.rigid[bg] = rigid; s_cur.hs[bg] = hs; s_cur.vs[bg] = vs;
    {
        int y0 = 0;
        while (y0 < NL - 1 && (INIDISP(y0) & 0x80)) y0++;
        s_cur.key[bg] = (uint32_t)BGXSC(y0, bg) | (uint32_t)((BGTILE(y0) >> (bg * 4)) & 0xf) << 8 |
                        (uint32_t)((BGMODE(y0) >> (4 + bg)) & 1) << 12;
        /* the colour math baked into the texels is part of the key: a change (fade of the
         * fixed colour, math switched on/off) starts a new chain, so no trailing edge or glide
         * mixes texels made with different math */
        if (BgMathOn(f, y0, bg))
            s_cur.key[bg] |= 1u << 13 | (uint32_t)((CGADSUB(y0) >> 6) & 3) << 14 | (uint32_t)(FIXCOL(y0) & 0x7fff) << 16;
        if (SubMathOn(f, y0, bg))
            s_cur.key[bg] |= 1u << 31 | 1u << 13 | (uint32_t)((CGADSUB(y0) >> 6) & 3) << 14 | (uint32_t)(FIXCOL(y0) & 0x7fff) << 16;
        /* Dec 10 (jump4): the map wraps at its own size (256/512 px, x2 with 16x16 tiles), and
         * FFMQ keeps its scroll registers inside it: walking right goes 511 -> 0 (a "move" of
         * -511), walking down 255 -> 0. Moves were wrapped at 1024, so each wrap looked like a
         * cut: no glide for that field and the steady camera reset (a 1 px jump) - the jump
         * "stutter" every ~8.5 s of walking left/right (512 px at 60 px/s). */
        const int big = (BGMODE(y0) >> (4 + bg)) & 1;
        const int wmap = (BGXSC(y0, bg) & 1) ? 512 : 256, hmap = (BGXSC(y0, bg) & 2) ? 512 : 256;
        s_cur.ww[bg] = big ? wmap * 2 : wmap;
        s_cur.wh[bg] = big ? hmap * 2 : hmap;
        if (s_menu) s_cur.key[bg] |= 1u << 28;
        if (m7) { s_cur.key[bg] = 1u << 30; s_cur.ww[bg] = s_cur.wh[bg] = 1024; }
    }
    const int cx0 = s_town && bg == 2 ? -MARGIN : s_colx0, cx1 = s_town && bg == 2 ? 256 + MARGIN : s_colx1;
    const int tmap = s_town && bg == 0;
    const int y00 = FirstVisible(f);
    const int blocks = !s_menu && (MOSAIC(y00) & (1 << bg)) ? (MOSAIC(y00) >> 4) + 1 : 1;
    s_trow_x = cx0;
    if (blocks > 1) {
        /* MOSAIC (only towns and the world map get here, see Refuse): each block shows its top left pixel; columns count from the old
         * left edge, lines from 1 (the PPU). The layer still follows the soft camera, which may be up to 12 px behind when the
         * curtain starts: so it is built beyond the screen too, and the blocks glide the last bit instead of jumping. */
        static Texel row[LW];
        int have = -10000;
        for (int sy = rigid ? -MARGIN : 0; sy < (rigid ? NL + MARGIN : NL); sy++) {
            int y = sy < 0 ? 0 : sy >= NL ? NL - 1 : sy;
            if (INIDISP(y) & 0x80) { if (!rigid) continue; y = y00; }
            if (!(TM(y) & (1 << bg))) continue;
            const int from = sy + 1 - (((sy + 1) % blocks) + blocks) % blocks;
            if (from != have) {
                have = from;
                memset(row, 0, sizeof row);
                s_trow = !tmap ? 0 : sy < 0 || sy >= NL ? 2 : 1; s_trow_y = s_tview.y + from;
                const unsigned my = (unsigned)(from + (rigid ? vs : VS(y, bg))), mx = (unsigned)((rigid ? hs : HS(y, bg)) + cx0);
                any |= m7 ? Mode7Row(f, my, mx, cx1 - cx0, &row[XOFF + cx0]) : BgRow(f, y, bg, my, mx, cx1 - cx0, &row[XOFF + cx0]);
                s_trow = 0;
            }
            for (int x = cx0; x < cx1; x++) {
                int bx = x - ((x % blocks) + blocks) % blocks;
                if (bx < cx0) bx = cx0;
                memcpy(s_bg[bg][sy + MARGIN][x + XOFF], row[bx + XOFF], sizeof(Texel));
            }
        }
    } else
    for (int ly = 0; ly < LH; ly++) {
        const int sy = ly - MARGIN;
        const int y = sy < 0 ? 0 : sy >= NL ? NL - 1 : sy;
        s_trow = !tmap ? 0 : sy < 0 || sy >= NL ? 2 : 1;
        s_trow_y = s_tview.y + sy + 1;
        if (rigid) {
            if (!(TM(y) & (1 << bg))) continue;             /* rigid and off everywhere */
            if (sy >= 0 && sy < NL && s_odd[sy])            /* a line with its own scroll */
                any |= BgRow(f, y, bg, (unsigned)(sy + 1 + VS(y, bg)), (unsigned)(HS(y, bg) + cx0), cx1 - cx0, &s_bg[bg][ly][XOFF + cx0]);
            else if (m7)
                any |= Mode7Row(f, (unsigned)(sy + 1 + vs), (unsigned)(hs + s_colx0), s_colx1 - s_colx0, &s_bg[bg][ly][XOFF + s_colx0]);
            else
                any |= BgRow(f, y, bg, (unsigned)(sy + 1 + vs), (unsigned)(hs + cx0), cx1 - cx0, &s_bg[bg][ly][XOFF + cx0]);
        } else {
            if (sy < 0 || sy >= NL || (INIDISP(y) & 0x80) || !(TM(y) & (1 << bg))) continue;
            s_trow = 0;
            any |= BgRow(f, y, bg, (unsigned)(sy + 1 + VS(y, bg)), (unsigned)HS(y, bg), 256, &s_bg[bg][ly][XOFF]);
        }
    }
    s_trow = 0;
    /* The start of a battle: the enemies (BG1) slide in from the left by the scroll of their lines, 36 px a field; what is still
     * left of the old edge is in video memory and is shown on the wide picture (from behind: the same at the right). 256 = hidden. */
    if (s_wbat && bg == 0 && blocks == 1)
        for (int y = 0; y < NL; y++) {
            const int h = HS(y, 0) & 511;
            if ((INIDISP(y) & 0x80) || !(TM(y) & 1) || !h || h == 256) continue;
            int x0 = h < 256 ? -h : 256, x1 = h < 256 ? 0 : 768 - h;
            if (x0 < -XOFF) x0 = -XOFF;
            if (x1 > 256 + XOFF) x1 = 256 + XOFF;
            if (x1 > x0) any |= BgRow(f, y, 0, (unsigned)(y + 1 + VS(y, 0)), (unsigned)(h + x0), x1 - x0, &s_bg[0][y + MARGIN][XOFF + x0]);
        }
    /* FF2: sub-screen math baked here, before the trailing edges are copied (those are already baked).
     * BG1 against itself is add+halve = unchanged (SubMathOk), so only BG2 (and BG3) are baked. */
    if (bg != 0) SubBake(f, bg);
    /* Dec 10 (user's phone video: a thin wrong strip at the top edge walking down, at the
     * left edge walking right): the eased camera trails up to 12 px, so the TRAILING edge
     * shows map just outside the real screen. FFMQ streams new rows/columns into the map
     * slots there (the map wraps: 256 px tall, 32 px more than the screen), so VRAM no longer
     * holds what was there. Take the trailing margins from the previous field's texture
     * (same world place: shifted by this field's move), where they were on screen or copied
     * the same way; the leading margins and the screen itself stay freshly built. */
    /* (the wide world map: its plane is right all around, nothing to keep) */
    /* (a town: BG1's from the map, BG2 is complete in video memory) */
    if (rigid && blocks == 1 && any && !(m7 && s_wmap) && !(s_town && bg < 2) && s_prevbank && s_prev.ok && s_prev.rigid[bg] && s_prev.key[bg] == s_cur.key[bg]) {
        int dx = (hs - s_prev.hs[bg]) & (s_cur.ww[bg] - 1), dy = (vs - s_prev.vs[bg]) & (s_cur.wh[bg] - 1);
        if (dx >= s_cur.ww[bg] / 2) dx -= s_cur.ww[bg];
        if (dy >= s_cur.wh[bg] / 2) dy -= s_cur.wh[bg];
        if (abs(dx) <= GLIDE_MAX && abs(dy) <= GLIDE_MAX) {
            Texel (*old)[LW] = s_prevbank->bg[bg];
            for (int ly = 0; ly < LH; ly++) {
                const int top = ly < MARGIN, bottom = ly >= MARGIN + NL;
                const int oy = ly + dy;
                if (oy < 0 || oy >= LH) continue;
                for (int lx = XOFF - MARGIN; lx < XOFF + 256 + MARGIN; lx++) {
                    const int left = lx < XOFF, right = lx >= XOFF + 256;
                    if (!((top && dy >= 0) || (bottom && dy <= 0) || (left && dx >= 0) || (right && dx <= 0))) {
                        if (!left && !right) lx = XOFF + 255;          /* skip the screen part */
                        continue;
                    }
                    const int ox = lx + dx;
                    if (ox < XOFF - MARGIN || ox >= XOFF + 256 + MARGIN) continue;
                    s_bg[bg][ly][lx][0] = old[oy][ox][0];
                    s_bg[bg][ly][lx][1] = old[oy][ox][1];
                }
            }
            ++s_trail_copies;
        }
    }
    if (any) s_bg_used |= 1u << bg;
}

/* Menus: the only box of a BG, in this field's screen px; its nine tiles into art. */
static int FindBox(const Ff2Field *f, int bg, int rc[4], Texel art[24][24])
{
    const int y0 = FirstVisible(f);
    const int w = (BGXSC(y0, bg) & 1) ? 64 : 32, h = (BGXSC(y0, bg) & 2) ? 64 : 32;
    const unsigned base = (BGXSC(y0, bg) & 0xfc) << 8;
    int cx[4], cy[4], n[4] = {0, 0, 0, 0};
    unsigned entry = 0;
    if ((BGMODE(y0) >> (4 + bg)) & 1) return 0;                      /* (16 px tiles: not in FF2's menus) */
#define MAPAT(tx, ty) f->vram[(base + (((ty) & 32) ? (w == 64 ? 0x800u : 0x400u) : 0) + (((tx) & 32) ? 0x400u : 0) + \
                              (unsigned)((ty) & 31) * 32 + (unsigned)((tx) & 31)) & 0x7fff]
    for (int ty = 0; ty < h; ty++)
        for (int tx = 0; tx < w; tx++) {
            const unsigned e = MAPAT(tx, ty);
            const unsigned id = e & 0x3ff;
            const int k = id == 0xf7 ? 0 : id == 0xf9 ? 1 : id == 0xfc ? 2 : id == 0xfe ? 3 : -1;
            if (k < 0) continue;
            if (n[k]++) return 0;
            cx[k] = tx; cy[k] = ty;
            if (!k) entry = e;
        }
    if (n[0] != 1 || n[1] != 1 || n[2] != 1 || n[3] != 1) return 0;
    if (cy[0] != cy[1] || cy[2] != cy[3] || cx[0] != cx[2] || cx[1] != cx[3] || (entry & 0xc000)) return 0;
    const int bw = (cx[1] - cx[0] + 1) * 8, bh = (cy[2] - cy[0] + 1) * 8;
    if (bw < 24 || bh < 24) return 0;                                /* (also a box across the map's end) */
    /* four corners of one box, not of two boxes half drawn: its edges must be there */
    for (int tx = cx[0] + 1; tx < cx[1]; tx++)
        if ((MAPAT(tx, cy[0]) & 0x3ff) != 0xf8 || (MAPAT(tx, cy[2]) & 0x3ff) != 0xfd) return 0;
    for (int ty = cy[0] + 1; ty < cy[2]; ty++)
        if ((MAPAT(cx[0], ty) & 0x3ff) != 0xfa || (MAPAT(cx[1], ty) & 0x3ff) != 0xfb) return 0;
#undef MAPAT
    const int size[2] = {bw, bh}, wrap[2] = {w * 8, h * 8}, scr[2] = {256, NL};
    const int at[2] = {cx[0] * 8 - s_cur.hs[bg], cy[0] * 8 - s_cur.vs[bg] - 1};   /* screen row 0 = line 1 */
    for (int a = 0; a < 2; a++) {                                    /* the copy with the most on the screen */
        int best = 0, p0 = ((at[a] % wrap[a]) + wrap[a]) % wrap[a];
        for (int p = p0 - wrap[a]; p <= p0; p += wrap[a]) {
            const int lo = p > 0 ? p : 0, hi = p + size[a] < scr[a] ? p + size[a] : scr[a];
            if (hi - lo > best) { best = hi - lo; rc[a] = p; rc[a + 2] = p + size[a]; }
        }
        if (best <= 0) return 0;                                     /* not on the screen */
    }
    static const uint8_t id[9] = {0xf7, 0xf8, 0xf9, 0xfa, 0xff, 0xfb, 0xfc, 0xfd, 0xfe};
    const unsigned tadr = ((BGTILE(y0) >> (bg * 4)) & 0xf) << 12, pal = (entry >> 10) & 7;
    const uint16_t depth = (uint16_t)(BgDepth(bg, (entry >> 13) & 1, 0) << 12 | 0xfff);
    memset(art, 0, sizeof(Texel) * 24 * 24);
    for (int k = 0; k < 9; k++)
        for (int y = 0; y < 8; y++) {
            const unsigned v = f->vram[(tadr + id[k] * 8u + (unsigned)y) & 0x7fff];
            for (int x = 0; x < 8; x++) {
                const unsigned c = ((v >> (7 - x)) & 1) | ((v >> (15 - x)) & 1) << 1;
                if (!c) continue;
                Texel *t = &art[k / 3 * 8 + y][k % 3 * 8 + x];
                (*t)[0] = (uint16_t)((f->cgram[bg * 32 + (int)pal * 4 + (int)c] & 0x7fff) | 0x8000);
                (*t)[1] = depth;
            }
        }
    return 1;
}
static void MenuBoxes(const Ff2Field *f)
{
    for (int bg = 0; bg < NBG; bg++) {
        MenuBox *b = &s_box[bg];
        const int had = s_boxr_ok[bg] && s_prev.ok && s_prev.rigid[bg] && s_prev.key[bg] == s_cur.key[bg];
        int old[4];
        memcpy(old, s_boxr[bg], sizeof old);
        b->on = 0;
        s_boxr_ok[bg] = s_menu && s_glide && s_cur.rigid[bg] && (s_bg_used & (1u << bg)) && FindBox(f, bg, b->cur, b->art);
        if (!s_boxr_ok[bg]) continue;
        memcpy(s_boxr[bg], b->cur, sizeof b->cur);
        if (!had) continue;
        const int d[2] = {Wrap(s_cur.hs[bg] - s_prev.hs[bg], s_cur.ww[bg]), Wrap(s_cur.vs[bg] - s_prev.vs[bg], s_cur.wh[bg])};
        if (d[0] != s_bg_dx[bg] || d[1] != s_bg_dy[bg]) continue;    /* a cut: no glide */
        int changed = 0;
        for (int k = 0; k < 4; k++) {
            b->prev[k] = old[k] - d[k & 1];                          /* where the layer has carried it since */
            const int e = abs(b->cur[k] - b->prev[k]);
            if (e > 8) { changed = 0; break; }
            changed |= e;
        }
        b->on = changed != 0;
        s_box_steps += (unsigned)b->on;
    }
}
/* The layer's texels with the box on its way (u = 1 - t of the step still to go). */
static void BoxPicture(const MenuBox *b, Texel (*src)[LW], double u, Texel (*out)[LW])
{
    int e[4];
    memcpy(out, src, sizeof(Texel) * LH * LW);
    for (int k = 0; k < 4; k++) e[k] = b->cur[k] + (int)floor((b->prev[k] - b->cur[k]) * u + 0.5);
    for (int ly = 0; ly < LH; ly++) {
        const int y = ly - MARGIN, iny = y >= e[1] && y < e[3], wasy = y >= b->cur[1] && y < b->cur[3];
        if (!iny && !wasy) continue;
        const int by = !iny ? 0 : y - e[1] < 8 ? y - e[1] : e[3] - y <= 8 ? 24 - (e[3] - y) : -1;
        const int oldy = y >= b->cur[1] + 8 && y < b->cur[3] - 8;
        for (int lx = 0; lx < LW; lx++) {
            const int x = lx - XOFF, inx = x >= e[0] && x < e[2], wasx = x >= b->cur[0] && x < b->cur[2];
            if (iny && inx) {
                const int bx = x - e[0] < 8 ? x - e[0] : e[2] - x <= 8 ? 24 - (e[2] - x) : -1;
                if (bx < 0 && by < 0 && oldy && x >= b->cur[0] + 8 && x < b->cur[2] - 8) continue;   /* inside: as it is */
                memcpy(out[ly][lx], b->art[by < 0 ? 8 + (ly & 7) : by][bx < 0 ? 8 + (x & 7) : bx], sizeof(Texel));
            } else if (wasy && wasx) out[ly][lx][0] = out[ly][lx][1] = 0;
        }
    }
}

/* Each sprite slot's screen position this field; groups by the move since the previous
 * built field (group 0 = still). */
static int Wrap(int d, int m) { d &= m - 1; return d >= m / 2 ? d - m : d; }
/* A sprite whose previous place is unknown (new, or its OAM slot now holds another object -
 * FFMQ reshuffles its slots every 16 fields): assume it is still on the map, i.e. it moved
 * with the camera. Dec 10 (glide-wm3): such slots fell into group 0 (no glide, no camera
 * lag) for that field: on the world map the town / cave / battlefield icons jumped by the
 * soft camera's lag (up to ~8 px) every 16 fields while walking - fine when standing. */
static int GroupFor(int dx, int dy, int hud, const float lp[2], const float lc[2])
{
    int g = 1;
    while (g < s_ngrp && (s_grp_air[g] || s_grp_dx[g] != dx || s_grp_dy[g] != dy || s_grp_hud[g] != hud ||
                          s_grp_lp[g][0] != lp[0] || s_grp_lp[g][1] != lp[1] ||
                          s_grp_lc[g][0] != lc[0] || s_grp_lc[g][1] != lc[1])) g++;
    if (g == s_ngrp) {
        if (s_ngrp == MAX_GROUPS) return 0;
        s_grp_dx[g] = dx; s_grp_dy[g] = dy; s_grp_hud[g] = hud; s_grp_air[g] = 0;
        s_grp_lp[g][0] = lp[0]; s_grp_lp[g][1] = lp[1];
        s_grp_lc[g][0] = lc[0]; s_grp_lc[g][1] = lc[1];
        s_ngrp++;
    }
    return g;
}

/* OAM x (9 bits). On the wide world map 256..447 lie at the right of the old picture, not far at the left. */
static uint8_t s_added[128];                             /* slots filled by AddPeople / AddRunners in this field */
static int ObjX(int idx)
{
    const int x = (s_oam[idx] & 0xff) | (((s_ohigh[idx >> 3] >> (idx & 7)) & 1) << 8);
    return x >= (s_wmap || s_town || s_added[idx >> 1] ? 448 : 256) ? x - 512 : x;      /* (battles park sprites at x 384 and 492) */
}
/* World map, wide: a parked ship just outside the old picture. The game draws it to about 48 px beyond the edge (motion.bin
 * of run-wide1: always the same slots, tiles and offsets from its map tile), the wide picture sees 59 px: the
 * missing sprites go into the slots the game uses itself, so nothing pops in or changes hands visibly. */
static void AddShips(const Ff2Field *f)
{
    static const struct { uint8_t slot, n; signed char at[16][2]; uint16_t tile[16]; } kShip[4] = {
        {96, 4, {{0, 1}, {8, 1}, {0, 9}, {8, 9}}, {0x3858, 0x3859, 0x385a, 0x385b}},                 /* hovercraft */
        {91, 4, {{0, 1}, {8, 1}, {0, 9}, {8, 9}}, {0x3888, 0x3889, 0x388a, 0x388b}},                 /* Enterprise */
        {85, 5, {{-8, 9}, {0, 1}, {8, 1}, {0, 9}, {8, 9}}, {0x3cf0, 0x3ce8, 0x3ce9, 0x3cea, 0x3ceb}},   /* Falcon */
        {104, 16, {{-8, -2}, {0, -2}, {8, -2}, {16, -2}, {-8, 6}, {0, 6}, {8, 6}, {16, 6},              /* moon ship; its upper half: slots 73-80 */
                   {-8, -18}, {0, -18}, {8, -18}, {16, -18}, {-8, -10}, {0, -10}, {8, -10}, {16, -10}},
                  {0x2f22, 0x2f23, 0x2f24, 0x2f25, 0x2f26, 0x2f27, 0x2f28, 0x2f0d,
                   0x2f1a, 0x2f1b, 0x2f0d, 0x2f1d, 0x2f1e, 0x2f1f, 0x2f20, 0x2f21}}};
    if (!s_wmap || M7(NL / 2, 0) != 256 || s_world.kind > 2 || s_world.fx || !(TM(NL / 2) & 0x10)) return;
    const int hs = M7Hs(f, NL / 2) & 1023, vs = M7Vs(f, NL / 2) & 1023;
    int any = 0;                                    /* the game shows its sprites (not entering or leaving) */
    for (int i = 73; i < 112 && !any; i++) any = (s_oam[2 * i] >> 8) < NL;
    if (!any) return;
    for (int k = 0; k < 4; k++) {
        const uint8_t *q = &s_world.ship[4 * k];
        if (!q[0] || q[3] != s_world.kind || s_world.ride == k + 3) continue;
        if (abs((int8_t)(uint8_t)(q[1] - s_world.px)) > 16 || abs((int8_t)(uint8_t)(q[2] - s_world.py)) > 14) continue;
        const int sx = Wrap(q[1] * 16 - hs, 1024), sy = Wrap(q[2] * 16 - vs - 1, 1024);
        int put = 0;
        for (int i = 0; i < kShip[k].n; i++) {
            const int x = sx + kShip[k].at[i][0], y = sy + kShip[k].at[i][1], idx = 2 * (i < 8 ? kShip[k].slot + i : 73 + i - 8);
            if ((x > -8 && x < 256) || x <= -XOFF - 8 || x >= 256 + XOFF || y <= -8 || y >= NL) continue;
            const int have = s_oam[idx] >> 8;
            if (have < NL || have > 248) continue;                               /* the game draws it */
            s_oam[idx] = (uint16_t)((x & 0xff) | (y & 0xff) << 8);
            s_oam[idx + 1] = kShip[k].tile[i];
            s_ohigh[idx >> 3] = (uint8_t)((s_ohigh[idx >> 3] & ~(3 << (idx & 7))) | ((x >> 8) & 1) << (idx & 7));
            put = 1;
        }
        s_w_ships += (unsigned)put;
    }
    (void)f;
}

/* TOWNSPEOPLE at the sides (step 6). The game keeps 12 people at $0900 (15 bytes each) and draws each as four 8x8 sprites ($00:B8B6), but
 * leaves out every sprite outside the old 256 px ($00:BAF8), so people were cut in strips at the old edges. They go on walking out there,
 * so the left out sprites are drawn here, each in its own slot, from the same tables in the ROM. The sprites of a picture were made
 * one field earlier: s_ppl keeps the last fields, the one whose sprite list IS this picture's is used. Proven on 13546 recorded fields. */
typedef struct { int ok; uint8_t buf[512], list[0xb8], clock, talk, height, world[0x28]; uint16_t x, y; } People;     /* height $06AD, world $1700.. */
static People s_ppl[4];                                  /* written by the main thread while the builder is idle */
static unsigned s_ppl_n;
static unsigned long long s_w_people, s_w_people_none, s_w_people_other;

static void KeepPeople(void)
{
    const People *o = &s_ppl[(s_ppl_n - 1) & 3];
    People *p = &s_ppl[s_ppl_n & 3];
    p->ok = g_ram[0x1700] == 3;
    memcpy(p->buf, g_ram + 0x300, sizeof p->buf);
    p->x = (uint16_t)(g_ram[0x65a] | g_ram[0x65b] << 8);
    p->y = (uint16_t)(g_ram[0x65c] | g_ram[0x65d] << 8);
    p->talk = g_ram[0x6b1];
    p->height = g_ram[0x6ad];
    memcpy(p->world, g_ram + 0x1700, sizeof p->world);
    if (p->ok && p->talk && o->ok && o->x == p->x && o->y == p->y && !memcmp(o->buf, p->buf, sizeof p->buf)) {
        memcpy(p->list, o->list, sizeof p->list);        /* everybody stands still while someone talks */
        p->clock = o->clock; p->talk = o->talk;
    } else {
        memcpy(p->list, g_ram + 0x8fe, sizeof p->list);
        p->clock = g_ram[0x67a];
    }
    ++s_ppl_n;
}

static void AddPeople(const Ff2Field *f)
{
    memset(s_added, 0, sizeof s_added);
    if (!s_town || s_ppl_n < 4 || !(TM(FirstVisible(f)) & 0x10)) return;
    static const uint8_t kBack[4] = {2, 1, 3, 4};        /* the last capture was made after this field, the one before it fits */
    const People *p = NULL;
    for (int i = 0; i < 4 && !p; i++) {
        const People *q = &s_ppl[(s_ppl_n - kBack[i]) & 3];
        if (q->ok && !memcmp(q->buf, f->oam, sizeof q->buf)) p = q;
    }
    if (!p) { ++s_w_people_other; p = &s_ppl[(s_ppl_n - 2) & 3]; if (!p->ok) return; }
    const uint8_t *poses = RomPtr(0x14F846u), *bobs = RomPtr(0x14FCC6u), *code = RomPtr(0x00BB3Eu);
    struct { uint8_t slot; int16_t x; uint8_t y, tile, attr; } add[48];
    int n = 0, want = 0, have = 0;
    const int count = p->list[0] < 12 ? p->list[0] : 12;
    for (int i = 0, used = 0; i < count; i++) {
        const uint8_t *q = p->list + 1 + 15 * i;         /* q[k] = $08FF + k */
        if (!q[12]) continue;
        unsigned at = 0x100;                             /* the pose: 16 bytes = 4 x (x, y, tile, attribute) */
        const int kind = q[2] & 3;
        if (kind) {                                      /* things: they turn or blink */
            if (q[2] & 0x20) at |= kind == 1 ? (p->clock & 0x10u) << 2 : (((unsigned)p->clock >> code[q[2] >> 6]) & 0x0cu) << 2 & code[4 + kind];
        } else if (q[13] & 2) {
            at = (unsigned)code[((q[13] & 1) ? 0x10 : 8) + ((q[0] & 0x7f) >> 4)] << 5 & 0xff;
        } else {
            unsigned step = 0;
            if (!(q[3] & 0x7f)) step = (q[2] & 0x20) ? p->clock >> 4 & 1u : 0;
            else if (!(q[0] & 0x40)) step = q[9] ? q[0] >> 5 & 1u : p->talk ? p->clock >> 4 & 1u : q[0] >> 4 & 1u;
            at = (((q[10] & 0x7fu) << 1) + step) << 4 & 0xff;
        }
        const int bob = (q[13] & 1) ? bobs[q[0] >> 2 & 0x1f] : 0;
        for (int k = 0; k < 4; k++) {
            const uint8_t *e = poses + at + 4 * k;
            const int x = (q[5] * 16 + (uint8_t)(q[4] + e[0]) - p->x) & 0x3ff, y = (q[7] * 16 + (uint8_t)(q[6] + e[1]) - p->y) & 0x3ff;
            const int slot = (k & 1 ? 96 : 64) + 2 * used + (k >> 1);
            if (y >= 0xf0 || ((k & 1) && q[11])) continue;                      /* (behind a counter or in tall grass: no legs) */
            const unsigned tile = e[2] + 0x20u * (unsigned)(i + 1);
            const uint8_t oy = (uint8_t)(y - 4 - bob), attr = (uint8_t)(((e[3] + (tile >> 8)) & 0xf1) + 2 * q[14]);
            if (x < 256) {                                                      /* the game draws this one: does it? */
                ++want;
                have += (s_oam[2 * slot] >> 8) == oy && (s_oam[2 * slot] & 0xff) == x;
                continue;
            }
            const int sx = x >= 512 ? x - 1024 : x;
            if (sx <= -XOFF - 8 || sx >= 256 + XOFF) continue;
            add[n].slot = (uint8_t)slot; add[n].x = (int16_t)sx; add[n].y = oy; add[n].tile = (uint8_t)tile; add[n].attr = attr; ++n;
        }
        ++used;
    }
    if (want && have * 2 < want) { ++s_w_people_none; return; }                 /* nobody is drawn yet (a door opening) */
    int put = 0;
    for (int k = 0; k < n; k++) {
        const int idx = 2 * add[k].slot, y = s_oam[idx] >> 8;
        if (y < 0xe0) continue;                                                 /* the game uses this slot */
        s_oam[idx] = (uint16_t)((add[k].x & 0xff) | add[k].y << 8);
        s_oam[idx + 1] = (uint16_t)(add[k].tile | add[k].attr << 8);
        s_ohigh[idx >> 3] = (uint8_t)((s_ohigh[idx >> 3] & ~(3 << (idx & 7))) | ((add[k].x >> 8) & 1) << (idx & 7));
        s_added[add[k].slot] = 1;
        put = 1;
    }
    s_w_people += (unsigned)put;
}

/* THINGS ON THE MAP SEEN FROM THE AIRSHIP (step 7): chocobo, hovercraft, both airships (one 8x8 sprite each, slots 124-127), the moon
 * ship (4, slots 120-123). The game ($15:BE47) finds the picture line in a table and the zoom there, but keeps only x 0..255 and 19 (from
 * the moon ship 32) tiles left, 24 (33) right of the party. Same tables here, for the wide picture. Proven: 1087 of 1087 recorded ones. */
static unsigned long long s_w_flight;
static int FlightSpot(const People *p, int ox, int oy, int *x, int *y)
{
    const int high = (p->height >> 4) == 3;               /* 2 = the airships' height, 3 = the moon ship's */
    static const uint8_t add[2] = {23, 31}, limit[2] = {33, 44};
    const unsigned c = (unsigned)(oy + add[high] - p->world[7]) & 255;
    if (c >= limit[high]) return 0;
    const uint8_t *lines = RomPtr(high ? 0x14F3A1u : 0x14F380u), *zooms = RomPtr(high ? 0x14F1C0u : 0x14F000u);
    unsigned line = lines[c];
    if (p->y & 15) {
        if (!c) return 0;
        line = (lines[c - 1] + ((unsigned)(uint8_t)(lines[c] - lines[c - 1]) >> 1)) & 255;
    }
    int dx = (int8_t)(uint8_t)(ox - p->world[6]);
    if (p->world[0] == 2) dx = ((dx + 32) & 63) - 32;     /* the moon: 64 tiles around */
    const int v = dx * 2 - (p->x >> 3 & 1);
    const int off = (int)((unsigned)abs(v) * (unsigned)(zooms[2 * line] | zooms[2 * line + 1] << 8) >> 9);
    *x = v < 0 ? 0x78 - off : 0x78 + off;
    *y = (int)line;
    return 1;
}
static void AddFlight(const Ff2Field *f)
{
    if (!s_wmap || !s_air.on || s_air.scene || s_world.fx || s_ppl_n < 4 || !(TM(NL / 2) & 0x10)) return;
    static const uint8_t kBack[4] = {2, 1, 3, 4};
    const People *p = NULL;
    for (int i = 0; i < 4 && !p; i++) {
        const People *q = &s_ppl[(s_ppl_n - kBack[i]) & 3];
        if (!memcmp(q->buf, f->oam, sizeof q->buf)) p = q;
    }
    if (!p || p->world[0] > 2 || (p->height & 15) || p->height < 0x20 || p->height > 0x30) return;     /* (rising, landing: the game shows none) */
    static const struct { uint8_t at, ride, attr; } kThing[4] = {{0x12, 2, 0x1a}, {0x18, 3, 0x18}, {0x1c, 4, 0x18}, {0x20, 5, 0x1c}};
    struct { uint8_t slot, y, tile, attr; int16_t x; } add[8];
    int n = 0, want = 0, have = 0;
    for (int k = 0; k < 5; k++) {
        const uint8_t *q = p->world + (k < 4 ? kThing[k].at : 0x24);
        if (!q[0] || (k ? q[3] : 0) != p->world[1] || p->world[4] == (k < 4 ? kThing[k].ride : 6)) continue;
        int x, y;
        if (!FlightSpot(p, q[1] - (k == 4), q[2] - (k == 4), &x, &y)) continue;
        const int dx = (int8_t)(uint8_t)(q[1] - (k == 4) - p->world[6]), near = p->height == 0x30 ? dx >= -32 && dx < 34 : dx >= -19 && dx < 25;
        for (int i = 0; i < (k < 4 ? 1 : 4); i++) {
            const int slot = k < 4 ? 124 + k : 120 + i, idx = 2 * slot, sx = k < 4 ? x - 4 : x + 8 * (i & 1);
            const uint8_t sy = (uint8_t)(k < 4 ? y - 5 : y - 8 + 8 * (i >> 1));
            const int o = s_oam[idx] >> 8, hidden = o >= 0xe0 && o < 0xfb;
            if (sx >= 0 && sx < 256 && sy < NL && near) { ++want; have += !hidden; }
            if (!hidden || sx <= -XOFF - 8 || sx >= 256 + XOFF) continue;
            add[n].slot = (uint8_t)slot; add[n].x = (int16_t)sx; add[n].y = sy;
            add[n].tile = (uint8_t)(k < 4 ? 0x30 + 2 * k + (p->height >> 4) - 2 : 0x44 + i);
            add[n].attr = k < 4 ? kThing[k].attr : 0x3e;
            ++n;
        }
    }
    if (want && !have) return;                            /* the game shows none of them now */
    for (int k = 0; k < n; k++) {
        const int idx = 2 * add[k].slot;
        s_oam[idx] = (uint16_t)((add[k].x & 0xff) | add[k].y << 8);
        s_oam[idx + 1] = (uint16_t)(add[k].tile | add[k].attr << 8);
        s_ohigh[idx >> 3] = (uint8_t)((s_ohigh[idx >> 3] & ~(3 << (idx & 7))) | ((add[k].x >> 8) & 1) << (idx & 7));
        s_added[add[k].slot] = 1;
    }
    s_w_flight += n > 0;
}

/* RUNNING AWAY from a battle (step 6c). $02:80D0 walks every hero 2 px a field to the right (1 when slowed) and switches him off at
 * x = 240, just before the old edge; on the wide picture he vanished in the middle of the ground. From there on he is drawn here,
 * in his own slots (88 + 8n + 2..7), with the same speed and the two steps of the walk in turn (8 fields each), until he is off the
 * wide picture. (The second step is made from the first: his pose before that may still be "standing, facing the enemy".) In a battle from behind everything is mirrored and they leave at the left. */
typedef struct { uint16_t at[6][2]; } Body;              /* x | y << 8 (as OAM), tile | attribute << 8 */
static struct Runner { int shown, n, on, pose; unsigned frame, since; int x[8]; unsigned fr[8]; double gx, v; Body a, b; } s_run[5];
static unsigned long long s_w_runners;
static int BodyX(const Body *b)                          /* his left edge; facing right the right half comes first */
{
    const uint8_t l = (uint8_t)b->at[0][0], q = (uint8_t)b->at[1][0];
    return (uint8_t)(l - q) == 8 ? q : l;
}
static void OtherStep(const Body *a, Body *b)            /* the walk: legs = tiles 4, 5 or 12, 13 of his 16 x 24 px */
{
    *b = *a;
    const unsigned t = a->at[0][1] & 0xff, l = (a->at[4][1] - t) & 0xff, m = (a->at[5][1] - t) & 0xff;
    const int d = l == 4 && m == 5 ? 8 : l == 12 && m == 13 ? -8 : 0;
    for (int i = 4; i < 6; i++) b->at[i][1] = (uint16_t)((a->at[i][1] & 0xff00) | ((a->at[i][1] + d) & 0xff));
}
static int SameBody(const Body *a, const Body *b)
{
    for (int i = 0; i < 6; i++)
        if (a->at[i][1] != b->at[i][1] || (uint8_t)((a->at[i][0] & 0xff) - BodyX(a)) != (uint8_t)((b->at[i][0] & 0xff) - BodyX(b))) return 0;
    return 1;
}
static void AddRunners(const Ff2Field *f)
{
    if (!s_wbat) { memset(s_run, 0, sizeof s_run); return; }
    for (int h = 0; h < 5; h++) {
        struct Runner *r = &s_run[h];
        const int slot = 90 + 8 * h;
        Body now;
        int shown = 1;
        for (int i = 0; i < 6; i++) {
            now.at[i][0] = s_oam[2 * (slot + i)]; now.at[i][1] = s_oam[2 * (slot + i) + 1];
            shown &= (now.at[i][0] >> 8) < 0xe0 && (now.at[i][1] & 0x1ff) != 0x1ff;         /* tile $1FF = nothing */
        }
        const unsigned gap = f->frame - r->frame;
        r->frame = f->frame;
        if (gap > 8) r->shown = r->on = r->n = 0;
        if (shown) {
            if (!r->shown || !SameBody(&now, &r->a)) r->since = f->frame;
            r->a = now; r->shown = 1; r->on = 0;
            r->x[r->n & 7] = BodyX(&now); r->fr[r->n & 7] = f->frame; ++r->n;
            continue;
        }
        if (r->shown) {                                  /* gone since the last field: did he run over the edge? */
            r->shown = 0; r->on = 0;
            const int x = BodyX(&r->a);
            if (r->n >= 6) {
                const int k = (r->n - 5) & 7, l = (r->n - 1) & 7;
                const double v = (double)(r->x[l] - r->x[k]) / (double)(r->fr[l] - r->fr[k]);
                if ((x >= 228 && v >= 0.5 && v <= 8) || (x <= 20 && v <= -0.5 && v >= -8)) { r->on = 1; r->v = v; r->gx = x; r->pose = 0; OtherStep(&r->a, &r->b); ++s_w_runners; }
            }
            r->n = 0;
        }
        if (!r->on) continue;
        r->gx += r->v * gap;
        if (r->gx >= 256 + XOFF || r->gx <= -XOFF - 24) { r->on = 0; continue; }
        if (f->frame - r->since >= 8) { r->pose ^= 1; r->since = f->frame; }
        const Body *p = r->pose ? &r->b : &r->a;
        for (int i = 0; i < 6; i++) {
            const int idx = 2 * (slot + i), x = (int)floor(r->gx + 0.5) + (int8_t)(uint8_t)((p->at[i][0] & 0xff) - BodyX(p));
            if (x <= -XOFF - 8 || x >= 256 + XOFF) continue;
            s_oam[idx] = (uint16_t)((x & 0xff) | (r->a.at[i][0] & 0xff00));
            s_oam[idx + 1] = p->at[i][1];
            s_ohigh[idx >> 3] = (uint8_t)((s_ohigh[idx >> 3] & ~(3 << (idx & 7))) | ((x >> 8) & 1) << (idx & 7));
            s_added[slot + i] = 1;
        }
    }
}

/* A SHIP IS ONE THING (Dec 24, lunarwhaleship.mp4: at the end of a landing the moon ship "splits in half"). Seen from the air each map
 * sprite is placed on its own spot of the map; the moon ship on the ground is 16 sprites, there are 11 groups: the last 5 stayed
 * behind. A parked ship gets one group now, placed by its middle. Returns 0 = not a parked ship's slot, else its number. */
static int ShipPart(int slot, int *cx, int *cy)           /* cx, cy: from the sprite's corner to the ship's middle */
{
    static const uint8_t kRide[5] = {6, 3, 4, 5, 6};
    int k, i, wide = 2;
    if ((slot >= 73 && slot <= 80) || (slot >= 104 && slot <= 111)) { k = 0; i = slot <= 80 ? slot - 73 : slot - 96; wide = 4; }
    else if (slot >= 96 && slot <= 99) { k = 1; i = slot - 96; }
    else if (slot >= 91 && slot <= 94) { k = 2; i = slot - 91; }
    else if (slot >= 85 && slot <= 89) { k = 3; i = slot == 85 ? 1 : slot - 86; }
    else if (slot >= 120 && slot <= 123) { k = 4; i = slot - 120; }
    else return 0;
    if (s_world.ride == kRide[k]) return 0;               /* the party's own */
    *cx = 4 * wide - 8 * (i % wide); *cy = 4 * wide - 8 * (i / wide);
    if (slot == 85) { *cx = 16; *cy = 0; }                /* the Falcon's drill, left of its lower half */
    return k + 1;
}

static void GroupSprites(const Ff2Field *f)
{
    int ship_group[6] = {0};
    static const uint8_t sizes[8][2] = {{8,16},{8,32},{8,64},{16,32},{16,64},{32,64},{16,32},{16,32}};
    int y0 = 0;
    while (y0 < NL - 1 && (INIDISP(y0) & 0x80)) y0++;
    const uint8_t obsel = OBSEL(y0);
    s_dbg_shift = 0; s_dbg_n = 0; s_dbg_slot = -1;
    s_ngrp = 1; s_grp_dx[0] = s_grp_dy[0] = 0; s_grp_hud[0] = 1;
    memset(s_grp_air, 0, sizeof s_grp_air);
    s_grp_lp[0][0] = s_grp_lp[0][1] = s_grp_lc[0][0] = s_grp_lc[0][1] = 0;
    for (int slot = 0; slot < 128; slot++) {
        const int idx = slot * 2;
        const int x = ObjX(idx);
        const int y = s_oam[idx] >> 8;
        const int size = sizes[obsel >> 5][(s_ohigh[idx >> 3] >> ((idx & 7) + 1)) & 1];
        const int vis = x + size > (s_wmap || s_town || s_added[slot] ? -XOFF : 0) && x < (s_wmap || s_town || s_wbat ? 256 + XOFF : 256) && (y < NL || y + size > 256);
        s_cur.x[slot] = x; s_cur.y[slot] = y; s_cur.vis[slot] = vis;
        s_slot_group[slot] = 0;
        if (s_air.on && s_air.scene) {              /* stars: where the game puts them */
            s_slot_player[slot] = -1; s_slot_wok[slot] = 0;
            s_slot_l[slot][0] = s_slot_l[slot][1] = 0; s_slot_last[slot] = -1000;
            continue;
        }
        /* FF2 airship (Dec 14, air2.log: when the airship stopped, the hovercraft shared the airship's
         * "no move" group and slid with the view): every sprite off the screen centre is a map object
         * with a group of its own, placed by the perspective projection (Submit); the player's airship
         * and shadow in the middle keep the normal grouping (no shift). */
        /* Dec 14 (air3.log: the hovercraft parked next to the stopped airship sat inside the centre box and
         * was taken for the airship): a slot that stays put on screen while the view moves is the player's
         * airship; one that moves is on the map. The centre box only decides before the first move. */
        /* Dec 15 (user: "one tile down and the hovercraft gets bigger"): near the horizon things on the map
         * move only 0-1 px per field, which looked like staying put. The player's airship is always in the
         * centre box (112..120, 96..120 in every log), so anything outside it is on the map. */
        /* Dec 15 (airmoon.log: the moon ship lost its top row in the air): it is 4 x 4 tiles, flies at y 61 and
         * leaves through the top of the screen for space, so its box has no upper end. Parked ships far
         * away can pass through there: they use slots 120-127, the ships one flies 73-113. */
        /* Dec 15 (user's video of the opening: the left one of the five airships "split in half"): its left tiles at
         * x 84 lay outside the box = "map objects" that moved with the view, its right tiles at x 92 inside. The
         * opening's fleet is drawn by $00:D8F3 / $00:DD3C: the ships in slots 0-19, their shadows in 20-29 ($00:DD8B),
         * x 84..148. No flight log has a map object in those slots, so the box does not apply to them. */
        const int fleet = slot < 30;
        const int centre_box = fleet || (abs(x + 8 - 128) <= 28 && y + 8 <= 160 && (y + 8 >= 72 || (s_whale && slot < 120)));
        if (!s_air.on) s_slot_player[slot] = -1;
        else if (vis && s_prev.ok && s_prev.vis[slot] && (s_air.dh || s_air.dv)) {
            const int sdx = abs(Wrap(x - s_prev.x[slot], 512)), sdy = abs(Wrap(y - s_prev.y[slot], 256));
            if (!sdx && sdy <= 1 && centre_box) s_slot_player[slot] = 1;        /* (a 1 px bob is allowed) */
            else if (sdx + sdy >= 2) s_slot_player[slot] = 0;
        } else if (!vis) s_slot_player[slot] = -1;
        const int player = centre_box && s_slot_player[slot] != 0;
        if (s_air.on && vis && !player) {
            s_slot_l[slot][0] = s_slot_l[slot][1] = 0; s_slot_last[slot] = -1000; s_slot_wok[slot] = 0;
            int cx = 0, cy = 0;
            const int ship = ShipPart(slot, &cx, &cy);
            if (ship && ship_group[ship]) { s_slot_group[slot] = (uint8_t)ship_group[ship]; continue; }
            if (s_ngrp < MAX_GROUPS) {
                const int g = s_ngrp++;
                s_grp_dx[g] = s_grp_dy[g] = 0; s_grp_hud[g] = 0; s_grp_air[g] = 1;
                /* Dec 15 (air1-3.log): the sprite's CENTRE is the point that stays on one map spot */
                s_grp_size[g] = size;
                s_grp_x[g] = x + size / 2; s_grp_y[g] = (y < NL ? y : y - 256) + size / 2;
                s_grp_lp[g][0] = s_grp_lp[g][1] = s_grp_lc[g][0] = s_grp_lc[g][1] = 0;
                if (ship) {
                    s_grp_air[g] = 2;                     /* drawn like any other group (its own place in the picture), moved by AirProject */
                    s_grp_x[g] = x + cx; s_grp_y[g] = (y < NL ? y : y - 256) + cy;
                    ship_group[ship] = g;
                }
                s_slot_group[slot] = (uint8_t)g;
            }
            continue;
        }
        const float lp0 = s_slot_l[slot][0], lp1 = s_slot_l[slot][1];
        static const float zero2[2] = {0, 0};
        if (!s_glide || !vis || !s_prev.ok) {
            s_slot_l[slot][0] = s_slot_l[slot][1] = 0; s_slot_last[slot] = -1000;
            s_slot_wok[slot] = 0;
            continue;
        }
        int dx0 = 0, dy0 = 0;
        if (s_prev.vis[slot]) { dx0 = Wrap(x - s_prev.x[slot], 512); dy0 = Wrap(y - s_prev.y[slot], 256); }
        if (!s_prev.vis[slot] || abs(dx0) > GLIDE_MAX || abs(dy0) > GLIDE_MAX) {
            s_slot_l[slot][0] = s_slot_l[slot][1] = 0; s_slot_last[slot] = -1000;
            s_slot_wok[slot] = 0;
            if (s_nocam && (s_menu || (y >= 176 && y < NL))) continue;       /* (FFMQ: HUD area, as it is) */
            s_slot_group[slot] = (uint8_t)GroupFor(-s_cam_dc[0], -s_cam_dc[1], 0, zero2, zero2);
            continue;
        }
        const int dx = dx0, dy = dy0;
        /* Dec 15 (user's 240 fps video: the moon ship "is like sliding"): FFMQ keeps still sprites at y >= 176 out of
         * the camera (its HUD). FF2 has no HUD: the ship's lowest tile row stood on that line, so after every stop
         * it jumped to the game's position while the rest of the ship was still settling with the camera. */
        const int hud = s_nocam && !s_menu && !dx && !dy && y >= 176 && y < NL;
        float lc[2] = {0, 0}, lpv[2] = {lp0, lp1};
        if (hud || (!s_steady && !s_rhythm && !dx && !dy)) {
            s_slot_l[slot][0] = s_slot_l[slot][1] = 0;
            if (!dx && !dy) continue;                       /* group 0: no offset at all */
            lpv[0] = lpv[1] = 0;
        } else if (s_rhythm) {
            /* world move of the object (screen move + camera move) */
            const int w[2] = {dx + s_cam_dc[0], dy + s_cam_dc[1]};
            float l[2] = {lp0, lp1};
            if ((dx || dy) && (w[0] || w[1])) {
                /* Dec 10 (jump3): a rhythm needs the SAME gap twice in a row (NPC: 3, 3, 3).
                 * v1 took any single gap of 2-4: the hero's 2 fields on the ground between
                 * jumps (gap 3) made the next arc step trail by 1 px, decaying over 4 fields,
                 * every jump. A learned rhythm is kept for the first step after a rest. */
                const int gap = (int)(s_fieldno - (unsigned)s_slot_last[slot]);
                int P = 1;
                if (gap >= 2 && gap <= 4 && gap == s_slot_gap[slot]) P = s_slot_p[slot] = gap;
                else if (gap >= 2 && gap <= 4) s_slot_p[slot] = 0;      /* a different gap: unlearn */
                else if (gap == 1) s_slot_p[slot] = 0;
                else if (s_slot_p[slot] >= 2) P = s_slot_p[slot];
                s_slot_gap[slot] = gap;
                s_slot_last[slot] = (int)s_fieldno;
                for (int a = 0; a < 2; a++) {
                    l[a] -= (float)w[a];
                    s_slot_ds[slot][a] = P > 1 ? (float)abs(w[a]) / (float)P : (float)abs(w[a]) + 0.25f;
                }
                if (P > 1) ++s_rhythm_slots;
            }
            for (int a = 0; a < 2; a++) {                  /* drain toward 0 */
                const float ds = s_slot_ds[slot][a] > 0 ? s_slot_ds[slot][a] : 1.0f;
                if (l[a] > 0) l[a] = l[a] > ds ? l[a] - ds : 0;
                else if (l[a] < 0) l[a] = -l[a] > ds ? l[a] + ds : 0;
                if (l[a] > GLIDE_MAX || l[a] < -GLIDE_MAX) l[a] = 0;
                lc[a] = l[a];
            }
            s_slot_l[slot][0] = lc[0]; s_slot_l[slot][1] = lc[1];
        } else {
            s_slot_l[slot][0] = s_slot_l[slot][1] = 0;
            lpv[0] = lpv[1] = 0;
        }
        const int g = GroupFor(dx, dy, 0, lpv, lc);
        if (!g) continue;                                  /* too many different moves: still */
        s_slot_group[slot] = (uint8_t)g;
        {   /* shown map position at t = 1: screen + this field's BG1 scroll + residual */
            const int still = dx + s_cam_dc[0] == 0 && dy + s_cam_dc[1] == 0;
            const float wx = (float)(x + s_cur.hs[0]) + lc[0], wy = (float)(y + s_cur.vs[0]) + lc[1];
            if (still && s_slot_wok[slot] && s_cam_valid) {
                float ch = fabsf(wx - s_slot_wpos[slot][0]);
                const float chy = fabsf(wy - s_slot_wpos[slot][1]);
                if (chy > ch) ch = chy;
                if (ch > 128) ch = 0;                    /* map wrap */
                s_dbg_n++;
                if (ch > s_dbg_shift) { s_dbg_shift = ch; s_dbg_slot = slot; }
            }
            s_slot_wpos[slot][0] = wx; s_slot_wpos[slot][1] = wy; s_slot_wok[slot] = 1;
        }
    }
    for (int g = 0; g < s_ngrp; g++) memset(s_grp[g], 0, sizeof s_grp[g]);
}

/* Sprite colour math exactly like the engine's PPU (ppu.c line compose): the sub screen pixel
 * (highest of the sub-screen BGs, built in s_bg at this field's position) added or subtracted,
 * halved if CGADSUB bit 6; a transparent sub screen uses the fixed colour, not halved. */
static unsigned ObjMath(const Ff2Field *f, int sy, int sx, unsigned col)
{
    const unsigned cga = CGADSUB(sy), cgw = CGWSEL(sy);
    unsigned c2 = FIXCOL(sy) & 0x7fff;
    int half = (cga & 0x40) != 0;
    if (cgw & 2) {
        unsigned z = 0; int found = 0;
        for (int bg = 0; bg < 3; bg++) {
            if (!(TS(sy) & (1 << bg))) continue;
            const uint16_t *t = s_bg[bg][sy + MARGIN][sx + XOFF];
            if ((t[0] & 0x8000) && (!found || t[1] > z)) { z = t[1]; c2 = t[0] & 0x7fff; found = 1; }
        }
        if (!found) { c2 = FIXCOL(sy) & 0x7fff; half = 0; }
    }
    unsigned out = 0;
    for (int sh = 0; sh < 15; sh += 5) {
        int a = (int)((col >> sh) & 31), b = (int)((c2 >> sh) & 31), v;
        if (cga & 0x80) { v = a - b; if (v < 0) v = 0; }
        else v = a + b;
        if (half) v >>= 1;
        if (v > 31) v = 31;
        out |= (unsigned)v << sh;
    }
    return out;
}

/* what: 1 = the self-check sprite layer (s_obj), 2 = the glide groups (s_grp) */
/* FF2 (Dec 14, Toroia: walking off the bridge into the water, 385 WRONG fields at the hero): a wading
 * sprite is BEHIND the water layer on the main screen (main pixel = BG2 with math) and in front of BG1
 * on the sub screen, so the game shows (water + hero) / 2 over his legs. That pixel moves with the
 * sprite, so it goes into the SPRITE's texel (its colour = the math result, its depth just above the
 * water layer), not into BG2's bake. Main thread, after BuildObj; only for lines with sub-screen math. */
static void WadeBake(const Ff2Field *f)
{
    unsigned long long n = 0;
    for (int sy = 0; sy < NL; sy++) {
        if ((INIDISP(sy) & 0x80) || !(CGWSEL(sy) & 2) || !(TS(sy) & 0x10)) continue;
        if (!SubMathOn(f, sy, 0) && !SubMathOn(f, sy, 1)) continue;
        const unsigned cga = CGADSUB(sy);
        for (int sx = 0; sx < 256; sx++) {
            uint16_t *o = s_obj[sy + MARGIN][sx + XOFF];
            if (!(o[0] & 0x8000)) continue;
            unsigned z = 0; int top = -1;
            for (int bg = 0; bg < 3; bg++) {
                const uint16_t *t = s_bg[bg][sy + MARGIN][sx + XOFF];
                if ((t[0] & 0x8000) && t[1] > z) { z = t[1]; top = bg; }
            }
            if (top < 0 || top > 1 || (((unsigned)(o[1] & 0xf000) | 0xffe) > z)) continue;  /* OBJ on top */
            if (!SubMathOn(f, sy, top)) continue;
            const uint16_t *u = s_bg[0][sy + MARGIN][sx + XOFF];            /* sub screen: BG1, OBJ */
            if ((u[0] & 0x8000) && !(((unsigned)(o[1] & 0xf000) | 0xffe) > u[1])) continue; /* BG1 wins */
            const uint16_t raw = top == 1 ? s_bgraw[sy + MARGIN][sx + XOFF]
                                          : s_bg[0][sy + MARGIN][sx + XOFF][0];
            const uint16_t c = SubMath(cga, raw & 0x7fff, o[0] & 0x7fff, (cga & 0x40) != 0);
            const uint16_t d = (uint16_t)(((z & 0xf000) + 0x1000) | (o[1] & 0x0fff));
            o[0] = c; o[1] = d;
            Texel *g = &s_grp[s_slot_group[(o[1] & 0x7f)]][sy + MARGIN][sx + XOFF];
            (*g)[0] = c; (*g)[1] = d;
            n++;
        }
    }
    if (n) { s_wade_px += n; s_wade_fields++; }
}

/* FF2 airship (Dec 15): a map sprite's whole art at the top left of its group's texture, not cut at the
 * screen edges (Submit places and sizes it). No colour math: FF2's airship fields have none. */
static void AirArt(const Ff2Field *f, int slot, int g)
{
    const int y0 = FirstVisible(f), size = s_grp_size[g], a1 = s_oam[slot * 2 + 1];
    const uint8_t obsel = OBSEL(y0);
    const unsigned adr1 = (unsigned)(obsel & 7) << 13, adr2 = adr1 + ((unsigned)((obsel & 0x18) + 8) << 9);
    const unsigned objadr = (a1 & 0x100) ? adr2 : adr1, palbase = 0x80 + 16 * ((a1 >> 9) & 7);
    for (int y = 0; y < size; y++) {
        const int row = (a1 & 0x8000) ? size - 1 - y : y;
        for (int x = 0; x < size; x++) {
            const int col = (a1 & 0x4000) ? size - 1 - x : x, bit = 7 - (col & 7);
            const int tile = ((((a1 & 0xff) >> 4) + (row >> 3)) << 4 & 0xf0) | (((a1 & 0xf) + (col >> 3)) & 0xf);
            const unsigned a = (objadr + (unsigned)tile * 16 + (row & 7)) & 0x7fff;
            const unsigned p = f->vram[a], q = f->vram[(a + 8) & 0x7fff];
            const unsigned c = ((p >> bit) & 1) | ((p >> (8 + bit)) & 1) << 1 |
                               ((q >> bit) & 1) << 2 | ((q >> (8 + bit)) & 1) << 3;
            if (!c) continue;
            s_grp[g][y][x][0] = (uint16_t)((f->cgram[palbase + c] & 0x7fff) | 0x8000);
            s_grp[g][y][x][1] = (uint16_t)(kObjDepth[(a1 >> 12) & 3] << 12 | slot);
        }
    }
}

static void BuildObj(const Ff2Field *f, int what)
{
    if (what & 2)
        for (int slot = 0; slot < 128; slot++)
            if (s_grp_air[s_slot_group[slot]] == 1) AirArt(f, slot, s_slot_group[slot]);
    static const uint8_t sizes[8][2] = {{8,16},{8,32},{8,64},{16,32},{16,64},{32,64},{16,32},{16,32}};
    if (what & 1) memset(s_obj, 0, sizeof(Texel) * LH * LW);
    const int nolimits = (f->render_flags & 8) != 0;    /* kPpuRenderFlags_NoSpriteLimits */
    for (int sy = 0; sy < NL; sy++) {
        if ((INIDISP(sy) & 0x80) || !(TM(sy) & 0x10)) continue;
        const int line = sy;
        const uint8_t obsel = OBSEL(sy);
        const int xw = s_wmap || s_town ? -XOFF : 0, xr = s_wmap || s_town || s_wbat ? 256 + XOFF : 256;        /* what the layers show */
        int found[128], nf = 0, nin = 0, tiles = 0;
        const uint8_t start = (R(sy)[63] & 0x80) ? (R(sy)[62] & 0xfe) : 0;
        for (int i = 0; i < 128; i++) {
            const int idx = (uint8_t)(start + i * 2);
            const uint8_t yy = (uint8_t)(s_oam[idx] >> 8);
            const uint8_t row = (uint8_t)(line - yy);
            const int big = (s_ohigh[idx >> 3] >> ((idx & 7) + 1)) & 1;
            const int size = sizes[obsel >> 5][big];
            if (row < size) {
                const int x = ObjX(idx), xl = s_added[idx >> 1] ? -XOFF : xw;
                if (x + size > xl && x < xr) {
                    if (x + size > 0 && x < 256 && nin++ >= 32 && !nolimits) break;      /* the PPU counts its own 256 px */
                    found[nf++] = idx;
                }
            }
        }
        for (int k = nf; k > 0; k--) {
            const int idx = found[k - 1];
            uint8_t row = (uint8_t)(line - (s_oam[idx] >> 8));
            const int big = (s_ohigh[idx >> 3] >> ((idx & 7) + 1)) & 1;
            const int size = sizes[obsel >> 5][big];
            const int x = ObjX(idx), xl = s_added[idx >> 1] ? -XOFF : xw;
            const int a1 = s_oam[idx + 1];
            const unsigned adr1 = (unsigned)(obsel & 7) << 13, adr2 = adr1 + ((unsigned)((obsel & 0x18) + 8) << 9);
            const unsigned objadr = (a1 & 0x100) ? adr2 : adr1;
            if (a1 & 0x8000) row = (uint8_t)(size - 1 - row);
            const unsigned palbase = 0x80 + 16 * ((a1 >> 9) & 7);
            const int prio = (a1 >> 12) & 3;
            for (int col = 0; col < size; col += 8) {
                if (col + x <= xl - 8 || col + x >= xr) continue;
                if (col + x > -8 && col + x < 256 && ++tiles > 34 && !nolimits) break;
                const int usedcol = (a1 & 0x4000) ? size - 1 - col : col;
                const int tile = ((((a1 & 0xff) >> 4) + (row >> 3)) << 4) | (((a1 & 0xf) + (usedcol >> 3)) & 0xf);
                const unsigned a = (objadr + (unsigned)tile * 16 + (row & 7)) & 0x7fff;
                const uint32_t plane = f->vram[a] | (uint32_t)f->vram[(a + 8) & 0x7fff] << 16;
                for (int px = 0; px < 8; px++) {
                    const int sx = col + x + px;
                    if (sx < xl || sx >= xr) continue;
                    const int bit = (a1 & 0x4000) ? px : 7 - px;
                    const int c = (int)(((plane >> bit) & 1) | ((plane >> (8 + bit)) & 1) << 1 |
                                  ((plane >> (16 + bit)) & 1) << 2 | ((plane >> (24 + bit)) & 1) << 3);
                    if (!c) continue;
                    uint16_t t0 = (uint16_t)((f->cgram[palbase + c] & 0x7fff) | 0x8000);
                    if (palbase >= 0xc0 && (CGADSUB(sy) & 0x10) && ((CGWSEL(sy) >> 4) & 3) != 3)
                        t0 = (uint16_t)(ObjMath(f, sy, sx, t0 & 0x7fff) | 0x8000);
                    const uint16_t t1 = (uint16_t)((s_menu ? kObjDepth0 : kObjDepth)[prio] << 12 | (idx >> 1));
                    if ((what & 1) && sx >= 0 && sx < 256) {
                        s_obj[sy + MARGIN][sx + XOFF][0] = t0;
                        s_obj[sy + MARGIN][sx + XOFF][1] = t1;
                    }
                    if ((what & 2) && s_grp_air[s_slot_group[idx >> 1]] != 1) {
                        Texel *g = &s_grp[s_slot_group[idx >> 1]][sy + MARGIN][sx + XOFF];
                        (*g)[0] = t0; (*g)[1] = t1;
                    }
                }
            }
        }
    }
}

/* FF2 (Dec 14): main-screen windows. The engine's rule per layer L (0..3 BG1-4, 4 OBJ, 5 colour):
 * W12SEL/W34SEL/WOBJSEL nibble L of the packed windowsel (bit 1 W1 on, bit 0 W1 invert, bit 3 W2 on,
 * bit 2 W2 invert), logic = WBGLOG/WOBJLOG bits 2L..2L+1 when both windows are on. 1 = inside. */
static void WindowRow(const Ff2Field *f, int y, int layer, uint8_t in[256])
{
    const uint32_t wsel = (uint32_t)R(y)[46] | (uint32_t)R(y)[47] << 8 | (uint32_t)R(y)[48] << 16 |
                          (uint32_t)R(y)[49] << 24;
    const unsigned fl = (wsel >> (4 * layer)) & 15, logic = (g16(&R(y)[54]) >> (2 * layer)) & 3;
    const int w1l = R(y)[50], w1r = R(y)[51], w2l = R(y)[52], w2r = R(y)[53];
    const int e1 = (fl & 2) && w1l <= w1r, e2 = (fl & 8) && w2l <= w2r;
    for (int x = 0; x < 256; x++) {
        int in1 = e1 && x >= w1l && x <= w1r, in2 = e2 && x >= w2l && x <= w2r;
        if ((fl & 3) == 3) in1 = !in1;
        if ((fl & 12) == 12) in2 = !in2;
        int v;
        if ((fl & 10) == 10) v = logic == 0 ? (in1 | in2) : logic == 1 ? (in1 & in2) : logic == 2 ? (in1 ^ in2) : !(in1 ^ in2);
        else v = in1 | in2;
        in[x] = (uint8_t)v;
    }
}

/* FF2 (Dec 14): its map screens keep TMW $17 with W1 = 1..254 inverted on BG1/BG2/OBJ (the outermost
 * column each side hidden; BG3 is in TMW but has no window enabled, so the text layer still shows
 * there), battles W1 = 8..248 inverted (8 px each side). The columns where any shown layer is
 * hidden by a window are NARROW edge strips: they become screen-fixed overlay pixels copied from
 * the game's own picture (EdgeOverlay) - exact by construction; the scene layers glide under
 * them. Up to 32 such columns per line; more (a window used as an effect) is still refused. */
#define EDGE_MAX_COLS 32
static int EdgeColumns(const Ff2Field *f, int y, uint8_t hid[256])
{
    const int shown = TM(y) & ((BGMODE(y) & 7) == 7 ? 0x11 : 0x17);     /* mode 7: only BG1 and OBJ exist */
    memset(hid, 0, 256);
    uint8_t in[256];
    for (int l = 0; l < 5; l++) {
        if (l == 3 || !(shown & TMW(y) & (1 << l))) continue;
        WindowRow(f, y, l, in);
        for (int x = 0; x < 256; x++) hid[x] |= in[x];
    }
    int n = 0;
    for (int x = 0; x < 256; x++) n += hid[x];
    return n;
}

/* A town's curtain (doors, stairs): a rectangle that closes on the middle - blank lines above and below, window 1 at the left and
 * right (1..254 = open). Returns the columns hidden at each side, -1 = no curtain. */
static int Curtain(const Ff2Field *f, int y)
{
    const int l = R(y)[50], r = R(y)[51];
    const int map = (BGMODE(y) & 7) == 7 && M7(y, 0) == 256;           /* the world map closes the same way */
    return s_wide > 0 && s_town_on && (((BGMODE(y) & 0x77) == 1 && !(TM(y) & 8)) || map) && l + r == 255 && l < 128 ? l : -1;
}

static int EdgeWindowOk(const Ff2Field *f, int y)
{
    if (f->pic && Curtain(f, y) >= 0) return 1;
    uint8_t hid[256];
    return f->pic && EdgeColumns(f, y, hid) <= EDGE_MAX_COLS;
}

static void EdgeOverlay(const Ff2Field *f, int y)
{
    uint8_t hid[256];
    if (!f->pic || !EdgeColumns(f, y, hid)) return;
    const uint8_t *row = f->pic + (size_t)y * f->pitch;
    for (int x = 0; x < 256; x++)
        if (hid[x] && !(s_overlay[y][x] >> 31)) {
            const uint8_t *q = row + (size_t)x * 4;
            s_overlay[y][x] = 0xff000000u | (uint32_t)q[2] << 16 | (uint32_t)q[1] << 8 | q[0];
            for (int i = 0; s_recolour && i < 128; i++)
                if (s_lut[s_inv[i]] == s_overlay[y][x]) { s_overlay[y][x] = s_lut[f->cgram[i] & 0x7fff]; break; }
            /* Dec 15 (user: the outer left and right of battles flicker): without this the overlay was
             * only submitted on fields with a forced-blank line, so the strips the game hides were
             * shown, and turned black whenever a plain picture came in between. */
            s_any_blank = 1;
        }
}

static int Refuse(const Ff2Field *f)
{
    s_menu = 0;
    if (!f->visible_lines) return 0;
    if (s_menu_on < 0) {
        const char *e = getenv("FF2_MENU_GLIDE");
        s_menu_on = !(e && e[0] == '0');
    }
    const int menu = s_menu_on && !(BGMODE(FirstVisible(f)) & 7);
    int bright = -1;
    for (int y = 0; y < NL; y++) {
        if (INIDISP(y) & 0x80) continue;
        if (menu) {
            if (BGMODE(y) & 7) return 1;                          /* mixed modes */
            if (TMW(y)) return 3;
            if (CGADSUB(y) & 0x3f) return 4;
            if (CGWSEL(y) & 0xc0) return 5;
        } else if ((BGMODE(y) & 7) != 1 && !((BGMODE(y) & 7) == 7 && Mode7FlatOk(f, y))) return 1;
        if ((BGMODE(y) & 7) == 1 && Mode7Field(f)) return 1;      /* mixed modes */
        /* FF2 (Dec 14): its fields keep MOSAIC = $03 (BG1+BG2 enabled, size 1 = no effect);
         * only a real mosaic (size > 1 on an enabled layer) is refused. */
        if ((MOSAIC(y) & 0xf) && (MOSAIC(y) >> 4) && Curtain(f, y) < 0) return 2;
        if (TMW(y) && !EdgeWindowOk(f, y)) return 3;
        /* Dec 10 (Bone Dungeon B1: wading in the water = translucent sprites, CGADSUB $50 with
         * BG2 on the sub screen; 518 refused fields in that room, each a plain picture without
         * glide or soft camera = the stutter at the bridge). Supported: colour math on SPRITES
         * only (CGADSUB bit 4, palettes 4-7), sub screen = BGs that are also on the main screen,
         * math always on or always off (CGWSEL bits 4-5 = 0 or 3). Done in BuildObj. */
        /* Dec 11 (Wintry Cave: CGADSUB $C2, CGWSEL $00 = BG2 minus the fixed colour, halved =
         * BG2 at half brightness; 11937 refused fields in one session = no soft camera, glide
         * or softening there): BG math against the FIXED colour is supported (baked into the
         * BG texels in BgRow). Still refused: backdrop/BG4 math, BG math with the sub screen,
         * math only inside/outside a window. */
        if (CGADSUB(y) & 0x2f) {
            if (CGADSUB(y) & 0x28) return 4;
            if ((CGWSEL(y) & 2) && !SubMathOk(f, y)) return 4;
            const int prevent = (CGWSEL(y) >> 4) & 3;
            if (prevent == 1 || prevent == 2) return 4;
        }
        if (CGADSUB(y) & 0x10) {
            const int prevent = (CGWSEL(y) >> 4) & 3;
            if (prevent == 1 || prevent == 2) return 4;
            if ((CGWSEL(y) & 2) && ((TS(y) & 0x10) || (TS(y) & ~TM(y) & 7))) return 4;
        }
        /* Dec 11 (Bone Dungeon: walking into an enemy = CGWSEL $40, black outside the colour
         * window, an iris closing for 11-16 fields before the battle; refused, the plain picture
         * snapped the soft camera's lag of up to 7 px at once = the "shake" before battles).
         * Clip to black is built as a screen-fixed black overlay (ClipOverlay) when that line has
         * no colour math; with math it is still refused. */
        if ((CGWSEL(y) & 0xc0) && (CGADSUB(y) & 0x3f)) return 5;
        if (R(y)[11] & 0x0f) return 6;
        if (bright < 0) bright = INIDISP(y) & 15;
        else if ((INIDISP(y) & 15) != bright) return 7;
    }
    if (f->flags & 1) return 8;
    if (f->flags & 2) return 9;
    if (f->flags & 4) return 10;
    s_menu = menu;
    return -1;
}

/* Clip to black (CGWSEL bits 6-7) like the engine's line compose (ppu.c: colour window = window
 * "layer" 5: W1/W2 enable+invert from W12SEL/W34SEL/WOBJSEL bits 20-23, WOBJLOG bits 10-11; clip
 * mode 1 = black outside the window, 2 = inside, 3 = everywhere). No colour math on such lines
 * (Refuse), so a clipped pixel is plain black: one more screen-fixed overlay row. */
static void ClipOverlay(const Ff2Field *f, int y)
{
    const unsigned mode = (CGWSEL(y) >> 6) & 3;
    const uint32_t wsel = (uint32_t)R(y)[46] | (uint32_t)R(y)[47] << 8 | (uint32_t)R(y)[48] << 16 |
                          (uint32_t)R(y)[49] << 24;
    const unsigned fl = (wsel >> 20) & 15, logic = (g16(&R(y)[54]) >> 10) & 3;
    const int w1l = R(y)[50], w1r = R(y)[51], w2l = R(y)[52], w2r = R(y)[53];
    const int e1 = (fl & 2) && w1l <= w1r, e2 = (fl & 8) && w2l <= w2r;
    for (int x = 0; x < 256; x++) {
        int in1 = e1 && x >= w1l && x <= w1r, in2 = e2 && x >= w2l && x <= w2r;
        if ((fl & 3) == 3) in1 = !in1;
        if ((fl & 12) == 12) in2 = !in2;
        int in;
        if ((fl & 10) == 10) in = logic == 0 ? (in1 | in2) : logic == 1 ? (in1 & in2) : logic == 2 ? (in1 ^ in2) : !(in1 ^ in2);
        else in = in1 | in2;
        const int keep = mode == 0 ? 1 : mode == 1 ? in : mode == 2 ? !in : 0;
        if (!keep) { s_overlay[y][x] = 0xff000000u; s_any_blank = 1; }
    }
}

/* The presenter's rules on the CPU at the field's own position, vs the real picture. */
static long SelfCheck(const Ff2Field *f, int *fx, int *fy)
{
    /* The world map in blocks behind the curtain: where the curtain cuts a block, the engine's picture takes the colour at the cut, not at
     * the block's own left edge (the console, and the engine itself in the other modes, take the latter): that one part block is left out. */
    int cut0 = 0, cut1 = 0;
    if (Mode7Field(f)) {
        const int y0 = FirstVisible(f), b = (MOSAIC(y0) & 1) ? (MOSAIC(y0) >> 4) + 1 : 1;
        cut0 = Curtain(f, y0);
        if (b > 1 && cut0 > 0) cut1 = (cut0 + b - 1) / b * b;
    }
    long bad = 0;
    static uint32_t met[32768];         /* s_recolour: the picture's colour for each built colour */
    if (s_recolour) memset(met, 0, sizeof met);
    for (int sy = 0; sy < NL; sy++) {
        const uint8_t *row = f->pic + (size_t)sy * f->pitch;
        for (int sx = 0; sx < 256; sx++) {
            uint32_t argb;
            if (sx >= cut0 && sx < cut1) continue;
            if (s_overlay[sy][sx] >> 31) {
                argb = s_overlay[sy][sx];
            } else {
                uint16_t col = s_backdrop[sy][sx][0] & 0x7fff;
                unsigned z = s_backdrop[sy][sx][1];
                for (int bg = 0; bg < (s_menu ? 4 : 3); bg++) {
                    const uint16_t *t = s_bg[bg][sy + MARGIN][sx + XOFF];
                    if ((t[0] & 0x8000) && t[1] > z) { z = t[1]; col = t[0] & 0x7fff; }
                }
                const uint16_t *o = s_obj[sy + MARGIN][sx + XOFF];
                if ((sx < 8 || s_wbat || s_air.on) && (o[0] & 0x8000) && s_added[o[1] & 0x7f]) continue;   /* a person the game cuts off at its left edge; a runner */
                if ((o[0] & 0x8000) && ((unsigned)(o[1] & 0xf000) | 0xffe) > z) col = o[0] & 0x7fff;
                argb = s_lut[col];
            }
            const uint8_t *p = row + (size_t)sx * 4;
            if (s_recolour) {
                const unsigned c = (argb >> 19 & 31) | (argb >> 11 & 31) << 5 | (argb >> 3 & 31) << 10;
                const uint32_t q = 0xff000000u | (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | p[0];
                if (!met[c]) met[c] = q;
                if (met[c] != q) bad++;
                continue;
            }
            if (p[0] != (uint8_t)argb || p[1] != (uint8_t)(argb >> 8) || p[2] != (uint8_t)(argb >> 16)) {
                if (!bad) { *fx = sx; *fy = sy; }
                bad++;
            }
        }
    }
    /* (mixed colours can meet by chance: half water, half ground) */
    return s_recolour && bad * 50 < 256 * NL ? 0 : bad;
}

static void Report(void)
{
    if (!s_fields) return;
    unsigned long long refused = 0;
    for (int i = 0; i < 12; i++) refused += s_refused[i];
    fprintf(stderr, "[ff2_layers] fields %llu: built %llu, self-check exact %llu, WRONG %llu, refused %llu; "
                    "layer pictures %llu\n", s_fields, s_built, s_exact, s_wrong, refused, s_pictures);
    if (s_built)
        fprintf(stderr, "[ff2_layers] main-thread time per built field: build %.3f ms, self-check %.3f ms "
                        "(mean), max %.3f ms\n", 1000.0 * s_t_build / (double)s_built,
                1000.0 * s_t_check / (double)s_built, 1000.0 * s_t_max);
    if (s_glide > 0)
        fprintf(stderr, "[ff2_layers] glide: %llu moving fields (sprite groups %.2f mean), %llu pictures "
                        "drawn at in-between positions\n", s_glide_fields,
                s_glide_fields ? (double)s_group_sum / (double)s_glide_fields : 0.0, s_glide_pictures);
    if (s_steady > 0 || s_rhythm > 0)
        fprintf(stderr, "[ff2_layers] steady camera: %llu fields shown off the real camera; rhythm glide: "
                        "%llu object steps spread over 2-4 fields; trailing map edges kept from the previous field: %llu\n",
                s_steady_fields, s_rhythm_slots, s_trail_copies);
    if (s_calm_shake > 0)
        fprintf(stderr, "[ff2_layers] calm shake: %u battle background shake moves not shown\n", s_shake_moves);
    fprintf(stderr, "[ff2_layers] world map (flat mode 7) fields built as BG1: %llu; airship (per-line zoom) fields: %llu (%llu pictures at output resolution)\n",
            s_m7_fields, s_air_fields, s_air_gpu_pictures);
    fprintf(stderr, "[ff2_layers] sub-screen colour math (town water) baked into BG2: %llu fields; wading sprites: %llu pixels in %llu fields\n",
            s_submath_fields, s_wade_px, s_wade_fields);
    if (s_helper_ok > 0)
        fprintf(stderr, "[ff2_layers] helper thread: %llu fields adopted, %llu waited > 0.5 ms, longest wait %.3f ms\n",
                s_waits, s_waited_late, 1000.0 * s_wait_max);
    if (s_wide > 0) {
        fprintf(stderr, "[ff2_layers] widescreen: %llu world map fields 342 wide, %llu battles, %llu menus stretched, %llu other screens (black sides), %llu plain pictures with the "
                        "last sides, %llu black, %llu pictures without layers; SIDES GONE %u times; parked ships added at the sides: %llu fields\n",
                s_w_maps, s_w_battles, s_w_menus, s_w_narrow, s_w_held, s_w_black, s_w_bare, s_w_lost, s_w_ships);
        fprintf(stderr, "[ff2_layers] towns / dungeons wide: %llu fields (%llu with the last proven map, %llu with an open door or the like, %llu in blocks); map not found: %llu; world map closing or opening in blocks: %llu fields\n",
                s_w_towns, s_w_town_old, s_w_town_door, s_w_town_mosaic, s_w_town_lost, s_w_map_mosaic);
        fprintf(stderr, "[ff2_layers] townspeople completed at the sides: %llu fields; not (nobody drawn yet): %llu; sprite list not recognised: %llu; heroes who ran off the wide battle: %llu; from the airship: %llu fields with things at the sides, %llu with more land\n",
                s_w_people, s_w_people_none, s_w_people_other, s_w_runners, s_w_flight, s_w_land);
        fprintf(stderr, "[ff2_layers] battle fades (blocks) drawn wide: %llu; battle pictures not built for another reason: %llu; background lines without sides: %llu\n",
                s_w_bat_mosaic, s_w_bat_held, s_w_bat_lines);
        fprintf(stderr, "[ff2_layers] battle boxes stretched: %llu fields; a window over the line: %llu\n", s_w_boxes, s_w_boxes_not);
        fprintf(stderr, "[ff2_layers] camera jumps (plain picture while the soft camera trails): %u, largest %.1f px\n", s_cam_jumps, s_cam_jump_max);
    }
    if (s_menu_fields) fprintf(stderr, "[ff2_layers] menus (mode 0) as layers: %llu fields, %llu with something moving, %llu box edges eased\n", s_menu_fields, s_menu_moving, s_box_steps);
    if (s_par_fields) fprintf(stderr, "[ff2_layers] parallax: BG2 tied to the camera at its own speed in %llu fields\n", s_par_fields);
    if (s_sub_lock_fields) fprintf(stderr, "[ff2_layers] see-through layer (mist) kept in step with the map: %llu fields\n", s_sub_lock_fields);
    if (s_quake_fields) fprintf(stderr, "[ff2_layers] calm shake: %llu battle fields with the background put back in place\n", s_quake_fields);
    if (s_recoloured) fprintf(stderr, "[ff2_layers] damage floors / inverted colours shown in the map's own colours: %llu fields\n", s_recoloured);
    if (s_flashes) fprintf(stderr, "[ff2_layers] calm map flashes: %u flashes not shown\n", s_flashes);
    if (s_holds) fprintf(stderr, "[ff2_layers] calm battle start: %u times the map was held still instead of the zoom / mosaic\n", s_holds);
    fprintf(stderr, "[ff2_layers] refused:");
    for (int i = 0; i < 12; i++) if (s_refused[i]) fprintf(stderr, " %s %llu,", kRefuse[i], s_refused[i]);
    fprintf(stderr, "\n");
}

/* FF2_GLIDE_LOG=<file>: one CSV row per field (built or why not, camera move and lag,
 * groups, main-thread ms) to line up with SNESRECOMP_PICTURE_LOG when hunting stutters. */
static FILE *s_glog;
static int s_glog_checked;
static void GlideLog(unsigned frame, const char *what, double ms)
{
    if (!s_glog_checked) {
        s_glog_checked = 1;
        const char *pth = getenv("FF2_GLIDE_LOG");
        if (pth && *pth && (s_glog = fopen(pth, "w")) != NULL)
            fprintf(s_glog, "frame,status,bg1_h,bg1_v,cam_dx,cam_dy,lag_x,lag_y,groups,ms,spr_lag_groups,spr_lag_max,still_sprites,still_shift_max,still_shift_slot\n");
    }
    if (!s_glog) return;
    int lg = 0; float lm = 0;
    for (int g = 1; g < s_ngrp; g++) {
        float m = 0;
        for (int a = 0; a < 2; a++) {
            const float v1 = s_grp_lp[g][a] < 0 ? -s_grp_lp[g][a] : s_grp_lp[g][a];
            const float v2 = s_grp_lc[g][a] < 0 ? -s_grp_lc[g][a] : s_grp_lc[g][a];
            if (v1 > m) m = v1;
            if (v2 > m) m = v2;
        }
        if (m > 0) { lg++; if (m > lm) lm = m; }
    }
    fprintf(s_glog, "%u,%s,%d,%d,%d,%d,%.3f,%.3f,%d,%.3f,%d,%.3f,%d,%.3f,%d\n", frame, what, s_cur.hs[0], s_cur.vs[0],
            s_cam_dc[0], s_cam_dc[1], s_cam_lag_cur[0], s_cam_lag_cur[1], s_ngrp, ms, lg, lm,
            s_dbg_n, s_dbg_shift, s_dbg_slot);
}

/* Steady camera: after the BG moves of this field are known (s_bg_dx/dy). */
static void UpdateCamera(void)
{
    s_cam_lag_prev[0] = s_cam_lag_cur[0]; s_cam_lag_prev[1] = s_cam_lag_cur[1];
    s_cam_dc[0] = s_cam_dc[1] = 0;
    const int valid = !s_nocam && s_glide && s_prev.ok && s_cur.rigid[0] && s_prev.rigid[0] &&
                      s_cur.key[0] == s_prev.key[0] &&
                      abs(Wrap(s_cur.hs[0] - s_prev.hs[0], s_cur.ww[0])) <= GLIDE_MAX &&
                      abs(Wrap(s_cur.vs[0] - s_prev.vs[0], s_cur.wh[0])) <= GLIDE_MAX;
    for (int bg = 0; bg < NBG; bg++) {
        const int ok = s_glide && s_prev.ok && s_cur.rigid[bg] && s_prev.rigid[bg] && s_cur.key[bg] == s_prev.key[bg];
        s_bg_rp[bg][0] = s_bg_rc[bg][0]; s_bg_rp[bg][1] = s_bg_rc[bg][1];
        if (!ok) {
            s_bg_follow[bg] = 1;
            s_bg_rp[bg][0] = s_bg_rp[bg][1] = s_bg_rc[bg][0] = s_bg_rc[bg][1] = 0;
            s_bg_last[bg][0] = s_bg_last[bg][1] = -1000; s_bg_gap[bg][0] = s_bg_gap[bg][1] = 0;
            s_bg_p[bg][0] = s_bg_p[bg][1] = 0; s_bg_still_n[bg] = 0;
            s_bg_cam[bg] = 0; s_bg_shake[bg] = 0;
            continue;
        }
        const int d[2] = {s_bg_dx[bg], s_bg_dy[bg]};
        const int dc[2] = {valid ? s_bg_dx[0] : 0, valid ? s_bg_dy[0] : 0};
        /* Fixed only after 3 camera-moving fields in a row without a move (Dec 10, user: the
         * water flickered only walking RIGHT: its own flow -1 px cancelled the camera's +1 on
         * every 8th field, which looked like "fixed" and dropped the camera lag for a field). */
        if (dc[0] || dc[1]) {
            if (d[0] == dc[0] && d[1] == dc[1]) { s_bg_follow[bg] = 1; s_bg_still_n[bg] = 0; }
            else if (!d[0] && !d[1]) { if (++s_bg_still_n[bg] >= 3) s_bg_follow[bg] = 0; }
            else s_bg_still_n[bg] = 0;
        }
        if (s_calm_shake < 0) {
            const char *e = getenv("FF2_CALM_SHAKE");
            s_calm_shake = e ? atoi(e) != 0 : 1;
            fprintf(stderr, "[ff2_layers] calm shake (battle screen shake not shown) %s (FF2_CALM_SHAKE=0 = show it)\n",
                    s_calm_shake ? "ON" : "off");
        }
        const int shake = s_calm_shake && s_nocam && !s_menu && (abs(d[0]) >= 2 || abs(d[1]) >= 2);
        if (shake) { s_bg_shake[bg] = 12; ++s_shake_moves; }
        else if (s_bg_shake[bg] > 0) --s_bg_shake[bg];
        for (int a = 0; a < 2; a++) {
            const int own = d[a] - (s_bg_follow[bg] ? dc[a] : 0);
            float r = s_bg_rp[bg][a];
            if (s_bg_shake[bg] > 0) {                  /* CALM SHAKE: cancel and hold */
                r -= (float)own;
                if (r > GLIDE_MAX || r < -GLIDE_MAX) r = 0;
                s_bg_rc[bg][a] = r;
                continue;
            }
            if (own && s_rhythm > 0 && (bg != 0 || !valid)) {
                const int gap = (int)(s_fieldno - (unsigned)s_bg_last[bg][a]);
                /* learned on the same gap twice; then a gap within 1 of it still counts
                 * (the water's 8-field rhythm sometimes takes 9) */
                if (gap >= 2 && gap <= 8 && gap == s_bg_gap[bg][a]) s_bg_p[bg][a] = gap;
                const int L = s_bg_p[bg][a];
                const int P = L && gap >= 2 && gap <= 9 && abs(gap - L) <= 1 ? gap : 1;
                s_bg_gap[bg][a] = gap;
                s_bg_last[bg][a] = (int)s_fieldno;
                r -= (float)own;
                s_bg_ds[bg][a] = P > 1 ? (float)abs(own) / (float)P : (float)abs(own) + 0.25f;
            }
            const float ds = s_bg_ds[bg][a] > 0 ? s_bg_ds[bg][a] : 1.0f;
            if (r > 0) r = r > ds ? r - ds : 0;
            else if (r < 0) r = -r > ds ? r + ds : 0;
            if (r > GLIDE_MAX || r < -GLIDE_MAX) r = 0;
            s_bg_rc[bg][a] = r;
        }
        s_bg_cam[bg] = valid && s_steady && s_bg_follow[bg];
    }
    if (!valid) {
        s_cam_valid = 0; s_cam_last[0] = s_cam_last[1] = 0; s_cam_v[0] = s_cam_v[1] = 0;
        s_cam_lag_prev[0] = s_cam_lag_prev[1] = s_cam_lag_cur[0] = s_cam_lag_cur[1] = 0;
        return;
    }
    s_cam_dc[0] = s_bg_dx[0]; s_cam_dc[1] = s_bg_dy[0];
    if (!s_cam_valid) { s_cam_lag_prev[0] = s_cam_lag_prev[1] = 0; }
    s_cam_valid = 1;
    if (!s_steady) { s_cam_lag_cur[0] = s_cam_lag_cur[1] = 0; return; }
    /* Dec 10 v2 (glide-jump1: v1's mean-speed filter itself made a near-stop ~16 fields
     * after every reversal, when the mean changed sign): while the camera moves, the shown
     * camera falls behind by 1/8 of the move per field (ease-in: 0.875 px for 8 fields), up to
     * 1 px; on a field without a move it releases up to the last move's size, so the game's
     * one-field stops (each jump start) are filled. Replayed on glide-jump1: 45 game stops,
     * 0 shown stops, 0 partial ones. Never ahead by more than 1 px after a reversal; drains
     * the same way. */
    int moving = 0;
    if (s_ease > 0) {
        /* EASED CAMERA (Dec 10, "still a little harsh"): the shown camera has a speed v that
         * changes by at most A px/field per field (ease-in and ease-out), aiming at the speed
         * that would close the remaining distance err = real - shown with that same braking:
         * sqrt(2 A |err|). Walking at 1 px/field it settles about 1/(2A) px behind (level 1:
         * A = 1/8, ~4 px, ramps over 8 fields; level 2: A = 1/16, ~8 px, 16 fields); a stop
         * glides out over the same time; the game's one-field stops become a small dip.
         * Never more than M px from the real camera (BG margin is 16 px). */
        float A = s_ease >= 2 ? 1.0f / 16.0f : 1.0f / 8.0f;
        /* Reversals (ease2 log): with the same A for braking the shown camera kept going the
         * old way and swung up to 24 px off (clamped at 9 = an abrupt correction, 395 fields).
         * Turning against the current speed may change it 4x as fast (overshoot v^2 / 8A:
         * 2 px at level 2); replay of ease2 + jump5: max 11.6 px off, max speed change 0.25
         * px/field (turns only; 0.0625 otherwise). */
        float M = s_ease >= 2 ? 12.0f : 7.0f;
        if (s_par_on && (s_par[0] > 1 || s_par[1] > 1)) {
            /* PARALLAX at 2x: BG2 moves 2 x (lag + step) and has 16 px to spare, so the camera may trail 6 px
             * at most: ease quicker (v^2 / 2A = 6 for the walking speed v; kept until it stands). */
            static float quick = 1.0f / 12.0f;
            const int v = abs(s_cam_dc[0]) > abs(s_cam_dc[1]) ? abs(s_cam_dc[0]) : abs(s_cam_dc[1]);
            if (v) quick = (float)(v * v) / 12.0f;
            if (quick > A) A = quick;
            M = 6.0f;
        }
        /* RUNNING (Dec 16, user: after a battle or a door "the screen gets blurry in that instant" when running at once;
         * "you have to walk first"): A is made for walking. From a standstill to 2 px a field the shown camera
         * fell 12 px behind (the limit M) in 7 fields and was then dragged along: 0.4 -> 2 px from one field to the
         * next = the blur, and the still softening gone as suddenly. Now A grows with the speed so that the camera
         * reaches it before the limit (v (v / A + 1) / 2 = M - 1: running 0.2 px a field more each field, there in
         * 10 fields, 9 px behind), and brakes in whole fields: it stops exactly, without swinging. Kept until the next
         * step at another speed. Walking (1 px) is as it was. */
        static float run;
        {
            const int v = abs(s_cam_dc[0]) > abs(s_cam_dc[1]) ? abs(s_cam_dc[0]) : abs(s_cam_dc[1]);
            if (v || (s_cam_v[0] == 0 && s_cam_v[1] == 0)) run = v ? (float)(v * v) / (2.0f * (M - 1.0f) - (float)v) : 0.0f;
        }
        const int fast = run > A && !(s_par_on && (s_par[0] > 1 || s_par[1] > 1));
        if (fast) A = run;
        for (int a = 0; a < 2; a++) {
            const float lag0 = s_cam_lag_prev[a] - (float)s_cam_dc[a];
            const float err = -lag0;
            const float des = fast ? copysignf(A * (sqrtf(1.0f + 8.0f * fabsf(err) / A) - 1.0f) / 2.0f, err)
                                   : fabsf(err) > 1e-6f ? copysignf(sqrtf(2.0f * A * fabsf(err)), err) : 0.0f;
            const float lim = des * s_cam_v[a] < 0 ? 4.0f * A : A;
            float dv = des - s_cam_v[a];
            if (dv > lim) dv = lim;
            if (dv < -lim) dv = -lim;
            s_cam_v[a] += dv;
            if (fast && fabsf(err) <= A && fabsf(s_cam_v[a]) <= A * 1.001f) s_cam_v[a] = err;   /* arrived */
            float lag = lag0 + s_cam_v[a];
            if (lag > M) lag = M;
            if (lag < -M) lag = -M;
            if (fabsf(lag) < 1.0f / 64.0f && fabsf(s_cam_v[a]) < A * 1.001f) { lag = 0; s_cam_v[a] = 0; }
            s_cam_lag_cur[a] = lag;
            moving |= lag != 0 || s_cam_lag_prev[a] != 0;
        }
        if (moving) ++s_steady_fields;
        return;
    }
    for (int a = 0; a < 2; a++) {
        float lag = s_cam_lag_prev[a];
        const int dc = s_cam_dc[a];
        if (dc) {
            lag -= (float)dc / 8.0f;
            if (lag > 1) lag = 1;
            if (lag < -1) lag = -1;
            s_cam_last[a] = abs(dc);
        } else {
            const float rel = s_cam_last[a] ? (float)s_cam_last[a] : 1.0f;
            if (lag > 0) lag = lag > rel ? lag - rel : 0;
            else if (lag < 0) lag = -lag > rel ? lag + rel : 0;
            s_cam_last[a] = 0;
        }
        s_cam_lag_cur[a] = lag;
        moving |= lag != 0 || s_cam_lag_prev[a] != 0;
    }
    if (moving) ++s_steady_fields;
}

int Ff2Layers_Wanted(void)
{
    if (s_on < 0) {
        const char *e = getenv("FF2_LAYERS");
        const int gl_only = e && !strcmp(e, "gl");
        s_mode_nosubmit = e && !strcmp(e, "nosubmit");
        s_on = !(e && e[0] == '0') && !gl_only &&
               (Ff2Screen_PicturesPerSecond() > 60 || Ff2Screen_TvLayers());
        if (s_on) atexit(Report);
        fprintf(stderr, "[ff2_layers] GPU layers %s\n",
                s_on ? (s_mode_nosubmit ? "BUILD + SELF-CHECK ONLY (FF2_LAYERS=nosubmit: never shown)"
                                        : "ON (field positions, self-checked every field; FF2_LAYERS=0 = off)")
                     : gl_only ? "off (FF2_LAYERS=gl: OpenGL presenter only)"
                               : "off (used above 60 pictures/s and in TV mode; FF2_TV_LAYERS=0 = off in TV)");
        if (s_on && Ff2Screen_TvMode())
            fprintf(stderr, "[ff2_layers] TV mode: one picture per field (the field itself, t = 1); "
                            "still softening off\n");
    }
    return s_on;
}

/* CALM BATTLE SHAKE, FF2 (Dec 15, user: Titan shakes the screen; flash1.csv: BG1 and BG2 H = 0,2,2,1,2,4,2,1, again
 * and again, for 65 fields). The calm shake of UpdateCamera only works on rigid backgrounds, and FF2 scrolls its battle
 * backgrounds line by line. In a battle BG2's own H is 0 (the enemies' slide-in and their vanishing lines move
 * only BG1), so 1..8 px on 64 lines or more is a shake. After the self-check passed at the real position, those
 * lines of BG2, and BG1's lines with the same offset, are moved back; what that uncovers lies under the 8 px
 * strips the game hides at each side. */
static int SmallH(int h, int mod) { h &= mod - 1; return h >= mod / 2 ? h - mod : h; }
static void CalmQuake(const Ff2Field *f)
{
    if (s_calm_shake < 0) {
        const char *e = getenv("FF2_CALM_SHAKE");
        s_calm_shake = e ? atoi(e) != 0 : 1;
    }
    if (!s_calm_shake || !s_nocam || (BGMODE(FirstVisible(f)) & 7) != 1) return;
    int n = 0;
    for (int y = 0; y < NL; y++) {
        const int h = SmallH(HS(y, 1), 1024);
        n += !(INIDISP(y) & 0x80) && h && abs(h) <= 8;
    }
    if (n < 64) return;
    ++s_quake_fields;
    for (int y = 0; y < NL; y++) {
        const int h = SmallH(HS(y, 1), 1024);
        if (!h || abs(h) > 8) continue;
        for (int bg = 0; bg < 2; bg++) {
            if (s_cur.rigid[bg] || (!bg && SmallH(HS(y, 0), 256) != h)) continue;
            if (s_wbat) {                       /* the whole wide line; the 16 px beyond it are the spare */
                Texel *all = s_bg[bg][y + MARGIN];
                if (h > 0) { memmove(all + h, all, sizeof(Texel) * (size_t)(LW - h)); memset(all, 0, sizeof(Texel) * (size_t)h); }
                else { memmove(all, all - h, sizeof(Texel) * (size_t)(LW + h)); memset(all + LW + h, 0, sizeof(Texel) * (size_t)-h); }
                continue;
            }
            Texel *row = &s_bg[bg][y + MARGIN][XOFF];
            if (h > 0) { memmove(row + h, row, sizeof(Texel) * (size_t)(256 - h)); memset(row, 0, sizeof(Texel) * (size_t)h); }
            else { memmove(row, row - h, sizeof(Texel) * (size_t)(256 + h)); memset(row + 256 + h, 0, sizeof(Texel) * (size_t)-h); }
        }
    }
}

/* Row y of the wide backdrop and overlay. A map that fills the picture: nothing over it, except blank lines and an
 * iris (stretched, so that it reaches both edges at the same moment); the columns the game hides at its own edges
 * (EdgeOverlay) are ordinary map here. Else: black sides. */
static int BatPeriod(const uint16_t w[32])
{
    for (int p = 1; p <= 16; p++) {
        int c = 0;
        while (c + p < 32 && w[c] == w[c + p]) c++;
        if (c + p == 32) return p;
    }
    return 0;
}
/* The battle background beyond its own 256 px, after the self-check: every line whose BG2 is the scenery (no vertical
 * scroll, at most 8 px of shake sideways; the boxes' lines use the other half of the tilemap). */
static void BatFill(const Ff2Field *f)
{
    static uint16_t w[18][32];
    int per[18], mirror = 1;
    const int y0 = FirstVisible(f);
    const unsigned sc = BGXSC(y0, 1), base = (sc & 0xfc) << 8, tadr = ((BGTILE(y0) >> 4) & 0xf) << 12;
    for (int ty = 0; ty < 18; ty++) {
        for (int c = 0; c < 32; c++) w[ty][c] = f->vram[(base + (unsigned)(ty * 32 + c)) & 0x7fff];
        per[ty] = BatPeriod(w[ty]);
        if (ty < 8 && !per[ty]) mirror = 0;          /* the grassland: only its floor does not repeat */
    }
    for (int row = -1; row < NL; row++) {                /* (row -1: the first line of a mosaic's blocks) */
        const int sy = row < 0 ? 0 : row;
        if ((INIDISP(sy) & 0x80) || !(TM(sy) & 2)) continue;
        int h = HS(sy, 1) & 1023;
        if (h >= 512) h -= 1024;
        const int my = row + 1, ty = my >> 3;
        if (ty >= 18) break;
        if (h < -8 || h > 8 || (VS(sy, 1) & 511)) { ++s_w_bat_lines; continue; }
        const uint16_t *mtab = BgMathOn(f, sy, 1) ? BgMathTable(f, sy) : 0;
        const int bg3top = (BGMODE(sy) & 8) != 0;
        for (int lx = 0; lx < LW; lx++) {
            const int x = lx - XOFF, mx = x + h;                            /* place in the background */
            if (mx >= 0 && mx < 256 && x >= 0 && x < 256) continue;          /* built already */
            int c = mx >> 3;
            unsigned e;
            if (per[ty]) { c %= per[ty]; e = w[ty][c < 0 ? c + per[ty] : c]; }
            else if (!mirror || (c >= 0 && c < 32)) e = w[ty][c & 31];
            else if (c >= 32 && w[ty][30] == w[ty][31]) e = w[ty][31];      /* plain grass up to the edge: it goes on */
            else e = w[ty][c < 0 ? -1 - c : 63 - c] ^ 0x4000u;
            const unsigned px = (unsigned)mx & 7, py = (e & 0x8000) ? 7 - ((unsigned)my & 7) : (unsigned)my & 7;
            const unsigned sh = (e & 0x4000) ? px : 7 - px, a = (tadr + (e & 0x3ff) * 16 + py) & 0x7fff;
            const unsigned p = f->vram[a], q = f->vram[(a + 8) & 0x7fff];
            const unsigned col = ((p >> sh) & 1) | ((p >> (8 + sh)) & 1) << 1 | ((q >> sh) & 1) << 2 | ((q >> (8 + sh)) & 1) << 3;
            Texel *t = &s_bg[1][row + MARGIN][lx];
            if (!col) { (*t)[0] = (*t)[1] = 0; continue; }
            const unsigned ci = ((e >> 10) & 7) * 16 + col;
            (*t)[0] = mtab ? mtab[ci] : (uint16_t)((f->cgram[ci] & 0x7fff) | 0x8000);
            (*t)[1] = (uint16_t)(BgDepth(1, (e >> 13) & 1, bg3top) << 12 | 0xfff);
        }
    }
    s_bg_used |= 2u;
}

static void WideRow(const Ff2Field *f, int y, uint16_t back)
{
    Bank *B = s_build;
    uint32_t *o = B->wover[y];
    for (int k = 0; k < WIDE; k++) { B->wback[y][k][0] = back; B->wback[y][k][1] = 0; }
    if ((!s_wmap && !s_wbat && !s_town) || (INIDISP(y) & 0x80)) {
        for (int k = 0; k < WIDE; k++) o[k] = k < EXT || k >= EXT + 256 ? 0xff000000u : s_overlay[y][k - EXT];
        return;
    }
    const int clip = (CGWSEL(y) & 0xc0) != 0;
    for (int k = 0; k < WIDE; k++) {
        const uint32_t c = clip ? s_overlay[y][k * 256 / WIDE] : 0;
        o[k] = c == 0xff000000u ? c : 0;
    }
    const int cur = s_town || s_wmap ? Curtain(f, y) : -1;
    if (cur > 1) {                      /* the curtain closes over the whole wide picture, not over the old one */
        const int h = ((cur - 1) * (WIDE / 2) + 63) / 127;
        const uint8_t *q = f->pic + (size_t)y * f->pitch;
        const uint32_t c = 0xff000000u | (uint32_t)q[2] << 16 | (uint32_t)q[1] << 8 | q[0];
        for (int k = 0; k < h; k++) o[k] = o[WIDE - 1 - k] = c;
        s_any_blank = 1;
    }
}

/* Keep this field's sides (at the field's own position) for plain pictures that may follow. */
static int SideIn(void) { return s_side_kind == 2 ? 8 : 1; }      /* columns the game hides at each of its own edges */
static void KeepSides(const Ff2Field *f, int kind)
{
    s_side_kind = kind;
    const int in = SideIn(), bg = kind == 2 ? 1 : 0;
    for (int y = 0; y < NL; y++)
        for (int k = 0; k < WIDE; k++) {
            if (k == EXT + in) k = EXT + 256 - in;        /* the old picture is not needed, but for the two columns the game hides */
            if (s_build->wover[y][k] >> 31) { s_side[y][k] = 0; continue; }
            const uint16_t *t = s_bg[bg][y + MARGIN][k + MARGIN];
            unsigned col = (t[0] & 0x8000 ? t[0] : s_build->wback[y][k][0]) & 0x7fff, z = t[0] & 0x8000 ? t[1] : 0, rank = 4096;
            if (kind == 3) {
                const uint16_t *q = s_bg[1][y + MARGIN][k + MARGIN];
                if ((q[0] & 0x8000) && q[1] > z) { z = q[1]; col = q[0] & 0x7fff; }
            }
            for (int g = 0; g < s_ngrp; g++) {
                if (s_grp_air[g] == 1 || kind == 2) continue;
                const uint16_t *q = s_grp[g][y + MARGIN][k + MARGIN];
                if (!(q[0] & 0x8000) || (q[1] & 0xfffu) >= rank) continue;
                rank = q[1] & 0xfff;
                if (((q[1] & 0xf000u) | 0xffeu) > z) col = q[0] & 0x7fff;
            }
            s_side[y][k] = (uint16_t)(col | 0x8000);
        }
    s_side_ok = 1;
    s_side_frame = s_side_shown = f->frame;
}

/* Sides that vanish although the picture is not black = a flash at both edges: logged, must not happen. */
static void SidesLost(const Ff2Field *f, const char *why)
{
    if (!s_side_ok || f->frame - s_side_shown > 3) return;
    if (++s_w_lost > 60) return;
    const int y = FirstVisible(f);
    fprintf(stderr, "[ff2_layers] field %u: SIDES GONE (%s; mode %02x tm %02x mosaic %02x cgwsel %02x cgadsub %02x inidisp %02x zoom %d..%d kind %d)\n",
            f->frame, why, BGMODE(y), TM(y), MOSAIC(y), CGWSEL(y), CGADSUB(y), INIDISP(y), M7(y, 0), M7(NL - 1, 0), s_world.kind);
}

/* A battle field that is shown as the game's own picture. Every battle fades in and out through a MOSAIC (blocks of 2-16 px
 * while the brightness goes 0..15), about 16 fields each way: the background beside it is drawn new for this field, in the same
 * blocks and the same light; else the sides would be black and pop in when the fade is over. */
static void BattleSides(const Ff2Field *f)
{
    memset(s_bg[1], 0, sizeof s_bg[1]);
    for (int row = -1; row < NL; row++) {
        const int y = row < 0 ? 0 : row;
        if (!(INIDISP(y) & 0x80) && (TM(y) & 2))
            BgRow(f, y, 1, (unsigned)(row + 1 + VS(y, 1)), (unsigned)HS(y, 1), 256, &s_bg[1][row + MARGIN][XOFF]);
    }
    BatFill(f);
    s_side_kind = 2;
    int blocks = 0;
    for (int y = 0; y < NL; y++) {
        const int m = (MOSAIC(y) & 2) ? (MOSAIC(y) >> 4) + 1 : 1, from = (y + 1) - (y + 1) % m - 1;     /* the PPU counts its lines from 1 */
        blocks |= m > 1;
        /* the enemies (BG1) slide in during the fade; its blocks are BG2's only then */
        static Texel in[LW];
        const int h = HS(y, 0) & 511, slide = !(INIDISP(y) & 0x80) && (TM(y) & 1) && !((MOSAIC(y) & 1) && (MOSAIC(y) >> 4)) && h && h != 256;
        if (slide) {
            int x0 = h < 256 ? -h : 248, x1 = h < 256 ? 8 : 768 - h;
            if (x0 < -XOFF) x0 = -XOFF;
            if (x1 > 256 + XOFF) x1 = 256 + XOFF;
            memset(in, 0, sizeof in);
            if (x1 > x0) BgRow(f, y, 0, (unsigned)(y + 1 + VS(y, 0)), (unsigned)(h + x0), x1 - x0, &in[XOFF + x0]);
        }
        for (int k = 0; k < WIDE; k++) {
            if (k == EXT + 8) k = EXT + 248;
            const int x = k - EXT, bx = x - ((x % m) + m) % m;                 /* blocks count from the old left edge */
            const uint16_t *t = s_bg[1][from + MARGIN][bx + XOFF];
            if (slide && (in[x + XOFF][0] & 0x8000) && (!(t[0] & 0x8000) || in[x + XOFF][1] > t[1])) t = in[x + XOFF];
            s_side[y][k] = (uint16_t)((t[0] & 0x8000 ? t[0] : f->cgram[0]) | 0x8000);
        }
    }
    s_w_bat_mosaic += (unsigned)blocks;
    s_side_ok = 1;
    s_side_frame = s_side_shown = f->frame;
}

/* A field shown as the plain picture (refused or WRONG): the picture itself in the middle; beside it the last sides if
 * this still is the world map, else black. Returns 1 when sides were kept. */
static int PlainWide(const Ff2Field *f, const char *why)
{
    int black = 1, map = 0, mode = -1, battle = 0;
    for (int y = 0; y < NL; y++) if (!(INIDISP(y) & 0x80) && (INIDISP(y) & 15)) {
        black = 0; mode = BGMODE(y) & 7; battle |= (BGMODE(y) & 0x27) == 1 && (TM(y) & 8);
        map |= s_side_kind == 2 ? mode == 1 && (TM(y) & 8) : s_side_kind == 3 ? mode == 1 && !(TM(y) & 8) : mode == 7;
    }
    if (battle && !black && s_bat_on > 0) { BattleSides(f); map = 1; }
    if (black || mode) s_stretch = 0;
    s_was_black = black;
    const int hold = s_side_ok && !black && map && f->frame - s_side_frame < 120;
    if (black) { s_side_ok = 0; ++s_w_black; }
    else if (hold) {
        ++s_w_held; s_side_shown = f->frame;
        if (s_side_kind == 2 && !(MOSAIC(100) >> 4) && s_w_bat_held++ < 10)     /* what is left to teach the builder (none in the recordings) */
            fprintf(stderr, "[ff2_layers] field %u: battle picture not built (%s; tm %02x ts %02x cgadsub %02x cgwsel %02x mosaic %02x): sides without its effect\n",
                    f->frame, why, TM(100), TS(100), CGADSUB(100), CGWSEL(100), MOSAIC(100));
    }
    else { SidesLost(f, why); s_side_ok = 0; }
    const int in = SideIn();
    for (int y = 0; y < NL; y++) {
        uint32_t *o = s_build->wover[y];
        const int dark = (INIDISP(y) & 0x80) != 0;
        const unsigned l = INIDISP(y) & 15;
        for (int k = 0; k < WIDE; k++) {
            const unsigned c = k < EXT + in || k >= EXT + 256 - in ? s_side[y][k] : 0;
            o[k] = !hold || dark || !(c & 0x8000) ? 0xff000000u :
                0xff000000u | (uint32_t)level(c & 31, l) << 16 | (uint32_t)level((c >> 5) & 31, l) << 8 | level((c >> 10) & 31, l);
        }
        if (dark) continue;
        const uint8_t *p = f->pic + (size_t)y * f->pitch;
        for (int x = 0; x < 256; x++, p += 4)
            if (!hold || (x >= in && x < 256 - in)) o[EXT + x] = 0xff000000u | (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | p[0];
    }
    return hold;
}

/* A field shown as the plain picture while the soft camera trails = the map jumps by the lag at once. Counted. */
static void CameraJump(const Ff2Field *f, const char *why)
{
    if (!s_prev.ok || !s_cam_valid || s_steady <= 0) return;
    const float lx = fabsf(s_cam_lag_cur[0]), ly = fabsf(s_cam_lag_cur[1]), m = lx > ly ? lx : ly;
    if (m < 0.5f || !f->visible_lines) return;
    if (m > s_cam_jump_max) s_cam_jump_max = m;
    if (++s_cam_jumps <= 40)
        fprintf(stderr, "[ff2_layers] field %u: CAMERA JUMP %.1f px (%s)\n", f->frame, m, why);
}

static const char *s_plain_why = "";
/* A battle picture is divided above the boxes, always (run-wide5: "something crosses the line = not stretched" fired on 8 single
 * fields in 25 battles, an effect flying past: the boxes jumped to their old width for 1/60 s, and the user saw it).
 * A window of the text layer over that line would be torn apart: counted and logged, none seen so far. */
static void Boxes(const Ff2Field *f)
{
    s_boxes = s_boxes_on;
    if (!s_boxes) return;
    ++s_w_boxes;
    if (!s_wbat) return;
    int n = 0;
    for (int x = 8; x < 248; x++) {
        const uint16_t *t = s_bg[2][BOXES_Y + MARGIN][x + XOFF];
        n += (t[0] & 0x8000) && (t[0] & 0x7fff);
    }
    if (n >= 16 && s_w_boxes_not++ < 10)
        fprintf(stderr, "[ff2_layers] field %u: a window crosses the line above the battle boxes (%d px)\n", f->frame, n);
}
static void BuildField(const Ff2Field *f)
{
    s_valid = 0;
    s_cur.ok = 0;
    if (!s_on || !f || !f->pic) { s_prev.ok = 0; return; }
    ++s_fields;
    s_boxes = 0;
    if (s_wide < 0) s_wide = Ff2Screen_Wide();
    if (s_bat_on < 0) {
        const char *b = getenv("FF2_WIDE_BATTLE"), *mn = getenv("FF2_WIDE_MENU");
        const char *bx = getenv("FF2_WIDE_BOXES");
        const char *tw = getenv("FF2_WIDE_TOWN");
        s_town_on = !(tw && tw[0] == '0');
        s_bat_on = !(b && b[0] == '0'); s_stretch_on = !(mn && mn[0] == '0'); s_boxes_on = !(bx && bx[0] == '0');
    }
    const int why = Refuse(f);
    if (why >= 0) { ++s_refused[why]; s_plain_why = kRefuse[why]; CameraJump(f, s_plain_why); s_prev.ok = 0; GlideLog(f->frame, kRefuse[why], 0); return; }
    int bright = 15;
    s_any_blank = 0;
    for (int y = 0; y < NL; y++) {
        if (INIDISP(y) & 0x80) { s_any_blank = 1; continue; }
        bright = INIDISP(y) & 15;
    }
    const double t0 = Now();
    UpdateLut(bright);
    if (s_glide < 0) {
        const char *g = getenv("FF2_GLIDE");
        s_glide = !(g && g[0] == '0');
        fprintf(stderr, "[ff2_layers] glide (in-between positions) %s\n", s_glide ? "ON (FF2_GLIDE=0 = off)" : "off");
        const char *sc = getenv("FF2_STEADY_CAMERA"), *rg = getenv("FF2_RHYTHM_GLIDE");
        s_steady = s_glide && !(sc && sc[0] == '0');
        const char *ce = getenv("FF2_CAMERA_EASE");
        s_ease = ce && ce[0] >= '0' && ce[0] <= '2' ? ce[0] - '0' : 2;   /* user's pick, Dec 10 */
        s_rhythm = s_glide && !(rg && rg[0] == '0');
        fprintf(stderr, "[ff2_layers] steady camera %s (eased level %d: FF2_CAMERA_EASE=0 minimal, 1 gentle, "
                        "2 soft), rhythm glide %s\n",
                s_steady ? "ON (FF2_STEADY_CAMERA=0 = off)" : "off", s_ease,
                s_rhythm ? "ON (FF2_RHYTHM_GLIDE=0 = off)" : "off");
    }
    ++s_fieldno;
    s_bg_used = 0;
    s_air.on = 0;
    s_wmap = s_wbat = s_town = 0;
    if (s_wide > 0 && !s_menu && !Mode7Field(f)) {
        const int y0 = FirstVisible(f);
        s_wbat = s_bat_on && (BGMODE(y0) & 0x27) == 1 && (TM(y0) & 8);
        int hs = 0, vs = 0;
        if (!s_wbat && s_town_on && (BGMODE(y0) & 0x77) == 1 && (TM(y0) & 1) && !(TM(y0) & 8) && Rigid(f, 0, &hs, &vs))
            s_town = Ff2Wide_Locate(f, &s_map_now, hs, vs, &s_tview);
        if (!s_town && !s_wbat && s_map_now.kind == 3 && ++s_w_town_lost <= 30)
            fprintf(stderr, "[ff2_layers] field %u: town map %d not found in the picture (mosaic %02x, lines %d)\n", f->frame, s_map_now.number, MOSAIC(y0), f->visible_lines);
        if (s_town) { s_w_town_old += s_tview.map != &s_map_now; s_w_town_door += s_tview.bad != 0; s_w_town_mosaic += (MOSAIC(y0) >> 4) != 0; }
    }
    if (s_wide > 0 && Mode7Field(f)) {
        /* the world map; not the trip through space (one zoom other than 1:1 for all lines: a planet on black) */
        int flat = 1, same = 1;
        const int y0 = FirstVisible(f);
        for (int y = y0; y < NL; y++) if (!(INIDISP(y) & 0x80)) { flat &= M7(y, 0) == 256; same &= M7(y, 0) == M7(y0, 0); }
        /* (a picture that starts to zoom right after the wide map stays wide as long as the plane covers it) */
        s_wmap = flat || !same || s_world.fx || (s_side_ok && M7(y0, 0) <= 766);
    }
    s_colx0 = s_wmap || s_town ? -XOFF : -MARGIN;
    s_colx1 = s_wmap || s_town ? 256 + XOFF : 256 + MARGIN;
    memcpy(s_oam, f->oam, sizeof s_oam);
    memcpy(s_ohigh, f->high, sizeof s_ohigh);
    for (int bg = 0; bg < NBG; bg++) BuildBg(f, bg);   /* FF2: BG1 first - BG2's sub-screen bake reads it */
    for (int bg = 0; bg < NBG; bg++) {
        s_bg_dx[bg] = s_bg_dy[bg] = 0;
        if (!s_glide || !s_prev.ok || !s_cur.rigid[bg] || !s_prev.rigid[bg] || s_cur.key[bg] != s_prev.key[bg]) continue;
        const int dx = Wrap(s_cur.hs[bg] - s_prev.hs[bg], s_cur.ww[bg]), dy = Wrap(s_cur.vs[bg] - s_prev.vs[bg], s_cur.wh[bg]);
        if (abs(dx) > GLIDE_MAX || abs(dy) > GLIDE_MAX) continue;
        s_bg_dx[bg] = dx; s_bg_dy[bg] = dy;
    }
    {   /* FFMQ: battles have TM bit 3 set (no BG4 in mode 1; fields use $17) */
        int y0 = 0;
        while (y0 < NL - 1 && (INIDISP(y0) & 0x80)) y0++;
        s_nocam = s_menu || ((TM(y0) & 0x08) && !Mode7Field(f));   /* (mode 7: TM $1F can be left over) */
    }
    MenuBoxes(f);
    const int sub_lock = s_sub_lock && (s_cur.key[1] >> 31) && s_cur.rigid[0] && s_cur.rigid[1];
    if (sub_lock) { s_bg_dx[1] = s_bg_dx[0]; s_bg_dy[1] = s_bg_dy[0]; s_bg_follow[1] = 1; ++s_sub_lock_fields; }
    UpdateCamera();
    if (sub_lock) s_bg_rp[1][0] = s_bg_rp[1][1] = s_bg_rc[1][0] = s_bg_rc[1][1] = 0;
    s_par_ok = s_par_on && !s_nocam && s_cur.rigid[0] && s_cur.rigid[1];
    for (int a = 0; a < 2 && s_par_ok; a++) {
        const double want = (double)s_par[a] * (a ? s_cur.vs[0] : s_cur.hs[0]);
        s_par_frac[a] = (float)(want - floor(want));
        if (((int)floor(want) ^ (a ? s_cur.vs[1] : s_cur.hs[1])) & 0xff) s_par_ok = 0;
    }
    if (s_par_ok) ++s_par_fields;
    /* SPRITE DELAY (Dec 10, world map "the town / cave / battlefield icons shake"; motion-wm):
     * FFMQ's sprites are one field AHEAD of its BG scroll - the icons start moving one field
     * before the map and stop one field after it (1223: icons -1 px, BG1 still; 1224: BG1
     * +1). Smooth scrolling at 240 made that 1 px wobble at every start, stop and corner
     * visible. Show the sprites of the PREVIOUS capture with this field's backgrounds (they
     * belong together), paired with this field's camera move for the glide/rhythm maths.
     * The self-check still compares this field's own sprites. FF2_SPRITE_DELAY=0 = off. */
    static int s_sdelay = -1;
    if (s_sdelay < 0) {
        /* Dec 10, user A/B (run-wm5b): the icons only stand still WITHOUT the delay. The
         * "one field ahead" came from the motion recorder, which reads OAM at the END of the
         * field - after FFMQ uploaded the NEXT field's sprites in the bottom forced-blank lines
         * (the capture used here reads it on the last visible line: sprites and BGs agree).
         * The world-map shaking was the OAM slot reshuffle (GroupFor). Off unless asked for. */
        const char *e = getenv("FF2_SPRITE_DELAY");
        s_sdelay = e && e[0] == '1';
        fprintf(stderr, "[ff2_layers] sprites shown one field later, with the backgrounds they belong to: %s\n",
                s_sdelay ? "ON (FF2_SPRITE_DELAY=1)" : "off (FF2_SPRITE_DELAY=1 = on, experiment)");
    }
    AddShips(f);
    AddPeople(f);
    AddRunners(f);
    AddFlight(f);
    static Ff2Field s_saved;
    static int s_saved_ok;
    if (s_sdelay && s_saved_ok && s_prev.ok && s_saved.frame + 1 == f->frame) {
        BuildObj(f, 1);
        memcpy(s_oam, s_saved.oam, sizeof s_oam);
        memcpy(s_ohigh, s_saved.high, sizeof s_ohigh);
        GroupSprites(&s_saved);
        BuildObj(&s_saved, 2);
    } else {
        GroupSprites(f);
        {   /* FF2 airship: each group's screen line (mean sprite centre), for the air camera shift */
            int sum[MAX_GROUPS] = {0}, sumx[MAX_GROUPS] = {0}, cnt[MAX_GROUPS] = {0};
            for (int slot = 0; slot < 128; slot++) {
                if (!s_cur.vis[slot]) continue;
                const int g = s_slot_group[slot], y = s_cur.y[slot];
                if (y >= NL) continue;
                sum[g] += y + 8; sumx[g] += s_cur.x[slot] + 8; cnt[g]++;
            }
            for (int g = 0; g < s_ngrp; g++) {
                if (s_grp_air[g]) continue;          /* set by GroupSprites */
                int y = cnt[g] ? sum[g] / cnt[g] : NL / 2;
                s_grp_y[g] = y < 0 ? 0 : y >= NL ? NL - 1 : y;
                s_grp_x[g] = cnt[g] ? sumx[g] / cnt[g] : 128;
            }
        }
        BuildObj(f, 3);
        WadeBake(f);   /* FF2: wading sprites under the town water */
    }
    s_saved_ok = 0;
    if (s_sdelay) {
        memcpy(&s_saved, f, sizeof s_saved);
        s_saved.pic = NULL;
        s_saved_ok = 1;
    }
    const uint16_t back = (uint16_t)((f->cgram[0] & 0x7fff) | 0x8000);
    for (int y = 0; y < NL; y++)
        for (int x = 0; x < 256; x++) { s_backdrop[y][x][0] = back; s_backdrop[y][x][1] = 0; }
    for (int y = 0; y < NL; y++) {
        const uint32_t v = (INIDISP(y) & 0x80) ? 0xff000000u : 0;
        for (int x = 0; x < 256; x++) s_overlay[y][x] = v;
        if (!v && (CGWSEL(y) & 0xc0)) ClipOverlay(f, y);
        /* (a wide picture shows what the game hides at its edges: its row is made before that is drawn over) */
        if (s_wide > 0 && (s_wmap || s_wbat || s_town)) WideRow(f, y, back);
        if (!v && (TMW(y) & TM(y) & 0x17)) EdgeOverlay(f, y);
        if (s_wide > 0 && !s_wmap && !s_wbat && !s_town) WideRow(f, y, back);
    }
    ++s_built;
    const double t1 = Now();
    int fx = 0, fy = 0;
    const long bad = SelfCheck(f, &fx, &fy);
    const double t2 = Now();
    s_t_build += t1 - t0; s_t_check += t2 - t1;
    if (t2 - t0 > s_t_max) s_t_max = t2 - t0;
    if (bad) {
        if (++s_wrong <= 20)
            fprintf(stderr, "[ff2_layers] field %u: self-check WRONG, %ld pixels (first at %d,%d) -> plain picture\n",
                    f->frame, bad, fx, fy);
        s_plain_why = "self-check wrong";
        CameraJump(f, s_plain_why);
        s_prev.ok = 0;
        GlideLog(f->frame, "WRONG", 1000.0 * (t2 - t0));
        return;
    }
    ++s_exact;
    if (s_wbat) BatFill(f);
    CalmQuake(f);
    if (s_wmap) { s_w_map_mosaic += (MOSAIC(FirstVisible(f)) & 1) && (MOSAIC(FirstVisible(f)) >> 4); ++s_w_maps; KeepSides(f, 1); }
    else if (s_wbat) { ++s_w_battles; KeepSides(f, 2); Boxes(f); }
    else if (s_town) { ++s_w_towns; KeepSides(f, 3); }
    else if (s_wide > 0) { SidesLost(f, "a screen that is not wide yet"); s_side_ok = 0; }
    if (s_wide > 0) {
        s_stretch = s_menu && s_stretch_on && (s_stretch || s_was_black);
        s_was_black = !bright;
        if (s_stretch) ++s_w_menus; else if (!s_wmap && !s_wbat && !s_town) ++s_w_narrow;
    }
    GlideLog(f->frame, "ok", 1000.0 * (t2 - t0));
    ++s_version;
    s_valid = 1;
    s_cur.ok = 1;
    s_prev = s_cur;
    s_air_last = s_air;   /* FF2 airship: this field is the next one's "previous" */
    if (s_glide) {
        int moving = s_ngrp > 1;
        for (int bg = 0; bg < NBG; bg++) moving |= s_bg_dx[bg] || s_bg_dy[bg];
        if (s_menu) {
            int slide = 0;
            for (int bg = 0; bg < NBG; bg++) slide |= s_bg_dx[bg] || s_bg_dy[bg] || s_box[bg].on;
            ++s_menu_fields; s_menu_moving += (unsigned)slide;
        }
        if (moving) { ++s_glide_fields; s_group_sum += (unsigned long long)s_ngrp; }
    }
}

/* ---- publishing (helper) and presenting (main) ------------------------------------- */
typedef struct {
    int valid;
    Bank *bank;
    unsigned long long version, lut_version;
    unsigned bg_used;
    int any_blank, cam_on, glide;
    int menu;                        /* a menu (mode 0): no still softening */
    int boxes;                       /* widescreen: a battle whose boxes are stretched */
    int town;                        /* widescreen: a town (BG1 + BG2 fill the picture) */
    int wbat, stretch;               /* widescreen: a battle (BG2 fills the picture) / a menu, stretched */
    int wmap, plain, held;           /* widescreen: fills the wide picture / a plain picture / with the last sides */
    int bg_dx[NBG], bg_dy[NBG], bg_cam[NBG];
    int par;                         /* BG2 at par_k x the shown camera */
    float par_k[2], par_frac[2];
    float bg_rp[NBG][2], bg_rc[NBG][2];
    float lag_prev[2], lag_cur[2];
    float cam_speed;                 /* shown camera move this field (px, larger axis) */
    int ngrp, grp_dx[MAX_GROUPS], grp_dy[MAX_GROUPS], grp_hud[MAX_GROUPS], grp_y[MAX_GROUPS], grp_x[MAX_GROUPS], grp_air[MAX_GROUPS], grp_size[MAX_GROUPS];
    float grp_lp[MAX_GROUPS][2], grp_lc[MAX_GROUPS][2];
    MenuBox box[NBG];                /* a menu box changing its size (box.on) */
    AirParams air;                   /* FF2 airship (air.on): drawn per picture by AirPicture */
} Pub;
static Pub s_pub[2];
static int s_front = -1;            /* bank shown now (-1: plain pictures) */
static int s_job_bank;              /* bank of the pending job */
static volatile int s_job_pending;  /* main: a field was handed to the helper, not adopted yet */
static const Ff2Field *s_job_field;
static pthread_t s_helper;
static sem_t s_sem_job, s_sem_done;

static void Publish(int b, const Ff2Field *f)
{
    Pub *P = &s_pub[b];
    P->valid = s_valid;
    P->plain = P->held = 0;
    P->wmap = s_wmap; P->wbat = s_wbat; P->town = s_town;
    if (!s_valid && s_wide > 0 && s_on && f && f->pic) {
        P->held = PlainWide(f, s_plain_why);
        if (P->held && s_side_kind == 2) Boxes(f);
        P->boxes = s_boxes;
        P->stretch = s_stretch; P->wbat = P->town = 0;
        P->valid = P->plain = 1;
        P->bank = &s_bank[b];
        P->version = ++s_version;
        P->lut_version = s_bank[b].lut_version;
        P->glide = P->cam_on = P->ngrp = P->par = P->menu = P->wmap = 0;
        P->bg_used = 0; P->cam_speed = 0; P->air.on = 0;
        return;
    }
    if (!s_valid) return;
    P->bank = &s_bank[b];
    P->version = s_version;
    P->lut_version = s_bank[b].lut_version;
    P->bg_used = s_bg_used; P->any_blank = s_any_blank; P->glide = s_glide > 0;
    P->cam_on = s_cam_valid && s_steady > 0;
    P->par = s_par_ok;
    for (int a = 0; a < 2; a++) { P->par_k[a] = s_par[a]; P->par_frac[a] = s_par_frac[a]; }
    P->menu = s_menu;
    P->stretch = s_wide > 0 && s_stretch;
    P->boxes = s_boxes;
    for (int k = 0; k < NBG; k++) if (s_box[k].on) P->box[k] = s_box[k]; else P->box[k].on = 0;
    for (int k = 0; k < NBG; k++) {
        P->bg_dx[k] = s_bg_dx[k]; P->bg_dy[k] = s_bg_dy[k]; P->bg_cam[k] = s_bg_cam[k];
        for (int a = 0; a < 2; a++) { P->bg_rp[k][a] = s_bg_rp[k][a]; P->bg_rc[k][a] = s_bg_rc[k][a]; }
    }
    for (int a = 0; a < 2; a++) { P->lag_prev[a] = s_cam_lag_prev[a]; P->lag_cur[a] = s_cam_lag_cur[a]; }
    P->cam_speed = 0;
    for (int a = 0; a < 2; a++) {
        const float m = fabsf((float)s_cam_dc[a] + s_cam_lag_cur[a] - s_cam_lag_prev[a]);
        if (m > P->cam_speed) P->cam_speed = m;
    }
    P->air = s_air;
    if (s_air.on) {
        /* still softening: the airship's SHOWN speed as a share of full speed (8 map px), so the
         * softening fades over the same ease as the view (not at the first moving field) */
        const float sp = (float)fmax(s_air.speed / 8.0, fabs(s_air.hv));   /* (+ taking off, landing) */
        P->cam_speed = sp;
    }
    /* FF2_AIR_LOG=<file>: one line per airship field (debugging the air camera and map sprites) */
    if (s_air.on) {
        static FILE *alog;
        static int achecked;
        if (!achecked) {
            achecked = 1;
            const char *pth = getenv("FF2_AIR_LOG");
            if (pth && *pth) alog = fopen(pth, "w");
        }
        if (alog) {
            fprintf(alog, "F %u prev %d c %d,%d mv %d,%d lag %.2f,%.2f plag %.2f,%.2f sp %.2f h %.2f v %.3f ngrp %d |",
                    s_fieldno, s_air.prev_ok, s_air.x0, s_air.y0, s_air.dh, s_air.dv, s_air.lag[0], s_air.lag[1],
                    s_air.plag[0], s_air.plag[1], s_air.speed, s_he, s_hv, s_ngrp);
            for (int g = 0; g < s_ngrp; g++)
                fprintf(alog, " g%d d%d,%d hud%d at%d,%d lp%.1f,%.1f lc%.1f,%.1f;", g, s_grp_dx[g], s_grp_dy[g],
                        s_grp_hud[g], s_grp_x[g], s_grp_y[g], s_grp_lp[g][0], s_grp_lp[g][1], s_grp_lc[g][0], s_grp_lc[g][1]);
            fprintf(alog, " | slots");
            for (int slot = 0; slot < 128; slot++)
                if (s_cur.vis[slot] && s_cur.y[slot] < NL)
                    fprintf(alog, " %d:%d,%d g%d", slot, s_cur.x[slot], s_cur.y[slot], s_slot_group[slot]);
            fprintf(alog, "\n");
            fflush(alog);
        }
    }
    P->ngrp = s_ngrp;
    for (int g = 0; g < s_ngrp; g++) {
        P->grp_dx[g] = s_grp_dx[g]; P->grp_dy[g] = s_grp_dy[g]; P->grp_hud[g] = s_grp_hud[g];
        P->grp_y[g] = s_grp_y[g]; P->grp_x[g] = s_grp_x[g]; P->grp_air[g] = s_grp_air[g];
        P->grp_size[g] = s_grp_size[g];
        for (int a = 0; a < 2; a++) { P->grp_lp[g][a] = s_grp_lp[g][a]; P->grp_lc[g][a] = s_grp_lc[g][a]; }
    }
}

static void BuildInto(int b, const Ff2Field *f)
{
    Bank *B = &s_bank[b];
    s_build = B;
    s_prevbank = &s_bank[b ^ 1];
    s_bg = B->bg; s_obj = B->obj; s_grp = B->grp; s_backdrop = B->backdrop;
    s_overlay = B->overlay; s_lut = B->lut;
    if (!B->lut_version) B->lut_bright = -1;
    BuildField(f);
    Publish(b, f);
}

static void *HelperMain(void *arg)
{
    (void)arg;
    for (;;) {
        sem_wait(&s_sem_job);
        BuildInto(s_job_bank, s_job_field);
        sem_post(&s_sem_done);
    }
    return NULL;
}

static int HelperStart(void)
{
    if (s_helper_ok >= 0) return s_helper_ok;
    const char *e = getenv("FF2_LAYERS_THREAD");
    s_helper_ok = 0;
    if (!(e && e[0] == '0') && sem_init(&s_sem_job, 0, 0) == 0 && sem_init(&s_sem_done, 0, 0) == 0 &&
        pthread_create(&s_helper, NULL, HelperMain, NULL) == 0) {
        pthread_detach(s_helper);
        s_helper_ok = 1;
    }
    fprintf(stderr, "[ff2_layers] builder %s\n", s_helper_ok ? "on a helper thread (FF2_LAYERS_THREAD=0 = main thread)"
                                                             : "on the main thread");
    return s_helper_ok;
}

/* Main thread: take the pending job's bank as the shown one. */
static void Adopt(int late)
{
    if (!s_job_pending) return;
    const double t0 = Now();
    sem_wait(&s_sem_done);
    const double w = Now() - t0;
    ++s_waits;
    (void)late;
    if (w > 0.0005) ++s_waited_late;
    if (w > s_wait_max) s_wait_max = w;
    s_job_pending = 0;
    s_front = s_pub[s_job_bank].valid ? s_job_bank : -1;
}

void Ff2Layers_WaitIdle(void)
{
    if (s_helper_ok > 0) Adopt(0);
}

/* CALM BATTLE START (Dec 15, user: "it makes the battle noise but then it just zooms in the camera before the
 * battle starts ... like a stutter zoom in"). Before every battle the game zooms the world map in and out (40
 * fields: mode 7, TM $01, zoom 256 -> 128 -> 176 -> 128 -> 176 -> 128 -> 8) and breaks towns and dungeons
 * into growing blocks (42 fields: TM $03, mosaic); then forced blank until the battle fades in. All of it
 * starts on the field where $0685 is set (motion1-2). Here the last map picture is held instead, still for 16
 * fields, then fading to black over 24; the game, its sound and its timing go on underneath.
 * Comfort row "Battle start"; FF2_CALM_START=0 = the game's own effect. */
static int HoldField(const Ff2Field *f)
{
    static int last = 1;                        /* (a save state may load inside an effect) */
    const int flag = g_ram[0x0685] != 0, rise = flag && !last;
    last = flag;
    if (s_calm_start < 0) {
        const char *e = getenv("FF2_CALM_START");
        s_calm_start = !(e && e[0] == '0');
    }
    const int tm = f && f->visible_lines ? f->lines[NL / 2][56] : 0;
    const int effect = f && f->visible_lines && flag && (tm == 0x01 || tm == 0x03);
    if (!effect || s_front < 0 || (!s_hold && s_pub[s_front].plain) || (!s_hold && (!rise || !s_calm_start)) || s_hold >= 90) {
        if (s_hold) s_front = -1;               /* never show the bright map again for one picture */
        s_hold = 0;
        return 0;
    }
    if (!s_hold) ++s_holds;
    ++s_hold;
    s_prev.ok = 0;                              /* the next built field starts afresh */
    return 1;
}
/* CALM MAP FLASHES (Dec 15, user: Rosa's Exit spell). flash1.csv: Exit darkens the map, then swaps the map's
 * colours for white in 2 of every 3 fields, 16 times (mean brightness 24, 97, 97, 24, ...: 20 flashes a second).
 * On a map (not in battle) a picture whose mean brightness differs by 20 or more (of 255) from the last shown
 * one, with no forced blank in between, is not shown: the last picture stays, for 6 fields at most (a lasting
 * change is then accepted once). Doors, menus and battles go through forced blank or fades (a few units per
 * field). FF2_CALM_FLASH=0 = the game's own flashes.
 * Dec 15, v2 (user's video: in the moon ship walking up and down stutters): v1 measured every 4th line and
 * column; on the ship's 4 px stripes that "brightness" swung with the scroll, and the map was shown only every
 * 4th field. Now every pixel counts, and it is only a flash when the COLOURS changed as well: 32 or more of
 * the map's 128 colours, the screen brightness, or the colour math - scrolling never does that. */
static int FlashHold(const Ff2Field *f)
{
    static double shown = -1;                   /* brightness of the last shown map picture, -1 = none */
    static uint16_t cg[128];                    /* and its colours and registers */
    static uint32_t regs;
    if (s_calm_flash < 0) {
        const char *e = getenv("FF2_CALM_FLASH");
        s_calm_flash = !(e && e[0] == '0');
    }
    if (!s_calm_flash || !f || !f->pic || f->visible_lines < NL || g_ram[0x0685]) { shown = -1; s_fhold = 0; return 0; }
    long sum = 0;
    for (int y = 0; y < NL; y++) {
        const uint8_t *p = f->pic + (size_t)y * f->pitch;
        long row = 0;
        for (int x = 0; x < 256; x++) row += p[x * 4 + 2] * 77 + p[x * 4 + 1] * 150 + p[x * 4] * 29;
        sum += row;
    }
    const double luma = (double)sum / 256.0 / (NL * 256);
    const uint8_t *l = f->lines[NL / 2];
    const uint32_t now = (uint32_t)l[0] | (uint32_t)(l[60] & 0xbf) << 8 | (uint32_t)(l[44] | l[45] << 8) << 16;
    int changed = 0, far = 0;
    for (int i = 0; i < 128; i++) {
        const int a = f->cgram[i], b = cg[i];
        changed += a != b;
        far += abs((a & 31) - (b & 31)) + abs((a >> 5 & 31) - (b >> 5 & 31)) + abs((a >> 10 & 31) - (b >> 10 & 31));
    }
    /* v3 (the moon ship's crystal: the room's colours inverted in 2 of every 3 fields - the mean brightness
     * hardly changes): all the map's colours far from what they were (10 of 93 on average) is a flash too. */
    const int bright = fabs(luma - shown) >= 20.0 && (changed >= 32 || now != regs);
    const int colour = changed >= 64 && far >= 128 * 10;
    if (shown >= 0 && s_front >= 0 && !s_pub[s_front].plain && (bright || colour) && s_fhold < 6) {
        if (!s_fhold) ++s_flashes;
        ++s_fhold;
        s_prev.ok = 0;
        return 1;
    }
    shown = luma; s_fhold = 0;
    memcpy(cg, f->cgram, sizeof cg); regs = now;
    return 0;
}
/* A map field in the inverted colours of $0BDB (see s_recolour): a copy with the normal ones of $0CDB. */
static Ff2Field s_calm_field;
static int Recolour(const Ff2Field *f)
{
    if (s_calm_flash < 0) {
        const char *e = getenv("FF2_CALM_FLASH");
        s_calm_flash = !(e && e[0] == '0');
    }
    if (!s_calm_flash || !f || !f->pic || !f->visible_lines || g_ram[0x1700] != 3 || g_ram[0x0685]) return 0;
    int same = 0, differ = 0;
    uint16_t normal[128];
    for (int i = 0; i < 128; i++) {
        s_inv[i] = g16(&g_ram[0x0bdb + 2 * i]) & 0x7fff; normal[i] = g16(&g_ram[0x0cdb + 2 * i]) & 0x7fff;
        same += (f->cgram[i] & 0x7fff) == s_inv[i];
        differ += s_inv[i] != normal[i];
    }
    if (same < 126 || differ < 32) return 0;
    memcpy(&s_calm_field, f, sizeof s_calm_field);
    memcpy(s_calm_field.cgram, normal, sizeof normal);
    s_recolour = 1;
    ++s_recoloured;
    return 1;
}
static double HoldLight(void) { return s_hold <= 16 ? 1.0 : s_hold >= 40 ? 0.0 : (40 - s_hold) / 24.0; }

void Ff2Layers_AfterField(const Ff2Field *f)
{
    if (!s_on) return;
    if (s_helper_ok > 0) Adopt(0);
    {   /* (the builder is idle here: it reads these while building) */
        const unsigned m = g_ram[0x0fe4], sp = m >> 6;
        s_par_on = g_ram[0x1700] == 3 && !g_ram[0x06c9] && sp && (m & 6);
        const float k = sp == 1 ? 0.5f : sp == 2 ? 1.0f : 2.0f;
        s_par[0] = (m & 4) ? k : 0; s_par[1] = (m & 2) ? k : 0;
        s_world.kind = g_ram[0x1700]; s_world.ride = g_ram[0x1704]; s_world.px = g_ram[0x1706]; s_world.py = g_ram[0x1707];
        memcpy(s_world.ship, g_ram + 0x1718, sizeof s_world.ship); s_world.fx = g_ram[0x0685] != 0;
        if (s_wide > 0 && g_ram[0x1700] == 3) Ff2Wide_Capture(&s_map_now);
        else s_map_now.kind = 0;
        if (s_wide > 0) KeepPeople();
        s_land.ok = g_ram[0x1700] <= 1;
        if (s_land.ok) { memcpy(s_land.tiles, g_ram + 0x15C71, sizeof s_land.tiles); memcpy(s_land.chars, g_ram + 0x14800, sizeof s_land.chars); }
        s_whale = g_ram[0x1704] == 6;
        if (g_ram[0x1700] != 3) memcpy(s_full_raw, g_ram + 0x10000 + (s_whale ? 0x4200 : 0x2000), sizeof s_full_raw);
    }
    s_recolour = 0;
    if (Recolour(f)) { s_fhold = 0; f = &s_calm_field; }
    else if (FlashHold(f)) return;
    if (HoldField(f)) return;                   /* keep showing the last map picture */
    if (HelperStart()) {
        Adopt(0);                                    /* never two jobs at once */
        s_job_bank = s_front == 0 ? 1 : 0;
        s_job_field = f;
        s_job_pending = 1;
        sem_post(&s_sem_job);
    } else {
        const int b = s_front == 0 ? 1 : 0;
        BuildInto(b, f);
        s_front = s_pub[b].valid ? b : -1;
    }
}

/* Offset in output units (1/scale px). */
static long Round(double v) { return v >= 0 ? (long)(v + 0.5) : -(long)(-v + 0.5); }
static int OffF(double v) { return (int)Round(v * (double)s_scale); }

static void Submit(const Pub *P, double t)
{
    static SnesGpuLayer layers[24];
    static SnesGpuLayerFrame frame;
    Bank *B = P->bank;
    unsigned n = 0;
    const int wide = s_wide > 0, ext = wide ? EXT : 0;
    const int m = -MARGIN * s_scale, mx = (ext - MARGIN) * s_scale;      /* origin of rows / of screen x = -MARGIN */
    const double u = 1.0 - t;
    const double cx = P->cam_on ? P->lag_prev[0] * u + P->lag_cur[0] * t : 0;
    const double cy = P->cam_on ? P->lag_prev[1] * u + P->lag_cur[1] * t : 0;
    SnesGpuLayer bd = {B->backdrop, 256, NL, 256, 0, P->version, kSnesGpuLayerScene, 0, 0, 0, 0, 0, 0};
    if (wide) { bd.texels = B->wback; bd.width = bd.stride = WIDE; }
    if (!P->plain) layers[n++] = bd;
    int moved = 0;
    if (P->air.on) {
        /* FF2 airship: draw this picture's view at the in-between scroll / zoom */
        static Texel pic[NL][WIDE];
        const int aw = P->wmap ? WIDE : 256, ax = P->wmap ? -EXT : 0;
        static unsigned long long ver;
        const AirParams *A = &P->air;
        double sx = A->lag[0], sy = A->lag[1];       /* view shift in map px vs the field */
        if (A->prev_ok && abs(A->dh) <= 64 && abs(A->dv) <= 64) {
            sx = -A->dh * u + A->plag[0] * u + A->lag[0] * t;
            sy = -A->dv * u + A->plag[1] * u + A->lag[1] * t;
        }
        static int s_air_gpu = -1;
        if (s_air_gpu < 0) {
            const char *e = getenv("FF2_AIR_GPU");
            s_air_gpu = !(e && e[0] == '0') && snesrecomp_gpu_layers_mode7();
            fprintf(stderr, "[ff2_layers] airship view drawn %s (FF2_AIR_GPU=0 = native size, as before Dec 15)\n",
                    s_air_gpu ? "at output resolution on the graphics card" : "at native size on the CPU");
        }
        s_air_hd = s_air_gpu; s_air_t = t;
        if (s_air_hd) {
            static SnesGpuMode7View view;
            view.center_x = AirClip(A->h - A->x0) - ext; view.center_y = AirClip(A->v - A->y0);
            view.org_x = (float)((A->x0 & 1023) + sx); view.org_y = (float)((A->y0 & 1023) + sy);
            view.land_on = A->land; view.land_left = (A->x0 & 1016) - LAND_L; view.land_right = (A->x0 & 1016) + LAND_R;
            view.t = (float)t; view.lines = NL; view.depth = 3 << 12 | 0xfff;
            SnesGpuLayer L = {B->m7, 128, A->land ? 155 : 131, 128, 6u, P->version, kSnesGpuLayerMode7, 0, 0, 0, 0, 0, 0, &view};
            layers[n++] = L;        /* (not the whole picture: the overlay's black sides cover the rest) */
            ++s_air_gpu_pictures;
        } else {
        const int sxq = (int)floor(sx * 256.0 + 0.5), syq = (int)floor(sy * 256.0 + 0.5);
        s_land_cols = A->land ? B->m7 + 0x8300 : NULL;
        for (int y = 0; y < NL; y++) {
            int a = A->a[y];
            if (!a) { memset(pic[y], 0, sizeof pic[y]); continue; }
            if (A->prev_ok && A->pa[y] > 0 && t < 1.0) a = (int)floor(A->pa[y] * u + a * t + 0.5);
            AirRow(B->m7, B->m7 + 0x8000, y + 1, a, A->h, A->v, A->x0, A->y0, sxq, syq, ax, aw, pic[y]);
        }
        SnesGpuLayer L = {pic, aw, NL, WIDE, 1u, ++ver + (1ull << 62), kSnesGpuLayerScene, (ext + ax) * s_scale, 0, 0, 0, 0, 0};
        layers[n++] = L;
        }
        if (t < 1.0 && A->prev_ok) moved = 1;
    }
    for (int bg = 0; bg < NBG; bg++) {
        if (!(P->bg_used & (1u << bg))) continue;
        if (bg == 0 && P->air.on) continue;          /* drawn above */
        /* built at this field's scroll; at t the scroll is still (1 - t) of the move behind
         * (+ the steady-camera lag), so the content sits that much further the other way */
        double vx = (double)P->bg_dx[bg] * u, vy = (double)P->bg_dy[bg] * u;
        vx -= P->bg_rp[bg][0] * u + P->bg_rc[bg][0] * t;     /* own flow, spread (BG FLOW) */
        vy -= P->bg_rp[bg][1] * u + P->bg_rc[bg][1] * t;
        if (P->bg_cam[bg]) { vx -= cx; vy -= cy; }
        if (bg == 1 && P->par) {                     /* PARALLAX */
            vx = P->par_k[0] * (P->bg_dx[0] * u - cx) - P->par_frac[0];
            vy = P->par_k[1] * (P->bg_dy[0] * u - cy) - P->par_frac[1];
            if (vx > MARGIN) vx = MARGIN;            /* (2x: the texture has 16 px to spare) */
            if (vx < -MARGIN) vx = -MARGIN;
            if (vy > MARGIN) vy = MARGIN;
            if (vy < -MARGIN) vy = -MARGIN;
        }
        const int ox = OffF(vx), oy = OffF(vy);
        moved |= ox || oy;
        SnesGpuLayer L = {&B->bg[bg][0][EXT], 256 + 2 * MARGIN, LH, LW, 1u + (unsigned)bg, P->version, kSnesGpuLayerScene,
                          mx + ox, m + oy, 0, 0, 0, 0};
        if (P->wmap || ((P->wbat || P->town) && bg < 2)) { L.texels = B->bg[bg]; L.width = LW; L.x = m + ox; }
        else if (P->town) {      /* the text layer: only the columns the game shows of it (1..254; old window frames can lie beside them) */
            L.clip_x0 = (ext + 1) * s_scale; L.clip_x1 = (ext + 255) * s_scale; L.clip_y0 = 0; L.clip_y1 = NL * s_scale;
        }
        if (P->box[bg].on && u > 0) {                /* a menu box changing its size on the way */
            static Texel pic[NBG][LH][LW];
            static unsigned long long ver;
            BoxPicture(&P->box[bg], B->bg[bg], u, pic[bg]);
            L.texels = &pic[bg][0][EXT]; L.version = ++ver + (1ull << 60);
            moved = 1;
        }
        layers[n++] = L;
    }
    for (int g = 0; g < P->ngrp; g++) {
        double vx = -(double)P->grp_dx[g] * u, vy = -(double)P->grp_dy[g] * u;
        if (!P->grp_hud[g]) {
            vx += P->grp_lp[g][0] * u + P->grp_lc[g][0] * t - cx;
            vy += P->grp_lp[g][1] * u + P->grp_lc[g][1] * t - cy;
        }
        if (P->air.on && P->grp_air[g] == 2) { /* a parked ship: one piece */
            const AirParams *A = &P->air;
            double sx = A->lag[0], sy = A->lag[1];
            if (A->prev_ok && abs(A->dh) <= 64 && abs(A->dv) <= 64) {
                sx = -A->dh * u + A->plag[0] * u + A->lag[0] * t;
                sy = -A->dv * u + A->plag[1] * u + A->lag[1] * t;
            }
            AirProject(A, P->grp_x[g], P->grp_y[g], sx, sy, &vx, &vy);
        } else if (P->air.on && P->grp_air[g]) {      /* a map sprite (GroupSprites); the airship never */
            /* FF2 airship (Dec 14, user: "the hovercraft moves all around the screen"): things on the
             * map drawn as sprites move with the shown view: the air camera's lag in map px, x 256 /
             * zoom at the sprite's line. Group 0 (the airship and its shadow, fixed) stays. */
            /* Dec 14 (air1.log): placed by the exact projection of the shown view's shift vs this field
             * (the game's own position is this field's view); replaces the group's glide. */
            const AirParams *A = &P->air;
            double sx = A->lag[0], sy = A->lag[1];
            if (A->prev_ok && abs(A->dh) <= 64 && abs(A->dv) <= 64) {
                sx = -A->dh * u + A->plag[0] * u + A->lag[0] * t;
                sy = -A->dv * u + A->plag[1] * u + A->lag[1] * t;
            }
            double ox, oy;
            AirProject(A, P->grp_x[g], P->grp_y[g], sx, sy, &ox, &oy);
            /* Dec 15 (user: "when you fly away from the hovercraft it gets bigger"): the game draws it 8x8 at
             * every distance while the map shrinks toward the horizon. It stands for one 16x16 map
             * tile, so its size follows the zoom at the line where it is shown (512 = the game's size). */
            const double px = P->grp_x[g] + ox, py = P->grp_y[g] + oy;
            /* only a sprite on its own: tiles side by side are one bigger object (the airship is 4),
             * and sizing each about its own centre would pull them apart */
            int alone = P->grp_size[g] == 8;
            for (int k = 0; k < P->ngrp; k++) {
                const int ax = abs(P->grp_x[k] - P->grp_x[g]), ay = abs(P->grp_y[k] - P->grp_y[g]);
                if (k != g && P->grp_air[k] && ax <= 8 && ay <= 8 && !(ax & 7) && !(ay & 7)) alone = 0;
            }
            const double z = s_air_hd && alone ? 512.0 / AirZoom(A, py, 0) : 1.0;
            const double half = P->grp_size[g] * z / 2.0;
            SnesGpuLayer o = {B->grp[g], P->grp_size[g], P->grp_size[g], LW, 8u + (unsigned)g, P->version,
                              kSnesGpuLayerSprite, OffF(px - half + ext), OffF(py - half), 0, 0, 0, 0, NULL, (float)z};
            layers[n++] = o;
            moved = 1;
            continue;
        }
        const int ox = OffF(vx), oy = OffF(vy);
        moved |= ox || oy;
        SnesGpuLayer o = {&B->grp[g][0][EXT], 256 + 2 * MARGIN, LH, LW, 8u + (unsigned)g, P->version, kSnesGpuLayerSprite,
                          mx + ox, m + oy, 0, 0, 0, 0};
        if (P->wmap || P->town || P->wbat) { o.texels = B->grp[g]; o.width = LW; o.x = m + ox; }
        layers[n++] = o;
    }
    if (wide) {
        SnesGpuLayer ov = {B->wover, WIDE, NL, WIDE, 5, P->version, kSnesGpuLayerOverlay, 0, 0, 0, 0, 0, 0};
        layers[n++] = ov;
    } else if (P->any_blank) {
        SnesGpuLayer ov = {B->overlay, 256, NL, 256, 5, P->version, kSnesGpuLayerOverlay, 0, 0, 0, 0, 0, 0};
        layers[n++] = ov;
    }
    frame.native_w = 256 + 2 * ext; frame.native_h = NL; frame.scale = s_scale;
    frame.lut = B->lut; frame.lut_version = P->lut_version;
    if (s_hold && HoldLight() < 1.0) {           /* calm battle start: the held picture fades out */
        static uint32_t dim[32768];
        static unsigned long long dimver;
        static int dimfor;
        if (dimfor != s_hold || !dimver) {
            const unsigned k = (unsigned)(HoldLight() * 256.0 + 0.5);
            for (int c = 0; c < 32768; c++) {
                const uint32_t v = B->lut[c];
                dim[c] = 0xff000000u | (((v & 0xff00ffu) * k >> 8) & 0xff00ffu) | (((v & 0xff00u) * k >> 8) & 0xff00u);
            }
            dimfor = s_hold; ++dimver;
        }
        frame.lut = dim; frame.lut_version = dimver + (1ull << 61);
    }
    frame.count = n; frame.layers = layers;
    /* STILL SOFTENING (Dec 10 experiment, EasyOnTheEyes_suggestions #3): while scrolling, the
     * LED's hold blur softens the picture a little; when it stops, every pixel edge is razor
     * sharp again - a change the eyes notice at each start and stop. Soften the composed
     * picture by FF2_STILL_SOFT percent (3x3 tent at output resolution, FF2_STILL_SOFT_RADIUS
     * 1 or 2 output px) when the shown camera is still, fading out as it speeds up to 1 px per
     * field (the soft camera ramps over 16 fields, so this ramps with it). Default off. */
    static float s_still = -1;
    static int s_still_r = 1;
    if (s_still < 0 || s_still_reload) {
        s_still_reload = 0;
        const char *e = getenv("FF2_STILL_SOFT"), *r = getenv("FF2_STILL_SOFT_RADIUS");
        s_still = e ? (float)atof(e) / 100.0f : 0.0f;
        if (s_still < 0) s_still = 0;
        if (s_still > 1) s_still = 1;
        s_still_r = r ? atoi(r) : 1;
        if (s_still_r < 1) s_still_r = 1;
        if (s_still_r > 4) s_still_r = 4;
        fprintf(stderr, "[ff2_layers] still softening %d%% (radius %d px; FF2_STILL_SOFT=0..100, "
                        "FF2_STILL_SOFT_RADIUS=1..4)\n", (int)(s_still * 100.0f + 0.5f), s_still_r);
    }
    {
        /* FF2 airship: BG1 is not rigid there, so cam_on is 0, but cam_speed is the air camera's
         * speed (Publish). Dec 15: it was ignored = full softening at every speed. */
        float sp = P->cam_on || P->air.on ? P->cam_speed : 0.0f;
        if (sp > 1) sp = 1;
        if (s_hold) sp *= s_hold < 8 ? 1.0f - (float)s_hold / 8.0f : 0.0f;   /* held: coming to rest */
        frame.soften = Ff2Screen_TvMode() || P->menu ? 0.0f : s_still * (1.0f - sp);   /* LED only */
        if (P->plain && !P->held) frame.soften = 0.0f;                        /* the title, fades: as before */
        frame.soften_radius = s_still_r;
    }
    frame.view_x = EXT; frame.view_y = 0; frame.view_w = P->stretch || P->boxes ? 256 : 0; frame.view_h = NL;
    frame.split_y = P->boxes ? BOXES_Y : 0;
    snesrecomp_gpu_layers_submit(&frame);
    ++s_pictures;
    if (moved) ++s_glide_pictures;
}

/* No layers for this picture (the very first ones; one picture after the calm battle start): the game's own picture,
 * but in the same wide frame, so that its place and size never change. */
static void SubmitBare(const uint8_t *field)
{
    static uint32_t pic[NL][WIDE], lut[32768];
    static unsigned long long ver;
    static SnesGpuLayer ov;
    static SnesGpuLayerFrame frame;
    for (int y = 0; y < NL; y++)
        for (int k = 0; k < WIDE; k++) {
            const uint8_t *p = field && k >= EXT && k < EXT + 256 ? field + ((size_t)y * 256 + (size_t)(k - EXT)) * 4 : NULL;
            pic[y][k] = 0xff000000u | (p ? (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | p[0] : 0u);
        }
    SnesGpuLayer o = {pic, WIDE, NL, WIDE, 5, ++ver + (1ull << 59), kSnesGpuLayerOverlay, 0, 0, 0, 0, 0, 0};
    ov = o;
    memset(&frame, 0, sizeof frame);
    frame.native_w = WIDE; frame.native_h = NL; frame.scale = s_scale;
    frame.lut = lut; frame.lut_version = 1ull << 60;
    frame.count = 1; frame.layers = &ov;
    snesrecomp_gpu_layers_submit(&frame);
    ++s_w_bare;
}

/* Which bank and t for a picture at alpha (0 = the field's deadline). With the helper, t runs
 * 0, 0.25, 0.5, 0.75 (240): t = 0 is the previous bank at t = 1 (no wait); later pictures
 * adopt the new bank. Without it: t = 0.25 .. 1 of the field just built (as before). */
static const Pub *Pick(double alpha, double *t)
{
    const double step = Ff2Screen_FieldsPerPicture();
    if (s_hold || s_fhold) { *t = 1.0; return s_front >= 0 ? &s_pub[s_front] : NULL; }
    if (step >= 1.0 - 1e-9) {
        /* TV mode / 60: one picture per field = this field at t = 1 (its own self-checked
         * position + the spread residuals). Wait for the helper rather than show the previous
         * field (one field of extra latency). */
        if (s_helper_ok > 0) Adopt(1);
        *t = 1.0;
        return s_front >= 0 ? &s_pub[s_front] : NULL;
    }
    if (s_helper_ok > 0) {
        double a = alpha;
        if (step > 0) a = (double)Round(a / step) * step;
        if (step > 0 && a > 1.0 - step) a = 1.0 - step;
        if (a < 0) a = 0;
        if (s_job_pending && a < 1e-9) {               /* first picture: previous bank, t = 1 */
            *t = 1.0;
            return s_front >= 0 ? &s_pub[s_front] : NULL;
        }
        Adopt(1);
        *t = a;
        if (s_front >= 0 && !s_pub[s_front].glide) *t = 1.0;
        return s_front >= 0 ? &s_pub[s_front] : NULL;
    }
    double tt = 1.0;
    if (s_glide > 0) {
        tt = alpha + step;
        if (step > 0) tt = (double)Round(tt / step) * step;
        if (tt > 1.0) tt = 1.0;
        if (tt < step) tt = step;
    }
    *t = tt;
    return s_front >= 0 ? &s_pub[s_front] : NULL;
}

static int Ready(int width, int height)
{
    if (!s_on || s_mode_nosubmit || width != 256 || height != NL) return 0;
    if (s_wide < 0) s_wide = Ff2Screen_Wide();
    s_scale = snesrecomp_gpu_layers_scale(s_wide > 0 ? WIDE : 256, NL);
    return s_scale >= 2;
}

int Ff2Layers_DrawFrame(uint8_t *dst, size_t pitch, const uint8_t *field, int width, int height,
                         double alpha)
{
    (void)dst; (void)pitch; (void)field;
    if (alpha >= 0) Ff2LateLog_Picture();
    /* alpha < 0: a compose-only base picture (second core), not inside BeginDraw/EndDraw. */
    if (alpha >= 0 && Ready(width, height)) {
        double t;
        const Pub *P = Pick(alpha, &t);
        if (P) Submit(P, t);
        else if (s_wide > 0) SubmitBare(field);
    }
    return 0;    /* the host copies the field's pixels as usual (and keeps them as the frozen frame) */
}

int Ff2Layers_DrawInbetween(uint8_t *dst, size_t pitch, const uint8_t *field, int width, int height,
                             double alpha)
{
    Ff2LateLog_Picture();
    if (!Ready(width, height)) return 0;
    double t;
    const Pub *P = Pick(alpha, &t);
    if (!P && s_wide <= 0) return 0;
    for (int y = 0; y < height; y++)       /* the pixels under the layers: the field itself */
        memcpy(dst + (size_t)y * pitch, field + (size_t)y * (size_t)width * 4, (size_t)width * 4);
    if (P) Submit(P, t);
    else SubmitBare(field);
    return 1;
}
