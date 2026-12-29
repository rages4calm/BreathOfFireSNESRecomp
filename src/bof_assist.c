/* Game options for random battles and rewards (quality of life). All default to the original game.
 *
 * Encounters ($8A:DE1C): the field and world map call this check once per step (87:8437); carry set starts a
 * random battle. Off returns at once through its own CLC; RTL ($8A:DE6C). Scripted battles (bosses, story
 * fights) call $94:EC40 directly from event code and never reach this check, so they are unaffected.
 *
 * Encounter rate: after 9 steps the check rolls rate/64 per step ($80:CA13; row N of the bit table at $84:E000
 * has exactly N bits set). The rate (0..63) is in A at the two JSL sites, $8A:DE99 (the usual path) and
 * $8A:DEF8 (the $0C90 = 3 path). Above 1x it is scaled there and clamped to 63. $80:CA13 itself is shared with
 * other code and is left alone.
 *   Below 1x scaling the roll is not enough: the rate climbs with every 8 steps (table $81:FE7D), so a quarter of
 * it gave only about 1.4 times the steps between battles (issue 37). Instead the check sees every 2nd or 4th step
 * and the others end like Off, which stretches the whole wait, safe steps included, by exactly 2 or 4. The count
 * is kept in $7E:1096, which the game never touches ($1092 is cleared with $1091), so save states, rewind and
 * run-ahead carry it. While $1091 (no battles for some steps) runs, every step goes through and it lasts as ever.
 *
 * EXP and gold: $83:CFC9 scales the battle's pools and caps each at 9999, then stores gold (83:CFFA STX $0FB2)
 * and EXP (83:D057 STX $0FB0). The multiplier is applied to X at those two stores and capped at 9999 again,
 * before the gold is added, the victory text is written and the EXP is split, so the message shows the
 * amounts actually given and the game's own caps (9999 a battle, 999,999 gold, 9,999,999 EXP) still hold.
 *
 * Item drops: only the last enemy defeated rolls ($84:C1BC). It drops when a random byte (halved first by the
 * accessory that sets $0FBC bit 7) is not above the enemy's chance byte ($81:F38F), so chance + 1 of 256. The chance
 * is scaled in A at the compare, $84:C1E1. Which of its two items drops (14/16 or 2/16) is a second roll, untouched.
 *
 * EXP on MAX gives the cap itself for every battle that gives any EXP.
 *
 * Boss EXP: a multiplier of its own for boss fights, SAME AS EXP until it is set (issue 44). Which fight it is comes
 * from $0F00, the script the battle was started with (0 = random), so states saved in a battle and rewind agree.
 * Soldiers and other story fights that are not bosses count as ordinary battles.
 *
 * God mode, before each real frame (as the bag sort, so rewind, run-ahead and save states agree):
 *   $0F14 is the damage waiting to come off a target's HP, $0F1E that target's block and $0F17 what kind it is ($83:C4C4,
 *   the routine that drains it). It is set at least a frame before the drain starts. For a member it is cleared there, so
 *   the number still shows ($0F3A) and the HP stays. HP (+$4E) and AP (+$52) of everyone who is up are then filled in to
 *   +$4C and +$50, in the field too: poison, the cost of spells, and attacks that write HP themselves ($83:DD04).
 *   The two Wizards the story sends to beat Nina (enemies 2 and 3, 65535 HP) have to win, so there nothing is changed.
 *
 * Max stats: ATK and DEF at the caps in force, INT, ACT and FATE 255, and MAG as $80:DE02 works it out from them, never
 * lowering one (dragons and ATK-Up go higher). Only the worked-out numbers are written: the members' own stats at
 * +$57..$5C are left alone, so off works them out again (BofDeBalanceRequestRecalc), and so does loading a save.
 *
 * Each choice is kept in its own file beside the executable and applies at once. mod_hooks in
 * recomp/bank0a.cfg and recomp/bank03.cfg. */
