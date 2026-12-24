/*
 * Final Fantasy II -- Comfort menu (Dec 14 2026, from FFMQ's ffmq_comfort.c).
 *
 * Ctrl+M (config.ini [KeyMap] GameMenu) or Select+L on the pad opens a panel over the frozen
 * game (engine fork: SnesDesktopHostGame.game_menu, same modal pump as the save-state
 * browser). Each row is one FF2_* switch of the earlier experiments:
 *   - saved in config.ini, section [Comfort] (one key edited in place, rest of the file kept);
 *   - at start (after_config) a saved or default value becomes the environment variable, so
 *     every module keeps reading its FF2_* switch; a variable set on the command line wins
 *     for that run (testing), the menu shows it and changing the row overrides it;
 *   - "live" rows apply at once (camera, softening, shake, smoothing, flashes), the others
 *     at the next start (screen, widescreen, pictures per second, whole pixels).
 */
#include "ff2_comfort.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#include "host_main.h"
#include "desktop/sdl_compat.h"
#include "snes_overlay_draw.h"
#include "ff2_layers.h"
#include "ff2_encounters.h"
#include "ff2_screen.h"

enum { PW = 512, PH = 448 };

typedef struct {
    const char *label, *key, *env, *help;
    int n;
    const char *names[4], *vals[4];
    int def, live;
} Row;

static const Row kRows[] = {
    {"Screen", "Screen", "FF2_SCREEN", "Monitor, or a 60 Hz plasma or CRT TV (TV fill = bigger)",
     3, {"Monitor", "TV 60 Hz", "TV fill"}, {"monitor", "tv", "tvfill"}, 0, 0},
    {"Widescreen", "Widescreen", "FF2_WIDE", "16:9: see more of the maps and battles, menus fill it",
     2, {"16:9", "Off"}, {"1", "0"}, 0, 0},
    {"Pictures/sec", "PicturesPerSecond", "FF2_PPS", "Pictures a second on the monitor (240 for the XG270)",
     3, {"60", "120", "240"}, {"60", "120", "240"}, 2, 0},
    {"Whole pixels", "WholePixels", "FF2_WHOLE_PIXELS", "Every game pixel the same size (borders), no shimmer",
     2, {"Off", "On"}, {"0", "1"}, 1, 0},
    {"Camera", "Camera", "FF2_CAMERA_EASE", "How the camera starts and stops: Soft eases over 1/4 s",
     3, {"Instant", "Gentle", "Soft"}, {"0", "1", "2"}, 2, 1},
    {"Still soften", "StillSoftening", "FF2_STILL_SOFT", "Picture slightly soft when still, sharp while moving",
     4, {"Off", "Light", "Medium", "Strong"}, {"0", "30", "40", "50"}, 2, 1},
    {"Screen shake", "BattleShake", "FF2_CALM_SHAKE", "Battle background shakes: Calm keeps the screen still",
     2, {"Calm", "Shown"}, {"1", "0"}, 0, 1},
    {"Battle start", "BattleStart", "FF2_CALM_START", "Calm fades the map out; Original zooms and breaks it up",
     2, {"Calm", "Original"}, {"1", "0"}, 0, 1},
    {"Map flashes", "MapFlashes", "FF2_CALM_FLASH", "Exit spell and event flashes on maps: Calm leaves them out",
     2, {"Calm", "Original"}, {"1", "0"}, 0, 1},
    {"Smooth movers", "SmoothMovers", "FF2_RHYTHM_GLIDE", "People's steps and the town water glide smoothly",
     2, {"On", "Off"}, {"1", "0"}, 0, 1},
    {"Random battles", "RandomBattles", "FF2_ENCOUNTERS", "Fewer = half as many, Rare = about a quarter; not bosses",
     3, {"Normal", "Fewer", "Rare"}, {"100", "50", "25"}, 0, 1},
    {"Battle speed", "BattleSpeed", "FF2_BATTLE_SPEED", "Battles run faster, with their menus and sound",
     3, {"Normal", "2x", "3x"}, {"1", "2", "3"}, 0, 1},
    {"Dash", "Dash", "FF2_DASH", "Hold the button to walk twice as fast (X = SNES B)",
     4, {"Hold X", "Hold L1", "Hold R1", "Off"}, {"b", "l", "r", "0"}, 0, 1},
};
enum { NROWS = (int)(sizeof kRows / sizeof kRows[0]) };

