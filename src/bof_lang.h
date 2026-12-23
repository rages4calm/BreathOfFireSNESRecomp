#pragma once
/* Languages from the player's own translation patch (src/bof_lang.c). */
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Keep a private copy of the stock ROM as read (host hook on_rom_loaded). */
void BofLangOnRomLoaded(const uint8_t *rom, size_t size);
/* Pick and install the language once, before the first frame. */
void BofLangApply(void);
/* Per-language saves, the achievements block and the in-game LANGUAGE row (host hook on_machine_ready). */
void BofLangOnMachineReady(void);
/* "en", or the active language's code. The Definitive script is English: "en". */
const char *BofLangCode(void);
/* 1 while the Definitive Edition's rewritten English script is in use. */
int BofLangScript(void);
/* One line for the player: the language in use, or why the wanted one is not. */
const char *BofLangStatus(void);

#ifdef __cplusplus
}
#endif
