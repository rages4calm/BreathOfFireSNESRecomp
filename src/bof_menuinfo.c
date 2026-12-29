/* Better menus (M11): small notes the HUD layer draws inside the game's own menu windows. Presentation only: nothing
 * here writes WRAM, VRAM or a register, so replays, rewind, save states and netplay are untouched, and with every
 * switch off the picture is the original's. The one exception is Take off gear (off by default), which helps the game's
 * own slot question along: see "take off gear" below.
 *
 *   Shop compare  (on)   buy list of an equipment shop: for every member who can equip the highlighted item, the
 *                        change it makes to ATK (weapons), DEF (armour) or the stat an accessory moves; "E" when it
 *                        is already worn. Drawn in the right widescreen margin (16:9 and wider), or at the bottom of the
 *                        portrait window in 4:3; from 21:9 the margin also shows ACT (weight). Lists every member.
 *   EXP to next   (on)   the status sheet (ST): a NEXT row under A P, from the EXP table the game levels by.
 *   Spell info    (off)  the magic list: targets (one or all), element and where it can be cast, under the list.
 *                        The game itself already shows the AP cost ("AP Used").
 *   Items owned   (off)  shop buy list: how many of the highlighted item the party has (bag and worn), and storage.
 *   Equip compare (on)   the Equip screen's item list: with the cursor on gear the member can wear, the change it
 *                        makes to each of ATK, DEF, ACT, INT and FATE, drawn between each stat's name and value in
 *                        the screen's own stat window. An accessory goes in the Etc. slot the game's slot
 *                        cursor offers (the last one picked); once it asks which slot, the one under its cursor.
 *   Effect lines  (on)   the item menu's "?" help: for an accessory whose effect the game's code applies but its help
 *                        never states, one gold line in a strip on top of the help box. Only effects read from
 *                        the code (and the field ones also seen in game); any other accessory gets no line. Vanilla
 *                        values: switches that change an accessory elsewhere are not reflected.
 *
 * Where the data comes from (verified by disassembly and headless RAM dumps, docs/research/design-game-data.md):
 *   screens        src/bof_mouse.c's table ($0F02/$0F03/$0F0C, the menu state machine at direct page $0F00).
 *   shop           $0E0E = shop number; its 8 ids at $A7:F900[n] (id < $60 weapon, else armour id - $60; shops 0-17
 *                  sell items); highlighted row $0F10.
 *   members        roster $7E:5038 (ids, $FF ends it); member n's block is $1000 + n*$A0 with its id at +$0E.
 *   stat math      a C copy of $80:DDB8 (ATK/DEF/ACT/INT/FATE, every item-specific constant in it, weight, the
 *                  zombie rule with the time phase $7E:5023) and of the equip classifier $80:DC83 (equip mask
 *                  $81:959F, slot from the record's flags). Equipping a two-handed weapon also takes off the
 *                  shield ($87:E567). Old and new stats both come from the copy, so a delta is exact; the copy is
 *                  checked against the game's own stored stats every time a shop list opens (BOF_MENU_LOG=1 prints).
 *   status sheet   $0F02 = $18, $0F03 = 4: the member's block address is the word $0F0C.
 *   equip screen   $0F02 = $20: the list ($0F03 = 4, $0F0E = 3) is the bag, index $0F12 + $0F10*3 + $0F0F; the
 *                  member's block is the word $0F0C. Choosing an accessory asks which slot ($0F03 = $0A): the item
 *                  word waits at $0F14 and $0F04 is the slot under the cursor (0 the left Etc. = +$44, 1 = +$46).
 *   item help      $0F0C = $D2, $0F02 = $0C while the "?" box is up ($0A: the "?" list); the item is bag slot
 *                  $0F12 + $0F10*3 + $0F0F (storage $5040 when $0F0E = 5). Box frame y 145-212, x 18-237; the
 *                  game's text uses the rows down to y 192.
 *   magic list     $0F02 = $22, $0F03 = 6: block $0F0C; index = $0F12 + $0F10*3 + $0F0F into the character's list
 *                  ($8B:AF80[id] - $80 = X; count $8B:AF7F,X; ids $8B:AF80,X), learned when level >= spell +$0E
 *                  (Bo and Ox know their whole list), as the battle menu decides at $83:CA6C. Spell record
 *                  $8B:900C + id*17: +8 bit 0 all targets ($83:B1C3), bit 5 can target the fallen ($83:92A3), bit 7
 *                  field, bit 6 battle; +$0A element ($40 fire, $20 ice).
 *
 * Options: menu_compare.txt, menu_exp.txt, menu_spell.txt, menu_owned.txt, menu_equip.txt, menu_acchelp.txt (on/off), Companion Launcher rows and
 * in-game rows. Tests: BOF_MENU_LOG=1 logs what each panel shows; BOF_MENU=on|off overrides all six. */
#include "bof_menuinfo.h"
#include "bof_rando.h"
#include "bof_debalance.h"
#include "bof_definitive.h"
#include "bof_defx.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common_rtl.h"
#include "host_paths.h"
#include "snes_settings_menu.h"
#include "snes_overlay_draw.h"
#include "bof_gamedata.h"
#include "bof_hud.h"
#include "bof_mouse.h"

enum { kCompare, kExpNext, kSpell, kOwned, kEquip, kTakeOff, kAccHelp, kOptions };

