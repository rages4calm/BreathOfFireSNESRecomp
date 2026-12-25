/* Inventory option and switchable game-data fixes (M12/M13). All default to the original game; docs/BUGFIXES.md
 * describes each fix for players.
 *
 * Full bag from the start: $80:DBD4 answers "last bag slot" for every caller (field menus, shops, chests,
 * storage, the battle item menu): $3E (64 slots) once event flag 0 is set when Ox joins, else $2F (48).
 * The hook at $80:DBDA sends the routine to its own LDA #$3E; RTL, so the flags come from that load. The
 * save always holds 64 slots, so nothing about the save format changes.
 *
 * Nina's EXP curve: her row of the EXP table ($8B:C000 + 2*$126, 3 bytes per level) climbs 7,000-12,000
 * a level up to Lv 46 and then needs 513,000 more for Lv 47. The smooth curve keeps her own values up to
 * Lv 21 and from Lv 47 on and fills Lv 22-46 with the average shape of Ryu, Bo, Ox, Gobi, Karn and Mogu
 * between those two points, computed from the loaded ROM at start. Every read of the table goes through
 * one of seven LDA long,X sites; each hook answers Nina's entries from the smooth row and skips the load.
 * EXP itself is never rewritten, so a save is unaffected; Nina simply levels when she reaches the new
 * threshold.
 *
 * Damage overflow: the physical damage step multiplies the attacker's ATK by 100 into 32 bits ($84:DCA2,
 * product at $0004-$0007), then overwrites the high word with the target's DEF ($84:DCBA) and divides only the
 * low 16 bits ($84:DE78). An ATK of 656 or more wraps, so the hit is far weaker than it should be. The recalc
 * caps ATK at 511 and ATK-Up adds at most 50 once a battle ($84:D0CF/D0D6), but turning into a zombie in
 * battle doubles ATK with no cap ($84:D4D5), so any fighter with 328+ ATK reaches it. The fix, at the divide
 * call ($84:DCC0), saturates the dividend at 65,535 when the true product is larger: the hit is computed as if
 * ATK were 655 instead of wrapping.
 *
 * Sort items: puts the bag in the game's own category order (items, weapons, armour; each by index) and merges
 * stacks the way the game's own merge ($80:DAD8) allows: category-0 items below index $20, 9 to a stack. Nothing
 * is added or lost: the per-item totals are checked before the new bag is written, and only the slots the game
 * uses ($80:DBD4: 48, or 64 with event flag 0 or Full bag) are touched. It runs only where no game code holds a
 * bag slot: the hero walking the field, or the field menu's / a shop's top icon bar (the item, equip and sell
 * lists all read the bag afresh when they open). Two ways in: the Esc menu's SORT ITEMS NOW row (applied at the
 * next frame boundary), and the AUTO-SORT option, which sorts whenever one of those icon bars is open. Both write
 * WRAM before a real frame runs (before_run_frame), so run-ahead, rewind and save states see an ordinary bag.
 * Test only: BOF_BAG_SORT_AT=<n>[,<n>...] presses SORT ITEMS NOW before the n-th real frame of the session (1 = the
 * first, after any --load-state); BOF_BAG_SORT_LOG=1 logs each sort with the new bag.
 *
 * Test only (never armed unless set): BOF_DEBUG_START=0..7 takes the game's own chapter-start branch at
 * $80:F720 when a new game begins by setting the marks it tests ($0121 = $90, $0122 = 16n): 4 = seven members at Lv 24,
 * 5 = all eight at Lv 29, with their gear and story flags (7, all eight at Lv 99, returns to the file menu).
 *
 * mod_hooks in recomp/bank80.cfg, bank03.cfg and bank04.cfg. */
#include "bof_gamedata.h"
#include "bof_debalance.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bof_fieldguide.h"
#include "common_cpu_infra.h"
#include "common_rtl.h"
#include "bof_definitive.h"
#include "host_paths.h"
#include "snes_settings_menu.h"
#include "snes/snes.h"

enum {
    kBagHook = 0x80DBDAu, kBagTarget = 0x80DBDEu, kDamageHook = 0x84DCC0u,
    kStartHook = 0x80F720u,
};
static const uint32 kExpSites[] = { 0x83998Cu, 0x83D1E1u, 0x83D1EEu, 0x83D1FCu, 0x83D20Au, 0x84DEFAu, 0x84DF02u };

