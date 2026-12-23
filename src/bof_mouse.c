/* Mouse in the game's own menus (M17). Off by default (mouse.txt, launcher row, in-game row).
 *
 * The mouse never writes the game's cursor: poking it leaves the old highlight lit (docs/research, design-overlay
 * §4.1). Instead it presses the d-pad for the player, through the host's title_inputs hook, so the game moves its own
 * cursor, plays its own sound and redraws its own highlight, and replays and rewind record the presses like a pad's.
 *
 * Hover steps the cursor toward the item under the pointer, one press at a time, waiting for the cursor byte to
 * change before the next (the shortest way round on lists that wrap). Left click = go there, then A. Right click =
 * B. Wheel = Up/Down (Left/Right on the icon bars). It acts only on the screens in kScreens below, each found and
 * checked headlessly by RAM (tests/mouse/), and only after the mouse has really moved, so a resting pointer never
 * fights the pad. Any pad or keyboard button cancels whatever the mouse was doing.
 *
 * Screens: the menu state machine lives in direct page $0F00. In the field (no battle: $0088 bit 7 clear) $0F02 says
 * which menu is up and $0F0C its layout (the tests above kScreens). In battle ($0088 bit 7 set) $0F01 = $08 is the
 * command bar, $0C (with $0F0C = 4) the action icons after Fight, $12 the item sub-bar and $18 the item list. Geometry is in the game's
 * 256x224 picture; in widescreen the menus stay in the middle, so the pillar is subtracted.
 *
 * Tests: BOF_MOUSE_SCRIPT=<file> plays "<frame> move <x> <y>", "<frame> click", "<frame> rclick", "<frame> wheel <n>"
 * (x, y in the 256x224 picture; frame = emulated frames since start), turning the mouse on for the run.
 * BOF_MOUSE_LOG=1 logs each decision to stderr. */
#include "bof_mouse.h"
#include "bof_gbaui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common_rtl.h"
#include "host_paths.h"
#include "host_main.h"
#include "runner_input.h"
#include "snes_settings_menu.h"
#include "desktop/sdl_compat.h"

enum {
    kPadB = 0x0001, kPadUp = 0x0010, kPadDown = 0x0020, kPadLeft = 0x0040, kPadRight = 0x0080, kPadA = 0x0100,
    kHoldFrames = 2,        /* a press is held this long */
    kReleaseFrames = 2,     /* and released at least this long */
    kSettleFrames = 16,     /* a step whose cursor has not moved by then counts as refused */
    kMaxRefused = 4,        /* then the target is dropped (screen still opening, or out of reach) */
    kConfirmFrames = 10,    /* released this long after A or B before anything else */
    kClickLife = 240,       /* a click that has not reached its item by then is dropped */
    kAutoHideMs = 3000,
};

typedef struct BofMouseScreen {
    const char *name;
    int (*active)(void);
    uint16_t col_addr, row_addr, top_addr;   /* WRAM bytes; 0 = none */
    uint8_t cols, rows, row_div, wrap_h, wrap_v;
    int (*col_fn)(void);                     /* non-NULL: reads the column instead of col_addr */
    int16_t x0, y0, dx, dy, w, h;            /* cell (c, r) = x0 + dx*c, y0 + dy*r, w x h */
} BofMouseScreen;

static int in_battle(void) { return (g_ram[0x0088] & 0x80) != 0; }
/* The field menu's pages. Leaving a page with the menu button closes the whole menu at once and leaves $0F02 / $0F03 at
 * that page, so they only mean something while a window is up: $0C8A is the menu's command and $0E28 an open window,
 * and the game clears both when it closes (seen after the status, magic, equip, item and shop pages; issue 12). */