typedef struct Option { const char *file, *label, *help; int value; } Option;
static Option s_opt[kOptions] = {
    { "menu_compare.txt", "SHOP: COMPARE GEAR",
      "In an equipment shop, shows how the highlighted item changes ATK, DEF or the stat it moves for every member "
      "who can equip it (E = already worn). Applies at once.", 1 },
    { "menu_exp.txt", "STATUS: EXP TO NEXT",
      "Adds a NEXT row to the status sheet: the EXP still needed for the next level. Applies at once.", 1 },
    { "menu_spell.txt", "MAGIC: SPELL INFO",
      "Under the magic list: whether the highlighted spell hits one target or all, its element, and where it can be "
      "cast. The game already shows its AP. Applies at once.", 0 },
    { "menu_owned.txt", "SHOP: ITEMS OWNED",
      "In a shop, how many of the highlighted item you have (bag and worn) and in storage. Applies at once.", 0 },
    { "menu_equip.txt", "EQUIP: COMPARE GEAR",
      "On the Equip screen, with the cursor on gear the member can wear, shows how ATK, DEF, ACT, INT and FATE "
      "would change, beside each stat. Applies at once.", 1 },
    { "menu_takeoff.txt", "EQUIP: TAKE OFF GEAR",
      "On: on the Equip screen, pick an empty place in the item list, then move the slot cursor up to the weapon, shield, "
      "armour or helmet and press A: that piece goes into the empty place. The original does this for the two Etc. slots "
      "only. Applies at once.", 0 },
    { "menu_acchelp.txt", "HELP: EFFECT LINES",
      "In the item menu's ? help, adds the effect the game gives an accessory but never states (e.g. ATK +10). Only "
      "effects checked in the game's code. Applies at once.", 1 },
};
static int s_log;

static uint16_t rd16(unsigned a) { return (uint16_t)(g_ram[a] | g_ram[a + 1] << 8); }
static uint16_t rd16w(const uint8_t *b, int o) { return (uint16_t)(b[o] | b[o + 1] << 8); }
static const uint8_t *rom(uint32_t a) { return RomPtr(a); }

/* ---------------------------------------------------------------- item records and the stat math */

/* $80:DBE1: the record of an item word (high byte bits $30 = category, low byte = index), through the base/stride
 * table at $81:92F2. */
static const uint8_t *record(uint16_t w)
{
    const unsigned cat = (w >> 12) & 3;
    const uint8_t *t = rom(0x8192F2u + cat * 4);
    const unsigned base = t[0] | t[1] << 8, stride = t[2];
    return rom(0xA70000u + ((base + (w & 0xFF) * stride) & 0xFFFF));
}

typedef struct Stats { int atk, def, act, intl, fate; } Stats;

static int cap(int v, int max) { return v > max ? max : v; }
static int acc_count(const uint8_t *b, uint16_t item)
{
    return (rd16w(b, 0x44) == item) + (rd16w(b, 0x46) == item);
}

/* The stat caps the game's recalc uses now: 511, or 999 ATK / 999 DEF with the uncap switch, or 999 ATK / the
 * hack's DEF cap with the Definitive balance alone (src/bof_defx.c). */
static int atk_cap(void) { return (BofDefxUncapOn() || BofDeBalanceOn()) ? 999 : 511; }

/* The weapon part of the ATK routine ($80:DE34), on top of `atk`. */
static int atk_gear(const uint8_t *b, int atk)
{
    const uint16_t wpn = rd16w(b, 0x68);
    const int mx = atk_cap();
    if (wpn) atk = cap(atk + record(wpn)[0x0F], mx);
    atk = cap(atk + 10 * acc_count(b, 0x0127), mx);   /* Sash */
    atk = cap(atk + 10 * acc_count(b, 0x013C), mx);   /* Ring */
    if (rd16w(b, 0x6C) == 0x2114) atk = cap(atk + 10, mx);   /* SpineCL worn */
    if (BofDeBalanceOn() && rd16w(b, 0x6A) == 0x210D) atk = cap(atk + 10, mx);   /* the hack's Aries shield ($80:DE6C) */
    return atk;
}

/* $80:DDB8 on a copy of a member block. */
static void recalc(const uint8_t *b, Stats *s)
{
    int act = b[0x5A], fate = b[0x5C], wt = 0, intl = b[0x59];
    int atk = atk_gear(b, b[0x57]);
    int def = b[0x58];
    const int dmx = (int)BofDefxDefCap(), ring = BofDeBalanceOn() ? 30 : 8;
    for (int o = 0x6A; o <= 0x6E; o += 2) { const uint16_t w = rd16w(b, o); if (w) def = cap(def + record(w)[0x0F], dmx); }
    def = cap(def + 10 * acc_count(b, 0x2186), dmx);   /* SkullRG */
    for (int o = 0x68; o <= 0x6E; o += 2) { const uint16_t w = rd16w(b, o); if (w) wt = cap(wt + record(w)[0x0E], 255); }
    act = act > wt ? act - wt : 0;
    act = cap(act + 10 * acc_count(b, 0x0131), 255);   /* Clog */
    act = cap(act + 20 * acc_count(b, 0x2142), 255);   /* WindBR */
    act = cap(act + 20 * acc_count(b, 0x2145), 255);   /* DarkBR */
    if (rd16w(b, 0x6C) == 0x210F) fate = cap(fate + 20, 255);   /* PrisnCL worn */
    fate = cap(fate + 20 * acc_count(b, 0x2145), 255);
    intl = cap(intl + ring * acc_count(b, 0x214C), 255);   /* MagicRG (+30 in the hack, $80:DF72) */
    intl = cap(intl + ring * acc_count(b, 0x218C), 255);   /* SmartRG (+30 in the hack, $80:DF7A) */
    if (b[0x49] & 0x10) fate = 1;
    if (b[0x49] & 0x40) {   /* zombie */
        const uint8_t phase = g_ram[0x5023];
        if (phase >= 2 && phase < 5) { atk = 5; def = 1; }
        else { atk = cap(2 * atk_gear(b, b[0x57]), atk_cap()); def = 10; }
    }
    s->atk = atk; s->def = def; s->act = act; s->intl = intl; s->fate = fate;
}

