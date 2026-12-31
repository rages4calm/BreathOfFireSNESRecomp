/* Gameplay switches. All default to the original game; docs/BUGFIXES.md describes each one for players.
 *
 * Shared EXP: the battle reward ($83:D0C6) counts the living members up to the first block marked away ($48 bit
 * $40) - the reserve included - divides the EXP total $0FB0 by that count ($94:E902, rounded up) and adds the
 * share to each of them. Each member who crosses a threshold has its slot index added to the level-up list at $30,X
 * (battle direct page, $80 ends it); the victory sequence then levels each one as many times as its EXP allows
 * ($83:9957-99A3, re-testing after every level) and stops at Lv 99. On: the count is forced to 1, so everyone gets
 * the whole total, and the award loop walks every block in the roster ($7E:5038, $FF ends it) instead of stopping
 * at the first block marked away; the slot to block table ($81:903F) covers all eight slots. Members who are out
 * ($00 = 0) or whose status bars EXP ($49 bit 7) still get nothing, as before.
 * Definitive pool (as the Definitive Edition hack): the share is the original one, the loop walks the whole roster
 * as above, and each member paid starts from the party's highest EXP before the battle ($83:D124), so it ends with
 * that EXP plus the share; when the loop ends ($83:D181), every member in the party (+$00 != 0: the reserve, those
 * away and those down too) gets that same total, capped at 9,999,999 as the game caps it. The victory sequence
 * levels those in the level-up list as usual; a member who was down levels the next time it is paid.
 *
 * Uncapped damage and ATK/DEF: physical hits on enemies cap at 999 ($84:DE66), and so do the two other damage
 * paths that end in a cap ($84:D33F, $84:D985); the damage digits are drawn by $80:D6F6, which already prints a
 * thousands digit (4 BCD digits from $94:E85A). ATK and DEF are capped at 511 by the stat recalc ($80:DE74, DE98,
 * DF19, E024) and the equipment preview ($87:F593, F5B7). On: damage caps at 9,999 and ATK/DEF at 999. ATK x 100
 * no longer fits 16 bits, so the ATK / DEF ratio ($84:DCA2-DCC0) is computed in 32 bits here and clamped to
 * 65,535, the routine's own result width. A 4-digit number fills the blank tile before it, so it is drawn one tile
 * further right ($90:FD02/FD15). HP and AP were already capped at 999; STR, INT, ACT, FATE and the other base
 * stats are single bytes in the save (at most 255) and stay as they are.
 *
 * Party rotate: on the field, the host's two "Party rotate" title actions (R3 or E forward, L3 or Q back by default;
 * the player rebinds them in the controls settings or the launcher) rotate the front row with the same exchange as
 * the game's member swap $80:E3CC, repeated here (see swap_members). They are host buttons: the game never sees them,
 * so no SNES button changes meaning (Start used to do it, and Start opens the world map's scroll map). The L and R
 * choice (as the Definitive Edition hack and the GBA version) rotates with R and L instead; those two then no longer
 * open their menu pages. The player's button configuration ($7E:500C-F) is never changed.
 *
 * Diagnostics only (BOF_DEFX_PROBE): logs every physical hit ($84:DC32) and its final damage ($84:DE71).
 *
 * mod_hooks and mod_operands in recomp/bank00.cfg, bank03.cfg, bank04.cfg, bank07.cfg and bank10.cfg. */
#include "bof_defx.h"
#include "bof_debalance.h"
#include "bof_definitive.h"
#include "bof_denames.h"
#include "bof_lang.h"
#include "bof_romedit.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common_cpu_infra.h"
#include "common_rtl.h"
#include "config.h"
#include "host_paths.h"
#include "mod_operand.h"
#include "runner_input.h"
#include "snes_overlay_draw.h"   /* SNES_PAD_* */
#include "snes_settings_menu.h"
#include "snes/snes.h"
#include "snes/ppu.h"
#include "desktop/sdl_compat.h"
#include "host_pad_binding.h"
#include "keybinds.h"

extern int snes_frame_counter;
extern Ppu *g_ppu;

typedef struct Option {
    const char *file, *env, *label, *help;
    int value;
    const char *const *words, *const *texts;   /* NULL: off / on */
    int count;
} Option;

static const char *const kOffOn[] = { "off", "on" };
static const char *const kOffOnText[] = { "OFF", "ON" };
static const char *const kExpWords[] = { "off", "on", "pool" };
static const char *const kExpTexts[] = { "OFF", "WHOLE AMOUNT", "DEFINITIVE POOL" };
static const char *const kRotateWords[] = { "off", "on", "lr" };
static const char *const kRotateTexts[] = { "OFF", "ROTATE BUTTONS", "L AND R" };

static const char *const kQuitWords[] = { "off", "select_start" };
static const char *const kQuitTexts[] = { "OFF", "HOLD SELECT+START" };

enum { kSharedExp, kUncap, kRotate, kNames, kQuitPad, kOptions };
static Option s_opt[kOptions] = {
    { "shared_exp.txt", "BOF_SHARED_EXP", "SHARED EXP",
      "Whole amount: every member, reserve too, gets all the battle EXP. Definitive pool: all end a battle with the party's top EXP plus the share. Saves stay compatible.",
      0, kExpWords, kExpTexts, 3 },
    { "uncap.txt", "BOF_UNCAP", "UNCAP DAMAGE AND ATK/DEF",
      "On: damage can reach 9,999 (was 999) and ATK and DEF 999 (was 511). Saves stay compatible.", 0, NULL, NULL, 0 },
    { "party_rotate.txt", "BOF_PARTY_ROTATE", "PARTY ROTATE",
      "Rotate buttons: on the field, R3 or E moves the leader to the back of the front row, L3 or Q the other way (change them under Controls: Party rotate). L and R: R and L do it, and no longer open their menu pages.",
      0, kRotateWords, kRotateTexts, 3 },
    { "de_names.txt", "BOF_DE_NAMES", "DEFINITIVE NAMES",
      "On: items, gear and enemies use Definitive Edition's names (Antdt -> Antidote, BronzSD -> [sword] Long, Slime -> Goo). Dialogue is unchanged.", 0, NULL, NULL, 0 },
    { "quit_pad.txt", "BOF_QUIT_PAD", "QUIT WITH CONTROLLER",
      "Hold Select and Start together for one second while playing to close the game. It does not ask first: progress since your last save is lost.",
      0, kQuitWords, kQuitTexts, 2 },
};

/* ---- Shared EXP ----------------------------------------------------------------------------------------- */

/* $83:D0EB LDY $0FB0: the living front-row count in $09 is the divisor. */
uint32 BofDefxExpCount(CpuState *cpu, uint32 pc24)
{
    (void)pc24;
    if (s_opt[kSharedExp].value == 1) cpu->ram[(uint16)(cpu->D + 0x09)] = 1;
    return 0;
}

static uint32 s_pool_max;   /* Definitive pool: the party's highest EXP before this battle's award */

static uint32 block_exp(const uint8 *r, unsigned b) { return r[b + 0x54] | r[b + 0x55] << 8 | (uint32)r[b + 0x56] << 16; }
static void set_block_exp(uint8 *r, unsigned b, uint32 v)
{
    r[b + 0x54] = (uint8)v; r[b + 0x55] = (uint8)(v >> 8); r[b + 0x56] = (uint8)(v >> 16);
}

/* $83:D105 LDX #$1000: the award loop's count in $08 becomes the whole roster. Pool: also note the highest EXP. */
uint32 BofDefxExpLoop(CpuState *cpu, uint32 pc24)
{
    (void)pc24;
    const int v = s_opt[kSharedExp].value;
    if (v != 1 && v != 2) return 0;
    int n = 0;
    while (n < 8 && cpu->ram[0x5038 + n] != 0xFF) n++;
    if (n > 0) cpu->ram[(uint16)(cpu->D + 0x08)] = (uint8)n;
    if (v == 2) {
        s_pool_max = 0;
        for (unsigned b = 0x1000; b < 0x1500; b += 0xA0)
            if (cpu->ram[b] != 0 && cpu->ram[b + 0x0E] < 8 && block_exp(cpu->ram, b) > s_pool_max) s_pool_max = block_exp(cpu->ram, b);
    }
    return 0;
}

/* $83:D113 LDA $48,X; BIT #$40; BNE: a reserve block ends the loop. On: straight on to $83:D11A. */
uint32 BofDefxExpReserve(CpuState *cpu, uint32 pc24)
{
    (void)cpu;
    if (s_opt[kSharedExp].value != 1 && s_opt[kSharedExp].value != 2) return 0;
    return (pc24 & 0xFF0000u) | 0xD11Au;
}

