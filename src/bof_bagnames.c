/* Full item names in counted list cells, drawn by the HUD in the game's own font.
 *
 * The item cell printer $80:E177 gives a stackable item (id below $20) with a count 6 name tiles, an "x" tile
 * and a digit tile; any other item gets 8 name tiles. The original names of stackables fit in 6 letters; longer
 * ones (Definitive names: Antidote, MultiVit, Moontear) are cut to 6. Here every counted cell the game has put on
 * BG1 is found in VRAM (6 letters, then "x" over a blank top, then a digit, all from the character table
 * $81:8905: two 8x8 tiles per character, top and bottom), the item is identified as the stackable whose name
 * starts with those 6 letters, and the cell is drawn again over the game's picture: the full name followed by
 * "xN", both in the game's own glyphs and palette, packed by each glyph's inked width so they fit the cell's 64
 * pixels. A cell whose name already fits, or that cannot be identified, or that would not fit, is left alone.
 *
 * With Icons = GBA (src/bof_gbaui.c) every item, gear, spell and dragon name in a list cell gets the GBA release's icon.
 * Only while the Definitive names (BofDefxNamesOn) or those icons are on: otherwise the game's own cells are left
 * exactly as they are. Presentation only: nothing here writes guest memory, so replays, save states and netplay are untouched. The
 * cell's background is the window's solid colour 3 (the space tile $003 is a solid fill), so the game's cut name
 * is painted over cleanly. A cell covered by BG3 (a popup window) is skipped. */
#include "bof_bagnames.h"

#include <string.h>

#include "common_rtl.h"
#include "snes_overlay_draw.h"
#include "snes/ppu.h"
#include "snes/dma.h"
#include "bof_hud.h"
#include "bof_defx.h"
#include "bof_denames.h"
#include "bof_gbaui.h"
#include "bof_lang.h"
#include "bof_mouse.h"

static uint8_t rd(uint32_t a)
{
    if ((a & 0xFFFF) < 0x8000) return 0;
    const uint8 *p = RomPtr(a);
    return p ? *p : 0;
}
static uint16_t rd16(uint32_t a) { return (uint16_t)(rd(a) | rd(a + 1) << 8); }

/* Character code to its two BG1 tiles ($81:8905 + code*4: top word, bottom word); the reverse for decoding. */
enum { kCountX = 0x058 };
static uint16_t s_top[256], s_bot[256];
static int s_table_ok;
/* (top, bottom) tile pair -> character, open-addressed; the first code wins, as in a linear search. */
enum { kHash = 1024 };
static uint32_t s_key[kHash];
static int16_t s_val[kHash];
static unsigned slot_of(uint32_t key) { return (key * 2654435761u) >> 22; }
static void load_table(void)
{
    for (int c = 0; c < 256; c++) {
        s_top[c] = rd16(0x818905u + (uint32_t)c * 4) & 0x3FF;
        s_bot[c] = rd16(0x818907u + (uint32_t)c * 4) & 0x3FF;
    }
    for (int i = 0; i < kHash; i++) s_val[i] = -1;
    for (int k = 0x20; k < 0x120; k++) {
        const int c = k & 0xFF;   /* below $20 last: the accented letters of some translations */
        const uint32_t key = (uint32_t)s_top[c] << 10 | s_bot[c];
        unsigned i = slot_of(key);
        while (s_val[i] >= 0 && s_key[i] != key) i = (i + 1) & (kHash - 1);
        if (s_val[i] < 0) { s_key[i] = key; s_val[i] = (int16_t)c; }
    }
    s_table_ok = 1;
}
static int char_of(uint16_t top, uint16_t bot)
{
    const uint32_t key = (uint32_t)top << 10 | bot;
    for (unsigned i = slot_of(key); s_val[i] >= 0; i = (i + 1) & (kHash - 1))
        if (s_key[i] == key) return s_val[i];
    return -1;
}

static uint16_t map_entry(const Ppu *ppu, int layer, int col, int row)
{
    const unsigned base = PPU_bgTilemapAdr(ppu, layer);
    col &= 63; row &= 63;
    unsigned a = base + (unsigned)((row & 31) << 5) + (unsigned)(col & 31);
    if ((col & 32) && PPU_bgTilemapWider(ppu, layer)) a += 0x400;
    if ((row & 32) && PPU_bgTilemapHigher(ppu, layer)) a += PPU_bgTilemapWider(ppu, layer) ? 0x800 : 0x400;
    return ppu->vram[a & 0x7FFF];
}

/* One 8x8 4bpp tile of BG1 as colour indices. */
static int s_layer;   /* the layer being scanned: glyphs come from its character base */
static void tile_px(const Ppu *ppu, unsigned tile, uint8_t out[64])
{
    const unsigned base = PPU_bgTileAdr(ppu, s_layer) + tile * 16;
    for (int y = 0; y < 8; y++) {
        const uint16_t p01 = ppu->vram[(base + (unsigned)y) & 0x7FFF], p23 = ppu->vram[(base + 8u + (unsigned)y) & 0x7FFF];
        for (int x = 0; x < 8; x++) {
            const int b = 7 - x;
            out[y * 8 + x] = (uint8_t)(((p01 >> b) & 1) | ((p01 >> (b + 8)) & 1) << 1 | ((p23 >> b) & 1) << 2 |
                                       ((p23 >> (b + 8)) & 1) << 3);
        }
    }
}

