/*
 * Breath of Fire — desktop host shim.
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

#include "common_rtl.h"
#include "snes_savestate_menu.h"
#include "host_main.h"
#include "game_rtl.h"
#include "bof_romedit.h"
#include "bof_lang.h"
#include "bof_music.h"
#include "bof_text.h"
#include "bof_run.h"
#include "bof_assist.h"
#include "bof_teleport.h"
#include "bof_rando.h"
#include "bof_ap.h"
#include "bof_gamedata.h"
#include "bof_defx.h"
#include "runner_input.h"
#include "desktop/config.h"
#include "desktop/host_pad_binding.h"
#include "bof_definitive.h"
#include "bof_debalance.h"
#include "bof_widescreen.h"
#include "bof_testtools.h"
#include "bof_stats.h"
#include "bof_timer.h"
#include "bof_tts.h"
#include "bof_wave.h"
#include "bof_flash.h"
#include "bof_mouse.h"
#include "bof_gbaui.h"
#include "bof_confirm.h"
#include "bof_controls.h"
#include "bof_ffaudio.h"
#include "bof_jukebox.h"
#include "bof_motion.h"
#include "bof_menuinfo.h"
#include "bof_hud.h"
#include "bof_statspanel.h"
#include <string.h>
#include "bof_fieldguide.h"
#include "bof_palpack.h"
#include "bof_textpack.h"
#include "bof_progress.h"
#include "bof_touch.h"
#include "bof_battlespeed.h"
#include "bof_report.h"
#include "bof_slowlog.h"
#include "achievements/snes_ra.h"
#include "snesrecomp_rom_identity.h"  /* generated from rom_identity.txt */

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

/* Languages (src/bof_lang.c): keep the stock ROM as read; GameInitialize installs the picked language. */
/* After the machine exists: the language (saves, achievements, GAME rows), then the music pack. */
static void BofOnMachineReady(void)
{
    /* RetroAchievements' User-Agent product token (letters only; the window title has a space). */
    SnesRa_SetClientName("BreathOfFireRecomp");
    BofLangOnMachineReady();
    BofRandoOnMachineReady();
    BofApOnMachineReady();      /* after the randomizer: its save folder wins when both are set */
    BofMusicOnMachineReady();
    BofTextOnMachineReady();
    BofTextPackOnMachineReady();
    BofRunOnMachineReady();
    BofWideOnMachineReady();
    BofAssistOnMachineReady();
    BofBattleSpeedOnMachineReady();
    BofTeleportOnMachineReady();
    BofStatsOnMachineReady();
    BofProgressOnMachineReady();   /* after the teleport tests: it shares their formation hook */
    BofStatsPanelOnMachineReady();   /* its row sits under LIFETIME STATS */
    BofTimerOnMachineReady();
    BofTtsOnMachineReady();
    BofWaveOnMachineReady();       /* its row sits under the dialogue captions */
    BofFlashOnMachineReady();
    BofGameDataOnMachineReady();
    BofDefxOnMachineReady();
    BofDefinitiveOnMachineReady();
    BofRomEditApplyNow();          /* the Definitive data those switches want in the image (src/bof_romedit.c) */
    BofConfirmOnMachineReady();
    BofMouseOnMachineReady();
    BofFfAudioOnMachineReady();
    BofJukeboxOnMachineReady();
    BofMotionOnMachineReady();
    BofMenuInfoOnMachineReady();
    BofHudOnMachineReady();         /* after the modules whose HUD elements it registers */
    BofFieldGuideOnMachineReady();   /* after the stats: it listens to their events */
    BofPalPackOnMachineReady();
    snes_savestate_menu_set_confirm(1);   /* the panel asks before it loads or overwrites a state (issue 38) */
    BofTouchOnMachineReady();
    BofTestToolsOnMachineReady();
}

/* Real frames only (run-ahead's speculative frames run inside RtlRunFrame): stats observer, then the timer. */
/* In-game saves outlive a loaded save state (issue #9). A state holds a copy of the whole battery save from its own
 * moment, so one wrong F1 put an old one, or an empty one, over the player's saves, and quitting wrote it to disk.
 * The save as it was before the load is put back. If it holds no save at all, the state's copy stays. A state given as
 * a file (--load-state) and rewind work as before. */
static uint8 s_battery[0x2000];

static bool BatteryHasSave(const uint8 *sram)
{
    for (int slot = 0; slot < 3; slot++)   /* the game marks each used slot */
        if (!memcmp(sram + slot * 0xA00 + 2, "CAPCOM!!", 8)) return true;
    return false;
}

static void BatteryRemember(void)
{
    if (g_sram && g_sram_size == (int)sizeof s_battery) memcpy(s_battery, g_sram, sizeof s_battery);
}

static void BatteryAfterStateLoad(int source)
{
    if (source < 0 || !g_sram || g_sram_size != (int)sizeof s_battery || !BatteryHasSave(s_battery)) return;
    if (!memcmp(g_sram, s_battery, sizeof s_battery)) return;
    memcpy(g_sram, s_battery, sizeof s_battery);
    fprintf(stderr, "[saves] state %d holds an older battery save; the in-game saves were kept\n", source + 1);
}