/* $83:D124 REP #$20; TYA; STA $3E,X; ADC $54,X (X = the member paid, Y = the share). Pool: the member starts from
 * the party's highest EXP, so the game's own add and 9,999,999 cap give highest + share. */
uint32 BofDefxExpPool(CpuState *cpu, uint32 pc24)
{
    (void)pc24;
    if (s_opt[kSharedExp].value != 2) return 0;
    set_block_exp(cpu->ram, cpu->X, s_pool_max);
    return 0;
}

/* $83:D181, the award loop's end (Y = the share). Pool: every member in the party ends with the same total. Both: a
 * member the story keeps elsewhere (+$48 bit $40: Ryu while Nina is on her own) has its EXP but no level-up window
 * here (issue 43); it is taken off the list at $30 ($09 = its length; the entries are the blocks' +$0F), and levels up
 * after its first battle back, as many times as its EXP allows. */
uint32 BofDefxExpPoolEnd(CpuState *cpu, uint32 pc24)
{
    (void)pc24;
    if (s_opt[kSharedExp].value == 1 || s_opt[kSharedExp].value == 2) {
        uint8 *const list = &cpu->ram[(uint16)(cpu->D + 0x30)], *const count = &cpu->ram[(uint16)(cpu->D + 0x09)];
        int kept = 0;
        for (int i = 0; i < *count && i < 8; i++) {
            int away = 0;
            for (unsigned b = 0x1000; b < 0x1500; b += 0xA0)
                if (cpu->ram[b] && cpu->ram[b + 0x0F] == list[i] && (cpu->ram[b + 0x48] & 0x40)) away = 1;
            if (!away) list[kept++] = list[i];
        }
        *count = (uint8)kept;
    }
    if (s_opt[kSharedExp].value != 2) return 0;
    uint32 total = s_pool_max + cpu->Y;
    if (total > 9999999u) total = 9999999u;
    for (unsigned b = 0x1000; b < 0x1500; b += 0xA0)
        if (cpu->ram[b] != 0 && cpu->ram[b + 0x0E] < 8) set_block_exp(cpu->ram, b, total);
    return 0;
}

/* ---- Uncapped damage and ATK/DEF ------------------------------------------------------------------------ */

typedef struct Operand { uint32 pc; uint16 value; char balance; } Operand;
/* balance: what the Definitive balance switch alone does there (1: the same as uncap; 0: nothing; 2: its own value,
 * from the generated table: the DEF cap of 655). */
static const Operand kUncapOperands[] = {
    { 0x84DE66u, 10000, 1 }, { 0x84DE6Bu, 9999, 1 },   /* physical hit on an enemy */
    { 0x84D33Fu, 9999, 1 }, { 0x84D344u, 9999, 1 },
    { 0x84D985u, 9999, 0 }, { 0x84D98Au, 9999, 0 },
    { 0x80DE74u, 1000, 1 }, { 0x80DE79u, 999, 1 },     /* stat recalc: ATK */
    { 0x80DE98u, 1000, 1 }, { 0x80DE9Du, 999, 1 },
    { 0x80DF19u, 1000, 2 }, { 0x80DF1Eu, 999, 2 },     /* DEF */
    { 0x80E024u, 1000, 1 }, { 0x80E029u, 999, 1 },
    { 0x87F593u, 1000, 3 }, { 0x87F598u, 999, 3 },     /* equipment preview (DEF): 3 = the DEF cap, as the recalc */
};

int BofDefxUncapOn(void) { return s_opt[kUncap].value == 1; }

/* The DEF cap in force: 999 with uncap, 655 with the Definitive balance alone, else the original 511. */
unsigned BofDefxDefCap(void)
{
    uint16 v;
    if (BofDefxUncapOn()) return 999;
    if (BofDeBalanceOp(0x80DF1Eu, &v)) return v;
    return 511;
}

/* Uncap wins where both set a cap; the balance switch alone uses the Definitive Edition's caps. */
void BofDefxApplyCaps(void)
{
    const int uncap = BofDefxUncapOn(), bal = BofDeBalanceOn();
    for (size_t i = 0; i < sizeof kUncapOperands / sizeof kUncapOperands[0]; i++) {
        const Operand *o = &kUncapOperands[i];
        uint16 v = o->value;
        int set = uncap;
        if (!uncap && bal && o->balance == 1) set = 1;
        if (!uncap && bal && o->balance == 2) set = BofDeBalanceOp(o->pc, &v);
        if (!uncap && bal && o->balance == 3) { v = (uint16)(BofDefxDefCap() + (o->pc == 0x87F593u)); set = 1; }
        if (!set) snes_mod_operand_clear(o->pc);
        else if (!snes_mod_operand_set(o->pc, v)) fprintf(stderr, "[defx] no mod_operand at $%06X\n", (unsigned)o->pc);
    }
}

static void apply_uncap(void) { BofDefxApplyCaps(); }

/* $84:DCBA LDA $5F,Y; STA $0006; JSR $DE78 (16-bit A): ATK x 100 / DEF with only the low 16 bits of the product.
 * On: the quotient of the full product, clamped to 16 bits, with the divide's other results ($0002 = 0, $0004
 * shifted out, remainder in A), then on at $84:DCC3. */
uint32 BofDefxAtkRatio(CpuState *cpu, uint32 pc24)
{
    if (s_opt[kUncap].value != 1) return 0;
    uint8 *r = cpu->ram;
    const uint16 d = cpu->D, y = cpu->Y;
    const uint32 atk = r[(uint16)(d + 0x5D)] | r[(uint16)(d + 0x5E)] << 8;
    const uint32 def = r[(uint16)(y + 0x5F)] | r[(uint16)(y + 0x60)] << 8;
    const uint32 mul = BofDeBalanceAtkMul();   /* 100, or 65 with the Definitive balance */
    const uint32 q = def ? atk * mul / def : 0xFFFFu;
    const uint16 qq = q > 0xFFFFu ? 0xFFFF : (uint16)q;
    r[0] = (uint8)qq; r[1] = (uint8)(qq >> 8);
    r[2] = r[3] = r[4] = r[5] = 0;
    r[6] = (uint8)def; r[7] = (uint8)(def >> 8);
    cpu->A = def ? (uint16)(atk * mul % def) : 0;
    return (pc24 & 0xFF0000u) | 0xDCC3u;
}

/* $87:F5B7 BIT #$FE00; BEQ; LDA #$01FF (16-bit A): the equipment preview's other 511 cap. On: 999. */
uint32 BofDefxEquipCap(CpuState *cpu, uint32 pc24)
{
    if (s_opt[kUncap].value != 1 && !BofDeBalanceOn()) return 0;
    if (cpu->A > BofDefxDefCap()) cpu->A = (uint16)BofDefxDefCap();
    return (pc24 & 0xFF0000u) | 0xF5BFu;
}

/* $90:FD02 / $90:FD15 LDX #$04E6: where the battle message draws the damage after "Down" (4 tiles, the first one blank
 * below 1,000). On, for 1,000 or more: one tile further right, so the number keeps its space. */
uint32 BofDefxDamageDigits(CpuState *cpu, uint32 pc24)
{
    if (s_opt[kUncap].value != 1 && !BofDeBalanceOn()) return 0;
    const unsigned v = cpu->ram[0] | cpu->ram[1] << 8;
    cpu->X = v >= 1000 ? 0x04E8 : 0x04E6;
    cpu->_flag_Z = 0;
    cpu->_flag_N = 0;
    return pc24 + 3;
}

/* ---- Party rotate --------------------------------------------------------------------------------------- */

/* The game's own member swap is $80:E3CC (X, Y = two party blocks), used by the story's party operations ($84:EB3A).
 * Its graphics step yields to the game's task scheduler, so it cannot be called from a hook; this repeats it:
 *  - $80:E412 exchanges the character's bytes, $0E (id), $10-$11 (sprite set), $17-$19 and $40-$77, and keeps
 *    the slot's own ($0F slot index, position, animation state);
 *  - for a front-row slot, $80:E3EC starts the animation again from the new sprite set (member_picture
 *    below), and $84:EA92 copies the character's 16 colours ($8F:8000 + $81:F3F8[id], the $81:F416 set when
 *    $49 has $60; Nina after flag $1D and Karn while fused have their own) into both palette buffers at
 *    $0500/$0700 + 32 x slot (slot + 4 on map $56) and sets $00A3 bit 1 to upload them. */
