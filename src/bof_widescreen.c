/* Widescreen for the field and the world map.
 *
 * The PPU draws a field wider than 256 columns (native_widescreen); what the
 * side areas show comes from the game's own map data, never from guesses.
 *
 * How Breath of Fire stores its maps (traced 2026-12-16 from the column and
 * row builders at $82:94DD / $82:967B and verified cell for cell against the
 * VRAM the game streamed in 58 playtest marks):
 *
 *   sheet    every field map lives on ONE sheet: $7E:8000 is a byte grid of
 *            chunk numbers, 32 per row (8192 px wide), indexed
 *            (y >> 8) * 32 + ((x >> 8) & 31). A chunk is 256x256 px.
 *            The world map is rows 0-31 and wraps ($C8E = 0: x and y & $1FFF,
 *            index & $3FF). Towns, houses and dungeons are islands of
 *            non-zero chunks further down, separated by chunk 0 (void).
 *   layer    a layer is described by a direct page: $0CC0 for BG1, $0D20 for
 *            BG2 (present when the word $0D20 is non-zero). Camera x = D+6,
 *            y = D+9. Long pointers: [D+$40] chunk -> 64 block bytes (plus flag
 *            bitplanes at +[D+$4C] and +[D+$4E]), [D+$43] block*4 + quadrant ->
 *            metatile low byte (bit 8 from $7E:C000), [D+$46] metatile*8 +
 *            sub-tile -> BG entry, OR [D+$3C].
 *   chests   metatile 1 in houses and dungeons ($C90 = 2, 3) is a chest
 *            ($80:CFC5): the map's chest list at $8A:A000 gives closed (1)
 *            or opened (2) from the flags at $7E:5400.
 *
 * The game never clamps its camera and keeps no room bounds: a room is just
 * the island of chunks it sits on, surrounded by void. So the side areas show
 * the island the native picture shows and nothing past it, as void (black,
 * the game's own look past a wall). Without that, 1.5x zoom would show the
 * neighbouring room on the sheet (FFMQ's neighbouring-interiors bug).
 *
 * The world map's BG2 is the sea, a 32 px repeating pattern, not map data: it
 * is folded (WsShadowSetPeriodicFold).
 *
 * Every frame is proven before it is widened: sampled native BG1 cells must
 * equal what the resolver makes of them. Menus (drawn into BG1), battles,
 * fades and room changes then stay 4:3. Frames run-ahead hides draw no pixels
 * and are skipped, so they never reset the proof.
 *
 * Nothing here writes WRAM, the CPU, or PPU registers the game sees: 4:3 is
 * bit-identical, and so is the game itself at any width. */
#include "bof_widescreen.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "beam_frame_driver.h"
#include "common_rtl.h"
#include "config.h"
#include "host_main.h"
#include "host_paths.h"
#include "snes/ppu.h"
#include "snes/snes.h"
#include "snes/ws_guard.h"
#include "snes/ws_shadow.h"
#include "widescreen_mod.h"
#include "mod_hook.h"
#include "display_aspect.h"
#include "blur_borders.h"
#include "snes_settings_menu.h"
#include "bof_motion.h"
#include "bof_wave.h"
#include "bof_flash.h"
#include "bof_fieldguide.h"
#include <SDL3/SDL.h>

extern int snes_frame_counter;

enum {
    kBias = 0x20000,       /* world origin offset: a multiple of the world map's 8192 */
    kObserveLine = 1,      /* observer line 1 = row 0: BoF draws from the first line */
    kProofCells = 40,
    kProofStart = 6,       /* misses allowed to start a run (event patches, chest lids) */
    kProofKeep = 12,       /* and to keep one going */
};

static int s_aspect = SNES_WIDESCREEN_FIT;
static int s_log = -1;
static int s_prim;   /* the map is on BG2 but uses the game's first-layer data ($0CC0) */
static int s_battle;   /* the last drawn frame was a battle (decided after it was drawn) */

/* ---- settings --------------------------------------------------------------- */

static const char *const kAspectNames[4] = {"fit", "16:9", "21:9", "32:9"};

static int ParseAspect(const char *s)
{
    for (int i = 0; i < 4; i++)
        if (!_stricmp(s, kAspectNames[i])) return i;
    return -1;
}

void BofWideAfterConfig(void)
{
    char path[1100], word[32] = "";
    if (snesrecomp_exe_dir_path("widescreen.txt", path, sizeof path)) {
        FILE *f = fopen(path, "r");
        if (f) {
            if (fscanf(f, "%31s", word) == 1 && ParseAspect(word) >= 0) s_aspect = ParseAspect(word);
            fclose(f);
        }
    }
    /* Test overrides; never saved. */
    const char *e = getenv("BOF_WS");
    if (e && *e) g_config.widescreen = e[0] != '0';
    e = getenv("BOF_WS_ASPECT");
    if (e && ParseAspect(e) >= 0) s_aspect = ParseAspect(e);
}

static void ModGet(void *context, SnesWidescreenSettings *out)
{
    (void)context;
    out->enabled = g_config.widescreen;
    out->aspect = s_aspect;
    out->hud_anchored = 0;
}

static int ModApply(void *context, const SnesWidescreenSettings *settings)
{
    (void)context;
    g_config.widescreen = settings->enabled != 0;
    if (settings->aspect >= 0 && settings->aspect < 4) s_aspect = settings->aspect;
    return 1;
}

static int ModSave(void *context)
{
    (void)context;
    snesrecomp_desktop_set_widescreen(g_config.widescreen);
    char path[1100];
    if (!snesrecomp_exe_dir_path("widescreen.txt", path, sizeof path)) return 0;
    FILE *f = fopen(path, "w");
    if (!f) return 0;
    fprintf(f, "%s\n", kAspectNames[s_aspect]);
    return fclose(f) == 0;
}

static const char *ModError(void *context)
{
    (void)context;
    return "Unable to save the widescreen setting";
}

const struct SnesWidescreenMod *BofWideMod(void)
{
    static const SnesWidescreenMod mod = {
        .package_id = "bof", .feature_id = "widescreen", .context = NULL,
        .hud_option = 0, .get = ModGet, .apply = ModApply, .save = ModSave,
        .last_error = ModError,
    };
    return &mod;
}

void BofWidePrepareFrame(int drawable_w, int drawable_h, int *frame_w, int *frame_h)
{
    *frame_h = 224;
    if (!g_config.widescreen) { *frame_w = 256; return; }
    static const double kRatio[4] = {0, 16.0 / 9.0, 21.0 / 9.0, 32.0 / 9.0};
    double ratio = kRatio[s_aspect];
    if (s_aspect == SNES_WIDESCREEN_FIT)
        ratio = drawable_w > 0 && drawable_h > 0 ? (double)drawable_w / drawable_h : 4.0 / 3.0;
    if (ratio > 32.0 / 9.0) ratio = 32.0 / 9.0;
    if (ratio < 4.0 / 3.0) ratio = 4.0 / 3.0;
    const SnesDisplayFrame f = SnesDisplayAspect_ComputeAdaptiveFrame(
        256, 224, kPpuMaxFrameWidth, ratio, SnesDisplayAspect_Clamp(g_config.display_aspect));
    *frame_w = f.width;
}

/* ---- the map resolver --------------------------------------------------------- */

/* A side-effect-free bus read: WRAM or ROM. Anything else reads 0. */
static uint8_t Rd(uint32_t a)
{
    const uint8_t bank = (uint8_t)(a >> 16);
    const uint16_t lo = (uint16_t)a;
    if (bank == 0x7E || bank == 0x7F) return g_ram[a & 0x1FFFF];
    if ((bank & 0x7F) < 0x40 && lo < 0x2000) return g_ram[lo];
    if (lo >= 0x8000) { const uint8 *p = RomPtr(a); return p ? *p : 0; }
    return 0;
}
static uint16_t Rd16(uint32_t a) { return (uint16_t)(Rd(a) | Rd((a & 0xFF0000) | (uint16_t)(a + 1)) << 8); }
static uint32_t Rd24(uint32_t a) { return Rd16(a) | (uint32_t)Rd(a + 2) << 16; }
/* [ptr],Y: the long pointer's bank with the 16-bit offset wrapping in it. */
static uint16_t Ind16(uint32_t ptr, uint16_t y) { return Rd16((ptr & 0xFF0000) | (uint16_t)(ptr + y)); }
static uint16_t W(uint32_t a) { return (uint16_t)(g_ram[a] | g_ram[a + 1] << 8); }

static int WorldMap(void) { return W(0x0C8E) == 0; }

/* $80:CFC5 for metatile 1 at metatile position (mx, my): 8 (closed chest,
 * metatile 1) or $10 (opened, metatile 2). */
static uint16_t Chest(unsigned mx, unsigned my)
{
    const uint16_t ptr = Rd16(0x8AA000 + (uint32_t)W(0x0C8E) * 2);
    if (!ptr) return 8;
    uint16_t x = ptr;
    uint16_t count = Rd16(0x8A9FFF + x) & 0xFF00;
    x++;
    for (int guard = 0; guard < 512; guard++) {
        const uint16_t word0 = Rd16(0x8AA000 + x);
        if ((word0 & 0xFFF0) == mx) {
            x += 2;
            if ((Rd16(0x8AA000 + x) & 0xFFF0) == my) {
                const uint8_t flags = Rd(0x7E5400 + (count >> 8));
                return (flags & Rd(0x819AC2 + (count & 7))) ? 0x10 : 8;
            }
        } else {
            x += 2;
        }
        if (word0 & 1) return 8;
        x += 4;
        count++;
        if (count & 8) return 0x10;
    }
    return 8;
}

/* The chunk number at sheet pixel (x, y), as the builder indexes it. One is not what belongs there: the burning
 * Drogen of the opening has chunk $8F in its west, whose left half is a strip of another place's forest with a black
 * gap under it. The original's camera stays right of it (x >= 520). Chunk $03 is the same part of the village in the
 * other Drogens, with its west wall, which this village's BG2 has too (player's report, 2026-12-30). */
enum { kBurningWest = 32 * 32 + 1 };   /* its cell of the sheet: row 32, column 1 */
static uint8_t ChunkAt(unsigned x, unsigned y)
{
    unsigned idx = ((y & 0xFF00) >> 3) + ((x >> 8) & 0x1F);
    if (WorldMap()) idx &= 0x3FF;
    const uint8_t chunk = g_ram[0x8000 + (idx & 0x1FFF)];
    return idx == kBurningWest && chunk == 0x8F && !(x & 0x80) ? 0x03 : chunk;
}

/* The BG entry the game's builder writes for sheet pixel (x, y) of the layer
 * whose direct page is D, as if the chunk there were `chunk`. */
