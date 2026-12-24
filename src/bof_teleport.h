#ifndef BOF_TELEPORT_H
#define BOF_TELEPORT_H

#include "mod_hook.h"

/* Test-only door teleport (src/bof_teleport.c); does nothing unless BOF_TP is set. */
void BofTeleportOnMachineReady(void);
void BofTestNextBattle(int formation, int bg);   /* tests: the next battle only; -1 leaves it to the game */

/* mod_hook callbacks declared in recomp/bank07.cfg. */
uint32 BofTpMap(CpuState *cpu, uint32 pc24);
uint32 BofTpX(CpuState *cpu, uint32 pc24);
uint32 BofTpY(CpuState *cpu, uint32 pc24);
uint32 BofTpFacing(CpuState *cpu, uint32 pc24);

/* Test-only battle and message probes (recomp/bank14.cfg, bank00.cfg). */
uint32 BofTestFormation(CpuState *cpu, uint32 pc24);
uint32 BofTestBattleBg(CpuState *cpu, uint32 pc24);
uint32 BofTestMsgProbe(CpuState *cpu, uint32 pc24);

#endif