static uint16 rom_word(uint32 addr)
{
    const uint8 *rom = g_snes->cart->rom;
    const uint32 o = ((addr >> 16) & 0x7Fu) * 0x8000u + (addr & 0x7FFFu);
    return (uint16)(rom[o] | rom[o + 1] << 8);
}

static void member_palette(uint8 *r, uint16 blk)
{
    const unsigned id = r[blk + 0x0E];
    unsigned x = id * 2, y;
    int have_y = 0;
    if (x == 0x0A) {
        const unsigned n = (r[0x5030] & 0xF0) >> 4;
        if (n) x = (n - 1) * 2 + 0x16;
    } else if (x == 4 && (r[0x5480 + (0x1D >> 3)] & (1u << (0x1D & 7)))) {
        y = 0x5980; have_y = 1;
    }
    if (!have_y) y = rom_word(0x81F3F8u + x);
    if (r[blk + 0x49] & 0x60) y = rom_word(0x81F416u + x);
    unsigned slot = r[blk + 0x0F];
    if ((r[0x0C8E] | r[0x0C8F] << 8) == 0x56) slot += 4;
    for (unsigned i = 0; i < 32; i++) {
        const uint8 v = g_snes->cart->rom[0x0Fu * 0x8000u + ((y + i) & 0x7FFFu)];   /* $8F:8000 + y */
        r[0x0500 + slot * 32 + i] = v;
        r[0x0700 + slot * 32 + i] = v;
    }
    BofDeKaiserFieldLoaded(r, blk, slot * 32);   /* Ryu after the ending: gold (src/bof_definitive.c) */
    r[0x00A3] |= 2;
}

void BofDefxMemberPalette(uint8 *r, uint16 blk) { member_palette(r, blk); }

/* The picture a member shows goes with the slot, the drawings with the character. Each sprite set ($10-$11) has the
 * same list of animations: $81:FAF7 and $81:FAFF pick from it by direction ($34), standing and walking, each with a
 * second four for $81 & 9. slot_picture tells which one a slot shows now, member_picture starts the same one from the
 * new character's set, as $80:C5B6 does. $80:E3EC only starts the standing one ($87:A97A): the story swaps nobody who
 * is walking. Here people do, and slid along in the other one's picture (issue 46). */
enum { kPictures = 20 };   /* bytes of $81:FAF7 that name an animation: 0-$12, even */
static unsigned set_picture(unsigned set, unsigned which)
{
    return rom_word(0x8CDF00u + ((which + rom_word(0x8CDF00u + set)) & 0xFFFF));
}

static unsigned slot_picture(const uint8 *r, uint16 blk)
{
    const uint8 *const o = r + blk;
    unsigned dir = o[0x34] & 3;
    if (r[0x0DE7]) dir = (dir + (r[0x0DFE] >> 4)) & 3;   /* $87:A95B: the turned view */
    if (o[0x81] & 9) dir += 4;
    const unsigned stand = rom_word(0x81FAF7u + dir) & 0xFF, walk = rom_word(0x81FAFFu + dir) & 0xFF;
    const unsigned set = o[0x10] | o[0x11] << 8, now = o[0x12] | o[0x13] << 8;
    if (now == set_picture(set, walk)) return walk;
    if (now == set_picture(set, stand)) return stand;
    for (unsigned which = 0; which < kPictures; which += 2)
        if (now == set_picture(set, which)) return which;
    return stand;
}

static void member_picture(uint8 *r, uint16 blk, unsigned which)
{
    uint8 *const o = r + blk;
    const unsigned set = o[0x10] | o[0x11] << 8, anim = set_picture(set, which);
    o[0x12] = o[0x14] = (uint8)anim; o[0x13] = o[0x15] = (uint8)(anim >> 8);
    const unsigned first = rom_word(0x8CDF00u + anim);   /* frames to show it, picture */
    o[0x16] = (uint8)first; o[0x1C] = (uint8)(first >> 8);
    const unsigned pic = first >> 8;
    const unsigned shape = rom_word(0x888000u + ((pic + rom_word(0x888000u + set)) & 0xFFFF));
    o[0x1A] = (uint8)shape; o[0x1B] = (uint8)(shape >> 8);
    if (o[0x1F]) return;
    const unsigned tiles = rom_word(0x8CC000u + ((pic + rom_word(0x8CC000u + set)) & 0xFFFF));
    o[0x3A] = (uint8)tiles; o[0x3B] = (uint8)(tiles >> 8);
}

static void swap_members(uint8 *r, uint16 a, uint16 b)
{
    static const uint8 kRanges[][2] = { { 0x0E, 1 }, { 0x10, 2 }, { 0x17, 3 }, { 0x40, 0x38 } };
    const uint16 blk[2] = { a, b };
    const unsigned shows[2] = { slot_picture(r, a), slot_picture(r, b) };
    for (size_t k = 0; k < sizeof kRanges / sizeof kRanges[0]; k++)
        for (unsigned i = 0; i < kRanges[k][1]; i++) {
            const uint8 t = r[a + kRanges[k][0] + i];
            r[a + kRanges[k][0] + i] = r[b + kRanges[k][0] + i];
            r[b + kRanges[k][0] + i] = t;
        }
    for (int k = 0; k < 2; k++) {
        if (r[blk[k] + 0x0F] >= 4) continue;
        member_palette(r, blk[k]);
        member_picture(r, blk[k], shows[k]);
    }
}

/* $87:A15A, the field's button handler once Select is ruled out ($0C8A = 0, $82 bit 2 clear). The front row is the
 * first four blocks in the party ($00 != 0, as the roster builder $80:FB8E counts them). */
static void rotate(uint8 *w, int back)
{
    const uint8 *r = w;
    if (r[0x1001] != 2 || r[0x0E28] || r[0x0C89] || r[0x0C8A]) return;   /* field, no box, no battle, no menu */
    int n = 0;
    while (n < 4 && r[0x1000 + n * 0xA0] != 0 && r[0x100E + n * 0xA0] < 8) n++;
    if (n < 2) return;
    if (!back) for (int i = 0; i + 1 < n; i++) swap_members(w, (uint16)(0x1000 + i * 0xA0), (uint16)(0x1000 + (i + 1) * 0xA0));
    else for (int i = n - 1; i > 0; i--) swap_members(w, (uint16)(0x1000 + (i - 1) * 0xA0), (uint16)(0x1000 + i * 0xA0));
}

/* The rotate buttons: title actions 2 (forward) and 3 (back), bits $2000 and $4000 of player 1's seat in the
 * recorded input word (snesrecomp runner_input.h), so replays and netplay see them too. A new press is kept for a
 * few frames, until the field handler below takes it; outside the field it lapses. Both at once do nothing. */
static int s_rot_req, s_rot_ttl;

/* BOF_ROTATE_AT=N[,bN...] (tests): the forward button (bN: the back one) pressed at frame N, as BOF_DIAG_MARK_AT. */
static uint16 test_press(void)
{
    static const char *at;
    static int init;
    if (!init) { init = 1; at = getenv("BOF_ROTATE_AT"); }
    for (const char *e = at; e && *e; ) {
        const int back = *e == 'b';
        if (atol(e + back) == (long)snes_frame_counter) return back ? 0x4000 : 0x2000;
        e = strchr(e, ','); if (e) e++;
    }
    return 0;
}

/* The title actions' buttons the host's own poll (PollTitleActions, snesrecomp host_main.c) leaves out. It reads the
 * pad bindings only when config.ini [Controller] SourceP1 is 2 (gamepad) and the key bindings only when it is 1
 * (keyboard). SourceP1 is 1 in every config.ini the game writes, while a seated pad still plays player 1 alongside
 * the keyboard, so R3/L3 (and any pad button bound to the Field Guide) did nothing for almost everyone, while the
 * "L and R" choice, which goes through the SNES buttons, worked (Carl's playtest, 2026-12-21). Here: every pad the
 * host has opened (SDL keeps its state), and the keys when the source is the pad. Same focus rule as the host's. */