#include "bof_assist.h"
#include "bof_debalance.h"
#include "bof_defx.h"
#include "bof_stats.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common_rtl.h"
#include "host_paths.h"
#include "snes_settings_menu.h"

enum { kEncHook = 0x8ADE1Cu, kRollHook1 = 0x8ADE99u, kRollHook2 = 0x8ADEF8u, kGoldHook = 0x83CFFAu, kExpHook = 0x83D057u,
       kDropHook = 0x84C1E1u };

typedef struct Option {
    const char *file, *env, *label, *help;
    const char *const *names;    /* saved words */
    const char *const *choices;  /* menu text */
    int count, value;
} Option;

static const char *const kOnOff[] = { "on", "off" };
static const char *const kOnOffText[] = { "ON", "OFF" };
/* Encounter rate in quarters: 1/4 .. 16x. */
static const char *const kRateNames[] = { "0.25", "0.5", "1", "2", "4", "8", "16" };
static const char *const kRateText[] = { "1/4X", "1/2X", "1X", "2X", "4X", "8X", "16X" };
static const int kRateQuarters[] = { 1, 2, 4, 8, 16, 32, 64 };
static const char *const kMulNames[] = { "1", "2", "3", "4", "8", "16" };
static const char *const kMulText[] = { "1X", "2X", "3X", "4X", "8X", "16X" };
static const char *const kExpNames[] = { "1", "2", "3", "4", "8", "16", "max" };
static const char *const kExpText[] = { "1X", "2X", "3X", "4X", "8X", "16X", "MAX" };
static const unsigned kMul[] = { 1, 2, 3, 4, 8, 16, 0 };   /* 0: the cap. The GBA version gives 2x EXP and 3x gold */
static const char *const kOffOn[] = { "off", "on" };
static const char *const kOffOnText[] = { "OFF", "ON" };

/* Boss EXP: choice 0 follows EXP, the others are the EXP choices one further on. */
static const char *const kBossNames[] = { "same", "1", "2", "3", "4", "8", "16", "max" };
static const char *const kBossText[] = { "SAME AS EXP", "1X", "2X", "3X", "4X", "8X", "16X", "MAX" };

enum { kEnc, kRate, kExp, kBossExp, kGold, kDrop, kGod, kMaxStats, kOptions };
static Option s_opt[kOptions] = {
    { "encounters.txt", "BOF_ENCOUNTERS", "ENCOUNTERS",
      "Off: no random battles, for when you just want to get somewhere. Boss and story battles still happen.",
      kOnOff, kOnOffText, 2, 0 },
    { "encounter_rate.txt", "BOF_ENCOUNTER_RATE", "ENCOUNTER RATE",
      "How often random battles come. 1X is the original, 1/4X a quarter as many. The first steps after a battle stay safe.",
      kRateNames, kRateText, 7, 2 },
    { "exp.txt", "BOF_EXP", "EXP",
      "Multiplies the EXP from every battle. MAX: always the most a battle can give, 9999 (19999 with Definitive balance).",
      kExpNames, kExpText, 7, 0 },
    { "boss_exp.txt", "BOF_BOSS_EXP", "BOSS EXP",
      "The EXP multiplier for boss fights only. With fewer random battles and more EXP, 1X here keeps bosses from giving too much.",
      kBossNames, kBossText, 8, 0 },
    { "gold.txt", "BOF_GOLD", "GOLD",
      "Multiplies the gold from every battle. The game still caps a battle at 9999.",
      kMulNames, kMulText, 6, 0 },
    { "drop_rate.txt", "BOF_DROP_RATE", "DROP RATE",
      "How often enemies leave an item. Still only the last enemy defeated in a battle can. Rare items stay the rarer of the two.",
      kMulNames, kMulText, 6, 0 },
    { "god_mode.txt", "BOF_GOD_MODE", "GOD MODE",
      "A cheat: nothing hurts the party, and HP and AP are always full. Sleep and the like still work. Does nothing in the fight the story needs you to lose.",
      kOffOn, kOffOnText, 2, 0 },
    { "max_stats.txt", "BOF_MAX_STATS", "MAX STATS",
      "A cheat: everyone has the highest ATK, DEF, ACT, INT and FATE. HP and AP stay as they are. Off gives your own stats back.",
      kOffOn, kOffOnText, 2, 0 },
};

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
    if (o == &s_opt[kMaxStats] && !value) BofDeBalanceRequestRecalc();
    char path[1024];
    if (!snesrecomp_exe_dir_path(o->file, path, sizeof path)) return;
    FILE *f = fopen(path, "wb");
    if (!f) { fprintf(stderr, "[assist] cannot write %s\n", path); return; }
    fprintf(f, "%s\n", o->names[value]);
    fclose(f);
}

