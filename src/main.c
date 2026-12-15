/*
 * Final Fantasy II — desktop host shim.
 *
 * Identity and hooks, nothing else. The host itself is the framework's
 * (snesrecomp/runner/src/desktop/host_main.h): the pre-boot launcher, ROM
 * resolution and digest checks, config.ini and keybinds.ini, the window and
 * the SDL / OpenGL presenters, audio, gamepads, the in-game save-state
 * browser and rewind filmstrip, the OSD, the pacing clock, crash handlers and
 * the post-mortem report, mod packages, Generate & rebuild, and the netplay
 * barrier when the project is built with it. A fix there reaches this
 * project on a submodule pull; nothing in this file needs to change for it.
 *
 * This file used to BE the host -- a ~700-line copy made at scaffold time --
 * so every project scaffolded before a fix kept the bug. Two ports of the
 * same game, a week apart, had different hosts.
 *
 * Nothing here ever ships a ROM. The player supplies one; the host makes
 * that easy (launcher, then positional argument, then a copy beside the
 * executable, then the rom.cfg cache, then a file picker) and checks what it
 * is handed against the digests in rom_identity.txt.
 *
 * Grow this file only with what is specific to THIS title: a custom
 * presenter (prepare_frame / draw_frame), an SPC player, a pacing rule
 * (keep_pacing_debt), a Mods provider. See SnesDesktopHostGame for the
 * complete list of hooks and what each is for.
 */

#include "host_main.h"
#include "game_rtl.h"
#include "snesrecomp_rom_identity.h"  /* generated from rom_identity.txt */
#include "ff2_motion.h"
#include "ff2_screen.h"
#include "ff2_layers.h"
#include "ff2_comfort.h"
#include "ff2_encounters.h"
#include "ff2_ff.h"
#include "ff2_dash.h"

#ifndef __ANDROID__
#define SDL_MAIN_HANDLED 1
#endif
#include "desktop/sdl_compat.h"
#ifdef __ANDROID__
/* SDLActivity loads libmain.so and dlsyms its SDL_main. */
#define main SDL_main
#endif

#ifndef SNES_GAME_VERSION
#define SNES_GAME_VERSION "dev"
#endif

/* Phase 2 measurement: FF2_MOTION=<file> records every field (src/ff2_motion.c). */
static void GameAfterRunFrame(const SnesDesktopHostFrameStats *stats)
{
    (void)stats;
    Ff2MotionAfterFrame();
    Ff2Encounters_AfterFrame();
}

/* Phase 3: screen type (FF2_SCREEN), pictures per second (FF2_PPS), second core. */
static void GameAfterConfig(void)
{
    Ff2Comfort_AfterConfig();   /* first: saved/default settings become the FF2_* switches */
    Ff2Screen_AfterConfig();
}

static const SnesDesktopHostGame kGameHost = {
    .display_name        = "Final Fantasy II",
    .window_title        = "Final Fantasy II",
    .region              = SNESRECOMP_ROM_REGION,
    .rom_file            = SNESRECOMP_ROM_FILE,
    .expected_sha256_hex = SNESRECOMP_ROM_EXPECTED_SHA256,
    .expected_crc32_hex  = SNESRECOMP_ROM_EXPECTED_CRC32,
    .game_id             = SNESRECOMP_ROM_GAME_ID,
    .build_version       = SNES_GAME_VERSION,
    .game_info           = &kGameInfo,
    .num_players         = 2,
    .after_run_frame     = GameAfterRunFrame,
    /* Dash (src/ff2_dash.c): guest idle, before each field. */
    .before_run_frame    = Ff2Dash_BeforeField,
    /* Phase 3: screen type (FF2_SCREEN) and the second core (src/ff2_screen.c). */
    .after_config        = GameAfterConfig,
    .emulation_thread    = Ff2Screen_SecondCore,
    .pin_thread          = Ff2Screen_PinThread,
    /* Phase 3: FF2_PPS=120|240 decouples pictures from fields. */
    .presentation_hz     = Ff2Screen_PresentationHz,
    .simulation_hz_after_config = Ff2Screen_SimulationHz,
    /* Phase 4: this field's GPU layers (src/ff2_layers.c), above 60 pictures/s. */
    .draw_frame          = Ff2Layers_DrawFrame,
    .draw_inbetween      = Ff2Layers_DrawInbetween,
    /* Comfort menu (Ctrl+M / Select+L), src/ff2_comfort.c, from FFMQ. */
    .game_menu           = &kFf2ComfortMenu,
    /* Battle fast-forward (src/ff2_ff.c, engine fork fields_per_step). */
    .fields_per_step     = Ff2FF_FieldsPerStep,
    /* Battery-backed SRAM shows the launcher's SAVES panel. Leave NULL for a
     * title without one. The path is exe-relative. */
    .sram_path           = "saves/save.srm",
};

#ifndef __ANDROID__
#undef main   /* desktop: keep plain main() even if SDL_main.h remapped it */
#endif
int main(int argc, char **argv)
{
    return snesrecomp_desktop_main(&kGameHost, argc, argv);
}