uint32_t BofDefxActionsHostSkips(void)
{
    uint32_t actions = 0;
    static int test = -1;
    if (test < 0) test = getenv("BOF_VPAD_AT") != NULL;   /* headless: no window has focus */
    if (!SDL_GetKeyboardFocus() && !test) return 0;
    int n = 0;
    SDL_JoystickID *ids = SDL_GetGamepads(&n);
    for (int p = 0; ids && p < n; p++) {
        SDL_Gamepad *pad = SDL_GetGamepadFromID(ids[p]);
        if (!pad) continue;   /* not one the host opened (EnableGamepad off, no free seat) */
        uint32_t buttons = 0;
        int16_t axes[6];
        for (int b = 0; b < SDL_GAMEPAD_BUTTON_COUNT && b < 32; b++)
            if (SDL_GetGamepadButton(pad, (SDL_GamepadButton)b)) buttons |= 1u << b;
        for (int a = 0; a < 6; a++) axes[a] = SDL_GetGamepadAxis(pad, (SDL_GamepadAxis)a);
        for (int i = 0; i < 3; i++)
            if (SnesHostPadBindingDown(g_config.input_action_pad[i], buttons, axes)) actions |= 0x1000u << i;
    }
    SDL_free(ids);
    if (g_config.player_src[0] == 2) {
        const uint8_t *keys = snesrecomp_sdl_get_keyboard_state();
        for (int i = 0; keys && i < 3; i++)
            if (keybinds_binding_down(keys, 0, g_config.input_action_key[i])) actions |= 0x1000u << i;
    }
    return actions;
}

/* The second gamepad's buttons, for player 1. Only with two gamepads: another device's resting stick could hold a direction. */
uint32_t BofDefxOnePlayerPads(uint32_t human)
{
    const uint16_t second = SnesInputSeat(human, 1) & 0x0FFF;
    if (!second) return 0;
    int n = 0, open = 0;
    SDL_JoystickID *ids = SDL_GetGamepads(&n);
    for (int i = 0; ids && i < n; i++) open += SDL_GetGamepadFromID(ids[i]) != NULL;
    SDL_free(ids);
    return open > 1 ? SnesInputPackSeat(second, 0) : 0;
}

/* BOF_VPAD_AT=N[,b] (tests): an SDL virtual gamepad is plugged in on the first frame and holds SDL gamepad button b
 * (default 8, R3: the stick click) N frames later for 10 frames, through the host's own device events and seating,
 * as a real pad's would arrive. BOF_VPAD_OTHER=1: a device that is no gamepad is plugged in before it, as Linux lists
 * some keyboards, mice and dongles (issue 16). */
void BofDefxVirtualPadTest(void)
{
    static const char *at;
    static int init;
    static SDL_JoystickID id;
    static long press;
    static int button = SDL_GAMEPAD_BUTTON_RIGHT_STICK;
    if (!init) { init = 1; at = getenv("BOF_VPAD_AT"); }
    if (!at) return;
    if (!id) {
        press = (long)snes_frame_counter + atol(at);
        if (strchr(at, ',')) button = atoi(strchr(at, ',') + 1);
        SDL_VirtualJoystickDesc d;
        if (getenv("BOF_VPAD_OTHER")) {
            SDL_INIT_INTERFACE(&d);
            d.type = SDL_JOYSTICK_TYPE_THROTTLE;
            d.naxes = 2; d.nbuttons = 2;
            d.name = "virtual dongle";
            SDL_AttachVirtualJoystick(&d);
        }
        SDL_INIT_INTERFACE(&d);
        d.type = SDL_JOYSTICK_TYPE_GAMEPAD;
        d.vendor_id = 0x0B05; d.product_id = 0x1ABE;   /* the ROG Ally's built-in controls */
        d.naxes = 6; d.nbuttons = 15;
        d.name = "virtual test pad";
        id = SDL_AttachVirtualJoystick(&d);
        fprintf(stderr, "[vpad] attached %u at frame %d\n", (unsigned)id, snes_frame_counter);
    }
    SDL_Joystick *j = id ? SDL_GetJoystickFromID(id) : NULL;
    if (!j) return;
    const int down = snes_frame_counter >= press && snes_frame_counter < press + 10;
    SDL_SetJoystickVirtualButton(j, button, down);
}

void BofDefxRotateInputs(uint32_t human)
{
    static uint16 held;
    const uint16 now = (SnesInputSeat(human, 0) & 0x6000) | test_press();
    const uint16 pressed = now & ~held;
    held = now;
    if (s_rot_ttl > 0 && --s_rot_ttl == 0) s_rot_req = 0;
    if (!pressed || s_opt[kRotate].value != 1) return;
    if (pressed == 0x6000 || now == 0x6000) { s_rot_req = 0; s_rot_ttl = 0; return; }
    s_rot_req = (pressed & 0x2000) ? 1 : -1;
    s_rot_ttl = 4;
}

/* Quit with controller (issue 48): Select and Start and no other button (a thumb on the stick or d-pad does not matter)
 * held for a second of real time (fast-forward
 * runs more frames). The window's close event does the rest, so everything is saved as with any other way out. */
void BofDefxQuitInputs(uint32_t human)
{
    static Uint64 since;
    static int asked;
    const int held = s_opt[kQuitPad].value == 1 && (SnesInputSeat(human, 0) & 0x0F0F) == (SNES_PAD_SELECT | SNES_PAD_START);
    if (!held) { since = 0; asked = 0; return; }
    const Uint64 now = SDL_GetTicks();
    if (!since) since = now ? now : 1;
    if (asked || now - since < 1000) return;
    asked = 1;
    fprintf(stderr, "[defx] Select+Start held: closing the game\n");
    SDL_Event e;
    memset(&e, 0, sizeof e);
    e.type = SDL_QUIT;
    SDL_PushEvent(&e);
}

/* Rotate buttons: a request from BofDefxRotateInputs. L and R: newly pressed in the low pad byte ($0CA8 & $0CAA:
 * A $80, X $40, L $20, R $10), the bits the handler below turns into menu pages. R rotates forward, L back; either
 * one then returns at the handler's RTS ($87:A16C), so no page opens. */
uint32 BofDefxRotate(CpuState *cpu, uint32 pc24)
{
    const int v = s_opt[kRotate].value;
    const uint8 *r = cpu->ram;
    if (v == 1) {
        if (s_rot_req) rotate(cpu->ram, s_rot_req < 0);
        s_rot_req = 0; s_rot_ttl = 0;
        return 0;
    }
    if (v != 2) return 0;
    const uint8 lr = r[0x0CA8] & r[0x0CAA] & 0x30;
    if (!lr) return 0;
    rotate(cpu->ram, !(lr & 0x10));
    return (pc24 & 0xFF0000u) | 0xA16Cu;
}

/* config.ini [Controller] Action2Key/Action2Pad (forward) and Action3Key/Action3Pad (back): SDL scancodes and the
 * host's pad codes (SDL button + 1; snesrecomp host_pad_binding.h). The host leaves a missing key at 0, unbound;
 * here a missing key gets its default, so a key the player cleared (written as 0, or -1 for a pad) stays cleared.
 * E, Q and the stick clicks are used by nothing else: the game's keys are the pad's (keybinds.ini), the host's
 * hotkeys are [KeyMap], the Field Guide's key is M by default, and the stick clicks feed no SNES button. */
static int config_names(const char *text, const char *key)
{
    const size_t n = strlen(key);
    for (const char *p = text; p && *p; p = strchr(p, '\n'), p = p ? p + 1 : NULL) {
        while (*p == ' ' || *p == '\t') p++;
        if (!_strnicmp(p, key, n) && (p[n] == ' ' || p[n] == '\t' || p[n] == '=')) return 1;
    }
    return 0;
}

void BofDefxAfterConfig(void)
{
    static const struct { const char *key; int pad, index, value; } kDefaults[] = {
        { "Action2Key", 0, 1, 8 },    /* SDL_SCANCODE_E */
        { "Action2Pad", 1, 1, 9 },    /* SDL_CONTROLLER_BUTTON_RIGHTSTICK + 1: R3 */
        { "Action3Key", 0, 2, 20 },   /* SDL_SCANCODE_Q */
        { "Action3Pad", 1, 2, 8 },    /* SDL_CONTROLLER_BUTTON_LEFTSTICK + 1: L3 */
    };
    char path[1100], *text = NULL;
    if (snesrecomp_exe_dir_path("config.ini", path, sizeof path)) {
        FILE *f = fopen(path, "rb");
        if (f) {
            fseek(f, 0, SEEK_END);
            const long size = ftell(f);
            fseek(f, 0, SEEK_SET);
            if (size > 0 && (text = (char *)malloc((size_t)size + 1)) != NULL) {
                const size_t got = fread(text, 1, (size_t)size, f);
                text[got] = 0;
            }
            fclose(f);
        }
    }
    for (size_t i = 0; i < sizeof kDefaults / sizeof kDefaults[0]; i++) {
        if (text && config_names(text, kDefaults[i].key)) continue;
        int *slot = kDefaults[i].pad ? g_config.input_action_pad : g_config.input_action_key;
        if (slot[kDefaults[i].index] == 0) slot[kDefaults[i].index] = kDefaults[i].value;
    }
    free(text);
}