uint32 BofEncounterCheck(CpuState *cpu, uint32 pc24)
{
    (void)cpu;
    const uint32 none = (pc24 & 0xFF0000u) | 0xDE6Cu;   /* CLC; RTL: no battle this step */
    if (s_opt[kEnc].value == 1) return none;
    const int q = kRateQuarters[s_opt[kRate].value];
    if (q >= 4 || g_ram[0x1091]) return 0;
    if (g_ram[0x1096] + 1 < 4 / q) { g_ram[0x1096]++; return none; }
    g_ram[0x1096] = 0;
    return 0;
}

uint32 BofEncounterRoll(CpuState *cpu, uint32 pc24)
{
    (void)pc24;
    const int q = kRateQuarters[s_opt[kRate].value];
    if (q <= 4) return 0;   /* slower rates: BofEncounterCheck */
    int rate = (cpu->A & 0xFF) * q / 4;
    if (rate > 63) rate = 63;
    cpu->A = (uint16)((cpu->A & 0xFF00) | rate);
    return 0;
}

static uint16 scaled(uint16 x, int mul_index, unsigned cap)
{
    const unsigned v = x * kMul[mul_index];
    if (!kMul[mul_index]) return (uint16)(x ? cap : 0);
    return (uint16)(v > cap ? cap : v);
}

/* A battle's EXP cap: 9,999, or Definitive balance's 19,999 ($83:D054; the message shows five digits then,
 * BofDefxRewardDigits). Gold keeps 9,999 either way, as in the hack. */
static unsigned exp_cap(void)
{
    uint16 v;
    return BofDeBalanceOp(0x83D054u, &v) ? v : 9999u;
}

int BofAssistRewardsMultiplied(void)
{
    return s_opt[kExp].value != 0 || s_opt[kBossExp].value > 1 || s_opt[kGold].value != 0 || s_opt[kDrop].value != 0 || s_opt[kGod].value != 0 || s_opt[kMaxStats].value != 0;
}

/* ---- cheats ------------------------------------------------------------------------------------------------ */

enum { kMembers = 0x1000, kMember = 0xA0, kMembersEnd = 0x1500, kEnemies = 0x1580, kEnemy = 0x80, kEnemiesEnd = 0x1980 };

static unsigned rd16(unsigned a) { return g_ram[a] | g_ram[a + 1] << 8; }
static void wr16(unsigned a, unsigned v) { g_ram[a] = (uint8)v; g_ram[a + 1] = (uint8)(v >> 8); }
static void raise16(unsigned a, unsigned v) { if (rd16(a) < v) wr16(a, v); }

static int must_lose(void)
{
    for (unsigned e = kEnemies; e < kEnemiesEnd; e += kEnemy)
        if (g_ram[e] && (g_ram[e + 0x0E] == 2 || g_ram[e + 0x0E] == 3) && rd16(e + 0x4C) == 0xFFFF) return 1;
    return 0;
}

