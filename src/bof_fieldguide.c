/* M14 Field Guide: the automap recorder, the bestiary's game tables, "return later" notes, and where all of it
 * is kept. The pause panel that shows it is src/bof_fieldguide_ui.c.
 *
 * What is recorded, every real field frame (never a run-ahead frame; after_run_frame only sees real ones):
 *   - explored cells: the 16x16 metatiles of the global chunk sheet ($7E:8000, src/bof_widescreen.c) whose
 *     centre lies in the native 256x224 view (BG1 camera $0CC6/$0CC9) and, off the world map, on the hero's
 *     island of chunks. The sheet is global, so a sheet position is a stable key for a place. Recording runs
 *     whether or not the panel is ever opened, and the view is native at every aspect, so the map is a fact
 *     about the playthrough, not about the display;
 *   - with each explored cell, its walk attribute: the same lookup the walk check makes ($8F:EA67 -> $8F:F67A:
 *     sheet chunk -> block byte + three flag planes -> metatile -> $7E:5500 nibble), read through the BG1
 *     layer's own pointers ($0D00/$0D03/$0D0C/$0D0E), and whether the metatile is the chest metatile
 *     (metatile 1 in houses and dungeons, $80:CFC5). Stored per cell, so a room draws later without its tiles;
 *   - doors used (the record whose source is where the hero stood the frame before the map changed, with that
 *     destination; records at $A7:AA00, format from $87:ABE2) and maps entered;
 *   - enemies seen / defeated in this playthrough (src/bof_stats.c's hooks at $84:8188 and $84:C16D);
 *   - "return later" notes: field objects of type $CC or $126 with kind 3 -- exactly the objects the field
 *     abilities set a flag on ($87:86CA, $87:9CED: `LDA $39,X; JSL $84:E2CE`) -- seen on screen. A note is solved
 *     when the object's own flag ($7E:54E0 + flag>>3, bit flag&7, tested by $84:E2AF) is set. Which character's
 *     ability it needs is not traced, so the note says only "return later".
 * Nothing here writes guest memory: it is read-only, the game stays bit-identical.
 *
 * Where it is kept (per playthrough, like the game's own saves):
 *   - <SRAM path>.fieldguide beside the game's SRAM: one record per save slot, keyed by the slot and the SHA-256
 *     of that slot's $500-byte block as the game wrote it. An in-game save ($80:FC8E) stores the live record with
 *     the slot; loading a slot ($80:FC5C) brings back the record whose digest matches the SRAM block (any slot:
 *     the game menu's copy keeps working), else an empty one (a save made before the Field Guide). A new game
 *     starts empty. Written to .tmp, read back, the old file kept as .bak, then renamed over.
 *   - save states and rewind carry the live record in a chunk after the beam driver's (BofFieldGuideStateSave);
 *     a state without it (older builds) leaves the record as it is. Run-ahead rollbacks carry nothing.
 */
#include "bof_fieldguide.h"
#include "bof_definitive.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#include "beam_frame_driver.h"
#include "common_rtl.h"
#include "host_paths.h"
#include "sha256.h"
#include "snes/ppu.h"
#include "snes/saveload.h"
#include "snes/snes.h"
#include "snes_settings_menu.h"
#include "snes_osd.h"
#include "desktop/sdl_compat.h"
#include "bof_stats.h"
#include "runner_input.h"

extern int snes_frame_counter;

/* ============================================================== bus reads */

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
static uint16_t Ind16(uint32_t ptr, uint16_t y) { return Rd16((ptr & 0xFF0000) | (uint16_t)(ptr + y)); }
static uint16_t W(uint32_t a) { return (uint16_t)(g_ram[a] | g_ram[a + 1] << 8); }

/* ============================================================== the record */

typedef struct FgData {
    FgChunk *chunk[kFgChunks];
    uint8_t door_used[0x10000 / 8];   /* by record offset in bank $A7 */
    uint8_t map_entered[0x200 / 8];
    uint8_t enemy_seen[kFgEnemies / 8], enemy_defeated[kFgEnemies / 8];
    FgNote notes[kFgNotesMax];
    int nnotes;
    /* Where the hero last walked the field, so the map has a centre when the guide opens in a battle or menu. */
    int here_valid;
    uint16_t here_map, here_x, here_y;
    uint8_t here_kind;
} FgData;

static FgData s_live;
static int s_log = -1;

static void data_clear(FgData *d)
{
    for (int i = 0; i < kFgChunks; i++) { free(d->chunk[i]); d->chunk[i] = NULL; }
    memset(d->door_used, 0, sizeof d->door_used);
    memset(d->map_entered, 0, sizeof d->map_entered);
    memset(d->enemy_seen, 0, sizeof d->enemy_seen);
    memset(d->enemy_defeated, 0, sizeof d->enemy_defeated);
    d->nnotes = 0;
    d->here_valid = 0; d->here_kind = 0; d->here_map = d->here_x = d->here_y = 0;
}

static FgChunk *chunk_get(FgData *d, int idx)
{
    if (idx < 0 || idx >= kFgChunks) return NULL;
    if (!d->chunk[idx]) d->chunk[idx] = (FgChunk *)calloc(1, sizeof(FgChunk));
    return d->chunk[idx];
}

static int bit(const uint8_t *b, int i) { return (b[i >> 3] >> (i & 7)) & 1; }
static void set_bit(uint8_t *b, int i) { b[i >> 3] |= (uint8_t)(1u << (i & 7)); }

int BofFgCellSeen(int c, int cx, int cy) { const FgChunk *k = c >= 0 && c < kFgChunks ? s_live.chunk[c] : NULL; return k ? bit(k->seen, cy * 16 + cx) : 0; }
int BofFgCellChest(int c, int cx, int cy) { const FgChunk *k = c >= 0 && c < kFgChunks ? s_live.chunk[c] : NULL; return k ? bit(k->chest, cy * 16 + cx) : 0; }
int BofFgCellAttr(int c, int cx, int cy)
{
    const FgChunk *k = c >= 0 && c < kFgChunks ? s_live.chunk[c] : NULL;
    if (!k) return 0;
    const int i = cy * 16 + cx;
    return (i & 1) ? k->attr[i >> 1] & 15 : k->attr[i >> 1] >> 4;
}
const FgChunk *BofFgChunk(int c) { return c >= 0 && c < kFgChunks ? s_live.chunk[c] : NULL; }
int BofFgDoorUsed(uint16_t off) { return bit(s_live.door_used, off); }
int BofFgMapEntered(int map) { return map >= 0 && map < 0x200 ? bit(s_live.map_entered, map) : 0; }
int BofFgEnemySeen(int id) { return id >= 0 && id < kFgEnemies ? bit(s_live.enemy_seen, id) : 0; }
int BofFgEnemyDefeated(int id) { return id >= 0 && id < kFgEnemies ? bit(s_live.enemy_defeated, id) : 0; }
int BofFgNoteCount(void) { return s_live.nnotes; }
const FgNote *BofFgNote(int i) { return i >= 0 && i < s_live.nnotes ? &s_live.notes[i] : NULL; }
int BofFgNoteSolved(const FgNote *n) { return (g_ram[0x54E0 + (n->flag >> 3)] >> (n->flag & 7)) & 1; }