typedef struct Option {
    const char *file, *env, *label, *help;
    const char *const *names, *const *choices;
    int count, value;
} Option;

static const char *const kOffOn[] = { "off", "on" };
static const char *const kOffOnText[] = { "OFF", "ON" };
static const char *const kCurveNames[] = { "original", "smooth" };
static const char *const kCurveText[] = { "ORIGINAL", "SMOOTH" };

enum { kFullBag, kNinaExp, kDamageFix, kAutoSort, kOptions };
static Option s_opt[kOptions] = {
    { "full_bag.txt", "BOF_FULL_BAG", "FULL BAG",
      "On: the bag holds 64 items from the start instead of 48 until Ox joins. Saves stay compatible.",
      kOffOn, kOffOnText, 2, 0 },
    { "nina_exp.txt", "BOF_NINA_EXP", "NINA EXP CURVE",
      "Design choice, not a recovered original. Smooth spreads the huge Lv 46 to 47 jump over Lv 22-46.",
      kCurveNames, kCurveText, 2, 0 },
    { "fix_damage_overflow.txt", "BOF_FIX_DAMAGE_OVERFLOW", "FIX: HIGH ATK DAMAGE",
      "Bug fix. A fighter with 656+ ATK (a zombie doubles it) hits far too weakly as the sum wraps. On: no wrap.",
      kOffOn, kOffOnText, 2, 0 },
    { "bag_sort.txt", "BOF_BAG_SORT", "ITEMS: AUTO-SORT",
      "On: whenever the field menu or a shop opens, the bag is sorted (items, weapons, armour) and stacks merged. "
      "SORT ITEMS NOW below does it once.", kOffOn, kOffOnText, 2, 0 },
};

/* ---- Nina's smooth row -------------------------------------------------------------------------------- */

enum { kRowLen = 98, kNina = 2, kLo = 19, kHi = 45 };   /* entry i = total EXP to reach level i+2 */
static uint32 s_row[kRowLen];
static int s_row_ok = -1;   /* -1 not built, 0 refused (data not the expected shape), 1 ready */

static uint32 exp_entry(const uint8 *rom, int ch, int i)
{
    const uint8 *p = rom + 0x5C000 + ch * 0x126 + i * 3;   /* LoROM $8B:C000 */
    return p[0] | p[1] << 8 | (uint32)p[2] << 16;
}

static void build_row(void)
{
    s_row_ok = 0;
    if (!g_snes || !g_snes->cart || !g_snes->cart->rom || g_snes->cart->romImageSize < 0x5C000 + 9 * 0x126) return;
    const uint8 *rom = g_snes->cart->rom;
    for (int i = 0; i < kRowLen; i++) s_row[i] = exp_entry(rom, kNina, i);
    /* Guard: only the row this fix was written for (a jump far larger than the steps before it). */
    const uint32 step = s_row[kHi - 1] - s_row[kHi - 2], jump = s_row[kHi] - s_row[kHi - 1];
    if (jump < 10 * step) { fprintf(stderr, "[gamedata] Nina EXP row not as expected (%u, %u, %u); smoothing off\n", (unsigned)s_row[kHi - 2], (unsigned)s_row[kHi - 1], (unsigned)s_row[kHi]); return; }
    static const int kShape[] = { 0, 1, 3, 4, 5, 6 };
    for (int i = kLo + 1; i < kHi; i++) {
        double p = 0;
        for (int k = 0; k < 6; k++) {
            const double lo = exp_entry(rom, kShape[k], kLo), hi = exp_entry(rom, kShape[k], kHi);
            p += (exp_entry(rom, kShape[k], i) - lo) / (hi - lo);
        }
        p /= 6;
        uint32 v = (uint32)((s_row[kLo] + p * (s_row[kHi] - s_row[kLo])) / 100 + 0.5) * 100;
        if (v <= s_row[i - 1]) v = s_row[i - 1] + 100;
        s_row[i] = v;
    }
    s_row_ok = s_row[kHi - 1] < s_row[kHi];
}