/* A character as an 8x16 index image, with its inked columns [x0, x1). Index 3 is the background. */
typedef struct Glyph { uint8_t px[16][8]; int x0, x1; } Glyph;
static void glyph_tiles(const Ppu *ppu, unsigned top, unsigned bot, Glyph *g)
{
    uint8_t t[64], b[64];
    tile_px(ppu, top, t);
    tile_px(ppu, bot, b);
    g->x0 = 8; g->x1 = 0;
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 8; x++) {
            const uint8_t v = y < 8 ? t[y * 8 + x] : b[(y - 8) * 8 + x];
            g->px[y][x] = v;
            if (v != 3 && v != 0) { if (x < g->x0) g->x0 = x; if (x + 1 > g->x1) g->x1 = x + 1; }
        }
    if (g->x1 <= g->x0) { g->x0 = 0; g->x1 = 3; }   /* a space: 3 px */
}
static void glyph(const Ppu *ppu, int c, Glyph *g) { glyph_tiles(ppu, s_top[c], s_bot[c], g); }

/* A Definitive gear icon (a name's first character) from the art the generator read out of DE's font. */
static int icon_glyph(int c, Glyph *g)
{
    for (int i = 0; i < kBofDeIconCount; i++) {
        if (kBofDeIcons[i].code != c) continue;
        g->x0 = 8; g->x1 = 0;
        for (int y = 0; y < 16; y++)
            for (int x = 0; x < 8; x++) {
                const uint8_t v = (uint8_t)((kBofDeIcons[i].rows[y] >> (14 - 2 * x)) & 3);
                g->px[y][x] = v;
                if (v != 3 && v != 0) { if (x < g->x0) g->x0 = x; if (x + 1 > g->x1) g->x1 = x + 1; }
            }
        if (g->x1 <= g->x0) { g->x0 = 0; g->x1 = 8; }
        return 1;
    }
    return 0;
}

static uint32_t rgb(const Ppu *ppu, int pal, int idx)
{
    const uint16_t c = ppu->cgram[(pal * 16 + idx) & 0xFF];
    const uint32_t r5 = c & 31u, g5 = (c >> 5) & 31u, b5 = (c >> 10) & 31u;   /* as the host expands 5 bits */
    const uint32_t r = r5 << 3 | r5 >> 2, g = g5 << 3 | g5 >> 2, b = b5 << 3 | b5 >> 2;
    return 0xFF000000u | r << 16 | g << 8 | b;
}

/* Item names as the cell printer finds them: $81:92F2 + 4*category gives the table in bank $A7, $81:92F4 its
 * stride (items $F200/14, weapons $E200/16, armour $E800/16). Names are 8 bytes, 0-padded; shown padded with $7F. */
typedef struct NameTab { uint32_t base; unsigned stride, count; } NameTab;
static const NameTab kTabs[] = { { 0xA7F200u, 14, 0x93 }, { 0xA7E200u, 16, 0x60 }, { 0xA7E800u, 16, 0xA0 },
                                 { 0x8B900Cu, 17, 0x50 }, { 0x8B9706u, 15, 8 } };   /* spells, Ryu's dragons: only for the GBA icons */
enum { kTabCount = sizeof kTabs / sizeof *kTabs };

static void name_of(int tab, int id, uint8_t out[8])
{
    for (int k = 0; k < 8; k++) {
        const uint8_t c = rd(kTabs[tab].base + (uint32_t)id * kTabs[tab].stride + (uint32_t)k);
        out[k] = c ? c : 0x7F;
    }
}

/* Every name, read once per picture instead of once per cell: a screen of blank tiles compared each of them with all
 * 256 gear names, read from the ROM each time, and took 27 ms a frame on a phone (issue 39). Read again for each
 * picture because a switch can change the names while the game runs. `code` is a name as shown: an icon code reads
 * as the original font's glyph for it. s_first/s_next chain the gear names by their first character. */
enum { kMaxNames = 0xA0 };
static uint8_t s_name[kTabCount][kMaxNames][8];
static int16_t s_code[kTabCount][kMaxNames][8];
static int16_t s_first[256], s_next[3 * kMaxNames];
static int s_names_read;   /* 0 nothing, 1 the stackables (item ids below $20), 2 all */
static void read_names(int want)
{
    if (s_names_read >= want) return;
    s_names_read = want;
    if (want == 2) for (int i = 0; i < 256; i++) s_first[i] = -1;
    for (int t = 0; t < (want == 1 ? 1 : kTabCount); t++) {
        const int count = want == 1 ? 0x20 : (int)kTabs[t].count;
        for (int id = 0; id < count; id++) {
            uint8_t *nm = s_name[t][id];
            name_of(t, id, nm);
            for (int k = 0; k < 8; k++) s_code[t][id][k] = (int16_t)char_of(s_top[nm[k]], s_bot[nm[k]]);
            if (t == 1 || t == 2) { s_next[t * kMaxNames + id] = s_first[nm[0]]; s_first[nm[0]] = (int16_t)(t * kMaxNames + id); }
        }
    }
}

