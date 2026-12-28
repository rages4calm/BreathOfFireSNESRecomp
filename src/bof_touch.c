/* Touch controls, the game's half (Android). The buttons themselves are android/.../TouchOverlay.java.
 *
 * In: the overlay sends one word of SNES buttons (the engine's android_host.c takes it, and it joins the pad and
 * keyboard on the game thread), and presses of host commands (menu, fast forward, rewind, save states). A command is
 * sent as the key the player's own config.ini has for it, so rebinding a key never breaks its touch button.
 *
 * Out: what the player is doing, so the overlay shows only the buttons that do something there. Read from work RAM
 * once a frame, published as one atomic word:
 *   $0101 = 2 the field, $0C89 a battle, $0C8A the field menu, $0E28 a text box (the same tests as src/bof_defx.c).
 * Anything unrecognised is kUnknown, for which the overlay shows every button.
 *
 * Android may kill the app at any time after it leaves the screen, without another word. The save RAM is therefore
 * written when the app goes to the background (SDL_EVENT_WILL_ENTER_BACKGROUND), as at a normal exit. */
#ifdef __ANDROID__
#include "bof_touch.h"
#include "bof_controls.h"

#include <jni.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "common_rtl.h"
#include "config.h"
#include "bof_fieldguide.h"
#include "bof_stats.h"
#include "host_main.h"
#include "snes_osd.h"
#include "snes_rewind.h"
#include "snes_savestate_menu.h"
#include "snes_settings_menu.h"
#include "desktop/android_host.h"
#include "desktop/sdl_compat.h"
#include "desktop/host_api.h"

enum { kUnknown = 0, kField = 1, kDialogue = 2, kMenu = 3, kBattle = 4, kPanel = 5, kStates = 6, kGuide = 7 };
enum { kStateMask = 0xFF, kController = 0x100, kReady = 0x200, kRewind = 0x400, kAskLoad = 0x800, kAskSave = 0x1000 };
enum { kCmdSettings = 0, kCmdTurbo, kCmdRewind, kCmdStates, kCmdSave, kCmdLoad, kCmdKeys, kCmdGuide = kCmdKeys, kCmdMap };   /* up to kCmdKeys: sent as a key */

static _Atomic uint32_t s_state;
static _Atomic int s_key[kCmdKeys];   /* SDL keycode, 0 = the player unbound it */
static _Atomic int s_mod[kCmdKeys];   /* and the modifier held with it (saving is Shift+F1) */
static _Atomic int s_guide;            /* 1 = the pause panel's Field Guide row, 2 = the Map button: opened on the game thread */

/* Back buttons of a handheld (KEYCODE_BUTTON_C and _Z), which SDL gives no gamepad name: config.ini [Controller]
 * ExtraButtonC / ExtraButtonZ = a host command, written by the Companion. A command index + 1; 0 = the button does nothing. */
static _Atomic int s_back[2];

static void read_back_buttons(void)
{
    static const char *const keys[2] = { "ExtraButtonC", "ExtraButtonZ" };
    static const char *const words[kCmdKeys] = { "SettingsMenu", "Turbo", "Rewind", "SaveStateMenu", "Save", "Load" };
    FILE *f = fopen(snesrecomp_desktop_config_path(), "r");
    if (!f) return;
    char line[512], key[32], word[32];
    int here = 0;
    while (fgets(line, sizeof line, f)) {
        const char *p = line + strspn(line, " \t");
        if (*p == '[') { here = !strncasecmp(p, "[Controller]", 12); continue; }
        if (!here || sscanf(p, "%31[A-Za-z] = %31[A-Za-z]", key, word) != 2) continue;
        for (int b = 0; b < 2; b++) if (!strcasecmp(key, keys[b]))
            for (int c = 0; c < kCmdKeys; c++) if (!strcasecmp(word, words[c])) atomic_store(&s_back[b], c + 1);
    }
    fclose(f);
    if (s_back[0] || s_back[1])
        fprintf(stderr, "[bof_touch] extra buttons: C=%s Z=%s\n",
                s_back[0] ? words[s_back[0] - 1] : "none", s_back[1] ? words[s_back[1] - 1] : "none");
}

/* The key config.ini binds to a command, with this modifier. FindCmdForSdlKey is the host's own lookup. */
static int key_for(int cmd, SDL_Keymod mod)
{
    for (int k = 1; k < 127; k++) if (FindCmdForSdlKey((SDL_Keycode)k, mod) == cmd) return k;
    for (int sc = 1; sc < 256; sc++) {
        const SDL_Keycode k = (SDL_Keycode)(sc | SDLK_SCANCODE_MASK);
        if (FindCmdForSdlKey(k, mod) == cmd) return (int)k;
    }
    return 0;
}

static bool on_app_event(void *ud, SDL_Event *e)
{
    (void)ud;
    if (e->type == SDL_EVENT_WILL_ENTER_BACKGROUND || e->type == SDL_EVENT_TERMINATING) {
        snesrecomp_android_input(0);
        if (atomic_load(&s_state) & kReady) RtlWriteSram();
    }
    return true;
}

