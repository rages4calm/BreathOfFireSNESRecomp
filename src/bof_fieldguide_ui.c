/* M14 Field Guide: the pause panel (snes_overlay_panel.h). Three pages:
 *   MAP       the room the hero is in (its island of chunks), drawn from the recorded walk attributes: floors,
 *             walls, one-way edges; exits from the game's door table (filled once used), chests open/closed from
 *             the game's own flags, "return later" notes, the hero. On the world map: the world around the hero.
 *   WORLD     the whole world map as explored, its entrances, the hero, and the game's own place list with the
 *             places visited ($87:CE94, flags $F0+).
 *   BESTIARY  every enemy the game can field, "not yet met" until met; numbers once defeated (or at once, with
 *             BESTIARY DETAILS = ALWAYS).
 * Text goes through fg_text(), in the engine's Latin-1 font while the panel draws. Pad: L/R page, D-pad move,
 * Y zoom, B close. Keys: the Field Guide key or Escape closes. Mouse: click a page or an enemy, wheel scrolls,
 * drag pans the map.
 * Test hooks (never set in play): BOF_FG_OPEN_AT=<frame> opens the panel after that many main-loop passes; BOF_FG_PAGE=0..2 the
 * page it opens on, BOF_FG_ZOOM=1 opens a map page in the close view (pad Y; SNESRECOMP_PANEL_SCRIPT has no Y). With SNESRECOMP_PANEL_SCRIPT / SNESRECOMP_PANEL_DUMP that gives headless dumps. */
#include "bof_assist.h"
#include "bof_fieldguide.h"
#include "bof_playtest.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common_rtl.h"
#include "snes_overlay_draw.h"
#include "snes_overlay_panel.h"
#include "bof_stats.h"
#include "frame_views.h"
#include "sdl_compat.h"
#include "secondary_views.h"

extern int snes_frame_counter;

enum { kW = 512, kH = 448, kMapX = 8, kMapY = 40, kMapW = 352, kMapH = 380, kSideX = 370 };
enum { kPageMap, kPageWorld, kPageBestiary, kPages };

static uint32_t s_panel_px[kW * kH], s_win_px[kW * kH];
static uint32_t *s_px = s_panel_px;    /* the buffer being drawn: the pause panel's or the window's */
static int s_id = -1, s_open, s_request, s_page;
static int s_zoom;                       /* map pages: 0 fit, 1 close */
static int s_pan_x, s_pan_y;             /* cell offset from the hero (map pages) */
static int s_sel, s_scroll;              /* bestiary */
static uint32_t s_prev_pad, s_rep_ms;
static int s_drag, s_drag_x, s_drag_y;
static uint8_t s_mark[kFgChunks];

/* ---- colours: a dark field-guide plate, the game's own yellows for emphasis ---- */
#define C_BG      0xF20D1016u
#define C_PANEL   0xFF161B24u
#define C_LINE    0xFF2C3442u
#define C_TEXT    0xFFE8ECF2u
#define C_DIM     0xFF7D8796u
#define C_GOLD    0xFFFFD24Du
#define C_FLOOR   0xFF2E5A86u
#define C_WALL    0xFFC9D3E0u
#define C_EDGE    0xFFE8A93Cu
#define C_EXIT    0xFF5FD38Au
#define C_DOOR    0xFF5FC8FFu
#define C_HERO    0xFFFF5A4Eu
#define C_NOTE    0xFFFF9A3Cu
#define C_OPENED  0xFF6A6050u

/* Text uses the engine's proportional Latin-1 font (mixed case), set only while this panel draws (ui_image). */
static void fg_text(int x, int y, const char *s, uint32_t col) { snes_ovl_font_draw_text(s_px, kW, kH, x, y, s, col, 1); }
static void fg_text2(int x, int y, const char *s, uint32_t col) { snes_ovl_font_draw_text(s_px, kW, kH, x, y, s, col, 2); }
static int tw(const char *s) { return snes_ovl_font_text_width(s, 1); }
static void rect(int x, int y, int w, int h, uint32_t c) { snes_ovl_fill_rect(s_px, kW, kH, x, y, w, h, c); }

/* A window in the manner of the game's menus: a light bevelled rim around a deep blue plate, drawn as a 9-slice
 * from a 7x7 source built here (no image file). */
#define C_PLATE   0xFF141C3Au
static uint32_t s_rim[7 * 7];
static void window_box(int x, int y, int w, int h)
{
    if (!s_rim[0]) {
        static const char kRim[7][8] = { "abbbbba", "bcccccb", "bcdddcb", "bcd.dcb", "bcdddcb", "bcccccb", "abbbbba" };
        for (int j = 0; j < 7; j++)
            for (int i = 0; i < 7; i++) {
                const char c = kRim[j][i];
                s_rim[j * 7 + i] = c == 'a' ? 0xFF05081Au : c == 'b' ? 0xFF0A0F24u : c == 'c' ? 0xFFD8DEEAu : c == 'd' ? 0xFF6E7896u : C_PLATE;
            }
    }
    const SnesOvlNineSlice src = { s_rim, 7, 7, 7, 3, 3, 3, 3, 0 };
    snes_ovl_draw_9slice(s_px, kW, kH, x, y, w, h, &src, 1);
}
static void frame(int x, int y, int w, int h, uint32_t c) { snes_ovl_stroke_rect(s_px, kW, kH, x, y, w, h, c); }
static void clip_rect(int x, int y, int w, int h, uint32_t c)
{
    if (x < kMapX) { w -= kMapX - x; x = kMapX; }
    if (y < kMapY) { h -= kMapY - y; y = kMapY; }
    if (x + w > kMapX + kMapW) w = kMapX + kMapW - x;
    if (y + h > kMapY + kMapH) h = kMapY + kMapH - y;
    if (w > 0 && h > 0) rect(x, y, w, h, c);
}