/* The name whose first `n` shown characters are `shown` (n = 6 for a counted stackable, item ids below $20 only;
 * n = 8 for a full cell). Copies it, trailing spaces cut, into out; 0 when none or several distinct names match.
 * tab, idx: the table and place it was found at (gear before an item of the same name: the B.Rang is both). */
static int find_name(const uint8_t *shown, int n, uint8_t out[9], int *tab, int *idx)
{
    int found = 0;
    const int tabs = n == 6 ? 1 : BofGbaIconsActive() ? kTabCount : 3;
    uint8_t best[8];
    read_names(n == 6 ? 1 : 2);
    for (int t = 0; t < tabs; t++) {
        const unsigned count = n == 6 ? 0x20 : kTabs[t].count;
        for (unsigned id = 0; id < count; id++) {
            const uint8_t *nm = s_name[t][id];
            int same = 1;
            for (int k = 0; k < n && same; k++) same = s_code[t][id][k] == shown[k];
            if (!same) continue;
            if (found && memcmp(nm, best, 8)) return 0;
            memcpy(best, nm, 8);
            if (!found || (*tab == 0 && (t == 1 || t == 2))) { *tab = t; *idx = (int)id; }
            found = 1;
        }
    }
    if (!found) return 0;
    int len = 8;
    while (len > 0 && best[len - 1] == 0x7F) len--;
    if (len < 2) return 0;
    memcpy(out, best, (size_t)len);
    out[len] = 0;
    return len;
}

static int s_clip_y0, s_clip_y1 = 224;   /* picture rows a redraw may touch: the stretch being scanned */
/* One canvas column, half a picture pixel wide. */
static void put_half(uint32_t *px, int stride, int w, int h, int x2, int y, uint32_t c)
{
    if (y < s_clip_y0 || y >= s_clip_y1 || x2 < 0 || y < 0 || x2 >= w || 2 * y + 1 >= h) return;
    px[2 * y * stride + x2] = px[(2 * y + 1) * stride + x2] = c;
}
static void put(uint32_t *px, int stride, int w, int h, int x, int y, uint32_t c)
{
    if (y < s_clip_y0 || y >= s_clip_y1) return;
    const int X = 2 * x, Y = 2 * y;
    if (X < 0 || Y < 0 || X + 1 >= w || Y + 1 >= h) return;
    px[Y * stride + X] = px[Y * stride + X + 1] = px[(Y + 1) * stride + X] = px[(Y + 1) * stride + X + 1] = c;
}

/* The Definitive script's long spell names: its font packs several letters into one cell (issue 43). */
const char *BofBagNamesLongSpell(const uint8_t code[8])
{
    static const struct { uint8_t code[8]; const char *name; } kLong[] = {
        { { 0xD2, 0x85, 0xDE, 0xDF, 0xE0, 0xE1, 0xE2, 0x85 }, "Rejuvenate" }, { { 0xD2, 0x81, 0x67, 0x85, 0xC4, 0x85, 0x81, 0x84 }, "RaiseDead" },
        { { 0xD2, 0x85, 0x93, 0x95, 0x92, 0x92, 0xE3, 0xE4 }, "Resurrect" },  { { 0xCC, 0x6B, 0x6C, 0x6D, 0xD0, 0x68, 0x69, 0x6A }, "LeechPower" },
        { { 0xC6, 0xDC, 0xDD, 0x82, 0x8C, 0x81, 0x93, 0x94 }, "Fireblast" },  { { 0xCC, 0x89, 0x87, 0x88, 0x94, 0x8E, 0xE5, 0xE6 }, "Lightning" },
    };
    if (!BofLangScript()) return NULL;
    for (size_t i = 0; i < sizeof kLong / sizeof kLong[0]; i++)
        if (!memcmp(code, kLong[i].code, 8)) return kLong[i].name;
    return NULL;
}

static int is_type_icon(int c)
{
    for (int i = 0; i < kBofDeIconCount; i++) if (kBofDeIcons[i].code == c) return 1;
    return 0;
}

/* A name as it is written beside a GBA icon, as character codes: without the Definitive names' own type icon, the long
 * spells spelled out. */
int BofBagNamesText(const BofBagCell *cell, uint8_t out[12])
{
    int n = 0;
    const char *full = cell->tab == 3 && cell->len == 8 ? BofBagNamesLongSpell(cell->name) : NULL;
    if (full) for (; full[n]; n++) out[n] = (uint8_t)(full[n] >= 'a' ? 0x81 + (full[n] - 'a') : 0xC1 + (full[n] - 'A'));
    else for (int k = (cell->tab == 1 || cell->tab == 2) && is_type_icon(cell->name[0]); k < cell->len; k++) out[n++] = cell->name[k];
    out[n] = 0;
    return n;
}