int BofMouseFieldMenuOpen(void) { return !in_battle() && (g_ram[0x0C8A] || g_ram[0x0E28]); }
/* The pages only the field menu itself has. $0C8A = 2 is a conversation, whose first frame still has the old page. */
int BofMouseMenuPageOpen(void) { return !in_battle() && g_ram[0x0C8A] && g_ram[0x0C8A] != 2; }
/* $0F0C is the layout of the open menu: $C6 the field bar, $C8/$D4 the item sub-bar, $D2 the item list, $C4 a shop. */
static int field_bar(void) { return BofMouseFieldMenuOpen() && g_ram[0x0F02] == 0x12 && g_ram[0x0F0C] != 0xC4; }   /* $12 in a shop is Buy */
static int item_bar(void) { return BofMouseFieldMenuOpen() && g_ram[0x0F02] == 0x06 && (g_ram[0x0F0C] == 0xC8 || g_ram[0x0F0C] == 0xD4); }
static int item_list(void)
{
    const uint8_t m = g_ram[0x0F02];   /* $08 Use, $0E Swap, $1C Trash: one grid */
    return BofMouseFieldMenuOpen() && g_ram[0x0F0C] == 0xD2 && (m == 0x08 || m == 0x0E || m == 0x1C);
}
static int shop_bar(void) { return BofMouseFieldMenuOpen() && g_ram[0x0F0C] == 0xC4 && g_ram[0x0F02] == 0x10 && g_ram[0x0F03] == 0x02; }
static int shop_list(void)   /* $12 Buy, $14 the second icon's list, $18 the "?" (look at an item) list */
{
    const uint8_t m = g_ram[0x0F02];
    return BofMouseFieldMenuOpen() && g_ram[0x0F0C] == 0xC4 && (m == 0x12 || m == 0x14 || m == 0x18);
}
static int sell_list(void) { return BofMouseFieldMenuOpen() && g_ram[0x0F0C] == 0xC4 && g_ram[0x0F02] == 0x16; }   /* the bag, 3 columns */
/* Party screens. $0F0C is not their layout (it keeps what the last member's sub-screen left), so they go by $0F02 and
 * $0F03: $0F03 = 2 is the first pick, with $0F02 $16 Swap, $18 ST, $20 equip, $22 magic; $0F03 = 4 the next screen. */
static int party_pick(void)
{
    const uint8_t m = g_ram[0x0F02];
    return BofMouseFieldMenuOpen() && g_ram[0x0F0C] != 0xC4 && g_ram[0x0F03] == 0x02 && (m == 0x16 || m == 0x18 || m == 0x20 || m == 0x22);
}
static int swap_pick(void) { return BofMouseFieldMenuOpen() && g_ram[0x0F02] == 0x16 && g_ram[0x0F03] == 0x04; }
static int order_pick(void) { return BofMouseFieldMenuOpen() && g_ram[0x0F02] == 0x24 && g_ram[0x0F03] == 0x02; }
static int magic_list(void) { return BofMouseMenuPageOpen() && g_ram[0x0F02] == 0x22 && g_ram[0x0F03] == 0x06; }
static int equip_list(void) { return BofMouseMenuPageOpen() && g_ram[0x0F02] == 0x20 && g_ram[0x0F03] == 0x04 && g_ram[0x0F0E] == 0x03; }
static int status_sheet(void) { return BofMouseMenuPageOpen() && g_ram[0x0F02] == 0x18 && g_ram[0x0F03] == 0x04; }
static int battle_bar(void) { return in_battle() && g_ram[0x0F01] == 0x08; }
static int battle_items(void) { return in_battle() && g_ram[0x0F01] == 0x18; }
static int battle_actions(void) { return in_battle() && g_ram[0x0F01] == 0x0C && g_ram[0x0F0C] == 0x04; }   /* after Fight */
static int battle_item_bar(void) { return in_battle() && g_ram[0x0F01] == 0x12 && g_ram[0x0F0C] == 0x03; }
/* Target pick after Fight's attack: also $0F01 = $12, but $0F0C = 0 and $0F06 = 6. Cursor $0F0A = the enemy. Enemies
 * stand where each formation puts them, so there are no cells: the wheel steps the game's own target cursor, left click
 * takes the target it shows (A), right click backs out (B). */
/* A Yes/No question in dialogue (the dragon statue's "Do you wish to tell me your story?" that saves): the text engine
 * ($0F40 direct page) waits in state $0C, and bit 7 of $0F5C is the answer, 0 Yes, 1 No (Left/Right flip it; Yes is
 * first). The box sits where the dialogue does, so no cells: the wheel flips the answer, left click takes it (A). */