/* ---- world-map terrain: the world's codes get their own tints (one class can be sea or mountain) ---- */
static uint32_t world_colour(int attr)
{
    /* 0 open land, 9 sea (passes only in a travel mode), 3 and 4 land that blocks on foot, 2/6 one-way edges. */
    static const uint32_t k[16] = {
        0xFF4E8A3Eu, 0xFF6A5A46u, 0xFFE8A93Cu, 0xFF7A6248u, 0xFF2F5E2Au, 0xFF6A5A46u, 0xFFE8A93Cu, 0xFF5E9A4Au,
        0xFF5E9A4Au, 0xFF1F4E8Cu, 0xFF5E9A4Au, 0xFF5E9A4Au, 0xFFB8A46Au, 0xFF5E9A4Au, 0xFF5E9A4Au, 0xFF6A5A46u,
    };
    return k[attr & 15];
}

static uint32_t room_colour(int kind, int attr)
{
    switch (BofFgClass(kind, attr)) {
    case kFgCell_Floor: return C_FLOOR;
    case kFgCell_Wall: return C_WALL;
    case kFgCell_Edge: return C_EDGE;
    case kFgCell_Switch: return C_NOTE;
    default: return 0xFF404040u;
    }
}

/* ---- the shared map view: a rectangle of sheet cells drawn at `px` pixels a cell ---- */

typedef struct View { int world; int cx0, cy0, wc, hc; int px; int ox, oy; } View;   /* cells and the pixel origin */

static int cell_seen(int world, int gx, int gy, int *attr, int *kind, int *chest)
{
    if (world) { gx &= 511; gy &= 511; }
    else if (gx < 0 || gy < 0 || gx >= 512 || gy >= 4096) return 0;
    const int c = world ? ((gy >> 4) << 5) | (gx >> 4) : ((gy >> 4) << 5) | (gx >> 4);
    if (!world && !s_mark[c]) return 0;
    if (!BofFgCellSeen(c, gx & 15, gy & 15)) return 0;
    const FgChunk *k = BofFgChunk(c);
    *attr = BofFgCellAttr(c, gx & 15, gy & 15);
    *kind = k ? k->kind : 0;
    *chest = BofFgCellChest(c, gx & 15, gy & 15);
    return 1;
}

static void cell_to_px(const View *v, int gx, int gy, int *x, int *y)
{
    *x = v->ox + (gx - v->cx0) * v->px;
    *y = v->oy + (gy - v->cy0) * v->px;
}

static void draw_cells(const View *v)
{
    for (int j = 0; j < v->hc; j++)
        for (int i = 0; i < v->wc; i++) {
            int attr, kind, chest;
            const int gx = v->cx0 + i, gy = v->cy0 + j;
            if (!cell_seen(v->world, gx, gy, &attr, &kind, &chest)) continue;
            const uint32_t col = v->world ? world_colour(attr) : room_colour(kind, attr);
            clip_rect(v->ox + i * v->px, v->oy + j * v->px, v->px, v->px, col);
        }
}

/* The fit view of the world: every panel pixel samples one cell. */
static void draw_world_fit(int ox, int oy, int size)
{
    for (int y = 0; y < size; y++)
        for (int x = 0; x < size; x++) {
            int attr, kind, chest;
            if (cell_seen(1, x * 512 / size, y * 512 / size, &attr, &kind, &chest))
                s_px[(oy + y) * kW + ox + x] = world_colour(attr);
        }
}

static void marker(int x, int y, int size, uint32_t col, int filled)
{
    if (filled) clip_rect(x - size / 2, y - size / 2, size, size, col);
    else {
        clip_rect(x - size / 2, y - size / 2, size, 1, col); clip_rect(x - size / 2, y + size / 2, size, 1, col);
        clip_rect(x - size / 2, y - size / 2, 1, size, col); clip_rect(x + size / 2, y - size / 2, 1, size + 1, col);
    }
}

static void hero(int x, int y, int r)
{
    if (x < kMapX || y < kMapY || x >= kMapX + kMapW || y >= kMapY + kMapH) return;
    snes_ovl_fill_disc(s_px, kW, kH, x, y, r + 1, 0xFF000000u);
    snes_ovl_fill_disc(s_px, kW, kH, x, y, r, C_HERO);
}

/* ---- header, footer ---- */

static const char *const kPageNames[kPages] = { "Map", "World", "Bestiary" };
static int s_tab_x[kPages], s_tab_w[kPages];

static void header(void)
{
    window_box(0, 0, kW, 32);
    fg_text(14, 10, "Field Guide", C_GOLD);
    int x = kW - 12;
    for (int p = kPages - 1; p >= 0; p--) {
        const int w = tw(kPageNames[p]) + 18;
        x -= w;
        s_tab_x[p] = x; s_tab_w[p] = w;
        if (p == s_page) rect(x, 6, w, 20, C_GOLD);
        else frame(x, 6, w, 20, 0xFF6E7896u);
        fg_text(x + 9, 10, kPageNames[p], p == s_page ? 0xFF101010u : C_DIM);
        x -= 6;
    }
}

static void footer(const char *rest)
{
    window_box(0, kH - 24, kW, 24);
    if (s_px == s_win_px) {   /* the map window takes keys only */
        fg_text(10, kH - 17, "Tab: page    Z: zoom    Arrows: move    Home: centre", C_DIM);
        return;
    }
    int x = 10;
    snes_ovl_draw_button(s_px, kW, kH, x, kH - 20, 'L', C_DIM); x += 20;
    snes_ovl_draw_button(s_px, kW, kH, x, kH - 20, 'R', C_DIM); x += 22;
    fg_text(x, kH - 17, "Page", C_DIM); x += tw("Page") + 14;
    snes_ovl_draw_button(s_px, kW, kH, x, kH - 20, 'B', SNES_OVL_COL_B); x += 22;
    fg_text(x, kH - 17, "Close", C_DIM); x += tw("Close") + 16;
    fg_text(x, kH - 17, rest, C_DIM);
}