static int s_val[NROWS], s_start_val[NROWS], s_from_env[NROWS];
static int s_open, s_sel, s_save_failed;
static uint32_t s_panel[PW * PH];
static uint32_t s_prev_pad, s_repeat_at;
static int s_primed;

static int IndexOf(const Row *r, const char *v)
{
    if (!v || !*v) return -1;
    for (int i = 0; i < r->n; i++)
        if (!strcmp(v, r->vals[i])) return i;
    return -1;
}

/* ---- config.ini [Comfort] -------------------------------------------------------------- */
static char *ReadFile(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *b = n >= 0 ? malloc((size_t)n + 1) : NULL;
    if (b && fread(b, 1, (size_t)n, f) != (size_t)n) { free(b); b = NULL; }
    fclose(f);
    if (b) { b[n] = 0; *len = (size_t)n; }
    return b;
}

/* value of key in [Comfort], or NULL; out gets the trimmed value */
static int IniGet(const char *text, const char *key, char *out, size_t cap)
{
    int in = 0;
    const char *p = text;
    while (p && *p) {
        const char *e = strchr(p, '\n');
        size_t n = e ? (size_t)(e - p) : strlen(p);
        char line[256];
        if (n >= sizeof line) n = sizeof line - 1;
        memcpy(line, p, n); line[n] = 0;
        char *s = line;
        while (isspace((unsigned char)*s)) s++;
        size_t l = strlen(s);
        while (l && isspace((unsigned char)s[l - 1])) s[--l] = 0;
        if (*s == '[') in = !strcmp(s, "[Comfort]");
        else if (in && *s != '#' && *s != ';') {
            char *eq = strchr(s, '=');
            if (eq) {
                char *k = s, *v = eq + 1;
                *eq = 0;
                size_t kl = strlen(k);
                while (kl && isspace((unsigned char)k[kl - 1])) k[--kl] = 0;
                while (isspace((unsigned char)*v)) v++;
                if (!strcmp(k, key)) { snprintf(out, cap, "%s", v); return 1; }
            }
        }
        p = e ? e + 1 : NULL;
    }
    return 0;
}

static int IniSet(const char *path, const char *key, const char *value)
{
    size_t len = 0;
    char *text = ReadFile(path, &len);
    if (!text) { text = calloc(1, 1); len = 0; }
    if (!text) return 0;
    char *out = malloc(len + 256 + strlen(key) + strlen(value));
    if (!out) { free(text); return 0; }
    size_t o = 0;
    int in = 0, done = 0, have_section = 0;
    const char *p = text;
    while (*p) {
        const char *e = strchr(p, '\n');
        size_t n = e ? (size_t)(e - p) + 1 : strlen(p);
        const char *s = p;
        while (s < p + n && (*s == ' ' || *s == '\t')) s++;
        if (*s == '[') {
            if (in && !done) {          /* end of [Comfort] without the key: add it here */
                o += (size_t)sprintf(out + o, "%s = %s\n", key, value);
                done = 1;
            }
            in = !strncmp(s, "[Comfort]", 9);
            if (in) have_section = 1;
        } else if (in && !done) {
            size_t kl = strlen(key);
            if (!strncmp(s, key, kl)) {
                const char *t = s + kl;
                while (*t == ' ' || *t == '\t') t++;
                if (*t == '=') {
                    o += (size_t)sprintf(out + o, "%s = %s\n", key, value);
                    done = 1;
                    p += n;
                    continue;
                }
            }
        }
        memcpy(out + o, p, n); o += n;
        p += n;
    }
    if (!done) {
        if (o && out[o - 1] != '\n') out[o++] = '\n';
        if (!have_section) o += (size_t)sprintf(out + o, "\n[Comfort]\n");
        o += (size_t)sprintf(out + o, "%s = %s\n", key, value);
    }
    char tmp[1200];
    snprintf(tmp, sizeof tmp, "%s.comfort.tmp", path);
    FILE *f = fopen(tmp, "wb");
    int ok = f && fwrite(out, 1, o, f) == o;
    if (f && fclose(f) != 0) ok = 0;
    if (ok) ok = rename(tmp, path) == 0;
    else remove(tmp);
    free(out); free(text);
    return ok;
}

