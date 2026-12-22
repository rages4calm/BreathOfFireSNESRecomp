/* Archipelago multiworld client, game side. The network side (protocol, socket, worker thread) is
 * src/bof_ap_net.c; docs/ARCHIPELAGO.md is the player's and tester's description.
 *
 * Settings: archipelago.ini [Archipelago] in the data folder, written by the Companion launcher:
 *   Enabled on/off, Host, Port, Slot, PasswordProtected (DPAPI, current user, base64) or Password (plain, tests),
 *   DeathLink on/off (also in the in-game settings; the room's death_link option wins when it connects).
 *   Test overrides: BOF_AP=on, BOF_AP_HOST, BOF_AP_PORT, BOF_AP_SLOT, BOF_AP_PASSWORD, BOF_AP_DEATHLINK.
 *
 * Locations (ids 0xB0F0000 + kind << 12 + key; the APWorld's data.py has the same numbers): every chest, trapped
 * chest and drawer/pot (kind 0, key = chest flag), hidden spot (kind 1, key = hidden flag) and the fishing spots
 * (kind 2, key = event flag), as read from the player's ROM by the randomizer's own locator (src/bof_rando_gen.c),
 * minus key items and anything but quantity one, plus the spots of the key items the world can shuffle
 * (BofRandoIsApKeyLocation: Tablet, Fife, Sphere, ... and the Dragon gear's fishing spots). The room decides which of
 * them are Archipelago's (Connected: missing + checked locations); until it has answered, everything but the key-item
 * spots is (they are the room's only when its key_items option shuffles them). A location that is not the room's
 * keeps its own item. A location is checked when the game sets its flag ($7E:5400 chests, $54D0 hidden, $5480
 * events); the flags are compared every 30 frames.
 *
 * Items (ids 0xB0F0000 + item word) come only from the server (items_handling 7, our own included). The
 * container keeps its own message and gives nothing: its word carries quantity 0, and the give routines
 * ($94:EAAB, $94:EA6C) skip such a word (BofApGiveSkip). The message names one of our own items as the game does;
 * anything else (another player's item, or gold) is an unused weapon record ($A7:E200 + id * 16, ids $0A and $15
 * have no name) whose name is written just before the message, shortened the game's way ("PrgSword"), while the
 * HUD names it in full and says who gets it. Delivery waits until the player has control (field, no menu, message, battle or fade, the
 * map unchanged for half a second) and adds the item the way $94:EA6C does: onto a stack of the same item
 * below ten, else into the first empty bag slot of the game's own bag size ($80:DBD4: 48 slots, 64 once event
 * flag 0 is set or with the Full bag option); gold adds the bag's amount from its record, capped at 999,999.
 *
 * The received-item index belongs to the save: saves/ap/<seed>-<slot>/slotN.ap.json beside the battery save
 * (written when the game saves, read when it loads), and a chunk in every save state. A new game starts at 0.
 * Loading an older save gives back what arrived after it, because its inventory went back too.
 *
 * Key items from the server wait for their story point: one that arrives before the game could have given it in its
 * own place (kKeyItems: the Tablet before Romero's soil is purified, the Sphere before the guildmaster drops the chests,
 * ...) is kept aside, said so, and put in the bag the moment the story flag is set, so a key item never opens a place
 * ahead of the story the game expects. The ones kept aside are a bit mask saved with the received index.
 * After Zog the game takes the SkyKey with the other keys ($85:F1CB-F1EC); if the weather was never restored (event
 * flag $B2 clear, its only setter is the SkyKey at the Spyre's machine), the SkyKey is given back, so the Spring pond
 * the logic counts on stays reachable.
 *
 * Goal: the last Goddess phase (battle script $33) won, from the stats observer (src/bof_stats.c). */
#include "bof_ap.h"
#include "bof_ap_net.h"
#include "bof_defx.h"
#include "bof_rando_gen.h"
#include "bof_stats.h"
#include "bof_hud.h"

#include "common_cpu_infra.h"
#include "common_rtl.h"
#include "host_paths.h"
#include "mod_hook.h"
#include "mod_operand.h"
#include "program_module.h"
#include "program_sources.h"
#include "snes_hud.h"
#include "snes_overlay_draw.h"
#include "snes_settings_menu.h"
#include "achievements/snes_ra.h"
#include "snes/saveload.h"
#include "snes/snes.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wincrypt.h>
#endif

extern void MkDir(const char *path);   /* desktop host */

enum { kIdBase = 0xB0F0000, kKindChest = 0, kKindHidden = 1, kKindFish = 2 };
static const char kGame[] = "Breath of Fire";
/* Unused weapon records (no name, never in a shop or a bag) that stand in for a foreign item: one for containers,
 * one per fishing spot (its word is set in the catch code ahead of time, so the catch tells which spot it was). */
enum { kNameChest, kNameFish7, kNameFish8, kNameFish9, kNameFishB, kNameSlots };
static const uint16_t kStandIn[kNameSlots] = { 0x100A, 0x1015, 0x101B, 0x1023, 0x1025 };
static uint8_t s_name_orig[kNameSlots][8];
static char s_name_pending[kNameSlots][9];
static int s_name_pending_any, s_name_dirty, s_name_quiet;
static int s_goal_script = 0x33;            /* the last Goddess phase; BOF_AP_GOAL_SCRIPT=hex (tests only) */

typedef struct ApLoc { int64_t id; uint8_t kind; uint16_t key; uint16_t vanilla; uint32_t pc24; unsigned chest_x; uint8_t default_in; } ApLoc;

typedef struct Config { int enabled; char host[256]; int port; char slot[64]; char password[128]; int deathlink; } Config;

static Config s_cfg;
static int s_cfg_read;
static int s_active;                 /* Apply ran and the hooks are armed */
static ApLoc s_locs[kBofRandoMaxLocs];
static int s_n;
static int16_t s_chest_index[0x1000];   /* chest record offset -> s_locs index + 1 */
static int16_t s_hidden_index[0x100];
static uint8_t s_sent[kBofRandoMaxLocs];
static char s_root[256];
static int s_index;                  /* items of the server's list already in the game */
static int s_goal;
static int s_scouts_applied;
static int s_quiet_scan = 1;         /* the next scan re-reports what was found before (load, connect): no toasts */
static uint32_t s_held;              /* kKeyItems received before their story point (bit i = kKeyItems[i]) */

/* The key items the world can shuffle (tools/apworld/bof/__init__.py KEY_ITEMS) and the event flag at which the game
 * could first have given each in its own place (-1: whenever it arrives). */
static const struct { uint16_t word; int16_t flag; const char *when; } kKeyItems[] = {
    { 0x0154, 0x3F, "once Nina has joined" },                      /* I.Ore: Aura Cave */
    { 0x013B, 0x46, "once Romero's soil is purified" },            /* Tablet: Romero chief's chest */
    { 0x0155, 0x5C, "once the Stone Robot has moved" },            /* Key: Tantar chief's basement */
    { 0x013C, 0x5C, "once the Stone Robot has moved" },            /* Ring: Ring Cave */
    { 0x015F, 0x73, "once the Sandworm is defeated" },             /* Fife: Arad chief's house */
    { 0x0157, 0x8F, "once Nabal Fortress is done" },               /* Statue: Prima guild 2F */
    { 0x015B, 0x97, "once the guildmaster drops his chests" },     /* Sphere: Prima guild */
    { 0x016F, -1, NULL }, { 0x016E, -1, NULL }, { 0x0153, -1, NULL }, { 0x0160, -1, NULL },   /* Maestro Bolster Rod5 Pass */
    { 0x1105, 0x1D, "once Nina returns as an adult" },             /* DragonSD: fishing, Great Bird */
    { 0x218A, 0x1D, "once Nina returns as an adult" },             /* DragonHT */
    { 0x218B, 0xB2, "once the weather is restored" },              /* DragonAR: the Spring pond */
};
enum { kKeyItemCount = sizeof kKeyItems / sizeof kKeyItems[0] };

