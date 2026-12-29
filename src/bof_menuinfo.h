#ifndef BOF_MENUINFO_H
#define BOF_MENUINFO_H

/* Better menus (M11, src/bof_menuinfo.c): shop compare, EXP to next, spell info, items owned, drawn by the HUD. */
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void BofMenuInfoOnMachineReady(void);
/* HUD draw (src/bof_hud.c): canvas w x h (twice the field), `pillar` = field columns left of the game's 256. */
/* Every frame, before the game's: the Equip screen's take off gear switch. */
void BofMenuInfoBeforeFrame(void);
int BofMenuInfoDraw(uint32_t *px, int stride, int w, int h, int pillar);

#ifdef __cplusplus
}
#endif

#endif