static void side_title(int y, const char *s) { fg_text(kSideX, y - 2, s, C_GOLD); rect(kSideX, y + 10, kW - kSideX - 12, 1, 0xFF3A4670u); }
static void side_row(int y, const char *label, const char *value)
{
    fg_text(kSideX, y, label, C_DIM);
    fg_text(kW - 12 - tw(value), y, value, C_TEXT);
}
static void swatch(int y, uint32_t col, const char *label, int box)
{
    if (box) {   /* an outline, as the map draws a door not yet used (marker() clips to the map) */
        rect(kSideX, y, 8, 1, col); rect(kSideX, y + 7, 8, 1, col);
        rect(kSideX, y, 1, 8, col); rect(kSideX + 7, y, 1, 8, col);
    } else rect(kSideX, y, 8, 8, col);
    fg_text(kSideX + 14, y - 2, label, C_TEXT);
}

/* ---- MAP page ---- */

static const char *kind_word(int kind)
{
    switch (kind) { case 0: return "World map"; case 1: return "Town"; case 2: return "Indoors"; case 3: return "Dungeon"; default: return "Special"; }
}

static void draw_doors_room(const View *v, int *exits, int *used)
{
    /* The maps recorded on the island's chunks. */
    int maps[32], nm = 0;
    for (int c = 0; c < kFgChunks; c++) {
        if (!s_mark[c]) continue;
        const FgChunk *k = BofFgChunk(c);
        if (!k) continue;
        int dup = 0;
        for (int i = 0; i < nm; i++) if (maps[i] == k->map) dup = 1;
        if (!dup && nm < 32) maps[nm++] = k->map;
    }
    FgDoor doors[256];
    for (int m = 0; m < nm; m++) {
        const int n = BofFgDoors(maps[m], doors, 256);
        for (int i = 0; i < n; i++) {
            const int gx = doors[i].sx >> 4, gy = doors[i].sy >> 4;
            int attr, kind, chest;
            if (!cell_seen(0, gx, gy, &attr, &kind, &chest)) continue;
            const int u = BofFgDoorUsed(doors[i].offset) || BofFgMapEntered(doors[i].dst_map);
            (*exits)++; if (u) (*used)++;
            int x, y;
            cell_to_px(v, gx, gy, &x, &y);
            marker(x + v->px / 2, y + v->px / 2, v->px < 5 ? 5 : v->px, doors[i].dst_map == 0 ? C_EXIT : C_DOOR, u);
        }
    }
}

/* Chests of the maps on the hero's island, once their cell has been seen. */
static void draw_chests_room(const View *v, int *chests, int *opened)
{
    int maps[32], nm = 0;
    for (int c = 0; c < kFgChunks; c++) {
        const FgChunk *k = s_mark[c] ? BofFgChunk(c) : NULL;
        if (!k) continue;
        int dup = 0;
        for (int i = 0; i < nm; i++) if (maps[i] == k->map) dup = 1;
        if (!dup && nm < 32) maps[nm++] = k->map;
    }
    for (int m = 0; m < nm; m++) {
        FgChest ch[8];
        const int n = BofFgChests(maps[m], ch, 8);
        for (int i = 0; i < n; i++) {
            const int gx = ch[i].x >> 4, gy = ch[i].y >> 4;
            int attr, kind, chest;
            if (!cell_seen(0, gx, gy, &attr, &kind, &chest)) continue;
            (*chests)++; if (ch[i].opened) (*opened)++;
            int x, y;
            cell_to_px(v, gx, gy, &x, &y);
            const int s = v->px > 4 ? v->px - 2 : v->px;
            clip_rect(x + (v->px - s) / 2, y + (v->px - s) / 2, s, s, ch[i].opened ? C_OPENED : C_GOLD);
        }
    }
}