/* ---------------------------------------------------------------- settings */

static int on_word(const char *v) { return !strcmp(v, "on") || !strcmp(v, "1") || !strcmp(v, "true") || !strcmp(v, "yes"); }

static void trim(char *s)
{
    size_t n = strlen(s);
    while (n && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r' || s[n - 1] == '\n')) s[--n] = 0;
    size_t i = 0;
    while (s[i] == ' ' || s[i] == '\t') i++;
    if (i) memmove(s, s + i, n - i + 1);
}

static void unprotect(const char *b64, char *out, size_t cap)
{
    out[0] = 0;
#ifdef _WIN32
    DWORD n = 0;
    if (!CryptStringToBinaryA(b64, 0, CRYPT_STRING_BASE64, NULL, &n, NULL, NULL) || !n) return;
    BYTE *raw = (BYTE *)malloc(n);
    if (!raw) return;
    if (CryptStringToBinaryA(b64, 0, CRYPT_STRING_BASE64, raw, &n, NULL, NULL)) {
        DATA_BLOB in = { n, raw }, plain = { 0, NULL };
        if (CryptUnprotectData(&in, NULL, NULL, NULL, NULL, 0, &plain)) {
            const size_t k = plain.cbData < cap - 1 ? plain.cbData : cap - 1;
            memcpy(out, plain.pbData, k);
            out[k] = 0;
            SecureZeroMemory(plain.pbData, plain.cbData);
            LocalFree(plain.pbData);
        } else fprintf(stderr, "[ap] the stored password could not be read (saved by another Windows user?)\n");
    }
    free(raw);
#else
    /* No DPAPI: the launcher writes base64 of the UTF-8 text (launcher/Dpapi.cs), so it is not readable at a glance;
     * what protects it is the app's private storage on Android and the file's 0600 mode on Linux. */
    static const char k[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    unsigned v = 0, bits = 0;
    size_t n = 0;
    for (const char *p; *b64 && (p = strchr(k, *b64)) != NULL; b64++) {
        v = v << 6 | (unsigned)(p - k);
        if ((bits += 6) >= 8) { bits -= 8; if (n + 1 < cap) out[n++] = (char)(v >> bits & 0xFF); }
    }
    out[n] = 0;
#endif
}

static void read_config(void)
{
    if (s_cfg_read) return;
    s_cfg_read = 1;
    memset(&s_cfg, 0, sizeof s_cfg);
    snprintf(s_cfg.host, sizeof s_cfg.host, "archipelago.gg");
    s_cfg.port = 38281;
    char path[1024], line[1024];
    if (snesrecomp_exe_dir_path("archipelago.ini", path, sizeof path)) {
        FILE *f = fopen(path, "rb");
        int in_section = 0;
        while (f && fgets(line, sizeof line, f)) {
            line[strcspn(line, "\r\n")] = 0;
            if (line[0] == '[') { in_section = !strncmp(line, "[Archipelago]", 13); continue; }
            char *eq = strchr(line, '=');
            if (!in_section || !eq || line[0] == '#' || line[0] == ';') continue;
            *eq = 0;
            char *key = line, *val = eq + 1;
            trim(key); trim(val);
            if (!strcmp(key, "Enabled")) s_cfg.enabled = on_word(val);
            else if (!strcmp(key, "Host") && *val) snprintf(s_cfg.host, sizeof s_cfg.host, "%s", val);
            else if (!strcmp(key, "Port") && atoi(val) > 0) s_cfg.port = atoi(val);
            else if (!strcmp(key, "Slot")) snprintf(s_cfg.slot, sizeof s_cfg.slot, "%s", val);
            else if (!strcmp(key, "Password")) snprintf(s_cfg.password, sizeof s_cfg.password, "%s", val);
            else if (!strcmp(key, "PasswordProtected") && *val) unprotect(val, s_cfg.password, sizeof s_cfg.password);
            else if (!strcmp(key, "DeathLink")) s_cfg.deathlink = on_word(val);
        }
        if (f) fclose(f);
    }
    const char *e;
    if ((e = getenv("BOF_AP")) && *e) s_cfg.enabled = on_word(e);
    if ((e = getenv("BOF_AP_HOST")) && *e) snprintf(s_cfg.host, sizeof s_cfg.host, "%s", e);
    if ((e = getenv("BOF_AP_PORT")) && atoi(e) > 0) s_cfg.port = atoi(e);
    if ((e = getenv("BOF_AP_SLOT")) && *e) snprintf(s_cfg.slot, sizeof s_cfg.slot, "%s", e);
    if ((e = getenv("BOF_AP_GOAL_SCRIPT")) && *e) s_goal_script = (int)strtol(e, NULL, 16);
    if ((e = getenv("BOF_AP_PASSWORD"))) snprintf(s_cfg.password, sizeof s_cfg.password, "%s", e);
    if ((e = getenv("BOF_AP_DEATHLINK")) && *e) s_cfg.deathlink = on_word(e);
    if (s_cfg.enabled && !s_cfg.slot[0]) { fprintf(stderr, "[ap] no slot name set; Archipelago off\n"); s_cfg.enabled = 0; }
}

int BofApEnabled(void) { read_config(); return s_cfg.enabled; }

/* ---------------------------------------------------------------- toasts (HUD) */

/* Up to four messages at the top of the picture, newest at the bottom, each in a window drawn like the game's own
 * (navy plate, light rim) in the overlay's Latin-1 font: mixed case, full names. Words carry a colour: "\x01" before
 * a word makes it gold (items), "\x02" cyan (players), "\x04" red (DeathLink), "\x03" back to white; a message too long for one line
 * wraps, and past two lines it ends in "...". Nothing is ever dropped for its length. */
enum { kToasts = 4, kToastMs = 5000, kToastScale = 2, kToastPad = 10 };
static struct { char text[200]; uint64_t until; } s_toast[kToasts];
static CRITICAL_SECTION s_toast_lock;
static int s_toast_ready;

static uint64_t now_ms(void) { return GetTickCount64(); }

static void toast(const char *fmt, ...)
{
    char text[200];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof text, fmt, ap);
    va_end(ap);
    char plain[200];
    size_t n = 0;
    for (const char *p = text; *p && n + 1 < sizeof plain; p++) if ((unsigned char)*p > 4) plain[n++] = *p;
    plain[n] = 0;
    fprintf(stderr, "[ap-toast] frame %d: %s\n", snes_frame_counter, plain);
    if (!s_toast_ready) return;
    EnterCriticalSection(&s_toast_lock);
    memmove(&s_toast[0], &s_toast[1], sizeof s_toast[0] * (kToasts - 1));
    snprintf(s_toast[kToasts - 1].text, sizeof s_toast[0].text, "%s", text);
    s_toast[kToasts - 1].until = now_ms() + kToastMs;
    LeaveCriticalSection(&s_toast_lock);
}

static uint32_t s_rim[49];
static void window_box(uint32_t *px, int stride, int h, int x, int y, int w, int bh)
{
    if (!s_rim[0]) {   /* the Field Guide's window (src/bof_fieldguide_ui.c), after the game's message window */
        static const char kRim[7][8] = { "abbbbba", "bcccccb", "bcdddcb", "bcd.dcb", "bcdddcb", "bcccccb", "abbbbba" };
        for (int j = 0; j < 7; j++)
            for (int i = 0; i < 7; i++) {
                const char c = kRim[j][i];
                s_rim[j * 7 + i] = c == 'a' ? 0xFF05081Au : c == 'b' ? 0xFF0A0F24u : c == 'c' ? 0xFFD8DEEAu : c == 'd' ? 0xFF6E7896u : 0xF0141C3Au;
            }
    }
    const SnesOvlNineSlice src = { s_rim, 7, 7, 7, 3, 3, 3, 3, 0 };
    snes_ovl_draw_9slice(px, stride, h, x, y, w, bh, &src, 1);
}

typedef struct Word { char text[64]; uint32_t col; int w; } Word;
enum { kMaxWords = 40, kMaxLines = 2 };

static int layout(const char *text, int max_w, Word *words, int *line_of, int *n_words, int *line_w)
{
    static const uint32_t kCol[4] = { 0xFFF2F4F8u, 0xFFFFD24Du, 0xFF7FD8FFu, 0xFFFF7A6Eu };
    const int space = snes_ovl_font_text_width(" ", kToastScale);
    int n = 0, lines = 1, x = 0;
    line_w[0] = line_w[1] = 0;
    uint32_t cur = kCol[0];
    for (const char *p = text; *p && n < kMaxWords;) {
        while (*p == ' ' || ((unsigned char)*p <= 4 && *p)) {
            if (*p != ' ') cur = *p == 3 ? kCol[0] : kCol[*p == 4 ? 3 : (unsigned char)*p];
            p++;
        }
        if (!*p) break;
        Word *wd = &words[n];
        wd->col = cur;
        size_t k = 0;
        while (*p && *p != ' ') {
            if ((unsigned char)*p <= 4) { cur = *p == 3 ? kCol[0] : kCol[*p == 4 ? 3 : (unsigned char)*p]; p++; continue; }
            if (k + 1 < sizeof wd->text) wd->text[k++] = *p;
            p++;
        }
        wd->text[k] = 0;
        wd->w = snes_ovl_font_text_width(wd->text, kToastScale);
        const int need = (x ? space : 0) + wd->w;
        if (x && x + need > max_w) {
            if (lines == kMaxLines) {   /* no room: end the last line in "..." */
                const int dots = snes_ovl_font_text_width("...", kToastScale);
                Word *last = &words[n - 1];
                while (strlen(last->text) > 1 && line_w[lines - 1] - last->w + snes_ovl_font_text_width(last->text, kToastScale) + dots > max_w) {
                    last->text[strlen(last->text) - 1] = 0;
                }
                strncat(last->text, "...", sizeof last->text - strlen(last->text) - 1);
                const int nw = snes_ovl_font_text_width(last->text, kToastScale);
                line_w[lines - 1] += nw - last->w;
                last->w = nw;
                break;
            }
            lines++;
            x = 0;
        }
        line_of[n] = lines - 1;
        x += (x ? space : 0) + wd->w;
        line_w[lines - 1] = x;
        n++;
    }
    *n_words = n;
    return lines;
}

static int draw_toasts(uint32_t *px, int stride, int w, int h)
{
    if (!s_toast_ready) return 0;
    const uint64_t t = now_ms();
    int drew = 0, y = 8;
    const SnesOvlFont *before = snes_ovl_get_font();
    snes_ovl_set_font(snes_ovl_font_latin1());
    const int lh = snes_ovl_font_line_height(kToastScale), space = snes_ovl_font_text_width(" ", kToastScale);
    EnterCriticalSection(&s_toast_lock);
    for (int i = 0; i < kToasts; i++) {
        if (!s_toast[i].text[0] || s_toast[i].until < t) continue;
        Word words[kMaxWords];
        int line_of[kMaxWords], n = 0, line_w[kMaxLines];
        const int lines = layout(s_toast[i].text, w - 16 - 2 * kToastPad, words, line_of, &n, line_w);
        const int tw = line_w[0] > line_w[1] ? line_w[0] : line_w[1];
        const int bw = tw + 2 * kToastPad, bh = lines * lh + 12;
        const int x = (w - bw) / 2;
        window_box(px, stride, h, x, y, bw, bh);
        int pen = 0, line = -1;
        for (int k = 0; k < n; k++) {
            if (line_of[k] != line) { line = line_of[k]; pen = x + (bw - line_w[line]) / 2; }
            else pen += space;
            snes_ovl_font_draw_text(px, stride, h, pen, y + 6 + line * lh, words[k].text, words[k].col, kToastScale);
            pen += words[k].w;
        }
        y += bh + 4;
        drew = 1;
    }
    LeaveCriticalSection(&s_toast_lock);
    snes_ovl_set_font(before);
    return drew;
}

/* ---------------------------------------------------------------- names */

static void game_item_name(uint16_t word, char *out, size_t cap)
{
    if (g_snes && g_snes->cart) BofRandoItemName(g_snes->cart->rom, g_snes->cart->romImageSize, word, out, cap);
    else snprintf(out, cap, "item %04X", word);
}

/* The data package's name ("Bronze Sword", "Progressive Sword"), else the game's own for one of ours, else the
 * number. With the Definitive names on, one of ours is named as the game names it (the bag's [ring]"Hero", not the
 * package's "Ring"), the leading icon left out: a toast says what the menus will show. */
static void any_item_name(int64_t item, int player, char *out, size_t cap)
{
    const uint16_t word = (uint16_t)(item - kIdBase);
    const int ours = BofApNetPlayerGameIs(player, kGame) && item >= kIdBase && item < kIdBase + 0x10000;
    const int gold = !((word >> 12) & 3) && (word & 0xFF) < 8;   /* gold keeps the package's "150 Gold" */
    if (BofDefxNamesOn() && ours && !gold) {
        game_item_name(word, out, cap);
        if (out[0] == '?') memmove(out, out + 1, strlen(out));   /* gear and rings: the icon code */
        if (out[0] && out[0] != '#') return;
    }
    if (BofApNetItemName(item, player, out, cap)) return;
    if (BofApNetPlayerGameIs(player, kGame) && item >= kIdBase && item < kIdBase + 0x10000) { game_item_name((uint16_t)(item - kIdBase), out, cap); return; }
    snprintf(out, cap, "item %lld", (long long)item);
}

/* ---------------------------------------------------------------- locations */

/* Is location i Archipelago's in this room? Before the room has answered: the built-in default. */
static int in_room(int i)
{
    const int r = BofApNetLocationInRoom(s_locs[i].id);
    return r < 0 ? s_locs[i].default_in : r;
}

/* The 8-letter name the game's message shows for a foreign item, in the game's own abbreviating style: words
 * squeezed together; when that is too long the later words lose their vowels and the first is cut to fit
 * ("Vitality Potion" -> "VitalPtn", "Progressive Sword" -> "ProgSwrd"); the rest is cut at 8. */
static void short_name(const char *full, char *out, size_t cap)
{
    char words[8][32];
    int nw = 0;
    for (const char *p = full; *p && nw < 8;) {
        while (*p && !isalnum((unsigned char)*p)) p++;
        if (!*p) break;
        size_t k = 0;
        while (*p && isalnum((unsigned char)*p)) { if (k + 1 < sizeof words[0]) words[nw][k++] = *p; p++; }
        words[nw][k] = 0;
        if (nw > 0 || k) {
            if (islower((unsigned char)words[nw][0]) && nw) words[nw][0] = (char)toupper((unsigned char)words[nw][0]);
            nw++;
        }
    }
    size_t total = 0;
    for (int i = 0; i < nw; i++) total += strlen(words[i]);
    if (total > 8)   /* the later words lose their vowels ("Potion" -> "Ptn"), as the game's "W.Ptn" */
        for (int i = 1; i < nw; i++) {
            char *wd = words[i];
            size_t k = 1;
            for (size_t j = 1; wd[j]; j++) if (!strchr("aeiouAEIOU", wd[j])) wd[k++] = wd[j];
            wd[k] = 0;
        }
    total = 0;
    for (int i = 1; i < nw; i++) total += strlen(words[i]);
    if (nw && strlen(words[0]) + total > 8) {   /* then the first word is cut to fit, keeping at least 3 letters */
        const size_t keep = total < 5 ? 8 - total : 3;
        if (strlen(words[0]) > keep) words[0][keep] = 0;
    }
    size_t n = 0;
    for (int i = 0; i < nw && n + 1 < cap && n < 8; i++)
        for (const char *q = words[i]; *q && n + 1 < cap && n < 8; q++) out[n++] = *q;
    out[n] = 0;
    if (!n) snprintf(out, cap, "Item");
}

static uint32_t name_offset(int slot) { return 0x27u * 0x8000u + (0xE200u - 0x8000u) + (kStandIn[slot] & 0xFFu) * 16u; }

static void encode_name(const char *text, uint8_t out[8])
{
    int n = 0;
    for (const char *p = text; *p && n < 8; p++) {
        const unsigned char c = (unsigned char)*p;
        if (c >= 'A' && c <= 'Z') out[n++] = (uint8_t)(0xC1 + c - 'A');
        else if (c >= 'a' && c <= 'z') out[n++] = (uint8_t)(0x81 + c - 'a');
        else if (c >= '0' && c <= '9') out[n++] = (uint8_t)c;
    }
    while (n < 8) out[n++] = 0;
}

/* The names go into the cart image through the engine's guarded image edit, at the next frame boundary (a hook
 * is not a quiescent point): the message that shows the name starts later than that. While a name differs from
 * the ROM, the few native bodies that depend on the whole image run on the interpreter (exact, a little slower);
 * the names go back once the message has closed, and the image is the player's ROM again. */
static void queue_name(int slot, const char *text)
{
    snprintf(s_name_pending[slot], sizeof s_name_pending[slot], "%s", text);
    s_name_pending_any = 1;
}

static int commit_names(int restore)
{
    if (!g_snes || !g_snes->cart || !g_snes->cart->rom) return 0;
    Cart *cart = g_snes->cart;
    SnesImageEdit edit;
    if (!snes_image_edit_begin(&edit, cart->rom, cart->romImageSize, "archipelago item names")) return 0;
    for (int i = 0; i < kNameSlots; i++) {
        const uint32_t off = name_offset(i);
        if (off + 8 > edit.size) continue;
        if (restore) memcpy(edit.data + off, s_name_orig[i], 8);
        else if (s_name_pending[i][0]) encode_name(s_name_pending[i], edit.data + off);
    }
    const int ok = snes_image_edit_commit(&edit);
    snes_image_edit_cancel(&edit);
    return ok;
}

static void names_frame(void)
{
    if (s_name_pending_any) {
        if (commit_names(0)) s_name_dirty = 1;
        memset(s_name_pending, 0, sizeof s_name_pending);
        s_name_pending_any = 0;
        s_name_quiet = 0;
        return;
    }
    if (!s_name_dirty) return;
    s_name_quiet = g_ram[0x0E28] ? 0 : s_name_quiet + 1;   /* $0E28: a message window is open */
    if (s_name_quiet >= 30 && commit_names(1)) { s_name_dirty = 0; fprintf(stderr, "[ap] item names back to the ROM's\n"); }
}

static void any_item_name(int64_t item, int player, char *out, size_t cap);

/* The word the container shows for location i (quantity 0: shown, never given). 0: the room has no item there
 * (not one of its locations): the container keeps its own. */
static int name_slot_of(int i)
{
    if (s_locs[i].kind != kKindFish) return kNameChest;
    switch (s_locs[i].key) { case 0x07: return kNameFish7; case 0x08: return kNameFish8; case 0x09: return kNameFish9; default: return kNameFishB; }
}

/* The name the stand-in shows for location i: the foreign item's, shortened. */
static void foreign_short_name(int i, char *shown, size_t cap)
{
    BofApNetItem it;
    char full[96];
    if (!BofApNetScout(s_locs[i].id, &it)) { snprintf(shown, cap, "APItem"); return; }
    any_item_name(it.item, it.player, full, sizeof full);    /* gold ("150 Gold" -> 150Gold), or another game's */
    short_name(full, shown, cap);
}

/* The word location i's container shows (quantity 0: shown, never given); queue_names: also queue the stand-in's
 * name (at the moment the container opens). 0: not one of the room's locations, so the container keeps its own. */
static int placeholder(int i, uint16_t *word, int queue_names)
{
    if (!in_room(i)) return 0;
    BofApNetItem it;
    const int slot = name_slot_of(i);
    if (!BofApNetScout(s_locs[i].id, &it)) {
        if (queue_names) queue_name(slot, "APItem");
        *word = (uint16_t)(kStandIn[slot] & 0xF0FF);
        return 1;
    }
    if (it.player == BofApNetSlot() && it.item >= kIdBase && it.item < kIdBase + 0x10000 && !BofRandoIsGold((uint16_t)(it.item - kIdBase))) {
        *word = (uint16_t)((it.item - kIdBase) & 0xF0FF);   /* one of ours: the game names it itself */
        return 1;
    }
    if (queue_names) {
        char shown[16];
        foreign_short_name(i, shown, sizeof shown);
        queue_name(slot, shown);
    }
    *word = (uint16_t)(kStandIn[slot] & 0xF0FF);
    return 1;
}

int BofApChestWord(unsigned chest_x, uint16_t *word)
{
    if (!s_active) return 0;
    const int i = s_chest_index[chest_x & 0xFFF] - 1;
    return i >= 0 && placeholder(i, word, 1);
}

int BofApHiddenWord(unsigned hidden_flag, uint16_t *word)
{
    if (!s_active) return 0;
    const int i = s_hidden_index[hidden_flag & 0xFF] - 1;
    return i >= 0 && placeholder(i, word, 1);
}

uint32 BofApGiveSkip(CpuState *cpu, uint32 pc24)
{
    (void)cpu;
    if (!s_active || (g_ram[1] & 0x0F) != 0) return 0;
    /* a fishing stand-in being caught: its name now, before the catch message */
    const uint16_t w = (uint16_t)(g_ram[0] | g_ram[1] << 8);
    for (int slot = kNameFish7; slot < kNameSlots; slot++)
        if ((w & 0xF0FF) == (kStandIn[slot] & 0xF0FF))
            for (int i = 0; i < s_n; i++)
                if (s_locs[i].kind == kKindFish && name_slot_of(i) == slot && in_room(i)) {
                    char shown[16];
                    BofApNetItem it;
                    if (BofApNetScout(s_locs[i].id, &it) && it.player == BofApNetSlot() && it.item >= kIdBase && it.item < kIdBase + 0x10000 &&
                        !BofRandoIsGold((uint16_t)(it.item - kIdBase))) break;
                    foreign_short_name(i, shown, sizeof shown);
                    queue_name(slot, shown);
                    break;
                }
    return (pc24 & 0xFF0000u) | ((pc24 & 0xFFFF) == 0xEAABu ? 0xEAB8u : 0xEA7Bu);   /* CLC; RTL */
}

static void apply_fish_operands(void)
{
    for (int i = 0; i < s_n; i++)
        if (s_locs[i].kind == kKindFish) {
            uint16_t w;
            if (placeholder(i, &w, 0)) snes_mod_operand_set(s_locs[i].pc24, w);
            else snes_mod_operand_clear(s_locs[i].pc24);
        }
}

static int flag_set(const ApLoc *l)
{
    const unsigned base = l->kind == kKindChest ? 0x5400u : l->kind == kKindHidden ? 0x54D0u : 0x5480u;
    return (g_ram[base + l->key / 8] >> (l->key % 8)) & 1;
}

static void scan_checks(void)
{
    int64_t ids[64];
    int n = 0;
    for (int i = 0; i < s_n && n < 64; i++) {
        if (s_sent[i] || !flag_set(&s_locs[i])) continue;
        if (BofApNetLocationInRoom(s_locs[i].id) < 0) continue;   /* wait for the room's list */
        s_sent[i] = 1;
        if (!in_room(i)) continue;
        ids[n++] = s_locs[i].id;
        BofApNetItem it;
        if (!s_quiet_scan && BofApNetScout(s_locs[i].id, &it) && it.player != BofApNetSlot() && BofApNetSlot()) {
            char item[96], who[64];
            any_item_name(it.item, it.player, item, sizeof item);
            if (!BofApNetPlayerName(it.player, who, sizeof who)) snprintf(who, sizeof who, "player %d", it.player);
            toast("Sent \x01%s\x03 to \x02%s", item, who);
        }
    }
    if (BofApNetLocationInRoom(kIdBase) >= 0 || s_n == 0) s_quiet_scan = 0;   /* the room's list was there */
    if (n) {
        BofApNetCheckLocations(ids, n);
        fprintf(stderr, "[ap] %d location(s) checked\n", n);
    }
}

/* ---------------------------------------------------------------- delivery */

static int player_has_control(void)
{
    static int last_map = -1, still;
    const int map = g_ram[0x0C8E] | g_ram[0x0C8F] << 8;
    const int free_now = BofStatsInGame() && g_ram[0x0101] == 2 && !g_ram[0x0C89] && !(g_ram[0x0088] & 0x80) &&
                         !g_ram[0x0C8A] && BofHudPictureVisible();
    if (!free_now || map != last_map) { still = 0; last_map = map; return 0; }
    return ++still >= 30;
}

static int bag_last_slot(void)
{
    if ((g_ram[0x5480] & 1) || snes_mod_hook_is_armed(0x80DBDAu)) return 0x3E;   /* event flag 0, or Full bag */
    return 0x2F;
}

/* 1 when given, 0 when the bag is full. */
static int give(uint16_t word)
{
    const uint8_t *rom = g_snes->cart->rom;
    if (BofRandoIsGold(word)) {
        const uint32_t rec = 0x27u * 0x8000u + (0xF200u - 0x8000u) + (word & 0xFF) * 14u;
        const uint32_t add = rom[rec + 9] | rom[rec + 10] << 8;
        uint32_t g = g_ram[0x5020] | g_ram[0x5021] << 8 | (uint32_t)g_ram[0x5022] << 16;
        g = g + add > 999999u ? 999999u : g + add;
        g_ram[0x5020] = (uint8_t)g; g_ram[0x5021] = (uint8_t)(g >> 8); g_ram[0x5022] = (uint8_t)(g >> 16);
        return 1;
    }
    const int last = bag_last_slot();
    /* $80:DAD8: a stack of the same item (category 0, id below $20) with room */
    if (((word >> 12) & 3) == 0 && (word & 0x7F) < 0x20)
        for (int s = 0; s <= last; s++) {
            const unsigned a = 0x5140u + 2u * (unsigned)s;
            const uint16_t have = (uint16_t)(g_ram[a] | g_ram[a + 1] << 8);
            if (!(have & 0x0F00) || (have & 0x307F) != (word & 0x307F)) continue;
            if (((have >> 8) & 0x0F) + 1 >= 10) continue;
            g_ram[a + 1] = (uint8_t)(g_ram[a + 1] + 1);
            return 1;
        }
    /* $80:DABF: the first empty slot */
    for (int s = 0; s <= last; s++) {
        const unsigned a = 0x5140u + 2u * (unsigned)s;
        if (g_ram[a + 1] & 0x0F) continue;
        const uint16_t w = (uint16_t)((word & 0xF0FF) | 0x0100);
        g_ram[a] = (uint8_t)w; g_ram[a + 1] = (uint8_t)(w >> 8);
        return 1;
    }
    return 0;
}

static int event_flag(int n) { return (g_ram[0x5480 + n / 8] >> (n & 7)) & 1; }

static int bag_holds(uint16_t word)
{
    for (int s = 0; s <= 0x3E; s++) {
        const uint16_t have = (uint16_t)(g_ram[0x5140 + 2 * s] | g_ram[0x5141 + 2 * s] << 8);
        if ((have & 0x0F00) && (have & 0x30FF) == (word & 0x30FF)) return 1;
    }
    return 0;
}

static int key_index(uint16_t word)
{
    for (int i = 0; i < kKeyItemCount; i++) if (kKeyItems[i].word == ((word & 0x30FF) | 0x0100)) return i;
    return -1;
}

/* The key items kept aside whose story point has come: into the bag, one a frame (a full bag waits). */
static int release_held(void)
{
    static uint32_t full_until;
    for (int i = 0; i < kKeyItemCount; i++) {
        if (!(s_held >> i & 1) || kKeyItems[i].flag < 0 || !event_flag(kKeyItems[i].flag)) continue;
        char name[96];
        any_item_name(kIdBase + kKeyItems[i].word, BofApNetSlot(), name, sizeof name);
        if (!give(kKeyItems[i].word)) {
            if ((uint32_t)snes_frame_counter >= full_until) { toast("Bag full: make room for the \x01%s", name); full_until = (uint32_t)snes_frame_counter + 600; }
            return 1;
        }
        s_held &= ~(1u << i);
        toast("\x01%s\x03 is in your bag now", name);
        fprintf(stderr, "[ap] released held key item %04X %s (flag %02X)\n", kKeyItems[i].word, name, kKeyItems[i].flag);
        return 1;
    }
    return 0;
}

/* The SkyKey taken after Zog ($85:F1CB-F1EC) while the weather was never restored (flag $B2, set only by the SkyKey
 * at the Spyre's machine, $85:A2D2): given back once, so the Spring pond stays reachable. 0xBE: the SkyKey was
 * obtained; 0xD7: Zog defeated. */
static void skykey_guard(void)
{
    if (!event_flag(0xD7) || event_flag(0xB2) || !event_flag(0xBE) || bag_holds(0x016C)) return;
    if (give(0x016C)) toast("The \x01SkyKey\x03 is back: restore the weather at the Spyre to reach the Spring pond");
}

static void deliver(void)
{
    static uint32_t next_frame;
    static int full_told = -1;
    if ((uint32_t)snes_frame_counter < next_frame) return;
    if (!player_has_control()) return;
    if (snes_frame_counter % 60 == 0) skykey_guard();
    if (s_held && release_held()) { next_frame = (uint32_t)snes_frame_counter + 20; return; }
    if (s_index >= BofApNetReceivedCount()) return;
    BofApNetItem it;
    if (!BofApNetReceived(s_index, &it)) return;
    if (it.item < kIdBase || it.item >= kIdBase + 0x10000) {
        fprintf(stderr, "[ap] item %lld is not one of this game's; skipped\n", (long long)it.item);
        s_index++;
        return;
    }
    const uint16_t word = (uint16_t)(it.item - kIdBase);
    const int k = key_index(word);
    if (k >= 0 && kKeyItems[k].flag >= 0 && !event_flag(kKeyItems[k].flag)) {   /* too early: kept aside */
        char name[96], who[64];
        any_item_name(it.item, BofApNetSlot(), name, sizeof name);
        s_held |= 1u << k;
        if (it.player && it.player != BofApNetSlot() && BofApNetPlayerName(it.player, who, sizeof who))
            toast("Got \x01%s\x03 from \x02%s\x03: it joins your bag %s", name, who, kKeyItems[k].when);
        else toast("Got \x01%s\x03: it joins your bag %s", name, kKeyItems[k].when);
        fprintf(stderr, "[ap] delivered #%d %04X %s: held until flag %02X\n", s_index, word, name, kKeyItems[k].flag);
        s_index++;
        next_frame = (uint32_t)snes_frame_counter + 20;
        return;
    }
    if (!give(word)) {
        if (full_told != s_index) { toast("Bag full: make room for the next item"); full_told = s_index; }
        next_frame = (uint32_t)snes_frame_counter + 120;
        return;
    }
    char name[96], who[64];
    any_item_name(it.item, BofApNetSlot(), name, sizeof name);
    if (it.player && it.player != BofApNetSlot() && BofApNetPlayerName(it.player, who, sizeof who)) toast("Got \x01%s\x03 from \x02%s", name, who);
    else toast("Got \x01%s", name);
    fprintf(stderr, "[ap] delivered #%d %04X %s\n", s_index, word, name);
    s_index++;
    next_frame = (uint32_t)snes_frame_counter + 20;
}

/* ---------------------------------------------------------------- DeathLink */

/* Out: a battle that ends with the whole party down sends one Bounce (not when it was a DeathLink that felled
 * them). In: the party falls in battle. In the field nothing in the game can fall, so a DeathLink waits for the
 * next battle (the HUD says so) and strikes once the battle has been running for a second: every party battler in
 * play ($1000 + n * $80, +$00 = 3) gets 0 HP (+$4E) and the fallen bit (+$49 bit 7), the state the game's own
 * damage leaves, and the game ends the battle as a loss its own way (back to the last dragon shrine, half the
 * carried gold, as any wipe). Nothing touches a save or the field state. */
static int s_death_pending, s_death_struck, s_battle_frames;
static char s_death_from[64];

static void deathlink_frame(void)
{
    char source[64], cause[160];
    if (BofApNetTakeDeath(source, sizeof source, cause, sizeof cause)) {
        if (!s_death_pending) {
            s_death_pending = 1;
            snprintf(s_death_from, sizeof s_death_from, "%s", source);
            if (g_ram[0x0088] & 0x80) toast("\x04" "DeathLink\x03 from \x02%s", source);
            else toast("\x04" "DeathLink\x03 from \x02%s\x03: your party falls in the next battle", source);
            fprintf(stderr, "[ap] DeathLink received from %s (%s)\n", source, cause);
        }
    }
    const int battle = (g_ram[0x0088] & 0x80) != 0;
    s_battle_frames = battle ? s_battle_frames + 1 : 0;
    if (!s_death_pending || !battle || s_battle_frames < 60 || !BofApNetDeathLink()) {
        if (!BofApNetDeathLink()) s_death_pending = 0;
        return;
    }
    int n = 0;
    for (int i = 0; i < 11; i++) {
        const unsigned b = 0x1000u + (unsigned)i * 0x80u;
        if (g_ram[b] != 3) continue;
        g_ram[b + 0x4E] = 0; g_ram[b + 0x4F] = 0;
        g_ram[b + 0x49] |= 0x80;
        n++;
    }
    if (!n) return;
    s_death_pending = 0;
    s_death_struck = 1;
    fprintf(stderr, "[ap] DeathLink: %d party battler(s) fell at frame %d\n", n, snes_frame_counter);
}

static void deathlink_battle_end(int outcome)
{
    if (outcome != kBofOutcome_Wiped) { s_death_struck = 0; return; }
    if (s_death_struck) { s_death_struck = 0; return; }   /* our fall came from someone else's: no echo */
    if (!BofApNetDeathLink()) return;
    char cause[160];
    snprintf(cause, sizeof cause, "%s's party fell in battle", s_cfg.slot);
    BofApNetSendDeath(cause);
    toast("\x04" "DeathLink\x03 sent: your party fell");
}

static int deathlink_get(void *ud) { (void)ud; return BofApNetDeathLink(); }

/* archipelago.ini keeps the choice for the next start: the DeathLink line is replaced (or added) in place. */
static void save_deathlink(int on)
{
    char path[1024];
    if (!snesrecomp_exe_dir_path("archipelago.ini", path, sizeof path)) return;
    FILE *f = fopen(path, "rb");
    char *buf = NULL;
    size_t n = 0;
    if (f) {
        fseek(f, 0, SEEK_END);
        const long len = ftell(f);
        fseek(f, 0, SEEK_SET);
        buf = (char *)calloc((size_t)(len > 0 ? len : 0) + 1, 1);
        if (buf) n = fread(buf, 1, (size_t)(len > 0 ? len : 0), f);
        fclose(f);
    }
    FILE *o = fopen(path, "wb");
    if (!o) { free(buf); return; }
    int in_section = 0, written = 0, saw_section = 0;
    for (char *line = buf; line && line < buf + n;) {
        char *end = strchr(line, '\n');
        const size_t len = end ? (size_t)(end - line) : strlen(line);
        char copy[1024];
        snprintf(copy, sizeof copy, "%.*s", (int)(len < sizeof copy - 1 ? len : sizeof copy - 1), line);
        copy[strcspn(copy, "\r")] = 0;
        if (copy[0] == '[') {
            if (in_section && !written) { fprintf(o, "DeathLink=%s\r\n", on ? "on" : "off"); written = 1; }
            in_section = !strncmp(copy, "[Archipelago]", 13);
            saw_section |= in_section;
        }
        char key[64] = "";
        sscanf(copy, " %63[^= ]", key);
        if (in_section && !strcmp(key, "DeathLink")) { if (!written) fprintf(o, "DeathLink=%s\r\n", on ? "on" : "off"); written = 1; }
        else fprintf(o, "%s\r\n", copy);
        line = end ? end + 1 : buf + n;
    }
    if (!saw_section) fprintf(o, "[Archipelago]\r\n");
    if (!written) fprintf(o, "DeathLink=%s\r\n", on ? "on" : "off");
    fclose(o);
    free(buf);
}

static void deathlink_set(void *ud, int v)
{
    (void)ud;
    BofApNetSetDeathLink(v);
    save_deathlink(v);
    toast("\x04" "DeathLink\x03 %s", v ? "on" : "off");
}

/* ---------------------------------------------------------------- the index with the save */

static int root_path(const char *file, char *out, size_t cap)
{
    char rel[400];
    snprintf(rel, sizeof rel, "%s/%s", s_root, file);
    return snesrecomp_exe_dir_path(rel, out, cap);
}

static void slot_write(int slot)
{
    char name[32], path[1024];
    snprintf(name, sizeof name, "slot%d.ap.json", slot);
    if (!root_path(name, path, sizeof path)) return;
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "{\"received_index\": %d, \"goal\": %s, \"held_key_items\": %u}\n", s_index, s_goal ? "true" : "false",
            (unsigned)s_held);
    fclose(f);
}

