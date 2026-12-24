/* Text speed (quality of life): ORIGINAL, FAST or INSTANT dialogue printing.
 *
 * The game's text handler ($80:B9FF, one call per frame) draws one character into the tilemap buffer at
 * $7E:2000/$7E:2040, then at $80:BA99 reads the per-character delay $0C (from $81:8E91 + Message Speed * 2:
 * 4, 3, 0 or 1 frames) and, if it is not zero, waits that many frames in state 4 before the next one. The
 * game's fastest setting (0) already prints one character per frame.
 *
 *   ORIGINAL  the game's own speed (its Message Speed option still applies).
 *   FAST      two characters a frame: after the first, the next byte at once ($80:BA02); after the second,
 *             no delay ($80:BAA3, the handler's own return). Twice the game's fastest setting.
 *   INSTANT   the next byte at once every time, so a page prints as fast as its own text codes allow. Page
 *             waits and the end of a message leave the handler through their own exits, which stops the
 *             loop; a cap guards against a runaway. In battle both also stop where the battle watches the
 *             text pointer (battle_watch_point below).
 *
 * The choice is kept in text_speed.txt beside the executable and applies at once. Only the printing changes:
 * the page and button waits are the game's own. mod_hook in recomp/bank80.cfg. */
#include "bof_text.h"
#include "bof_textpack.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common_rtl.h"
#include "host_paths.h"
#include "snes_settings_menu.h"

enum { kOriginal, kFast, kInstant, kModes };
enum { kGlyphHook = 0x80BA99u, kCapPerFrame = 2048 };

static const char *const kNames[kModes] = { "original", "fast", "instant" };
static const char *const kChoices[kModes] = { "ORIGINAL", "FAST", "INSTANT" };
static int s_mode;

static int read_mode(void)
{
    char path[1024], buf[32] = "";
    if (!snesrecomp_exe_dir_path("text_speed.txt", path, sizeof path)) return kOriginal;
    FILE *f = fopen(path, "rb");
    if (!f) return kOriginal;
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = 0;
    for (int i = 0; i < kModes; i++)
        if (!strncmp(buf, kNames[i], strlen(kNames[i]))) return i;
    return kOriginal;
}

static int text_get(void *ud) { (void)ud; return s_mode; }
static void text_set(void *ud, int value)
{
    (void)ud;
    if (value < 0 || value >= kModes) return;
    s_mode = value;
    char path[1024];
    if (!snesrecomp_exe_dir_path("text_speed.txt", path, sizeof path)) return;
    FILE *f = fopen(path, "wb");
    if (!f) { fprintf(stderr, "[text] cannot write %s\n", path); return; }
    fprintf(f, "%s\n", kNames[value]);
    fclose(f);
}

/* The battle's victory text is watched: after each part, the battle routine ($83:98F1-$83:9954, direct page
 * $0F00) waits until the text pointer's low byte $0F42 equals $0F0D, a byte it chose inside the line just
 * written, and only then adds the next part (the level-up line, stat gains, new spells). At the game's own
 * speed the pointer stops on every byte for at least a frame. Printing straight past that byte left the
 * battle waiting forever (v0.2.0 playtest: frozen on "CJ reaches Level 2 !!"). So in battle the extra
 * printing stops for the frame when the pointer reaches that byte. */
static int battle_watch_point(const CpuState *cpu)
{
    return cpu->D == 0x0F40 && (g_ram[0x0088] & 0x80) && g_ram[0x0F42] == g_ram[0x0F0D];
}

uint32 BofTextGlyph(CpuState *cpu, uint32 pc24)
{
    static int frame = -1, count;
    BofTextPackAfterGlyph(cpu);
    if (s_mode == kOriginal) return 0;
    if (frame != snes_frame_counter) { frame = snes_frame_counter; count = 0; }
    if (++count >= (s_mode == kFast ? 2 : kCapPerFrame) || battle_watch_point(cpu)) return (pc24 & 0xFF0000u) | 0xBAA3u;
    return (pc24 & 0xFF0000u) | 0xBA02u;
}

void BofTextOnMachineReady(void)
{
    const char *env = getenv("BOF_TEXT_SPEED");   /* test override: original / fast / instant */
    s_mode = read_mode();
    if (env) for (int i = 0; i < kModes; i++) if (!strcmp(env, kNames[i])) s_mode = i;
    if (!snes_mod_hook_arm(kGlyphHook, true))
        fprintf(stderr, "[text] no mod_hook at $%06X in this build; text speed is the game's own\n", (unsigned)kGlyphHook);
    SnesSettingItem it;
    memset(&it, 0, sizeof it);
    it.kind = kSnesSetting_Choice;
    it.label = "TEXT SPEED";
    it.choices = kChoices;
    it.count = kModes;
    it.get = text_get;
    it.set = text_set;
    it.help = "Original: the game's own speed. Fast: two letters per frame. Instant: a whole page at once.";
    snes_settings_menu_add(&it);
}