static uint16_t EntryAs(uint32_t D, unsigned x, unsigned y, unsigned chunk)
{
    const uint32_t p40 = Rd24(D + 0x40), p43 = Rd24(D + 0x43), p46 = Rd24(D + 0x46);
    const uint16_t blk = (uint16_t)((chunk << 6) + ((x & 0xE0) >> 5) + ((y & 0xE0) >> 2));
    uint16_t v4 = (uint16_t)((Ind16(p40, blk) & 0xFF) << 2);
    const uint16_t mask = Rd16(0x819B19 + (blk & 7) * 2);
    uint16_t yy = (uint16_t)(W(D + 0x4C) + (blk >> 3));
    if (Ind16(p40, yy) & mask) v4 |= 0x400;
    yy = (uint16_t)(yy + W(D + 0x4E));
    if (Ind16(p40, yy) & mask) v4 |= 0x800;
    if (g_ram[0x0C89] == 0 && g_ram[0x0C90] != 4) {
        yy = (uint16_t)(yy + W(D + 0x4E));
        if (Ind16(p40, yy) & mask) v4 |= 0x1000;
    }
    const uint16_t q = (uint16_t)(((x & 0x10) >> 4) | ((y & 0x10) >> 3));
    const uint16_t i = (uint16_t)(v4 + q);
    uint16_t m = (uint16_t)((Ind16(p43, i) & 0xFF) | g_ram[0xC000 + i] << 8);
    m = (uint16_t)(m << 3);
    if ((g_ram[0x0C90] == 2 || g_ram[0x0C90] == 3) && m == 8) m = Chest(x & 0xFFF0, y & 0xFFF0);
    const uint16_t sub = (uint16_t)(((x & 8) >> 2) | ((y & 8) >> 1));
    return (uint16_t)(Ind16(p46, (uint16_t)(m + sub)) | W(D + 0x3C));
}

static uint16_t Entry(uint32_t D, unsigned x, unsigned y)
{
    if (WorldMap()) { x &= 0x1FFF; y &= 0x1FFF; }
    return EntryAs(D, x, y, ChunkAt(x, y));
}

/* ---- room islands ----------------------------------------------------------- */

/* Chunks (sheet rows 0-255, columns 0-31) of the island(s) the native
 * picture shows, per layer; rebuilt when the picture's chunks change. */
static uint8_t s_island[2][256 * 32];
static uint8_t s_island_key[2][16];
static int s_island_valid[2];

static void Flood(uint8_t *mark, int r, int c)
{
    static int16_t stack[256 * 32 * 2];
    int n = 0;
    if (r < 0 || r > 255 || c < 0 || c > 31 || mark[r * 32 + c] || !g_ram[0x8000 + r * 32 + c]) return;
    mark[r * 32 + c] = 1;
    stack[n++] = (int16_t)r; stack[n++] = (int16_t)c;
    while (n) {
        const int cc = stack[--n], rr = stack[--n];
        for (int dr = -1; dr <= 1; dr++)
            for (int dc = -1; dc <= 1; dc++) {
                const int r2 = rr + dr, c2 = cc + dc;
                if (r2 < 0 || r2 > 255 || c2 < 0 || c2 > 31) continue;   /* no wrap off the sheet */
                if (mark[r2 * 32 + c2] || !g_ram[0x8000 + r2 * 32 + c2]) continue;
                mark[r2 * 32 + c2] = 1;
                stack[n++] = (int16_t)r2; stack[n++] = (int16_t)c2;
            }
    }
}

/* The native view of a layer spans at most 2x2 chunks; the island is every
 * chunk connected to a non-void chunk among them. */
static void Islands(int layer, int cam_x, int cam_y)
{
    uint8_t key[16];
    int k = 0;
    int rows[2] = {(cam_y >> 8) & 0xFF, ((cam_y + 223) >> 8) & 0xFF};
    int cols[2] = {cam_x >> 8, (cam_x + 255) >> 8};
    for (int i = 0; i < 2; i++)
        for (int j = 0; j < 2; j++) {
            key[k++] = (uint8_t)rows[i];
            key[k++] = (uint8_t)cols[j];
            key[k++] = (cols[j] >= 0 && cols[j] < 32) ? g_ram[0x8000 + rows[i] * 32 + cols[j]] : 0;
        }
    key[k++] = (uint8_t)W(0x0C8E);
    while (k < 16) key[k++] = 0;
    if (s_island_valid[layer] && !memcmp(key, s_island_key[layer], 16)) return;
    memcpy(s_island_key[layer], key, 16);
    s_island_valid[layer] = 1;
    memset(s_island[layer], 0, sizeof s_island[layer]);
    for (int i = 0; i < 2; i++)
        for (int j = 0; j < 2; j++)
            if (cols[j] >= 0 && cols[j] < 32) Flood(s_island[layer], rows[i], cols[j]);
}

/* ---- the room within its island ---------------------------------------------- */

/* Outdoor areas and caves are packed side by side on the sheet, and a piece can hold a strip of another one. The
 * original's picture never leaves what the camera can show from where the hero can walk; the side areas could, and
 * showed the forest, the bridge or the cave of another area cut off in mid-air (found by the robot player,
 * 2026-12-23). So on the map's own layer, for each band of 16 metatile rows:
 *   - a column the original's camera can show is shown: the hero's ground is flooded from him and the map's doors;
 *   - beyond it a column is shown while it joins the one before it as the room's own columns join each other
 *     (nearly every pair of metatiles across the border also stands side by side in the room), and, in a house or
 *     a cave, holds no ground of another area;
 *   - from the first column that does not join, the room's own edge goes on: its last columns again, by the period
 *     they repeat with best.
 * BG2 follows BG1. BOF_WS_ROOM=0 turns it off. */
enum { kCols = 512, kRows = 4096, kBands = 256, kPlain = 16 };
static uint8_t s_seen[kRows * kCols / 8], s_reach[kRows * kCols / 8];
static uint8_t s_other[kRows * kCols / 8], s_scenery[kRows * kCols / 8];   /* RoomOther() */
static uint8_t s_pairs[8192];                 /* metatile pairs seen side by side in the room (a hash set) */
static int16_t s_from[kBands][2][kCols];      /* the source column, growing right [0] or left [1]; -1 the void, -2 as it is */
static uint8_t s_band_done[kBands];
static int s_room_on;                         /* this frame */
static uint32_t s_room_built;                 /* the frame of the last RoomBuild */
static int s_room_map = -1, s_room_lx, s_room_ly, s_room_dark = 1;

#define BIT(set, cx, cy) ((set)[((unsigned)(cy) * kCols + (unsigned)(cx)) >> 3] >> ((cx) & 7) & 1)
#define PUT(set, cx, cy) ((set)[((unsigned)(cy) * kCols + (unsigned)(cx)) >> 3] |= (uint8_t)(1 << ((cx) & 7)))

static unsigned Meta(int cx, int cy)   /* two of the metatile's BG words: enough to tell metatiles apart */
{
    const unsigned x = (unsigned)cx * 16, y = (unsigned)cy * 16, chunk = ChunkAt(x, y);
    return EntryAs(0x0CC0, x, y, chunk) | (unsigned)EntryAs(0x0CC0, x + 8, y + 8, chunk) << 16;
}
static unsigned PairBit(unsigned a, unsigned b) { return ((a * 0x9E3779B1u) ^ (b * 0x85EBCA6Bu + (b >> 13))) >> 16 & 0xFFFF; }

static int RoomSee(int cx, int cy)   /* the original's picture with the hero on metatile (cx, cy); 1 = something new */
{
    int fresh = 0;
    if (cx >= 8 && cx < kCols - 24 && cy >= 7 && cy < kRows - 7) {   /* a row at a time: 17 bits (every host is little-endian) */
        const uint32_t bits = 0x1FFFFu << ((cx - 8) & 7);
        uint8_t *p = s_seen + ((unsigned)(cy - 7) * kCols + (unsigned)(cx - 8)) / 8;
        for (int i = 0; i < 15; i++, p += kCols / 8) {
            uint32_t v;
            memcpy(&v, p, 4);
            if ((v & bits) == bits) continue;
            v |= bits;
            memcpy(p, &v, 4);
            fresh = 1;
        }
        return fresh;
    }
    for (int y = cy - 7; y <= cy + 7; y++)
        for (int x = cx - 8; x <= cx + 8; x++)
            if (x >= 0 && x < kCols && y >= 0 && y < kRows && !BIT(s_seen, x, y)) { PUT(s_seen, x, y); fresh = 1; }
    return fresh;
}

static void RoomPairs(void)
{
    memset(s_pairs, 0, sizeof s_pairs);
    memset(s_band_done, 0, sizeof s_band_done);
    for (int y = 0; y < kRows; y++) {
        const uint8_t *row = s_seen + y * (kCols / 8);
        unsigned last = 0;
        int have = 0;
        for (int x = 0; x < kCols; x++) {
            if (!(x & 7) && !row[x >> 3]) { x += 7; have = 0; continue; }
            if (!(row[x >> 3] >> (x & 7) & 1)) { have = 0; continue; }
            const unsigned m = Meta(x, y);
            if (have) { const unsigned h = PairBit(last, m); s_pairs[h >> 3] |= (uint8_t)(1 << (h & 7)); }
            last = m;
            have = 1;
        }
    }
}

static void RoomBuild(void)
{
    const uint64_t t0 = SDL_GetPerformanceCounter();
    static uint32_t stack[65536];
    int n = 0, cells = 0;
    memset(s_seen, 0, sizeof s_seen);
    memset(s_reach, 0, sizeof s_reach);
    memset(s_other, 0, sizeof s_other);
    memset(s_scenery, 0, sizeof s_scenery);
#define SEED(cx, cy) do { const int cx_ = (cx), cy_ = (cy); if (n < 65536 && cx_ >= 0 && cx_ < kCols && cy_ >= 0 && cy_ < kRows && \
        !BIT(s_reach, cx_, cy_)) { PUT(s_reach, cx_, cy_); stack[n++] = (uint32_t)(cy_ << 9 | cx_); } } while (0)
    const int hero_x = W(0x1006) >> 4, hero_y = W(0x1009) >> 4;
    SEED(hero_x, hero_y);
    FgDoor d[80];
    const int doors = BofFgDoors(W(0x0C8E) & 0x7FFF, d, 80);
    for (int i = 0; i < doors; i++) {
        const int x = d[i].sx >> 4, y = d[i].sy >> 4;
        SEED(x, y);
        for (int k = -1; k <= 1; k += 2) if (y + k >= 0 && y + k < kRows && BofFgWalkable((unsigned)x * 16, (unsigned)(y + k) * 16)) SEED(x, y + k);
    }
    while (n && cells++ < 60000) {
        const int x = (int)(stack[--n] & 511), y = (int)(stack[n] >> 9);
        RoomSee(x, y);
        /* Past a way out he is somewhere else; but where he stands on one (stairs, in a scene) the room is beside it. */
        const int out = BofFgWalkable((unsigned)x * 16, (unsigned)y * 16) == 2;
        if (out && (x != hero_x || y != hero_y)) continue;
        static const int8_t step[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
        for (int i = 0; i < 4; i++) {
            const int x2 = x + step[i][0], y2 = y + step[i][1];
            if (x2 < 0 || x2 >= kCols || y2 < 0 || y2 >= kRows) continue;
            const int k = BofFgWalkable((unsigned)x2 * 16, (unsigned)y2 * 16);
            if (out ? k == 1 : k) SEED(x2, y2);
        }
    }
#undef SEED
    if (s_log > 0) fprintf(stderr, "[bof_ws] room: map %X, %d cells, %.2f ms\n", W(0x0C8E), cells, 1000.0 * (double)(SDL_GetPerformanceCounter() - t0) / (double)SDL_GetPerformanceFrequency());
}