uint32 BofNinaExp(CpuState *cpu, uint32 pc24)
{
    if (s_opt[kNinaExp].value != 1 || BofDeLevelsOn()) return 0;   /* the hack's table has its own row for her */
    if (s_row_ok < 0) build_row();
    if (s_row_ok != 1) return 0;
    const unsigned x = cpu->X, base = kNina * 0x126;
    if (x < base || x >= base + 0x126 || (x - base) % 3) return 0;
    /* The sites at $..1EE, $..1FC, $..20A and $84:DF02 read the third byte ($8B:C002,X). */
    const uint16 pc = (uint16)pc24;
    const int high = pc == 0xD1EE || pc == 0xD1FC || pc == 0xD20A || pc == 0xDF02;
    const uint32 v = s_row[(x - base) / 3];
    const uint16 w = high ? (uint16)(v >> 16) : (uint16)v;
    if (cpu->m_flag) cpu->A = (uint16)((cpu->A & 0xFF00) | (w & 0xFF));
    else cpu->A = w;
    const uint16 r = cpu->m_flag ? (uint16)(w & 0xFF) : w;   /* the load's own N and Z */
    cpu->_flag_Z = r == 0;
    cpu->_flag_N = cpu->m_flag ? (r & 0x80) != 0 : (r & 0x8000) != 0;
    return pc24 + 4;   /* past the LDA long,X */
}

/* Total EXP character `ch` (0..7) needs to reach level+1, as the game reads it (Nina's smooth row when that option
 * is on); 0 for level 99 or a character without a row. */
uint32_t BofGameDataExpForNext(int ch, int level)
{
    if (ch < 0 || ch > 7 || level < 1 || level >= 99) return 0;
    if (ch == kNina && s_opt[kNinaExp].value == 1 && !BofDeLevelsOn()) {
        if (s_row_ok < 0) build_row();
        if (s_row_ok == 1) return s_row[level - 1];
    }
    if (!g_snes || !g_snes->cart || !g_snes->cart->rom || g_snes->cart->romImageSize < 0x5C000 + 8 * 0x126) return 0;
    return exp_entry(g_snes->cart->rom, ch, level - 1);
}

/* ---- Bag ------------------------------------------------------------------------------------ */

uint32 BofFullBag(CpuState *cpu, uint32 pc24)
{
    (void)cpu;
    if (s_opt[kFullBag].value != 1) return 0;
    return (pc24 & 0xFF0000u) | (kBagTarget & 0xFFFFu);   /* LDA #$3E; RTL */
}

/* ---- Sort items ------------------------------------------------------------------------------------------ */

enum { kBag = 0x5140 };
static int s_sort_pending, s_sort_log;
static int s_sort_at[8], s_sort_at_count, s_frames;

int BofGameDataBagSlots(void) { return ((g_ram[0x5480] & 1) || s_opt[kFullBag].value == 1) ? 64 : 48; }
static uint16_t bag_word(int i) { return (uint16_t)(g_ram[kBag + 2 * i] | g_ram[kBag + 2 * i + 1] << 8); }
static int word_count(uint16_t w) { return (w >> 8) & 0x0F; }
/* $80:DAD8's merge test, minus its "same item" part: category 0, index below $20. */
static int stackable(uint16_t w) { return !(w & 0x3000) && (w & 0x7F) < 0x20; }
static uint32_t sort_key(uint16_t w) { return (uint32_t)((w >> 12) & 3) << 24 | (uint32_t)(w & 0xFF) << 16 | (w & 0xF0FF); }

/* The field menu's or a shop's top icon bar (src/bof_mouse.c's field bar / shop bar), not a battle. */
static int icon_bar_open(void)
{
    if (g_ram[0x0088] & 0x80) return 0;
    if (g_ram[0x0F0C] == 0xC6 && g_ram[0x0F02] == 0x12 && g_ram[0x0F03] == 0x00) return 1;
    return g_ram[0x0F0C] == 0xC4 && g_ram[0x0F02] == 0x10 && g_ram[0x0F03] == 0x02;
}
static int sort_safe(void) { return BofFgFreeField() || icon_bar_open(); }

/* Totals per item (word without its count nibble): 64 slots hold at most 64 different keys. */
typedef struct Total { uint16_t key; int count; } Total;
static int totals(const uint16_t *w, int n, Total *t)
{
    int k = 0;
    for (int i = 0; i < n; i++) {
        if (!word_count(w[i])) continue;
        const uint16_t key = w[i] & 0xF0FF;
        int j = 0;
        while (j < k && t[j].key != key) j++;
        if (j == k) { t[k].key = key; t[k].count = 0; k++; }
        t[j].count += word_count(w[i]);
    }
    return k;
}

