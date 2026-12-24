/*
 * "Report a problem", this game's part: texts in the zip under game/.
 *
 *   where.txt     map, position, gold, party and the state of the battle menu
 *   options.txt   the options that are not in config.ini: one line per file beside it, "name.txt=word". The replay
 *                 needs them (tools/playtest/open_report.py puts them back).
 *   config.ini    the cleaned settings, see add_options.
 *   randomizer.ini, when there is one: the seed and its options, needed for the same reason.
 *
 * Left out on purpose: gba_rom.txt (a folder on the player's computer), archipelago.ini (server, name and password;
 * where.txt only says whether it is on) and retroachievements.token.
 */
#include "bof_report.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common_rtl.h"
#include "problem_report.h"
#include "host_paths.h"
#include "bof_ap.h"
#include "bof_lang.h"

static const char *const kOptionFiles[] = {
    "bag_sort", "battle_sides", "battle_speed", "battle_ui", "bestiary", "confirm_button", "de_art", "de_balance",
    "de_field", "de_fusion", "de_levels", "de_names", "de_ngplus", "encounter_rate", "encounters", "enemy_hp", "exp",
    "ff_music", "fieldguide_key", "fieldguide_window", "fix_damage_overflow", "flash", "full_bag", "gba_colors", "gold",
    "language", "menu_acchelp", "menu_compare", "menu_equip", "menu_exp", "menu_owned", "menu_spell", "mouse",
    "mouse_pointer", "music", "nina_exp", "palette_pack", "party_rotate", "portraits", "run", "shared_exp",
    "smooth_motion", "spoiler", "stats", "stretch", "text_speed", "timer", "timer_corner", "timer_start", "tts",
    "tts_captions", "tts_rate", "tts_voice", "uncap", "wave", "widescreen",
};

/* A small file from the settings folder as text; its length, 0 when there is none. */
static size_t read_small(const char *leaf, char *out, size_t cap)
{
    char path[1024];
    out[0] = 0;
    if (!snesrecomp_exe_dir_path(leaf, path, sizeof path)) return 0;
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    const size_t n = fread(out, 1, cap - 1, f);
    fclose(f);
    out[n] = 0;
    return n;
}

static void add_options(SnesReport *r)
{
    char text[8192], word[128], leaf[40];
    size_t at = 0;
    for (size_t i = 0; i < sizeof kOptionFiles / sizeof *kOptionFiles; i++) {
        snprintf(leaf, sizeof leaf, "%s.txt", kOptionFiles[i]);
        if (!read_small(leaf, word, sizeof word)) continue;
        word[strcspn(word, "\r\n")] = 0;
        const int n = snprintf(text + at, sizeof text - at, "%s=%s\n", leaf, word);
        if (n < 0 || at + (size_t)n >= sizeof text) break;
        at += (size_t)n;
    }
    text[at] = 0;
    snes_report_add_text(r, "options.txt", text);
    /* The toolkit's own settings.txt is missing when the game is started without --config, which is how everyone starts it
     * (snesrecomp 25bf55df: the request's settings_path is NULL then). Cleaned by the same rule. */
    static char ini[1 << 16];
    if (read_small("config.ini", ini, sizeof ini)) {
        char *clean = snes_report_clean_settings(ini);
        if (clean) snes_report_add_text(r, "config.ini", clean);
        free(clean);
    }
    if (read_small("randomizer.ini", text, sizeof text)) snes_report_add_text(r, "randomizer.ini", text);
}

static unsigned word_at(unsigned a) { return g_ram[a] | g_ram[a + 1] << 8; }

/* The name as the player gave it (the menu font's capitals), at +$40. */
static const char *member_name(unsigned block, char out[5])
{
    int k = 0;
    for (; k < 4; k++) {
        const uint8_t c = g_ram[block + 0x40 + k];
        if (c >= 0xC1 && c <= 0xDA) out[k] = (char)('A' + c - 0xC1);
        else if (c >= 0x81 && c <= 0x9A) out[k] = (char)('A' + c - 0x81);
        else break;
    }
    out[k] = 0;
    return k ? out : "?";
}

static void add_where(SnesReport *r)
{
    char t[2048];
    const int battle = (g_ram[0x0088] & 0x80) != 0;
    int n = snprintf(t, sizeof t, "map %03X, x %u, y %u\nchapter %u, gold %u\nin battle: %s\n"
                     "script: %s\nArchipelago: %s\n",
                     word_at(0x0C8E), word_at(0x0C94), word_at(0x0C96), g_ram[0x0C8B],
                     word_at(0x5020) | (unsigned)g_ram[0x5022] << 16, battle ? "yes" : "no", BofLangScript() ? "Definitive" : BofLangCode(),
                     BofApEnabled() ? "on" : "off");
    if (battle)
        n += snprintf(t + n, sizeof t - n, "battle menu: $0F01 %02X, $0F02 %02X, $0F04 %02X, $0F06 %02X, $0F0C %02X\n",
                      g_ram[0x0F01], g_ram[0x0F02], g_ram[0x0F04], g_ram[0x0F06], g_ram[0x0F0C]);
    else
        n += snprintf(t + n, sizeof t - n, "field menu: $0C8A %02X, $0E28 %02X, $0F02 %02X, $0F03 %02X, $0F0C %02X\n",
                      g_ram[0x0C8A], g_ram[0x0E28], g_ram[0x0F02], g_ram[0x0F03], g_ram[0x0F0C]);
    n += snprintf(t + n, sizeof t - n, "party:\n");
    for (unsigned i = 0; i < 8; i++) {                       /* the member blocks, as src/bof_menuinfo.c reads them */
        const unsigned m = 0x1000 + i * 0xA0;
        char name[5];
        if (g_ram[m + 0x0E] > 7 || !g_ram[m + 0x4A]) continue;
        n += snprintf(t + n, sizeof t - n, "  %u: %s, level %u, HP %u/%u, AP %u/%u%s\n", i, member_name(m, name),
                      g_ram[m + 0x4A], word_at(m + 0x4E), word_at(m + 0x4C), word_at(m + 0x52), word_at(m + 0x50),
                      g_ram[m + 0x49] & 0x80 ? ", fallen" : "");
    }
    for (unsigned i = 0; battle && i < 8; i++) {             /* the enemies, as src/bof_hud.c reads them */
        const unsigned e = 0x1580 + i * 0x80;
        if (g_ram[e]) n += snprintf(t + n, sizeof t - n, "enemy %u: HP %u/%u%s\n", i, word_at(e + 0x4E), word_at(e + 0x4C),
                                    g_ram[e + 0x49] & 0x80 ? ", defeated" : "");
    }
    snes_report_add_text(r, "where.txt", t);
}

void BofReportExtra(SnesReport *report)
{
    add_where(report);
    add_options(report);
}