/* Ground he cannot reach is another area's when it has a way out of its own; without one it is this room's scenery. */
static int RoomOther(int cx, int cy)
{
    static uint32_t stack[8192];
    static uint8_t mark[kRows * kCols / 8];
    if (BIT(s_other, cx, cy)) return 1;
    if (BIT(s_scenery, cx, cy) || BIT(s_reach, cx, cy) || !BofFgWalkable((unsigned)cx * 16, (unsigned)cy * 16)) return 0;
    int n = 0, all = 0, out = 0;
    memset(mark, 0, sizeof mark);
    stack[n++] = (uint32_t)(cy << 9 | cx);
    PUT(mark, cx, cy);
    while (all < n && !out) {   /* the list is kept: every cell of it gets the answer */
        const int x = (int)(stack[all] & 511), y = (int)(stack[all] >> 9);
        all++;
        const int k = BofFgWalkable((unsigned)x * 16, (unsigned)y * 16);
        if (k == 2) { out = 1; break; }
        static const int8_t step[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
        for (int i = 0; i < 4; i++) {
            const int x2 = x + step[i][0], y2 = y + step[i][1];
            if (x2 < 0 || x2 >= kCols || y2 < 0 || y2 >= kRows || n >= 8192 || BIT(mark, x2, y2)) continue;
            if (BIT(s_other, x2, y2)) out = 1;
            if (!BofFgWalkable((unsigned)x2 * 16, (unsigned)y2 * 16)) continue;
            PUT(mark, x2, y2);
            stack[n++] = (uint32_t)(y2 << 9 | x2);
        }
    }
    for (int i = 0; i < n; i++) {
        const int x = (int)(stack[i] & 511), y = (int)(stack[i] >> 9);
        if (out) PUT(s_other, x, y); else PUT(s_scenery, x, y);
    }
    return out;
}

/* How the room's edge goes on past column `cut`: `period` columns, taken from `skip` columns inside it, over and over.
 * The stretch that repeats itself best wins, so a fence post or a stair near the edge is not copied. Returns how badly
 * it repeats (0 = exactly; 128 = nothing alike). */
typedef struct { uint8_t period, skip; } Edge;
static int RoomEdge(int cut, int step, int band, Edge *e)
{
    unsigned m[24][16];
    int best = 9999;
    for (int j = 0; j < 24; j++) {
        const int z = cut - step * (j + 1);
        for (int y = 0; y < 16; y++) m[j][y] = z >= 0 && z < kCols ? Meta(z, band * 16 + y) : 0;
    }
    for (int k = 1; k <= 8; k++)
        for (int skip = 0; skip <= 6; skip++) {
            int bad = 0;
            for (int j = skip; j < skip + k; j++) for (int y = 0; y < 16; y++) bad += m[j][y] != m[j + k][y];
            const int cost = bad * 8 / k + skip * 2 + (k > 1);
            if (cost < best) { best = cost; e->period = (uint8_t)k; e->skip = (uint8_t)skip; }
        }
    return best;
}
static int EdgeColumn(Edge e, int cut, int step, int i)   /* the i-th column past the edge, in step with the room's own */
{
    int j = (-1 - i - e.skip) % e.period;
    if (j < 0) j += e.period;
    return cut - step * (e.skip + j + 1);
}

static Edge s_border[kBands][2];   /* how a room goes on past the sheet itself; period 0: it does not reach it */

/* One band of the sheet: where each column that the original never shows comes from. */
static void RoomBand(int band)
{
    uint8_t col[kCols];
    const int outdoor = g_ram[0x0C90] == 1;
    s_band_done[band] = 1;
    for (int x = 0; x < kCols; x++) {
        int any = 0;
        for (int y = 0; y < 16 && !any; y++) any = BIT(s_seen, x, band * 16 + y);
        col[x] = (uint8_t)any;
    }
    for (int left = 0; left < 2; left++) {
        const int step = left ? -1 : 1, first = left ? kCols - 1 : 0;
        int16_t *from = s_from[band][left];
        int have = 0, cut = -1;
        Edge edge = {1, 0};   /* cut: the first column past the room's edge */
        for (int x = first; x >= 0 && x < kCols; x += step) {
            from[x] = -2;
            if (col[x]) { have = 1; cut = -1; from[x] = (int16_t)x; continue; }
            const int back = left ? x + 1 : x - 1;
            if (!have) continue;
            if (cut < 0) {
                /* no side area reaches farther than 270 px (32:9) past the original's picture */
                int far = 1;
                for (int k = 1; k <= 20 && far; k++) { const int z = x - step * k; if (z < 0 || z >= kCols) break; far = !col[z]; }
                if (far) { have = 0; continue; }
                int joined = 0, ground = 0;
                for (int y = 0; y < 16; y++) {
                    const int cy = band * 16 + y;
                    const unsigned a = Meta(back, cy), b = Meta(x, cy), h = left ? PairBit(b, a) : PairBit(a, b);
                    joined += a == b || (s_pairs[h >> 3] >> (h & 7) & 1);
                    if (!outdoor && !ground) ground = RoomOther(x, cy);
                }
                if (joined >= 14 && !ground) { from[x] = (int16_t)x; continue; }
                cut = x;
                const int miss = RoomEdge(cut, step, band, &edge);
                if (s_log > 0) fprintf(stderr, "[bof_ws] room: map %X band %d cut at %d going %d: joined %d, other %d, miss %d, period %d skip %d\n",
                                       W(0x0C8E), band, x, step, joined, ground, miss, edge.period, edge.skip);
                /* An edge that does not repeat (a stair, a slope) and a neighbour that joins it: leave the sheet as it is. */
                if (joined >= 12 && miss > kPlain) { cut = -1; from[x] = (int16_t)x; continue; }
            }
            from[x] = (int16_t)EdgeColumn(edge, cut, step, abs(x - cut));
        }
        s_border[band][left].period = 0;   /* the sheet's own border */
        if (have) RoomEdge(left ? -1 : kCols, step, band, &s_border[band][left]);
    }
}

static void Room(int cam_x, int cam_y, int bright)
{
    static int off = -1, at_x, at_y;
    if (off < 0) off = getenv("BOF_WS_ROOM") && getenv("BOF_WS_ROOM")[0] == '0';
    s_room_on = !off && !s_prim && g_ram[0x0C90] >= 1 && g_ram[0x0C90] <= 3;
    if (!s_room_on) return;
    const int map = W(0x0C8E) & 0x7FFF, jump = abs(cam_x - s_room_lx) > 64 || abs(cam_y - s_room_ly) > 64;
    /* A door names the next map, and puts the hero in it, up to half a second before the old picture is gone (issue
     * 32): the old room stays as it was measured until the picture has been dark or away since the new number came.
     * Two seconds without either is a change in full view. */
    static int seen, leaving;
    const int away = snes_frame_counter < seen || snes_frame_counter > seen + 4;
    seen = snes_frame_counter;
    leaving = map != s_room_map ? leaving + 1 : 0;
    s_room_dark = leaving && (s_room_dark || !bright || away || leaving > 120);
    s_room_lx = cam_x;
    s_room_ly = cam_y;
    int fresh = 0;
    /* The map number changes a few bright frames before a door's fade: the picture is still the old room's. */
    if (s_room_map < 0 || jump || (map != s_room_map && s_room_dark)) {
        s_room_map = map;
        s_room_dark = 0;
        s_room_built = snes_frame_counter;
        RoomBuild();
        at_x = at_y = -1;
        fresh = 1;
    }
    /* The map number can be there before the hero is, or before its ground: measured again when he stands outside. */
    const int hx = W(0x1006) >> 4, hy = W(0x1009) >> 4;
    static int was_x, was_y;
    if (!fresh && !leaving && (hx != was_x || hy != was_y || snes_frame_counter - s_room_built == 30) && hx < kCols && hy < kRows &&
        (!BIT(s_reach, hx, hy) || snes_frame_counter - s_room_built == 30) && BofFgWalkable((unsigned)hx * 16, (unsigned)hy * 16)) {
        RoomBuild();
        at_x = at_y = -1;
        fresh = 1;
    }
    was_x = hx;
    was_y = hy;
    /* A scene can move the camera where he cannot walk: what the original shows is always the room's. */
    const int cx = (cam_x + 128) >> 4, cy = (cam_y + 112) >> 4;
    if (cx != at_x || cy != at_y) { at_x = cx; at_y = cy;
        if (RoomSee(cx, cy)) {
            if (s_log > 0 && !fresh) fprintf(stderr, "[bof_ws] room: the camera shows new ground at %d,%d on map %X\n", cx, cy, map);
            fresh = 1;
        }
    }
    if (fresh) RoomPairs();
}

/* Where the picture comes from for sheet pixel (x, y) of BG1: x itself, a column of the room's edge, or -1 the void. */
static int RoomSource(int x, int y)
{
    const int band = y >> 8, left = x < s_room_lx + 128;
    int c = x >> 4;
    if (y < 0 || band >= kBands) return x;
    if (!s_band_done[band]) RoomBand(band);
    if (c < 0 || c >= kCols) {
        const Edge e = s_border[band][left];
        if (!e.period) return x;
        c = EdgeColumn(e, c < 0 ? -1 : kCols, c < 0 ? -1 : 1, c < 0 ? -1 - c : c - kCols);
    }
    const int from = s_from[band][left][c];
    return from == -2 ? c * 16 + (x & 15) : from < 0 ? -1 : from * 16 + (x & 15);
}

/* ---- the provider ----------------------------------------------------------- */

static int s_world;   /* this frame: the world map */
static int s_fill;    /* this frame: BG2's fill chunk, or -1 */
static int s_cam_x, s_cam_y, s_side, s_bright;   /* this frame's BG1 camera etc., for the test sidecar */
static int s_tile_layers, s_tcam[2][2];          /* layers the provider widened, their cameras (tile sidecar) */

/* BG2's camera rule per map ($82:8275: JMP ($827F,X), X = map*2). Most maps
 * lock BG2 to BG1 ($86B7: x + $1000). The $865F-$86A0 family instead writes
 * a fill word into the sheet at $7E:85CE/$85EE (chunk rows 46-47, columns
 * 14-15) and parks BG2's camera there ($86A3: $0E08, $2E04): BG2 is then one
 * chunk repeated (a floor), and whatever lies next to those four cells on
 * the sheet belongs to other rooms. Widened, BG2 tiles its fill chunk. The
 * three threshold rules ($86CE/$86DB/$86E8) and $86FC/$8714 keep the map.
 *
 * Decided from the picture, not from the map number: $0C8E names the next
 * map a few full-bright frames before a door's fade starts, while BG2 still
 * shows the old room. What makes a fill room is BG2's camera, synced to this
 * picture's scroll, inside the four fill chunks (it is parked at $0E08,$2E04
 * and then drifts with the room, e.g. $0E18,$2E1F) with the four alike. A
 * locked BG2 (BG1 x + $1000) or a pinned one ($19F8/$1A58/$1DF8) cannot be. */
static void Camera(const Ppu *ppu, int layer, int *x, int *y);
static int FillChunk(const Ppu *ppu)
{
    static int off = -1;   /* BOF_WS_FILL=0: the old behaviour, to prove the walk check catches it */
    if (off < 0) off = getenv("BOF_WS_FILL") && getenv("BOF_WS_FILL")[0] == '0';
    if (off || s_world) return -1;
    int x, y;
    Camera(ppu, 1, &x, &y);
    const uint8_t c = g_ram[0x85CE];
    const int inside = x >= 0x0E00 && x + 256 <= 0x1000 && y >= 0x2E00 && y + 224 <= 0x3000;
    return inside && g_ram[0x85CF] == c && g_ram[0x85EE] == c && g_ram[0x85EF] == c ? c : -1;
}

/* Tile patches: four slots at $1500 (0x20 bytes each, byte 0 = live), made by
 * $8B:F357 from descriptors in bank $A9 and redrawn into VRAM by the updater
 * ($8B:F438) only while they are on the 256-px screen. They overlay the map
 * data: the world-map castle that changes with flag $2B, doors, bridges.
 * Slot: +$03 frame index*2, +$05/+$08 world x/y (px), +$07 bit 7 = column-major,
 * +$0A bit 7 = BG2, +$10 frame list (bank $A9), +$14/+$16 width/height
 * (column-major: columns, bytes per column; row-major: bytes per row, rows).
 * The draw paths are $F5BF (column-major) and $F6B2 (row-major).
 * Slot +$01 is its per-tick handler (table $81:FEAD by type). Two handlers wait
 * for a trigger and draw nothing until it fires: $F56C (bit of $0CB0) and $F5A7
 * (bit of $0DE6), the bit read as $81:9ACE[slot word +$0E] with 16-bit X. Until
 * then the screen shows the map data, e.g. the Forest of Despair trap door
 * (map $A0), so a waiting slot is skipped here too. */
static int PatchShown(uint32_t s)
{
    const uint16_t h = W(s + 1);
    if (h != 0xF56C && h != 0xF5A7) return 1;
    const uint8_t bit = Rd(0x810000u | (uint16_t)(0x9ACE + W(s + 0x0E)));
    return (bit & g_ram[h == 0xF56C ? 0x0CB0 : 0x0DE6]) != 0;
}

static int Patch(int layer, int x, int y, uint16_t *entry)
{
    const unsigned wrap = s_world ? 0x1FFF : 0xFFFF;
    for (uint32_t s = 0x1500; s < 0x1580; s += 0x20) {
        if (!g_ram[s] || ((g_ram[s + 0x0A] >> 7) != (unsigned)layer) || !PatchShown(s)) continue;
        /* Where the patch is drawn: its tilemap address +$12 ($F630: the draw starts there), not +$05/+$08,
         * which only clip it against the camera. The bridge handlers move +$12 and the width while +$05 stays:
         * $F4B8 builds a bridge leftward (+$12 - 1, width + 1), $F4A0 retracts one (+$12 + 1, width - 1).
         * Reading it from +$05 put the growing bridge's first columns at the far end (a stub in the side). The
         * tilemap is 64x32, so the world position is the one with that cell nearest +$05/+$08. */
        const unsigned off = (W(s + 0x12) - PPU_bgTilemapAdr(g_ppu, layer)) & 0x7FF;
        const unsigned tc = ((off >> 10) & 1) * 32 + (off & 31), tr = (off >> 5) & 31;
        const unsigned px = W(s + 5), py = W(s + 8);
        const unsigned x0 = px + ((((tc * 8 - px) & 511) + 256) & 511) - 256;
        const unsigned y0 = py + ((((tr * 8 - py) & 255) + 128) & 255) - 128;
        const unsigned col = (((unsigned)x - x0) & wrap) >> 3;
        const unsigned row = (((unsigned)y - y0) & wrap) >> 3;
        const int cm = g_ram[s + 7] & 0x80;
        const unsigned w = cm ? g_ram[s + 0x14] : g_ram[s + 0x14] >> 1u;
        const unsigned h = cm ? g_ram[s + 0x16] >> 1u : g_ram[s + 0x16];
        if (col >= w || row >= h) continue;
        /* +$0D bit 7 (column-major only, $F7E0/$F87A): the frame holds just (+$0D & $7F) columns and
         * repeats across the width, every repeat from the list's first frame. The bridges of map $080
         * are 16 columns drawn from a 4-column frame; reading past it showed the map data after it. */
        const unsigned period = cm && (g_ram[s + 0x0D] & 0x80) ? g_ram[s + 0x0D] & 0x7Fu : 0;
        unsigned c = col;
        uint16_t data = Rd16(0xA90000 | (uint16_t)(W(s + 0x10) + g_ram[s + 3]));
        if (period && col >= period) {
            c = col % period;
            data = Rd16(0xA90000 | W(s + 0x10));
        }
        *entry = Rd16(0xA90000 | (uint16_t)(data + 2 * (cm ? c * h + row : row * w + c)));
        return 1;
    }
    return 0;
}

/* The world map's BG2 is the sea: a pattern repeating every few columns, drawn
 * wide by copying the congruent column of the same tilemap row from the columns
 * fully on screen. The rest of that 64x32 tilemap is not sea: the game leaves
 * stale tiles there (columns $24-$3F of rows $12-$1B on the plains west of the
 * Well, playtest mark 1797777461). The engine's periodic fold read the period
 * across the partly visible overhang column too, so a row whose overhang held
 * those tiles had no period and its sides showed them raw, moving as BG2 scrolled.
 * World tile = BG2 scroll space (SetWorld at the scroll), so col/row are tilemap cells. */
static struct { int frame, hs; uint8_t period[32]; } s_sea = {-1, -1, {0}};

static unsigned s_sea_miss;   /* side cells of the sea with no answer, for the log */

static uint16_t SeaCell(unsigned col, unsigned row)
{
    const unsigned base = PPU_bgTilemapAdr(g_ppu, 1);
    col &= 63; row &= 31;
    return g_ppu->vram[(base + ((col & 32) << 5) + (row << 5) + (col & 31)) & 0x7FFF];
}

static WsShadowSource SeaProvide(void *context, uint32_t tx, uint32_t ty, uint16_t *entry)
{
    (void)context;
    const unsigned col = (unsigned)((int)(tx * 8) - kBias) >> 3, row = ((unsigned)((int)(ty * 8) - kBias) >> 3) & 31;
    const unsigned hs = g_ppu->hScroll[1] & 511, c0 = (hs + 7) >> 3, c1 = (hs + 256) >> 3;   /* fully shown: [c0, c1) */
    if (s_sea.frame != snes_frame_counter || s_sea.hs != (int)hs) {
        s_sea.frame = snes_frame_counter; s_sea.hs = (int)hs;
        memset(s_sea.period, 0xFF, sizeof s_sea.period);
    }
    if (s_sea.period[row] == 0xFF) {
        static const uint8_t kP[] = {1, 2, 4, 8, 16};
        s_sea.period[row] = 0;
        for (unsigned i = 0; i < sizeof kP && !s_sea.period[row]; i++) {
            unsigned c = c0;
            while (c + kP[i] < c1 && SeaCell(c, row) == SeaCell(c + kP[i], row)) c++;
            if (c + kP[i] >= c1) s_sea.period[row] = kP[i];
        }
    }
    static int off = -1;   /* BOF_WS_SEA=0, for tests: no row has a pattern */
    if (off < 0) off = getenv("BOF_WS_SEA") && getenv("BOF_WS_SEA")[0] == '0';
    const unsigned p = off ? 0 : s_sea.period[row];
    if (!p) { s_sea_miss++; return kWsShadowMiss; }
    *entry = SeaCell(c0 + ((col - c0) & 63) % p, row);
    return kWsShadowMarginOverride;
}

static WsShadowSource Provide(void *context, uint32_t tx, uint32_t ty, uint16_t *entry)
{
    const int layer = (int)(intptr_t)context;
    const uint32_t D = layer && !s_prim ? 0x0D20 : 0x0CC0;
    const int x = (int)(tx * 8) - kBias, y = (int)(ty * 8) - kBias;
    if (layer == 1 && s_fill >= 0) {
        *entry = EntryAs(D, (unsigned)x & 0xFF, (unsigned)y & 0xFF, (unsigned)s_fill);
        return kWsShadowMarginOverride;
    }
    if (Patch(layer, x, y, entry)) return kWsShadowExact;
    if (s_world) {
        *entry = Entry(D, (unsigned)x & 0x1FFF, (unsigned)y & 0x1FFF);
        return kWsShadowExact;
    }
    if (s_room_on) {   /* BG2 takes the same step aside as BG1, when it is locked to it in whole tiles */
        const int dx = layer ? s_tcam[0][0] - s_tcam[1][0] : 0, dy = layer ? s_tcam[0][1] - s_tcam[1][1] : 0;
        if (!((dx | dy) & 7)) {
            const int from = RoomSource(x + dx, y + dy);
            if (from < 0) {
                *entry = EntryAs(D, (unsigned)x & 0xFFFF, (unsigned)(y < 0 ? 0 : y) & 0xFFFF, 0);
                return kWsShadowMarginOverride;
            }
            if (from != x + dx && !(layer && Meta(from >> 4, (y + dy) >> 4) == Meta((x + dx) >> 4, (y + dy) >> 4))) {
                *entry = Entry(D, (unsigned)(from - dx), (unsigned)y);
                return kWsShadowMarginOverride;
            }
        }
    }
    const int r = y >> 8, c = x >> 8;
    if (x < 0 || y < 0 || r > 255 || c > 31 || !s_island[layer][r * 32 + c]) {
        /* Past the room: the void, drawn as the game draws a void chunk. */
        *entry = EntryAs(D, (unsigned)(x < 0 ? 0 : x) & 0xFFFF, (unsigned)(y < 0 ? 0 : y) & 0xFFFF, 0);
        return kWsShadowMarginOverride;
    }
    *entry = Entry(D, (unsigned)x, (unsigned)y);
    return kWsShadowExact;
}

/* ---- the proof -------------------------------------------------------------- */

typedef struct { int misses, distinct; } Proof;

static uint16_t Native(const Ppu *ppu, int layer, int sx, int sy)
{
    const unsigned base = PPU_bgTilemapAdr(ppu, layer);
    const unsigned cx = ((unsigned)(sx + ppu->hScroll[layer]) >> 3) & 63;
    const unsigned cy = ((unsigned)(sy + ppu->vScroll[layer]) >> 3) & 31;
    return ppu->vram[(base + ((cx & 32) << 5) + (cy << 5) + (cx & 31)) & 0x7FFF];
}

static Proof Prove(const Ppu *ppu, int layer, int cam_x, int cam_y)
{
    static const uint8_t kX[8] = {4, 36, 68, 100, 132, 164, 196, 228};
    static const uint8_t kRow[5] = {20, 60, 100, 140, 180};
    const uint32_t D = layer && !s_prim ? 0x0D20 : 0x0CC0;
    Proof p = {0, 0};
    uint16_t first = 0;
    for (int i = 0; i < kProofCells; i++) {
        const int r = i >> 3, x = kX[i & 7] + (r & 1) * 16, row = kRow[r];
        const uint16_t native = Native(ppu, layer, x, row);
        uint16_t mine;
        if (!Patch(layer, cam_x + x, cam_y + row, &mine)) mine = Entry(D, (unsigned)(cam_x + x), (unsigned)(cam_y + row));
        if (native != mine) p.misses++;
        if (i == 0) first = native;
        else if (native != first) p.distinct = 1;
    }
    return p;
}

/* The layer's camera for this picture: WRAM's, moved to the scroll's phase
 * (WRAM can already be the next frame's). The tilemap ring is 512x256. */
static void Camera(const Ppu *ppu, int layer, int *x, int *y)
{
    const uint32_t D = layer && !s_prim ? 0x0D20 : 0x0CC0;
    const int wx = W(D + 6), wy = W(D + 9);
    *x = wx + (((ppu->hScroll[layer] - wx) + 256) & 511) - 256;
    *y = wy + (((ppu->vScroll[layer] - wy) + 128) & 255) - 128;
}

/* The shared check (snesrecomp docs/WIDESCREEN_PATTERNS.md, P2f): every whole visible cell of a widened layer
 * against VRAM, each drawn frame, and a memory for what the game drew straight into VRAM (the floor that cracks
 * under the hero on map $1BE). The port's own proof above still decides when to start, and Patch() still knows the
 * doors and bridges the player has not seen yet. BOF_WS_GUARD, for tests: 0 off, 1 on (the default), 2 also what the
 * game draws while still off screen: worse here, it keeps tiles that belong to another step of an animation. */
static WsGuard *s_guard[2];
static int s_guard_mode = -1;
static uint32_t s_scene;   /* the map the picture shows: $0C8E already names the next one while a door's fade runs */
static void GuardReady(void)
{
    if (s_guard_mode >= 0) return;
    const char *e = getenv("BOF_WS_GUARD");
    s_guard_mode = e ? atoi(e) : 1;
    const WsGuardConfig c = {23, 46, 1, s_guard_mode == 2};   /* the port's own proof already waits for a second frame */
    for (int i = 0; s_guard_mode > 0 && i < 2; i++)
        if (!s_guard[i] && !(s_guard[i] = WsGuardCreate(&c))) s_guard_mode = 0;
}

/* What the side areas of a layer show there: the map's source, through the check when it is on. */
static WsShadowSource Side(int layer, uint32_t tx, uint32_t ty, uint16_t *entry)
{
    return s_guard_mode > 0 ? WsGuardProvide(s_guard[layer], tx, ty, entry) : Provide((void *)(intptr_t)layer, tx, ty, entry);
}

/* ---- the frame -------------------------------------------------------------- */

static int s_streak;
static int s_active;   /* this frame is widened */

/* Field sprites in the side areas. A piece's OAM X has nine bits, but with the side areas widened the cull
 * window below keeps objects up to 64 px + the side width past both edges, so past a 64-px side (16:9 with
 * the 8:7 pixel shape is 71) the nine bits alone no longer say which side a piece is on: the old rule
 * (right [256, 320), left [448, 512)) left a piece at true x -71..-65 unhinted, and the PPU dropped it
 * (the left leaf of Dragnier's purple gates, map $12, playtest 2026-12-19). So each piece's side comes
 * from the object that drew it: the sprite builder's emitter ($84:F23E, observed in src/bof_motion.c)
 * gives the object's screen x, and the piece is the one of x and x - 512 nearer to it. That x goes to
 * the PPU as the piece's full X. Pieces no object drew keep the nine-bit rule, with the bands the side
 * width really shows. */
/* Scenes park people beside the room for later (before Morteo, in Cerl's castle): the original's picture never got
 * there. In a side area a sprite is left out where the room's edge goes on instead of the sheet, and, in a house,
 * where there is nothing but the same closed tile all around it (the black). */
static int Parked(int x, int y)
{
    if (!s_room_on) return 0;
    const int wx = s_tcam[0][0] + x + 8, wy = s_tcam[0][1] + y + 8, cx = wx >> 4, cy = wy >> 4;
    if (wx < 0 || wy < 0) return 0;
    if (RoomSource(wx, wy) != wx) return 1;
    if (g_ram[0x0C90] != 2 || cx < 1 || cx > kCols - 2 || cy < 1 || cy > kRows - 2) return 0;
    const unsigned m = Meta(cx, cy);
    for (int j = -1; j <= 1; j++)
        for (int i = -1; i <= 1; i++)
            if (Meta(cx + i, cy + j) != m || BofFgWalkable((unsigned)(cx + i) * 16, (unsigned)(cy + j) * 16)) return 0;
    return 1;
}

static void SpriteSides(void)
{
    uint8_t right[16] = {0}, left[16] = {0}, owned[128];
    int16_t ax[128];
    const int side = s_side;
    const int have = BofMotionSlotAnchors(g_ppu->oam, ax, owned);
    for (unsigned s = 0; s < 128; s++) {
        const int x = (g_ppu->oam[2 * s] & 0xFF) | ((g_ppu->highOam[s >> 2] >> ((s & 3) * 2)) & 1) << 8;
        int t;
        if (have && owned[s]) {
            /* The emitter keeps x's low eight bits and takes the ninth from the sign, so the piece is at the
             * x with those low bits nearest its object. Past 256 px out (32:9) nine bits cannot hold it and it
             * would show 256 or 512 px off its place: draw it nowhere, it lies past the side area anyway. */
            const int t0 = ax[s] + ((((x - ax[s]) & 255) + 128) & 255) - 128;
            t = (t0 & 511) == x ? t0 : x - 1024;
        } else {
            t = x < 256 + side ? x : x - 512;
        }
        if (have && owned[s] && (t >= 256 || (t <= -16 && t > -512))) {
            const int y = g_ppu->oam[2 * s] >> 8;
            if (Parked(t, y < 224 ? y : y - 256)) t = x - 1024;
        }
        PpuWsSetOamFullX(g_ppu, s, (int16_t)t);   /* every slot, so none keeps an older frame's */
        if (t >= 256) right[s >> 3] |= (uint8_t)(1u << (s & 7));
        else if (t < 0 && t > -512) left[s >> 3] |= (uint8_t)(1u << (s & 7));
    }
    PpuWsEnableOamFullX(g_ppu, have != 0);
    PpuWsSetOamRightHints(g_ppu, right);
    PpuWsSetOamLeftHints(g_ppu, left);
    g_ppu->wsOamMotionGraceOn = 0;
}

/* Field objects are active only within 64 px of the 256-px screen: $80:C6DA tests
 * ((x - camera + $40) & $1FFF) < $180 on both axes ($80:C6EE; its twin at $C71E skips the y mask), then
 * marks the object visible ($C712) or not ($C719). With side areas the x window widens by the side width on
 * both edges (snesrecomp docs/WIDESCREEN_PATTERNS.md P7), so objects there are drawn instead of popping in.
 * Vertical stays native. mod_hooks in recomp/bank80.cfg, armed only while side areas show. */
static int s_cull_side;

static uint32 Cull(CpuState *cpu, uint32 pc24, int mask_y)
{
    const int side = s_cull_side;
    if (!side) return 0;
    const unsigned d = cpu->D;
    const unsigned x = (unsigned)(g_ram[d + 6] | g_ram[d + 7] << 8), y = (unsigned)(g_ram[d + 9] | g_ram[d + 10] << 8);
    const unsigned vx = ((x - W(0x0CC6) + 0x40 + (unsigned)side) & 0x1FFF);
    unsigned vy = (y - W(0x0CC9) + 0x40) & 0xFFFF;
    if (mask_y) vy &= 0x1FFF;
    const int on = vx < 0x180u + 2u * (unsigned)side && vy < 0x180u;
    return (pc24 & 0xFF0000u) | (on ? 0xC712u : 0xC719u);
}
uint32 BofWsCull(CpuState *cpu, uint32 pc24) { return Cull(cpu, pc24, 1); }
uint32 BofWsCull2(CpuState *cpu, uint32 pc24) { return Cull(cpu, pc24, 0); }

/* $82:A2E8's own right-edge test: A = x - camera (>= 0 here); hidden at >= $140 (64 px past the right edge).
 * Widened by the side width; the left side has no limit in the original. */
uint32 BofWsCullRight(CpuState *cpu, uint32 pc24)
{
    if (!s_cull_side) return 0;
    const unsigned a = cpu->A;
    return (pc24 & 0xFF0000u) | (a >= 0x140u + (unsigned)s_cull_side ? 0xA3CDu : 0xA3B7u);
}

static void CullWindow(int side)
{
    static int armed = -1, off = -1;
    if (off < 0) off = getenv("BOF_WS_CULL_OFF") != NULL;   /* test: the native window */
    if (off) side = 0;
    s_cull_side = side;
    if ((side != 0) == armed) return;
    armed = side != 0;
    snes_mod_hook_arm(0x80C6EEu, armed != 0);
    snes_mod_hook_arm(0x80C71Eu, armed != 0);
    snes_mod_hook_arm(0x82A3B2u, armed != 0);
}

static void FieldPolicy(const Ppu *ppu)
{
    /* prim: the layer that carries the map. BG1 almost everywhere; the Forest
     * of Despair (map $56) puts the map on BG2 ($2108 = $51) and a 32x32
     * overlay on BG1 ($2107 = $58, sub screen), which wraps like a ring. */
    const int prim = ppu->bgXsc[0] == 0x58 && ppu->bgXsc[1] == 0x51;
    s_prim = prim;
    /* The prologue (map $66: the dragon, "Wake up") is a slideshow: its pictures sit side by side on one
     * island of the sheet, each drawn with its own CHR. Widened, the sides showed the neighbouring picture's
     * cells over this one's tiles (playtest mark 1797737238). It stays 4:3, black past the picture. */
    const int prologue = W(0x0C8E) == 0x66;
    const int picture = !prologue && g_ram[0x0101] == 2 && (ppu->bgmode & 7) == 1 && !(ppu->inidisp & 0x80) &&
                        (prim ? ((ppu->screenEnabled[0] | ppu->screenEnabled[1]) & 2) != 0
                              : ppu->bgXsc[0] == 0x51 && (ppu->bgXsc[1] == 0x59 || ppu->bgXsc[1] == 0x58) &&
                                ((ppu->screenEnabled[0] | ppu->screenEnabled[1]) & 1));
    int field = 0, second = 0, fold = 0;
    /* BG2 on a 32x32 map ($2108 = $58) is a repeating backdrop under the map,
     * not map (the lava under the cliffs of map $8B): it wraps into the
     * side areas straight from VRAM, like a hardware scroll would. */
    const int ring2 = !prim && ppu->bgXsc[1] == 0x58;
    int cam[2][2] = {{0, 0}, {0, 0}};
    Proof p0 = {kProofCells, 0}, p1 = {kProofCells, 0};
    s_world = WorldMap();
    s_fill = prim ? -1 : FillChunk(ppu);
    /* Cave battles build their ground from the map's own tiles, so the proof
     * can pass on them: a battle never widens as field. */
    if (picture && !s_battle) {
        Camera(ppu, prim, &cam[prim][0], &cam[prim][1]);
        p0 = Prove(ppu, prim, cam[prim][0], cam[prim][1]);
        field = p0.misses <= (s_streak ? kProofKeep : kProofStart) && (p0.distinct || s_streak);
        if (field && !prim && !ring2 && ((ppu->screenEnabled[0] | ppu->screenEnabled[1]) & 2)) {
            if (s_world) {
                fold = 1;
            } else if (W(0x0D20)) {
                Camera(ppu, 1, &cam[1][0], &cam[1][1]);
                p1 = Prove(ppu, 1, cam[1][0], cam[1][1]);
                second = p1.misses <= kProofKeep;
            }
        }
    }
    GuardReady();
    if (!s_streak || !field) s_scene = W(0x0C8E);
    s_streak = field ? s_streak + 1 : 0;
    int active = s_streak >= 2;
    if (active) {
        memcpy(s_tcam, cam, sizeof cam);
        s_room_on = 0;
        if (!s_world && !prim) { Islands(0, cam[0][0], cam[0][1]); Room(cam[0][0], cam[0][1], (ppu->inidisp & 0x80) ? 0 : (ppu->inidisp & 0x0F)); }
        for (int layer = prim; layer < 1 + second + prim; layer++) {
            if (!s_world && !(layer == 1 && s_fill >= 0)) Islands(layer, cam[layer][0], cam[layer][1]);
            if (s_guard_mode > 0 && !WsGuardCheck(s_guard[layer], ppu, layer, (uint32_t)(cam[layer][0] + kBias), (uint32_t)(cam[layer][1] + kBias),
                                                  s_scene, Provide, (void *)(intptr_t)layer)) {
                if (layer == prim) active = 0;
                else second = 0;
            }
        }
    }
    s_active = active;
    { static int L = -1; if (L < 0) L = getenv("BOF_WS_SHOT_LAYER") && getenv("BOF_WS_SHOT_LAYER")[0] == '2';   /* sidecar: BG2's camera */
      if (prim) L = 1;
      s_cam_x = cam[L][0]; s_cam_y = cam[L][1]; }
    s_bright = (ppu->inidisp & 0x80) ? 0 : (ppu->inidisp & 0x0F);
    int side = 0;
    if (active) {
        side = g_ppu->extraLeftRight;
        for (int layer = prim; layer < 1 + second + prim; layer++) {
            WsShadowSetWorld(layer, (uint32_t)(cam[layer][0] + kBias), (uint32_t)(cam[layer][1] + kBias));
            WsShadowSetScroll(layer, ppu->hScroll[layer], ppu->vScroll[layer]);
            if (s_guard_mode > 0) WsShadowSetWorldProvider(layer, WsGuardProvide, s_guard[layer], false);
            else WsShadowSetWorldProvider(layer, Provide, (void *)(intptr_t)layer, false);
            WsShadowSetBlankTile(layer, -1);
        }
        if (fold) {
            WsShadowSetWorld(1, (uint32_t)(ppu->hScroll[1] + kBias), (uint32_t)(ppu->vScroll[1] + kBias));
            WsShadowSetScroll(1, ppu->hScroll[1], ppu->vScroll[1]);
            WsShadowSetWorldProvider(1, SeaProvide, NULL, false);
            WsShadowSetBlankTile(1, -1);
        }
        WsShadowFrame(g_ppu);
        PpuSetExtraSideSpace(g_ppu, side, side, 0);
        s_side = side;
        CullWindow(side);
        /* BG3 (text boxes) stays inside 256, and BG2 unless it is proven map
         * or the world map's sea. */
        PpuSetWidescreenLayerClamp(g_ppu, (uint8_t)(0x0C | (second || fold || ring2 || prim ? 0 : 0x02)));
        /* The sea is the one source that can have no answer (a row without a pattern): leave those cells empty
         * instead of showing what VRAM holds past the edge (P2g). Provide() answers every cell. */
        if (fold) WsShadowRequireSource(g_ppu, 0x02, 30);
        SpriteSides();
    } else if (g_ram[0x0101] == 2 && (ppu->bgmode & 7) == 7 && !(ppu->inidisp & 0x80) && !s_battle) {
        /* A Mode 7 field room (the only one in the map sweep: Cort's Lab 2F, map $104).
         * The PPU draws the plane wide with the game's own matrix; past the room the
         * plane is empty, so the sides show the rest of the walls and then black. */
        side = g_ppu->extraLeftRight;
        PpuSetExtraSideSpace(g_ppu, side, side, 0);
        s_side = side;
        CullWindow(side);
        PpuSetWidescreenLayerClamp(g_ppu, 0x0E);
        SpriteSides();
    }
    s_tile_layers = active && !prim ? 1 + second : 0;   /* the tile check reads layer 0 first */
    memcpy(s_tcam, cam, sizeof cam);
    if (s_log > 0) {
        static int last = -1;
        static unsigned n;
        if (s_log > 1 || active != last || !(n++ % 120))
            fprintf(stderr, "[bof_ws] f=%d map=%X world=%d cam=%d,%d miss=%d/%d second=%d fold=%d streak=%d active=%d side=%d "
                    "mode=%d ini=%02X bgsc=%02X/%02X tm=%02X/%02X seamiss=%u\n",
                    snes_frame_counter, W(0x0C8E), s_world, cam[0][0], cam[0][1], p0.misses, p1.misses, second, fold,
                    s_streak, active, side, ppu->bgmode & 7, ppu->inidisp, ppu->bgXsc[0], ppu->bgXsc[1],
                    ppu->screenEnabled[0], ppu->screenEnabled[1], s_sea_miss);
        s_sea_miss = 0;
        last = active;
    }
}

/* The driver calls the observer after it has drawn the line, and BoF draws
 * picture from row 0 (FFMQ's first rows are blank; here they are not). So
 * once row 0 decides to widen, row 0 is drawn again with its side areas:
 * the same line from the same registers, presentation only (the beam pass
 * already did the guest-visible sprite and status work). */
/* The battle ground is a 256-px picture with no art past its edges ($82:967B
 * builds exactly 32 x 20 cells). Its side areas continue it with its own tiles
 * (BattlePolicy), or get a soft blur of the ground, beside the ground only:
 * below it the game draws its menus on black across the whole width, as on
 * the console. A battle line shows BG1 on the main screen scrolled to the
 * battle screen ($300,$300 on the 64x32 map); the menu lines below turn BG1
 * off with a mid-frame write. BATTLE SIDES (below) picks art, blur or black. */
#include "snes/ws_picture_extend.h"
static int s_bg3_wide;            /* a spell's BG3 pattern covers the sides this frame */
static int s_bside[2];            /* made-up side art this frame: left, right width */
static uint8_t s_battle_line[224];
static int s_band_first = -1;     /* first line of the last ground seen in this battle, -1 outside battles */

static int s_band_end;            /* and the line after its last one */

static int InBattle(void) { return g_ram[0x0C89] != 0; }   /* set from the encounter until the fade-out begins */

static int BattleLine(const struct Ppu *ppu)
{
    const int h = ppu->hScroll[0] & 0x3FF, v = ppu->vScroll[0] & 0x3FF;
    /* A hit shakes it by 3 pixels; Slam and its kind ripple it line by line, up to 64 to either side. */
    const int far = InBattle() ? 0x60 : 0x10;
    return (ppu->bgmode & 7) == 1 && !(ppu->inidisp & 0x80) && ppu->bgXsc[0] == 0x51 &&
           ((ppu->screenEnabled[0] | ppu->screenEnabled[1]) & 1) && h >= 0x300 - far && h <= 0x300 + far && v >= 0x2F0 && v <= 0x310;
}

/* The choice is kept in battle_sides.txt beside the executable ("art", the
 * default, "blur" or "black") and applies at once; BOF_WS_BATTLE_SIDES=<word>
 * overrides it for tests. */
enum { kSides_Art, kSides_Blur, kSides_Black, kSidesCount };
static int s_battle_sides = kSides_Art;
static const char *const kSideNames[kSidesCount] = { "art", "blur", "black" };
static const char *const kSideChoices[kSidesCount] = { "ART", "BLUR", "BLACK" };

static void SidesFromWord(const char *word)
{
    for (int i = 0; i < kSidesCount; i++) if (!strcmp(word, kSideNames[i])) s_battle_sides = i;
}

static int SidesGet(void *ud) { (void)ud; return s_battle_sides; }
static void SidesSet(void *ud, int value)
{
    (void)ud;
    if (value < 0 || value >= kSidesCount) return;
    s_battle_sides = value;
    char path[1100];
    if (!snesrecomp_exe_dir_path("battle_sides.txt", path, sizeof path)) return;
    FILE *f = fopen(path, "wb");
    if (!f) { fprintf(stderr, "[ws] cannot write %s\n", path); return; }
    fprintf(f, "%s\n", kSideNames[value]);
    fclose(f);
}

/* STRETCH: the whole picture, whatever its shape, fills the window (the host's IgnoreAspectRatio). Kept in stretch.txt
 * ("on" / "off"); without the file config.ini's own IgnoreAspectRatio stands. */
static int StretchGet(void *ud) { (void)ud; return g_config.ignore_aspect_ratio; }
static void StretchSet(void *ud, int value)
{
    (void)ud;
    g_config.ignore_aspect_ratio = value != 0;
    char path[1100];
    if (!snesrecomp_exe_dir_path("stretch.txt", path, sizeof path)) return;
    FILE *f = fopen(path, "wb");
    if (!f) { fprintf(stderr, "[ws] cannot write %s\n", path); return; }
    fprintf(f, "%s\n", value ? "on" : "off");
    fclose(f);
}

static void StretchReady(void)
{
    static const char *const kOffOn[] = { "OFF", "ON" };
    char path[1100], word[8] = "";
    if (snesrecomp_exe_dir_path("stretch.txt", path, sizeof path)) {
        FILE *f = fopen(path, "r");
        if (f) {
            if (fscanf(f, "%7s", word) == 1) g_config.ignore_aspect_ratio = !strcmp(word, "on");
            fclose(f);
        }
    }
    SnesSettingItem it;
    memset(&it, 0, sizeof it);
    it.kind = kSnesSetting_Choice;
    it.label = "STRETCH TO FILL";
    it.choices = kOffOn;
    it.count = 2;
    it.get = StretchGet;
    it.set = StretchSet;
    it.help = "Stretches the picture to fill the whole screen, so everything looks wider. Turn Widescreen off as well: with it on, the menus keep their own black sides.";
    snes_settings_menu_add(&it);
}

void BofWideOnMachineReady(void)
{
    StretchReady();
    char path[1100], word[32] = "";
    if (snesrecomp_exe_dir_path("battle_sides.txt", path, sizeof path)) {
        FILE *f = fopen(path, "r");
        if (f) {
            if (fscanf(f, "%31s", word) == 1) SidesFromWord(word);
            fclose(f);
        }
    }
    const char *e = getenv("BOF_WS_BATTLE_SIDES");
    if (e) SidesFromWord(e);
    SnesSettingItem it;
    memset(&it, 0, sizeof it);
    it.kind = kSnesSetting_Choice;
    it.label = "BATTLE SIDES";
    it.choices = kSideChoices;
    it.count = kSidesCount;
    it.get = SidesGet;
    it.set = SidesSet;
    it.help = "Widescreen battles: the game draws its battle ground only 256 pixels wide. Art continues it with its own tiles. Blur fills the sides with a soft blur; Black leaves them black.";
    snes_settings_menu_add(&it);
}

static void BattleSides(void)
{
    const int on = s_battle_sides != kSides_Black;
    const int budget = g_ppu->extraLeftRight;
    int first = -1, last = -1, n = 0;
    for (int y = 0; y < 224; y++)
        if (s_battle_line[y]) { if (first < 0) first = y; last = y; n++; }
    /* One unbroken band of ground lines that ends before the bottom (the menu
     * strip turns BG1 off): a field picture never looks like that. */
    s_battle = n >= 64 && last - first + 1 == n && last < 208;
    /* Some spells drop the ground layer for a few frames (the last bosses'
     * full-screen red flash). While the game is still in battle, the band stays
     * where the ground last was and the sides blur whatever the picture shows
     * there. */
    static int band_n;
    const int in_battle = InBattle();
    if (s_battle) { s_band_first = first; band_n = n; s_band_end = last + 1; }
    else if (!in_battle) s_band_first = -1;
    else if (s_band_first >= 0 && !s_active && !(g_ppu->inidisp & 0x80)) { s_battle = 1; first = s_band_first; n = band_n; }
    if (!on || !s_battle || s_active || !budget || !g_ppu->renderBuffer) return;
    const int h = n, w = 256 + 2 * budget, stride = (int)(g_ppu->renderPitch / 4);
    uint32_t *top = (uint32_t *)&g_ppu->renderBuffer[(size_t)first * g_ppu->renderPitch];
    uint32_t small[kBlurH][kBlurW];
    SnesBlurBorders_Compute(top + budget, stride, 256, h, small);
    static uint32_t *big;
    static int big_n;
    if (big_n < w * h) { free(big); big = (uint32_t *)malloc(sizeof(uint32_t) * (size_t)(w * h)); big_n = big ? w * h : 0; }
    if (!big) return;
    SnesBlurBorders_Upsample(small, big, w, h);
    for (int y = 0; y < h; y++) {
        uint32_t *row = top + (size_t)y * (size_t)stride;
        if (!s_bside[0]) memcpy(row, big + (size_t)y * w, sizeof(uint32_t) * (size_t)budget);
        if (!s_bside[1]) memcpy(row + budget + 256, big + (size_t)y * w + budget + 256, sizeof(uint32_t) * (size_t)budget);
    }
}

int BofWideInBattle(void) { return s_battle; }

/* Widescreen battles: the ground continues with its own tiles (engine
 * snes/ws_picture_extend.h, the wide method). */
static WsPictureExtension s_ext;
static int s_ext_side;   /* its columns a side */

/* All 103 grounds were looked at, at 16:9, 21:9 and 32:9 (2026-12-22). On these sides the engine's first method looks
 * better: the wide one ends the wall early or bends it. By ground number ($7E:0C88), not by picture: some grounds are
 * one picture in several colours. from: the least side width, in tiles, where that shows. */
static const struct { uint8_t ground, side, from; } kFirstMethod[] = {
    {0x10, 1, 16}, {0x23, 1, 16}, {0x2C, 1, 16}, {0x30, 1, 16}, {0x33, 1, 16}, {0x34, 1, 16}, {0x36, 0, 16},
    {0x3E, 1, 16}, {0x48, 1, 16}, {0x4B, 0, 0}, {0x4D, 0, 0}, {0x53, 1, 16}, {0x65, 1, 16},
};

static bool BattleExtend(const struct Ppu *ppu, int number, int side)
{
    static int method = -1;   /* BOF_WS_SIDES_METHOD=1 or 2: one method everywhere, for side-by-side tests */
    if (method < 0) { const char *e = getenv("BOF_WS_SIDES_METHOD"); method = e ? atoi(e) : 0; }
    if (!WsPictureExtendLayerWith(ppu, 0, 4, 32, 0, 32, 20, side, method == 1 ? NULL : &kWsPictureWide, &s_ext)) return false;
    if (method) return true;
    static WsPictureExtension first;
    int have = 0;
    for (size_t i = 0; i < sizeof kFirstMethod / sizeof *kFirstMethod; i++) {
        if (kFirstMethod[i].ground != number || side < kFirstMethod[i].from) continue;
        if (!have && !WsPictureExtendLayer(ppu, 0, 4, 32, 0, 32, 20, side, &first)) break;
        have = 1;
        const int right = kFirstMethod[i].side;
        s_ext.score[right] = first.score[right];
        memcpy(right ? s_ext.right : s_ext.left, right ? first.right : first.left, sizeof s_ext.left);
    }
    /* The last boss is part of this ground, at its left edge: let the arms end, but do not start a second one. The
     * right side is all black, so its tiles are the empty ones. */
    enum { kBossGround = 0x5D, kBossReach = 5 };
    if (number == kBossGround)
        for (int row = 0; row < s_ext.rows; row++)
            for (int col = 0; col < side - kBossReach; col++)
                s_ext.left[row * side + col] = s_ext.right[row * side + side - 1];
    return true;
}
static WsShadowSource BattleProvide(void *context, uint32_t tx, uint32_t ty, uint16_t *entry)
{
    (void)context;
    /* Override, not MarginOverride: when a hit shakes the screen by 3 pixels, the tile across the edge is a side tile.
     * A ripple can pull in what lies past the last side tile: that tile again. */
    int col = (int)tx - (int)(kBias >> 3) - 32;
    if (col < -s_ext_side) col = -s_ext_side; else if (col > 31 + s_ext_side) col = 31 + s_ext_side;
    return WsPictureExtensionEntry(&s_ext, col, (int)ty - (int)(kBias >> 3), entry) ? kWsShadowOverride : kWsShadowMiss;
}
static void BattlePolicy(const struct Ppu *ppu)
{
    static uint64_t key;
    static int key_side, key_ground, key_dark;
    static uint16_t key_colours[128];
    s_bside[0] = s_bside[1] = 0;
    if (s_bg3_wide) {
        s_bg3_wide = 0;
        PpuSetWidescreenBg3Widen(g_ppu, 0);
        PpuSetWidescreenLayerClampBand(g_ppu, 2, 0, 0);
    }
    if (s_battle_sides != kSides_Art || !s_battle || s_active) return;
    const int dark = !(ppu->inidisp & 15);
    if (dark && !InBattle()) return;
    const int budget = g_ppu->extraLeftRight, side = (budget + 15) >> 3, ground = BattleLine(ppu);
    if (!budget) return;
    if (ground) {
        const uint64_t k = WsPictureLayerKey(ppu, 0, 4, 32, 0, 32, 20);
        const int number = g_ram[0x0C88];   /* $94:ED23 */
        /* The sides take up to 60 ms at 32:9, so they are made while the screen is still black before the fight. The
         * solver looks at colours: if those changed before the first frame that shows, it runs again. */
        const int recoloured = key_dark && memcmp(key_colours, ppu->cgram, sizeof key_colours) != 0;
        if (k != key || side != key_side || number != key_ground || recoloured) {
            key = 0;
            const uint64_t t0 = SDL_GetPerformanceCounter();
            if (!BattleExtend(ppu, number, side)) return;
            const double ms = 1000.0 * (double)(SDL_GetPerformanceCounter() - t0) / (double)SDL_GetPerformanceFrequency();
            /* Hand touch-ups, optional: battle_sides/<key>.txt beside the exe. */
            char name[64], path[1100];
            snprintf(name, sizeof name, "battle_sides/%016llx.txt", (unsigned long long)k);
            if (snesrecomp_exe_dir_path(name, path, sizeof path)) {
                if (getenv("BOF_WS_SIDES_SAVE")) WsPictureExtensionSave(&s_ext, k, path);
                WsPictureExtensionTouchUp(&s_ext, k, path);
            }
            fprintf(stderr, "[bof_ws] battle sides %016llx: ground %02X, %.1f/%.1f, %d tiles, %.1f ms%s\n", (unsigned long long)k, number, s_ext.score[0], s_ext.score[1], side, ms, dark ? " while black" : "");
            key = k; key_side = s_ext_side = side; key_ground = number;
            memcpy(key_colours, ppu->cgram, sizeof key_colours);
        }
        key_dark = dark;
    } else if (!key || side != key_side || !InBattle()) return;
    if (dark) return;
    /* Lightning and the last bosses' red flash take the ground off for a few frames: the sides stay open then
     * and show the same flat colour as the picture. */
    s_bside[0] = s_bside[1] = budget;
    if (ground) {
        const uint32_t x = ppu->hScroll[0] & 0x1FF, y = ((ppu->vScroll[0] & 0x3FF) - 0x300) & 0x3FF;
        const int yy = y >= 0x200 ? (int)y - 0x400 : (int)y;
        WsShadowSetWorld(0, x + kBias, (uint32_t)(yy + kBias));
        WsShadowSetScroll(0, ppu->hScroll[0], ppu->vScroll[0]);
        WsShadowSetWorldProvider(0, BattleProvide, NULL, true);
        WsShadowSetBlankTile(0, -1);
        WsShadowFrame(g_ppu);
    }
    /* Mote is drawn on the ground layer and charges by scrolling it right off the picture. The other half of the
     * 512-pixel map is empty, so the map itself is the right thing at the sides, as long as it does not come round. */
    const int flying = !ground && (ppu->screenEnabled[0] & 1) && ppu->bgXsc[0] == 0x51 && budget <= 128;
    if (flying) WsShadowUseVram(0);
    PpuSetExtraSideSpace(g_ppu, s_bside[0], s_bside[1], 0);
    /* Blizzard and its kind put the ground on the sub screen and scroll a repeating 256-pixel pattern over it on BG3,
     * which simply goes on at the sides (not below, where BG3 holds the menu text). */
    s_bg3_wide = ground && !(ppu->screenEnabled[0] & 1) && (ppu->screenEnabled[0] & 4);
    PpuSetWidescreenLayerClamp(g_ppu, ground || flying ? (s_bg3_wide ? 0x0A : 0x0E) : 0x0F);
    if (s_bg3_wide) {
        PpuSetWidescreenBg3Widen(g_ppu, 1);
        PpuSetWidescreenLayerClampBand(g_ppu, 2, (uint8_t)s_band_end, 240);
    }
}

static void Observe(const struct Ppu *ppu, unsigned line, void *context)
{
    (void)context;
    if (line >= 1 && line <= 224) s_battle_line[line - 1] = (uint8_t)BattleLine(ppu);
    if (line != kObserveLine) return;
    FieldPolicy(ppu);
    BattlePolicy(ppu);
    if (s_active || s_bside[0] || s_bside[1]) ppu_renderRasterLine(g_ppu, (int)line);
}

/* BOF_WS_SHOT=<frame>[,<frame>...]: write the presented picture of those
 * frames as ws-<n>.ppm (n counted from the first frame drawn) (full width) into BOF_WS_SHOT_DIR or the working
 * folder; "+N,+M" counts from the first frame drawn (runs from a state). Headless tests use it; nothing else does. */
static void ShotMaybe(void)
{
    static const char *list;
    static int init, base = -1;
    if (!init) { init = 1; list = getenv("BOF_WS_SHOT"); }
    if (!list || !g_ppu || !g_ppu->renderBuffer) return;
    if (base < 0) base = snes_frame_counter;
    int hit = !strcmp(list, "all");
    for (const char *p = list; *p && !hit; ) {
        const int rel = *p == '+';
        const int n = atoi(p + rel);
        if ((rel ? snes_frame_counter - base : snes_frame_counter) == n) { hit = 1; break; }
        p = strchr(p, ',');
        if (!p) break;
        p++;
    }
    if (!hit) return;
    const char *dir = getenv("BOF_WS_SHOT_DIR");
    char path[1200];
    static int nopic = -1;   /* BOF_WS_SHOT_NOPIC: sidecar and tiles only (long replays) */
    if (nopic < 0) nopic = getenv("BOF_WS_SHOT_NOPIC") != NULL;
    FILE *f;
    if (!nopic) {
        snprintf(path, sizeof path, "%s%sws-%d.ppm", dir ? dir : "", dir ? "/" : "", snes_frame_counter - base);
        f = fopen(path, "wb");
        if (!f) return;
        const int budget = g_ppu->extraLeftRight, w = 256 + 2 * budget;
        fprintf(f, "P6\n%d 224\n255\n", w);
        for (int y = 0; y < 224; y++) {
            const uint8_t *row = &g_ppu->renderBuffer[(size_t)y * g_ppu->renderPitch];
            for (int x = 0; x < w; x++) {
                const uint8_t px[3] = {row[x * 4 + 2], row[x * 4 + 1], row[x * 4 + 0]};
                fwrite(px, 1, 3, f);
            }
        }
        fclose(f);
    }
    /* Sidecar for the walk check: the picture's BG1 camera and side width. */
    snprintf(path, sizeof path, "%s%sws-%d.txt", dir ? dir : "", dir ? "/" : "", snes_frame_counter - base);
    f = fopen(path, "w");
    if (f) {
        fprintf(f, "%d %d %d %d %X %d\n", s_active ? s_cam_x : 0, s_active ? s_cam_y : 0, s_active ? s_side : 0,
                s_active, W(0x0C8E), s_bright);
        fclose(f);
    }
    /* BOF_WS_SHOT_TILES=1: ws-N.tiles, the tile check's input. Per widened layer,
     * every native cell as VRAM holds it and every side cell as the provider
     * gives it, keyed by world tile: palette cycling and tile animation cannot
     * blur a tile-level comparison. Record: int16 tx, int16 ty, uint16 entry,
     * uint8 layer | native << 1. */
    static int tiles = -1;
    if (tiles < 0) tiles = !getenv("BOF_WS_SHOT_TILES") ? 0 : getenv("BOF_WS_SHOT_TILES")[0] == '2' ? 1 : 15;   /* 2: fades too */
    if (!tiles || !s_active || s_bright < tiles) return;
    snprintf(path, sizeof path, "%s%sws-%d.tiles", dir ? dir : "", dir ? "/" : "", snes_frame_counter - base);
    f = fopen(path, "wb");
    if (!f) return;
    const int wrap = s_world ? 0x3FF : 0xFFFF;
    for (int layer = 0; layer < s_tile_layers; layer++) {
        const int cx = s_tcam[layer][0], cy = s_tcam[layer][1], side = s_side;
        for (int ty = (cy >> 3); ty * 8 < cy + 224; ty++) {
            for (int tx = ((cx - side) >> 3); tx * 8 < cx + 256 + side; tx++) {
                const int sx = tx * 8 - cx, sy = ty * 8 - cy;
                const int native = sx >= 0 && sx <= 248 && sy >= 0 && sy <= 216;
                const int margin = (sx + 8 <= 0 && sx >= -side) || (sx >= 256 && sx + 8 <= 256 + side);
                if (!native && !margin) continue;
                uint16_t e;
                if (native) e = Native(g_ppu, layer, sx, sy);
                else Side(layer, (uint32_t)(tx * 8 + kBias) >> 3, (uint32_t)(ty * 8 + kBias) >> 3, &e);
                const int16_t rec2[2] = {(int16_t)(tx & wrap), (int16_t)(ty & wrap)};
                const uint8_t fl = (uint8_t)(layer | native << 1);
                fwrite(rec2, 2, 2, f); fwrite(&e, 2, 1, f); fwrite(&fl, 1, 1, f);
            }
        }
    }
    fclose(f);
}

static void DrawPicture(void)
{
    if (!g_ppu || !g_ppu->extraLeftRight) {
        s_streak = 0;
        BofWaveDrawFrame(NULL, NULL);
        return;
    }
    /* Run-ahead's hidden frames draw nothing and say nothing about the
     * picture: they keep the proof and the side areas as they are. */
    if (!PpuPixelsRequested()) {
        BofWaveDrawFrame(NULL, NULL);
        return;
    }
    if (s_log < 0) s_log = getenv("BOF_WS_LOG") ? atoi(getenv("BOF_WS_LOG")) : 0;
    /* The margin audit keys tiles by sheet pixel; a map change starts a new
     * run so one map is never judged against another's picture. */
    {
        static int audit = -1;
        static unsigned key = ~0u;
        if (audit < 0) audit = getenv("SNESRECOMP_WS_AUDIT") && atoi(getenv("SNESRECOMP_WS_AUDIT")) > 0;
        const unsigned k = W(0x0C8E);
        if (audit && k != key) WsShadowAuditBreak();
        key = k;
    }
    WsShadowReset();
    PpuSetExtraSideSpace(g_ppu, 0, 0, 0);
    s_bside[0] = s_bside[1] = 0;
    s_active = 0; s_side = 0;
    CullWindow(0);
    PpuWsSetOamRightHints(g_ppu, NULL);
    PpuWsSetOamLeftHints(g_ppu, NULL);
    PpuWsEnableOamFullX(g_ppu, false);
    BofMotionKeepBuilds(1);
    g_ppu->wsOamMotionGraceOn = 1;
    const int budget = g_ppu->extraLeftRight;
    if (g_ppu->renderBuffer)
        for (int y = 0; y < 224; y++) {
            uint32_t *row = (uint32_t *)&g_ppu->renderBuffer[(size_t)y * g_ppu->renderPitch];
            memset(row, 0, sizeof(uint32_t) * (size_t)budget);
            memset(row + budget + 256, 0, sizeof(uint32_t) * (size_t)budget);
        }
    memset(s_battle_line, 0, sizeof s_battle_line);
    BofWaveDrawFrame(Observe, NULL);
    BattleSides();
}

/* Reduce flashing (src/bof_flash.c) measures the drawn picture; when it is to be shown darker, the lines are drawn
 * once more from the same registers, with the side areas and layer policies the first draw settled on. */
void BofWideDrawPpuFrame(void)
{
    DrawPicture();
    if (!g_ppu || !PpuPixelsRequested()) return;
    const int dim = BofFlashMeasure();
    if (dim < 15) {
        g_bof_flash_dim = dim;
        BofWaveDrawFrame(NULL, NULL);
        if (g_ppu->extraLeftRight) BattleSides();
        BofFlashMeasure();
        g_bof_flash_dim = 15;
    }
    ShotMaybe();
}
