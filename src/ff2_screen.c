/*
 * Final Fantasy II -- screen type and second core (Phase 3).
 *
 * FF2_SCREEN=monitor|tv|tvfill (default monitor; a menu row comes with the
 * Comfort tab):
 *   monitor  the framework's normal presentation (config.ini decides VSync).
 *   tv       60 Hz TV mode for a plasma/CRT: VSync on for this session, the
 *            display is the clock (VSync lock with the 105% guard), whole-
 *            number scaling, nearest filter (engine fork: snesrecomp_tv_mode_set).
 *   tvfill   TV mode, but the picture fills the screen (no whole-number
 *            scaling; a little shimmer while scrolling).
 * FF2's maps (field, world map) move 1 px every field (Phase 2), so TV mode needs no
 * in-between pictures for walking; the battle clouds (30 Hz) come later.
 *
 * FF2_SECOND_CORE=1|0 (default 1): in TV mode (and later at 240) the game runs
 * the next field on a worker thread while the main thread presents, pinned to
 * its own core in the same L3 group (src/ff2_affinity.c, FF2_PIN=0 = off).
 * Costs one field of input latency; Lagoon's TV mode had audio gaps without it.
 *
 * At exit: one report line with the settings and the audio-gap count.
 */
#include "ff2_screen.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ff2_affinity.h"
#include "config.h"        /* g_config: OpenGL presenter for the GPU layers */

void snesrecomp_tv_mode_set(int on);            /* engine fork, host_main.c */
void snesrecomp_opengl_set_tv_fill(int on);     /* engine fork, opengl.c */
void snesrecomp_opengl_set_tv(int on);          /* engine fork, opengl.c */
void snesrecomp_opengl_set_smooth(int on);      /* engine fork, opengl.c */
unsigned long long RtlAudioUnderflows(void);    /* engine fork, common_rtl.c */
extern unsigned long long g_idle_replays, g_idle_replay_steps,
                          g_idle_replays_irq_capped;  /* engine fork, interp_bridge.c */
extern unsigned long long g_interp_bridge_steps;      /* interp_bridge.c */

static int s_tv, s_tv_fill, s_second_core = 1;

/* Pictures per second on a monitor (Phase 3, 240 Hz step 1): FF2_PPS=60|120|240
 * (default 60 until the Comfort tab exists). Above 60 the game runs at 59.94 fields/s
 * at 240 (an exact quarter of a 239.76 Hz picture clock; Lagoon's recipe) or at its own
 * 60.0988 at 120, pictures come at an exact multiple of the field rate so the two
 * never drift through each other, and the guest runs on the second core. No in-between
 * pictures yet: each field's picture is shown 2 or 4 times (step 2 = GPU layers).
 * TV mode always means 60. */
static int s_pps = -1;
static const double kSnesFieldHz = 60.098811862;

static int Ff2Pps(void)
{
    if (s_pps < 0) {
        const char *e = getenv("FF2_PPS");
        long v = e && *e ? strtol(e, NULL, 10) : 60;
        s_pps = (v == 120 || v == 240) ? (int)v : 60;
    }
    return s_tv ? 60 : s_pps;
}

static double Ff2FieldHz(void) { return Ff2Pps() == 240 ? 59.94 : kSnesFieldHz; }

int Ff2Screen_PicturesPerSecond(void) { return Ff2Pps(); }
int Ff2Screen_TvMode(void) { return s_tv; }
/* Dec 13 (plasma: the Bone Dungeon sand/water drifts 1 px every 4-8 fields against the 1 px
 * per field walk): the GPU layers in TV mode too, one picture per field, for the BG flow /
 * NPC rhythm spreading and the steady camera. FF2_TV_LAYERS=0 = the plain picture as before. */
int Ff2Screen_TvLayers(void)
{
    const char *e = getenv("FF2_TV_LAYERS");
    return s_tv && !(e && e[0] == '0');
}
/* WIDESCREEN (Dec 24, as in Mystic Quest): 342 x 224 fills a 16:9 screen, layers composed at 4x inside,
 * then smoothly to the screen (5.6 x 4.8). Monitor with GPU layers only; FF2_WIDE=0 = as before. */
int Ff2Screen_Wide(void)
{
    const char *e = getenv("FF2_WIDE"), *lay = getenv("FF2_LAYERS");
    return !s_tv && Ff2Pps() > 60 && !(e && e[0] == '0') && !(lay && (lay[0] == '0' || !strcmp(lay, "gl") || !strcmp(lay, "nosubmit")));
}
double Ff2Screen_FieldsPerPicture(void) { return Ff2Pps() > 60 ? 60.0 / (double)Ff2Pps() : 1.0; }

