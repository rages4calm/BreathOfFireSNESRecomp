#ifndef BOF_CONFIRM_H
#define BOF_CONFIRM_H

/* Confirm button: B (Nintendo, default) or A (Xbox) swaps the pad buttons of SNES A and B (src/bof_confirm.c). */
void BofConfirmOnMachineReady(void);
int BofConfirmIsXbox(void);
void BofConfirmReload(void);   /* the bindings in config.ini changed (src/bof_controls.c) */

#endif