/* ---- serialization: one blob format for the sidecar and the state chunk ----- */

typedef struct Buf { uint8_t *p; size_t n, cap; int bad; } Buf;
static void put(Buf *b, const void *src, size_t n)
{
    if (b->n + n > b->cap) {
        size_t cap = b->cap ? b->cap * 2 : 4096;
        while (cap < b->n + n) cap *= 2;
        uint8_t *q = (uint8_t *)realloc(b->p, cap);
        if (!q) { b->bad = 1; return; }
        b->p = q; b->cap = cap;
    }
    memcpy(b->p + b->n, src, n);
    b->n += n;
}
static void put16(Buf *b, unsigned v) { uint8_t t[2] = { (uint8_t)v, (uint8_t)(v >> 8) }; put(b, t, 2); }
static void put32(Buf *b, uint32_t v) { uint8_t t[4] = { (uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24) }; put(b, t, 4); }

typedef struct Rdr { const uint8_t *p; size_t n, at; int bad; } Rdr;
static const uint8_t *take(Rdr *r, size_t n) { if (r->bad || r->at + n > r->n) { r->bad = 1; return NULL; } const uint8_t *q = r->p + r->at; r->at += n; return q; }
static unsigned get8(Rdr *r) { const uint8_t *q = take(r, 1); return q ? q[0] : 0; }
static unsigned get16(Rdr *r) { const uint8_t *q = take(r, 2); return q ? (unsigned)(q[0] | q[1] << 8) : 0; }
static uint32_t get32(Rdr *r) { const uint8_t *q = take(r, 4); return q ? (uint32_t)q[0] | (uint32_t)q[1] << 8 | (uint32_t)q[2] << 16 | (uint32_t)q[3] << 24 : 0; }

enum { kBlobMagic = 0x31444746u /* "FGD1" */ };

static void data_write(Buf *b, const FgData *d)
{
    put32(b, kBlobMagic);
    unsigned n = 0;
    for (int i = 0; i < kFgChunks; i++) if (d->chunk[i]) n++;
    put16(b, n);
    for (int i = 0; i < kFgChunks; i++) {
        const FgChunk *k = d->chunk[i];
        if (!k) continue;
        put16(b, (unsigned)i);
        put(b, &k->kind, 1); put(b, &k->pad, 1); put16(b, k->map);
        put(b, k->seen, 32); put(b, k->chest, 32); put(b, k->attr, 128);
    }
    n = 0;
    for (int i = 0; i < 0x10000; i++) if (bit(d->door_used, i)) n++;
    put16(b, n);
    for (int i = 0; i < 0x10000; i++) if (bit(d->door_used, i)) put16(b, (unsigned)i);
    put(b, d->map_entered, sizeof d->map_entered);
    put(b, d->enemy_seen, sizeof d->enemy_seen);
    put(b, d->enemy_defeated, sizeof d->enemy_defeated);
    put16(b, (unsigned)d->nnotes);
    for (int i = 0; i < d->nnotes; i++) {
        const FgNote *t = &d->notes[i];
        put16(b, t->x); put16(b, t->y); put16(b, t->map); put(b, &t->flag, 1); put(b, &t->pieces, 1);
    }
    put(b, &(uint8_t){ (uint8_t)(d->here_valid ? 1 : 0) }, 1); put(b, &d->here_kind, 1);
    put16(b, d->here_map); put16(b, d->here_x); put16(b, d->here_y);
}

/* Reads a blob into `d` (cleared first). Returns 0 on a malformed blob, leaving `d` empty. */
static int data_read(FgData *d, const uint8_t *p, size_t len)
{
    Rdr r = { p, len, 0, 0 };
    data_clear(d);
    if (get32(&r) != kBlobMagic) return 0;
    unsigned n = get16(&r);
    for (unsigned i = 0; i < n && !r.bad; i++) {
        const unsigned idx = get16(&r);
        const uint8_t *q = take(&r, 4 + 32 + 32 + 128);
        if (!q || idx >= kFgChunks) { r.bad = 1; break; }
        FgChunk *k = chunk_get(d, (int)idx);
        if (!k) { r.bad = 1; break; }
        k->kind = q[0]; k->pad = q[1]; k->map = (uint16_t)(q[2] | q[3] << 8);
        memcpy(k->seen, q + 4, 32); memcpy(k->chest, q + 36, 32); memcpy(k->attr, q + 68, 128);
    }
    n = get16(&r);
    for (unsigned i = 0; i < n && !r.bad; i++) set_bit(d->door_used, (int)get16(&r));
    const uint8_t *q = take(&r, sizeof d->map_entered);
    if (q) memcpy(d->map_entered, q, sizeof d->map_entered);
    q = take(&r, sizeof d->enemy_seen);
    if (q) memcpy(d->enemy_seen, q, sizeof d->enemy_seen);
    q = take(&r, sizeof d->enemy_defeated);
    if (q) memcpy(d->enemy_defeated, q, sizeof d->enemy_defeated);
    n = get16(&r);
    if (n > kFgNotesMax) r.bad = 1;
    for (unsigned i = 0; i < n && !r.bad; i++) {
        FgNote *t = &d->notes[i];
        t->x = (uint16_t)get16(&r); t->y = (uint16_t)get16(&r); t->map = (uint16_t)get16(&r);
        t->flag = (uint8_t)get8(&r); t->pieces = (uint8_t)get8(&r);
        d->nnotes = (int)i + 1;
    }
    d->here_valid = get8(&r) == 1; d->here_kind = (uint8_t)get8(&r);
    d->here_map = (uint16_t)get16(&r); d->here_x = (uint16_t)get16(&r); d->here_y = (uint16_t)get16(&r);
    if (r.bad || r.at != r.n) { data_clear(d); return 0; }
    return 1;
}

/* ============================================================== cell classes */

/* Per tileset kind, attribute value -> class, from the walk handler tables at $8F:EAB6 (world), $EB51 (town),
 * $EBA5 (house) and $EBE3 (dungeon) that $8F:EA67 jumps through, read with the walker the hero is on foot
 * (+$23 = 0, +$81 = 0, $7E:5030 = 0, $100E = 0). Carry SET means the step is allowed: the hero stands on value 0
 * in every one of the 83 playtest marks, and every kind's handler for 0 ends in SEC; the world's value 9 (the
 * sea, 9549 of the cells around mark 1797401097) passes only in a travel mode. Handlers that pass except when the
 * walker already stands on the partner value (`LDA $23; CMP #6` / `#2`) are one-way edges (ledges, stairs). */
static const uint8_t kClass[4][16] = {
    /* world */ { 1, 2, 3, 2, 2, 2, 3, 1, 1, 2, 1, 1, 1, 1, 1, 2 },
    /* town */  { 1, 2, 2, 2, 1, 2, 1, 1, 1, 1, 1, 1, 2, 1, 2, 2 },
    /* house */ { 1, 2, 3, 2, 2, 2, 3, 1, 1, 1, 2, 2, 2, 2, 2, 2 },
    /* dungeon*/{ 1, 2, 3, 1, 2, 2, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1 },
};

