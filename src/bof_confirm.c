/* Confirm button (confirm_button.txt, launcher row, in-game row "CONFIRM BUTTON"): which face button is the SNES A.
 *
 * The game confirms with SNES A and cancels with SNES B. The pad map (config.ini [GamepadMap] Controls, edited on
 * the launcher's Controllers page) puts SNES A on the right face button and SNES B on the bottom one, where a
 * Nintendo pad prints A and B: "B (Nintendo)", the default, unchanged. On an Xbox-style pad those buttons are
 * labelled B and A, so "A (Xbox)" swaps them: whatever the player bound to SNES A and to SNES B change places.
 *
 * The swap is a layer on top of the player's own bindings, never written into config.ini: the host's pad map is
 * re-read from a copy of the [GamepadMap] section with the two entries of each Controls line exchanged
 * (ConfigReloadGamepadMap; snesrecomp config.c). Everything that reads SNES A and B follows at once: the game's
 * menus and dialogue, and our panels and the settings menu, whose prompts name the SNES button. With the swap on
 * an Xbox pad, the button that confirms is the one labelled A, as the prompts say. The keyboard is not touched. */
#include "bof_confirm.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#endif

#include "config.h"
#include "host_main.h"
#include "host_paths.h"
#include "snes_settings_menu.h"

static int s_xbox;
static const char *const kWords[] = { "b", "a" };
static const char *const kTexts[] = { "B (NINTENDO)", "A (XBOX)" };
/* The host's default when config.ini has no Controls line (config.c kDefaultGamepadCmds). */
static const char kDefaultControls[] = "DpadUp, DpadDown, DpadLeft, DpadRight, Back, Start, B, A, Y, X, Lb, Rb";

static char *read_file(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    const long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *s = n >= 0 ? (char *)malloc((size_t)n + 1) : NULL;
    if (s) s[fread(s, 1, (size_t)n, f)] = 0;
    fclose(f);
    return s;
}

/* "Controls = a, b, c, ..." with entries 7 and 8 (SNES A and B; the order is Up, Down, Left, Right, Select, Start,
 * A, B, X, Y, L, R) exchanged, appended to out. */
static void put_swapped(FILE *out, const char *key, const char *value)
{
    const char *start[16], *end[16];
    int n = 0;
    for (const char *p = value; n < 16; n++) {
        start[n] = p;
        const char *c = strchr(p, ',');
        end[n] = c ? c : p + strlen(p);
        if (!c) { n++; break; }
        p = c + 1;
    }
    fprintf(out, "%s = ", key);
    for (int i = 0; i < n; i++) {
        const int j = i == 6 && n > 7 ? 7 : i == 7 ? 6 : i;
        fprintf(out, "%s%.*s", i ? "," : "", (int)(end[j] - start[j]), start[j]);
    }
    fputc('\n', out);
}

/* Rebuilds the host's pad map from config.ini, swapped or not. */
static void apply(void)
{
    const char *config = snesrecomp_desktop_config_path();
    if (!s_xbox) { ConfigReloadGamepadMap(config); return; }
    char tmp[1100] = "";
#ifdef _WIN32
    char dir[MAX_PATH];
    if (GetTempPathA(sizeof dir, dir)) snprintf(tmp, sizeof tmp, "%sbof-padmap-%lu.ini", dir, (unsigned long)GetCurrentProcessId());
#else
    char leaf[48];
    snprintf(leaf, sizeof leaf, "bof-padmap-%d.tmp", (int)getpid());   /* the data folder: an Android app has no /tmp */
    if (!snesrecomp_exe_dir_path(leaf, tmp, sizeof tmp)) tmp[0] = 0;
#endif
    FILE *out = tmp[0] ? fopen(tmp, "w") : NULL;
    if (!out) { ConfigReloadGamepadMap(config); return; }
    fputs("[GamepadMap]\n", out);
    char *text = read_file(config);
    int in_map = 0, seen[2] = { 0, 0 };
    for (char *line = text, *next; line && *line; line = next) {
        next = strchr(line, '\n');
        if (next) *next++ = 0;
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        size_t len = strlen(p);
        while (len && (p[len - 1] == '\r' || p[len - 1] == ' ' || p[len - 1] == '\t')) p[--len] = 0;
        if (*p == '[') { in_map = !_stricmp(p, "[GamepadMap]"); continue; }
        if (!in_map || *p == '#' || *p == ';' || !*p) continue;
        char *eq = strchr(p, '=');
        if (!eq) continue;
        char key[64];
        size_t k = (size_t)(eq - p);
        while (k && (p[k - 1] == ' ' || p[k - 1] == '\t')) k--;
        snprintf(key, sizeof key, "%.*s", (int)k, p);
        const char *value = eq + 1;
        while (*value == ' ' || *value == '\t') value++;
        char *hash = strchr(value, '#');   /* a comment after the value */
        if (hash) { *hash = 0; for (char *t = hash; t > value && (t[-1] == ' ' || t[-1] == '\t'); ) *--t = 0; }
        if (!_strnicmp(key, "Controls", 8)) {
            put_swapped(out, key, value);
            if (!_stricmp(key, "Controls")) seen[0] = 1;
            if (!_stricmp(key, "ControlsP2")) seen[1] = 1;
        } else {
            fprintf(out, "%s = %s\n", key, value);
        }
    }
    free(text);
    if (!seen[0]) put_swapped(out, "Controls", kDefaultControls);
    if (!seen[1]) put_swapped(out, "ControlsP2", kDefaultControls);
    fclose(out);
    ConfigReloadGamepadMap(tmp);
    remove(tmp);
}

int BofConfirmIsXbox(void) { return s_xbox; }
void BofConfirmReload(void) { apply(); }

static int get(void *ud) { (void)ud; return s_xbox; }
static void set(void *ud, int v)
{
    (void)ud;
    if (v < 0 || v > 1 || v == s_xbox) return;
    s_xbox = v;
    char path[1024];
    if (snesrecomp_exe_dir_path("confirm_button.txt", path, sizeof path)) {
        FILE *f = fopen(path, "wb");
        if (f) { fprintf(f, "%s\n", kWords[v]); fclose(f); }
    }
    apply();
}

void BofConfirmOnMachineReady(void)
{
    char path[1024], word[16] = "";
    if (snesrecomp_exe_dir_path("confirm_button.txt", path, sizeof path)) {
        FILE *f = fopen(path, "r");
        if (f) { if (fscanf(f, "%15s", word) != 1) word[0] = 0; fclose(f); }
    }
    const char *e = getenv("BOF_CONFIRM");   /* test override; never saved */
    if (e) snprintf(word, sizeof word, "%s", e);
    s_xbox = !strcmp(word, "a");
    if (s_xbox) apply();

    SnesSettingItem it;
    memset(&it, 0, sizeof it);
    it.kind = kSnesSetting_Choice;
    it.label = "CONFIRM BUTTON";
    it.choices = kTexts;
    it.count = 2;
    it.get = get;
    it.set = set;
    it.help = "Which face button confirms on a controller. B (Nintendo): the right button confirms and the bottom one "
              "cancels, as on a Super Nintendo pad. A (Xbox): the bottom button (A on an Xbox pad) confirms and the right "
              "one cancels. Swaps whatever you set for SNES A and B; the keyboard is unchanged. Applies at once.";
    snes_settings_menu_add(&it);
}