static void BofAfterRunFrame(const SnesDesktopHostFrameStats *stats)
{
    BatteryRemember();
    (void)stats;
    BofStatsAfterFrame();
    BofTimerAfterFrame();
    BofFfAudioAfterFrame();
    BofFieldGuideAfterFrame();
    BofPalPackAfterFrame();
    BofTouchAfterFrame();
}

/* At a real frame boundary, before the frame runs: the bag sort writes WRAM here (src/bof_gamedata.c). */
static void BofBeforeRunFrame(void)
{
    BatteryRemember();
    BofRomEditBeforeFrame();     /* first: the stat recalc below reads the tables a switch may have changed */
    BofDefinitiveBeforeFrame();  /* Kaiser's colours when CONTINUE AFTER THE ENDING flips (src/bof_definitive.c) */
    BofGameDataBeforeFrame();
    BofBattleSpeedBeforeFrame();
    BofDeBalanceBeforeFrame();   /* the members' stats after the Definitive balance changes (src/bof_debalance.c) */
    BofAssistBeforeFrame();      /* god mode and max stats (src/bof_assist.c) */
    BofMenuInfoBeforeFrame();    /* take off gear on the Equip screen (src/bof_menuinfo.c) */
}

static void BofOnShutdown(void)
{
    BofApOnShutdown();
    BofStatsOnShutdown();
    BofTimerOnShutdown();
    BofTtsOnShutdown();
    BofFfAudioOnShutdown();
    BofMotionOnShutdown();
    BofFieldGuideOnShutdown();
}

/* The stock ROM as read: languages keep a copy to patch, the jukebox one to play from (src/bof_jukebox.c). */
static void BofOnRomLoaded(const uint8_t *rom, size_t size)
{
    BofLangOnRomLoaded(rom, size);
    BofJukeboxOnRomLoaded(rom, size);
}

/* Pointer events go to the mouse-in-menus module; the Field Guide key is the title's own. */
static int BofHandleEvent(const union SDL_Event *event)
{
    if (BofFieldGuideHandleEvent(event)) return 1;
    return BofMouseHandleEvent(event);
}

/* Title action 1 opens the Field Guide, 2 and 3 rotate the party (src/bof_defx.c); the mouse may press the game's
 * buttons. */
uint32_t g_bof_test_pad;   /* stays 0 outside the Lua test build */
static uint32_t BofTitleInputs(uint32_t human)
{
    BofDefxVirtualPadTest();
    const uint32_t test = g_bof_test_pad ? SnesInputPackSeat((uint16_t)g_bof_test_pad, 0) : 0;   /* bof_testtools.c */
    human |= test;
    /* The action buttons the host's poll skipped (src/bof_defx.c): returned, so they are recorded like its own. */
    const uint32_t skipped = SnesInputPackSeat((uint16_t)BofDefxActionsHostSkips(), 0) | BofDefxOnePlayerPads(human);
    human |= skipped;
    BofFieldGuideTitleInputs(human);
    BofDefxRotateInputs(human);
    BofDefxQuitInputs(human);
    return test | skipped | BofMouseTitleInputs(human) | BofGbaUiTitleInputs(human);
}

static const char *const kTitleActions[] = { "Field guide", "Party rotate", "Party rotate back" };

/* After config.ini: the widescreen shape, and the party rotate buttons' defaults. */
static void BofAfterConfig(void)
{
    BofWideAfterConfig();
    BofDefxAfterConfig();
    /* The save-state menu opens with Select+R, as before it could be changed. The host's own default is L3+R3, which
     * Party rotate uses. The launcher writes the same number (launcher/GameAdapter.PadShortcuts.cs). */
    if (g_config.state_menu_pad_binding == SNES_HOST_STATE_MENU_PAD_DEFAULT)
        g_config.state_menu_pad_binding = 1000 + (1 << SDL_CONTROLLER_BUTTON_BACK) + (1 << SDL_CONTROLLER_BUTTON_RIGHTSHOULDER);
}

static void BofTurboChanged(int on)
{
    BofFfAudioTurboChanged(on);
    BofSlowLogTurboChanged(on);
}

/* Both the stats (practice-run marking) and the Field Guide (its map) follow a save-state load. */
static void BofOnStateLoaded(int source)
{
    BatteryAfterStateLoad(source);   /* first: the others look at the battery save */
    BofMusicOnStateLoaded(source);
    BofStatsOnStateLoaded(source);
    BofFieldGuideOnStateLoaded(source);
    BofDefxNamesAfterStateLoad();
    BofLangAfterStateLoad();
}

/* The author's public contact, as in README.md. A report holds a save state: by private message, not on a public page. */
static const SnesProblemReportTitle kProblemReport = {
    .send_to = "chrono.trigger on Discord, in a private message",
    .extra   = BofReportExtra,
};