static void draw_map_page(void)
{
    unsigned hx = 0, hy = 0;
    int map = 0, kind = 0;
    if (!BofFgHere(&map, &kind, &hx, &hy)) {
        fg_text(kMapX + 16, kMapY + 16, "Nothing explored yet", C_DIM);
        footer("");
        return;
    }
    const int world = map == 0;
    char buf[64];
    window_box(kMapX - 4, kMapY - 4, kMapW + 8, kMapH + 8);
    rect(kMapX, kMapY, kMapW, kMapH, 0xFF05070Au);
    View v;
    memset(&v, 0, sizeof v);
    v.world = world;
    const int hgx = (int)((world ? hx & 0x1FFF : hx) >> 4), hgy = (int)((world ? hy & 0x1FFF : hy) >> 4);
    int island = 0;
    if (world) {
        v.px = s_zoom ? 6 : 3;
    } else {
        island = BofFgIslandOf(BofFgChunkIndex(hx, hy, 0), s_mark);
        int r0 = 256, r1 = -1, c0 = 32, c1 = -1;
        for (int c = 0; c < kFgChunks; c++) if (s_mark[c]) {
            const int r = c >> 5, col = c & 31;
            if (r < r0) r0 = r; if (r > r1) r1 = r; if (col < c0) c0 = col; if (col > c1) c1 = col;
        }
        if (island) {
            /* Fit the explored part of the island, not its whole bounding box. */
            int x0 = 1 << 30, y0 = 1 << 30, x1 = -1, y1 = -1;
            for (int gy = r0 * 16; gy < (r1 + 1) * 16; gy++)
                for (int gx = c0 * 16; gx < (c1 + 1) * 16; gx++) {
                    int a, k2, ch;
                    if (!cell_seen(0, gx, gy, &a, &k2, &ch)) continue;
                    if (gx < x0) x0 = gx; if (gx > x1) x1 = gx; if (gy < y0) y0 = gy; if (gy > y1) y1 = gy;
                }
            if (x1 < 0) { x0 = x1 = hgx; y0 = y1 = hgy; }
            const int wc = x1 - x0 + 3, hc = y1 - y0 + 3;
            int px = kMapW / wc < kMapH / hc ? kMapW / wc : kMapH / hc;
            if (px > 12) px = 12;
            if (px < 3) px = 3;
            if (s_zoom) px = px * 2 > 12 ? 12 : px * 2;
            v.px = px;
            if (wc * px <= kMapW && hc * px <= kMapH && !s_zoom) {
                v.wc = wc; v.hc = hc; v.cx0 = x0 - 1; v.cy0 = y0 - 1;
                v.ox = kMapX + (kMapW - wc * px) / 2; v.oy = kMapY + (kMapH - hc * px) / 2;
            }
        } else v.px = 6;
    }
    if (!v.wc) {   /* centred on the hero, panned */
        v.wc = kMapW / v.px + 1; v.hc = kMapH / v.px + 1;
        v.cx0 = hgx + s_pan_x - v.wc / 2; v.cy0 = hgy + s_pan_y - v.hc / 2;
        v.ox = kMapX; v.oy = kMapY;
    }
    draw_cells(&v);
    int exits = 0, used = 0, chests = 0, opened = 0;
    if (!world) {
        draw_doors_room(&v, &exits, &used);
        draw_chests_room(&v, &chests, &opened);
    } else {
        FgDoor doors[128];
        const int n = BofFgDoors(0, doors, 128);
        for (int i = 0; i < n; i++) {
            const int gx = doors[i].sx >> 4, gy = doors[i].sy >> 4;
            int attr, k2, ch;
            if (!cell_seen(1, gx, gy, &attr, &k2, &ch)) continue;
            exits++;
            const int u = BofFgMapEntered(doors[i].dst_map) || BofFgDoorUsed(doors[i].offset);
            if (u) used++;
            int dx = ((gx - v.cx0) & 511), dy = ((gy - v.cy0) & 511);
            if (dx >= v.wc || dy >= v.hc) continue;
            marker(v.ox + dx * v.px + v.px / 2, v.oy + dy * v.px + v.px / 2, v.px + 2, C_EXIT, u);
        }
    }
    /* Notes on this room. */
    int notes = 0, solved = 0;
    for (int i = 0; i < BofFgNoteCount(); i++) {
        const FgNote *n = BofFgNote(i);
        const int on = world ? n->map == 0 : s_mark[BofFgChunkIndex(n->x, n->y, 0)] != 0;
        if (!on) continue;
        notes++;
        const int ok = BofFgNoteSolved(n);
        if (ok) solved++;
        int x, y;
        cell_to_px(&v, n->x >> 4, n->y >> 4, &x, &y);
        if (x >= kMapX && y >= kMapY && x < kMapX + kMapW - 8 && y < kMapY + kMapH - 8)
            fg_text(x + v.px / 2 - 2, y + v.px / 2 - 6, ok ? "+" : "!", ok ? C_EXIT : C_NOTE);
    }
    int x, y;
    cell_to_px(&v, hgx, hgy, &x, &y);
    hero(x + v.px / 2, y + v.px / 2, v.px < 6 ? 3 : v.px / 2);

    /* Side column. */
    window_box(kSideX - 8, 36, kW - kSideX + 4, kH - 64);
    side_title(44, world ? "World map" : "This area");
    int sy = 58;
    if (!world) {
        fg_text(kSideX, sy, kind_word(kind), C_TEXT); sy += 12;
        snprintf(buf, sizeof buf, "Map %03X", map); fg_text(kSideX, sy, buf, C_DIM); sy += 18;
    } else sy += 8;
    snprintf(buf, sizeof buf, "%d/%d", used, exits); side_row(sy, world ? "Entrances" : "Exits used", buf); sy += 12;
    if (!world) { snprintf(buf, sizeof buf, "%d/%d", opened, chests); side_row(sy, "Chests opened", buf); sy += 12; }
    snprintf(buf, sizeof buf, "%d/%d", solved, notes); side_row(sy, "Blocked ways", buf); sy += 22;
    side_title(sy, "Key"); sy += 16;
    if (world) {
        swatch(sy, 0xFF4E8A3Eu, "Land", 0); sy += 12;
        swatch(sy, 0xFF1F4E8Cu, "Sea", 0); sy += 12;
        swatch(sy, 0xFF7A6248u, "Hills", 0); sy += 12;
        swatch(sy, 0xFF2F5E2Au, "Woods", 0); sy += 12;
        swatch(sy, C_EXIT, "Entrance", 1); sy += 12;
    } else {
        swatch(sy, C_FLOOR, "Floor", 0); sy += 12;
        swatch(sy, C_WALL, "Wall", 0); sy += 12;
        swatch(sy, C_EDGE, "Ledge or stair", 0); sy += 12;
        swatch(sy, C_DOOR, "Door", 1); sy += 12;
        swatch(sy, C_EXIT, "Way out", 1); sy += 12;
        swatch(sy, C_GOLD, "Chest", 0); sy += 12;
        swatch(sy, C_OPENED, "Opened", 0); sy += 12;
    }
    fg_text(kSideX + 2, sy - 2, "!", C_NOTE); fg_text(kSideX + 14, sy - 2, "Return later", C_TEXT); sy += 12;
    fg_text(kSideX + 1, sy - 2, "+", C_EXIT); fg_text(kSideX + 14, sy - 2, "Cleared", C_TEXT); sy += 12;
    snes_ovl_fill_disc(s_px, kW, kH, kSideX + 4, sy + 4, 4, C_HERO); fg_text(kSideX + 14, sy - 2, "You", C_TEXT); sy += 16;
    fg_text(kSideX, sy, "Filled in: visited", C_DIM);
    footer("D-pad: move    Y: zoom");
}

/* ---- WORLD page ---- */

