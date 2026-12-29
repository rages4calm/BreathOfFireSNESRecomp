#ifndef BOF_GBAUI_H
#define BOF_GBAUI_H

/* GBA battle UI (src/bof_gbaui.c): the GBA release's party panels in battle, read from the player's own GBA ROM. */
#include <stdint.h>

#include "mod_hook.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Reads battle_ui.txt and gba_rom.txt, verifies the GBA ROM and adds the settings rows. */
void BofGbaUiOnMachineReady(void);
/* Nonzero while Battle UI is GBA and the GBA ROM is verified. */
int BofGbaUiActive(void);
/* The tile number of BG2 (the battle's windows) at a point of the 256x224 picture; 0 where there is none. */
int BofGbaUiMapTile(int x, int y);
/* The HUD draw element (snes_hud.h draw form): the panels over the battle strip. */
int BofGbaUiDraw(uint32_t *px, int stride, int w, int h);
/* The mouse's cells over the GBA command windows: the game's cursor index under (x, y) of the 256x224 picture, -1 for
 * none, or -2 when the GBA look is off. kind 0: the party bar ($0F04), 1: the actions after Fight ($0F05). */
int BofGbaUiCommandAt(int kind, int x, int y);
/* Up, Down, L and R in the GBA command windows, as a press the game knows (called once a frame, src/main.c) ... */
uint32_t BofGbaUiTitleInputs(uint32_t human);
/* ... and where that press leads ($83:BF96, the bar's cursor step). */
uint32 BofGbaUiBarMove(CpuState *cpu, uint32 pc24);
/* Nonzero while Icons is GBA and the GBA ROM is verified (icons.txt; independent of Battle UI). */
int BofGbaIconsActive(void);
/* The GBA's 8x8 icon (ARGB, 0 = clear) of an item, weapon, armour, spell or dragon (tab 0-4, bof_bagnames.h), or NULL.
 * first: the name's first character, a type icon with the Definitive names, which move some gear to another type. */
const uint32_t *BofGbaIcon(int tab, int id, int first);
/* Nonzero while Portraits is GBA and the GBA ROM is verified (portraits.txt; independent of Battle UI). */
int BofGbaPortraitsActive(void);
/* The HUD draw element: the GBA's 32x32 faces over the SNES menus' own faces, 1:1 in their place. */
int BofGbaPortraitsDraw(uint32_t *px, int stride, int w, int h);

#ifdef __cplusplus
}
#endif

#endif
