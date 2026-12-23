#ifndef BOF_DEFINITIVE_H
#define BOF_DEFINITIVE_H

#include <stdint.h>

#include "mod_hook.h"

/* Definitive Edition gameplay switches (src/bof_definitive.c): field changes, Karn's fusion order, continuing after
 * the ending. All default to the original game. */
void BofDefinitiveOnMachineReady(void);
int BofDeFieldOn(void);    /* Definitive field changes: Prima is warp slot 15 */
int BofDeFusionOn(void);   /* Karn fusion order: Definitive */
void BofDefinitiveFillExtras(uint8_t *image, size_t size);   /* src/bof_romedit.c: levels, field data, art */
int BofDeLevelsOn(void);   /* Definitive levels: the hack's EXP table, growth and join levels */
int BofDeBalanceOn(void);  /* Definitive balance (src/bof_debalance.c) */
int BofDeKaiserSet(const uint8_t *ram);                  /* Kaiser unlocked: $7E:53C0 == 'K' (set by the ending) */
int BofDeKaiser(const uint8_t *ram, uint16_t blk);       /* blk is Ryu's block, Kaiser unlocked, the switch on */
void BofDeKaiserStats(uint8_t *blk);                     /* Kaiser's ATK/DEF x2 (cap 999), INT/ACT 255 */
/* After Ryu's usual field palette was copied to $0500/$0700 + at (src/bof_defx.c's party rotate): Kaiser's colours
 * over it while the switch is on, and noted so a flip of the switch recolours him at once. */
void BofDeKaiserFieldLoaded(uint8_t *ram, uint16_t blk, unsigned at);
void BofDefinitiveBeforeFrame(void);   /* src/main.c: Ryu's colours right after CONTINUE AFTER THE ENDING flips */
uint32 BofDeWarpVisit(CpuState *cpu, uint32 pc24);
uint32 BofDeWarpVisitPrima(CpuState *cpu, uint32 pc24);
uint32 BofDeWarpName(CpuState *cpu, uint32 pc24);
uint32 BofDeWarpMap(CpuState *cpu, uint32 pc24);
uint32 BofDeWarpXY(CpuState *cpu, uint32 pc24);
uint32 BofDeWarpCast(CpuState *cpu, uint32 pc24);
uint32 BofDeWoods(CpuState *cpu, uint32 pc24);
uint32 BofDeRipple(CpuState *cpu, uint32 pc24);
uint32 BofDeFlagSet(CpuState *cpu, uint32 pc24);
uint32 BofDeFusionNeeds(CpuState *cpu, uint32 pc24);
uint32 BofDeEndingWarp(CpuState *cpu, uint32 pc24);
uint32 BofDeKaiserRecalc(CpuState *cpu, uint32 pc24);
uint32 BofDeKaiserFieldPal(CpuState *cpu, uint32 pc24);
uint32 BofDeKaiserBattlePal(CpuState *cpu, uint32 pc24);
uint32 BofDeKaiserSleep(CpuState *cpu, uint32 pc24);
uint32 BofDeKaiserSilence(CpuState *cpu, uint32 pc24);
uint32 BofDeObjectProbe(CpuState *cpu, uint32 pc24);
uint32 BofDeBFlagProbe(CpuState *cpu, uint32 pc24);

#endif