static int yes_no(void) { return g_ram[0x0F40] == 0x0C; }
static int yes_no_col(void) { return g_ram[0x0F5C] >> 7; }
static int battle_target(void) { return in_battle() && g_ram[0x0F01] == 0x12 && g_ram[0x0F0C] == 0x00 && g_ram[0x0F06] == 0x06; }


static const BofMouseScreen kScreens[] = {
    { "yes/no",       yes_no,       0,      0,      0,      2,   1,   1,  1,    0, yes_no_col,  0,  0,  0,  0,  0,  0 },
    /* name           active        col     row     top     cols rows div wrapH wrapV colfn x0  y0  dx  dy   w   h */
    { "field bar",    field_bar,    0x0F04, 0,      0,      8,   1,   1,  1,    0, 0,     28, 17, 24,  0, 24, 28 },
    { "item bar",     item_bar,     0x0F04, 0,      0,      4,   1,   1,  1,    0, 0,     76, 25, 24,  0, 24, 28 },
    { "item list",    item_list,    0x0F0F, 0x0F10, 0x0F12, 3,   9,   1,  1,    0, 0,     16, 72, 72, 16, 72, 16 },
    { "shop bar",     shop_bar,     0x0F04, 0,      0,      5,   1,   1,  1,    0, 0,     20, 17, 24,  0, 24, 28 },
    { "shop list",    shop_list,    0,      0x0F10, 0,      1,   8,   1,  0,    0, 0,     16, 72,  0, 16, 112, 16 },
    { "sell list",    sell_list,    0x0F0F, 0x0F10, 0x0F12, 3,   8,   1,  1,    0, 0,     16, 72, 72, 16, 72, 16 },
    { "party pick",   party_pick,   0,      0x0F23, 0,      1,   4,   1,  0,    1, 0,      0, 64,  0, 40, 128, 40 },
    { "swap pick",    swap_pick,    0x0F22, 0x0F23, 0,      2,   4,   1,  0,    0, 0,      0, 64, 128, 40, 128, 40 },
    { "order",        order_pick,   0x0F04, 0,      0,      4,   1,   1,  0,    0, 0,     24, 150, 48,  0, 48, 40 },
    { "magic list",   magic_list,   0x0F0F, 0x0F10, 0x0F12, 3,   6,   1,  1,    0, 0,     16, 72, 72, 16, 72, 16 },
    { "status sheet", status_sheet, 0,      0,      0,      1,   1,   1,  0,    0, 0,      0,  0,  0,  0, 256, 224 },
    { "equip list",   equip_list,   0x0F0F, 0x0F10, 0x0F12, 3,   4,   1,  1,    0, 0,     16, 128, 72, 16, 72, 16 },
    { "battle bar",   battle_bar,   0x0F04, 0,      0,      6,   1,   1,  1,    0, 0,     84, 161, 24, 0, 24, 28 },
    { "battle items", battle_items, 0x0F0B, 0x0F0C, 0x0F0E, 3,   3,   3,  1,    0, 0,     16, 160, 72, 16, 72, 16 },
    { "battle acts",  battle_actions, 0x0F05, 0,    0,      4,   1,   1,  1,    0, 0,     132, 169, 24, 0, 24, 28 },
    { "battle target", battle_target, 0x0F0A, 0,    0,      16,  1,   1,  0,    0, 0,      0,  0,  0,  0,  0,  0 },
    { "battle ibar",  battle_item_bar, 0x0F07, 0,   0,      3,   1,   1,  1,    0, 0,     140, 177, 24, 0, 24, 28 },
};
enum { kScreenCount = (int)(sizeof kScreens / sizeof kScreens[0]) };

/* ---------------------------------------------------------------- state */

#ifdef __ANDROID__
static int s_on = 1;                    /* a tap on the picture is a click; the touch panel's own switch decides (TouchOverlay.java) */
#else
static int s_on;
#endif
static int s_pointer_pref;          /* pref: 0 auto-hide, 1 shown, 2 hidden */
static int s_armed, s_log;
static int s_px = -1, s_py = -1;          /* pointer in the 256x224 picture; -1 = off the picture */
static int s_moved;                       /* pointer moved since the last frame */
static int s_click_pending, s_cx, s_cy;   /* left button went down at (cx, cy) */
static int s_rclick_pending, s_wheel;     /* wheel: + = down, - = up */
static uint64_t s_last_motion_ms;
static int s_pointer_mode = -1;

