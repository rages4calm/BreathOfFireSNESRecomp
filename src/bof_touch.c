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

#include <jni.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>

#include "common_rtl.h"
#include "config.h"
#include "bof_stats.h"
#include "host_main.h"
#include "snes_rewind.h"
#include "snes_savestate_menu.h"
#include "snes_settings_menu.h"
#include "desktop/android_host.h"
#include "desktop/sdl_compat.h"
#include "desktop/host_api.h"

enum { kUnknown = 0, kField = 1, kDialogue = 2, kMenu = 3, kBattle = 4, kPanel = 5 };
enum { kStateMask = 0xFF, kController = 0x100, kReady = 0x200, kRewind = 0x400 };
enum { kCmdSettings = 0, kCmdTurbo, kCmdRewind, kCmdStates, kCmdCount };

static _Atomic uint32_t s_state;
static _Atomic int s_key[kCmdCount];   /* SDL keycode, 0 = the player unbound it */

/* The unmodified key config.ini binds to a command. FindCmdForSdlKey is the host's own lookup. */
static int key_for(int cmd)
{
    for (int k = 1; k < 127; k++) if (FindCmdForSdlKey((SDL_Keycode)k, 0) == cmd) return k;
    for (int sc = 1; sc < 256; sc++) {
        const SDL_Keycode k = (SDL_Keycode)(sc | SDLK_SCANCODE_MASK);
        if (FindCmdForSdlKey(k, 0) == cmd) return (int)k;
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

void BofTouchOnMachineReady(void)
{
    static const int cmds[kCmdCount] = { kKeys_SettingsMenu, kKeys_Turbo, kKeys_Rewind, kKeys_SaveStateMenu };
    for (int i = 0; i < kCmdCount; i++) atomic_store(&s_key[i], key_for(cmds[i]));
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
    /* The engine buffers the log; Android ends an app without warning, so write it out once a second. */
    static unsigned frames;
    if (++frames % 60 == 0) { fflush(stdout); fflush(stderr); }
}

#define JAVA(ret, name) JNIEXPORT ret JNICALL Java_org_breathoffire_companion_GameActivity_##name

JAVA(void, nativeButtons)(JNIEnv *env, jclass cls, jint buttons)
{
    (void)env; (void)cls;
    snesrecomp_android_input((uint32_t)buttons);
}

JAVA(void, nativeCommand)(JNIEnv *env, jclass cls, jint which, jboolean down)
{
    (void)env; (void)cls;
    if (which < 0 || which >= kCmdCount) return;
    const int key = atomic_load(&s_key[which]);
    if (!key || !g_window) return;
    SDL_Event e;
    SDL_zero(e);
    e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    e.key.timestamp = SDL_GetTicksNS();
    e.key.windowID = SDL_GetWindowID(g_window);
    e.key.key = (SDL_Keycode)key;
    e.key.scancode = SDL_GetScancodeFromKey((SDL_Keycode)key, NULL);
    e.key.down = down;
    SDL_PushEvent(&e);
}

/* While one of the host's own panels is open the game thread is inside its loop and publishes nothing, so ask here. */
JAVA(jint, nativeState)(JNIEnv *env, jclass cls)
{
    (void)env; (void)cls;
    uint32_t s = atomic_load(&s_state);
    if ((s & kReady) && (snes_settings_menu_is_open() || snes_savestate_menu_is_open() || snes_rewind_is_open()))
        s = (s & ~(uint32_t)kStateMask) | kPanel;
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
