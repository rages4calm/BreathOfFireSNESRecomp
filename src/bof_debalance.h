#ifndef BOF_DEBALANCE_H
#define BOF_DEBALANCE_H

#include <stdint.h>

#include "mod_hook.h"

/* Definitive balance (src/bof_debalance.c); the switch itself is BofDeBalanceOn() in src/bof_definitive.c. */
void BofDeBalanceOnMachineReady(void);
void BofDeBalanceApply(void);          /* after the switch changes: operands now, data at the next frame boundary */
void BofDeBalanceBeforeFrame(void);    /* src/main.c: the members' stat recalc the switch asked for */
void BofDeBalanceRequestRecalc(void);  /* recalculate the members' stats at the next frame out of battle */
int BofDeBalanceOp(uint32 pc24, uint16 *value);   /* the Definitive value of an operand the switch owns, while on */
unsigned BofDeBalanceAtkMul(void);     /* the physical ATK multiplier in force: 65 on, 100 off */
int BofDeBalanceShopId(unsigned at, uint8_t *id);     /* at = shop byte - $A7:F964 */
int BofDeBalanceChestWord(unsigned x, uint16_t *word);
uint32 BofDeElemSlayer(CpuState *cpu, uint32 pc24);
uint32 BofDeElemParty(CpuState *cpu, uint32 pc24);
uint32 BofDeUndead(CpuState *cpu, uint32 pc24);
uint32 BofDeHolyLite(CpuState *cpu, uint32 pc24);
uint32 BofDeWisdom(CpuState *cpu, uint32 pc24);
uint32 BofDeMagicCut(CpuState *cpu, uint32 pc24);
uint32 BofDeKeepFlag(CpuState *cpu, uint32 pc24);
uint32 BofDeMight(CpuState *cpu, uint32 pc24);
uint32 BofDeLearnMsg(CpuState *cpu, uint32 pc24);
uint32 BofDeMoguMagic(CpuState *cpu, uint32 pc24);
uint32 BofDeAries(CpuState *cpu, uint32 pc24);
uint32 BofDeTwoHit(CpuState *cpu, uint32 pc24);
uint32 BofDeTwoHitReset(CpuState *cpu, uint32 pc24);
uint32 BofDeSpiritY(CpuState *cpu, uint32 pc24);
uint32 BofDeSpiritBattle(CpuState *cpu, uint32 pc24);
uint32 BofDeSpiritCast(CpuState *cpu, uint32 pc24);
uint32 BofDeIvory1(CpuState *cpu, uint32 pc24);
uint32 BofDeIvory2(CpuState *cpu, uint32 pc24);
uint32 BofDeDeath(CpuState *cpu, uint32 pc24);
uint32 BofDeWalkHeal(CpuState *cpu, uint32 pc24);
uint32 BofDeFieldMagic(CpuState *cpu, uint32 pc24);
uint32 BofDeFieldMagicDeis(CpuState *cpu, uint32 pc24);
uint32 BofDeFieldCast(CpuState *cpu, uint32 pc24);
uint32 BofDeRyuMagic(CpuState *cpu, uint32 pc24);
uint32 BofDeGobiFish(CpuState *cpu, uint32 pc24);
uint32 BofDeLightBangle(CpuState *cpu, uint32 pc24);
uint32 BofDeApSpend(CpuState *cpu, uint32 pc24);
uint32 BofDeFlea(CpuState *cpu, uint32 pc24);

#endif