/* When a gear name has no room for its icon, its two-letter type goes, which the icon says already: SD, RP, HT ... at
 * the end, or in front in some translations. Cuts it from text; the new length, or n when there is none. */
int BofBagNamesDropType(const BofBagCell *cell, uint8_t *text, int n)
{
#define UPPER(c) ((c) >= 0xC1 && (c) <= 0xDA)
    if ((cell->tab != 1 && cell->tab != 2) || n < 5) return n;
    if (UPPER(text[n - 1]) && UPPER(text[n - 2]) && !UPPER(text[n - 3])) n -= text[n - 3] == '-' ? 3 : 2;
    else if (UPPER(text[0]) && UPPER(text[1]) && !UPPER(text[2])) { n -= 2; memmove(text, text + 2, (size_t)n); }
#undef UPPER
    text[n] = 0;
    return n;
}

/* Gear the Definitive hack's names give no type icon: names of eight letters had no room for one, and it drew none for
 * the boomerangs. Theirs is drawn here, in the style of its others (2bpp, 3 = background). */
static const uint16_t kBoomerang[16] = {
    0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xF55F, 0xD697, 0x5BE5, 0x6FF9, 0x6FF9, 0x9FF6, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF,
};
static int missing_icon(const BofBagCell *cell, Glyph *g)
{
    static const struct { uint8_t tab, id, code; } kMissing[] = {
        { 1, 0x03, 0x5B }, { 1, 0x23, 0xB9 }, { 1, 0x26, 0xB9 }, { 1, 0x2F, 0xBA }, { 1, 0x5D, 0 }, { 1, 0x5E, 0 }, { 1, 0x5F, 0 },
        { 2, 0x23, 0xBF }, { 2, 0x4E, 0xEA }, { 2, 0x6A, 0xE7 }, { 2, 0x78, 0xE7 },
    };
    for (size_t i = 0; i < sizeof kMissing / sizeof *kMissing; i++) {
        if (kMissing[i].tab != cell->tab || kMissing[i].id != cell->id) continue;
        if (kMissing[i].code) return icon_glyph(kMissing[i].code, g);
        for (int y = 0; y < 16; y++)
            for (int x = 0; x < 8; x++) g->px[y][x] = (uint8_t)((kBoomerang[y] >> (14 - 2 * x)) & 3);
        g->x0 = 0; g->x1 = 8;
        return 1;
    }
    return 0;
}

static uint32_t half_way(uint32_t a, uint32_t b) { return 0xFF000000u | (((a & 0xFEFEFEu) >> 1) + ((b & 0xFEFEFEu) >> 1)); }

/* Draws one cell (8 tiles, 64x16 px at screen sx, sy) again: its icon, the name packed by inked width with 1 px between
 * glyphs, and the count ("x" and digit) right-aligned when there is one. 0 when it would not fit. gba: the GBA's icon
 * (8x8 ARGB), or NULL: then the Definitive names' own, if the name has one. */