int BofFgClass(int kind, int attr)
{
    if (kind < 0 || kind > 4 || attr < 0 || attr > 15) return kFgCell_Unknown;
    return kClass[kind > 3 ? 3 : kind][attr];
}

/* ============================================================== the game's tables */

int BofFgDoors(int map, FgDoor *out, int cap)
{
    if (map < 0 || map >= 0x200) return 0;
    uint16_t x = Rd16(0xA7AA00u + (uint32_t)map * 2);
    if (!x) return 0;
    x = (uint16_t)(x + Rd(0xA70000u | x) + 1);   /* $87:ABEE: skip the first list (its own byte count) */
    const int n = Rd(0xA70000u | x);
    x++;
    int got = 0;
    for (int i = 0; i < n && got < cap; i++, x = (uint16_t)(x + 11)) {
        FgDoor *d = &out[got++];
        d->offset = x;
        d->sx = Rd16(0xA70000u | x); d->sy = Rd16(0xA70000u | (uint16_t)(x + 2));
        d->dx = Rd16(0xA70000u | (uint16_t)(x + 4)); d->dy = Rd16(0xA70000u | (uint16_t)(x + 6));
        d->dst_map = Rd16(0xA70000u | (uint16_t)(x + 8)) & 0x7FFF;
    }
    return got;
}

/* $80:CFC5's chest list walk, for any map. $8A:A000 + map*2 holds an offset from $8A:A000 (0 = no chests); there,
 * the flag byte index into $7E:5400, then up to 8 entries of 6 bytes: x (bit 0 = last entry), y (low nibble = the
 * chest's look), item. Entry i's opened bit is $81:9AC2[i] in that byte. Checked against the 336 chests of the
 * randomizer's verified list (Frog Keep 1F = map $0D: four chests). */
int BofFgChests(int map, FgChest *out, int cap)
{
    if (map < 0 || map >= 0x200) return 0;
    const uint16_t off = Rd16(0x8AA000u + (uint32_t)map * 2);
    if (!off) return 0;
    const uint32_t base = 0x8AA000u + off;
    const unsigned flag_byte = Rd(base);
    int got = 0;
    for (int i = 0; i < 8 && got < cap; i++) {
        const uint32_t e = base + 1 + (uint32_t)i * 6;
        const uint16_t w0 = Rd16(e), w1 = Rd16(e + 2);
        out[got].x = (uint16_t)(w0 & 0xFFF0); out[got].y = (uint16_t)(w1 & 0xFFF0);
        out[got].opened = (Rd(0x7E5400u + flag_byte) & Rd(0x819AC2u + (unsigned)i)) ? 1 : 0;
        got++;
        if (w0 & 1) break;
    }
    return got;
}

/* Game text to ASCII: A-Z $C1-$DA, a-z $81-$9A, space $7F, the rest of printable ASCII as itself. */
static void decode_name(uint32_t addr, int len, char *out, size_t cap)
{
    size_t o = 0;
    for (int i = 0; i < len && o + 1 < cap; i++) {
        const uint8_t c = Rd(addr + (uint32_t)i);
        if (!c) break;
        char ch = c >= 0xC1 && c <= 0xDA ? (char)('A' + c - 0xC1) : c >= 0x81 && c <= 0x9A ? (char)('a' + c - 0x81)
                : c == 0x7F ? ' ' : (c >= 32 && c < 127) ? (char)c : '?';
        out[o++] = ch;
    }
    while (o > 0 && out[o - 1] == ' ') o--;
    out[o] = 0;
}

void BofFgItemName(int item, char *out, size_t cap)
{
    if (item <= 0 || item > 255) { snprintf(out, cap, "-"); return; }
    decode_name(0xA7F200u + (uint32_t)item * 14, 8, out, cap);
    if (!out[0]) snprintf(out, cap, "-");
}

/* With the Definitive field changes (src/bof_definitive.c) the list has a 16th place, Prima (name 22, map $0FD),
 * whose flag is $FF. */
enum { kPlaces = 15 };
int BofFgPlaceCount(void) { return BofDeFieldOn() ? kPlaces + 1 : kPlaces; }
void BofFgPlaceName(int i, char *out, size_t cap)
{
    const unsigned n = i == kPlaces ? 22u : Rd(0x87CE94u + (unsigned)i);   /* $87:CE68 -> $80:E25D: name n at $A7:FB00 + 8n */
    decode_name(0xA7FB00u + n * 8, 8, out, cap);
}
int BofFgPlaceVisited(int i)
{
    const unsigned f = 0xF0u + (unsigned)i;            /* $80:CE64: flag byte $7E:5480 + f>>3, bit f&7 */
    return (g_ram[0x5480 + (f >> 3)] >> (f & 7)) & 1;
}
/* $80:D450 (run with DB = $81 as a map is entered) sets bit i of $7E:549E, i.e. flag $F0 + i, when the map is
 * entry i of the list at $81:90B7 (count, then map words). So list entry i is the town of warp entry i. Checked
 * headless: walking from the world map into map $037 set bit 1 (the warp list's second name). */
int BofFgPlaceOfMap(int map)
{
    const unsigned n = Rd16(0x8190B7u);
    for (unsigned i = 0; i < n && i < kPlaces; i++)
        if (Rd16(0x8190B9u + i * 2) == (unsigned)map) return (int)i;
    if (BofDeFieldOn() && map == 0x0FD) return kPlaces;
    return -1;
}

/* ---- bestiary table ($8B:A000 records, rewards $8B:9C00, drops $8B:BEA0, groups $8B:B000/B100/B300) ---- */

static FgEnemy s_enemy[kFgEnemies];
static int s_world_groups_done;

static void add_formation(int f, int where_map, int world, int story)
{
    const uint16_t p = Rd16(0x8BB900u + (uint32_t)f * 2);
    uint16_t x = p;
    for (int k = 0; k < 8; k++, x = (uint16_t)(x + 3)) {
        /* Entries sit at $8B:B900 + pointer ($94 loader reads `LDA $8BB900,X`): enemy, count, flags (bit 0 = last). */
        const int e = Rd(0x8BB900u + x), flags = Rd(0x8BB900u + (uint16_t)(x + 2));
        FgEnemy *en = &s_enemy[e];
        en->used = 1;
        if (world) en->world = 1;
        if (story) en->story = 1;
        if (where_map > 0) {
            int dup = 0;
            for (int i = 0; i < en->nmaps; i++) if (en->maps[i] == where_map) dup = 1;
            if (!dup && en->nmaps < (int)(sizeof en->maps / sizeof en->maps[0])) en->maps[en->nmaps++] = (uint16_t)where_map;
        }
        if (flags & 1) break;
    }
}