void BofTouchKeysChanged(void)
{
    static const int cmds[kCmdKeys] = { kKeys_SettingsMenu, kKeys_Turbo, kKeys_Rewind, kKeys_SaveStateMenu, kKeys_Save, kKeys_Load };
    static const SDL_Keymod mods[] = { SDL_KMOD_NONE, SDL_KMOD_LSHIFT, SDL_KMOD_LCTRL, SDL_KMOD_LALT };
    for (int i = 0; i < kCmdKeys; i++) {
        atomic_store(&s_key[i], 0);
        for (size_t m = 0; m < sizeof mods / sizeof mods[0] && !s_key[i]; m++) {
            atomic_store(&s_mod[i], (int)mods[m]);
            atomic_store(&s_key[i], key_for(cmds[i], mods[m]));
        }
    }
}

void BofTouchOnMachineReady(void)
{
    BofTouchKeysChanged();
    read_back_buttons();
    SDL_AddEventWatch(on_app_event, NULL);
    atomic_store(&s_state, kReady);
}

void BofTouchAfterFrame(void)
{
    uint32_t s = kUnknown;
    if (BofStatsInGame()) {
        if (g_ram[0x0C89]) s = kBattle;
        else if (g_ram[0x0C8A]) s = kMenu;
        else if (g_ram[0x0E28]) s = kDialogue;
        else if (g_ram[0x0101] == 2) s = kField;
    }
    if (SDL_HasGamepad()) s |= kController;
    if (snes_rewind_enabled()) s |= kRewind;   /* off: the pause panel leaves its Rewind row out */
    atomic_store(&s_state, s | kReady);
    const int guide = atomic_exchange(&s_guide, 0);
    if (guide) {
        if (BofFgFreeField()) { if (guide == 2) BofFgUiRequestMap(); else BofFgUiRequestOpen(); }
        else snes_osd_push("The Field Guide opens while you walk around", 0);
    }
    /* The engine buffers the log; Android ends an app without warning, so write it out once a second. */
    static unsigned frames;
    if (++frames % 60 == 0) { fflush(stdout); fflush(stderr); }
}

#define JAVA(ret, name) JNIEXPORT ret JNICALL Java_org_breathoffire_companion_GameActivity_##name

/* The touch button named Menu is the SNES X. The game leaves X without a use until the player gives it one on its options
 * page ($7E:500D, 0 in a new game), and only Select opens the menu; so while X has none, Menu presses Select (issue 42).
 * Decided when the finger goes down, and kept until it leaves. */
static uint32_t menu_button(uint32_t b)
{
    enum { kSelect = 0x004, kX = 0x200 };
    static int down, as_select;
    if (!(b & kX)) { down = as_select = 0; return b; }
    if (!down) as_select = (atomic_load(&s_state) & kStateMask) == kField && !g_ram[0x500D];
    down = 1;
    return as_select ? (b & ~(uint32_t)kX) | kSelect : b;
}

JAVA(void, nativeButtons)(JNIEnv *env, jclass cls, jint buttons)
{
    (void)env; (void)cls;
    snesrecomp_android_input(menu_button((uint32_t)buttons));
}

JAVA(void, nativeCommand)(JNIEnv *env, jclass cls, jint which, jboolean down)
{
    (void)env; (void)cls;
    if (which == kCmdGuide || which == kCmdMap) { if (down) atomic_store(&s_guide, which == kCmdMap ? 2 : 1); return; }
    if (which < 0 || which >= kCmdKeys) return;
    const int key = atomic_load(&s_key[which]);
    if (!key || !g_window) return;
    SDL_Event e;
    SDL_zero(e);
    e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    e.key.timestamp = SDL_GetTicksNS();
    e.key.windowID = SDL_GetWindowID(g_window);
    e.key.key = (SDL_Keycode)key;
    e.key.scancode = SDL_GetScancodeFromKey((SDL_Keycode)key, NULL);
    e.key.mod = (SDL_Keymod)atomic_load(&s_mod[which]);
    e.key.down = down;
    SDL_PushEvent(&e);
}

/* The command a back button is set to, as a nativeCommand index; -1 = none. */
JAVA(jint, nativeBackButton)(JNIEnv *env, jclass cls, jint which)
{
    (void)env; (void)cls;
    return which == 0 || which == 1 ? atomic_load(&s_back[which]) - 1 : -1;
}

/* While one of the host's own panels is open the game thread is inside its loop and publishes nothing, so ask here. */
JAVA(jint, nativeState)(JNIEnv *env, jclass cls)
{
    (void)env; (void)cls;
    uint32_t s = atomic_load(&s_state);
    if (!(s & kReady)) return (jint)s;
    if (snes_savestate_menu_is_open()) {   /* X saves there; A or X says "Sure?" while the list asks */
        const int ask = snes_savestate_menu_confirming();
        s = (s & ~(uint32_t)kStateMask) | kStates | (ask == SNES_SAVESTATE_CONFIRM_LOAD ? kAskLoad : ask == SNES_SAVESTATE_CONFIRM_SAVE ? kAskSave : 0);
    }
    else if (BofFgUiIsOpen()) s = (s & ~(uint32_t)kStateMask) | kGuide;
    else if (snes_settings_menu_is_open() || snes_rewind_is_open() || snes_controls_panel_is_open()) s = (s & ~(uint32_t)kStateMask) | kPanel;
    return (jint)s;
}

/* The layout editor freezes the game while buttons are being moved. */
JAVA(void, nativePause)(JNIEnv *env, jclass cls, jboolean paused)
{
    (void)env; (void)cls;
    snesrecomp_android_pause(paused);
}

JAVA(void, nativeStop)(JNIEnv *env, jclass cls)
{
    (void)env; (void)cls;
    snesrecomp_android_quit();
}
#endif