/* $80:DC83: where member id `id` would wear item word w: 0 weapon, 1 two-handed weapon, 2 shield, 3 body, 4 helmet,
 * 5 accessory; -1 cannot. */
static int classify(uint16_t w, int id)
{
    if (id < 0 || id > 10 || !((w >> 8) & 0x0F)) return -1;   /* the game's own mask table has the soldiers too */
    const uint8_t mask = rom(0x81959Fu)[id], *r = record(w);
    switch ((w >> 12) & 3) {
    case 0: return (r[8] & 0x10) || (r[0x0C] & mask) ? -1 : 5;
    case 1: return r[0x0C] & mask ? -1 : (r[8] & 0x20) ? 1 : 0;
    case 2:
        if (r[0x0C] & mask) return -1;
        if (r[8] & 0x01) return 5;
        if (r[8] & 0x02) return 4;
        if (r[8] & 0x04) return 3;
        if (r[8] & 0x08) return 2;
        return -1;
    default: return -1;
    }
}

/* ---------------------------------------------------------------- party */

typedef struct Member { unsigned block; int id; char name[5]; } Member;

/* present: only those who are with the party now; the story can keep a member elsewhere (+$48 bit $40: Ryu in Nina's
 * chapter), whose gear still counts as owned. */
static int party(Member *out, int present)
{
    /* Every live member block, in block order. The roster at $5038 is not in block order (a Winlan save has roster
     * 02 08 09 00 0A with Ryu in block 0 and Nina in block 1), so the blocks are read directly: a block is a member
     * when its id (+$0E) is a playable character (0-7) or one of the soldiers who join for a while (8-10), it is in use
     * (+$00), it has a level and a name, and that id is in the roster. */
    int n = 0, seen = 0;
    for (int i = 0; i < 8; i++) {
        const unsigned b = 0x1000 + i * 0xA0;
        const int id = g_ram[b + 0x0E];
        if (id > 10 || !g_ram[b] || (seen & 1 << id) || !g_ram[b + 0x4A] || (present && (g_ram[b + 0x48] & 0x40))) continue;
        int joined = 0;
        for (int r = 0; r < 8 && g_ram[0x5038 + r] != 0xFF; r++) if (g_ram[0x5038 + r] == id) { joined = 1; break; }
        if (!joined) continue;
        out[n].block = b; out[n].id = id;
        int k = 0;
        for (; k < 4; k++) {
            const uint8_t c = g_ram[b + 0x40 + k];
            if (c >= 0xC1 && c <= 0xDA) out[n].name[k] = (char)('A' + c - 0xC1);
            else if (c >= 0x81 && c <= 0x9A) out[n].name[k] = (char)('A' + c - 0x81);
            else if (c == '-' || (c >= '0' && c <= '9')) out[n].name[k] = (char)c;   /* Sr-1 */
            else break;
        }
        if (!k) continue;
        out[n].name[k] = 0;
        seen |= 1 << id;
        n++;
    }
    return n;
}

static void stored_stats(unsigned b, Stats *s)
{
    s->atk = rd16(b + 0x5D); s->def = rd16(b + 0x5F); s->act = g_ram[b + 0x62]; s->intl = g_ram[b + 0x61]; s->fate = g_ram[b + 0x63];
}

/* ---------------------------------------------------------------- shop compare */

enum { kStatAtk, kStatDef, kStatAct, kStatInt, kStatFate, kStatCount };
static const char *const kStatName[kStatCount] = { "ATK", "DEF", "ACT", "INT", "FATE" };
static int stat_of(const Stats *s, int k)
{
    switch (k) { case kStatAtk: return s->atk; case kStatDef: return s->def; case kStatAct: return s->act;
                 case kStatInt: return s->intl; default: return s->fate; }
}

typedef struct CompareRow { char name[5]; int worn; int delta[kStatCount]; } CompareRow;
typedef struct Compare { int rows; int stat; CompareRow row[8]; } Compare;

static uint16_t shop_word(void)
{
    const int shop = g_ram[0x0E0E], row = g_ram[0x0F10];
    if (shop >= 36 || row >= 8) return 0;
    const uint8_t *p = rom(0xA7F900u + shop * 2);
    uint8_t id = rom(0xA70000u + (p[0] | p[1] << 8))[row];
    BofRandoShopRow(shop, row, &id);                     /* the randomizer's or the Definitive balance's stock */
    if (shop < 18) return (uint16_t)(0x0100 | id);
    return id < 0x60 ? (uint16_t)(0x1100 | id) : (uint16_t)(0x2100 | (id - 0x60));
}

static int s_checked_shop = -1;