static int s_screen = -1;                 /* screen seen last frame */
static int s_target = 0, s_tc, s_tr;      /* hover/click target: column, absolute row */
static int s_want_a, s_click_age;
static uint16_t s_held;                   /* button being pressed */
static int s_hold, s_release, s_settle;   /* frames left in each phase */
static int s_step_sig, s_refused, s_step_is_move, s_step_wheel;   /* wheel: the notch a step spent (+1/-1) */
static unsigned s_frame;

/* test script */
typedef struct { unsigned frame; char cmd; int a, b; } ScriptLine;
static ScriptLine *s_script;
static int s_script_count, s_script_pos;

/* ---------------------------------------------------------------- cursor geometry */

static int cur_col(const BofMouseScreen *s)
{
    if (s->col_fn) return s->col_fn();
    return s->col_addr ? g_ram[s->col_addr] : 0;
}
static int cur_row(const BofMouseScreen *s) { return s->row_addr ? g_ram[s->row_addr] / s->row_div : 0; }
static int top_row(const BofMouseScreen *s) { return s->top_addr ? g_ram[s->top_addr] / s->cols : 0; }
static int signature(const BofMouseScreen *s) { return cur_col(s) | cur_row(s) << 8 | top_row(s) << 16; }

/* A screen whose cursor bytes are out of range is not that screen (or not ready): leave it alone. */
static int sane(const BofMouseScreen *s) { return cur_col(s) < s->cols && cur_row(s) < s->rows; }

static int find_screen(void)
{
    for (int i = 0; i < kScreenCount; i++)
        if (kScreens[i].active() && sane(&kScreens[i])) return i;
    return -1;
}

/* The menu screen up now, by its kScreens name, or NULL (src/bof_menuinfo.c draws beside the same screens). */
const char *BofMouseScreenName(void)
{
    const int i = find_screen();
    return i >= 0 ? kScreens[i].name : NULL;
}

static int hit(const BofMouseScreen *s, int x, int y, int *c, int *r)
{
    if (x < 0 || y < 0) return 0;
    /* With the GBA battle UI the party bar and the actions are drawn as the GBA's command window (src/bof_gbaui.c). */
    if (s->active == battle_bar || s->active == battle_actions) {
        const int k = BofGbaUiCommandAt(s->active == battle_actions, x, y);
        if (k != -2) { if (k < 0) return 0; *c = k; *r = 0; return 1; }
    }
    for (int rr = 0; rr < s->rows; rr++)
        for (int cc = 0; cc < s->cols; cc++) {
            const int x0 = s->x0 + s->dx * cc, y0 = s->y0 + s->dy * rr;
            if (x >= x0 && x < x0 + s->w && y >= y0 && y < y0 + s->h) { *c = cc; *r = rr; return 1; }
        }
    return 0;
}

/* The press that brings the cursor one step closer to the target, or 0 if it is there. */
static uint16_t step_toward(const BofMouseScreen *s)
{
    const int c = cur_col(s), r = top_row(s) + cur_row(s);
    if (c != s_tc) {
        if (s->wrap_h) return ((s_tc - c + s->cols) % s->cols) <= s->cols / 2 ? kPadRight : kPadLeft;
        return s_tc > c ? kPadRight : kPadLeft;
    }
    if (r != s_tr) {
        if (s->wrap_v && !s->top_addr) return ((s_tr - r + s->rows) % s->rows) <= s->rows / 2 ? kPadDown : kPadUp;
        return s_tr > r ? kPadDown : kPadUp;
    }
    return 0;
}

/* ---------------------------------------------------------------- pointer */

static uint64_t now_ms(void) { return (uint64_t)SDL_GetTicks(); }