static void draw_world_page(void)
{
    window_box(kMapX - 4, kMapY - 4, kMapW + 8, kMapW + 8);
    rect(kMapX, kMapY, kMapW, kMapW, 0xFF05070Au);
    int map = -1, kind = 0;
    unsigned hx = 0, hy = 0;
    BofFgHere(&map, &kind, &hx, &hy);
    (void)kind;
    hx &= 0x1FFF; hy &= 0x1FFF;
    View v;
    memset(&v, 0, sizeof v);
    v.world = 1;
    if (!s_zoom) {
        draw_world_fit(kMapX, kMapY, kMapW);
    } else {
        v.px = 2; v.wc = kMapW / 2; v.hc = kMapW / 2;
        v.cx0 = (int)(hx >> 4) + s_pan_x - v.wc / 2; v.cy0 = (int)(hy >> 4) + s_pan_y - v.hc / 2;
        v.ox = kMapX; v.oy = kMapY;
        draw_cells(&v);
    }
    FgDoor doors[128];
    const int n = BofFgDoors(0, doors, 128);
    int found = 0, visited = 0;
    unsigned labelled = 0;
    for (int i = 0; i < n; i++) {
        const int gx = doors[i].sx >> 4, gy = doors[i].sy >> 4;
        int attr, k2, ch;
        if (!cell_seen(1, gx, gy, &attr, &k2, &ch)) continue;
        found++;
        const int u = BofFgMapEntered(doors[i].dst_map) || BofFgDoorUsed(doors[i].offset);
        if (u) visited++;
        int x, y;
        if (!s_zoom) { x = kMapX + gx * kMapW / 512; y = kMapY + gy * kMapW / 512; }
        else { x = v.ox + ((gx - v.cx0) & 511) * 2; y = v.oy + ((gy - v.cy0) & 511) * 2; }
        marker(x, y, 5, C_EXIT, u);
        /* A town of the warp list, once visited: its name beside the entrance (once per town). */
        const int place = BofFgPlaceOfMap(doors[i].dst_map);
        if (place >= 0 && BofFgPlaceVisited(place) && !(labelled & (1u << place)) &&
            x >= kMapX && y >= kMapY && x < kMapX + kMapW - 40 && y < kMapY + kMapW - 12) {
            labelled |= 1u << place;
            char name[16];
            BofFgPlaceName(place, name, sizeof name);
            fg_text(x + 5, y - 5, name, 0xFF000000u);
            fg_text(x + 4, y - 6, name, C_TEXT);
        }
    }
    if (map == 0) {
        int x, y;
        if (!s_zoom) { x = kMapX + (int)(hx >> 4) * kMapW / 512; y = kMapY + (int)(hy >> 4) * kMapW / 512; }
        else { x = v.ox + v.wc; y = v.oy + v.hc; x = v.ox + ((int)(hx >> 4) - v.cx0) * 2; y = v.oy + ((int)(hy >> 4) - v.cy0) * 2; }
        hero(x, y, 3);
    }
    char buf[64];
    window_box(kSideX - 8, 36, kW - kSideX + 4, kH - 64);
    side_title(44, "Places");
    int sy = 58, nv = 0;
    for (int i = 0; i < BofFgPlaceCount(); i++) {
        char name[16];
        const int vis = BofFgPlaceVisited(i);
        if (vis) { nv++; BofFgPlaceName(i, name, sizeof name); fg_text(kSideX, sy, name, C_TEXT); }
        else fg_text(kSideX, sy, "- - -", C_LINE);
        sy += 12;
    }
    sy += 6;
    snprintf(buf, sizeof buf, "%d/%d", nv, BofFgPlaceCount()); side_row(sy, "Visited", buf); sy += 12;
    snprintf(buf, sizeof buf, "%d/%d", visited, found); side_row(sy, "Entrances", buf); sy += 18;
    fg_text(kSideX, sy, "From the game's own", C_DIM); sy += 12;
    fg_text(kSideX, sy, "warp list", C_DIM);
    fg_text(kMapX, kMapY + kMapW + 10, s_zoom ? "Close view around you" : "The whole world, as explored", C_DIM);
    footer("Y: zoom    D-pad: move");
}

/* ---- BESTIARY page ---- */

static int s_list[kFgEnemies], s_nlist;

static void build_list(void)
{
    s_nlist = 0;
    for (int id = 0; id < kFgEnemies; id++) if (BofFgEnemy(id)->used || BofFgEnemySeen(id)) s_list[s_nlist++] = id;
    if (s_sel >= s_nlist) s_sel = s_nlist - 1;
    if (s_sel < 0) s_sel = 0;
}

enum { kRows = 30, kRowH = 12, kListY = 58 };

