/* The Definitive data in the cartridge image: see bof_romedit.h.
 *
 * The item and enemy names, the balance tables, the hack-only gear names and the fusion order are data the game
 * reads from the cartridge each time it needs them, so they are bytes in the loaded image. They used to be written
 * straight into g_snes->cart->rom, which the engine never saw: the native bodies certified against the original
 * image went on running against a changed one. Now every change is one SnesImageEdit: the writers fill its private
 * copy, and the commit publishes the changed ranges and reselects native code (program_sources.c refresh). A body
 * whose proof depends on the whole image runs on the interpreter while any byte differs from the player's ROM,
 * and natively again once the switches are back off; the exit report counts them.
 *
 * When: at machine ready (before any guest code runs) and at a frame boundary after a switch changed, never from
 * the settings menu's callback or a hook, which can run with native frames on the stack. */
#include "bof_romedit.h"
#include "bof_definitive.h"

#include <stdio.h>

#include "bof_defx.h"

#include "common_cpu_infra.h"
#include "program_sources.h"
#include "snes/snes.h"

static int s_pending;

static int commit(const char *why)
{
    if (!g_snes || !g_snes->cart || !g_snes->cart->rom || !g_snes->cart->romImageSize) return 1;
    Cart *cart = g_snes->cart;
    SnesImageEdit edit;
    if (!snes_image_edit_begin(&edit, cart->rom, cart->romImageSize, why)) return 0;
    BofDefxFillNames(edit.data, edit.size);           /* first: the gear names follow whether these are on */
    BofDeBalanceFillImage(edit.data, edit.size);
    BofDefinitiveFillFusion(edit.data, edit.size);
    BofDefinitiveFillExtras(edit.data, edit.size);
    const uint64_t before = snes_loaded_image_generation();
    const int ok = snes_image_edit_commit(&edit);
    snes_image_edit_cancel(&edit);
    if (!ok) fprintf(stderr, "[definitive] the image edit (%s) did not commit; trying again next frame\n", why);
    else if (snes_loaded_image_generation() != before)
        fprintf(stderr, "[definitive] image edit (%s): names %s; native bodies excluded now %u\n", why,
                BofDefxNamesOn() ? "Definitive" : "original", snes_program_sources_invalidated());
    return ok;
}

void BofRomEditApplyNow(void) { s_pending = !commit("definitive data"); }

void BofRomEditRequest(void) { s_pending = 1; }

void BofRomEditBeforeFrame(void)
{
    if (!s_pending && g_snes && g_snes->cart && g_snes->cart->rom &&
        BofDeBalanceImageStale(g_snes->cart->rom, g_snes->cart->romImageSize)) s_pending = 1;
    if (s_pending) s_pending = !commit("definitive switch");
}