/* Wear item word w on block copy b in `slot` (classify's answer); acc = the accessory slot offset to fill ($44/$46,
 * or 0: an empty one, else the first). Returns 1 when it is already worn there. */
static int wear(uint8_t *b, uint16_t w, int slot, int acc)
{
    static const int kSlotOff[] = { 0x68, 0x68, 0x6A, 0x6C, 0x6E };
    if (slot == 5) {
        const int worn = rd16w(b, 0x44) == w || rd16w(b, 0x46) == w;
        const int o = acc ? acc : !rd16w(b, 0x44) ? 0x44 : !rd16w(b, 0x46) ? 0x46 : 0x44;
        b[o] = (uint8_t)w; b[o + 1] = (uint8_t)(w >> 8);
        return worn && !acc;
    }
    const int worn = rd16w(b, kSlotOff[slot]) == w;
    b[kSlotOff[slot]] = (uint8_t)w; b[kSlotOff[slot] + 1] = (uint8_t)(w >> 8);
    if (slot == 1 && (b[0x6B] & 0x0F)) { b[0x6A] = 0; b[0x6B] = 0; }   /* two hands: the shield comes off */
    return worn;
}

static void build_compare(uint16_t w, Compare *c)
{
    Member m[8];
    const int n = party(m, 1);
    int changed[kStatCount] = { 0 };
    c->rows = 0;
    for (int i = 0; i < n; i++) {
        const int slot = classify(w, m[i].id);
        if (slot < 0) continue;
        uint8_t b[0xA0];
        memcpy(b, &g_ram[m[i].block], sizeof b);
        Stats before, after;
        recalc(b, &before);
        CompareRow *r = &c->row[c->rows++];
        memcpy(r->name, m[i].name, sizeof r->name);
        r->worn = wear(b, w, slot, 0);
        recalc(b, &after);
        for (int k = 0; k < kStatCount; k++) {
            r->delta[k] = r->worn ? 0 : stat_of(&after, k) - stat_of(&before, k);
            if (r->delta[k]) changed[k] = 1;
        }
    }
    const int cat = (w >> 12) & 3;
    c->stat = cat == 1 ? kStatAtk : kStatDef;
    if (cat == 0 || (cat == 2 && (record(w)[8] & 0x01))) {   /* an accessory: the stat it moves */
        c->stat = kStatAtk;
        for (int k = 0; k < kStatCount; k++) if (changed[k]) { c->stat = k; break; }
    }
}

/* The game's stored stats against the copy of its math, once per shop visit: a mismatch is logged, never shown. */
static void check_replica(void)
{
    if (s_checked_shop == g_ram[0x0E0E]) return;
    s_checked_shop = g_ram[0x0E0E];
    Member m[8];
    const int n = party(m, 1);
    int bad = 0;
    for (int i = 0; i < n; i++) {
        Stats a, b;
        recalc(&g_ram[m[i].block], &a);
        stored_stats(m[i].block, &b);
        if (memcmp(&a, &b, sizeof a)) {
            bad++;
            fprintf(stderr, "[menuinfo] stat copy differs for %s: ATK %d/%d DEF %d/%d ACT %d/%d INT %d/%d FATE %d/%d\n", m[i].name,
                    a.atk, b.atk, a.def, b.def, a.act, b.act, a.intl, b.intl, a.fate, b.fate);
        }
    }
    if (s_log) fprintf(stderr, "[menuinfo] shop %d: stat copy matches the game for %d of %d members\n", g_ram[0x0E0E], n - bad, n);
}

static void owned(uint16_t w, int *bag, int *stored)
{
    *bag = *stored = 0;
    const uint16_t key = w & 0x30FF;
    for (int i = 0; i < 64; i++) { const uint16_t v = rd16(0x5140 + i * 2); if ((v & 0x30FF) == key) *bag += (v >> 8) & 0x0F; }
    for (int i = 0; i < 127; i++) { const uint16_t v = rd16(0x5040 + i * 2); if ((v & 0x30FF) == key) *stored += (v >> 8) & 0x0F; }
    Member m[8];
    const int n = party(m, 0);
    for (int i = 0; i < n; i++)
        for (int o = 0x44; o <= 0x6E; o += 2)
            if ((o <= 0x46 || o >= 0x68) && rd16(m[i].block + o) == w) (*bag)++;
}

/* ---------------------------------------------------------------- drawing */

enum { kBg = 0xF0182848u, kEdge = 0xFFC8D0E0u, kText = 0xFFFFFFFFu, kDim = 0xFF98A0B0u, kUp = 0xFF70E070u,
       kDown = 0xFFFF7070u, kGold = 0xFFFFD24Du };

typedef struct Canvas { uint32_t *px; int stride, w, h, ox; } Canvas;   /* ox: canvas x of field x 0 of the menus */

static void box(const Canvas *c, int x, int y, int w, int h)
{
    snes_ovl_fill_rect(c->px, c->stride, c->h, c->ox + 2 * x, 2 * y, 2 * w, 2 * h, kBg);
    snes_ovl_stroke_rect(c->px, c->stride, c->h, c->ox + 2 * x, 2 * y, 2 * w, 2 * h, kEdge);
}
static void text(const Canvas *c, int x, int y, const char *s, uint32_t col)
{
    snes_ovl_draw_text(c->px, c->stride, c->h, c->ox + 2 * x, 2 * y, s, col, 2);
}
static void text_right(const Canvas *c, int right, int y, const char *s, uint32_t col) { text(c, right - 8 * (int)strlen(s), y, s, col); }