static int draw_cell(const Ppu *ppu, uint32_t *px, int stride, int w, int h, int ox, int sx, int sy, int pal,
                     const BofBagCell *cell, const uint32_t *gba)
{
    Glyph g[16];
    uint8_t text[12];
    int len = cell->len, icon = 0, n = 0;
    memcpy(text, cell->name, 9);
    if (gba) {
        len = BofBagNamesText(cell, text);
        memset(&g[0], 3, sizeof g[0]);
        g[0].x0 = 8; g[0].x1 = 0;
        for (int i = 0; i < 64; i++)
            if (gba[i]) { const int x = i & 7; if (x < g[0].x0) g[0].x0 = x; if (x + 1 > g[0].x1) g[0].x1 = x + 1; }
        icon = 1;
    } else if (icon_glyph(text[0], &g[0])) { icon = 1; len--; memmove(text, text + 1, (size_t)len + 1); }
    else icon = missing_icon(cell, &g[0]);
    int count_w = 0;
    int count_i = 0;   /* the first part of the count drawn: 1 without its "x" */
    Glyph count[2];
    if (cell->digit >= 0) {
        glyph_tiles(ppu, s_top[0x7F], kCountX, &count[0]);
        glyph(ppu, cell->digit, &count[1]);
        count_w = (count[0].x1 - count[0].x0) + 1 + (count[1].x1 - count[1].x0);
    }
    int gap = 1, squeeze = 0;
    for (;;) {
        int ink = icon ? g[0].x1 - g[0].x0 + 1 : 0;   /* a pixel more air after an icon */
        n = icon;
        for (int k = 0; k < len; k++) { glyph(ppu, text[k], &g[n]); ink += g[n].x1 - g[n].x0; n++; }
        if (ink + (n - 1) + (count_w ? 3 + count_w : 0) <= 64) { gap = 1; break; }
        if (ink + icon + (count_w ? 2 + count_w : 0) <= 64) { gap = 0; break; }
        const int shorter = gba ? BofBagNamesDropType(cell, text, len) : len;
        if (shorter == len && gba && count_w && !count_i) {   /* Antidote, Moontear, Teardrop: the bare digit */
            count_i = 1;
            count_w = count[1].x1 - count[1].x0;
            continue;
        }
        if (shorter == len) {
            if (!gba || cell->tab != 3 || len <= 8) return 0;
            squeeze = ink - (g[0].x1 - g[0].x0 + 1);   /* Rejuvenate, LeechPower: the letters' width, made to fit */
            break;
        }
        len = shorter;
    }
    const uint32_t bg = rgb(ppu, pal, 3), white = rgb(ppu, pal, 1);
    const int dim = ((white >> 16) & 255) < 0xD0 && ((white >> 8) & 255) < 0xD0;   /* an entry shown grey: cannot be used here */
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 64; x++) put(px, stride, w, h, ox + sx + x, sy + y, bg);
    int x = 0;
    if (squeeze) {
        const int at = g[0].x1 - g[0].x0 + 2, room = 2 * (64 - at);
        for (int to = 0; to < room; to++) {
            int from = to * squeeze / room, i = 1;
            while (from >= g[i].x1 - g[i].x0) { from -= g[i].x1 - g[i].x0; i++; }
            for (int y = 0; y < 16; y++) {
                const uint8_t v = g[i].px[y][g[i].x0 + from];
                if (v != 3 && v != 0) put_half(px, stride, w, h, 2 * (ox + sx + at) + to, sy + y, rgb(ppu, pal, v));
            }
        }
        n = 1;
    }
    for (int i = 0; i < n + (count_w ? 2 - count_i : 0); i++) {
        const Glyph *q = i < n ? &g[i] : &count[i - n + count_i];
        if (i == n) x = 64 - count_w;
        for (int y = 0; y < 16; y++)
            for (int gx = q->x0; gx < q->x1; gx++) {
                if (i == 0 && gba) {
                    const uint32_t c = y >= 6 && y < 14 ? gba[(y - 6) * 8 + gx] : 0;
                    if (c) put(px, stride, w, h, ox + sx + x + gx - q->x0, sy + y, dim ? half_way(c, bg) : c);
                    continue;
                }
                const uint8_t v = q->px[y][gx];
                if (v != 3 && v != 0) put(px, stride, w, h, ox + sx + x + gx - q->x0, sy + y, rgb(ppu, pal, v));
            }
        x += q->x1 - q->x0 + (i >= n ? 1 : i == 0 && icon ? 2 : gap);
    }
    return 1;
}

/* The vertical scroll each picture row of a layer is drawn with. A list that scrolls smoothly (the bag, 8 lines a
 * step) does it with HDMA into BGnVOFS ($210E/$2110/$2112), so the latched scroll the frame ends with is the value of
 * the last row only, and redrawing cells by it painted the list at rest over the moving one for the whole slide.
 * Each enabled HDMA channel aimed at the register is walked here as the hardware would (from the table start the
 * game set, repeat bit, indirect data); rows it does not reach keep the latched value. -1 for a row: not known. */
static int s_vofs[3][224];
static int s_vofs_hdma[3];

static int bus8(unsigned bank, unsigned adr, uint8_t *out)
{
    bank &= 0xFF; adr &= 0xFFFF;
    if (bank == 0x7E || bank == 0x7F) { *out = g_ram[(bank - 0x7E) << 16 | adr]; return 1; }
    if ((bank & 0x7F) < 0x40 && adr < 0x2000) { *out = g_ram[adr]; return 1; }
    if (adr >= 0x8000) { const uint8 *p = RomPtr(bank << 16 | adr); if (p) { *out = *p; return 1; } }
    return 0;
}

static void walk_vofs(const DmaChannel *ch, int L)
{
    static const uint8_t kPat[8][4] = { {0}, {0, 1}, {0, 0}, {0, 0, 1, 1}, {0, 1, 2, 3}, {0, 1, 0, 1}, {0, 0}, {0, 0, 1, 1} };
    static const uint8_t kLen[8] = { 1, 2, 2, 4, 4, 4, 2, 4 };
    const unsigned reg = 0x0E + 2u * (unsigned)L, m = ch->mode & 7;
    int lo_i = -1, hi_i = -1;   /* the unit's last two writes to the register: low, then high (a write-twice latch) */
    for (int i = 0; i < kLen[m]; i++)
        if ((unsigned)(ch->bAdr + kPat[m][i]) == reg) { lo_i = hi_i; hi_i = i; }
    if (hi_i < 0) return;
    s_vofs_hdma[L] = 1;
    int cur = -1;
    unsigned t = ch->aAdr;
    int row = 0;   /* the first unit is written in line 0's hblank: picture row 0 (line 1) is the first it moves */
    while (row < 223) {
        uint8_t n;
        if (!bus8(ch->aBank, t++, &n) || n == 0) break;
        unsigned data = 0;
        if (ch->indirect) {
            uint8_t a, b;
            if (!bus8(ch->aBank, t, &a) || !bus8(ch->aBank, t + 1, &b)) break;
            t += 2; data = a | b << 8;
        }
        const int count = (n & 0x7F) ? (n & 0x7F) : 128, rep = (n & 0x80) != 0;
        for (int k = 0; k < count && row < 223; k++) {
            if (k == 0 || rep) {
                uint8_t u[4] = { 0 };
                const unsigned bank = ch->indirect ? ch->indBank : ch->aBank;
                unsigned *src = ch->indirect ? &data : &t;
                int ok = 1;
                for (int i = 0; i < kLen[m] && ok; i++) ok = bus8(bank, (*src)++, &u[i]);
                cur = ok && lo_i >= 0 ? (u[lo_i] | u[hi_i] << 8) & 0x3FF : -1;
            }
            s_vofs[L][row++] = cur;
        }
    }
    for (; row < 224; row++) s_vofs[L][row] = cur;
}