/* ---- start ------------------------------------------------------------------------------ */
void Ff2Comfort_AfterConfig(void)
{
    const char *path = snesrecomp_desktop_config_path();
    size_t len = 0;
    char *text = ReadFile(path, &len);
    for (int i = 0; i < NROWS; i++) {
        const Row *r = &kRows[i];
        int v = IndexOf(r, getenv(r->env));
        s_from_env[i] = v >= 0;
        if (v < 0 && text) {
            char buf[64];
            if (IniGet(text, r->key, buf, sizeof buf)) {
                v = IndexOf(r, buf);
                if (v < 0)
                    for (int k = 0; k < r->n; k++)
                        if (!strcmp(buf, r->names[k])) v = k;
            }
        }
        if (v < 0) v = r->def;
        s_val[i] = s_start_val[i] = v;
        if (!s_from_env[i]) setenv(r->env, r->vals[v], 1);
    }
    free(text);
    fprintf(stderr, "[comfort] menu: Ctrl+M or Select+L. Settings:");
    for (int i = 0; i < NROWS; i++)
        fprintf(stderr, " %s=%s%s", kRows[i].key, kRows[i].names[s_val[i]], s_from_env[i] ? "(env)" : "");
    fprintf(stderr, "\n");
}

/* ---- panel ------------------------------------------------------------------------------ */
/* Dec 13: rows that do nothing in TV mode (plasma) are drawn dimmed there. Dec 15 (user, on the plasma: choosing
 * TV 60 Hz did not grey anything out): by the Screen row as it is set NOW, not by the mode the game was started
 * in; their value reads "monitor only" and the cursor steps over them. */
static int RowOf(const char *key)
{
    for (int i = 0; i < NROWS; i++)
        if (!strcmp(kRows[i].key, key)) return i;
    return 0;
}

/* Why a row does nothing with the rows as they are set now (NULL = it works). Dec 24: Widescreen needs 120 or 240 pictures (the
 * layers); the 16:9 picture is 5.6 x 4.8 screen pixels per game pixel, so "Whole pixels" cannot apply to it. */
static const char *Unused(int i)
{
    const char *k = kRows[i].key;
    const int whole = !strcmp(k, "WholePixels"), wide = !strcmp(k, "Widescreen");
    if (s_val[0])                               /* row 0 = Screen: a TV */
        return whole || wide || !strcmp(k, "PicturesPerSecond") || !strcmp(k, "StillSoftening") ? "monitor only" : NULL;
    const int fast = s_val[RowOf("PicturesPerSecond")] != 0;
    if (wide && !fast) return "not at 60";
    if (whole && fast && s_val[RowOf("Widescreen")] == 0) return "not in 16:9";
    return NULL;
}

static void Draw(void)
{
    uint32_t *d = s_panel;
    for (int i = 0; i < PW * PH; i++) d[i] = 0xE0101828u;
    snes_ovl_stroke_rect(d, PW, PH, 2, 2, PW - 4, PH - 4, 0xFF6080C0u);
    snes_ovl_draw_text(d, PW, PH, 24, 16, "COMFORT", 0xFFFFFFFFu, 3);
    snes_ovl_draw_text(d, PW, PH, 210, 24, "Final Fantasy II", 0xFF90A0C0u, 1);
    for (int i = 0; i < NROWS; i++) {
        const int y = 56 + i * 22;          /* 13 rows above the help text */
        const int sel = i == s_sel;
        if (sel) snes_ovl_fill_rect(d, PW, PH, 12, y - 4, PW - 24, 21, 0xFF2C3E6Cu);
        const char *dim = Unused(i);
        snes_ovl_draw_text(d, PW, PH, 24, y, kRows[i].label,
                           dim ? 0xFF606878u : sel ? 0xFFFFFFFFu : 0xFFC8D0E0u, 2);
        char v[48];
        if (dim) snprintf(v, sizeof v, "  %s", dim);
        else snprintf(v, sizeof v, sel ? "< %s >" : "  %s", kRows[i].names[s_val[i]]);
        const uint32_t col = dim ? 0xFF606878u : s_val[i] == kRows[i].def ? 0xFF90E090u : 0xFFFFD24Du;
        snes_ovl_draw_text(d, PW, PH, 264, y, v, col, 2);
    }
    const Row *r = &kRows[s_sel];
    snes_ovl_draw_text(d, PW, PH, 24, 352, r->help, 0xFFC8D0E0u, 1);
    {
        char line[128];
        if (s_sel == 0 && s_val[0] && s_val[0] != s_start_val[0])
            snprintf(line, sizeof line, "Restart the game to switch. Grey rows: not used on a TV.");
        else if (s_sel == 0 && s_val[0])
            snprintf(line, sizeof line, "The grey rows are not used on a TV (kept for the monitor).");
        else if (r->live && Ff2Screen_TvMode() && !strcmp(r->key, "StillSoftening"))
            snprintf(line, sizeof line, "Works on the monitor, after you restart the game.");
        else if (!r->live && s_val[s_sel] != s_start_val[s_sel])
            snprintf(line, sizeof line, "Takes effect the next time you start the game.");
        else if (s_from_env[s_sel])
            snprintf(line, sizeof line, "This run: set by %s (the menu overrides it).", r->env);
        else
            snprintf(line, sizeof line, "%s", r->live ? "Applies right away." : "Applies at the next start.");
        snes_ovl_draw_text(d, PW, PH, 24, 366, line, 0xFF90A0C0u, 1);
    }
    if (s_save_failed)
        snes_ovl_draw_text(d, PW, PH, 24, 380, "Could not save to config.ini (this session only).", 0xFFFF6B6Bu, 1);
    snes_ovl_draw_text(d, PW, PH, 24, 398, "Up/Down choose   Left/Right/A change   B, Esc, Ctrl+M close",
                       0xFFC8D0E0u, 1);
    snes_ovl_draw_text(d, PW, PH, 24, 416, "Ctrl+M or Select+L opens this menu any time",
                       0xFF7080A0u, 1);
}