static void delta_text(int d, char *out, size_t cap) { if (d) snprintf(out, cap, "%+d", d); else snprintf(out, cap, "="); }
static uint32_t delta_col(int d) { return d > 0 ? kUp : d < 0 ? kDown : kDim; }

static int s_last_word = -1;

static void draw_shop(const Canvas *c, int margin)
{
    const uint16_t w = shop_word();
    if (!w) return;
    check_replica();
    const int compare = s_opt[kCompare].value && g_ram[0x0E0E] >= 18;
    Compare cmp;
    cmp.rows = 0;
    if (compare) build_compare(w, &cmp);
    int bag = 0, stored = 0;
    if (s_opt[kOwned].value) owned(w, &bag, &stored);
    /* Where it goes: the right widescreen margin when it is wide enough (116+: name, stat and ACT columns; 70+:
     * name and stat), never over the shop's own windows. In 4:3 there is no margin, so it sits at the bottom of the
     * portrait window, clear of the first portraits. */
    const int wide = margin >= 116, side = wide || margin >= 70;
    int lines = (compare ? 1 + (cmp.rows ? cmp.rows : 1) : 0) + (s_opt[kOwned].value ? (stored ? 2 : 1) : 0);
    if (!lines) return;
    const int bw = wide ? 112 : side ? margin - 2 : 80;
    const int x = wide ? 256 + 4 : side ? 256 + 1 : 164;
    const int y = side ? 50 : 210 - (lines * 10 + 4);
    box(c, x, y, bw, lines * 10 + 4);
    int ty = y + 3;
    char buf[16];
    if (compare) {
        text(c, x + 3, ty, kStatName[cmp.stat], kGold);
        if (wide && cmp.stat != kStatAct) text_right(c, x + bw - 3, ty, "ACT", kGold);
        ty += 10;
        if (!cmp.rows) { text(c, x + 3, ty, "NO ONE", kDim); ty += 10; }
        for (int i = 0; i < cmp.rows; i++, ty += 10) {
            const CompareRow *r = &cmp.row[i];
            text(c, x + 3, ty, r->name, kText);
            if (r->worn) { text_right(c, x + (wide ? 72 : bw - 3), ty, "E", kGold); continue; }
            delta_text(r->delta[cmp.stat], buf, sizeof buf);
            text_right(c, x + (wide ? 72 : bw - 3), ty, buf, delta_col(r->delta[cmp.stat]));
            if (wide && cmp.stat != kStatAct) {
                delta_text(r->delta[kStatAct], buf, sizeof buf);
                text_right(c, x + bw - 3, ty, buf, delta_col(r->delta[kStatAct]));
            }
        }
    }
    if (s_opt[kOwned].value) {
        snprintf(buf, sizeof buf, "OWN %d", bag);
        text(c, x + 3, ty, buf, kText); ty += 10;
        if (stored) { snprintf(buf, sizeof buf, "STORED %d", stored); text(c, x + 3, ty, buf, kDim); }
    }
    if (s_log && (int)w != s_last_word) {
        s_last_word = w;
        fprintf(stderr, "[menuinfo] shop %d row %d item %04X %s:", g_ram[0x0E0E], g_ram[0x0F10], w, compare ? kStatName[cmp.stat] : "-");
        for (int i = 0; i < cmp.rows; i++) {
            if (cmp.row[i].worn) fprintf(stderr, " %s E", cmp.row[i].name);
            else fprintf(stderr, " %s %+d(ACT %+d)", cmp.row[i].name, cmp.row[i].delta[cmp.stat], cmp.row[i].delta[kStatAct]);
        }
        if (s_opt[kOwned].value) fprintf(stderr, " | own %d stored %d", bag, stored);
        fprintf(stderr, "\n");
    }
}

static int s_last_next = -1;

static void draw_status(const Canvas *c)
{
    if (!s_opt[kExpNext].value) return;
    const unsigned b = rd16(0x0F0C);
    if (b < 0x1000 || b > 0x1460 || (b - 0x1000) % 0xA0) return;
    const int id = g_ram[b + 0x0E], level = g_ram[b + 0x4A];
    const uint32_t exp = g_ram[b + 0x54] | g_ram[b + 0x55] << 8 | (uint32_t)g_ram[b + 0x56] << 16;
    const uint32_t need = BofGameDataExpForNext(id, level);
    char buf[16];
    if (level >= 99 || !need) snprintf(buf, sizeof buf, "MAX");
    else snprintf(buf, sizeof buf, "%u", (unsigned)(need > exp ? need - exp : 0));
    /* The sheet's left column has four rows (LEVEL, EXP, H P, A P, 16 px apart from y 72); the fifth is free. */
    box(c, 14, 137, 116, 12);
    text(c, 18, 139, "NEXT", kText);
    text_right(c, 128, 139, buf, kGold);
    if (s_log && (int)(b ^ level << 16) != s_last_next) {
        s_last_next = (int)(b ^ level << 16);
        fprintf(stderr, "[menuinfo] status %04X id %d Lv %d EXP %u next-level total %u -> NEXT %s\n", b, id, level, (unsigned)exp, (unsigned)need, buf);
    }
}

static int s_last_spell = -1;