static void load_vofs(const Ppu *ppu)
{
    for (int L = 0; L < 3; L++) {
        s_vofs_hdma[L] = 0;
        for (int y = 0; y < 224; y++) s_vofs[L][y] = ppu->vScroll[L] & 0x3FF;
    }
    if (!g_dma) return;
    for (int c = 0; c < 8; c++) {
        const DmaChannel *ch = &g_dma->channel[c];
        if (!ch->hdmaActive || ch->fromB) continue;
        for (int L = 0; L < 3; L++) walk_vofs(ch, L);
    }
}

/* The tilemap line picture row y shows, from the layer's scroll on that row; -1 when not known. */
static int map_line(int L, int y)
{
    const int v = s_vofs[L][y < 0 ? 0 : y > 223 ? 223 : y];
    return v < 0 ? -1 : (v + 1 + y) & 0x3FF;   /* row 0 of the picture shows BG line vscroll + 1 */
}

/* The stretch of picture rows being scanned, [s_band_y0, s_band_y1), all drawn with one scroll: tilemap line
 * s_band_vs + y shows on row y. A cell that reaches into the stretch is redrawn there, clipped to it (a row sliding
 * out under the window's edge). */
static int s_band_y0, s_band_y1 = 224, s_band_vs;

/* The palette the game printed a cell's text in: the one most of its inked tiles (not blank $000 or space $003) carry.
 * Not simply the first column: the game leaves blank tiles with another palette's bits behind (the equip screen's
 * slot and list cursors leave palette 2, the gold one, under a cell's first letter), and colour 3 of that palette,
 * painted as the cell's background, is a gold bar no one sees in the game. */
static int cell_pal(const Ppu *ppu, int layer, int col, int row, int n)
{
    int votes[8] = { 0 };
    for (int k = 0; k < n; k++)
        for (int r = 0; r < 2; r++) {
            const uint16_t e = map_entry(ppu, layer, col + k, row + r);
            if ((e & 0x3FF) != 0 && (e & 0x3FF) != 3) votes[(e >> 10) & 7]++;
        }
    int best = (map_entry(ppu, layer, col, row + 1) >> 10) & 7;
    for (int p = 0; p < 8; p++) if (votes[p] > votes[best]) best = p;
    return best;
}

/* A tile of a layer in front over any of the cell's 16 tiles (a popup window): leave the cell alone. In front of
 * BG2 is BG1; BG3 is checked for both (its windows open over the lists). */
static int covered(const Ppu *ppu, int layer, int sx, int sy)
{
    for (int l = 0; l < 3; l++) {
        if (l == layer || (l == 1 && layer == 0) || !(ppu->screenEnabled[0] & (1 << l))) continue;
        for (int k = 0; k < 8; k++)
            for (int r = 0; r < 2; r++) {
                const int line = map_line(l, sy + r * 8);
                if (line < 0) return 1;
                const int cx = (sx + k * 8 + (ppu->hScroll[l] & 0x3FF)) >> 3, cy = line >> 3;
                if (map_entry(ppu, l, cx, cy) & 0x3FF) return 1;
            }
    }
    return 0;
}