static const SnesDesktopHostGame kGameHost = {
    .display_name        = "Breath of Fire",
    .window_title        = "Breath of Fire",
    .region              = SNESRECOMP_ROM_REGION,
    .rom_file            = SNESRECOMP_ROM_FILE,
    .expected_sha256_hex = SNESRECOMP_ROM_EXPECTED_SHA256,
    .expected_crc32_hex  = SNESRECOMP_ROM_EXPECTED_CRC32,
    .game_id             = SNESRECOMP_ROM_GAME_ID,
    .build_version       = SNES_GAME_VERSION,
    .game_info           = &kGameInfo,
    .num_players         = 1,
    /* Battery-backed SRAM shows the launcher's SAVES panel. Leave NULL for a
     * title without one. The path is exe-relative. */
    .sram_path           = "saves/save.srm",
    .on_rom_loaded       = BofOnRomLoaded,
    .on_machine_ready    = BofOnMachineReady,
    /* Lifetime stats and the speedrun timer (src/bof_stats.c, src/bof_timer.c), TTS worker shutdown. */
    .before_run_frame    = BofBeforeRunFrame,
    .after_run_frame     = BofAfterRunFrame,
    .on_reset            = BofStatsOnReset,
    .on_state_loaded     = BofOnStateLoaded,
    /* HUD test shots (src/bof_hud.c, BOF_HUD_SHOT). */
    .end_sim_frame       = BofHudEndSimFrame,
    .on_shutdown         = BofOnShutdown,
    /* Widescreen field and world map (src/bof_widescreen.c). */
    .native_widescreen   = 1,
    .widescreen_mod      = BofWideMod,
    .prepare_frame       = BofWidePrepareFrame,
    .after_config        = BofAfterConfig,
    .settings_menu       = 1,
    /* config.ini [Rewind] (the launcher's Rewind switch) is only read for a game that says so. */
    .rewind_settings     = 1,
    /* [Controller] SaveStateMenuPad: the save-state menu's pad buttons can be changed (see BofAfterConfig). */
    .editable_state_menu_controller = 1,
    /* Mouse in the game's own menus (src/bof_mouse.c): pointer events in, d-pad presses out. */
    .handle_event        = BofHandleEvent,
    .title_inputs        = BofTitleInputs,
    /* The Field Guide (src/bof_fieldguide.c) and the party rotate (src/bof_defx.c): bindable host actions, never
     * fed to the game; the Field Guide's map follows save-state loads (BofOnStateLoaded). */
    .input_action_labels = kTitleActions,
    .input_action_count  = 3,
    .controls            = &kBofControls,        /* the Esc menu's Controls page (src/bof_controls.c) */
    .secondary_view      = BofFgSecondaryView,   /* the Map window option */
    /* Fast-forward music at normal tempo (src/bof_ffaudio.c). */
    .turbo_changed       = BofTurboChanged,
    /* Colour-blind filters: the host's COLOUR FILTER and FILTER STRENGTH rows, config.ini [Graphics]. */
    .color_filter_supported = 1,
    /* Before/after preview: the host's SHADER, SMOOTHING and COLOUR FILTER rows shrink the menu to a strip and,
     * on OpenGL, split the frozen picture (snesrecomp docs/SETTINGS_MENU.md, "Previewable rows"). */
    .settings_preview    = 1,
    .smoothing_supported = 1,
    /* The host's SHADER row (assets/shaders/*.glslp, *.slangp). BoF's own compare page listed the presets
     * until it was retired for the rows above; without this flag the Esc menu had no shader choice at all. */
#ifndef __ANDROID__    /* the shader stage is desktop OpenGL */
    .shader_supported    = 1,
#endif
    .display_aspect_supported = 1,
    /* The Esc menu's Jukebox page plays songs on a private sound chip while the game stays frozen. */
    .settings_menu_audio = BofJukeboxMenuAudio,
    /* Smooth motion (src/bof_motion.c): pictures between frames on screens faster than 60 Hz. */
    .presentation_hz     = BofMotionPresentationHz,
    .presentation_vsync  = BofMotionPresentationVsync,
    .motion_record       = BofMotionRecord,
    .motion_game_bytes   = BOF_MOTION_GAME_BYTES,
    .motion_capture      = BofMotionCapture,
    .present_scale       = BofMotionPresentScale,
    .draw_frame_scaled   = BofMotionDrawFrameScaled,
    .problem_report      = &kProblemReport,   /* src/bof_report.c */
    .host_observation    = BofSlowLogObserve, /* src/bof_slowlog.c: why the game runs slow, in the session log */
};

#ifndef __ANDROID__
#undef main   /* desktop: keep plain main() even if SDL_main.h remapped it */
#endif
int main(int argc, char **argv)
{
    /* --jukebox / --render-ui-sounds: the game's music and menu sounds from the player's ROM, no window (docs/JUKEBOX.md). */
    const int jukebox = BofJukeboxMain(argc, argv);
    if (jukebox >= 0) return jukebox;
    return snesrecomp_desktop_main(&kGameHost, argc, argv);
}