static void draw_magic(const Canvas *c)
{
    if (!s_opt[kSpell].value) return;
    const unsigned b = rd16(0x0F0C);
    if (b < 0x1000 || b > 0x1460 || (b - 0x1000) % 0xA0) return;
    const int id = g_ram[b + 0x0E];
    if (id > 7) return;
    const int x = (rom(0x8BAF80u + id * 2)[0] - 0x80) & 0xFF;
    const int count = rom(0x8BAF7Fu + x)[0];
    const int idx = g_ram[0x0F12] + g_ram[0x0F10] * 3 + g_ram[0x0F0F];
    if (idx >= count) return;
    const int spell = rom(0x8BAF80u + x + idx)[0];
    if (spell >= 80) return;
    const uint8_t *r = rom(0x8B900Cu + spell * 17);
    if (id != 1 && id != 3 && g_ram[b + 0x4A] < r[0x0E]) return;   /* not learned yet: the game shows a blank */
    char line[40];
    const char *elem = r[0x0A] & 0x40 ? "FIRE " : r[0x0A] & 0x20 ? "ICE " : "";
    if (!*elem && BofDeBalanceOn())   /* the Definitive balance gives these a meaning; healing carries the holy bit too */
        elem = r[0x0F] >= 0x13 && r[0x0F] <= 0x15 ? "HOLY " : r[0x0A] & 0x10 ? "BOLT " : r[0x0A] & 0x01 ? "EARTH " : r[0x0A] & 0x02 ? "WIND " : "";
    const char *where = (r[8] & 0xC0) == 0xC0 ? "FIELD+BATTLE" : (r[8] & 0x80) ? "FIELD ONLY" : "BATTLE ONLY";
    snprintf(line, sizeof line, "%s %s%s%s", r[8] & 0x01 ? "ALL" : "ONE", elem, where, r[8] & 0x20 ? " +KO" : "");
    box(c, 12, 199, 232, 12);
    text(c, 16, 201, line, kText);
    if (s_log && spell != s_last_spell) {
        s_last_spell = spell;
        fprintf(stderr, "[menuinfo] magic id %d index %d spell %02X flags %02X AP %d element %02X -> %s\n", id, idx, spell, r[8], r[9], r[0x0A], line);
    }
}

/* ---------------------------------------------------------------- equip compare */

static int equip_screen(void)
{
    if (!BofMouseMenuPageOpen() || g_ram[0x0F02] != 0x20) return 0;
    if (g_ram[0x0F03] == 0x04 && g_ram[0x0F0E] == 0x03) return 1;   /* the item list */
    return g_ram[0x0F03] == 0x0A ? 2 : 0;                          /* which Etc. slot */
}

static int s_last_equip = -1;

static void draw_equip(const Canvas *c, int phase)
{
    if (!s_opt[kEquip].value) return;
    const unsigned blk = rd16(0x0F0C);
    if (blk < 0x1000 || blk > 0x1460 || (blk - 0x1000) % 0xA0) return;
    const int id = g_ram[blk + 0x0E];
    uint16_t w;
    int acc = 0;
    if (phase == 2) {
        w = rd16(0x0F14);
        acc = g_ram[0x0F04] ? 0x46 : 0x44;
    } else {
        const int idx = g_ram[0x0F12] + g_ram[0x0F10] * 3 + g_ram[0x0F0F];
        if (idx >= 64) return;
        w = rd16(0x5140 + idx * 2);
        acc = g_ram[0x0F04] ? 0x46 : 0x44;   /* an accessory: the Etc. slot the game's cursor will offer */
    }
    const int none = !((w >> 8) & 0x0F);
    if (none && phase != 2) return;
    /* An empty place, once the game asks which slot: what taking that piece off changes. */
    const int slot = !none ? classify(w, id) : g_ram[0x0F04] >= 0xFB ? g_ram[0x0F04] - 0xFB : 5;
    if (none) w = 0;
    if (slot < 0) return;
    uint8_t b[0xA0];
    memcpy(b, &g_ram[blk], sizeof b);
    Stats before, after;
    recalc(b, &before);
    wear(b, w, slot, acc);
    recalc(b, &after);
    /* The window's stat rows: ATK/DEF, ACT/MAG, INT/FATE, glyphs at y 19-27, 35-43, 51-59. Names end at x 79 (left) and 167 (right),
     * values start at x 112 and 208: the delta sits right-aligned in that gap. */
    static const struct { int stat, right, y; } kAt[] = {
        { kStatAtk, 111, 20 }, { kStatDef, 207, 20 }, { kStatAct, 111, 36 }, { kStatInt, 111, 52 }, { kStatFate, 207, 52 },
    };
    const int main_stat = slot <= 1 ? kStatAtk : kStatDef;
    char buf[8];
    for (size_t k = 0; k < sizeof kAt / sizeof kAt[0]; k++) {
        const int d = stat_of(&after, kAt[k].stat) - stat_of(&before, kAt[k].stat);
        if (!d && kAt[k].stat != main_stat) continue;
        delta_text(d, buf, sizeof buf);
        text_right(c, kAt[k].right, kAt[k].y, buf, delta_col(d));
    }
    const int key = (int)(blk << 16 ^ w << 2 ^ acc);
    if (s_log && key != s_last_equip) {
        s_last_equip = key;
        fprintf(stderr, "[menuinfo] equip %04X id %d item %04X slot %d acc %02X: ATK %d->%d DEF %d->%d ACT %d->%d INT %d->%d FATE %d->%d\n",
                blk, id, w, slot, acc, before.atk, after.atk, before.def, after.def, before.act, after.act,
                before.intl, after.intl, before.fate, after.fate);
    }
}

