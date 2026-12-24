/* Test-only door teleport: BOF_TP=MAP,X,Y[,FACING] (hex map, decimal x/y in
 * map pixels, facing 0-3) sends the next door the hero walks through to that
 * map and spot instead of its own destination, once. Headless tests use it
 * to reach dungeons and their battles from any save state; nothing else does,
 * and without BOF_TP the hooks are never armed.
 *
 * The door code ($87:ABE2) finds the door record in bank $A7 (11 bytes: step
 * x, step y, destination x, y, map, facing) and stores each field from it:
 * map at $87:AC2F, x at $AC44 (| 8), y at $AC54 (| $C), facing at $AC62.
 * Each hook swaps the value in A just before its store. */
#include "bof_progress.h"
#include "bof_teleport.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int s_on, s_map, s_x, s_y, s_facing;
static const char *s_list;          /* BOF_TP_LIST: more MAP,X,Y entries, ';'-separated, one per door */
static void ArmTests(void);

static void Disarm(void)
{
    snes_mod_hook_arm(0x87AC2Fu, false);
    snes_mod_hook_arm(0x87AC44u, false);
    snes_mod_hook_arm(0x87AC54u, false);
    snes_mod_hook_arm(0x87AC62u, false);
}

void BofTeleportOnMachineReady(void)
{
    ArmTests();
    const char *e = getenv("BOF_TP");
    /* BOF_TP_LIST=MAP,X,Y;MAP,X,Y;... (tests): each door the hero walks through goes to the next entry, so one run
     * can visit many maps (with a script that reloads a state between doors). */
    const char *list = getenv("BOF_TP_LIST");
    if (list && *list) { e = list; s_list = list; }
    if (!e || !*e) return;
    s_facing = 0;
    if (s_list ? sscanf(e, "%x,%d,%d", &s_map, &s_x, &s_y) < 3 : sscanf(e, "%x,%d,%d,%d", &s_map, &s_x, &s_y, &s_facing) < 3) {
        fprintf(stderr, "[bof_tp] BOF_TP wants MAP,X,Y[,FACING]\n");
        return;
    }
    s_on = 1;
    snes_mod_hook_arm(0x87AC2Fu, true);
    snes_mod_hook_arm(0x87AC44u, true);
    snes_mod_hook_arm(0x87AC54u, true);
    snes_mod_hook_arm(0x87AC62u, true);
    fprintf(stderr, "[bof_tp] next door goes to map %X at %d,%d\n", s_map, s_x, s_y);
}

/* More test-only switches, never armed without their variable:
 *   BOF_FORMATION=hex  the next battle (random or scripted) fights this enemy formation: the ID is in A at
 *                      $94:F2FC for both kinds (scripted: $8B:B3FF + script, random: $8B:B300 + group*4 + roll).
 *   BOF_BATTLE_BG=hex  and uses this battle background ($94:ED23 STA $0C88; 103 of them).
 *   BOF_MSG_PROBE=1    prints when the third message path ($80:BBDE, field message type 6) runs. */
static int s_formation = -1, s_bg = -1, s_once;

static void ArmTests(void)
{
    const char *f = getenv("BOF_FORMATION"), *b = getenv("BOF_BATTLE_BG"), *m = getenv("BOF_MSG_PROBE");
    if (f && *f) { s_formation = (int)strtol(f, NULL, 16) & 0xFF; snes_mod_hook_arm(0x94F2FCu, true); }
    if (b && *b) { s_bg = (int)strtol(b, NULL, 16) & 0xFF; snes_mod_hook_arm(0x94ED23u, true); }
    if (m && *m) snes_mod_hook_arm(0x80BBDEu, true);
}

/* The robot player (src/bof_testtools.c): the next battle only. */
void BofTestNextBattle(int formation, int bg)
{
    s_formation = formation;
    s_bg = bg;
    s_once = 1;
    if (formation >= 0) snes_mod_hook_arm(0x94F2FCu, true);
    if (bg >= 0) snes_mod_hook_arm(0x94ED23u, true);
}

/* Also armed by the progress recorder (src/bof_progress.c), which only reads the formation: one hook per PC. */
uint32 BofTestFormation(CpuState *cpu, uint32 pc24)
{
    (void)pc24;
    if (s_formation >= 0) {
        fprintf(stderr, "[bof_test] formation %02X -> %02X\n", cpu->A & 0xFF, s_formation);
        cpu->A = (uint16)((cpu->A & 0xFF00) | s_formation);
        if (s_once) s_formation = -1;
    }
    BofProgressFormation(cpu->A & 0xFF);
    return 0;
}

uint32 BofTestBattleBg(CpuState *cpu, uint32 pc24)
{
    (void)pc24;
    if (s_bg >= 0) cpu->A = (uint16)((cpu->A & 0xFF00) | s_bg);
    if (s_once) s_bg = -1;
    return 0;
}

uint32 BofTestMsgProbe(CpuState *cpu, uint32 pc24)
{
    (void)pc24;
    fprintf(stderr, "[bof_test] message path $80:BBDE, X=%04X\n", cpu->X);
    return 0;
}

uint32 BofTpMap(CpuState *cpu, uint32 pc24)    { (void)pc24; if (s_on) cpu->A = (uint16)(s_map & 0x7FFF); return 0; }
uint32 BofTpX(CpuState *cpu, uint32 pc24)      { (void)pc24; if (s_on) cpu->A = (uint16)((s_x & 0x7FF0) | 8); return 0; }
uint32 BofTpY(CpuState *cpu, uint32 pc24)      { (void)pc24; if (s_on) cpu->A = (uint16)((s_y & 0xFFF0) | 0xC); return 0; }
uint32 BofTpFacing(CpuState *cpu, uint32 pc24)
{
    (void)pc24;
    if (!s_on) return 0;
    if (!s_list) cpu->A = (uint16)((cpu->A & 0xFF00) | (s_facing & 3));
    fprintf(stderr, "[bof_tp] teleported to %03X (song before $%02X)\n", (unsigned)s_map, cpu->ram[0xFFFD]);
    const char *next = s_list ? strchr(s_list, ';') : NULL;
    if (next && sscanf(next + 1, "%x,%d,%d", &s_map, &s_x, &s_y) == 3) { s_list = next + 1; return 0; }
    s_on = 0;
    Disarm();
    return 0;
}