static void slot_read(int slot)
{
    char name[32], path[1024], buf[256] = "";
    snprintf(name, sizeof name, "slot%d.ap.json", slot);
    s_index = 0;
    s_held = 0;
    if (!root_path(name, path, sizeof path)) return;
    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "[ap] no %s: this save has had no items yet\n", name); return; }
    const size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = 0;
    const char *p = strstr(buf, "\"received_index\"");
    if (p && (p = strchr(p, ':'))) s_index = atoi(p + 1);
    if (strstr(buf, "\"goal\": true")) s_goal = 1;
    if ((p = strstr(buf, "\"held_key_items\"")) && (p = strchr(p, ':'))) s_held = (uint32_t)strtoul(p + 1, NULL, 10);
    fprintf(stderr, "[ap] %s: received index %d, key items held back %X\n", name, s_index, (unsigned)s_held);
}

static void on_event(const BofEvent *ev)
{
    if (!s_active) return;
    switch (ev->kind) {
    case kBofEv_GameStarted: if (ev->a == 1) { s_index = 0; s_held = 0; memset(s_sent, 0, sizeof s_sent); s_quiet_scan = 1; } break;
    case kBofEv_SlotLoaded:  slot_read(ev->a); memset(s_sent, 0, sizeof s_sent); s_quiet_scan = 1; break;
    case kBofEv_SlotSaved:   slot_write(ev->a); break;
    case kBofEv_TimelineJump: memset(s_sent, 0, sizeof s_sent); s_quiet_scan = 1; break;
    case kBofEv_BattleEnd:
        deathlink_battle_end(ev->b);
        if (ev->a == s_goal_script && ev->b == kBofOutcome_Won && !s_goal) {
            s_goal = 1;
            BofApNetGoal();
            toast("Goal complete");
        }
        break;
    default: break;
    }
}