/* ---------------------------------------------------------------- take off gear */

/* Picking an empty place in the Equip list, the game takes it for an accessory and asks which Etc. slot ($0F03 = $0A,
 * $87:C5D3): the two swap, so the accessory comes off. Its answer is slot number 5 + $0F04 for the swap ($80:DD1D: 0
 * weapon, 2 shield, 3 body, 4 helmet, 5 and 6 Etc.), and the slot cursor stands at tilemap offset $0F1D + $0F04 * $0F1F
 * of the page at $7E:2000. So the four other slots need only the numbers: $0F04 = slot - 5 as a byte, $0F1D the place
 * of that slot's own label and $0F1F = 0. The game then draws, takes, swaps and recalculates by itself. An empty weapon,
 * shield, body or helmet word is one its stat math ($80:DDB8), names and battles already handle. */
enum { kEtcAt = 0x0344, kEtcStep = 0x1C };
static const struct { uint8_t cur; uint16_t at; } kGearAt[2][2] = {   /* the page's first two rows, left and right */
    { { 0xFB, 0x0244 }, { 0xFD, 0x0260 } }, { { 0xFE, 0x02C4 }, { 0xFF, 0x02E0 } },
};
static void slot_cursor(unsigned at, int show)   /* $80:D7D4 and $80:D7E7 */
{
    const uint16_t top = show ? 0x227E : 0x2003, bot = show ? 0x227F : 0x2003;
    g_ram[0x2000 + at] = (uint8_t)top; g_ram[0x2001 + at] = (uint8_t)(top >> 8);
    g_ram[0x2040 + at] = (uint8_t)bot; g_ram[0x2041 + at] = (uint8_t)(bot >> 8);
}
static void slot_base(unsigned at, int step) { g_ram[0x0F1D] = (uint8_t)at; g_ram[0x0F1E] = (uint8_t)(at >> 8); g_ram[0x0F1F] = (uint8_t)step; }

void BofMenuInfoBeforeFrame(void)
{
    if (!BofMouseMenuPageOpen() || g_ram[0x0F02] != 0x20) return;
    const int cur = g_ram[0x0F04], gear = cur >= 0xFB;
    if (g_ram[0x0F03] != 0x0A) {   /* answered or left: the Etc. numbers again */
        if (gear) { g_ram[0x0F04] = 0; slot_base(kEtcAt, kEtcStep); }
        return;
    }
    if (g_ram[0x0F15] & 0x0F) return;   /* a real accessory */
    if (!gear && (!s_opt[kTakeOff].value || cur > 1)) return;
    /* A used-up place can keep its old number with a count of 0. The swap moves the whole word: make it empty. */
    const int idx = g_ram[0x0F12] + g_ram[0x0F10] * 3 + g_ram[0x0F0F];
    if (idx < 64 && !(g_ram[0x5141 + idx * 2] & 0x0F)) g_ram[0x5140 + idx * 2] = g_ram[0x5141 + idx * 2] = 0;
    int row = 2, col = cur & 1;
    for (int k = 0; k < 4 && gear; k++) if (kGearAt[k >> 1][k & 1].cur == cur) { row = k >> 1; col = k & 1; }
    const int was = row * 2 + col, press = g_ram[0x0CA9] & g_ram[0x0CAB];   /* the d-pad as $87:D244 reads it */
    if (press & 0x08) row = (row + 2) % 3;
    else if (press & 0x04) row = (row + 1) % 3;
    else if (gear && (press & 0x03)) col ^= 1;
    if (row * 2 + col != was) {
        slot_cursor((rd16(0x0F1D) + (gear ? 0 : cur * kEtcStep)) & 0x7FE, 0);
        if (row < 2) { g_ram[0x0F04] = kGearAt[row][col].cur; slot_base(kGearAt[row][col].at, 0); }
        else { g_ram[0x0F04] = (uint8_t)col; slot_base(kEtcAt, kEtcStep); }
        slot_cursor(rd16(0x0F1D) + (row < 2 ? 0 : col * kEtcStep), 1);
    }
    if (row < 2) g_ram[0x0F06] = 0x7F;   /* the game's own left and right ($87:D25B) wait: they count from 0 to 1 */
}

/* ---------------------------------------------------------------- accessory effect lines */

/* Each verified in the code that applies it; the stat ones also by equipping them (tools/test/inventory_tests.sh). */
static const struct { uint16_t item; const char *line; } kAccEffect[] = {
    { 0x0127, "EFFECT: ATK +10" },             /* Sash     $80:DE51, the ATK part of the recalc */
    { 0x013C, "EFFECT: ATK +10" },             /* Ring     $80:DE5A */
    { 0x0131, "EFFECT: ACT +10" },             /* Clog     $80:DDE6 */
    { 0x2186, "EFFECT: DEF +10" },             /* SkullRG  $80:DEF4 */
    { 0x2142, "EFFECT: ACT +20" },             /* WindBR   $80:DF3F */
    { 0x2145, "EFFECT: ACT +20  FATE +20" },   /* DarkBR   $80:DF47, $80:DFB1 */
    { 0x214C, "EFFECT: INT +8" },              /* MagicRG  $80:DF6F */
    { 0x218C, "EFFECT: INT +8" },              /* SmartRG  $80:DF77 (the Wisdom Ring; vanilla value) */
    { 0x2141, "EFFECT: +1 HP EACH STEP" },     /* LoveBR   $87:A721: the wearer's HP +1 a field step, up to max */
    { 0x214F, "ON THE LEAD: ENCOUNTERS /2" },  /* SilverBR $8A:E063: worn by the first member, the field */
    { 0x2167, "ON THE LEAD: ENCOUNTERS /2" },  /*   encounter value is halved ($8A:E044 LSR); MystSF the same */
};