static void update_pointer_mode(void)
{
    int mode = kSnesPointer_Hidden;
    if (s_on && s_armed && !s_script) {
        if (s_pointer_pref == 1) mode = kSnesPointer_OverPicture;
        else if (s_pointer_pref == 0 && now_ms() - s_last_motion_ms < kAutoHideMs) mode = kSnesPointer_OverPicture;
    }
    if (mode != s_pointer_mode) { s_pointer_mode = mode; snesrecomp_desktop_set_pointer_mode(mode); }
}

static int to_picture(float wx, float wy, int *x, int *y)
{
    int fx, fy;
    if (!snesrecomp_desktop_pointer_to_field(wx, wy, &fx, &fy)) return 0;
    *x = fx - (snesrecomp_desktop_frame_width() - 256) / 2;
    *y = fy;
    return 1;
}

static void pointer_at(int x, int y)
{
    s_px = x; s_py = y; s_moved = 1; s_armed = 1;
    s_last_motion_ms = now_ms();
}

int BofMouseHandleEvent(const union SDL_Event *ev)
{
    if (!s_on || s_script) return 0;
    int x, y;
    switch (ev->type) {
    case SDL_MOUSEMOTION:
        if (to_picture((float)ev->motion.x, (float)ev->motion.y, &x, &y)) pointer_at(x, y);
        else { s_px = s_py = -1; s_last_motion_ms = now_ms(); }
        break;
    case SDL_MOUSEBUTTONDOWN:
        if (!s_armed) break;
        if (ev->button.button == SDL_BUTTON_LEFT && to_picture((float)ev->button.x, (float)ev->button.y, &x, &y)) {
            pointer_at(x, y);
            s_click_pending = 1; s_cx = x; s_cy = y;
        } else if (ev->button.button == SDL_BUTTON_RIGHT) {
            s_rclick_pending = 1;
        }
        break;
    case SDL_MOUSEWHEEL:
        if (!s_armed || (SDL_GetModState() & KMOD_CTRL)) break;   /* Ctrl+wheel is the host's window scale */
        if ((float)ev->wheel.y > 0) s_wheel--;
        else if ((float)ev->wheel.y < 0) s_wheel++;
        if (s_wheel > 8) s_wheel = 8;
        if (s_wheel < -8) s_wheel = -8;
        break;
    default:
        break;
    }
    return 0;
}

/* ---------------------------------------------------------------- the press machine */

static void cancel(void)
{
    s_target = 0; s_want_a = 0; s_click_pending = 0; s_rclick_pending = 0; s_wheel = 0;
    s_hold = 0; s_held = 0; s_settle = 0; s_refused = 0; s_step_wheel = 0;
}

static const char *pad_name(uint16_t b)
{
    switch (b) {
    case kPadUp: return "up"; case kPadDown: return "down"; case kPadLeft: return "left"; case kPadRight: return "right";
    case kPadA: return "A"; case kPadB: return "B"; default: return "?";
    }
}

static void press(uint16_t b, const BofMouseScreen *s, int is_move)
{
    s_held = b; s_hold = kHoldFrames; s_release = is_move ? kReleaseFrames : kConfirmFrames;
    s_step_is_move = is_move; s_step_sig = signature(s); s_settle = is_move ? kSettleFrames : 0;
    if (s_log)
        fprintf(stderr, "[mouse] f=%u %s cursor=%d,%d top=%d press %s\n", s_frame, s->name, cur_col(s), cur_row(s),
                top_row(s), pad_name(b));
}

static void run_script(void)
{
    while (s_script_pos < s_script_count && s_script[s_script_pos].frame <= s_frame) {
        const ScriptLine *l = &s_script[s_script_pos++];
        switch (l->cmd) {
        case 'm': pointer_at(l->a, l->b); break;
        case 'c': s_click_pending = 1; s_cx = s_px; s_cy = s_py; break;
        case 'r': s_rclick_pending = 1; break;
        case 'w': s_wheel += l->a; break;
        default: break;
        }
    }
}