/* The chunk at the end of a save state: "BAP2" index goal held "BAPE"; states made before key items were shuffled carry
 * "BAPS" index goal "BAPE" (nothing held back). */
enum { kStateMagic = 0x53504142u /* "BAPS" */, kStateMagic2 = 0x32504142u /* "BAP2" */, kStateEnd = 0x45504142u /* "BAPE" */ };

void BofApStateSave(struct SaveLoadInfo *sli)
{
    if (!s_active || RtlIsRollbackSave()) return;
    uint32_t chunk[5] = { kStateMagic2, (uint32_t)s_index, (uint32_t)s_goal, s_held, kStateEnd };
    sli->func(sli, chunk, sizeof chunk);
}

void BofApStateLoad(struct SaveLoadInfo *sli)
{
    const size_t left = RtlStateBytesRemaining(sli);
    if (left == SIZE_MAX || left < 16) return;   /* a state without the chunk: keep the index */
    uint32_t head = 0;
    if (!sli->peek || !sli->peek(sli, 0, &head, sizeof head) || (head != kStateMagic && head != kStateMagic2)) return;
    const size_t words = head == kStateMagic2 ? 5 : 4;
    if (left < words * 4) return;
    uint32_t chunk[5] = { 0 };
    sli->func(sli, chunk, words * 4);
    if (chunk[words - 1] != kStateEnd) { RtlStateStreamFail(sli); return; }
    if (!RtlIsRollbackLoad() && s_active) {
        s_index = (int)chunk[1];
        s_goal = (int)chunk[2] || s_goal;
        s_held = words == 5 ? chunk[3] : 0;
        fprintf(stderr, "[ap] state loaded: received index %d, key items held back %X\n", s_index, (unsigned)s_held);
    }
}

