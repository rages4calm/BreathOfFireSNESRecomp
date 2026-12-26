/* The Controls page of the Esc menu is the engine's (snesrecomp controls_panel.h). This file tells it what is this
 * game's own: what the buttons do, the defaults of the party rotate and the save-state list, the Field Guide's key,
 * which may be a letter in fieldguide_key.txt instead of config.ini's Action1Key, and the Confirm button, which
 * exchanges SNES A and B on top of the bindings in config.ini (src/bof_confirm.c). */
#include "bof_controls.h"

#include "bof_confirm.h"
#include "bof_fieldguide.h"
#include "bof_touch.h"
#include "desktop/sdl_compat.h"

#if SNESRECOMP_ENABLE_LUA && SNESRECOMP_SDL3
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
/* Test builds: BOF_CONTROLS_TEST plugs in a made-up controller and plays this script while the page is on screen, a word every
 * 70 ms. +N and -N press and let go controller button N (15 and 16 the triggers), kNAME and KNAME a key ("Shift+F2"), = writes every
 * row to the log, . waits, T plays the rest from a timer, for the game and its other menus. Called from pad_slot, which the page asks for with every picture. */
static Uint32 SDLCALL test_timer(void *ud, SDL_TimerID id, Uint32 ms);
static int s_timer;
static void test_run(void)
{
    static const char *at = (const char *)1;
    static SDL_Joystick *pad;
    static Uint64 next;
    char word[64], key[96], button[64];
    if (at == (const char *)1) {
        at = getenv("BOF_CONTROLS_TEST");
        if (!at) return;
        SDL_VirtualJoystickDesc d;
        SDL_INIT_INTERFACE(&d);
        d.type = SDL_JOYSTICK_TYPE_GAMEPAD;
        d.vendor_id = d.product_id = 1;
        d.naxes = SDL_GAMEPAD_AXIS_COUNT;
        d.nbuttons = 15;
        d.name = "Test pad";
        const SDL_JoystickID id = SDL_AttachVirtualJoystick(&d);
        pad = id ? SDL_OpenJoystick(id) : NULL;
        if (!pad) { fprintf(stderr, "[controls] ERROR: no test pad: %s\n", SDL_GetError()); at = NULL; return; }
        for (int a = SDL_GAMEPAD_AXIS_LEFT_TRIGGER; a <= SDL_GAMEPAD_AXIS_RIGHT_TRIGGER; a++) SDL_SetJoystickVirtualAxis(pad, a, -32768);
        next = SDL_GetTicks() + 500;
    }
    if (!at || SDL_GetTicks() < next) return;
    next = SDL_GetTicks() + 70;
    while (*at == ' ') at++;
    if (!*at) return;
    const size_t n = strcspn(at, " ");
    snprintf(word, sizeof word, "%.*s", (int)n, at);
    at += n;
    if (word[0] == '+' || word[0] == '-') {
        const int b = atoi(word + 1), down = word[0] == '+';
        if (b < 15) SDL_SetJoystickVirtualButton(pad, b, down);
        else SDL_SetJoystickVirtualAxis(pad, b == 15 ? SDL_GAMEPAD_AXIS_LEFT_TRIGGER : SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, down ? 32767 : -32768);
    } else if (word[0] == 'k' || word[0] == 'K') {
        SDL_Event e;
        const int shift = !strncmp(word + 1, "Shift+", 6);
        SDL_zero(e);
        e.type = word[0] == 'k' ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
        e.key.key = SDL_GetKeyFromName(word + 1 + (shift ? 6 : 0));
        e.key.mod = shift ? SDL_KMOD_LSHIFT : SDL_KMOD_NONE;
        e.key.scancode = SDL_GetScancodeFromKey(e.key.key, NULL);
        e.key.down = word[0] == 'k';
        SDL_PushEvent(&e);
    } else if (word[0] == 'T') {
        s_timer = 1;
        SDL_AddTimer(75, test_timer, NULL);
    } else if (word[0] == '=') {
        fprintf(stderr, "[controls]");
        for (int r = 0; r < snes_controls_panel_rows(); r++) {
            snes_controls_panel_row(r, key, sizeof key, button, sizeof button);
            fprintf(stderr, "%s%s/%s", r ? "|" : " ", key, button);
        }
        fprintf(stderr, "\n[controls] note: %s\n", snes_controls_panel_note());
        fflush(stderr);
    }
}
static Uint32 SDLCALL test_timer(void *ud, SDL_TimerID id, Uint32 ms) { (void)ud; (void)id; test_run(); return ms; }
static void test_step(void) { if (!s_timer) test_run(); }
#else
static void test_step(void) {}
#endif

static int own_key(int action) { return action == 0 ? BofFieldGuideKey() : 0; }
static int set_own_key(int action, int key) { return action == 0 && BofFieldGuideSetKey(key); }

/* [GamepadMap] Controls: 6 is SNES A, 7 is SNES B. */
static int pad_slot(int slot)
{
    test_step();
    return BofConfirmIsXbox() && (slot == 6 || slot == 7) ? 13 - slot : slot;
}

static void on_reset(void) { BofFieldGuideSetKey('m'); }   /* the letter, whatever key has it on this keyboard */

static const char *const kButtons[12] = { "A (confirm)", "B (cancel)", "X (menu)" };

const SnesControlsTitle kBofControls = {
    .button_labels = kButtons,
    .action_default = { { 0, -1 }, { SDL_SCANCODE_E, SDL_CONTROLLER_BUTTON_RIGHTSTICK + 1 }, { SDL_SCANCODE_Q, SDL_CONTROLLER_BUTTON_LEFTSTICK + 1 } },   /* as in src/bof_defx.c */
    .state_pad_default = 1000 + (1 << SDL_CONTROLLER_BUTTON_BACK) + (1 << SDL_CONTROLLER_BUTTON_RIGHTSHOULDER),   /* Select+R, as in src/main.c */
    .own_key = own_key,
    .set_own_key = set_own_key,
    .pad_slot = pad_slot,
    .reload_pad = BofConfirmReload,
    .changed = BofTouchKeysChanged,
    .on_reset = on_reset,
};