static void draw_bestiary_page(void)
{
    build_list();
    char buf[96];
    int seen = 0, beaten = 0;
    for (int i = 0; i < s_nlist; i++) { seen += BofFgEnemySeen(s_list[i]); beaten += BofFgEnemyDefeated(s_list[i]); }
    snprintf(buf, sizeof buf, "Met %d/%d", seen, s_nlist); fg_text(14, 40, buf, C_TEXT);
    snprintf(buf, sizeof buf, "Defeated %d", beaten); fg_text(112, 40, buf, C_TEXT);
    window_box(6, 52, 206, kRows * kRowH + 10);
    if (s_sel < s_scroll) s_scroll = s_sel;
    if (s_sel >= s_scroll + kRows) s_scroll = s_sel - kRows + 1;
    for (int r = 0; r < kRows && s_scroll + r < s_nlist; r++) {
        const int i = s_scroll + r, id = s_list[i], y = kListY + r * kRowH;
        const int met = BofFgEnemySeen(id);
        if (i == s_sel) rect(10, y - 2, 192, kRowH, 0xFF2C3C74u);
        snprintf(buf, sizeof buf, "%03d", i + 1);
        fg_text(14, y - 1, buf, C_DIM);
        fg_text(44, y - 1, met ? BofFgEnemy(id)->name : "? ? ? ? ?", met ? C_TEXT : (i == s_sel ? C_DIM : C_LINE));
        if (BofFgEnemyDefeated(id)) fg_text(186, y - 1, "+", C_EXIT);
    }
    if (s_nlist > kRows) {   /* scroll bar */
        const int h = kRows * kRowH, bh = h * kRows / s_nlist, by = kListY - 2 + (h - bh) * s_scroll / (s_nlist - kRows);
        rect(204, kListY - 2, 2, h, 0xFF3A4670u); rect(204, by, 2, bh, C_DIM);
    }
    /* Detail. */
    const int dx = 228;
    window_box(dx - 10, 36, kW - dx + 6, kH - 64);
    if (!s_nlist) { footer(""); return; }
    const int id = s_list[s_sel];
    const FgEnemy *e = BofFgEnemy(id);
    const int met = BofFgEnemySeen(id), won = BofFgEnemyDefeated(id);
    snprintf(buf, sizeof buf, "No. %03d", s_sel + 1);
    fg_text(dx, 44, buf, C_DIM);
    if (!met) {
        fg_text2(dx, 60, "Not yet met", 0xFF4A5680u);
        fg_text(dx, 96, "This enemy has not crossed", C_DIM);
        fg_text(dx, 108, "your path yet.", C_DIM);
        footer("Up/Down: choose");
        return;
    }
    fg_text2(dx, 60, e->name, C_GOLD);
    int y = 92;
    const uint32_t kills = BofStatsEnemyKills(kBofScope_Save, id);
    if (won) snprintf(buf, sizeof buf, kills ? "Defeated %u time%s" : "Defeated", kills, kills == 1 ? "" : "s");
    else snprintf(buf, sizeof buf, "Met, not yet defeated");
    fg_text(dx, y, buf, won ? C_EXIT : C_NOTE); y += 20;
    if (!won && !BofFgDetailsAlways()) {
        fg_text(dx, y, "Defeat it to learn its", C_DIM); y += 12;
        fg_text(dx, y, "strength, rewards and drops.", C_DIM);
    } else {
        #define ROW(label, ...) do { fg_text(dx, y, label, C_DIM); snprintf(buf, sizeof buf, __VA_ARGS__); fg_text(dx + 96, y, buf, C_TEXT); y += 13; } while (0)
        ROW("Level", "%u", e->level);
        ROW("HP", "%u", e->hp);
        ROW("AP", "%u", e->ap);
        ROW("EXP", "%u", e->exp);
        ROW("Gold", "%u", e->gold);
        y += 8;
        char a[16], b[16];
        BofFgItemName(e->drop_common, a, sizeof a);
        BofFgItemName(e->drop_rare, b, sizeof b);
        const double p = BofAssistDropChance(e->drop_chance256) / 256.0 * 100.0;
        ROW("Drop", "%s %.1f%%", a, p * 14.0 / 16.0);
        ROW("Rare drop", "%s %.1f%%", b, p * 2.0 / 16.0);
        fg_text(dx, y, "Only the last enemy of a battle", C_DIM); y += 12;
        fg_text(dx, y, "rolls for a drop.", C_DIM); y += 18;
        #undef ROW
    }
    y = y < 300 ? 300 : y;
    fg_text(dx, y - 2, "Found", C_GOLD); rect(dx, y + 10, kW - dx - 12, 1, 0xFF3A4670u); y += 16;
    if (e->world) { fg_text(dx, y, "On the world map", C_TEXT); y += 12; }
    if (e->story) { fg_text(dx, y, "In a story battle", C_TEXT); y += 12; }
    if (e->nmaps) {
        int known = 0;
        char line[80] = "";
        for (int i = 0; i < e->nmaps; i++) {
            if (!BofFgMapEntered(e->maps[i])) continue;
            known++;
            if (strlen(line) < 30) { char t[8]; snprintf(t, sizeof t, "%s%03X", line[0] ? " " : "", e->maps[i]); strcat(line, t); }
        }
        snprintf(buf, sizeof buf, "In %d area%s (%d visited)", e->nmaps, e->nmaps == 1 ? "" : "s", known);
        fg_text(dx, y, buf, C_TEXT); y += 12;
        if (known) { snprintf(buf, sizeof buf, "Maps %s", line); fg_text(dx, y, buf, C_DIM); }
    }
    footer("Up/Down: choose    Left/Right: scroll");
}

/* ---- panel callbacks ---- */

static void draw_all(void)
{
    const SnesOvlFont *prev_font = snes_ovl_get_font();
    snes_ovl_set_font(snes_ovl_font_latin1());
    for (int i = 0; i < kW * kH; i++) s_px[i] = C_BG;
    header();
    if (s_page == kPageMap) draw_map_page();
    else if (s_page == kPageWorld) draw_world_page();
    else draw_bestiary_page();
    snes_ovl_set_font(prev_font);
}

static int ui_image(const uint32_t **px, int *w, int *h)
{
    BofPlaytestPanelPump("field guide");   /* the MARK key works over the panel (src/bof_playtest.c) */
    if (getenv("BOF_FG_LOG") && atoi(getenv("BOF_FG_LOG")) > 1) {
        int n = 0, ch = 0;
        for (int c = 0; c < kFgChunks; c++) if (BofFgChunk(c)) { ch++; for (int i = 0; i < 256; i++) n += BofFgCellSeen(c, i & 15, i >> 4); }
        fprintf(stderr, "[fg] panel: %d chunks, %d cells seen, page %d\n", ch, n, s_page);
    }
    s_px = s_panel_px;
    draw_all();
    *px = s_panel_px; *w = kW; *h = kH;
    return 1;
}

/* ---- the map window (SnesSecondaryView): its own page, zoom and pan, the panel's drawing code ---- */

static int s_win_page, s_win_zoom, s_win_pan_x, s_win_pan_y, s_win_sel, s_win_scroll, s_win_dirty = 1, s_win_age;

static void win_draw(void)
{
    /* Swap the panel's view state for the window's, draw, swap back. */
    const int page = s_page, zoom = s_zoom, px = s_pan_x, py = s_pan_y, sel = s_sel, scroll = s_scroll;
    s_page = s_win_page; s_zoom = s_win_zoom; s_pan_x = s_win_pan_x; s_pan_y = s_win_pan_y; s_sel = s_win_sel; s_scroll = s_win_scroll;
    s_px = s_win_px;
    draw_all();
    s_px = s_panel_px;
    s_win_sel = s_sel; s_win_scroll = s_scroll;
    s_page = page; s_zoom = zoom; s_pan_x = px; s_pan_y = py; s_sel = sel; s_scroll = scroll;
}