size_t BofApStateTail(const void *data, size_t size)
{
    if (!data || size < 16) return 0;
    uint32_t chunk[5];
    if (size >= 20) {
        memcpy(chunk, (const uint8_t *)data + size - 20, 20);
        if (chunk[0] == kStateMagic2 && chunk[4] == kStateEnd) return 20;
    }
    memcpy(chunk, (const uint8_t *)data + size - 16, 16);
    return chunk[0] == kStateMagic && chunk[3] == kStateEnd ? 16 : 0;
}

/* ---------------------------------------------------------------- start */

static void sanitize(const char *in, char *out, size_t cap)
{
    size_t n = 0;
    for (; *in && n + 1 < cap; in++) out[n++] = (isalnum((unsigned char)*in) || *in == '-' || *in == '_') ? *in : '_';
    out[n] = 0;
}

static void make_dirs(const char *rel)
{
    char partial[400], path[1024];
    for (size_t i = 0; rel[i]; i++)
        if (rel[i] == '/') {
            snprintf(partial, sizeof partial, "%.*s", (int)i, rel);
            if (snesrecomp_exe_dir_path(partial, path, sizeof path)) MkDir(path);
        }
    if (snesrecomp_exe_dir_path(rel, path, sizeof path)) MkDir(path);
}

static void load_uuid(char *out, size_t cap)
{
    char path[1024];
    make_dirs("saves/ap");
    if (snesrecomp_exe_dir_path("saves/ap/uuid.txt", path, sizeof path)) {
        FILE *f = fopen(path, "rb");
        if (f) {
            if (fgets(out, (int)cap, f)) { out[strcspn(out, "\r\n")] = 0; fclose(f); if (out[0]) return; }
            else fclose(f);
        }
        srand((unsigned)time(NULL) ^ (unsigned)GetCurrentProcessId());
        snprintf(out, cap, "%08x%08x%08x%08x", rand() << 16 ^ rand(), rand() << 16 ^ rand(), rand() << 16 ^ rand(), rand() << 16 ^ rand());
        if ((f = fopen(path, "wb"))) { fprintf(f, "%s\n", out); fclose(f); }
    }
}