uint32_t BofMouseTitleInputs(uint32_t human)
{
    s_frame++;
    if (!s_on) return 0;
    if (s_script) run_script();
    update_pointer_mode();
    if (!s_armed) return 0;

    if (SnesInputSeat(human, 0) & 0x0FFF) {   /* the pad or keyboard always wins */
        if (s_target || s_held || s_want_a || s_wheel) cancel();
        s_moved = 0;
        return 0;
    }
    if (s_hold > 0) { s_hold--; return SnesInputPackSeat(s_held, 0); }

    const int si = find_screen();
    if (si != s_screen) {
        if (s_log && si >= 0) fprintf(stderr, "[mouse] f=%u screen %s\n", s_frame, kScreens[si].name);
        s_screen = si;
        s_target = 0; s_want_a = 0; s_refused = 0; s_settle = 0;
    }
    if (si < 0) { s_click_pending = s_rclick_pending = 0; s_wheel = 0; s_moved = 0; s_held = 0; return 0; }
    const BofMouseScreen *s = &kScreens[si];

    int c, r;
    if (s_moved) {
        s_moved = 0;
        if (hit(s, s_px, s_py, &c, &r)) {
            const int tr = top_row(s) + r;
            if (!s_target || c != s_tc || tr != s_tr) { s_tc = c; s_tr = tr; s_target = 1; s_refused = 0; s_want_a = 0; }
        }
    }
    if (s_click_pending) {
        s_click_pending = 0;
        if (hit(s, s_cx, s_cy, &c, &r)) {
            s_tc = c; s_tr = top_row(s) + r; s_target = 1; s_refused = 0; s_want_a = 1; s_click_age = 0;
        } else if (s->w == 0 && s_cx >= 0) {   /* a screen without cells: the click takes what the cursor shows */
            s_tc = cur_col(s); s_tr = top_row(s) + cur_row(s); s_target = 1; s_refused = 0; s_want_a = 1; s_click_age = 0;
        }
    }
    if (s_want_a && ++s_click_age > kClickLife) { s_want_a = 0; s_target = 0; }

    /* Released: wait the minimum, then (after a step) for the cursor to move. */
    if (s_held) {
        if (s_release > 0) { s_release--; return 0; }
        if (s_step_is_move && s_settle > 0 && signature(s) == s_step_sig) { s_settle--; return 0; }
        if (s_step_is_move && signature(s) == s_step_sig) {
            s_wheel += s_step_wheel;   /* a refused wheel step (list still scrolling) is tried again */
            if (++s_refused >= kMaxRefused) {
                if (s_log) fprintf(stderr, "[mouse] f=%u %s: cursor did not move, target dropped\n", s_frame, s->name);
                s_target = 0; s_want_a = 0; s_wheel = 0; s_refused = 0;
            }
        } else if (s_step_is_move) {
            s_refused = 0;
        }
        s_held = 0; s_step_wheel = 0;
    }

    if (s_rclick_pending) { s_rclick_pending = 0; cancel(); press(kPadB, s, 0); return SnesInputPackSeat(s_held, 0); }
    if (s_wheel) {
        const int down = s_wheel > 0;
        s_wheel += down ? -1 : 1;
        s_target = 0; s_want_a = 0;
        const uint16_t b = s->rows == 1 ? (down ? kPadRight : kPadLeft) : (down ? kPadDown : kPadUp);
        press(b, s, 1);
        s_step_wheel = down ? 1 : -1;
        return SnesInputPackSeat(s_held, 0);
    }
    if (s_target) {
        const uint16_t b = step_toward(s);
        if (b) { press(b, s, 1); return SnesInputPackSeat(s_held, 0); }
        if (s_want_a) { s_want_a = 0; s_target = 0; press(kPadA, s, 0); return SnesInputPackSeat(s_held, 0); }
        s_target = 0;   /* there: the next motion sets a new one */
    }
    return 0;
}

/* ---------------------------------------------------------------- options */

static const char *const kOnOff[] = { "off", "on" };
static const char *const kOnOffText[] = { "OFF", "ON" };
static const char *const kPointerNames[] = { "auto", "shown", "hidden" };
static const char *const kPointerText[] = { "AUTO-HIDE", "SHOWN", "HIDDEN" };

static void write_word(const char *file, const char *word)
{
    char path[1024];
    if (!snesrecomp_exe_dir_path(file, path, sizeof path)) return;
    FILE *f = fopen(path, "wb");
    if (f) { fprintf(f, "%s\n", word); fclose(f); }
}
static int read_word(const char *file, char *out, size_t cap)
{
    char path[1024];
    out[0] = 0;
    if (!snesrecomp_exe_dir_path(file, path, sizeof path)) return 0;
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    char fmt[16];
    snprintf(fmt, sizeof fmt, "%%%ds", (int)cap - 1);
    const int ok = fscanf(f, fmt, out) == 1;
    fclose(f);
    return ok;
}

