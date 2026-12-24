#ifndef BOF_TEXTPACK_H
#define BOF_TEXTPACK_H

/* Text packs (trial, src/bof_textpack.c): dialogue from the player's own UTF-8 file, drawn with the player's own font. */
#include <stdint.h>
#include "common_rtl.h"

void BofTextPackOnMachineReady(void);      /* after BofLangOnMachineReady: packs are for the original English script */
void BofTextPackAfterGlyph(CpuState *cpu); /* $80:BA99, right after the game wrote a letter (src/bof_text.c) */
int BofTextPackDraw(uint32_t *px, int stride, int w, int h);   /* HUD layer (src/bof_hud.c) */

#endif