void BofApApply(void)
{
    static int applied;
    if (applied) return;
    applied = 1;
    if (!BofApEnabled()) return;
    if (!g_snes || !g_snes->cart || !g_snes->cart->rom) { fprintf(stderr, "[ap] no ROM image yet; Archipelago off\n"); return; }
    static BofRandoLoc locs[kBofRandoMaxLocs];
    const int n = BofRandoLocate(g_snes->cart->rom, g_snes->cart->romImageSize, locs, kBofRandoMaxLocs);
    if (n <= 0) { fprintf(stderr, "[ap] the chest tables are not where the USA ROM has them; Archipelago off\n"); return; }
    const BofRandoOptions all = { 1, 1, 1, 0 };   /* hidden, fishing, traps */
    static int64_t ids[kBofRandoMaxLocs];
    s_n = 0;
    for (int i = 0; i < n; i++) {
        if (!BofRandoEligible(&locs[i], &all) && !BofRandoIsApKeyLocation(&locs[i])) continue;
        ApLoc *l = &s_locs[s_n];
        l->kind = locs[i].kind == kBofLocChest ? kKindChest : locs[i].kind == kBofLocHidden ? kKindHidden : kKindFish;
        l->key = locs[i].flag;
        l->vanilla = locs[i].vanilla;
        l->pc24 = locs[i].pc24;
        l->id = kIdBase + ((int64_t)l->kind << 12) + l->key;
        l->default_in = !BofRandoIsApKeyLocation(&locs[i]);
        if (l->kind == kKindChest) { l->chest_x = (locs[i].off - 4 - 0x52000u) & 0xFFF; s_chest_index[l->chest_x] = (int16_t)(s_n + 1); }
        if (l->kind == kKindHidden) s_hidden_index[l->key & 0xFF] = (int16_t)(s_n + 1);
        ids[s_n] = l->id;
        s_n++;
    }
    BofApNetSetScoutList(ids, s_n);
    for (int i = 0; i < kNameSlots; i++) {
        const uint32_t off = name_offset(i);
        if (off + 8 <= g_snes->cart->romImageSize) memcpy(s_name_orig[i], g_snes->cart->rom + off, 8);
    }

    BofApNetConfig nc;
    memset(&nc, 0, sizeof nc);
    snprintf(nc.host, sizeof nc.host, "%s", s_cfg.host);
    nc.port = s_cfg.port;
    snprintf(nc.slot, sizeof nc.slot, "%s", s_cfg.slot);
    snprintf(nc.password, sizeof nc.password, "%s", s_cfg.password);
    snprintf(nc.game, sizeof nc.game, "%s", kGame);
    nc.version[0] = 0; nc.version[1] = 6; nc.version[2] = 8;
    nc.deathlink = s_cfg.deathlink;
    load_uuid(nc.uuid, sizeof nc.uuid);
    BofApNetStart(&nc);
    SecureZeroMemory(s_cfg.password, sizeof s_cfg.password);
    SecureZeroMemory(nc.password, sizeof nc.password);

    /* The save folder belongs to the room: wait briefly for its seed name, else use the last one seen. */
    char seed[96] = "", slot[64], last_path[1024], cache[64];
    sanitize(s_cfg.slot, slot, sizeof slot);
    snprintf(cache, sizeof cache, "saves/ap/last-%s.txt", slot);
    if (BofApNetWaitRoom(5000, seed, sizeof seed) && seed[0]) {
        if (snesrecomp_exe_dir_path(cache, last_path, sizeof last_path)) { FILE *f = fopen(last_path, "wb"); if (f) { fprintf(f, "%s\n", seed); fclose(f); } }
    } else if (snesrecomp_exe_dir_path(cache, last_path, sizeof last_path)) {
        FILE *f = fopen(last_path, "rb");
        if (f) { if (fgets(seed, sizeof seed, f)) seed[strcspn(seed, "\r\n")] = 0; fclose(f); }
        fprintf(stderr, "[ap] no answer from the server yet; using %s\n", seed[0] ? seed : "an offline folder");
    }
    char sseed[96];
    sanitize(seed[0] ? seed : "offline", sseed, sizeof sseed);
    snprintf(s_root, sizeof s_root, "saves/ap/%s-%s", sseed, slot);
    s_active = 1;
    static const uint32 kHooks[] = { 0x87940Fu, 0x87A2B1u, 0x94EAABu, 0x94EA6Cu };
    for (size_t i = 0; i < sizeof kHooks / sizeof kHooks[0]; i++)
        if (!snes_mod_hook_arm(kHooks[i], true)) { fprintf(stderr, "[ap] no mod_hook at $%06X in this build; Archipelago off\n", (unsigned)kHooks[i]); s_active = 0; BofApNetStop(); return; }
    apply_fish_operands();
    fprintf(stderr, "[ap] %d locations; saves in %s\n", s_n, s_root);
}