static void win_event(unsigned index, const union SDL_Event *ev)
{
    (void)index;
    if (ev->type != SDL_KEYDOWN) return;
    const int k = (int)SNESRECOMP_SDL_EVENT_KEY(*ev);
    if (k == SDLK_TAB) s_win_page = (s_win_page + 1) % kPages;
    else if (k == SDLK_z || k == SDLK_y) s_win_zoom ^= 1;
    else if (k == SDLK_LEFT) { if (s_win_page == kPageBestiary) s_win_sel -= kRows; else s_win_pan_x -= 4; }
    else if (k == SDLK_RIGHT) { if (s_win_page == kPageBestiary) s_win_sel += kRows; else s_win_pan_x += 4; }
    else if (k == SDLK_UP) { if (s_win_page == kPageBestiary) s_win_sel--; else s_win_pan_y -= 4; }
    else if (k == SDLK_DOWN) { if (s_win_page == kPageBestiary) s_win_sel++; else s_win_pan_y += 4; }
    else if (k == SDLK_HOME) s_win_pan_x = s_win_pan_y = 0;
    else return;
    if (s_win_sel < 0) s_win_sel = 0;
    s_win_dirty = 1;
}

int BofFgSecondaryView(const uint8_t *field, int width, int height, unsigned index,
                       int dw, int dh, SnesSecondaryView *out)
{
    (void)field; (void)width; (void)height;
    if (index != 0 || !BofFgWindowOn()) return 0;
    out->title = "Breath of Fire - Field Guide";
    out->initial_width = kW; out->initial_height = kH;
    out->flags = kSnesSecondaryView_NoArrange | kSnesSecondaryView_PresentFrozen;
    out->handle_event = win_event;
    if (dw <= 0 || dh <= 0) return 1;
    /* Redraw about four times a second (the record changes as you walk), or at once after a key. */
    if (s_win_dirty || ++s_win_age >= 15) { win_draw(); s_win_dirty = 0; s_win_age = 0; }
    static int dumped;
    const char *dump = getenv("BOF_FG_WINDOW_DUMP");   /* test: write the window's picture once, after N calls */
    static int calls;
    if (dump && !dumped && ++calls >= (getenv("BOF_FG_WINDOW_DUMP_AT") ? atoi(getenv("BOF_FG_WINDOW_DUMP_AT")) : 60)) {
        FILE *f = fopen(dump, "wb");
        if (f) {
            fprintf(f, "P6\n%d %d\n255\n", kW, kH);
            for (int i = 0; i < kW * kH; i++) { const uint32_t c = s_win_px[i]; fputc((int)(c >> 16) & 255, f); fputc((int)(c >> 8) & 255, f); fputc((int)c & 255, f); }
            fclose(f);
            fprintf(stderr, "[fg] window picture written (%dx%d drawable)\n", dw, dh);
        }
        dumped = 1;
    }
    out->view.surface.pixels = s_win_px;
    out->view.surface.pitch = kW * 4;
    out->view.surface.width = kW; out->view.surface.height = kH;
    out->view.source = (SnesViewRect){ 0, 0, kW, kH };
    /* Largest whole-number scale that fits (crisp pixels), else fit, centred. */
    int sc = dw / kW < dh / kH ? dw / kW : dh / kH;
    int w = sc >= 1 ? kW * sc : dw, h = sc >= 1 ? kH * sc : dw * kH / kW;
    if (sc < 1 && h > dh) { h = dh; w = dh * kW / kH; }
    out->view.destination = (SnesViewRect){ (dw - w) / 2, (dh - h) / 2, w, h };
    return 1;
}

static int ui_requested(void)
{
    static int open_at = -2, iterations;
    if (open_at == -2) open_at = getenv("BOF_FG_OPEN_AT") ? atoi(getenv("BOF_FG_OPEN_AT")) : -1;
    if (open_at >= 0 && ++iterations >= open_at && BofStatsInGame()) { open_at = -1; s_request = 1; }
    if (!s_request) return 0;
    s_request = 0;
    s_open = 1;
    static int first = 1;
    if (first && getenv("BOF_FG_PAGE")) s_page = atoi(getenv("BOF_FG_PAGE")) % kPages;
    if (first && getenv("BOF_FG_ZOOM")) s_zoom = atoi(getenv("BOF_FG_ZOOM")) != 0;
    first = 0;
    s_pan_x = s_pan_y = 0;
    build_list();   /* the bestiary opens on the last enemy met, not on a row of question marks */
    if (s_nlist && !BofFgEnemySeen(s_list[s_sel]))
        for (int i = 0; i < s_nlist; i++) if (BofFgEnemySeen(s_list[i])) s_sel = i;
    if (s_sel < s_scroll || s_sel >= s_scroll + kRows) s_scroll = s_sel - kRows / 2 < 0 ? 0 : s_sel - kRows / 2;
    s_prev_pad = ~0u;   /* buttons held as it opens do nothing */
    return 1;
}
static int ui_is_open(void) { return s_open; }
int BofFgUiIsOpen(void) { return s_open; }
static void ui_close(void) { s_open = 0; s_drag = 0; }

static void page(int d) { s_page = (s_page + kPages + d) % kPages; s_pan_x = s_pan_y = 0; s_zoom = 0; }

static void move(int dx, int dy)
{
    if (s_page == kPageBestiary) {
        if (dy) { s_sel += dy; if (s_sel < 0) s_sel = 0; if (s_sel >= s_nlist) s_sel = s_nlist - 1; }
        if (dx) { s_sel += dx * kRows; if (s_sel < 0) s_sel = 0; if (s_sel >= s_nlist) s_sel = s_nlist - 1; }
        return;
    }
    const int step = s_page == kPageWorld ? 16 : 4;
    s_pan_x += dx * step; s_pan_y += dy * step;
}