/* The sorted bag in out[0..n). */
static void sorted_bag(const uint16_t *in, uint16_t *out, int n)
{
    int m = 0;
    Total t[64];
    const int keys = totals(in, n, t);
    for (int i = 0; i < n; i++) {   /* everything that does not stack, word for word */
        const uint16_t w = in[i];
        if (word_count(w) && !stackable(w)) out[m++] = w;
    }
    for (int j = 0; j < keys; j++) {   /* stacks rebuilt from the totals, 9 to a stack */
        if (!stackable(t[j].key)) continue;
        for (int left = t[j].count; left > 0; left -= 9) out[m++] = (uint16_t)(t[j].key | (left > 9 ? 9 : left) << 8);
    }
    for (int i = 1; i < m; i++) {   /* insertion sort: stable; full stacks first */
        const uint16_t w = out[i];
        int j = i - 1;
        while (j >= 0 && (sort_key(out[j]) > sort_key(w) || (sort_key(out[j]) == sort_key(w) && word_count(out[j]) < word_count(w)))) {
            out[j + 1] = out[j];
            j--;
        }
        out[j + 1] = w;
    }
    for (int i = m; i < n; i++) out[i] = 0;
}

static int sort_bag(const char *why)
{
    const int n = BofGameDataBagSlots();
    uint16_t out[64], in[64];
    for (int i = 0; i < n; i++) in[i] = bag_word(i);
    sorted_bag(in, out, n);
    int same = 1;   /* empty slots count as equal whatever their id byte */
    for (int i = 0; i < n; i++) if (out[i] != in[i] && (word_count(out[i]) || word_count(in[i]))) same = 0;
    if (same) return 0;
    Total a[64], b[64];
    const int ka = totals(in, n, a), kb = totals(out, n, b);
    int ok = ka == kb;
    for (int i = 0; ok && i < ka; i++) {
        int j = 0;
        while (j < kb && b[j].key != a[i].key) j++;
        ok = j < kb && b[j].count == a[i].count;
    }
    if (!ok) { fprintf(stderr, "[gamedata] sort refused: totals would change\n"); return 0; }
    for (int i = 0; i < n; i++) { g_ram[kBag + 2 * i] = (uint8_t)out[i]; g_ram[kBag + 2 * i + 1] = (uint8_t)(out[i] >> 8); }
    if (s_sort_log) {
        extern int snes_frame_counter;
        fprintf(stderr, "[gamedata] f=%d bag sorted (%s), %d slots:", snes_frame_counter, why, n);
        for (int i = 0; i < n && word_count(out[i]); i++) fprintf(stderr, " %04X", out[i]);
        fprintf(stderr, "\n");
    }
    return 1;
}

static void sort_now(void *ud) { (void)ud; if (sort_safe()) s_sort_pending = 1; }
static int sort_dimmed(void *ud) { (void)ud; return !sort_safe(); }

/* Immediately before each real frame (src/main.c): the guest is at a frame boundary. */
void BofGameDataBeforeFrame(void)
{
    extern int snes_frame_counter;
    s_frames++;
    for (int i = 0; i < s_sort_at_count; i++)
        if (s_sort_at[i] == s_frames) {
            if (s_sort_log) fprintf(stderr, "[gamedata] f=%d SORT ITEMS NOW (%s)\n", snes_frame_counter, sort_safe() ? "allowed" : "refused");
            sort_now(NULL);
        }
    if (s_sort_pending) {
        s_sort_pending = 0;
        if (sort_safe()) sort_bag("sort items now");
    } else if (s_opt[kAutoSort].value == 1 && icon_bar_open()) {
        sort_bag("auto-sort");
    }
}

/* ---- Damage overflow ------------------------------------------------------------------------------------ */

uint32 BofDamageDivide(CpuState *cpu, uint32 pc24)
{
    (void)pc24;
    if (s_opt[kDamageFix].value != 1) return 0;
    const uint8 *atk = cpu->ram + (uint16)(cpu->D + 0x5D);   /* attacker's block is the direct page */
    const uint32 product = (uint32)(atk[0] | atk[1] << 8) * BofDeBalanceAtkMul();   /* x 65 with the Definitive balance */
    if (product > 0xFFFFu) { cpu->ram[4] = 0xFF; cpu->ram[5] = 0xFF; }
    return 0;
}

