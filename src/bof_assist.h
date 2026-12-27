#ifndef BOF_ASSIST_H
#define BOF_ASSIST_H

#include "mod_hook.h"

/* Encounters on/off, encounter rate, EXP, gold and drop rate multipliers (src/bof_assist.c). */
void BofAssistOnMachineReady(void);
/* Nonzero while an EXP, gold or drop rate multiplier is on (lifetime stats mark those battles). */
int BofAssistRewardsMultiplied(void);
/* An enemy's drop chance (of 256) with the drop rate setting applied. */
unsigned BofAssistDropChance(unsigned chance256);
uint32 BofEncounterCheck(CpuState *cpu, uint32 pc24);
uint32 BofEncounterRoll(CpuState *cpu, uint32 pc24);
uint32 BofGoldReward(CpuState *cpu, uint32 pc24);
uint32 BofExpReward(CpuState *cpu, uint32 pc24);
uint32 BofDropRoll(CpuState *cpu, uint32 pc24);

#endif