static void ui_nav(uint32_t pad, uint32_t ms)
{
    if (s_prev_pad == ~0u) { s_prev_pad = pad; s_rep_ms = ms; return; }
    const uint32_t pressed = pad & ~s_prev_pad;
    const uint32_t dirs = SNES_PAD_UP | SNES_PAD_DOWN | SNES_PAD_LEFT | SNES_PAD_RIGHT;
    uint32_t act = pressed;
    if (pad & dirs) {
        if (pressed & dirs) s_rep_ms = ms + SNES_OVL_REPEAT_DELAY;
        else if (ms >= s_rep_ms) { act |= pad & dirs; s_rep_ms = ms + SNES_OVL_REPEAT_RATE; }
    }
    s_prev_pad = pad;
    if (act & SNES_PAD_B) { s_open = 0; return; }
    if (act & SNES_PAD_L) page(-1);
    if (act & SNES_PAD_R) page(1);
    if (act & SNES_PAD_Y) { s_zoom = !s_zoom; s_pan_x = s_pan_y = 0; }
    if (act & SNES_PAD_UP) move(0, -1);
    if (act & SNES_PAD_DOWN) move(0, 1);
    if (act & SNES_PAD_LEFT) move(-1, 0);
    if (act & SNES_PAD_RIGHT) move(1, 0);
}

static void ui_key(int key, int repeat)
{
    (void)repeat;
    if (key == 27 || key == 8 || key == 'm' || key == 'n' || key == 'g' || key == 'j' || key == 'k') s_open = 0;
    else if (key == '\t') page(1);
}

static void ui_mouse(const SnesOverlayMouse *m)
{
    if (!m->inside) { s_drag = 0; return; }
    if (m->event == kSnesOverlayMouse_Down && m->button == 1) {
        if (m->y < 30) {
            for (int p = 0; p < kPages; p++)
                if (m->x >= s_tab_x[p] && m->x < s_tab_x[p] + s_tab_w[p]) { if (p != s_page) page(p - s_page); return; }
            return;
        }
        if (s_page == kPageBestiary && m->x < 210 && m->y >= kListY - 2) {
            const int r = (m->y - kListY + 2) / kRowH;
            if (r >= 0 && r < kRows && s_scroll + r < s_nlist) s_sel = s_scroll + r;
            return;
        }
        if (s_page != kPageBestiary && m->x >= kMapX && m->x < kMapX + kMapW && m->y >= kMapY && m->y < kMapY + kMapH) {
            if (m->clicks >= 2) { s_zoom = !s_zoom; s_pan_x = s_pan_y = 0; return; }
            s_drag = 1; s_drag_x = m->x; s_drag_y = m->y;
        }
    } else if (m->event == kSnesOverlayMouse_Up) {
        s_drag = 0;
    } else if (m->event == kSnesOverlayMouse_Move && s_drag && (m->buttons & 1)) {
        const int cell = s_page == kPageWorld ? 2 : 6;
        const int dx = (s_drag_x - m->x) / cell, dy = (s_drag_y - m->y) / cell;
        if (dx || dy) { s_pan_x += dx; s_pan_y += dy; s_drag_x -= dx * cell; s_drag_y -= dy * cell; }
    } else if (m->event == kSnesOverlayMouse_Wheel) {
        if (s_page == kPageBestiary) move(0, -m->wheel_y * 3);
        else if (m->wheel_y > 0) s_zoom = 1;
        else if (m->wheel_y < 0) s_zoom = 0;
    }
}

void BofFgUiRequestOpen(void) { s_request = 1; }
void BofFgUiRequestMap(void)
{
    int map = 0, kind = 0;
    unsigned x, y;
    const int page = BofFgHere(&map, &kind, &x, &y) && map == 0 ? kPageWorld : kPageMap;
    if (s_page != page) { s_page = page; s_zoom = 0; }
    s_request = 1;
}

void BofFgUiRegister(void)
{
    SnesOverlayPanel p;
    memset(&p, 0, sizeof p);
    p.name = "field guide";
    p.open_requested = ui_requested;
    p.is_open = ui_is_open;
    p.close = ui_close;
    p.poll_nav = ui_nav;
    p.handle_key = ui_key;
    p.handle_mouse = ui_mouse;
    p.image = ui_image;
    s_id = snes_overlay_panel_register(&p);
    if (s_id < 0) fprintf(stderr, "[fg] the Field Guide panel could not be registered\n");
}

/* Test hook, BOF_FG_PUSH_KEYS="<frame>:<key>[:w],...": at that real frame, pushes a key press and release into
 * SDL's queue, so it takes the same path as a real key (the host's poll -> handle_event, or the map window's
 * handler with :w). <key> is a letter, "tab", "esc" or "down". */
void BofFgUiTestFrame(void)
{
    static const char *spec;
    static int init;
    if (!init) { init = 1; spec = getenv("BOF_FG_PUSH_KEYS"); }
    if (!spec || !*spec) return;
    int frame = 0, n = 0;
    char key[16] = "", target = 0;
    if (sscanf(spec, "%d:%15[a-z]%n", &frame, key, &n) < 2) { spec = NULL; return; }
    if (spec[n] == ':') { target = spec[n + 1]; n += 2; }
    if (snes_frame_counter < frame) return;
    spec += n;
    if (*spec == ',') spec++;
    const int code = !strcmp(key, "tab") ? SDLK_TAB : !strcmp(key, "esc") ? SDLK_ESCAPE : !strcmp(key, "down") ? SDLK_DOWN : key[0];
    const uint32_t win = target == 'w' ? SnesSecondaryViewWindowID(0) : 0;
    for (int up = 0; up < 2; up++) {
        SDL_Event ev;
        memset(&ev, 0, sizeof ev);
        ev.type = up ? SDL_KEYUP : SDL_KEYDOWN;
        ev.key.windowID = win;
#if SNESRECOMP_SDL3
        ev.key.key = (SDL_Keycode)code;
        ev.key.down = !up;
#else
        ev.key.keysym.sym = (SDL_Keycode)code;
        ev.key.state = up ? SDL_RELEASED : SDL_PRESSED;
#endif
        SDL_PushEvent(&ev);
    }
    fprintf(stderr, "[fg] test key '%s' pushed%s at frame %d\n", key, target == 'w' ? " to the map window" : "", snes_frame_counter);
}