/* ---- Five-digit battle EXP --------------------------------------------------------------------------------
 * $83:D07B prints the victory message's EXP and gold: the value in $0000 becomes BCD through $94:E85A, which keeps
 * four digits (a 16-bit SED/ADC drops the carry past the thousands), then $D085-D0C4 writes the digits as $30+n to
 * [$0A]+1..., counting them in Y; the callers store Y as the string's length (TYA; STA [$0A]). Definitive balance
 * lets a battle give up to 19,999 EXP (as the hack does, $83:D04F/D054; bof_debalance.c), which the original
 * printed modulo 10,000. Here a value of 10,000 or more is written whole, the same way, and the routine returns at
 * its RTS. Below 10,000 the game's own code runs, so nothing changes with the switch off. */
uint32 BofDefxRewardDigits(CpuState *cpu, uint32 pc24)
{
    uint8 *r = cpu->ram;
    const unsigned v = (unsigned)(r[0] | r[1] << 8);   /* STY $0000 (absolute; the data bank is $7E here) */
    const uint16 dp = cpu->D;                            /* [$0A] is direct-page */
    if (v < 10000 || r[(uint16)(dp + 0x0C)] != 0x7E) return 0;
    char digits[8];
    const int n = snprintf(digits, sizeof digits, "%u", v);
    const uint16 dst = (uint16)(r[(uint16)(dp + 0x0A)] | r[(uint16)(dp + 0x0B)] << 8);
    for (int i = 0; i < n; i++) r[(uint16)(dst + 1 + i)] = (uint8)digits[i];
    cpu->Y = (uint16)n;
    return (pc24 & 0xFF0000u) | 0xD0C5u;
}

/* ---- Diagnostics ---------------------------------------------------------------------------------------- */

uint32 BofDefxHitProbe(CpuState *cpu, uint32 pc24)
{
    (void)pc24;
    const uint16 d = cpu->D;
    const uint8 *r = cpu->ram;
    fprintf(stderr, "[defx] hit f=%d att=%04X id=%02X wpn=%02X%02X atk=%u tgt=%04X\n", snes_frame_counter, d,
            r[(uint16)(d + 0x0E)], r[(uint16)(d + 0x69)], r[(uint16)(d + 0x68)],
            (unsigned)(r[(uint16)(d + 0x5D)] | r[(uint16)(d + 0x5E)] << 8),
            (unsigned)(r[(uint16)(d + 0x3C)] | r[(uint16)(d + 0x3D)] << 8));
    return 0;
}

/* $84:DE71 STX $0F3A: the physical hit's final damage (X). */
uint32 BofDefxDamageProbe(CpuState *cpu, uint32 pc24)
{
    (void)pc24;
    fprintf(stderr, "[defx] damage f=%d att=%04X tgt=%04X atk=%u def=%u dmg=%u\n", snes_frame_counter, cpu->D, cpu->Y,
            (unsigned)(cpu->ram[(uint16)(cpu->D + 0x5D)] | cpu->ram[(uint16)(cpu->D + 0x5E)] << 8),
            (unsigned)(cpu->ram[(uint16)(cpu->Y + 0x5F)] | cpu->ram[(uint16)(cpu->Y + 0x60)] << 8), (unsigned)cpu->X);
    return 0;
}

/* ---- Options -------------------------------------------------------------------------------------------- */

static int opt_count(const Option *o) { return o->words ? o->count : 2; }
static const char *opt_word(const Option *o, int v) { return o->words ? o->words[v] : kOffOn[v]; }
static int word_value(const Option *o, const char *w)
{
    for (int i = 0; i < opt_count(o); i++)
        if (!strcmp(w, opt_word(o, i))) return i;
    return -1;
}

static void load(Option *o)
{
    char path[1024], word[32] = "";
    if (snesrecomp_exe_dir_path(o->file, path, sizeof path)) {
        FILE *f = fopen(path, "r");
        if (f) {
            if (fscanf(f, "%31s", word) == 1 && word_value(o, word) >= 0) o->value = word_value(o, word);
            fclose(f);
        }
    }
    const char *e = getenv(o->env);   /* test override; never saved */
    if (e && word_value(o, e) >= 0) o->value = word_value(o, e);
}

static void apply_names(void);

static int opt_get(void *ud) { return ((Option *)ud)->value; }
static void opt_set(void *ud, int value)
{
    Option *o = (Option *)ud;
    if (value < 0 || value >= opt_count(o)) return;
    o->value = value;
    if (o == &s_opt[kUncap]) apply_uncap();
    if (o == &s_opt[kNames]) apply_names();
    char path[1024];
    if (!snesrecomp_exe_dir_path(o->file, path, sizeof path)) return;
    FILE *f = fopen(path, "wb");
    if (!f) { fprintf(stderr, "[defx] cannot write %s\n", path); return; }
    fprintf(f, "%s\n", opt_word(o, value));
    fclose(f);
}

/* ---- Definitive names ------------------------------------------------------------------------------------
 * The item ($A7:F200 + 14n) and enemy ($8B:A000 + 31n) names are data the menus, shops and battle read from the
 * cartridge each time they draw one, so the 8-byte records are swapped in the loaded image (bof_denames.c,
 * generated by tools/defx/gen_names.py), through the guarded image edit at the next frame boundary
 * (src/bof_romedit.c). The original bytes are kept to swap back. English only: a language pack brings its own
 * names. */
enum { kMaxNames = 512 };
static uint8_t s_name_orig[kMaxNames][8];
static uint8_t s_name_long[kMaxNames];   /* the Definitive name is longer than the original */
static int name_len(const uint8_t *b);
static int s_name_saved, s_name_on;

static void apply_names(void) { BofRomEditRequest(); }

/* The names as the switch wants them, written into the edit's copy of the image (src/bof_romedit.c). */
void BofDefxFillNames(uint8_t *image, size_t size)
{
    /* The Definitive script calls everything by its Definitive name, so it always brings them. */
    const int want = (s_opt[kNames].value == 1 || BofLangScript()) && !strcmp(BofLangCode(), "en");
    if (!s_name_saved) {   /* the first fill sees the player's image: keep its names to put back */
        for (int i = 0; i < kBofDeNameCount && i < kMaxNames; i++) {
            const uint32_t o = ((kBofDeNames[i].pc24 >> 16) & 0x7F) * 0x8000u + (kBofDeNames[i].pc24 & 0x7FFF);
            if (o + 8 <= size) memcpy(s_name_orig[i], image + o, 8);
        }
        s_name_saved = 1;
    }
    for (int i = 0; i < kBofDeNameCount && i < kMaxNames; i++) {
        const uint32_t o = ((kBofDeNames[i].pc24 >> 16) & 0x7F) * 0x8000u + (kBofDeNames[i].pc24 & 0x7FFF);
        if (o + 8 <= size) memcpy(image + o, want ? kBofDeNames[i].bytes : s_name_orig[i], 8);
    }
    s_name_on = want;
    for (int i = 0; i < kBofDeNameCount && i < kMaxNames; i++)
        s_name_long[i] = name_len(kBofDeNames[i].bytes) > name_len(s_name_orig[i]);
}

int BofDefxNamesOn(void) { return s_name_on; }

/* A save state keeps the picture it was made on. A state made with the Definitive names on, loaded with them off,
 * showed the Definitive names still printed in an open list, now without the icons drawn over their first letter
 * ("EKing", "RArmband" for [crown]King, [ring]Armband) until the game drew that list again. So after a state loads
 * with the names off, every Definitive name still printed in a tile map, in VRAM and in the game's WRAM copies of
 * its maps (the list is uploaded from $7E:2800 each frame), is replaced by the original name, as the game would
 * print it now. A name is found by its tiles: each character is a top and a bottom tile ($81:8905 + code*4), the
 * bottom one a map row (32 words) below. Whole names are matched with no letter right after them, and a counted
 * cell's first six letters followed by "x" (the item cell printer $80:E177 cuts a stackable's name to six; the count's "x" is tile $058 under a blank). The
 * tile attributes (palette, priority) are kept. Names the two settings print alike are left alone. */
static uint16_t s_tile_top[256], s_tile_bot[256];
static int is_letter(int c) { return (c >= 0xC1 && c <= 0xDA) || (c >= 0x81 && c <= 0x9A); }