static void status_text(void *ud, int value, char *out, size_t cap)
{
    (void)ud; (void)value;
    char s[160];
    BofApNetStatus(s, sizeof s);
    for (char *p = s; *p; p++) *p = (char)toupper((unsigned char)*p);
    snprintf(out, cap, "%.40s", s);
}
static int zero_get(void *ud) { (void)ud; return 0; }

void BofApOnMachineReady(void)
{
    if (!s_active) return;
    static const uint32 kHooks[] = { 0x87940Fu, 0x87A2B1u, 0x94EAABu, 0x94EA6Cu };
    for (size_t i = 0; i < sizeof kHooks / sizeof kHooks[0]; i++)
        if (!snes_mod_hook_arm(kHooks[i], true)) fprintf(stderr, "[ap] no mod_hook at $%06X in this build\n", (unsigned)kHooks[i]);
    make_dirs(s_root);
    if (!RtlSetSaveBaseRoot(s_root)) fprintf(stderr, "[ap] could not use %s for saves\n", s_root);
    SnesRa_SetBlocked("Achievements are off in an Archipelago game");
    InitializeCriticalSection(&s_toast_lock);
    s_toast_ready = 1;
    snes_hud_register_draw(draw_toasts);
    BofStatsListen(on_event);

    SnesSettingItem it;
    memset(&it, 0, sizeof it);
    it.kind = kSnesSetting_Header;
    it.label = "ARCHIPELAGO";
    snes_settings_menu_add(&it);
    memset(&it, 0, sizeof it);
    it.kind = kSnesSetting_Info;
    it.label = "STATUS";
    it.get = zero_get;
    it.value_text = status_text;
    it.help = "The connection to the Archipelago room. Server, slot and password are set in the launcher.";
    snes_settings_menu_add(&it);
    memset(&it, 0, sizeof it);
    it.kind = kSnesSetting_Toggle;
    it.label = "DEATHLINK";
    it.get = deathlink_get;
    it.set = deathlink_set;
    it.help = "On: when your party falls in battle, everyone in the room with DeathLink falls too; when one of them falls, your party falls in battle (in the next one if you are not fighting).";
    snes_settings_menu_add(&it);
}