double Ff2Screen_SimulationHz(void)
{
    return Ff2Pps() == 240 ? Ff2FieldHz() : 0;
}

double Ff2Screen_PresentationHz(double display_refresh)
{
    const int pps = Ff2Pps();
    if (pps <= 60) return 0;
    if (display_refresh > 0 && display_refresh < 0.95 * pps) {
        static int warned;
        if (!warned) {
            warned = 1;
            fprintf(stderr, "[ff2] %d pictures/s asked, but the display runs at %.2f Hz: "
                            "showing the game's own 60\n", pps, display_refresh);
        }
        return 0;
    }
    return (double)(pps / 60) * Ff2FieldHz();
}

static void Ff2ScreenReport(void)
{
    fprintf(stderr, "[ff2] exit report: screen=%s pps=%d second_core=%d audio gaps (skips) "
                    "while playing: %llu\n",
            s_tv ? (s_tv_fill ? "tvfill" : "tv") : "monitor", Ff2Pps(), s_second_core,
            RtlAudioUnderflows());
    fprintf(stderr, "[ff2] idle replays: %llu (%llu stopped at an IRQ latch), "
                    "%llu replayed of %llu steps (interpreted + replayed)\n",
            g_idle_replays, g_idle_replays_irq_capped, g_idle_replay_steps,
            g_interp_bridge_steps);
}

void Ff2Screen_AfterConfig(void)
{
    const char *screen = getenv("FF2_SCREEN");
    s_tv_fill = screen && !strcmp(screen, "tvfill");
    s_tv = s_tv_fill || (screen && !strcmp(screen, "tv"));
    const char *core = getenv("FF2_SECOND_CORE");
    if (core && *core) s_second_core = core[0] != '0';
    snesrecomp_tv_mode_set(s_tv);
    /* FF2_WHOLE_PIXELS=1 (monitor): whole-number scaling like TV mode (every SNES pixel the
     * same size, e.g. 4x = 1024x896 with borders at 1080 lines) - a test for the shimmer of fine
     * patterns when scrolling (Dec 9: 4.82x makes pixels 4 or 5 screen pixels wide). */
    {
        const char *w = getenv("FF2_WHOLE_PIXELS");
        if (Ff2Screen_Wide()) {
            snesrecomp_opengl_set_smooth(1);
            fprintf(stderr, "[ff2] WIDESCREEN 342 x 224, smooth last step (Comfort: Widescreen = Off, or FF2_WIDE=0; Whole pixels has no effect)\n");
        } else if (!s_tv && w && w[0] == '1') {
            snesrecomp_opengl_set_tv(1);
            fprintf(stderr, "[ff2] whole-number scaling on the monitor (FF2_WHOLE_PIXELS=1)\n");
        }
    }
    /* Above 60 pictures/s the GPU layers (Phase 4) need the OpenGL presenter. With HD Mode 7
     * off (FFMQ's config, Dec 6) "Auto" picks SDL; this session only, not saved. An explicit
     * other renderer in [Graphics] Renderer is respected (layers then stay off). */
    if (Ff2Pps() > 60 || Ff2Screen_TvLayers()) {
        const char *lay = getenv("FF2_LAYERS");
        const int want = !(lay && lay[0] == '0');   /* also for FF2_LAYERS=gl / nosubmit */
        if (want && (!g_config.renderer[0] || !strcmp(g_config.renderer, "auto"))) {
            snprintf(g_config.renderer, sizeof g_config.renderer, "%s", "opengl");
            g_config.output_method = kOutputMethod_OpenGL;
            fprintf(stderr, "[ff2] OpenGL presenter for this session (GPU layers)\n");
        }
    }
    snesrecomp_opengl_set_tv_fill(s_tv && s_tv_fill);
    fprintf(stderr, "[ff2] screen: %s, %d pictures/s (fields %.4f/s), second core %s\n",
            s_tv ? (s_tv_fill ? "TV 60 Hz, fill" : "TV 60 Hz") : "monitor", Ff2Pps(),
            Ff2Pps() == 240 ? 59.94 : kSnesFieldHz,
            Ff2Screen_SecondCore() ? "ON" : "off (used in TV mode / high refresh only)");
    static int once;
    if (!once) { once = 1; atexit(Ff2ScreenReport); }
}

int Ff2Screen_SecondCore(void)
{
    return (s_tv || Ff2Pps() > 60) && s_second_core;
}

void Ff2Screen_PinThread(int role)
{
    Ff2Affinity_Pin(role);
}