static int scrub_map(uint16_t *m, size_t words, const uint8_t *from, int n, int need_x, const uint8_t *to, int want)
{
    int hits = 0;
    for (size_t i = 0; i + 32 + (size_t)n + 1 < words; i++) {
        int k = 0;
        while (k < n && (m[i + k] & 0x3FF) == s_tile_top[from[k]] && (m[i + 32 + k] & 0x3FF) == s_tile_bot[from[k]]) k++;
        if (k < n) continue;
        const uint16_t nt = m[i + n] & 0x3FF, nb = m[i + 32 + n] & 0x3FF;
        int next = -1;
        for (int c = 0x20; c < 0x100 && next < 0; c++) if (s_tile_top[c] == nt && s_tile_bot[c] == nb) next = c;
        if (need_x ? !(nt == s_tile_top[0x7F] && nb == 0x058) : is_letter(next)) continue;   /* the count's "x" cell */
        if (i > 0) {   /* nor a letter right before it */
            const uint16_t pt = m[i - 1] & 0x3FF, pb = m[i + 31] & 0x3FF;
            int prev = -1;
            for (int c = 0x20; c < 0x100 && prev < 0; c++) if (s_tile_top[c] == pt && s_tile_bot[c] == pb) prev = c;
            if (is_letter(prev)) continue;
        }
        int cells = n;   /* a longer original runs on only over blank cells */
        while (cells < want && i + 32 + (size_t)cells < words && (m[i + cells] & 0x3FF) == s_tile_top[0x7F]
               && (m[i + 32 + cells] & 0x3FF) == s_tile_bot[0x7F]) cells++;
        /* every cell takes a plain letter's attributes: an icon cell had the icon's own palette */
        const uint16_t at = m[i + 1] & 0xFC00, ab = m[i + 33] & 0xFC00;
        for (int k2 = 0; k2 < cells; k2++) {
            const uint8_t c = k2 < 8 && to[k2] && to[k2] != 0x7F ? to[k2] : 0x7F;
            m[i + k2] = (uint16_t)(at | s_tile_top[c]);
            m[i + 32 + k2] = (uint16_t)(ab | s_tile_bot[c]);
        }
        hits++;
        i += (size_t)n - 1;
    }
    return hits;
}

/* True when an original name (the image holds them now) starts with these n bytes: then the text on screen may be
 * that item's own name, not a Definitive one (Definitive's item 125 "Charm x9" against the original Charm). */
static int original_starts_with(const uint8_t *text, int n)
{
    static const struct { uint32_t base; int stride, lo, hi; } kTables[] = {
        { 0xA7F200u, 14, 8, 128 }, { 0xA7E200u, 16, 0, 96 }, { 0xA7E800u, 16, 0, 160 }, { 0x8BA000u, 31, 0, 130 } };
    for (size_t t = 0; t < sizeof kTables / sizeof kTables[0]; t++)
        for (int k = kTables[t].lo; k < kTables[t].hi; k++) {
            const uint8 *nm = RomPtr(kTables[t].base + (uint32_t)(k * kTables[t].stride));
            if (!nm) continue;
            int j = 0;   /* a blank is a blank, 0 or $7F */
            while (j < n && (nm[j] == text[j] || ((!nm[j] || nm[j] == 0x7F) && (!text[j] || text[j] == 0x7F)))) j++;
            if (j == n) return 1;
        }
    return 0;
}

void BofDefxNamesAfterStateLoad(void)
{
    if (s_name_on || !g_ppu) return;
    for (int c = 0; c < 256; c++) {
        const uint8 *t = RomPtr(0x818905u + (uint32_t)c * 4);
        s_tile_top[c] = t ? (uint16_t)((t[0] | t[1] << 8) & 0x3FF) : 0xFFFF;
        s_tile_bot[c] = t ? (uint16_t)((t[2] | t[3] << 8) & 0x3FF) : 0xFFFF;
    }
    int hits = 0;
    for (int i = 0; i < kBofDeNameCount; i++) {
        const uint8 *orig = RomPtr(kBofDeNames[i].pc24);   /* the names are off: the image holds the originals */
        if (!orig) continue;
        const uint8_t *de = kBofDeNames[i].bytes;
        const int dl = name_len(de), ol = name_len(orig);
        if (dl < 3 || !memcmp(de, orig, 8)) continue;
        uint16_t *maps[2] = { g_ppu->vram, (uint16_t *)g_ram };
        const size_t words[2] = { 0x8000, 0x10000 };
        for (int m = 0; m < 2; m++) {
            if (!original_starts_with(de, dl)) hits += scrub_map(maps[m], words[m], de, dl, 0, orig, ol);
            if (dl > 6 && !original_starts_with(de, 6)) hits += scrub_map(maps[m], words[m], de, 6, 1, orig, 6);
        }
    }
    if (hits) fprintf(stderr, "[defx] state loaded with the Definitive names off: %d name(s) on screen reprinted\n", hits);
}

/* Item names in dialogue. Control code $0A ($80:B727) points $18-$1A at an item's 8-byte name record and the glyph
 * loop prints it a byte at a time ($80:BA15 LDA [$18]; a 0 byte ends it). The original script's lines were written
 * for the original names, so a longer Definitive name (Iron Ore for I.Ore) can push the line past the window's
 * frame, and the letters outside it are never cleared (Tantar's "...the Iron Ore. OK?", playtest mark 1797797336).
 *
 * So the dialogue prints the Definitive name, as the menus, shops and battle do, whenever the whole rest of the
 * line still fits inside the window; only where it would not fit does it print the original. The glyph loop writes
 * into a copy of BG3's map at $7E:2000 (64 bytes a tile row, the cursor $08 an offset into it, $2040 the bottom
 * halves), so the window's right frame ($0F0, the vertical border tile) is found in the cursor's own row. The rest
 * of the line is read ahead from the script pointer $02-$04 ($80:BD61 steps it, wrapping banks) up to the line's
 * end: a glyph (>= $0E) is one cell, $03 n a dictionary word ($8C:B400 + word n, ended by $03), $05 a colour switch
 * (no cell), $0D n a sound (no cell), $0A/$0B/$0C n another item name (as many cells as the shorter of its two
 * names, the one this same check falls back to), $00/$01/$02/$04 end the line. Any other code (a party member's
 * name, a number) makes the width unknown, and the original is kept: it is the one the script was written for. */
static int name_len(const uint8_t *b) { int n = 0; while (n < 8 && b[n]) n++; return n; }

static uint8_t script_byte(const CpuState *cpu, uint32_t a)
{
    if ((a >> 16) == 0x7E) return cpu->ram[a & 0xFFFF];
    if ((a >> 16) == 0x7F) return cpu->ram[0x10000 | (a & 0xFFFF)];
    if ((a & 0xFFFF) < 0x8000) return 0;
    const uint8 *p = RomPtr(a);
    return p ? *p : 0;
}
static uint32_t script_next(uint32_t a)   /* $80:BD61 */
{
    uint16_t lo = (uint16_t)(a + 1);
    uint32_t bank = a >> 16;
    if (bank != 0x7E && lo < 0x8000) { lo = (uint16_t)(lo + 0x8000); bank++; }
    return bank << 16 | lo;
}

/* Cells the script prints after the name up to the end of its line; -1 when it cannot be known. */
/* The cells an item name code ($0A/$0B/$0C n) prints at most: its record is found as $80:DBE1 finds it, base and
 * size per category from $81:92F2. */
static int item_name_cells(const CpuState *cpu, uint8_t code, uint8_t id)
{
    const uint32_t t = 0x8192F2u + 4u * (uint32_t)(code - 0x0A);
    const uint32_t rec = 0xA70000u | (uint16_t)((script_byte(cpu, t) | script_byte(cpu, t + 1) << 8) + id * script_byte(cpu, t + 2));
    uint8_t cur[8];
    for (int j = 0; j < 8; j++) cur[j] = script_byte(cpu, rec + (uint32_t)j);
    int n = name_len(cur);
    for (int i = 0; i < kBofDeNameCount && i < kMaxNames; i++)
        if (kBofDeNames[i].pc24 == rec && s_name_saved && name_len(s_name_orig[i]) < n) n = name_len(s_name_orig[i]);
    return n;
}

