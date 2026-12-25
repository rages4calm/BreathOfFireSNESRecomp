/* Lifetime Stats panel (M10): a full-screen page over the frozen game (snesrecomp snes_overlay_panel.h) with the
 * counts src/bof_stats.c keeps, for the save being played and for everything played with this data folder, and the
 * five enemies defeated most often (names read from the player's ROM, $8B:A000 + id*31). Opened from the in-game
 * settings (LIFETIME STATS > SHOW); A, B, Esc or Backspace closes it. Read only: it never touches the game.
 *
 * Test: BOF_STATS_PANEL_AT=<frame> opens it at that snes_frame_counter (dump it with SNESRECOMP_PANEL_SCRIPT). */
#include "bof_statspanel.h"
#include "bof_playtest.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common_rtl.h"
#include "snes_overlay_panel.h"
#include "snes_overlay_draw.h"
#include "snes_settings_menu.h"
#include "bof_stats.h"

enum { kW = 512, kH = 448 };
static uint32_t s_px[kW * kH];
static int s_id = -1, s_open, s_close;
static long s_open_at = -1;

static void enemy_name(int id, char *out, size_t cap)
{
    const uint8_t *n = RomPtr(0x8BA000u + (uint32_t)id * 31u);
    size_t k = 0;
    for (int i = 0; i < 8 && k + 1 < cap; i++) {
        const uint8_t c = n[i];
        char ch = 0;
        if (c >= 0xC1 && c <= 0xDA) ch = (char)('A' + c - 0xC1);
        else if (c >= 0x81 && c <= 0x9A) ch = (char)('A' + c - 0x81);
        else if (c >= '0' && c <= '9') ch = (char)c;
        else if (c == 0x7F || c == ' ') ch = ' ';
        else if (c == '.' || c == '-') ch = (char)c;
        if (ch) out[k++] = ch;
    }
    while (k && out[k - 1] == ' ') k--;
    out[k] = 0;
    if (!k) snprintf(out, cap, "ENEMY %02X", id);
}

static void right(int x, int y, const char *s, uint32_t col) { snes_ovl_draw_text(s_px, kW, kH, x - 16 * (int)strlen(s), y, s, col, 2); }

enum { kRows = 13 };
static void value(int row, BofStatScope scope, char *out, size_t cap)
{
    static const BofStatId kIds[kRows] = { kBofStat_Battles, kBofStat_Won, kBofStat_Fled, kBofStat_Wiped, kBofStat_Enemies,
                                           kBofStat_BiggestHit, kBofStat_BiggestTaken, kBofStat_Kos, kBofStat_Fish,
                                           kBofStat_Steps, kBofStat_Gold, kBofStat_Exp, kBofStat_Frames };
    const uint32_t v = BofStatsGet(scope, kIds[row]);
    /* Seven letters fit a column. */
    if (kIds[row] == kBofStat_Frames) {
        const uint32_t minutes = (uint32_t)(v / 60.0988 / 60);
        snprintf(out, cap, "%uH%02uM", minutes / 60, minutes % 60);
    } else if (v > 9999999) snprintf(out, cap, "%uK", v / 1000);
    else snprintf(out, cap, "%u", v);
}

static void render(void)
{
    static const char *const kLabels[kRows] = { "BATTLES", " WON", " FLED", " LOST", "ENEMIES", "BIGGEST HIT", "BIGGEST TAKEN",
                                                "KNOCK-OUTS", "FISH CAUGHT", "STEPS", "GOLD WON", "EXP WON", "PLAY TIME" };
    const uint32_t bg = 0xF0101828u, edge = 0xFFC8D0E0u, white = 0xFFFFFFFFu, dim = 0xFF98A0B0u, gold = 0xFFFFD24Du;
    snes_ovl_fill_rect(s_px, kW, kH, 0, 0, kW, kH, bg);
    snes_ovl_stroke_rect(s_px, kW, kH, 8, 8, kW - 16, kH - 16, edge);
    snes_ovl_draw_text(s_px, kW, kH, 24, 22, "LIFETIME STATS", gold, 2);
    const int in_game = BofStatsInGame();
    right(372, 50, in_game ? "THIS SAVE" : "-", dim);
    right(496, 50, "ALL", dim);
    char a[32], b[32];
    for (int r = 0; r < kRows; r++) {
        const int y = 70 + 20 * r;
        snes_ovl_draw_text(s_px, kW, kH, 24, y, kLabels[r], white, 2);
        value(r, kBofScope_Global, b, sizeof b);
        if (in_game) { value(r, kBofScope_Save, a, sizeof a); right(372, y, a, white); }
        right(496, y, b, gold);
    }
    /* The five enemies defeated most (all play). */
    snes_ovl_draw_text(s_px, kW, kH, 24, 334, "MOST DEFEATED", dim, 2);
    int used[kBofStatsEnemyIds] = { 0 };
    for (int k = 0; k < 5; k++) {
        int best = -1;
        uint32_t most = 0;
        for (int i = 0; i < kBofStatsEnemyIds; i++)
            if (!used[i] && BofStatsEnemyKills(kBofScope_Global, i) > most) { most = BofStatsEnemyKills(kBofScope_Global, i); best = i; }
        if (best < 0) { if (!k) snes_ovl_draw_text(s_px, kW, kH, 24, 356, "NONE YET", dim, 2); break; }
        used[best] = 1;
        enemy_name(best, a, sizeof a);
        const int x = k < 3 ? 24 : 272, y = 356 + 22 * (k % 3);
        snes_ovl_draw_text(s_px, kW, kH, x, y, a, white, 2);
        snprintf(b, sizeof b, "%u", most);
        right(x + 224, y, b, gold);
    }
    snes_ovl_draw_text(s_px, kW, kH, 24, kH - 34, "B: CLOSE", dim, 2);
}

static int open_requested(void)
{
    if (s_open_at >= 0 && snes_frame_counter >= s_open_at) { s_open_at = -1; return 1; }
    return 0;
}
static int is_open(void) { return !s_close; }
static void on_close(void) { s_open = 0; }
static void poll_nav(uint32_t pad, uint32_t ticks)
{
    (void)ticks;
    static uint32_t prev;
    const uint32_t press = pad & ~prev;
    prev = pad;
    if (s_open && (press & (SNES_PAD_A | SNES_PAD_B))) s_close = 1;
}
static void handle_key(int key, int repeat) { (void)repeat; if (key == 27 || key == 8) s_close = 1; }
static int image(const uint32_t **px, int *w, int *h)
{
    BofPlaytestPanelPump("lifetime stats");
    if (!s_open) { s_open = 1; s_close = 0; }
    render();
    *px = s_px; *w = kW; *h = kH;
    return 1;
}

static void show(void *ud) { (void)ud; if (s_id >= 0) { s_close = 0; snes_overlay_panel_open(s_id); } }

void BofStatsPanelOnMachineReady(void)
{
    static const SnesOverlayPanel kPanel = {
        .name = "lifetime stats", .open_requested = open_requested, .is_open = is_open, .close = on_close,
        .poll_nav = poll_nav, .handle_key = handle_key, .image = image, .after_shader = 1,
    };
    s_id = snes_overlay_panel_register(&kPanel);
    const char *e = getenv("BOF_STATS_PANEL_AT");
    if (e) s_open_at = atol(e);
    SnesSettingItem it;
    memset(&it, 0, sizeof it);
    it.kind = kSnesSetting_Action;
    it.label = "SHOW LIFETIME STATS";
    it.action = show;
    it.indent = 1;
    it.help = "A page with this save's numbers beside everything you have played, and the enemies you defeat most.";
    snes_settings_menu_add(&it);
}