static void build_enemies(void)
{
    memset(s_enemy, 0, sizeof s_enemy);
    for (int id = 0; id < kFgEnemies; id++) {
        FgEnemy *e = &s_enemy[id];
        const uint32_t r = 0x8BA000u + (uint32_t)id * 31;
        if (((r & 0xFFFF) < 0x8000)) break;   /* past the bank */
        decode_name(r, 8, e->name, sizeof e->name);
        const unsigned hp = Rd16(r + 9), cut = Rd(r + 0x1B);
        e->hp = cut == 0xFF ? hp : hp - (hp >> 4) * (cut & 15);   /* the loader's effective HP ($84:821D) */
        e->ap = Rd16(r + 0x0B);
        e->level = Rd(r + 0x0D);
        const unsigned lvl = Rd(r + 0x14), mult = Rd(r + 0x1A) >> 4;
        const uint32_t rw = 0x8B9C00u + lvl * 5;
        e->exp = Rd16(rw) * mult;
        e->gold = Rd16(rw + 2) * mult;
        const unsigned set = Rd(rw + 4);
        e->drop_common = Rd(0x8BBEA0u + set * 2);
        e->drop_rare = Rd(0x8BBEA0u + set * 2 + 1);
        e->drop_chance256 = Rd(0x81F38Fu + (Rd(r + 0x18) >> 6)) + 1u;
    }
    for (int m = 1; m < 0x200; m++) {
        const int g = Rd(0x8BB100u + (unsigned)m);
        if (g) for (int k = 0; k < 4; k++) add_formation(Rd(0x8BB300u + (unsigned)g * 4 + (unsigned)k), m, 0, 0);
    }
    for (int s = 1; s < 0x47; s++) add_formation(Rd(0x8BB3FFu + (unsigned)s), 0, 0, 1);
    /* Not shown: the dummy (HP 0) and the invincible story fights (HP $FFFF). */
    for (int id = 0; id < kFgEnemies; id++)
        if (s_enemy[id].used && (Rd16(0x8BA000u + (uint32_t)id * 31 + 9) == 0 || Rd16(0x8BA000u + (uint32_t)id * 31 + 9) == 0xFFFF))
            s_enemy[id].used = 0;
}

/* The world map's groups come from the zone byte of each world chunk ($94:F290: $8B:B000[sheet byte]), so they
 * need the sheet in WRAM: done once a game is running. */
static void world_groups(void)
{
    if (s_world_groups_done || !BofStatsInGame() || !g_ram[0x8000 + 0x21]) return;
    uint8_t zones[256] = { 0 };
    for (int i = 0; i < 0x400; i++) zones[g_ram[0x8000 + i]] = 1;
    for (int z = 0; z < 256; z++) {
        if (!zones[z]) continue;
        const int g = Rd(0x8BB000u + (unsigned)z);
        for (int k = 0; k < 4; k++) {
            const int f = Rd(0x8BB300u + (unsigned)g * 4 + (unsigned)k);
            const uint16_t p = Rd16(0x8BB900u + (uint32_t)f * 2);
            uint16_t x = p;
            for (int j = 0; j < 8; j++, x = (uint16_t)(x + 3)) {
                const int e = Rd(0x8BB900u + x);
                if (Rd16(0x8BA000u + (uint32_t)e * 31 + 9) != 0 && Rd16(0x8BA000u + (uint32_t)e * 31 + 9) != 0xFFFF) {
                    s_enemy[e].used = 1; s_enemy[e].world = 1;
                }
                if (Rd(0x8BB900u + (uint16_t)(x + 2)) & 1) break;
            }
        }
    }
    s_world_groups_done = 1;
}

const FgEnemy *BofFgEnemy(int id)
{
    world_groups();
    return id >= 0 && id < kFgEnemies ? &s_enemy[id] : NULL;
}

/* ============================================================== the recorder */

static uint8_t s_island[kFgChunks];   /* chunks of the hero's island (not on the world map) */
static int s_island_key = -1;
static int s_last_cam_x = -1, s_last_cam_y = -1, s_last_map = -1, s_since_record;
static int s_prev_map = -1, s_prev_x, s_prev_y, s_prev_field;

int BofFgHere(int *map, int *kind, unsigned *x, unsigned *y)
{
    if (!s_live.here_valid) return 0;
    *map = s_live.here_map; *kind = s_live.here_kind; *x = s_live.here_x; *y = s_live.here_y;
    return 1;
}

static int chunk_index(unsigned x, unsigned y, int world)
{
    if (world) return (int)((((y >> 8) & 31) << 5) | ((x >> 8) & 31));
    return (int)(((y >> 8) & 255) << 5 | ((x >> 8) & 31));
}

static int flood(int start, uint8_t *s_island)
{
    memset(s_island, 0, kFgChunks);
    static int stack[kFgChunks];
    int sp = 0, count = 1;
    if (start < 32 * 32 || start >= kFgChunks || !g_ram[0x8000 + start]) return 0;
    s_island[start] = 1;
    stack[sp++] = start;
    while (sp) {
        const int c = stack[--sp], r = c >> 5, col = c & 31;
        for (int dr = -1; dr <= 1; dr++)
            for (int dc = -1; dc <= 1; dc++) {
                const int rr = r + dr, cc = col + dc;
                if (rr < 32 || rr > 255 || cc < 0 || cc > 31) continue;   /* rows 0-31 are the world */
                const int n = rr * 32 + cc;
                if (s_island[n] || !g_ram[0x8000 + n]) continue;
                s_island[n] = 1;
                stack[sp++] = n;
                count++;
            }
    }
    return count;
}

static void flood_island(int start) { flood(start, s_island); }
int BofFgIslandOf(int chunk, uint8_t *mark) { return flood(chunk, mark); }
int BofFgChunkIndex(unsigned x, unsigned y, int world) { return chunk_index(x, y, world); }

/* The walk attribute and metatile of sheet pixel (x, y) through the BG1 layer's pointers ($8F:F964). */
static int attr_at(unsigned x, unsigned y, int world, int *metatile)
{
    if (world) { x &= 0x1FFF; y &= 0x1FFF; }
    const unsigned chunk = g_ram[0x8000 + chunk_index(x, y, world)];
    const uint32_t p40 = Rd24(0x0D00), p43 = Rd24(0x0D03);
    const uint16_t blk = (uint16_t)((chunk << 6) + ((x & 0xE0) >> 5) + ((y & 0xE0) >> 2));
    uint16_t v = (uint16_t)(Ind16(p40, blk) & 0xFF);
    const uint16_t mask = Rd16(0x819B19u + (blk & 7) * 2);
    uint16_t yy = (uint16_t)(W(0x0D0C) + (blk >> 3));
    if (Ind16(p40, yy) & mask) v |= 0x100;
    yy = (uint16_t)(yy + W(0x0D0E));
    if (Ind16(p40, yy) & mask) v |= 0x200;
    yy = (uint16_t)(yy + W(0x0D0E));
    if (Ind16(p40, yy) & mask) v |= 0x400;
    const uint16_t i = (uint16_t)((v << 2) + (((x & 0x10) >> 4) | ((y & 0x10) >> 3)));
    const unsigned m = (Ind16(p43, i) & 0xFF) | (unsigned)g_ram[0xC000 + i] << 8;
    *metatile = (int)m;
    return m < 0x800 ? g_ram[0x5500 + m] & 15 : 0;
}