static int rest_of_line(const CpuState *cpu, uint32_t a)
{
    int n = 0;
    for (int guard = 0; guard < 64; guard++) {
        const uint8_t b = script_byte(cpu, a);
        if (b >= 0x0E) { n++; a = script_next(a); continue; }
        switch (b) {
        case 0x00: case 0x01: case 0x02: case 0x04: return n;
        case 0x05: a = script_next(a); continue;
        case 0x0D: a = script_next(script_next(a)); continue;
        case 0x0A: case 0x0B: case 0x0C:
            a = script_next(a);
            n += item_name_cells(cpu, b, script_byte(cpu, a));
            a = script_next(a);
            continue;
        case 0x03: {
            a = script_next(a);
            const uint8_t k = script_byte(cpu, a);
            a = script_next(a);
            const uint32_t t = 0x8CB400u + 2u * k;
            uint16_t w = (uint16_t)(script_byte(cpu, t) | script_byte(cpu, t + 1) << 8);
            uint32_t s = 0x8C0000u | (uint16_t)(w + 0xB400);
            for (int j = 0; j < 32; j++, s++) {
                const uint8_t c = script_byte(cpu, s);
                if (c == 0x03) break;
                if (c < 0x0E) return -1;
                n++;
            }
            continue;
        }
        default: return -1;
        }
    }
    return -1;
}

static int s_dlg_name = -1;      /* the name record being printed and whether it is the Definitive one */
static uint32_t s_dlg_at;
static int s_dlg_def;

static uint32_t s_story_rec;   /* a story-text name being printed from its Definitive record (BofDefxStoryName) */

uint32 BofDefxNameGlyph(CpuState *cpu, uint32 pc24)
{
    if (!s_name_on || BofLangScript()) return 0;   /* the Definitive script's lines were written for these names */
    const uint16 d = cpu->D;
    const uint32 p = cpu->ram[(uint16)(d + 0x18)] | cpu->ram[(uint16)(d + 0x19)] << 8 | (uint32)cpu->ram[(uint16)(d + 0x1A)] << 16;
    if (s_story_rec && p >= s_story_rec && p < s_story_rec + 8) return 0;   /* already measured: print it whole */
    for (int i = 0; i < kBofDeNameCount && i < kMaxNames; i++) {
        if (!s_name_long[i] || p < kBofDeNames[i].pc24 || p >= kBofDeNames[i].pc24 + 8) continue;
        if (p == kBofDeNames[i].pc24 || s_dlg_name != i || s_dlg_at != p) {   /* a name starts: does it fit? */
            const uint16_t cur = (uint16_t)(cpu->ram[(uint16)(d + 0x08)] | cpu->ram[(uint16)(d + 0x09)] << 8);
            const int col = (cur & 0x3F) >> 1, row = cur & 0xFFC0;
            int edge = -1;
            for (int c = col; c < 32 && edge < 0; c++) {
                const uint32_t o = 0x2000u + (uint32_t)((row + 2 * c) & 0xFFFF);
                if (((cpu->ram[o] | cpu->ram[o + 1] << 8) & 0x3FF) == 0x0F0) edge = c;
            }
            const uint32_t sp = cpu->ram[(uint16)(d + 0x02)] | cpu->ram[(uint16)(d + 0x03)] << 8 | (uint32)cpu->ram[(uint16)(d + 0x04)] << 16;
            const int rest = edge >= 0 ? rest_of_line(cpu, sp) : -1;
            const int left = name_len(kBofDeNames[i].bytes) - (int)(p - kBofDeNames[i].pc24);
            s_dlg_def = rest >= 0 && left + rest <= edge - col;
            s_dlg_name = i;
            static int probe = -1;   /* BOF_DEFX_PROBE: also logs each dialogue name's fit */
            if (probe < 0) probe = getenv("BOF_DEFX_PROBE") != NULL;
            if (probe)
                fprintf(stderr, "[defx] f=%d dialogue name $%06X col %d frame %d rest %d: %s\n", snes_frame_counter,
                        (unsigned)kBofDeNames[i].pc24, col, edge, rest, s_dlg_def ? "Definitive" : "original");
        }
        s_dlg_at = p + 1;
        if (s_dlg_def) return 0;                                  /* the Definitive name, as the image holds it */
        const uint8_t ch = s_name_orig[i][p - kBofDeNames[i].pc24];
        if (!ch) { s_dlg_name = -1; return (pc24 & 0xFF0000u) | 0xBA0Fu; }   /* the original name ends here */
        cpu->A = ch;                                              /* as LDA [$18] left it (B is 0, from the XBA) */
        return (pc24 & 0xFF0000u) | 0xBA19u;
    }
    return 0;
}

/* Item names typed into the story text. Thirteen lines spell an old item name out letter by letter instead of
 * through a name code (GnPwdr seven times, WtrJr three, Remedy twice, B.Rang once), and three more where the word
 * plainly means the item (the Statue that lets you into Wisdon, the thief's Book, the Fruit for the sorceress).
 * With the Definitive names on, those lines say the item's Definitive name, as the menus do.
 *
 * $80:BA3D is where the text handler reads the next script byte. When the script pointer reaches one of those
 * names (and its bytes are still the original's, so a changed script is left alone), the name is printed from
 * its Definitive record the way code $0A prints one: $18-$1A at the record, $16 = 8, waiting bit $0B.1, and the
 * pointer past the typed name. Only the name changes; the words around it are the script's own.
 *
 * The name is measured first, as BofDefxNameGlyph measures a $0A name. If the line no longer fits, it wraps:
 * the space before the first word that would cross the frame becomes a new line (the handler's own $02, so the
 * next line is indented as the script's are). The words carried down then join the script's next line where
 * they fit there (its $02 becomes a space), or else take a line of their own when the window has one free on
 * this page. Only when neither works does the line keep the original name. */
typedef struct StoryName { uint32_t at, rec; uint8_t len, bytes[6]; } StoryName;
static const StoryName kStoryNames[] = {
    { 0x8CA9B5u, 0xA7F510u, 6, { 0xD2, 0x85, 0x8D, 0x85, 0x84, 0x99 } },   /* Remedy -> Detoxant */
    { 0x8CA9EBu, 0xA7F510u, 6, { 0xD2, 0x85, 0x8D, 0x85, 0x84, 0x99 } },
    { 0x8D8613u, 0xA7F51Eu, 5, { 0xD7, 0x94, 0x92, 0xCA, 0x92 } },         /* WtrJr -> WaterJar */
    { 0x8D8720u, 0xA7F51Eu, 5, { 0xD7, 0x94, 0x92, 0xCA, 0x92 } },
    { 0x8D8F60u, 0xA7F51Eu, 5, { 0xD7, 0x94, 0x92, 0xCA, 0x92 } },
    { 0x8D9D6Cu, 0xA7E7D0u, 6, { 0xC2, 0x2E, 0xD2, 0x81, 0x8E, 0x87 } },   /* B.Rang -> Boomrang */
    { 0x8DACB9u, 0xA7F59Cu, 6, { 0xC7, 0x8E, 0xD0, 0x97, 0x84, 0x92 } },   /* GnPwdr -> GunGrain */
    { 0x8DAD03u, 0xA7F59Cu, 6, { 0xC7, 0x8E, 0xD0, 0x97, 0x84, 0x92 } },
    { 0x8DAD1Du, 0xA7F59Cu, 6, { 0xC7, 0x8E, 0xD0, 0x97, 0x84, 0x92 } },
    { 0x8DBED3u, 0xA7F59Cu, 6, { 0xC7, 0x8E, 0xD0, 0x97, 0x84, 0x92 } },
    { 0x8DBFB2u, 0xA7F59Cu, 6, { 0xC7, 0x8E, 0xD0, 0x97, 0x84, 0x92 } },
    { 0x8DC107u, 0xA7F59Cu, 6, { 0xC7, 0x8E, 0xD0, 0x97, 0x84, 0x92 } },
    { 0x8ED32Eu, 0xA7F59Cu, 6, { 0xC7, 0x8E, 0xD0, 0x97, 0x84, 0x92 } },
    { 0x8DD103u, 0xA7F6C2u, 6, { 0xD3, 0x94, 0x81, 0x94, 0x95, 0x85 } },   /* Statue -> HolyIdol (Wisdon) */
    { 0x8EDC06u, 0xA7F5D4u, 4, { 0xC2, 0x8F, 0x8F, 0x8B } },               /* Book -> CodeBook (the thief's) */
    { 0x8EE0C4u, 0xA7F858u, 5, { 0xC6, 0x92, 0x95, 0x89, 0x94 } },         /* Fruit -> TeaFruit */
};
enum { kStoryCount = (int)(sizeof kStoryNames / sizeof kStoryNames[0]) };

static uint32_t s_story_break, s_story_join;   /* script bytes to print as a new line / as a space, once */

static uint16_t tile_at(const CpuState *cpu, int row, int col)
{
    const uint32_t o = 0x2000u + (uint32_t)((row + 2 * col) & 0xFFFF);
    return (uint16_t)((cpu->ram[o] | cpu->ram[o + 1] << 8) & 0x3FF);
}

/* Where a line that starts after a new line begins: $80:B9C7 puts the cursor at $0F + $80 and indents it one cell
 * unless the line starts with byte $3A. */