/* With the Definitive balance on, these replace or add to the lines above (src/bof_debalance.c). */
static const struct { uint16_t item; const char *line; } kAccEffectDe[] = {
    { 0x214C, "EFFECT: INT +30" },
    { 0x218C, "EFFECT: INT +30" },
    { 0x2141, "+1 HP A STEP, MAGIC /2, NO DEATH" },   /* Ivory charm: walk heal, $84:D296/D2CD, $84:D574 */
    { 0x2144, "EFFECT: +1 HP EACH STEP" },             /* Cupid lyre $87:A71A */
    { 0x2167, "SPELLS COST HALF AP; LEAD: ENC /2" },   /* Spirit ring, rounding up */
    { 0x216B, "EFFECT: CURES ALL STATUS IN BATTLE" },  /* Light bangle $83:D614 */
    { 0x2143, "EFFECT: NO INSTANT DEATH" },            /* $84:D574 */
};

static int s_last_help = -1;

static void draw_item_help(const Canvas *c)
{
    if (!s_opt[kAccHelp].value) return;
    const int idx = g_ram[0x0F12] + g_ram[0x0F10] * 3 + g_ram[0x0F0F];
    const unsigned base = g_ram[0x0F0E] == 5 ? 0x5040 : 0x5140, slots = g_ram[0x0F0E] == 5 ? 127 : 64;
    if (idx >= (int)slots) return;
    const uint16_t w = rd16(base + idx * 2);
    if (!((w >> 8) & 0x0F)) return;
    const char *line = NULL;
    for (size_t i = 0; i < sizeof kAccEffect / sizeof kAccEffect[0]; i++)
        if ((kAccEffect[i].item & 0x30FF) == (w & 0x30FF)) line = kAccEffect[i].line;
    if (BofDeBalanceOn())
        for (size_t i = 0; i < sizeof kAccEffectDe / sizeof kAccEffectDe[0]; i++)
            if ((kAccEffectDe[i].item & 0x30FF) == (w & 0x30FF)) line = kAccEffectDe[i].line;
    if (!line) return;
    /* A strip on top of the help box: inside it, the game's third row and its page arrow fill the bottom. */
    box(c, 18, 131, 220, 14);
    text(c, 24, 134, line, kGold);
    if (s_log && (int)w != s_last_help) {
        s_last_help = w;
        fprintf(stderr, "[menuinfo] help item %04X -> %s\n", w, line);
    }
}

static int item_help_open(void)
{
    return (g_ram[0x0F0E] == 5 ? BofMouseFieldMenuOpen() : BofMouseMenuPageOpen()) && g_ram[0x0F0C] == 0xD2 && g_ram[0x0F02] == 0x0C;
}

int BofMenuInfoDraw(uint32_t *px, int stride, int w, int h, int pillar)
{
    if (!BofHudPictureVisible()) return 0;
    const int eq = equip_screen();
    if (eq) {
        Canvas c = { px, stride, w, h, 2 * pillar };
        draw_equip(&c, eq);
        return 1;
    }
    if (item_help_open()) {
        Canvas c = { px, stride, w, h, 2 * pillar };
        draw_item_help(&c);
        return 1;
    }
    const char *scr = BofMouseScreenName();
    if (!scr) { s_checked_shop = -1; return 0; }
    Canvas c = { px, stride, w, h, 2 * pillar };
    const int margin = (w / 2 - 256) / 2;
    if (!strcmp(scr, "shop list") && g_ram[0x0F02] == 0x12) draw_shop(&c, margin);
    else if (!strcmp(scr, "status sheet")) draw_status(&c);
    else if (!strcmp(scr, "magic list")) draw_magic(&c);
    else return 0;
    return 1;
}

/* ---------------------------------------------------------------- options */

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

static const char *const kOnOffText[] = { "OFF", "ON" };
static int opt_get(void *ud) { return ((Option *)ud)->value; }
static void opt_set(void *ud, int v)
{
    Option *o = (Option *)ud;
    o->value = v != 0;
    write_word(o->file, o->value ? "on" : "off");
}

void BofMenuInfoOnMachineReady(void)
{
    char word[16];
    const char *all = getenv("BOF_MENU");
    for (int i = 0; i < kOptions; i++) {
        if (read_word(s_opt[i].file, word, sizeof word)) s_opt[i].value = !strcmp(word, "on");
        if (all) s_opt[i].value = !strcmp(all, "on");
    }
    s_log = getenv("BOF_MENU_LOG") && atoi(getenv("BOF_MENU_LOG"));
    for (int i = 0; i < kOptions; i++) {
        SnesSettingItem it;
        memset(&it, 0, sizeof it);
        it.kind = kSnesSetting_Choice;
        it.label = s_opt[i].label;
        it.choices = kOnOffText;
        it.count = 2;
        it.get = opt_get;
        it.set = opt_set;
        it.ud = &s_opt[i];
        it.help = s_opt[i].help;
        snes_settings_menu_add(&it);
    }
}