void BofApBeforeFrame(void)
{
    if (!s_active) return;
    static int last_state = -1;
    char st[160];
    const int state = BofApNetStatus(st, sizeof st);
    if (state != last_state) {
        if (last_state == kBofApNet_Connected && state == kBofApNet_Connecting) toast("Archipelago: connection lost, reconnecting");
        else if (state == kBofApNet_Connected || state == kBofApNet_Refused) toast("Archipelago: %s", st);
        last_state = state;
    }
    if (state != kBofApNet_Connected) s_scouts_applied = 0;
    if (!s_scouts_applied && state == kBofApNet_Connected) {
        static int dl_told = -1;
        const int room_dl = BofApNetSlotDeathLink();   /* the room's death_link option decides at each connect */
        if (room_dl >= 0 && room_dl != BofApNetDeathLink()) BofApNetSetDeathLink(room_dl);
        if (BofApNetDeathLink() != dl_told) { dl_told = BofApNetDeathLink(); if (dl_told) toast("\x04" "DeathLink\x03 is on"); }
        BofApNetItem it;
        int any = 0;
        for (int i = 0; i < s_n && !any; i++) if (in_room(i) && BofApNetScout(s_locs[i].id, &it)) any = 1;
        if (any) { apply_fish_operands(); s_scouts_applied = 1; }
    }
    names_frame();
    if (!BofStatsInGame()) return;
    deathlink_frame();
    if (snes_frame_counter % 30 == 0) scan_checks();
    deliver();
}

void BofApOnShutdown(void)
{
    if (s_active) BofApNetStop();
}