/* What an 8-tile list cell shows, from its (top, bottom) tile pairs: see bof_bagnames.h. */
static int match_cell(const uint16_t top[8], const uint16_t bot[8], BofBagCell *cell)
{
    uint8_t shown[8];
    int letters = 0;
    for (int k = 0; k < 8; k++) {
        const int c = char_of(top[k] & 0x3FF, bot[k] & 0x3FF);
        if (c < 0) { shown[k] = 0; if (k < 6) return 0; } else { shown[k] = (uint8_t)c; if (c != 0x7F) letters++; }
    }
    if (letters < 2 || shown[0] == 0x7F) return 0;
    cell->digit = -1;
    /* The count's "x" is its own tile ($80:E1DE writes $2058 under a blank $2003), not the letter x. */
    if ((bot[6] & 0x3FF) == kCountX && (top[6] & 0x3FF) == s_top[0x7F]) {
        cell->digit = char_of(top[7] & 0x3FF, bot[7] & 0x3FF);
        if (cell->digit < 0x30 || cell->digit > 0x39) return 0;
    }
    /* A stackable (id below $20) is printed 6 letters wide either way: with its count by $80:E167, and
     * alone, padded with two spaces, by $80:E16F (the selected-item box). */
    const int padded = cell->digit < 0 && shown[6] == 0x7F && shown[7] == 0x7F;
    int n = 0;
    if (cell->digit >= 0) n = find_name(shown, 6, cell->name, &cell->tab, &cell->id);
    else {
        if (padded) n = find_name(shown, 6, cell->name, &cell->tab, &cell->id);
        if (n <= 6) n = find_name(shown, 8, cell->name, &cell->tab, &cell->id);
    }
    cell->len = n;
    /* A translation can call an item and a spell the same (Cura), and the Definitive balance has a sword called Flame:
     * the screen says which. Where it does not, no icon. */
    if (n && cell->tab < 3 && cell->digit < 0 && BofGbaIconsActive()) {
        const int battle = (g_ram[0x0088] & 0x80) != 0;
        const char *page = BofMouseScreenName();   /* NULL on a page it does not know */
        const int spells = battle ? g_ram[0x0F01] == 0x12 : page && !strcmp(page, "magic list");
        for (int i = 0; i < (int)kTabs[3].count && (spells || (battle && g_ram[0x0F01] != 0x18)); i++)
            if (!memcmp(s_name[3][i], s_name[cell->tab][cell->id], 8)) { cell->tab = spells ? 3 : -1; cell->id = i; break; }
    }
    return n > 0;
}

void BofBagNamesNewPicture(void)
{
    if (!s_table_ok) load_table();
    s_names_read = 0;
}
int BofBagNamesCell(const uint16_t top[8], const uint16_t bot[8], BofBagCell *cell) { return match_cell(top, bot, cell); }

static int scan_layer(const Ppu *ppu, int L, uint32_t *px, int stride, int w, int h, int pillar)
{
    s_layer = L;
    const int names = BofDefxNamesOn();
    const int hs = ppu->hScroll[L] & 0x3FF, vs = s_band_vs;
    const int c0 = hs >> 3, r0 = vs >> 3;
#define AT(c, r) (map_entry(ppu, L, c0 + (c), r0 + (r)) & 0x3FF)
    int drawn = 0;
    for (int row = 0; row + 1 < 28; row++) {
        for (int col = 0; col + 8 <= 32; col++) {
            /* A cell starts after anything but a letter: the list's leading space, the menu cursor ($27E/$27F) or
             * a window border. */
            const int before = char_of(AT(col - 1, row), AT(col - 1, row + 1));
            if (before >= 0 && before != 0x7F) continue;
            uint16_t top[8], bot[8];
            for (int k = 0; k < 8; k++) { top[k] = (uint16_t)AT(col + k, row); bot[k] = (uint16_t)AT(col + k, row + 1); }
            BofBagCell cell;
            if (!match_cell(top, bot, &cell)) continue;
            const uint32_t *gba = BofGbaIcon(cell.tab, cell.id, cell.name[0]);
            if (!gba && (!names || cell.tab > 2)) continue;   /* the game's own cell is right as it is */
            const int sx = col * 8 - (hs & 7), sy = row * 8 - (vs & 7);
            if (sx < 0 || sx + 64 > 256 || sy + 16 <= s_band_y0 || sy >= s_band_y1 || covered(ppu, L, sx, sy)) continue;
            const int pal = cell_pal(ppu, L, c0 + col, r0 + row, 8);
            if (draw_cell(ppu, px, stride, w, h, pillar, sx, sy, pal, &cell, gba) ||
                (gba && names && cell.tab < 3 && draw_cell(ppu, px, stride, w, h, pillar, sx, sy, pal, &cell, NULL))) { drawn = 1; col += 7; }
        }
    }
#undef AT
    return drawn;
}

/* Gear names in running text (a chest, a battle reward, a shop): the game prints a gear name's icon code with the
 * original font's glyph for it, a thin capital. Wherever a whole Definitive gear name stands in a text layer, with no
 * letter right after it, that one glyph is painted over with the icon; the rest of the text is left as it is. */
static uint32_t layer_rgb(const Ppu *ppu, int layer, int pal, int idx)
{
    if (layer < 2) return rgb(ppu, pal, idx);
    const uint16_t c = ppu->cgram[(pal * 4 + idx) & 0xFF];   /* BG3 in mode 1: 2bpp, 4 colours a palette */
    const uint32_t r5 = c & 31u, g5 = (c >> 5) & 31u, b5 = (c >> 10) & 31u;
    return 0xFF000000u | (r5 << 3 | r5 >> 2) << 16 | (g5 << 3 | g5 >> 2) << 8 | (b5 << 3 | b5 >> 2);
}

