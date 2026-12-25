#ifndef BOF_GAMEDATA_H
#define BOF_GAMEDATA_H

#include <stdint.h>

#include "mod_hook.h"

/* Full bag, Nina's EXP curve, the damage overflow fix and the test-only chapter start (src/bof_gamedata.c). */
void BofGameDataOnMachineReady(void);
uint32 BofFullBag(CpuState *cpu, uint32 pc24);
uint32 BofNinaExp(CpuState *cpu, uint32 pc24);
uint32 BofDamageDivide(CpuState *cpu, uint32 pc24);
uint32 BofDebugStart(CpuState *cpu, uint32 pc24);
/* Immediately before each real frame (src/main.c before_run_frame): SORT ITEMS NOW and AUTO-SORT. */
void BofGameDataBeforeFrame(void);
/* Total EXP character ch (0..7) needs for level+1 ($8B:C000, or Nina's smooth row when on); 0 at Lv 99. */
uint32_t BofGameDataExpForNext(int ch, int level);
/* How many bag slots the game uses now: 64 with event flag 0 (Ox joined) or Full bag on, else 48. */
int BofGameDataBagSlots(void);

#endif