int BofFgWalkable(unsigned x, unsigned y)
{
    int m;
    const int a = attr_at(x, y, 0, &m), c = BofFgClass(g_ram[0x0C90], a);
    if (a == 8 || a == 9) return 2;   /* leaves the area ($87:AAB0, $87:AB82) */
    return c == kFgCell_Floor || c == kFgCell_Edge || c == kFgCell_Switch;
}

/* The field is on screen and the hero is walking it: not a battle, a menu command, a fade, Mode 7, a special
 * scene (kind 4), or a travel mode whose view is not traced ($7E:5030 bit 1). $0C8A is non-zero while a field
 * message box is open (2 for the length of the intro's lines, 0 once it closes). */
static int field_frame(void)
{
    if (!BofStatsInGame() || g_ram[0x0101] != 2 || g_ram[0x0C89] || (g_ram[0x0088] & 0x80) || g_ram[0x0C8A]) return 0;
    if (g_ram[0x0C90] > 3 || g_ram[0x0DE7] || (g_ram[0x5030] & 2)) return 0;
    if (!g_ppu || (g_ppu->inidisp & 0x80) || (g_ppu->inidisp & 0x0F) < 8 || (g_ppu->bgmode & 7) != 1) return 0;
    return 1;
}

/* The Field Guide opens only here, never over a battle, a message, a menu or a transition. */
int BofFgFreeField(void) { return field_frame(); }

static void scan_notes(int map, int cam_x, int cam_y)
{
    for (unsigned k = 0x1580; k < 0x1A00; k += 0x40) {
        if (!g_ram[k]) continue;
        const unsigned type = W(k + 0x10);
        if ((type != 0xCC && type != 0x126) || (g_ram[k + 0x0E] & 0x0F) != 3) continue;
        const int x = W(k + 6), y = W(k + 9);
        if (x < cam_x || x >= cam_x + 256 || y < cam_y || y >= cam_y + 224) continue;
        const uint8_t flag = g_ram[k + 0x39];
        int found = -1;
        for (int i = 0; i < s_live.nnotes; i++) if (s_live.notes[i].map == map && s_live.notes[i].flag == flag) found = i;
        if (found >= 0) continue;
        if (s_live.nnotes >= kFgNotesMax) return;
        FgNote *n = &s_live.notes[s_live.nnotes++];
        n->x = (uint16_t)x; n->y = (uint16_t)y; n->map = (uint16_t)map; n->flag = flag; n->pieces = 1;
        if (s_log) fprintf(stderr, "[fg] note: map %03X flag %02X at %d,%d (type %X) frame %d\n", map, flag, x, y, type, snes_frame_counter);
    }
}

static void record_view(void)
{
    const int world = W(0x0C8E) == 0, map = W(0x0C8E), kind = g_ram[0x0C90];
    const int cam_x = W(0x0CC6), cam_y = W(0x0CC9);
    const unsigned hx = W(0x1006), hy = W(0x1009);
    if (!world) {
        const int hc = chunk_index(hx, hy, 0);
        if (hc != s_island_key) { flood_island(hc); s_island_key = hc; }
    }
    int added = 0;
    for (int py = cam_y & ~15; py < cam_y + 224; py += 16) {
        if (py + 8 < cam_y) continue;
        for (int px = cam_x & ~15; px < cam_x + 256; px += 16) {
            if (px + 8 < cam_x) continue;
            unsigned x = (unsigned)px, y = (unsigned)py;
            if (world) { x &= 0x1FFF; y &= 0x1FFF; }
            else if (px < 0 || py < 0 || x >= 8192 || y >= 65536) continue;
            const int c = chunk_index(x, y, world);
            if (!world && !s_island[c]) continue;
            if (!g_ram[0x8000 + c]) continue;   /* void */
            FgChunk *k = chunk_get(&s_live, c);
            if (!k) return;
            const int cell = (int)(((y >> 4) & 15) * 16 + ((x >> 4) & 15));
            int metatile;
            const int a = attr_at(x, y, world, &metatile);
            if (!bit(k->seen, cell)) { set_bit(k->seen, cell); added++; }
            uint8_t *ab = &k->attr[cell >> 1];
            *ab = (cell & 1) ? (uint8_t)((*ab & 0xF0) | a) : (uint8_t)((*ab & 0x0F) | a << 4);
            if ((kind == 2 || kind == 3) && metatile == 1) set_bit(k->chest, cell);
            k->kind = (uint8_t)kind;
            k->map = (uint16_t)map;
        }
    }
    scan_notes(map, cam_x, cam_y);
    if (s_log > 1 && added) fprintf(stderr, "[fg] +%d cells map %03X cam %d,%d frame %d\n", added, map, cam_x, cam_y, snes_frame_counter);
}

static void door_check(int map)
{
    if (s_prev_map < 0 || map == s_prev_map || !s_prev_field) return;
    FgDoor doors[256];
    const int n = BofFgDoors(s_prev_map, doors, 256);
    int best = -1, bd = 1 << 30;
    for (int i = 0; i < n; i++) {
        if (doors[i].dst_map != map) continue;
        const int d = abs((int)doors[i].sx - s_prev_x) + abs((int)doors[i].sy - s_prev_y);
        if (d < bd) { bd = d; best = i; }
    }
    if (best >= 0 && bd <= 32) {
        set_bit(s_live.door_used, doors[best].offset);
        if (s_log) fprintf(stderr, "[fg] door %04X used: map %03X -> %03X frame %d\n", doors[best].offset, s_prev_map, map, snes_frame_counter);
    }
}

/* ============================================================== slots and the sidecar */

enum { kSlots = 3, kSlotBlock = 0x500, kSlotStride = 0xA00, kFileMagic = 0x47464642u /* "BFFG" */, kFileVersion = 1 };

typedef struct SlotRec { int present; uint8_t digest[32]; uint8_t *blob; size_t len; } SlotRec;
static SlotRec s_slot[kSlots];
static int s_pending_save = -1, s_pending_load = -1;

static int slot_digest(int slot, uint8_t out[32])
{
    if (!g_sram || g_sram_size < slot * kSlotStride + kSlotBlock) return 0;
    sha256_compute(g_sram + slot * kSlotStride, kSlotBlock, out);
    return 1;
}

static int sidecar_path(char *out, size_t cap)
{
    char sram[1024];
    RtlSramFilePath(sram, sizeof sram);
    if (!sram[0]) return 0;
    snprintf(out, cap, "%s.fieldguide", sram);
    return 1;
}

