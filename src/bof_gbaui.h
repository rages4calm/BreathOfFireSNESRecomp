#ifndef BOF_GBAUI_H
#define BOF_GBAUI_H

/* GBA battle UI (src/bof_gbaui.c): the GBA release's party panels in battle, read from the player's own GBA ROM. */
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Reads battle_ui.txt and gba_rom.txt, verifies the GBA ROM and adds the settings rows. */
void BofGbaUiOnMachineReady(void);
/* Nonzero while Battle UI is GBA and the GBA ROM is verified. */
int BofGbaUiActive(void);
/* The HUD draw element (snes_hud.h draw form): the panels over the battle strip. */
int BofGbaUiDraw(uint32_t *px, int stride, int w, int h);
/* The mouse's cells over the GBA command windows: the game's cursor index under (x, y) of the 256x224 picture, -1 for
 * none, or -2 when the GBA look is off. kind 0: the party bar ($0F04), 1: the actions after Fight ($0F05). */
int BofGbaUiCommandAt(int kind, int x, int y);
/* Up and Down in the GBA command windows, as the presses the game knows (called once a frame, src/main.c). */
uint32_t BofGbaUiTitleInputs(uint32_t human);
/* Nonzero while Portraits is GBA and the GBA ROM is verified (portraits.txt; independent of Battle UI). */
int BofGbaPortraitsActive(void);
/* The HUD draw element: the GBA's 32x32 faces over the SNES menus' own faces, 1:1 in their place. */
int BofGbaPortraitsDraw(uint32_t *px, int stride, int w, int h);

#ifdef __cplusplus
}
#endif

#endif