static void Change(int dir)
{
    const Row *r = &kRows[s_sel];
    s_val[s_sel] = (s_val[s_sel] + r->n + dir) % r->n;
    setenv(r->env, r->vals[s_val[s_sel]], 1);
    s_from_env[s_sel] = 0;
    s_save_failed = !IniSet(snesrecomp_desktop_config_path(), r->key, r->names[s_val[s_sel]]);
    if (r->live) {
        Ff2Layers_ComfortChanged();
        Ff2Encounters_Changed();
    }
    fprintf(stderr, "[comfort] %s = %s%s\n", r->key, r->names[s_val[s_sel]],
            r->live ? "" : " (next start)");
    Draw();
}

static void Move(int dir)
{
    do s_sel = (s_sel + NROWS + dir) % NROWS; while (Unused(s_sel));
    Draw();
}

static void Open(void) { s_open = 1; s_primed = 0; s_save_failed = 0; if (Unused(s_sel)) s_sel = 0; Draw(); }
static int IsOpen(void) { return s_open; }
static void Close(void) { s_open = 0; }

static void KeyDown(int key, int repeat)
{
    (void)repeat;
    /* arrows and buttons arrive through PollNav (keybinds.ini), so only closing keys here */
    if (key == SDLK_ESCAPE || key == SDLK_BACKSPACE || key == SDLK_m) Close();
}

static void PollNav(uint32_t pad, uint32_t ms)
{
    if (!s_primed) { s_prev_pad = pad; s_primed = 1; return; }   /* the opening chord is held */
    const uint32_t press = pad & ~s_prev_pad;
    const uint32_t vert = SNES_PAD_UP | SNES_PAD_DOWN;
    if (press & SNES_PAD_UP) { Move(-1); s_repeat_at = ms + SNES_OVL_REPEAT_DELAY; }
    else if (press & SNES_PAD_DOWN) { Move(1); s_repeat_at = ms + SNES_OVL_REPEAT_DELAY; }
    else if ((pad & vert) && (int32_t)(ms - s_repeat_at) >= 0) {
        Move((pad & SNES_PAD_UP) ? -1 : 1);
        s_repeat_at = ms + SNES_OVL_REPEAT_RATE;
    }
    if (press & SNES_PAD_LEFT) Change(-1);
    if (press & (SNES_PAD_RIGHT | SNES_PAD_A)) Change(1);
    if (press & (SNES_PAD_B | SNES_PAD_START)) Close();
    s_prev_pad = pad;
}

static int Image(const uint32_t **px, int *w, int *h)
{
    if (!s_open) return 0;
    *px = s_panel; *w = PW; *h = PH;
    return 1;
}

const SnesHostGameMenu kFf2ComfortMenu = {
    .open = Open,
    .is_open = IsOpen,
    .close = Close,
    .key_down = KeyDown,
    .poll_nav = PollNav,
    .overlay_image = Image,
    .pad_chord = SNES_PAD_SELECT | SNES_PAD_L,
};