static int next_line_col(const CpuState *cpu, uint16_t base, uint32_t first)
{
    return ((base & 0x3F) >> 1) + (script_byte(cpu, first) != 0x3A);
}

/* The new lines ($02) left on this page, up to its end ($00/$01/$04); -1 when a code is not known. */
static int lines_left(const CpuState *cpu, uint32_t a)
{
    int n = 0;
    for (int guard = 0; guard < 256; guard++) {
        const uint8_t b = script_byte(cpu, a);
        a = script_next(a);
        if (b >= 0x0E || b == 0x05 || b == 0x06) continue;
        switch (b) {
        case 0x00: case 0x01: case 0x04: return n;
        case 0x02: n++; continue;
        case 0x03: case 0x07: case 0x0A: case 0x0B: case 0x0C: case 0x0D: a = script_next(a); continue;
        default: return -1;
        }
    }
    return -1;
}

static int s_story_probe = -1;
static void story_log(const StoryName *sn, const char *what, int col, int edge, int rest)
{
    if (s_story_probe < 0) s_story_probe = getenv("BOF_DEFX_PROBE") != NULL;
    if (s_story_probe)
        fprintf(stderr, "[defx] f=%d story name $%06X col %d frame %d rest %d: %s\n", snes_frame_counter,
                (unsigned)sn->at, col, edge, rest, what);
}

uint32 BofDefxStoryName(CpuState *cpu, uint32 pc24)
{
    s_story_rec = 0;
    if (!s_name_on) { s_story_break = s_story_join = 0; return 0; }
    const uint16 d = cpu->D;
    const uint32_t p = cpu->ram[(uint16)(d + 0x02)] | cpu->ram[(uint16)(d + 0x03)] << 8 | (uint32_t)cpu->ram[(uint16)(d + 0x04)] << 16;
    if (s_story_break == p && script_byte(cpu, p) == 0x7F) {   /* the wrap: this space becomes a new line */
        s_story_break = 0;
        cpu->A = 0x02;
        return (pc24 & 0xFF0000u) | 0xBA42u;
    }
    if (s_story_join == p && script_byte(cpu, p) == 0x02) {    /* the carried words join the next line */
        s_story_join = 0;
        cpu->A = 0x7F;
        return (pc24 & 0xFF0000u) | 0xBA42u;
    }
    const StoryName *sn = NULL;
    for (int i = 0; i < kStoryCount && !sn; i++) if (kStoryNames[i].at == p) sn = &kStoryNames[i];
    if (!sn) return 0;
    uint32_t end = p;
    for (int j = 0; j < sn->len; j++, end = script_next(end))
        if (script_byte(cpu, end) != sn->bytes[j]) return 0;       /* not the original script here */
    uint8_t name[8];
    for (int j = 0; j < 8; j++) name[j] = script_byte(cpu, sn->rec + (uint32_t)j);
    const int len = name_len(name);

    const uint16_t cur = (uint16_t)(cpu->ram[(uint16)(d + 0x08)] | cpu->ram[(uint16)(d + 0x09)] << 8);
    const uint16_t base = (uint16_t)(cpu->ram[(uint16)(d + 0x0F)] | cpu->ram[(uint16)(d + 0x10)] << 8);
    const int col = (cur & 0x3F) >> 1, row = cur & 0xFFC0;
    int edge = -1;
    for (int c = col; c < 32 && edge < 0; c++) if (tile_at(cpu, row, c) == 0x0F0) edge = c;
    const int rest = edge >= 0 ? rest_of_line(cpu, end) : -1;
    if (rest < 0) { story_log(sn, "original (width unknown)", col, edge, rest); return 0; }

    if (len + rest > edge - col) {
        /* Wrap at the last space (a main-script $7F, not one inside a dictionary word) that keeps the line inside. */
        uint32_t a = end, brk = 0, eol = 0;
        int w = len, at_brk = -1;
        for (int guard = 0; guard < 64 && !eol; guard++) {
            const uint8_t b = script_byte(cpu, a);
            if (b == 0x7F && w <= edge - col) { brk = a; at_brk = w; }
            if (b >= 0x0E) { w++; a = script_next(a); continue; }
            switch (b) {
            case 0x00: case 0x01: case 0x02: case 0x04: eol = a; break;
            case 0x05: a = script_next(a); break;
            case 0x0D: a = script_next(script_next(a)); break;
            case 0x03: case 0x0A: case 0x0B: case 0x0C: {
                const int r0 = rest_of_line(cpu, a), r1 = rest_of_line(cpu, script_next(script_next(a)));
                w += r0 - r1;
                a = script_next(script_next(a));
                break;
            }
            default: guard = 64; break;
            }
        }
        if (!brk || !eol) { story_log(sn, "original (no place to wrap)", col, edge, rest); return 0; }
        const int carried = w - at_brk - 1;
        const uint32_t after_brk = script_next(brk);
        const int carried_room = edge - next_line_col(cpu, base, after_brk);
        int ok = 0;
        if (carried <= carried_room && script_byte(cpu, eol) == 0x02) {
            const uint32_t next = script_next(eol);
            const int nxt = rest_of_line(cpu, next);
            if (nxt >= 0 && carried + 1 + nxt <= carried_room) { s_story_join = eol; ok = 1; story_log(sn, "Definitive, wrapped onto the next line", col, edge, rest); }
        }
        if (!ok && carried <= carried_room) {
            /* A line of its own: the page must have one free. Lines run every $80 from the window's first inner
             * row; one fits where both its tile rows are inside the frame. */
            int top = row;
            while (top >= 0x40 && tile_at(cpu, top - 0x40, edge) == 0x0F0) top -= 0x40;
            int lines = 0;
            while (lines < 8 && tile_at(cpu, top + 0x80 * lines, edge) == 0x0F0 && tile_at(cpu, top + 0x80 * lines + 0x40, edge) == 0x0F0) lines++;
            const int here = (row - top) / 0x80, left = lines_left(cpu, end);
            if (left >= 0 && here + 1 + 1 + left <= lines) { ok = 1; story_log(sn, "Definitive, wrapped onto a free line", col, edge, rest); }
        }
        if (!ok) { story_log(sn, "original (does not fit, no free line)", col, edge, rest); return 0; }
        s_story_break = brk;
    } else {
        story_log(sn, "Definitive", col, edge, rest);
    }
    cpu->ram[(uint16)(d + 0x02)] = (uint8)end;
    cpu->ram[(uint16)(d + 0x03)] = (uint8)(end >> 8);
    cpu->ram[(uint16)(d + 0x04)] = (uint8)(end >> 16);
    cpu->ram[(uint16)(d + 0x18)] = (uint8)sn->rec;
    cpu->ram[(uint16)(d + 0x19)] = (uint8)(sn->rec >> 8);
    cpu->ram[(uint16)(d + 0x1A)] = (uint8)(sn->rec >> 16);
    cpu->ram[(uint16)(d + 0x16)] = 8;
    cpu->ram[(uint16)(d + 0x0B)] |= 0x02;
    s_story_rec = sn->rec;
    return (pc24 & 0xFF0000u) | 0xBA13u;                        /* CLC / RTS, as code $0A leaves */
}

static void arm(uint32 pc)
{
    if (!snes_mod_hook_arm(pc, true)) fprintf(stderr, "[defx] no mod_hook at $%06X in this build\n", (unsigned)pc);
}

void BofDefxOnMachineReady(void)
{
    for (int i = 0; i < kOptions; i++) load(&s_opt[i]);
    arm(0x83D0EBu); arm(0x83D105u); arm(0x83D113u); arm(0x83D124u); arm(0x83D181u);
    arm(0x84DCBAu); arm(0x87F5B7u); arm(0x90FD02u); arm(0x90FD15u);
    arm(0x87A15Au);
    arm(0x80BA15u); arm(0x80BA3Du);
    arm(0x83D07Eu);
    apply_uncap();
    if (getenv("BOF_DEFX_PROBE")) { arm(0x84DC32u); arm(0x84DE71u); }
    for (int i = 0; i < kOptions; i++) {
        SnesSettingItem it;
        memset(&it, 0, sizeof it);
        it.kind = kSnesSetting_Choice;
        it.label = s_opt[i].label;
        it.choices = s_opt[i].texts ? s_opt[i].texts : kOffOnText;
        it.count = opt_count(&s_opt[i]);
        it.get = opt_get;
        it.set = opt_set;
        it.ud = &s_opt[i];
        it.help = s_opt[i].help;
        snes_settings_menu_add(&it);
    }
}