static int paint_icons(const Ppu *ppu, int L, uint32_t *px, int stride, int w, int h, int pillar)
{
    const int hs = ppu->hScroll[L] & 0x3FF, vs = s_band_vs, c0 = hs >> 3, r0 = vs >> 3;
#define AT(c, r) (map_entry(ppu, L, c0 + (c), r0 + (r)) & 0x3FF)
    int drawn = 0;
    int icon_code[kBofDeIconCount];
    for (int i = 0; i < kBofDeIconCount; i++) icon_code[i] = char_of(s_top[kBofDeIcons[i].code], s_bot[kBofDeIcons[i].code]);
    read_names(2);
    for (int row = 0; row + 1 < 28; row++)
        for (int col = 0; col < 32; col++) {
            const int code = char_of(AT(col, row), AT(col, row + 1));
            int icon = -1;
            for (int i = 0; i < kBofDeIconCount; i++)
                if (icon_code[i] == code) { icon = i; break; }
            if (icon < 0) continue;
            int match = 0;
            const uint32_t *gba = NULL;
            const int second = char_of(AT(col + 1, row), AT(col + 1, row + 1));
            for (int e = s_first[kBofDeIcons[icon].code & 0xFF]; e >= 0 && !match; e = s_next[e]) {   /* weapons, armour */
                const uint8_t *nm = s_name[e / kMaxNames][e % kMaxNames];
                const int16_t *shown = s_code[e / kMaxNames][e % kMaxNames];
                if (shown[1] != second) continue;
                int len = 8;
                while (len > 1 && nm[len - 1] == 0x7F) len--;
                if (len < 3) continue;
                int same = 1;
                for (int k = 2; k < len && same; k++)
                    same = char_of(AT(col + k, row), AT(col + k, row + 1)) == shown[k];
                if (!same) continue;
                const int after = char_of(AT(col + len, row), AT(col + len, row + 1));
                match = !((after >= 0xC1 && after <= 0xDA) || (after >= 0x81 && after <= 0x9A));
                if (match) gba = BofGbaIcon(e / kMaxNames, e % kMaxNames, nm[0]);
            }
            if (!match) continue;
            const int sx = col * 8 - (hs & 7), sy = row * 8 - (vs & 7);
            if (sx < 0 || sx + 8 > 256 || sy + 16 <= s_band_y0 || sy >= s_band_y1) continue;
            const int pal = cell_pal(ppu, L, c0 + col, r0 + row, 3);
            const uint32_t bg = layer_rgb(ppu, L, pal, 3);
            for (int y = 0; y < 16; y++)
                for (int x = 0; x < 8; x++) {
                    if (gba) {
                        const uint32_t c = y >= 6 && y < 14 ? gba[(y - 6) * 8 + x] : 0;
                        put(px, stride, w, h, pillar + sx + x, sy + y, c ? c : bg);
                        continue;
                    }
                    const uint8_t v = (uint8_t)((kBofDeIcons[icon].rows[y] >> (14 - 2 * x)) & 3);
                    put(px, stride, w, h, pillar + sx + x, sy + y, (v == 3 || v == 0) ? bg : layer_rgb(ppu, L, pal, v));
                }
            drawn = 1;
        }
#undef AT
    return drawn;
}

int BofBagNamesDraw(uint32_t *px, int stride, int w, int h, int pillar)
{
    const Ppu *ppu = g_ppu;
    const int names = BofDefxNamesOn();
    if (!ppu || (!names && !BofGbaIconsActive()) || !BofHudPictureVisible() || (ppu->bgmode & 7) != 1) return 0;
    if (!s_table_ok) load_table();
    load_vofs(ppu);
    s_names_read = 0;
    int drawn = 0;
    /* Icons in running text first (BG1-BG3); list cells, redrawn whole, then paint over their own. Each layer is
     * scanned once per stretch of rows it shows with one scroll (one stretch unless HDMA moves it). */
    for (int pass = names ? 0 : 1; pass < 2; pass++)
        for (int L = 0; L < (pass ? 2 : 3); L++) {   /* the lists are on BG1 in the field menu and on BG2 in battle */
            if (!(ppu->screenEnabled[0] & (1 << L))) continue;
            for (int y0 = 0; y0 < 224;) {
                int y1 = y0 + 1;
                while (y1 < 224 && s_vofs[L][y1] == s_vofs[L][y0]) y1++;
                if (s_vofs[L][y0] >= 0) {
                    s_band_y0 = s_clip_y0 = y0; s_band_y1 = s_clip_y1 = y1; s_band_vs = (s_vofs[L][y0] + 1) & 0x3FF;
                    drawn |= pass ? scan_layer(ppu, L, px, stride, w, h, pillar)
                                  : paint_icons(ppu, L, px, stride, w, h, pillar);
                }
                y0 = y1;
            }
        }
    s_clip_y0 = 0; s_clip_y1 = 224;
    return drawn;
}

int BofBagNamesFullName(const uint16_t top[6], const uint16_t bot[6], uint8_t out[9])
{
    if (!BofDefxNamesOn()) return 0;
    if (!s_table_ok) load_table();
    uint8_t shown[6];
    for (int k = 0; k < 6; k++) {
        const int c = char_of(top[k] & 0x3FF, bot[k] & 0x3FF);
        if (c < 0) return 0;
        shown[k] = (uint8_t)c;
    }
    s_names_read = 0;
    int tab, idx;
    return find_name(shown, 6, out, &tab, &idx);
}
