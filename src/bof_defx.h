#ifndef BOF_DEFX_H
#define BOF_DEFX_H

#include <stdint.h>

#include "mod_hook.h"

/* Gameplay switches (src/bof_defx.c): shared EXP, uncapped damage and ATK/DEF, party rotate. All default to the
 * original game. */
void BofDefxOnMachineReady(void);
/* Nonzero while the Definitive item/enemy names are in the ROM image. */
int BofDefxNamesOn(void);
/* After a save-state load: Definitive names still printed in the loaded maps are reprinted as the originals when
 * the names are off now. */
void BofDefxNamesAfterStateLoad(void);
int BofDefxUncapOn(void);
unsigned BofDefxDefCap(void);   /* 511, 655 (Definitive balance) or 999 (uncap) */
void BofDefxApplyCaps(void);    /* after the uncap or the Definitive balance switch changes */
/* Reloads a front-row member's field palette as $84:EA92 does (Kaiser's for Ryu after the ending) and has the game
 * upload it. Field only, at a frame boundary. */
void BofDefxMemberPalette(uint8 *ram, uint16 blk);
uint32 BofDefxExpCount(CpuState *cpu, uint32 pc24);
uint32 BofDefxExpLoop(CpuState *cpu, uint32 pc24);
uint32 BofDefxExpReserve(CpuState *cpu, uint32 pc24);
uint32 BofDefxExpPool(CpuState *cpu, uint32 pc24);
uint32 BofDefxExpPoolEnd(CpuState *cpu, uint32 pc24);
uint32 BofDefxAtkRatio(CpuState *cpu, uint32 pc24);
uint32 BofDefxEquipCap(CpuState *cpu, uint32 pc24);
uint32 BofDefxDamageDigits(CpuState *cpu, uint32 pc24);
uint32 BofDefxRotate(CpuState *cpu, uint32 pc24);
uint32 BofDefxRewardDigits(CpuState *cpu, uint32 pc24);
/* Title actions 2 and 3 (party rotate forward / back), once per frame from the host's title_inputs. */
void BofDefxRotateInputs(uint32_t human);
void BofDefxQuitInputs(uint32_t human);   /* once a frame, player 1's buttons */
/* Title-action presses (bits $1000 << i) the host's poll leaves out: pad bindings while SourceP1 is the keyboard, keys
 * while it is the pad. Joined into the recorded input word by the title_inputs hook. */
uint32_t BofDefxActionsHostSkips(void);
/* One player: a second gamepad plays too (issue 16). */
uint32_t BofDefxOnePlayerPads(uint32_t human);
void BofDefxVirtualPadTest(void);   /* BOF_VPAD_AT tests */
/* After config.ini is read: the rotate buttons' defaults (R3/E, L3/Q) where config.ini names none. */
void BofDefxAfterConfig(void);
uint32 BofDefxHitProbe(CpuState *cpu, uint32 pc24);
uint32 BofDefxNameGlyph(CpuState *cpu, uint32 pc24);
uint32 BofDefxStoryName(CpuState *cpu, uint32 pc24);
uint32 BofDefxDamageProbe(CpuState *cpu, uint32 pc24);

#endif