void BofAssistBeforeFrame(void)
{
    if ((!s_opt[kGod].value && !s_opt[kMaxStats].value) || !BofStatsInGame()) return;
    const int battle = (g_ram[0x0088] & 0x80) != 0;
    const int god = s_opt[kGod].value && !(battle && must_lose());
    if (god && battle && !g_ram[0x0F17]) {
        const unsigned target = rd16(0x0F1E);
        if (target >= kMembers && target < kMembersEnd) wr16(0x0F14, 0);
    }
    for (unsigned b = kMembers; b < kMembersEnd; b += kMember) {
        const unsigned hp = rd16(b + 0x4C), ap = rd16(b + 0x50);
        if (g_ram[b + 0x0E] > 7 || !g_ram[b + 0x4A] || !hp || hp > 999 || ap > 999) continue;   /* not a member's block */
        if (god && !(g_ram[b + 0x49] & 0x80)) { wr16(b + 0x4E, hp); wr16(b + 0x52, ap); }
        if (s_opt[kMaxStats].value) {
            raise16(b + 0x5D, BofDefxUncapOn() ? 999 : 511);
            raise16(b + 0x5F, BofDefxDefCap());
            g_ram[b + 0x61] = g_ram[b + 0x62] = g_ram[b + 0x63] = 255;
            g_ram[b + 0x5B] = (255 >> 1) + (255 >> 2) + (255 >> 2);
        }
    }
}

unsigned BofAssistDropChance(unsigned chance256)
{
    const unsigned v = chance256 * kMul[s_opt[kDrop].value];
    return v > 256 ? 256 : v;
}

uint32 BofGoldReward(CpuState *cpu, uint32 pc24) { (void)pc24; cpu->X = scaled(cpu->X, s_opt[kGold].value, 9999); return 0; }

/* Battle scripts that are boss fights: the speedrun timer's list (bof_timer.c) plus the second fights with General,
 * Wisp and Cloud, Mothro's first phase, Talon and Bain. */
static int boss_script(unsigned s)
{
    static const uint8_t k[] = {
        0x01, 0x02, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19,
        0x1A, 0x1B, 0x1C, 0x1D, 0x1E, 0x1F, 0x28, 0x29, 0x2A, 0x2B, 0x2C, 0x2D, 0x2E, 0x2F, 0x30, 0x31, 0x32, 0x33,
        0x3C, 0x3D, 0x3E, 0x3F, 0x40, 0x41, 0x42, 0x43, 0x44, 0x45,
    };
    for (size_t i = 0; i < sizeof k; i++) if (k[i] == s) return 1;
    return 0;
}

uint32 BofExpReward(CpuState *cpu, uint32 pc24)
{
    (void)pc24;
    const int boss = s_opt[kBossExp].value;
    const int mul = boss && boss_script(g_ram[0x0F00]) ? boss - 1 : s_opt[kExp].value;
    if (getenv("BOF_EXP_LOG")) fprintf(stderr, "[assist] exp %u script %02X mul %d\n", cpu->X, g_ram[0x0F00], mul);
    cpu->X = scaled(cpu->X, mul, exp_cap());
    return 0;
}

uint32 BofDropRoll(CpuState *cpu, uint32 pc24)
{
    (void)pc24;
    cpu->A = (uint16)((cpu->A & 0xFF00) | (BofAssistDropChance((cpu->A & 0xFFu) + 1u) - 1u));
    return 0;
}

void BofAssistOnMachineReady(void)
{
    for (int i = 0; i < kOptions; i++) load(&s_opt[i]);
    const uint32 hooks[] = { kEncHook, kRollHook1, kRollHook2, kGoldHook, kExpHook, kDropHook };
    for (size_t i = 0; i < sizeof hooks / sizeof hooks[0]; i++)
        if (!snes_mod_hook_arm(hooks[i], true))
            fprintf(stderr, "[assist] no mod_hook at $%06X in this build\n", (unsigned)hooks[i]);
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
    }
}
