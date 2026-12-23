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
/* After a save state loads: its letters become this language's. */
void BofLangAfterStateLoad(void);
/* Per-language saves, the achievements block and the in-game LANGUAGE row (host hook on_machine_ready). */
void BofLangOnMachineReady(void);
/* "en", or the active language's code. The Definitive script is English: "en". */
const char *BofLangCode(void);
/* 1 while the Definitive Edition's rewritten English script is in use. */
int BofLangScript(void);
/* The cartridge image as the player's own Definitive Edition 4.1 patch makes it (free() it), or NULL without the patch. */
uint8_t *BofLangDefinitiveImage(size_t *size);
int BofLangExpanded(void);   /* the running translation uses the memory above the game's 1.5 MB */
/* One line for the player: the language in use, or why the wanted one is not. */
const char *BofLangStatus(void);

#ifdef __cplusplus
}
#endif
