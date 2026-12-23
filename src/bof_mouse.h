#ifndef BOF_MOUSE_H
#define BOF_MOUSE_H

/* Mouse in the game's own menus (M17, src/bof_mouse.c). Off by default. */
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

union SDL_Event;

void BofMouseOnMachineReady(void);
/* SnesDesktopHostGame.handle_event: notes pointer motion, buttons and the wheel; never consumes an event. */
int BofMouseHandleEvent(const union SDL_Event *event);
/* SnesDesktopHostGame.title_inputs: the d-pad steps, A and B the mouse asks for, in the runner_input.h layout. */
uint32_t BofMouseTitleInputs(uint32_t human);
/* The game menu screen up now ("shop list", "magic list", "status sheet", ...), found by RAM as the mouse finds it,
 * whether or not the mouse is on; NULL on no known screen. */
const char *BofMouseScreenName(void);
/* Whether the field menu (or another window) is up: its page numbers stay behind when the menu button closes it. */
int BofMouseFieldMenuOpen(void);
int BofMouseMenuPageOpen(void);   /* the field menu only, not a conversation */

#ifdef __cplusplus
}
#endif

#endif