static int on_get(void *ud) { (void)ud; return s_on; }
static void on_set(void *ud, int v)
{
    (void)ud;
    s_on = v != 0;
    write_word("mouse.txt", kOnOff[s_on]);
    if (!s_on) { cancel(); s_armed = 0; }
    update_pointer_mode();
}
static int ptr_get(void *ud) { (void)ud; return s_pointer_pref; }
static void ptr_set(void *ud, int v)
{
    (void)ud;
    if (v < 0 || v > 2) return;
    s_pointer_pref = v;
    write_word("mouse_pointer.txt", kPointerNames[v]);
    update_pointer_mode();
}
static int off_dimmed(void *ud) { (void)ud; return !s_on; }

static void load_script(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "[mouse] cannot open BOF_MOUSE_SCRIPT %s\n", path); return; }
    char line[256], cmd[32];
    int cap = 0;
    while (fgets(line, sizeof line, f)) {
        unsigned frame;
        int a = 0, b = 0;
        if (sscanf(line, "%u %31s %d %d", &frame, cmd, &a, &b) < 2) continue;
        if (s_script_count == cap) {
            cap = cap ? cap * 2 : 32;
            ScriptLine *grown = (ScriptLine *)realloc(s_script, (size_t)cap * sizeof *s_script);
            if (!grown) break;
            s_script = grown;
        }
        ScriptLine *l = &s_script[s_script_count++];
        l->frame = frame; l->a = a; l->b = b;
        l->cmd = !strcmp(cmd, "move") ? 'm' : !strcmp(cmd, "click") ? 'c' : !strcmp(cmd, "rclick") ? 'r'
               : !strcmp(cmd, "wheel") ? 'w' : '?';
    }
    fclose(f);
    if (!s_script) { s_script = (ScriptLine *)calloc(1, sizeof *s_script); }
    fprintf(stderr, "[mouse] script: %d lines\n", s_script_count);
}

void BofMouseOnMachineReady(void)
{
    char word[32];
    if (read_word("mouse.txt", word, sizeof word)) s_on = !strcmp(word, "on");
    if (read_word("mouse_pointer.txt", word, sizeof word))
        for (int i = 0; i < 3; i++) if (!strcmp(word, kPointerNames[i])) s_pointer_pref = i;
    const char *e = getenv("BOF_MOUSE");
    if (e) s_on = !strcmp(e, "on");
    e = getenv("BOF_MOUSE_LOG");
    s_log = e && *e && strcmp(e, "0");
    e = getenv("BOF_MOUSE_SCRIPT");
    if (e && *e) { load_script(e); s_on = 1; }

#ifndef __ANDROID__
    SnesSettingItem it;
    memset(&it, 0, sizeof it);
    it.kind = kSnesSetting_Choice;
    it.label = "MOUSE IN MENUS";
    it.choices = kOnOffText;
    it.count = 2;
    it.get = on_get;
    it.set = on_set;
    it.help = "Point at a menu item to move the cursor there; left click picks it, right click goes back, the wheel scrolls. "
              "Starts once you move the mouse. Applies at once.";
    snes_settings_menu_add(&it);
    memset(&it, 0, sizeof it);
    it.kind = kSnesSetting_Choice;
    it.label = "MOUSE POINTER";
    it.choices = kPointerText;
    it.count = 3;
    it.get = ptr_get;
    it.set = ptr_set;
    it.indent = 1;
    it.dimmed = off_dimmed;
    it.help = "Auto-hide: shown over the picture while you move the mouse, hidden after 3 seconds. Shown: always over the "
              "picture. Hidden: never (the game's own cursor shows where you are).";
    snes_settings_menu_add(&it);
#else
    (void)on_get; (void)on_set; (void)ptr_get; (void)ptr_set; (void)off_dimmed;
    (void)kOnOffText; (void)kPointerText;
#endif
}