static int replace_file(const char *from, const char *to)
{
#ifdef _WIN32
    return MoveFileExA(from, to, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
    return rename(from, to) == 0;
#endif
}

static int file_parse(const uint8_t *p, size_t n, SlotRec out[kSlots])
{
    Rdr r = { p, n, 0, 0 };
    if (get32(&r) != kFileMagic || get16(&r) != kFileVersion) return 0;
    const unsigned count = get16(&r);
    for (unsigned i = 0; i < count && !r.bad; i++) {
        const unsigned slot = get8(&r);
        const uint8_t *dg = take(&r, 32);
        const uint32_t len = get32(&r);
        const uint8_t *blob = take(&r, len);
        if (!dg || !blob || slot >= kSlots) { r.bad = 1; break; }
        FgData *probe = (FgData *)calloc(1, sizeof(FgData));
        const int ok = probe && data_read(probe, blob, len);
        if (probe) { data_clear(probe); free(probe); }
        if (!ok) { r.bad = 1; break; }
        out[slot].present = 1;
        memcpy(out[slot].digest, dg, 32);
        out[slot].blob = (uint8_t *)malloc(len ? len : 1);
        if (out[slot].blob) memcpy(out[slot].blob, blob, len);
        out[slot].len = len;
    }
    if (r.bad || r.at != r.n) {
        for (int i = 0; i < kSlots; i++) { free(out[i].blob); memset(&out[i], 0, sizeof out[i]); }
        return 0;
    }
    return 1;
}

static uint8_t *read_all(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    const long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *p = n >= 0 ? (uint8_t *)malloc((size_t)n + 1) : NULL;
    if (p && fread(p, 1, (size_t)n, f) != (size_t)n) { free(p); p = NULL; }
    fclose(f);
    *len = p ? (size_t)n : 0;
    return p;
}

static void sidecar_read(void)
{
    char path[1100], bak[1200];
    for (int i = 0; i < kSlots; i++) { free(s_slot[i].blob); memset(&s_slot[i], 0, sizeof s_slot[i]); }
    if (!sidecar_path(path, sizeof path)) return;
    snprintf(bak, sizeof bak, "%s.bak", path);
    size_t n;
    uint8_t *p = read_all(path, &n);
    if (p && file_parse(p, n, s_slot)) { free(p); return; }
    const int existed = p != NULL;
    free(p);
    p = read_all(bak, &n);
    if (p && file_parse(p, n, s_slot)) {
        fprintf(stderr, "[fg] %s unreadable; using %s\n", path, bak);
        snes_osd_push("Field Guide: map file damaged, using the backup", 4000);
    } else if (existed) {
        fprintf(stderr, "[fg] %s and its backup are unreadable; starting empty\n", path);
        snes_osd_push("Field Guide: map file damaged, starting a new one", 4000);
    }
    free(p);
}

static int sidecar_write(void)
{
    char path[1100], tmp[1200], bak[1200];
    if (!sidecar_path(path, sizeof path)) return 0;
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    snprintf(bak, sizeof bak, "%s.bak", path);
    Buf b = { 0 };
    put32(&b, kFileMagic); put16(&b, kFileVersion);
    unsigned n = 0;
    for (int i = 0; i < kSlots; i++) if (s_slot[i].present) n++;
    put16(&b, n);
    for (int i = 0; i < kSlots; i++) {
        if (!s_slot[i].present) continue;
        const uint8_t slot = (uint8_t)i;
        put(&b, &slot, 1); put(&b, s_slot[i].digest, 32); put32(&b, (uint32_t)s_slot[i].len); put(&b, s_slot[i].blob, s_slot[i].len);
    }
    if (b.bad) { free(b.p); return 0; }
    FILE *f = fopen(tmp, "wb");
    if (!f) { fprintf(stderr, "[fg] cannot write %s\n", tmp); free(b.p); return 0; }
    int ok = fwrite(b.p, 1, b.n, f) == b.n && fflush(f) == 0;
    ok = (fclose(f) == 0) && ok;
    /* Read it back before it replaces anything. */
    if (ok) {
        size_t rn;
        uint8_t *back = read_all(tmp, &rn);
        ok = back && rn == b.n && !memcmp(back, b.p, b.n);
        free(back);
    }
    free(b.p);
    if (!ok) { remove(tmp); fprintf(stderr, "[fg] write check failed: %s\n", tmp); return 0; }
    FILE *old = fopen(path, "rb");
    if (old) { fclose(old); replace_file(path, bak); }
    if (!replace_file(tmp, path)) { fprintf(stderr, "[fg] cannot replace %s\n", path); return 0; }
    return 1;
}

static void slot_store(int slot)
{
    uint8_t dg[32];
    if (slot < 0 || slot >= kSlots || !slot_digest(slot, dg)) return;
    Buf b = { 0 };
    data_write(&b, &s_live);
    if (b.bad) { free(b.p); return; }
    free(s_slot[slot].blob);
    s_slot[slot].blob = b.p; s_slot[slot].len = b.n; s_slot[slot].present = 1;
    memcpy(s_slot[slot].digest, dg, 32);
    /* Drop records whose digest no longer matches any slot's block (an erased or replaced save). */
    for (int i = 0; i < kSlots; i++) {
        uint8_t d2[32];
        if (i != slot && s_slot[i].present && slot_digest(i, d2) && memcmp(d2, s_slot[i].digest, 32)) {
            free(s_slot[i].blob); memset(&s_slot[i], 0, sizeof s_slot[i]);
        }
    }
    const int ok = sidecar_write();
    if (s_log) fprintf(stderr, "[fg] slot %d saved (%zu bytes, file %s) frame %d\n", slot + 1, b.n, ok ? "written" : "NOT written", snes_frame_counter);
}

static void slot_load(int slot)
{
    uint8_t dg[32];
    if (slot < 0 || slot >= kSlots || !slot_digest(slot, dg)) return;
    int from = -1;
    if (s_slot[slot].present && !memcmp(s_slot[slot].digest, dg, 32)) from = slot;
    for (int i = 0; from < 0 && i < kSlots; i++) if (s_slot[i].present && !memcmp(s_slot[i].digest, dg, 32)) from = i;
    if (from >= 0) data_read(&s_live, s_slot[from].blob, s_slot[from].len);
    else data_clear(&s_live);
    s_island_key = -1; s_last_map = -1;
    if (s_log) fprintf(stderr, "[fg] slot %d loaded: %s frame %d\n", slot + 1,
                       from >= 0 ? (from == slot ? "its record" : "a copied slot's record") : "no record (empty map)", snes_frame_counter);
}

static void on_event(const BofEvent *ev)
{
    switch (ev->kind) {
    case kBofEv_SlotSaved: s_pending_save = ev->a; break;
    case kBofEv_SlotLoaded: s_pending_load = ev->a; break;
    case kBofEv_GameStarted:
        if (ev->a) { data_clear(&s_live); s_island_key = -1; if (s_log) fprintf(stderr, "[fg] new game: empty map\n"); }
        break;
    case kBofEv_EnemySeen: if (ev->a >= 0 && ev->a < kFgEnemies) set_bit(s_live.enemy_seen, ev->a); break;
    case kBofEv_EnemyDefeated:
        if (ev->a >= 0 && ev->a < kFgEnemies) { set_bit(s_live.enemy_seen, ev->a); set_bit(s_live.enemy_defeated, ev->a); }
        break;
    default: break;
    }
}

/* Test hook, BOF_FG_SELFTEST=<frame>: runs the sidecar the way a save and a reload do, on the real file code.
 * Stores the live record as slot 1 twice (so a .bak exists), reloads it from disk, compares, then damages the
 * main file and checks that the backup is used. Prints one "[fg] selftest" line with PASS or FAIL. */
static void selftest(void)
{
    Buf want = { 0 };
    data_write(&want, &s_live);
    slot_store(0);
    slot_store(0);
    data_clear(&s_live);
    sidecar_read();
    slot_load(0);
    Buf got = { 0 };
    data_write(&got, &s_live);
    const int same1 = got.n == want.n && !memcmp(got.p, want.p, want.n);
    free(got.p); got = (Buf){ 0 };
    char path[1100];
    int same2 = 0;
    if (sidecar_path(path, sizeof path)) {
        FILE *f = fopen(path, "r+b");
        if (f) { fseek(f, 40, SEEK_SET); fputc(0xEE, f); fseek(f, 0, SEEK_END); fputc(0x00, f); fclose(f); }
        data_clear(&s_live);
        sidecar_read();
        slot_load(0);
        data_write(&got, &s_live);
        same2 = got.n == want.n && !memcmp(got.p, want.p, want.n);
        free(got.p);
    }
    unsigned cells = 0;
    for (int c = 0; c < kFgChunks; c++) if (s_live.chunk[c]) for (int i = 0; i < 32; i++) for (int b = 0; b < 8; b++) cells += (s_live.chunk[c]->seen[i] >> b) & 1;
    fprintf(stderr, "[fg] selftest: blob %zu bytes, %u cells; reload %s; damaged file -> backup %s => %s\n", want.n, cells,
            same1 ? "same" : "DIFFERENT", same2 ? "same" : "DIFFERENT", same1 && same2 && cells ? "PASS" : "FAIL");
    free(want.p);
}

/* ============================================================== per frame */

void BofFieldGuideAfterFrame(void)
{
    if (s_pending_load >= 0) { slot_load(s_pending_load); s_pending_load = -1; }
    if (s_pending_save >= 0) { slot_store(s_pending_save); s_pending_save = -1; }
    static int selftest_at = -2;
    if (selftest_at == -2) selftest_at = getenv("BOF_FG_SELFTEST") ? atoi(getenv("BOF_FG_SELFTEST")) : -1;
    if (selftest_at >= 0 && snes_frame_counter >= selftest_at) { selftest_at = -1; selftest(); }
    BofFgUiTestFrame();
    const int map = W(0x0C8E);
    const int field = field_frame();
    if (s_log > 1 && !(snes_frame_counter % 60))
        fprintf(stderr, "[fg] f=%d field=%d game=%d 101=%d c89=%d 88=%02X c8a=%d kind=%d de7=%d 5030=%02X ini=%02X mode=%d\n", snes_frame_counter,
                field, BofStatsInGame(), g_ram[0x101], g_ram[0xC89], g_ram[0x88], g_ram[0xC8A], g_ram[0xC90], g_ram[0xDE7], g_ram[0x5030],
                g_ppu ? g_ppu->inidisp : 0, g_ppu ? g_ppu->bgmode & 7 : -1);
    if (BofStatsInGame() && map != s_prev_map && s_prev_map >= 0) {
        door_check(map);
        if (map < 0x200) set_bit(s_live.map_entered, map);
    }
    if (field) {
        if (map < 0x200) set_bit(s_live.map_entered, map);
        s_live.here_valid = 1; s_live.here_map = (uint16_t)map; s_live.here_kind = g_ram[0x0C90];
        s_live.here_x = (uint16_t)W(0x1006); s_live.here_y = (uint16_t)W(0x1009);
        const int cx = W(0x0CC6), cy = W(0x0CC9);
        if (cx != s_last_cam_x || cy != s_last_cam_y || map != s_last_map || ++s_since_record >= 30) {
            record_view();
            s_last_cam_x = cx; s_last_cam_y = cy; s_last_map = map; s_since_record = 0;
        }
    }
    if (BofStatsInGame()) {
        s_prev_map = map; s_prev_x = W(0x1006); s_prev_y = W(0x1009); s_prev_field = field || !g_ram[0x0C89];
    }
}

void BofFieldGuideOnStateLoaded(int source)
{
    (void)source;
    s_island_key = -1; s_last_map = -1; s_prev_map = -1;
    s_pending_load = s_pending_save = -1;
}

void BofFieldGuideOnShutdown(void) {}

/* ============================================================== save states */

enum { kStateMagic = 0x31534746u /* "FGS1" */, kStateEnd = 0x31454746u /* "FGE1" */ };

void BofFieldGuideStateSave(struct SaveLoadInfo *sli)
{
    snes_beam_frame_driver_state_save(sli);
    if (RtlIsRollbackSave()) return;   /* run-ahead / netplay rollback: nothing, so peers stay equal */
    Buf b = { 0 };
    data_write(&b, &s_live);
    if (b.bad) { free(b.p); RtlStateStreamFail(sli); return; }
    uint32_t head[2] = { kStateMagic, (uint32_t)b.n }, tail[2] = { (uint32_t)b.n, kStateEnd };
    sli->func(sli, head, sizeof head);
    sli->func(sli, b.p, b.n);
    sli->func(sli, tail, sizeof tail);
    free(b.p);
}

void BofFieldGuideStateLoad(struct SaveLoadInfo *sli, uint32_t version)
{
    snes_beam_frame_driver_state_load(sli, version);
    const size_t left = RtlStateBytesRemaining(sli);
    if (left == SIZE_MAX || left < 16) return;   /* a state from before the Field Guide: keep the record */
    uint32_t head[2] = { 0, 0 };
    if (sli->peek) {
        if (!sli->peek(sli, 0, head, sizeof head) || head[0] != kStateMagic) return;
    }
    sli->func(sli, head, sizeof head);
    if (head[0] != kStateMagic || head[1] > left - 16) { RtlStateStreamFail(sli); return; }
    uint8_t *p = (uint8_t *)malloc(head[1] ? head[1] : 1);
    if (!p) { RtlStateStreamFail(sli); return; }
    sli->func(sli, p, head[1]);
    uint32_t tail[2] = { 0, 0 };
    sli->func(sli, tail, sizeof tail);
    if (tail[0] != head[1] || tail[1] != kStateEnd) { free(p); RtlStateStreamFail(sli); return; }
    if (!RtlIsRollbackLoad()) {
        if (!data_read(&s_live, p, head[1])) fprintf(stderr, "[fg] the state's Field Guide chunk is malformed; map cleared\n");
        else if (s_log) fprintf(stderr, "[fg] state chunk loaded (%u bytes)\n", head[1]);
    }
    free(p);
}

int BofFieldGuideStatePreflight(const void *data, size_t size)
{
    if (snes_beam_frame_driver_state_preflight(data, size)) return 1;
    if (!data || size < 24) return 0;
    const uint8_t *e = (const uint8_t *)data + size - 8;
    uint32_t tail[2];
    memcpy(tail, e, 8);
    if (tail[1] != kStateEnd || (size_t)tail[0] > size - 24) return 0;
    const size_t base = size - 16 - tail[0];
    uint32_t head[2];
    memcpy(head, (const uint8_t *)data + base, 8);
    if (head[0] != kStateMagic || head[1] != tail[0]) return 0;
    if (!snes_beam_frame_driver_state_preflight(data, base)) return 0;
    FgData *probe = (FgData *)calloc(1, sizeof(FgData));
    if (!probe) return 0;
    const int ok = data_read(probe, (const uint8_t *)data + base + 8, tail[0]);
    data_clear(probe);
    free(probe);
    return ok;
}

/* ============================================================== hotkey, options */

static const char *const kKeyNames[] = { "m", "n", "g", "j", "k", "off" };
static const char *const kKeyText[] = { "M", "N", "G", "J", "K", "OFF" };
enum { kKeyCount = 6 };
static int s_key = 0;
static int s_details_always;
static const char *const kDetailNames[] = { "defeated", "always" };
static const char *const kDetailText[] = { "AFTER DEFEAT", "ALWAYS" };

static int s_window;   /* 1: the map also in a second window */
static const char *const kWindowNames[] = { "off", "on" };
static const char *const kWindowText[] = { "OFF", "ON" };

int BofFgDetailsAlways(void) { return s_details_always; }
int BofFgWindowOn(void) { return s_window; }

static int read_word(const char *leaf, const char *const *names, int count, int fallback)
{
    char path[1024], buf[32] = "";
    if (!snesrecomp_exe_dir_path(leaf, path, sizeof path)) return fallback;
    FILE *f = fopen(path, "rb");
    if (!f) return fallback;
    if (fscanf(f, "%31s", buf) != 1) buf[0] = 0;
    fclose(f);
    for (int i = 0; i < count; i++) if (!strcmp(buf, names[i])) return i;
    return fallback;
}
static void write_word(const char *leaf, const char *word)
{
    char path[1024];
    if (!snesrecomp_exe_dir_path(leaf, path, sizeof path)) return;
    FILE *f = fopen(path, "wb");
    if (!f) { fprintf(stderr, "[fg] cannot write %s\n", path); return; }
    fprintf(f, "%s\n", word);
    fclose(f);
}

static int key_get(void *ud) { (void)ud; return s_key; }
static void key_set(void *ud, int v) { (void)ud; if (v >= 0 && v < kKeyCount) { s_key = v; write_word("fieldguide_key.txt", kKeyNames[v]); } }
/* For the Controls page (src/bof_controls.c): the letter, 0 when off. The setter keeps one of the five letters itself (1); any other
 * key is config.ini's Action1Key (0), and the letter is then off. */
int BofFieldGuideKey(void) { return s_key < kKeyCount - 1 ? kKeyNames[s_key][0] : 0; }
int BofFieldGuideSetKey(int letter)
{
    int i = 0;
    while (i < kKeyCount - 1 && kKeyNames[i][0] != letter) i++;
    if (i != s_key) key_set(NULL, i);
    return i < kKeyCount - 1;
}
static int det_get(void *ud) { (void)ud; return s_details_always; }
static void det_set(void *ud, int v) { (void)ud; if (v == 0 || v == 1) { s_details_always = v; write_word("bestiary.txt", kDetailNames[v]); } }
static int win_get(void *ud) { (void)ud; return s_window; }
static void win_set(void *ud, int v) { (void)ud; if (v == 0 || v == 1) { s_window = v; write_word("fieldguide_window.txt", kWindowNames[v]); } }
static void open_action(void *ud) { (void)ud; snes_settings_menu_close(); if (BofFgFreeField()) BofFgUiRequestOpen(); }

int BofFieldGuideHandleEvent(const union SDL_Event *ev)
{
    if (ev->type != SDL_KEYDOWN || s_key >= kKeyCount - 1) return 0;
    if (SNESRECOMP_SDL_EVENT_REPEAT(*ev)) return 0;
    if (SNESRECOMP_SDL_EVENT_MOD(*ev) & (KMOD_CTRL | KMOD_ALT | KMOD_SHIFT | KMOD_GUI)) return 0;
    if ((int)SNESRECOMP_SDL_EVENT_KEY(*ev) != (int)kKeyNames[s_key][0]) return 0;
    if (!BofFgFreeField()) return 0;
    BofFgUiRequestOpen();
    return 1;
}

/* Title action 1 ("Field guide"): any key or pad button the player binds to it in the controls settings. */
uint32_t BofFieldGuideTitleInputs(uint32_t human)
{
    static int held;
    const int now = (SnesInputSeat(human, 0) & 0x1000) != 0;
    if (now && !held && BofFgFreeField()) BofFgUiRequestOpen();
    held = now;
    return 0;
}

void BofFieldGuideOnMachineReady(void)
{
    s_log = getenv("BOF_FG_LOG") ? atoi(getenv("BOF_FG_LOG")) : 0;
    s_key = read_word("fieldguide_key.txt", kKeyNames, kKeyCount, 0);
    s_details_always = read_word("bestiary.txt", kDetailNames, 2, 0);
    if (getenv("BOF_FG_DETAILS")) s_details_always = atoi(getenv("BOF_FG_DETAILS")) != 0;
    s_window = read_word("fieldguide_window.txt", kWindowNames, 2, 0);
    if (getenv("BOF_FG_WINDOW")) s_window = atoi(getenv("BOF_FG_WINDOW")) != 0;
    build_enemies();
    sidecar_read();
    BofStatsListen(on_event);
    BofFgUiRegister();

    SnesSettingItem it;
    memset(&it, 0, sizeof it);
    it.kind = kSnesSetting_Action;
    it.label = "FIELD GUIDE";
    it.action = open_action;
    it.help = "Opens the Field Guide: the map of every room you have explored, the world map, and the bestiary.";
    snes_settings_menu_add(&it);
    memset(&it, 0, sizeof it);
    it.kind = kSnesSetting_Choice;
    it.label = "FIELD GUIDE KEY";
    it.choices = kKeyText;
    it.count = kKeyCount;
    it.get = key_get;
    it.set = key_set;
    it.indent = 1;
    it.help = "The key that opens the Field Guide. A pad button: bind the Field guide action in the controls.";
    snes_settings_menu_add(&it);
    memset(&it, 0, sizeof it);
    it.kind = kSnesSetting_Choice;
    it.label = "BESTIARY DETAILS";
    it.choices = kDetailText;
    it.count = 2;
    it.get = det_get;
    it.set = det_set;
    it.indent = 1;
    it.help = "After defeat: an enemy's HP, rewards and drops show once you have beaten it. Always: as soon as you meet it.";
    snes_settings_menu_add(&it);
#ifndef __ANDROID__    /* an Android app has the one screen */
    memset(&it, 0, sizeof it);
    it.kind = kSnesSetting_Choice;
    it.label = "MAP WINDOW";
    it.choices = kWindowText;
    it.count = 2;
    it.get = win_get;
    it.set = win_set;
    it.indent = 1;
    it.help = "On: the Field Guide map also in a window of its own, beside the game, updated as you walk. Tab in it changes page.";
    snes_settings_menu_add(&it);
#endif
}