/* ---- Test-only chapter start ---------------------------------------------------------------------------- */

static int s_chapter = -1;

uint32 BofDebugStart(CpuState *cpu, uint32 pc24)
{
    (void)pc24;
    extern int snes_frame_counter;
    fprintf(stderr, "[gamedata] new-game set-up at frame %d, $0104=%02X $011F=%02X\n", snes_frame_counter,
            cpu->ram[0x104], cpu->ram[0x11F]);
    if (s_chapter < 0 || s_chapter > 7) return 0;
    fprintf(stderr, "[gamedata] new game: chapter start %d\n", s_chapter);
    cpu->ram[0x0121] = 0x90;
    cpu->ram[0x0122] = (uint8)(16 * s_chapter);   /* three LSRs, then a word table */
    return 0;
}

/* ---- Options -------------------------------------------------------------------------------------------- */

static int name_index(const Option *o, const char *word)
{
    for (int i = 0; i < o->count; i++)
        if (!strcmp(word, o->names[i])) return i;
    return -1;
}

static void load(Option *o)
{
    char path[1024], word[32] = "";
    if (snesrecomp_exe_dir_path(o->file, path, sizeof path)) {
        FILE *f = fopen(path, "r");
        if (f) {
            if (fscanf(f, "%31s", word) == 1 && name_index(o, word) >= 0) o->value = name_index(o, word);
            fclose(f);
        }
    }
    const char *e = getenv(o->env);   /* test override; never saved */
    if (e && name_index(o, e) >= 0) o->value = name_index(o, e);
}

static int opt_get(void *ud) { return ((Option *)ud)->value; }
static void opt_set(void *ud, int value)
{
    Option *o = (Option *)ud;
    if (value < 0 || value >= o->count) return;
    o->value = value;
    char path[1024];
    if (!snesrecomp_exe_dir_path(o->file, path, sizeof path)) return;
    FILE *f = fopen(path, "wb");
    if (!f) { fprintf(stderr, "[gamedata] cannot write %s\n", path); return; }
    fprintf(f, "%s\n", o->names[value]);
    fclose(f);
}

static void arm(uint32 pc)
{
    if (!snes_mod_hook_arm(pc, true)) fprintf(stderr, "[gamedata] no mod_hook at $%06X in this build\n", (unsigned)pc);
}

void BofGameDataOnMachineReady(void)
{
    for (int i = 0; i < kOptions; i++) load(&s_opt[i]);
    s_row_ok = -1;
    arm(kBagHook);
    arm(kDamageHook);
    for (size_t i = 0; i < sizeof kExpSites / sizeof kExpSites[0]; i++) arm(kExpSites[i]);
    s_sort_pending = 0;
    s_sort_log = getenv("BOF_BAG_SORT_LOG") && atoi(getenv("BOF_BAG_SORT_LOG"));
    s_sort_at_count = s_frames = 0;
    for (const char *p = getenv("BOF_BAG_SORT_AT"); p && *p && s_sort_at_count < 8;) {
        s_sort_at[s_sort_at_count++] = atoi(p);
        p = strchr(p, ',');
        if (p) p++;
    }
    const char *c = getenv("BOF_DEBUG_START");
    if (c && *c >= '0' && *c <= '9' && !c[1]) { s_chapter = *c - '0'; arm(kStartHook); }
    for (int i = 0; i < kOptions; i++) {
        SnesSettingItem it;
        memset(&it, 0, sizeof it);
        it.kind = kSnesSetting_Choice;
        it.label = s_opt[i].label;
        it.choices = s_opt[i].choices;
        it.count = s_opt[i].count;
        it.get = opt_get;
        it.set = opt_set;
        it.ud = &s_opt[i];
        it.help = s_opt[i].help;
        snes_settings_menu_add(&it);
        if (i == kAutoSort) {
            memset(&it, 0, sizeof it);
            it.kind = kSnesSetting_Action;
            it.label = "SORT ITEMS NOW";
            it.action = sort_now;
            it.dimmed = sort_dimmed;
            it.indent = 1;
            it.help = "Sorts the bag once: items, then weapons, then armour, each in the game's order, with stacks "
                      "merged (9 at most). Works while walking the field or with the menu bar open; closes nothing.";
            snes_settings_menu_add(&it);
        }
    }
}
