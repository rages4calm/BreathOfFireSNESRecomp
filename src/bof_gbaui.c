/* GBA battle UI and GBA portraits (battle_ui.txt, portraits.txt, gba_rom.txt, gba_colors.txt; launcher rows Battles >
 * GBA ROM, Battle UI, Portraits and GBA colours; in-game BATTLE UI, GBA COLOURS and PORTRAITS). Portraits: see the
 * section of that name below.
 *
 * Optional, off by default: the party's status panels from the Game Boy Advance release of Breath of Fire, drawn
 * by the HUD layer (snes_hud.h) over the battle screen's bottom strip. The art is read at start-up from the
 * player's OWN Breath of Fire (USA) GBA ROM, verified by size, header game code ABFE, SHA-256 and the battle
 * loader's literal pool, and kept in memory only (under 8 KB): nothing of either ROM is written to disk, and none
 * of it ships with the game. With no ROM, a wrong one or the option on SNES, nothing here draws and the game looks
 * exactly as before. Display only: nothing writes guest memory, so saves, replays, netplay, achievements and
 * Archipelago are untouched, and the SNES controls and menus are the game's own.
 *
 * GBA side (USA ROM offsets; asset locations worked out with Normmatt's GBA disassembly as a research reference):
 *   HUD parts  0x2D4CE4, 64 4bpp tiles, palette 0x2D4CC4: frame, "HP"/"AP" labels, gold digits, bar segments.
 *   portraits  0x240268, 16x32 each (2 tiles x 4 rows of 0x400 bytes, id*64 into a row), palettes 0x1505A8 + 32*id.
 *   One panel is 7x4 tiles (art 52x29): portrait at its left under a gold frame, "HP" + 3 digit cells over a
 *   32-pixel red bar (tiles 32 + lit pixels), "AP" + 3 digit cells over a green one (41 + lit pixels). Digits:
 *   tiles 5-13 are 1-9, 14 is 0, 15 blank; the AP set is the same at 21-31. A defeated member's portrait palette
 *   is halved, as on the GBA.
 *
 * SNES side. The battle's bottom strip is BG2 alone (BG1 is turned off mid-frame; the strip has no sprites or
 * BG3), built in $7E:2000 and copied to VRAM. Its windows share one set of frame tiles ($101 corners, $102
 * horizontal and $100 vertical edges). A party member's box is 7x8 tiles at column 2 + 7k: while commands are
 * chosen only box 0 shows, holding the member being commanded ($0F2B, 0-3); while actions play, one box per
 * front-row member. The actor and command windows open over the boxes' upper rows. The panels replace the boxes:
 *   - a box is found by its bottom frame row with ':' cells two and one rows above it (the H: and A: lines);
 *   - every other window is found by tracing its frame from a top-left corner, and stays in front: panel pixels in
 *     its cells are not drawn;
 *   - box cells outside those windows are painted black (the strip's own colour), and each box's panel is drawn
 *     1:1 two rows below the bottom of the windows above it (picture rows 193-221), at x = 16 + 56k, the same
 *     columns as the boxes; in widescreen over the centred 4:3 battle.
 * Numbers are the live ones from the member blocks ($1000 + n*$A0: +$4C/+$4E HP max/now, +$50/+$52 AP, +$0E
 * character id = GBA portrait id, +$49 bit 7 defeated), so they count down with the game's own HP drain. A value
 * over 999 drops the label and uses its cell as a fourth digit; over 9999, five digits at a 6-pixel pitch.
 * Forms with no GBA face (a dragon or a fusion keeps the member's block) use the member's own portrait. */
#include "bof_gbaui.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#include <commdlg.h>
#ifdef _MSC_VER
#pragma comment(lib, "comdlg32.lib")
#endif
#endif

#include "common_rtl.h"
#include "host_paths.h"
#include "sha256.h"
#include "runner_input.h"
#include "snes_settings_menu.h"
#include "snes/ppu.h"
#include "bof_bagnames.h"
#include "bof_lang.h"
#include "bof_defx.h"
#include "bof_debalance.h"
#include "bof_definitive.h"

/* ---------------------------------------------------------------- the GBA ROM */

enum { kRomSize = 4194304 };
static const uint8_t kSha256[32] = {
    0x32, 0x89, 0xae, 0xc1, 0x93, 0x49, 0x7c, 0x86, 0xc3, 0xc7, 0x69, 0xb4, 0x2c, 0x10, 0x24, 0xa1,
    0xd4, 0x91, 0xd4, 0x8f, 0x15, 0xb9, 0x0f, 0xcb, 0x58, 0x91, 0x0d, 0xca, 0x0a, 0x79, 0x64, 0x7a,
};
enum {
    kHudTiles = 0x2D4CE4, kHudPal = 0x2D4CC4, kPortTiles = 0x240268, kPortPals = 0x1505A8,
    kPorts = 12, kPortRow = 0x400, kLiteralPool = 0x6B400,
    /* phase 3: the window set (BG tiles 64-85: gradient 65-70, arrows 71-73, frame 76-85), the window palette (BG 8),
     * the bold 8x8 font (BG tile 126 on), the thin 8x16 font, the 32x32 portraits and the highlight colour */
    kWinTiles = 0x2D4A04, kWinPal = 0x150BE8, kSmallFont = 0x22FA68, kLargeFont = 0x231668, kBigPorts = 0x241268,
    kHilitePal = 0x1511C8,
    /* the list icons: 39 tiles (icon 1 first), their palette, an icon number per item, weapon, armour and spell (the
     * ids are the SNES game's), and the pointers to the spells' descriptions */
    kIconTiles = 0x2D5524, kIconPal = 0x2D54E4, kIcons = 40, kItemIcons = 0x101062, kWeaponIcons = 0x100F74,
    kArmourIcons = 0x100FD4, kSpellIcons = 0x1011E2, kSpellDescs = 0x14ED6C, kSpells = 0x50, kDragonIcon = 17,
};

typedef enum { kGbaNotSet, kGbaOk, kGbaMissing, kGbaWrong, kGbaUnreadable } GbaStatus;
static GbaStatus s_status = kGbaNotSet;
static char s_path[1024];

/* The art, decoded: 4bpp tiles as colour indices, and palettes as ARGB (index 0 transparent). The GBA's own BGR555
 * values are kept too, so GBA colours (corrected or as on the GBA) can rebuild the ARGB at once (decode_palettes). */
static uint8_t s_hud[64][64];
static uint8_t s_port[kPorts][32][16];   /* id, row, column */
static uint32_t s_hud_rgb[16];
static uint32_t s_port_rgb[kPorts][16], s_port_dim[kPorts][16];
static uint8_t s_win[22][64];            /* window tiles 64-85 */
static uint8_t s_small[224][64];         /* bold font: GBA character code - 0x20 */
static uint8_t s_large[448][64];         /* thin font: two tiles a character, the bottom 32 tiles after the top */
static uint8_t s_big[kPorts][32][32];    /* 32x32 portraits */
static uint32_t s_win_rgb[16], s_hilite;
static uint8_t s_icon[kIcons][64], s_icon_of[4][0xA0];
static uint32_t s_icon_rgb[kIcons][64];
static uint16_t s_icon_555[16];
static uint8_t s_desc[kSpells][32];      /* GBA character codes */
static uint16_t s_hud_555[16], s_port_555[kPorts][16], s_win_555[16], s_hilite_555;

static void tile4(const uint8_t *src, uint8_t out[64])
{
    for (int i = 0; i < 64; i++) out[i] = (uint8_t)(i & 1 ? src[i / 2] >> 4 : src[i / 2] & 15);
}

static uint32_t rgb555(uint16_t c)
{
    const unsigned r = c & 31, g = (c >> 5) & 31, b = (c >> 10) & 31;
    return 0xFF000000u | ((r << 3 | r >> 2) << 16) | ((g << 3 | g >> 2) << 8) | (b << 3 | b >> 2);
}
/* GBA colours = Corrected: the GBA's LCD colour correction, the sRGB profile of libretro's "gba-color" shader
 * (slang-shaders, handheld/shaders/color/gba-color.slang; Pokefan531 and hunterk, public domain), with its default
 * Screen Darkness of 0. The GBA's palettes were made for its unlit screen, which shows them darker and less saturated
 * than a modern monitor does. Exactly as the shader: linearise with gamma 2.2, mix the channels with its GBA_sRGB
 * matrix (GLSL column-major, so each column is what one input channel adds to R, G, B), scale by its luminance 0.91,
 * clamp, and encode with 1/2.2. Applied once per palette colour when the palettes are decoded, never per pixel. */
static uint32_t rgb555_corrected(uint16_t c)
{
    const double in[3] = { (double)(c & 31) / 31.0, (double)((c >> 5) & 31) / 31.0, (double)((c >> 10) & 31) / 31.0 };
    static const double kMix[3][3] = {   /* out channel <- r, g, b */
        { 0.905, 0.195, -0.10 },
        { 0.10, 0.65, 0.25 },
        { 0.1575, 0.1425, 0.70 },
    };
    double lin[3];
    for (int i = 0; i < 3; i++) lin[i] = pow(in[i], 2.2);
    uint32_t out = 0xFF000000u;
    for (int o = 0; o < 3; o++) {
        double v = (kMix[o][0] * lin[0] + kMix[o][1] * lin[1] + kMix[o][2] * lin[2]) * 0.91;
        v = v < 0.0 ? 0.0 : v > 1.0 ? 1.0 : v;
        const unsigned b8 = (unsigned)(pow(v, 1.0 / 2.2) * 255.0 + 0.5);
        out |= (b8 > 255 ? 255u : b8) << (16 - 8 * o);
    }
    return out;
}
static uint16_t rd16le(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t rd32le(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

static FILE *open_utf8(const char *path)
{
#ifdef _WIN32
    wchar_t w[1024];
    if (MultiByteToWideChar(CP_UTF8, 0, path, -1, w, 1024) > 0) return _wfopen(w, L"rb");
    return NULL;
#else
    return fopen(path, "rb");
#endif
}

static int s_colors = 1;   /* GBA colours: 0 as on the GBA, 1 corrected (the default) */

/* The palettes as ARGB from the kept BGR555 values, as GBA colours says. Only the GBA art: the SNES picture never. */
static void decode_palettes(void)
{
    uint32_t (*const conv)(uint16_t) = s_colors ? rgb555_corrected : rgb555;
    for (int c = 0; c < 16; c++) s_hud_rgb[c] = conv(s_hud_555[c]);
    for (int id = 0; id < kPorts; id++)
        for (int c = 0; c < 16; c++) {
            const uint16_t v = s_port_555[id][c];
            s_port_rgb[id][c] = conv(v);
            s_port_dim[id][c] = conv((uint16_t)((v >> 1) & 0x3DEF));   /* the GBA's KO dimming */
        }
    for (int c = 0; c < 16; c++) s_win_rgb[c] = conv(s_win_555[c]);
    s_hilite = conv(s_hilite_555);
    for (int t = 0; t < kIcons; t++)
        for (int i = 0; i < 64; i++) s_icon_rgb[t][i] = s_icon[t][i] ? conv(s_icon_555[s_icon[t][i]]) : 0;
}

/* Checks the file and copies the art out of it. Nothing is kept but the decoded art. */
static GbaStatus load_rom(const char *path)
{
    if (!path || !path[0]) return kGbaNotSet;
    FILE *f = open_utf8(path);
    if (!f) return kGbaMissing;
    uint8_t *rom = (uint8_t *)malloc(kRomSize + 1);
    const size_t n = rom ? fread(rom, 1, kRomSize + 1, f) : 0;
    fclose(f);
    if (!rom) return kGbaUnreadable;
    GbaStatus st = kGbaOk;
    uint8_t digest[32];
    if (n != kRomSize || memcmp(rom + 0xAC, "ABFE", 4) != 0) st = kGbaWrong;
    else {
        sha256_compute(rom, kRomSize, digest);
        if (memcmp(digest, kSha256, 32) != 0) st = kGbaWrong;
        /* The battle loader's literal pool still names the HUD sets (a second guard on the offsets). */
        else if (rd32le(rom + kLiteralPool) != 0x082D4A04u || rd32le(rom + kLiteralPool + 8) != 0x082D5504u ||
                 rd32le(rom + kLiteralPool + 12) != 0x082D4CE4u) st = kGbaWrong;
    }
    if (st == kGbaOk) {
        for (int t = 0; t < 64; t++)
            for (int i = 0; i < 64; i++) {
                const uint8_t b = rom[kHudTiles + t * 32 + i / 2];
                s_hud[t][i] = (uint8_t)(i & 1 ? b >> 4 : b & 15);
            }
        for (int c = 0; c < 16; c++) s_hud_555[c] = rd16le(rom + kHudPal + 2 * c) & 0x7FFF;
        for (int id = 0; id < kPorts; id++) {
            for (int row = 0; row < 4; row++)
                for (int col = 0; col < 2; col++)
                    for (int i = 0; i < 64; i++) {
                        const uint8_t b = rom[kPortTiles + row * kPortRow + id * 64 + col * 32 + i / 2];
                        s_port[id][row * 8 + i / 8][col * 8 + i % 8] = (uint8_t)(i & 1 ? b >> 4 : b & 15);
                    }
            for (int c = 0; c < 16; c++) s_port_555[id][c] = rd16le(rom + kPortPals + 32 * id + 2 * c) & 0x7FFF;
            /* 32x32: a sheet 8 faces wide (32 tiles a row), 4 tile rows a face */
            for (int ty = 0; ty < 4; ty++)
                for (int tx = 0; tx < 4; tx++) {
                    uint8_t t[64];
                    tile4(rom + kBigPorts + (((id / 8) * 4 + ty) * 32 + (id % 8) * 4 + tx) * 32, t);
                    for (int i = 0; i < 64; i++) s_big[id][ty * 8 + i / 8][tx * 8 + i % 8] = t[i];
                }
        }
        for (int t = 0; t < 22; t++) tile4(rom + kWinTiles + t * 32, s_win[t]);
        for (int t = 0; t < 224; t++) tile4(rom + kSmallFont + t * 32, s_small[t]);
        for (int t = 0; t < 448; t++) tile4(rom + kLargeFont + t * 32, s_large[t]);
        for (int c = 0; c < 16; c++) s_win_555[c] = rd16le(rom + kWinPal + 2 * c) & 0x7FFF;
        s_hilite_555 = rd16le(rom + kHilitePal + 2) & 0x7FFF;
        for (int t = 1; t < kIcons; t++) tile4(rom + kIconTiles + (t - 1) * 32, s_icon[t]);
        for (int c = 0; c < 16; c++) s_icon_555[c] = rd16le(rom + kIconPal + 2 * c) & 0x7FFF;
        static const struct { uint32_t at; int count; } kTables[4] = {
            { kItemIcons, 0x80 }, { kWeaponIcons, 0x60 }, { kArmourIcons, 0x8E }, { kSpellIcons, kSpells } };
        for (int t = 0; t < 4; t++)
            for (int i = 0; i < kTables[t].count; i++) {
                const uint8_t v = rom[kTables[t].at + i];
                s_icon_of[t][i] = v < kIcons ? v : 0;
            }
        for (int i = 0; i < kSpells; i++) {
            const uint32_t at = rd32le(rom + kSpellDescs + 4 * i) - 0x08000000u;
            for (int k = 0; at < kRomSize - 32 && k < 31 && rom[at + k]; k++) s_desc[i][k] = rom[at + k];
        }
        decode_palettes();
    }
    memset(rom, 0, kRomSize);
    free(rom);
    return st;
}

/* ---------------------------------------------------------------- settings */

static int s_gba;   /* Battle UI: 0 SNES, 1 GBA (as chosen; draws only while the ROM is verified) */
static const char *const kUiWords[] = { "snes", "gba" };
static const char *const kUiTexts[] = { "SNES", "GBA" };

int BofGbaUiActive(void) { return s_gba && s_status == kGbaOk; }

static void write_word(const char *leaf, const char *text)
{
    char path[1024];
    if (!snesrecomp_exe_dir_path(leaf, path, sizeof path)) return;
    FILE *f = fopen(path, "wb");
    if (f) { fputs(text, f); fclose(f); }
}

static void log_status(void)
{
    static const char *const kWhy[] = { "", "verified", "not found", "is not the Breath of Fire (USA) GBA ROM", "cannot be read" };
    if (s_status == kGbaNotSet) return;
    fprintf(stderr, "[gbaui] GBA ROM %s%s\n", kWhy[s_status], s_status == kGbaOk ? "" : "; battles keep the SNES look");
}

static int ui_get(void *ud) { (void)ud; return s_gba; }
static void ui_set(void *ud, int v)
{
    (void)ud;
    if (v < 0 || v > 1 || v == s_gba) return;
    if (v == 1 && s_status != kGbaOk) return;   /* GBA needs the verified ROM: the row stays on SNES */
    s_gba = v;
    char line[16];
    snprintf(line, sizeof line, "%s\n", kUiWords[v]);
    write_word("battle_ui.txt", line);
}
static int ui_dimmed(void *ud) { (void)ud; return s_status != kGbaOk; }

/* Portraits (portraits.txt): "snes" (the default, also when the file is missing) or "gba". Independent of Battle UI. */
static int s_ports;
static int ports_get(void *ud) { (void)ud; return s_ports; }
static void ports_set(void *ud, int v)
{
    (void)ud;
    if (v < 0 || v > 1 || v == s_ports) return;
    if (v == 1 && s_status != kGbaOk) return;   /* GBA needs the verified ROM: the row stays on SNES */
    s_ports = v;
    char line[16];
    snprintf(line, sizeof line, "%s\n", kUiWords[v]);
    write_word("portraits.txt", line);
}

/* Icons (icons.txt): "snes" (the default, also when the file is missing) or "gba". Independent of Battle UI. */
static int s_icons;
static int icons_get(void *ud) { (void)ud; return s_icons; }
static void icons_set(void *ud, int v)
{
    (void)ud;
    if (v < 0 || v > 1 || v == s_icons) return;
    if (v == 1 && s_status != kGbaOk) return;   /* GBA needs the verified ROM: the row stays on SNES */
    s_icons = v;
    char line[16];
    snprintf(line, sizeof line, "%s\n", kUiWords[v]);
    write_word("icons.txt", line);
}
int BofGbaIconsActive(void) { return s_icons && s_status == kGbaOk; }
const uint32_t *BofGbaIcon(int tab, int id, int first)
{
    if (!BofGbaIconsActive() || tab < 0 || tab > 4 || id < 0 || (tab < 4 && id >= 0xA0)) return NULL;
    int icon = tab == 4 ? kDragonIcon : s_icon_of[tab][id];
    /* The Definitive names' own type icon wins: sword, rapier, dagger, spear, hammer, cane, claw, bow; clothes, robe,
     * armour, shield, helmet. */
    static const uint8_t kType[2][8][2] = {
        { { 0x5B, 2 }, { 0x5C, 3 }, { 0x5F, 4 }, { 0xAF, 5 }, { 0xB9, 6 }, { 0xBA, 7 }, { 0xBC, 8 }, { 0x5E, 9 } },
        { { 0xEB, 32 }, { 0xBD, 33 }, { 0xBF, 14 }, { 0xEA, 16 }, { 0xE7, 15 }, { 0xEC, 15 }, { 0xE8, 39 }, { 0xE9, 39 } },
    };
    if ((tab == 1 || tab == 2) && BofDefxNamesOn())
        for (int i = 0; i < 8; i++) if (kType[tab - 1][i][0] == first) icon = kType[tab - 1][i][1];
    return icon ? s_icon_rgb[icon] : NULL;
}

/* GBA colours (gba_colors.txt): "corrected" (the default, also when the file is missing) or "gba". */
static const char *const kColorWords[] = { "gba", "corrected" };
static const char *const kColorTexts[] = { "AS ON THE GBA", "CORRECTED" };
static int colors_get(void *ud) { (void)ud; return s_colors; }
static void colors_set(void *ud, int v)
{
    (void)ud;
    if (v < 0 || v > 1 || v == s_colors) return;
    s_colors = v;
    decode_palettes();
    char line[16];
    snprintf(line, sizeof line, "%s\n", kColorWords[v]);
    write_word("gba_colors.txt", line);
}

/* The GBA ROM row's label carries its status (the menu keeps the pointer, so the text can change). */
static char s_rom_label[48];
static void update_label(void)
{
    static const char *const kText[] = { "NOT SET", "VERIFIED", "NOT FOUND", "NOT THE USA ROM", "CANNOT READ" };
    snprintf(s_rom_label, sizeof s_rom_label, "GBA ROM: %s", kText[s_status]);
}

#ifdef _WIN32
static void choose_rom(void *ud)
{
    (void)ud;
    wchar_t file[1024] = L"";
    OPENFILENAMEW ofn;
    memset(&ofn, 0, sizeof ofn);
    ofn.lStructSize = sizeof ofn;
    ofn.lpstrFilter = L"GBA ROMs (*.gba)\0*.gba\0All files (*.*)\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = 1024;
    ofn.lpstrTitle = L"Your Breath of Fire (USA) GBA ROM";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&ofn)) return;
    char utf8[1024];
    if (WideCharToMultiByte(CP_UTF8, 0, file, -1, utf8, sizeof utf8, NULL, NULL) <= 0) return;
    const GbaStatus st = load_rom(utf8);
    if (st != kGbaOk) {
        /* Keep a ROM that was verified before; show why this one was refused. */
        if (s_status != kGbaOk) s_status = st;
        update_label();
        fprintf(stderr, "[gbaui] the chosen file was refused (%s)\n", st == kGbaWrong ? "not the USA GBA ROM" : "unreadable");
        return;
    }
    snprintf(s_path, sizeof s_path, "%s", utf8);
    s_status = kGbaOk;
    update_label();
    char line[1100];
    snprintf(line, sizeof line, "%s\n", utf8);
    write_word("gba_rom.txt", line);
    log_status();
}
#endif

static void read_first_line(const char *leaf, char *out, size_t cap)
{
    out[0] = 0;
    char path[1024];
    if (!snesrecomp_exe_dir_path(leaf, path, sizeof path)) return;
    FILE *f = fopen(path, "rb");
    if (!f) return;
    if (!fgets(out, (int)cap, f)) out[0] = 0;
    fclose(f);
    char *p = out;
    if ((unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB && (unsigned char)p[2] == 0xBF) memmove(p, p + 3, strlen(p + 3) + 1);
    size_t len = strlen(out);
    while (len && (out[len - 1] == '\n' || out[len - 1] == '\r' || out[len - 1] == ' ' || out[len - 1] == '"')) out[--len] = 0;
    while (out[0] == ' ' || out[0] == '"') memmove(out, out + 1, strlen(out));
}

/* ---------------------------------------------------------------- drawing */

static uint16_t map_entry(const Ppu *ppu, int layer, int col, int row)
{
    const unsigned base = PPU_bgTilemapAdr(ppu, layer);
    col &= 63; row &= 63;
    unsigned a = base + (unsigned)((row & 31) << 5) + (unsigned)(col & 31);
    if ((col & 32) && PPU_bgTilemapWider(ppu, layer)) a += 0x400;
    if ((row & 32) && PPU_bgTilemapHigher(ppu, layer)) a += PPU_bgTilemapWider(ppu, layer) ? 0x800 : 0x400;
    return ppu->vram[a & 0x7FFF];
}

int BofGbaUiMapTile(int x, int y)
{
    return map_entry(g_ppu, 1, ((x + g_ppu->hScroll[1]) & 0xFF) >> 3, ((y + g_ppu->vScroll[1] + 1) & 0x3FF) >> 3) & 0x3FF;
}

enum { kCorner = 0x101, kEdgeH = 0x102, kEdgeV = 0x100, kTeeH = 0x103, kTeeV = 0x104, kColon = 0x0F9, kFill = 0x003,
       kDivideV = 0x105, kDivideH = 0x106,   /* the status screen's dividers: where one meets the frame, and along it */
       kArrow1 = 0x05F, kArrow2 = 0x06F };   /* a list's scroll arrow, in the frame's top or bottom edge */
enum { kPanelW = 52, kPanelH = 29, kPanelY = 193, kStripTop = 144, kStripBlack = 150 };   /* the strip starts at picture row 150 */
enum { kFlipH = 0x4000, kFlipV = 0x8000 };

/* BG2's cells over the whole picture, in map rows/columns: row r covers picture rows 8r - 1 - vs ... 8r + 6 - vs. */
static uint16_t s_map[32][32];
static uint8_t s_other[32][32];   /* cells of a window that is not a member box (it stays in front of the panels) */
static uint8_t s_done[32][32];    /* text cells already drawn */
static int s_vs;                  /* BG2 vertical scroll: picture row y shows map line y + vs + 1 */

static int cell_row_of(int y) { return ((y + s_vs + 1) & 0xFF) >> 3; }
static int row_y(int r) { return 8 * r - 1 - s_vs; }
static int tile_at(int r, int c) { return (r < 0 || r > 31 || c < 0 || c > 31) ? 0 : s_map[r][c] & 0x3FF; }

/* A member box whose bottom frame row is r at column c (7 wide). */
static int is_box(int r, int c)
{
    if (tile_at(r, c) != kCorner || tile_at(r, c + 6) != kCorner) return 0;
    for (int k = 1; k < 6; k++) if (tile_at(r, c + k) != kEdgeH) return 0;
    return tile_at(r - 1, c + 2) == kColon && tile_at(r - 2, c + 2) == kColon && tile_at(r - 1, c) == kEdgeV;
}

/* The game's windows, traced from their top-left corners. A window partly under another one ends where its edge does,
 * so its visible part is still found. A member box (a frame as tall as the boxes on their bottom row; they slide and
 * widen into place, so a narrow or shifted one counts) is not a window: it becomes a panel. */
typedef struct Win { int r0, c0, r1, c1, full; } Win;
static Win s_wins[64];
static int s_nwins;

static int is_hedge(int t) { return t == kEdgeH || t == kTeeH || t == kArrow1 || t == kArrow2; }
static int is_vedge(int t) { return t == kEdgeV || t == kTeeV || t == kDivideV; }

static void trace_windows(int box_r)
{
    s_nwins = 0;
    memset(s_other, 0, sizeof s_other);
    /* From each of a window's corners (TL plain, TR h, BL v, BR hv) run along its two edges: a window partly under
     * another one is still found from a corner that shows. */
    for (int r = 0; r < 32; r++)
        for (int c = 0; c < 32; c++) {
            const uint16_t e = s_map[r][c];
            if ((e & 0x3FF) != kCorner) continue;
            const int dx = (e & kFlipH) ? -1 : 1, dy = (e & kFlipV) ? -1 : 1;
            /* A window opening from, or closing to, a point is two corners wide or tall for a frame (issue #5): its
             * neighbour along an edge is then the opposite corner, mirrored on that axis only. */
            const uint16_t nh = s_map[r][(c + dx) & 31], nv = s_map[(r + dy) & 31][c];
            const int hc = c + dx >= 0 && c + dx < 32 && (nh & 0x3FF) == kCorner && ((nh ^ e) & (kFlipH | kFlipV)) == kFlipH;
            const int vc = r + dy >= 0 && r + dy < 32 && (nv & 0x3FF) == kCorner && ((nv ^ e) & (kFlipH | kFlipV)) == kFlipV;
            if ((!is_hedge(tile_at(r, c + dx)) && !hc) || (!is_vedge(tile_at(r + dy, c)) && !vc)) continue;
            int c2 = c + dx;
            while (c2 > 0 && c2 < 31 && is_hedge(tile_at(r, c2))) c2 += dx;
            int r2 = r + dy;
            while (r2 > 0 && r2 < 31 && is_vedge(tile_at(r2, c))) r2 += dy;
            const int full = tile_at(r, c2) == kCorner && tile_at(r2, c) == kCorner;
            if (tile_at(r, c2) != kCorner) c2 -= dx;
            if (tile_at(r2, c) != kCorner) r2 -= dy;
            const int ra = r < r2 ? r : r2, rb = r < r2 ? r2 : r, ca = c < c2 ? c : c2, cb = c < c2 ? c2 : c;
            if (cb - ca < (hc ? 1 : 2) || rb - ra < (vc ? 1 : 2)) continue;
            if (box_r >= 0 && rb == box_r && ra >= box_r - 7 && cb - ca <= 6) continue;   /* a member box, whole or partly covered */
            int dup = 0;
            for (int i = 0; i < s_nwins && !dup; i++)
                dup = s_wins[i].r0 == ra && s_wins[i].c0 == ca && s_wins[i].r1 == rb && s_wins[i].c1 == cb;
            if (dup || s_nwins >= 64) continue;
            s_wins[s_nwins++] = (Win){ ra, ca, rb, cb, full };
            for (int y = ra; y <= rb; y++)
                for (int x = ca; x <= cb; x++) s_other[y][x] = 1;
        }
}

typedef struct Canvas { uint32_t *px; int stride, w, h, ox; unsigned bright; } Canvas;

static uint32_t lit(const Canvas *cv, uint32_t c)
{
    if (cv->bright >= 15) return c;
    const unsigned r = ((c >> 16) & 255) * cv->bright / 15, g = ((c >> 8) & 255) * cv->bright / 15, b = (c & 255) * cv->bright / 15;
    return 0xFF000000u | r << 16 | g << 8 | b;
}

static int s_mask_on;   /* plot() skips the cells of windows in front (the panels under the game's windows) */

/* One picture pixel (2x2 canvas pixels). */
static void plot(const Canvas *cv, int x, int y, uint32_t c)
{
    if (x < 0 || x > 255 || y < 0 || y > 223) return;
    if (s_mask_on && s_other[cell_row_of(y)][x >> 3]) return;
    const int cx = cv->ox + 2 * x, cy = 2 * y;
    if (cx < 0 || cx + 1 >= cv->w || cy + 1 >= cv->h) return;
    const uint32_t v = lit(cv, c);
    cv->px[cy * cv->stride + cx] = v; cv->px[cy * cv->stride + cx + 1] = v;
    cv->px[(cy + 1) * cv->stride + cx] = v; cv->px[(cy + 1) * cv->stride + cx + 1] = v;
}

/* One canvas column, half a picture pixel wide, of picture row y. */
static void plot_half(const Canvas *cv, int x2, int y, uint32_t c)
{
    if (x2 < 0 || x2 > 511 || y < 0 || y > 223 || (s_mask_on && s_other[cell_row_of(y)][x2 >> 4])) return;
    const int cx = cv->ox + x2, cy = 2 * y;
    if (cx < 0 || cx >= cv->w || cy + 1 >= cv->h) return;
    cv->px[cy * cv->stride + cx] = cv->px[(cy + 1) * cv->stride + cx] = lit(cv, c);
}

/* HUD tile t at (x, y); mask 1: every opaque pixel, 2: only the digit ink (colours 1 and 3). */
static void put_tile(const Canvas *cv, int t, int x, int y, int hflip, int mask)
{
    for (int i = 0; i < 64; i++) {
        const uint8_t v = s_hud[t][i];
        if (!v || (mask == 2 && v != 1 && v != 3)) continue;
        const int tx = i & 7, ty = i >> 3;
        plot(cv, x + (hflip ? 7 - tx : tx), y + ty, s_hud_rgb[v]);
    }
}

/* The "HP" or "AP" label and the number, in the row's four cells (label + 3 digits). */
static void put_number(const Canvas *cv, int x, int y, int label, int one, int zero, int blank, unsigned value)
{
    char s[12];
    snprintf(s, sizeof s, "%u", value);
    const int n = (int)strlen(s);
    if (n <= 4) {
        if (n <= 3) put_tile(cv, label, x, y, 0, 1);
        for (int cell = n <= 3 ? 1 : 0; cell < 4; cell++) {
            const int k = cell - (4 - n);   /* index into s, right-aligned */
            put_tile(cv, k < 0 ? blank : s[k] == '0' ? zero : one + (s[k] - '1'), x + 8 * cell, y, 0, 1);
        }
        return;
    }
    /* Five digits or more (shown as at most 99999): blank cells, then the ink at a 6-pixel pitch. */
    if (n > 5) snprintf(s, sizeof s, "99999");
    for (int cell = 0; cell < 4; cell++) put_tile(cv, blank, x + 8 * cell, y, 0, 1);
    for (int k = 0; k < 5; k++) put_tile(cv, s[k] == '0' ? zero : one + (s[k] - '1'), x + 1 + 6 * k - 1, y, 0, 2);
}

static void put_bar(const Canvas *cv, int x, int y, int base, unsigned cur, unsigned max)
{
    unsigned fill = max ? (cur >= max ? 32 : cur * 32 / max) : 0;
    if (cur > 0 && fill == 0) fill = 1;
    for (int k = 0; k < 4; k++) {
        const int lit_px = (int)fill - 8 * k;
        put_tile(cv, base + (lit_px < 0 ? 0 : lit_px > 8 ? 8 : lit_px), x + 8 * k, y, 0, 1);
    }
}

static int portrait_id(unsigned blk)
{
    const int id = g_ram[blk + 0x0E];
    return id < 11 ? id : 0;   /* 8-10: the three soldiers who join for a while; more has no face and is never expected */
}

/* Whether block k holds someone who fights: +$00 = 3 is the front row (1 the reserve, 0 nobody), and +$48 bit $40
 * marks a member the story keeps elsewhere (Ryu in Nina's chapter), whose block stays among the first four (issue 43). */
static int fights(int k)
{
    const unsigned blk = 0x1000u + (unsigned)k * 0xA0u;
    return g_ram[blk] == 3 && !(g_ram[blk + 0x48] & 0x40);
}

static void draw_panel(const Canvas *cv, int x, int y, unsigned blk)
{
    const uint8_t *r = g_ram;
    const int id = portrait_id(blk);
    const unsigned hp_max = r[blk + 0x4C] | r[blk + 0x4D] << 8, hp = r[blk + 0x4E] | r[blk + 0x4F] << 8;
    const unsigned ap_max = r[blk + 0x50] | r[blk + 0x51] << 8, ap = r[blk + 0x52] | r[blk + 0x53] << 8;
    const int ko = (r[blk + 0x49] & 0x80) || hp == 0;
    const uint32_t *pal = ko ? s_port_dim[id] : s_port_rgb[id];
    for (int py = 0; py < 32; py++)
        for (int px = 0; px < 16; px++)
            if (s_port[id][py][px]) plot(cv, x + px, y + py, pal[s_port[id][py][px]]);
    /* the frame (columns 0-1 over the portrait, column 6 the right edge) */
    static const int kLeft[4] = { 1, 17, 17, 16 }, kRight[4] = { 2, 18, 3, 19 };
    for (int row = 0; row < 4; row++) {
        put_tile(cv, kLeft[row], x, y + 8 * row, 0, 1);
        put_tile(cv, kLeft[row], x + 8, y + 8 * row, 1, 1);
        put_tile(cv, kRight[row], x + 48, y + 8 * row, 0, 1);
    }
    put_number(cv, x + 16, y, 4, 5, 14, 15, hp);
    put_bar(cv, x + 16, y + 8, 32, hp, hp_max);
    put_number(cv, x + 16, y + 16, 20, 21, 30, 31, ap);
    put_bar(cv, x + 16, y + 24, 41, ap, ap_max);
}

/* ---------------------------------------------------------------- GBA windows */

/* Window tile t (64-85) at (x, y), its first `rows` pixel rows, flipped by kFlipH/kFlipV in f; opaque pixels only. */
static void win_tile(const Canvas *cv, int t, int x, int y, int f, int rows)
{
    if (t < 0x40 || t > 0x55) return;
    const uint8_t *p = s_win[t - 0x40];
    for (int ty = 0; ty < rows; ty++)
        for (int tx = 0; tx < 8; tx++) {
            const uint8_t v = p[((f & kFlipV) ? 7 - ty : ty) * 8 + ((f & kFlipH) ? 7 - tx : tx)];
            if (v) plot(cv, x + tx, y + ty, s_win_rgb[v]);
        }
}

/* The GBA's diagonal blue gradient (tiles 65-70 along the diagonals), laid in picture space, over a rectangle. */
static void gradient(const Canvas *cv, int x0, int y0, int w, int h)
{
    for (int y = y0; y < y0 + h; y++)
        for (int x = x0; x < x0 + w; x++) {
            const int t = 1 + ((((x >> 3) - (y >> 3)) % 6) + 6) % 6;
            plot(cv, x, y, s_win_rgb[s_win[t][(y & 7) * 8 + (x & 7)]]);
        }
}

static void fill(const Canvas *cv, int x0, int y0, int w, int h, uint32_t c)
{
    for (int y = y0; y < y0 + h; y++)
        for (int x = x0; x < x0 + w; x++) plot(cv, x, y, c);
}

/* GBA character codes (Normmatt/bof charmap.txt): '0' 0x20, 'A' 0x2A, 'a' 0x48. -1: not in the GBA fonts. */
static int gba_code(int ch)
{
    if (ch >= '0' && ch <= '9') return 0x20 + (ch - '0');
    if (ch >= 'A' && ch <= 'Z') return 0x2A + (ch - 'A');
    if (ch >= 'a' && ch <= 'z') return 0x48 + (ch - 'a');
    switch (ch) {
    case '/': return 0x44; case '!': return 0x45; case '?': return 0x46; case '\'': return 0x62; case ',': return 0x63;
    case ':': return 0x64; case '&': return 0x67; case ';': return 0x68; case '.': return 0xEF; case '-': return 0xF0;
    default: return -1;
    }
}

/* The SNES text codes (the game's own, src/bof_tts.c) as ASCII; ' ' for its space, -1 for anything else. */
static int snes_char(unsigned c)
{
    if (c == 0x7F || c == 0x20) return ' ';
    if (c >= 0x81 && c <= 0x9A) return 'a' + (int)(c - 0x81);
    if (c >= 0xC1 && c <= 0xDA) return 'A' + (int)(c - 0xC1);
    switch (c) {
    case '>': return '!';
    case '<': return '.';
    case ')': return '\'';
    case '\'': return ':';
    case '%': return ',';
    default: break;
    }
    if (c > 0x20 && c < 0x7F) return (int)c;
    return -1;
}

/* Bold 8x8 glyph, its ink (colour 1) in `ink`. */
static void small_glyph(const Canvas *cv, int code, int x, int y, uint32_t ink)
{
    if (code < 0x20 || code >= 0x100) return;
    const uint8_t *p = s_small[code - 0x20];
    for (int i = 0; i < 64; i++) if (p[i]) plot(cv, x + (i & 7), y + (i >> 3), ink);
}

/* Thin 8x16 glyph: the top tile in sheet row 2k, the bottom one 32 tiles on. */
static void large_glyph(const Canvas *cv, int code, int x, int y, uint32_t ink)
{
    if (code < 0x20 || code >= 0x100) return;
    const int g = code - 0x20, top = (g / 32) * 64 + g % 32;
    for (int half = 0; half < 2; half++) {
        const uint8_t *p = s_large[top + 32 * half];
        for (int i = 0; i < 64; i++) if (p[i]) plot(cv, x + (i & 7), y + 8 * half + (i >> 3), ink);
    }
}

static void small_text(const Canvas *cv, const char *s, int x, int y)
{
    for (; *s; s++, x += 8) { const int c = gba_code((unsigned char)*s); if (c >= 0) small_glyph(cv, c, x, y, s_win_rgb[1]); }
}

/* ---------------------------------------------------------------- the game's text, read from BG2 */

static int s_english = 1;                  /* the game runs in English: its text codes are the original ones */
static uint16_t s_ctop[256], s_cbot[256];   /* character code -> its two BG tiles ($81:8905 + code*4) */
static int s_ctable;
static void load_char_table(void)
{
    for (int c = 0; c < 256; c++) {
        const uint8_t *p = RomPtr(0x818905u + (uint32_t)c * 4);
        s_ctop[c] = p ? (uint16_t)((p[0] | p[1] << 8) & 0x3FF) : 0xFFFF;
        s_cbot[c] = p ? (uint16_t)((p[2] | p[3] << 8) & 0x3FF) : 0xFFFF;
    }
    s_ctable = 1;
}
/* The code drawn with these two tiles. Letters first: the game draws its 'g' with the same tiles as '&'. */
static int char_of(int top, int bot)
{
    for (int c = 0x80; c < 0x100; c++) if (s_ctop[c] == top && s_cbot[c] == bot) return c;
    for (int c = 0x20; c < 0x80; c++) if (s_ctop[c] == top && s_cbot[c] == bot) return c;
    return -1;
}

/* A BG2 tile as colour indices. */
static void snes_tile(const Ppu *ppu, unsigned tile, uint8_t out[64])
{
    const unsigned base = PPU_bgTileAdr(ppu, 1) + (tile & 0x3FF) * 16;
    for (int y = 0; y < 8; y++) {
        const uint16_t p01 = ppu->vram[(base + (unsigned)y) & 0x7FFF], p23 = ppu->vram[(base + 8u + (unsigned)y) & 0x7FFF];
        for (int x = 0; x < 8; x++) {
            const int b = 7 - x;
            out[y * 8 + x] = (uint8_t)(((p01 >> b) & 1) | ((p01 >> (b + 8)) & 1) << 1 | ((p23 >> b) & 1) << 2 | ((p23 >> (b + 8)) & 1) << 3);
        }
    }
}
static uint32_t snes_rgb(const Ppu *ppu, int pal, int idx) { return rgb555(ppu->cgram[(pal * 16 + idx) & 0xFF] & 0x7FFF); }

/* The game's own pixels of one map cell, less its window's fill colour: icons, bars, cursors, the small digits and
 * any letter the GBA fonts lack (accents of the translations) keep the SNES look on the GBA gradient. */
static void snes_cell(const Canvas *cv, const Ppu *ppu, uint16_t e, int x, int y)
{
    uint8_t t[64];
    snes_tile(ppu, e, t);
    const int pal = (e >> 10) & 7;
    const uint32_t bg = snes_rgb(ppu, pal, 3), fill = snes_rgb(ppu, 0, 3);   /* the icons' own palette has the window's fill elsewhere */
    for (int i = 0; i < 64; i++) {
        const int tx = i & 7, ty = i >> 3;
        const uint8_t v = t[((e & kFlipV) ? 7 - ty : ty) * 8 + ((e & kFlipH) ? 7 - tx : tx)];
        if (!v) continue;
        const uint32_t c = snes_rgb(ppu, pal, v);
        if (c != bg && c != fill) plot(cv, x + tx, y + ty, c);
    }
}

/* The ink of a SNES character (its brightest colour other than the fill): white text stays the GBA's white; coloured
 * or dimmed text (an enemy's name tinted by its HP, an item you cannot use) keeps its colour. */
static uint32_t snes_ink(const Ppu *ppu, uint16_t top, uint16_t bot)
{
    uint8_t a[64], b[64];
    snes_tile(ppu, top, a);
    snes_tile(ppu, bot, b);
    const int pal = (top >> 10) & 7;
    int best = -1, best_l = -1;
    for (int i = 0; i < 128; i++) {
        const int v = i < 64 ? a[i] : b[i - 64];
        if (!v || v == 3) continue;
        const uint32_t c = snes_rgb(ppu, pal, v);
        const int l = (int)((c >> 16) & 255) + (int)((c >> 8) & 255) + (int)(c & 255);
        if (l > best_l) { best_l = l; best = v; }
    }
    if (best < 0) return s_win_rgb[1];
    const uint32_t c = snes_rgb(ppu, pal, best);
    if (((c >> 16) & 255) >= 0xB0 && ((c >> 8) & 255) >= 0xB0 && (c & 255) >= 0xB0) return s_win_rgb[1];
    return c;
}

enum { kCursor = 0x27E, kCountX = 0x058 };   /* the lower half of the "x" before a count */

/* One cell of a game window in the GBA style: the gradient, then the frame piece, the GBA letter or the game's pixels. */
static void reskin_cell(const Canvas *cv, const Ppu *ppu, int r, int c, int win_r1)
{
    const int x = 8 * c, y = row_y(r);
    const uint16_t e = s_map[r][c];
    const int t = e & 0x3FF, f = e & (kFlipH | kFlipV);
    if (s_done[r][c]) return;   /* the bottom half of a letter drawn from the row above */
    gradient(cv, x, y, 8, 8);
    switch (t) {
    case kCorner: win_tile(cv, 0x4C, x, y, (f & kFlipV) | ((f & kFlipH) ? 0 : kFlipH), 8); return;
    case kEdgeH: win_tile(cv, 0x4D, x, y, f & kFlipV, 8); return;
    case kEdgeV: win_tile(cv, 0x4E, x, y, f & kFlipH, 8); return;
    case kTeeH: win_tile(cv, 0x55, x, y, f & kFlipV, 8); return;
    case kTeeV: win_tile(cv, 0x4E, x, y, f & kFlipH, 8); return;   /* the line between the parts of an icon window */
    case kDivideV: win_tile(cv, 0x4E, x, y, f & kFlipH, 8); win_tile(cv, 0x4D, x, y, 0, 8); return;
    case kDivideH: win_tile(cv, 0x4D, x, y, 0, 8); return;
    case kArrow1: case kArrow2: win_tile(cv, 0x4D, x, y, (f & kFlipV) ^ kFlipV, 8); break;
    default: break;
    }
    /* a character: its top here, its bottom in the row below (inside the window). The translations patch the font
     * and the text, so only English is read as letters; their text keeps the game's own glyphs (plan adaptation 5). */
    if (s_english && r + 1 < win_r1 && !s_done[r + 1][c]) {
        const uint16_t eb = s_map[r + 1][c];
        const int code = char_of(t, eb & 0x3FF);
        if (t == kFill && (eb & 0x3FF) == kCountX) {   /* the count's "x", on the letters' line as on the GBA */
            s_done[r][c] = s_done[r + 1][c] = 1;
            gradient(cv, x, row_y(r + 1), 8, 8);
            small_glyph(cv, gba_code('x'), x, y + 4, snes_ink(ppu, e, eb));
            return;
        }
        /* over the blank fill, codes $41-$5A are the game's half-height marks (the list's count "x"), not letters */
        if (code >= 0 && !(t == kFill && code >= 0x41 && code <= 0x5A)) {
            const int ch = snes_char((unsigned)code), g = ch > 0 ? gba_code(ch) : -1;
            if (ch == ' ' || g >= 0) {
                s_done[r][c] = s_done[r + 1][c] = 1;
                gradient(cv, x, row_y(r + 1), 8, 8);
                if (g >= 0) small_glyph(cv, g, x, y + 4, snes_ink(ppu, e, eb));
                return;
            }
        }
    }
    /* The blank fill. A few letters have it as their top half (the hyphen is $003 over $0FA), and are read above. */
    if (t == kFill) return;
    snes_cell(cv, ppu, e, x, y);
}

/* With the Definitive names on, a counted cell of a battle list (six letters, then "x" and the count) shows the item's
 * full name, as src/bof_bagnames.c does for the SNES look: the name, "x" and the game's count digit, at a narrower
 * pitch when they need it, in the cell's eight tiles. */
static void full_names(const Canvas *cv, const Ppu *ppu, const Win *w)
{
    for (int r = w->r0 + 1; r + 1 < w->r1; r++)
        for (int c = w->c0 + 7; c + 1 < w->c1; c++) {
            if (tile_at(r + 1, c) != kCountX || s_done[r][c - 6]) continue;
            uint16_t top[6], bot[6];
            for (int k = 0; k < 6; k++) { top[k] = s_map[r][c - 6 + k]; bot[k] = s_map[r + 1][c - 6 + k]; }
            uint8_t full[9];
            const int n = BofBagNamesFullName(top, bot, full);
            if (n <= 6) continue;
            const int x0 = 8 * (c - 6), y = row_y(r), pitch = 64 / (n + 2) < 8 ? 64 / (n + 2) : 8;
            gradient(cv, x0, y, 64, 16);
            const uint32_t ink = snes_ink(ppu, top[0], bot[0]);
            for (int k = 0; k < n; k++) {
                const int ch = snes_char(full[k]), g = ch > 0 ? gba_code(ch) : -1;
                if (g >= 0) small_glyph(cv, g, x0 + pitch * k, y + 4, ink);
            }
            small_glyph(cv, gba_code('x'), x0 + pitch * n, y + 4, ink);
            const uint16_t dt = s_map[r][c + 1], db = s_map[r + 1][c + 1];   /* the count digit, two cells tall */
            const int dc = char_of(dt & 0x3FF, db & 0x3FF), dh = dc >= 0 ? snes_char((unsigned)dc) : -1, dg = dh > 0 ? gba_code(dh) : -1;
            if (dg >= 0) small_glyph(cv, dg, x0 + pitch * (n + 1), y + 4, ink);
            else { snes_cell(cv, ppu, dt, x0 + pitch * (n + 1), y); snes_cell(cv, ppu, db, x0 + pitch * (n + 1), y + 8); }
            for (int k = -6; k <= 1; k++) s_done[r][c + k] = s_done[r + 1][c + k] = 1;
        }
}

/* The Definitive script's long spell names: its font packs several letters into one cell, which the GBA font has no
 * match for, so a name was half in one font and half in the other (issue 43). The whole name is written in GBA letters,
 * at a narrower pitch, in the name's eight cells. */
static void long_spells(const Canvas *cv, const Ppu *ppu, const Win *w)
{
    if (!s_english || !BofLangScript()) return;
    for (int r = w->r0 + 1; r + 1 < w->r1; r++)
        for (int c = w->c0 + 1; c + 7 < w->c1; c++) {
            uint8_t code[8];
            int ok = !s_done[r][c];
            for (int k = 0; k < 8 && ok; k++) {
                const int v = char_of(tile_at(r, c + k), tile_at(r + 1, c + k));
                ok = v >= 0;
                code[k] = (uint8_t)v;
            }
            const char *name = ok ? BofBagNamesLongSpell(code) : NULL;
            if (!name) continue;
            const int n = (int)strlen(name), pitch = 64 / n, x = 8 * c, y = row_y(r);
            const uint32_t ink = snes_ink(ppu, s_map[r][c], s_map[r + 1][c]);
            gradient(cv, x, y, 64, 16);
            for (int k = 0; k < n; k++) small_glyph(cv, gba_code((unsigned char)name[k]), x + pitch * k, y + 4, ink);
            for (int k = 0; k < 8; k++) s_done[r][c + k] = s_done[r + 1][c + k] = 1;
        }
}

/* One letter of a list name as it will be drawn, with its inked columns [x0, x1): the GBA's, or the game's own glyph
 * for a letter the GBA font lacks and for the translations. */
typedef struct Letter { uint32_t px[16][8]; int x0, x1; } Letter;
static void letter(const Ppu *ppu, uint8_t code, uint16_t attr, uint32_t ink, Letter *l)
{
    memset(l, 0, sizeof *l);
    const int ch = snes_char(code), g = s_english && ch > 0 ? gba_code(ch) : -1;
    if (g >= 0x20) {
        const uint8_t *p = s_small[g - 0x20];
        for (int i = 0; i < 64; i++) if (p[i]) l->px[4 + (i >> 3)][i & 7] = ink;
    } else if (ch != ' ') {
        const int pal = (attr >> 10) & 7;
        const uint32_t bg = snes_rgb(ppu, pal, 3);
        for (int half = 0; half < 2; half++) {
            uint8_t t[64];
            snes_tile(ppu, half ? s_cbot[code] : s_ctop[code], t);
            for (int i = 0; i < 64; i++) {
                const uint32_t c = snes_rgb(ppu, pal, t[i]);
                if (t[i] && c != bg) l->px[8 * half + (i >> 3)][i & 7] = c;
            }
        }
    }
    l->x0 = 8; l->x1 = 0;
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 8; x++) if (l->px[y][x]) { if (x < l->x0) l->x0 = x; if (x + 1 > l->x1) l->x1 = x + 1; }
    if (l->x1 <= l->x0) { l->x0 = 0; l->x1 = 3; }
}

static int s_spell_at;   /* the spell the list's cursor points at in this picture, or -1 */

/* Icons = GBA: every item, gear, spell and dragon name in a list cell, with its icon before it as on the GBA. The name
 * and its count share the cell's eight tiles with the icon, so the letters close up when they have to. */
static void icon_names(const Canvas *cv, const Ppu *ppu, const Win *w)
{
    for (int r = w->r0 + 1; r + 1 < w->r1; r++)
        for (int c = w->c0 + 1; c + 7 < w->c1; c++) {
            if (s_done[r][c]) continue;
            const int before = char_of(tile_at(r, c - 1), tile_at(r + 1, c - 1));
            if (before >= 0 && before != 0x7F) continue;
            uint16_t top[8], bot[8];
            for (int k = 0; k < 8; k++) { top[k] = s_map[r][c + k]; bot[k] = s_map[r + 1][c + k]; }
            BofBagCell cell;
            if (!BofBagNamesCell(top, bot, &cell)) continue;
            if (cell.tab == 3 && (tile_at(r, c - 1) == kCursor || tile_at(r + 1, c - 1) == kCursor + 1)) s_spell_at = cell.id;
            const uint32_t *icon = BofGbaIcon(cell.tab, cell.id, cell.name[0]);
            if (!icon) continue;
            uint8_t text[12];
            Letter l[16];
            int len = BofBagNamesText(&cell, text), width = 0, digit_w = 0, digit_i = 14, gap;
            const uint32_t ink = snes_ink(ppu, top[0], bot[0]);
            if (cell.digit >= 0) {
                letter(ppu, 'x' - 'a' + 0x81, top[0], ink, &l[14]);
                letter(ppu, (uint8_t)cell.digit, top[0], ink, &l[15]);
                digit_w = l[14].x1 - l[14].x0 + l[15].x1 - l[15].x0 + 1;
            }
            for (;;) {
                width = 0;
                for (int k = 0; k < len; k++) { letter(ppu, text[k], top[0], ink, &l[k]); width += l[k].x1 - l[k].x0; }
                const int room = 64 - 9 - (digit_w ? digit_w + (digit_i == 14 ? 2 : 1) : 0);
                for (gap = 2; gap >= 0 && width + gap * (len - 1) > room; gap--) {}
                const int shorter = gap >= 0 ? len : BofBagNamesDropType(&cell, text, len);
                if (gap < 0 && shorter == len && digit_w && digit_i == 14) {   /* no room for the count's "x": the bare digit */
                    digit_i = 15;
                    digit_w = l[15].x1 - l[15].x0;
                    continue;
                }
                if (gap >= 0 || shorter == len) break;
                len = shorter;
            }
            const int squeeze = gap < 0 && cell.tab == 3 && len > 8;   /* Rejuvenate, LeechPower: a little narrower */
            if (gap < 0 && !squeeze) continue;   /* it will not fit: the name alone */
            const int x0 = 8 * c, y0 = row_y(r), dim = ink != s_win_rgb[1];
            gradient(cv, x0, y0, 64, 16);
            for (int i = 0; i < 64; i++)
                if (icon[i]) plot(cv, x0 + (i & 7), y0 + 4 + (i >> 3), dim ? 0xFF000000u | ((icon[i] >> 1) & 0x7F7F7Fu) : icon[i]);
            int x = x0 + 9;
            if (squeeze) {   /* `width` picture pixels of letters on the 110 canvas columns left, which are half as wide */
                for (int to = 0; to < 110; to++) {
                    int from = to * width / 110, k = 0;
                    while (from >= l[k].x1 - l[k].x0) { from -= l[k].x1 - l[k].x0; k++; }
                    for (int y = 0; y < 16; y++) if (l[k].px[y][l[k].x0 + from]) plot_half(cv, 2 * x + to, y0 + y, l[k].px[y][l[k].x0 + from]);
                }
                len = 0;
            }
            for (int k = 0; k < len + (digit_w ? 16 - digit_i : 0); k++) {
                const Letter *q = k < len ? &l[k] : &l[digit_i + k - len];
                if (k == len) x = x0 + 64 - digit_w;
                for (int y = 0; y < 16; y++)
                    for (int gx = q->x0; gx < q->x1; gx++) if (q->px[y][gx]) plot(cv, x + gx - q->x0, y0 + y, q->px[y][gx]);
                x += q->x1 - q->x0 + (k < len ? gap : 1);
            }
            for (int k = 0; k < 8; k++) s_done[r][c + k] = s_done[r + 1][c + k] = 1;
        }
}

/* Frame pieces no window was found from: a member box or a window with only a sliver showing beside another one. On the
 * box rows they are the box's (blacked out, as the box is); elsewhere they take the GBA's frame. */
static void leftovers(const Canvas *cv, const Ppu *ppu, int box_r)
{
    memset(s_done, 0, sizeof s_done);
    for (int r = cell_row_of(kStripTop) - 1; r < 30; r++)
        for (int c = 0; c < 32; c++) {
            const int t = tile_at(r, c);
            if (s_other[r][c] || (t != kCorner && !is_hedge(t) && !is_vedge(t))) continue;
            if (box_r >= 0 && r >= box_r - 7 && r <= box_r) fill(cv, 8 * c, row_y(r), 8, 8, 0xFF000000u);
            else reskin_cell(cv, ppu, r, c, 0);
        }
}

/* Every cell of every game window that is not hidden, in the GBA style. */
static void reskin_windows(const Canvas *cv, const Ppu *ppu, int hide_from_row)
{
    memset(s_done, 0, sizeof s_done);
    s_spell_at = -1;
    const int icons = BofGbaIconsActive();
    if (icons) BofBagNamesNewPicture();
    for (int i = 0; i < s_nwins; i++) {
        const Win *w = &s_wins[i];
        if (hide_from_row >= 0 && w->r0 >= hide_from_row) continue;
        if (icons) icon_names(cv, ppu, w);
        full_names(cv, ppu, w);
        long_spells(cv, ppu, w);
        for (int r = w->r0; r <= w->r1; r++)
            for (int c = w->c0; c <= w->c1; c++) reskin_cell(cv, ppu, r, c, w->r1);
    }
}

/* The first line of text in a window, as ASCII (unknown letters as '?'); the number of characters. */
static int window_text(const Win *w, char *out, int cap)
{
    int n = 0;
    out[0] = 0;
    for (int r = w->r0 + 1; r < w->r1 - 1 && !n; r++) {
        int last = 0;
        for (int c = w->c0 + 1; c < w->c1 && n < cap - 1; c++) {
            const int code = char_of(tile_at(r, c), tile_at(r + 1, c));
            if (code < 0) { if (n) break; continue; }
            const int ch = snes_char((unsigned)code);
            out[n++] = (char)(ch < 0 ? '?' : ch);
            if (ch != ' ') last = n;
        }
        n = last;
        out[n] = 0;
        while (n && out[0] == ' ') { memmove(out, out + 1, (size_t)n); n--; }
    }
    return n;
}

/* ---------------------------------------------------------------- the GBA command screens */

/* The GBA's command window (10x9 tiles at 80,48 on the GBA; its blank rows are half height, so the words are 12 px
 * apart): row tiles from the battle screen's own tile map, read from a VRAM dump of the GBA game. */
enum { kCmdX = 88, kCmdY = 48 };
static const int kCmdRowY[11] = { 0, 8, 16, 24, 28, 36, 40, 48, 52, 60, 64 }, kCmdRowH[11] = { 8, 8, 8, 4, 8, 4, 8, 4, 8, 4, 8 };
#define H kFlipH
#define V kFlipV
static const int kCmdTop[10] = { 0x4C | H, 0x47, 0x4D, 0x4D, 0x4D, 0x4D, 0x4D, 0x4D, 0x47 | H, 0x4C };   /* ◄ ... ► */
static const int kCmdDiv[10] = { 0x54, 0x4D, 0x55, 0x4D, 0x4D, 0x4D, 0x4D, 0x55 | H, 0x4D, 0x54 | H };
static const int kCmdMid[10] = { 0x4E, 0, 0x4F, 0, 0, 0, 0, 0x4F | H, 0, 0x4E | H };
static const int kCmdBot[10] = { 0x4C | H | V, 0x4D | V, 0x55 | V, 0x4D | V, 0x4D | V, 0x4D | V, 0x4D | V, 0x55 | H | V, 0x4D | V, 0x4C | V };
#undef H
#undef V

static void cmd_row(const Canvas *cv, const int *row, int first, int count, int x, int y, int h)
{
    for (int k = 0; k < count; k++) {
        const int e = row[first + k];
        win_tile(cv, e & 0xFF, x + 8 * k, y, e & (kFlipH | kFlipV), h);
    }
}

/* The party bar ($0F01 = $08, cursor $0F04: Fight, AB, RUN, ST, Order, Swap) as the GBA's window: AUTO and RUN in
 * the side columns, as on the GBA, and FGHT / STAT / ORDR / SWAP in the middle, words in the GBA's style for the
 * SNES commands it lacks. The actions after Fight ($0F01 = $0C, cursor $0F05: Attack, Defend, the special, Item) as
 * its middle column alone: ATTK / DFND / SPEL / ITEM. The lavender band follows the game's cursor. */
static const char *const kBarWords[4] = { "FGHT", "STAT", "ORDR", "SWAP" };
static const int kBarRow[6] = { 0, -1, -2, 1, 2, 3 };   /* cursor -> middle row, or -1 AUTO / -2 RUN */
static const char *const kActWords[4] = { "ATTK", "DFND", "SPEL", "ITEM" };

static void draw_command(const Canvas *cv, int acts)
{
    const int col0 = acts ? 2 : 0, cols = acts ? 6 : 10, x0 = acts ? kCmdX + 16 : kCmdX;
    int sel = acts ? g_ram[0x0F05] : g_ram[0x0F04];
    if (sel < 0 || sel > (acts ? 3 : 5)) sel = 0;
    gradient(cv, x0, kCmdY, 8 * cols, 72);
    /* the highlight, under the words */
    const int row = acts ? sel : kBarRow[sel];
    if (row >= 0) fill(cv, kCmdX + 24, kCmdY + 16 + 12 * row, 32, 8, s_hilite);
    else if (row == -1) fill(cv, kCmdX + 8, kCmdY + 16, 8, 44, s_hilite);
    else fill(cv, kCmdX + 64, kCmdY + 16, 8, 32, s_hilite);
    for (int k = 0; k < 11; k++) {
        const int *tiles = k == 0 ? kCmdTop : k == 1 ? kCmdDiv : k == 10 ? kCmdBot : kCmdMid;
        if (acts) {
            /* the middle column alone: its own edges at both sides */
            int one[6];
            for (int i = 0; i < 6; i++) one[i] = tiles[2 + i];
            if (k == 0) { one[0] = 0x4C | kFlipH; one[1] = 0x47; one[4] = 0x47 | kFlipH; one[5] = 0x4C; }
            else if (k == 1) { one[0] = 0x54; one[5] = 0x54 | kFlipH; }
            else if (k == 10) { one[0] = 0x4C | kFlipH | kFlipV; one[5] = 0x4C | kFlipV; }
            else { one[0] = 0x4E; one[5] = 0x4E | kFlipH; }
            cmd_row(cv, one, 0, 6, x0, kCmdY + kCmdRowY[k], kCmdRowH[k]);
        } else cmd_row(cv, tiles, col0, cols, x0, kCmdY + kCmdRowY[k], kCmdRowH[k]);
    }
    for (int i = 0; i < 4; i++) small_text(cv, acts ? kActWords[i] : kBarWords[i], kCmdX + 24, kCmdY + 16 + 12 * i);
    if (!acts) {
        static const char kAuto[] = "AUTO", kRun[] = "RUN";
        for (int i = 0; i < 4; i++) small_glyph(cv, gba_code(kAuto[i]), kCmdX + 8, kCmdY + 16 + 12 * i, s_win_rgb[1]);
        for (int i = 0; i < 3; i++) small_glyph(cv, gba_code(kRun[i]), kCmdX + 64, kCmdY + 16 + 12 * i, s_win_rgb[1]);
    }
}

/* A member's name as ASCII from the block (+$40, up to 8 codes); letters the GBA font lacks stay as their SNES codes
 * (high bytes), drawn in the game's glyphs. */
static int member_name(unsigned blk, int codes[8])
{
    int n = 0;
    for (int i = 0; i < 8; i++) {
        const int c = g_ram[blk + 0x40 + i];
        if (!c) break;
        codes[n++] = c;
    }
    while (n && codes[n - 1] == 0x7F) n--;
    return n;
}

/* The header: the 32x32 portrait in its gold frame and "Name LV.nn" in the thin font (GBA 56,8: 16x4 tiles for a
 * name of four letters). A longer name (Definitive, translations) widens it; it stays centred. */
static void draw_header(const Canvas *cv, const Ppu *ppu, unsigned blk)
{
    int codes[8];
    const int n = member_name(blk, codes), name_cells = n > 4 ? n : 4, text = name_cells + 6, cells = 5 + text + 1;
    const int x0 = 128 - 4 * cells, y0 = 8;
    gradient(cv, x0, y0, 8 * cells, 32);
    const int id = portrait_id(blk);
    const int ko = (g_ram[blk + 0x49] & 0x80) || !(g_ram[blk + 0x4E] | g_ram[blk + 0x4F]);
    const uint32_t *pal = ko ? s_port_dim[id] : s_port_rgb[id];
    for (int y = 0; y < 32; y++)
        for (int x = 0; x < 32; x++) if (s_big[id][y][x]) plot(cv, x0 + x, y0 + y, pal[s_big[id][y][x]]);
    for (int c = 0; c < cells; c++) {
        const int x = x0 + 8 * c, last = c == cells - 1;
        int top, bot;
        if (c == 0) { top = 0x4C | kFlipH; bot = 0x4C | kFlipH | kFlipV; win_tile(cv, 0x4E, x, y0 + 8, 0, 8); win_tile(cv, 0x4E, x, y0 + 16, 0, 8); }
        else if (last) { top = 0x4C; bot = 0x4C | kFlipV; win_tile(cv, 0x4E, x, y0 + 8, kFlipH, 8); win_tile(cv, 0x4E, x, y0 + 16, kFlipH, 8); }
        else if (c == 3) { top = 0x50; bot = 0x50 | kFlipV; win_tile(cv, 0x4E, x, y0 + 8, kFlipH, 8); win_tile(cv, 0x4E, x, y0 + 16, kFlipH, 8); }
        else if (c == 4) { top = 0x51; bot = 0x51 | kFlipV; }
        else { top = 0x4D; bot = 0x4D | kFlipV; }
        win_tile(cv, top & 0xFF, x, y0, top & (kFlipH | kFlipV), 8);
        win_tile(cv, bot & 0xFF, x, y0 + 24, bot & (kFlipH | kFlipV), 8);
    }
    /* "Name" padded to four, a space, "LV." and the level */
    const int tx = x0 + 40, ty = y0 + 8;
    if (!s_ctable) load_char_table();
    for (int i = 0; i < n; i++) {
        const int ch = snes_char((unsigned)codes[i]), g = ch > 0 && s_english ? gba_code(ch) : -1;
        if (g >= 0) large_glyph(cv, g, tx + 8 * i, ty, s_win_rgb[1]);
        else if (ch != ' ') {
            /* a letter the GBA font lacks: the game's own glyph */
            snes_cell(cv, ppu, s_ctop[codes[i]], tx + 8 * i, ty);
            snes_cell(cv, ppu, s_cbot[codes[i]], tx + 8 * i, ty + 8);
        }
    }
    char lv[8];
    snprintf(lv, sizeof lv, "LV.%u", (unsigned)g_ram[blk + 0x4A] % 100);
    for (int i = 0; lv[i]; i++) large_glyph(cv, gba_code(lv[i]), tx + 8 * (name_cells + 1 + i), ty, s_win_rgb[1]);
}

/* An empty GBA message-style window, three tiles tall. */
static void line_window(const Canvas *cv, int x0, int y0, int cells)
{
    gradient(cv, x0, y0, 8 * cells, 24);
    for (int c = 0; c < cells; c++) {
        const int x = x0 + 8 * c;
        if (c == 0) { win_tile(cv, 0x4C, x, y0, kFlipH, 8); win_tile(cv, 0x4E, x, y0 + 8, 0, 8); win_tile(cv, 0x4C, x, y0 + 16, kFlipH | kFlipV, 8); }
        else if (c == cells - 1) { win_tile(cv, 0x4C, x, y0, 0, 8); win_tile(cv, 0x4E, x, y0 + 8, kFlipH, 8); win_tile(cv, 0x4C, x, y0 + 16, kFlipV, 8); }
        else { win_tile(cv, 0x4D, x, y0, 0, 8); win_tile(cv, 0x4D, x, y0 + 16, kFlipV, 8); }
    }
}

/* The number a spell's effect routine starts with (LDX #n), from the handler table $84:CE5D; 0 when it has none. */
static unsigned effect_amount(int effect)
{
    const uint8_t *t = RomPtr(0x84CE5Du + (uint32_t)effect * 2);
    uint32_t pc = 0x840000u | (uint32_t)(t[0] | t[1] << 8);
    const uint8_t *p = RomPtr(pc);
    if (p[0] == 0xAD && p[3] == 0x10 && p[5] == 0x4C) { pc += 8; p += 8; }   /* Jolt's first asks which kind of cast it is */
    uint16 v;
    if (p[0] != 0xA2) return 0;
    return BofDeBalanceOp(pc, &v) ? v : (unsigned)(p[1] | p[2] << 8);
}

/* What a spell does, in our words, from the running game's own record (17 bytes at $8B:900C: +8 the flags, bit 0 all
 * targets, bit 6 usable in battle; +$0A the element; +$0F the effect) and its effect routine. At most 30 letters. */
static int spell_line(int id, char out[40])
{
    static const struct { uint8_t effect; const char *text; } kSay[] = {
        { 0x05, "Revives an ally with 1 HP." },      { 0x06, "Revives an ally with full HP." }, { 0x07, "Cures every status ailment." },
        { 0x08, "Raises an ally's defense." },       { 0x09, "Raises the party's defense." },   { 0x0A, "Cuts magic damage to an ally." },
        { 0x0B, "Reflects one spell back." },        { 0x0C, "Raises an ally's speed." },       { 0x0D, "Raises an ally's fate a lot." },
        { 0x0E, "Raises an ally's attack a lot." },  { 0x0F, "Puts an enemy to sleep." },       { 0x10, "Seals an enemy's magic." },
        { 0x11, "Lowers an enemy's speed." },        { 0x12, "Blocks one spell on an ally." },  { 0x2A, "May kill an enemy outright." },
        { 0x2B, "May stop an enemy for a while." },  { 0x2C, "Drains HP from an enemy." },      { 0x2D, "Drains AP from an enemy." },
        { 0x49, "Lets the party run away." },        { 0x4F, "Keeps enemies away on the map." },
    };
    static const struct { uint8_t bit; const char *name; } kElement[] = {
        { 0x40, "Fire" }, { 0x20, "Ice" }, { 0x10, "Bolt" }, { 0x80, "Holy" }, { 0x02, "Wind" }, { 0x01, "Earth" },
    };
    const uint8_t *r = RomPtr(0x8B900Cu + (uint32_t)id * 17);
    const int all = r[8] & 0x01, e = r[0x0F];
    if (!(r[8] & 0x40)) { snprintf(out, 40, "Not for battles."); return 1; }
    if (e == 0x03) { snprintf(out, 40, "Restores all HP: %s.", all ? "all allies" : "one ally"); return 1; }
    for (size_t i = 0; i < sizeof kSay / sizeof kSay[0]; i++)
        if (kSay[i].effect == e) { snprintf(out, 40, "%s", kSay[i].text); return 1; }
    const unsigned n = e < 0x4E ? effect_amount(e) : 0;
    if (!n || (e >= 0x35 && e <= 0x39)) return 0;   /* Gobi's sea magic and what the game never lists */
    if (e <= 0x04) { snprintf(out, 40, "Restores %u HP: %s.", n, all ? "all allies" : "one ally"); return 1; }
    const char *what = "Magic";
    for (size_t i = 0; i < sizeof kElement / sizeof kElement[0]; i++) if (r[0x0A] & kElement[i].bit) { what = kElement[i].name; break; }
    const int undead = e >= 0x13 && e <= 0x15;
    snprintf(out, 40, "%s, power %u: %s.", undead ? "Holy" : what, n, undead ? all ? "all undead" : "one undead" : all ? "all enemies" : "one enemy");
    return 1;
}

/* One line about the spell under the cursor, across the top of the battle as on the GBA. The GBA's own words, so only in
 * English; with the Definitive balance, which changes what spells do, ours from what they do now. */
static void spell_window(const Canvas *cv)
{
    if (s_spell_at < 0 || s_spell_at >= kSpells || !s_english) return;
    if (BofDeBalanceOn()) {
        char line[40];
        if (!spell_line(s_spell_at, line)) return;
        line_window(cv, 0, 8, 32);
        small_text(cv, line, 8, 16);
        return;
    }
    const uint8_t *d = s_desc[s_spell_at];
    if (!d[0] || (d[0] == 0x2D && d[1] == 0x5C)) return;   /* "Dummy" */
    line_window(cv, 0, 8, 32);
    for (int k = 0; d[k]; k++) small_glyph(cv, d[k], 8 + 8 * k, 16, s_win_rgb[1]);
}

/* The same with its text centred, right-aligned to x1 or left from x0. */
static void message_window(const Canvas *cv, const char *text, int x0, int x1, int y0)
{
    const int n = (int)strlen(text), inner = n + 4 > 8 ? n + 4 : 8, cells = inner + 2;
    if (x1 > 0) x0 = x1 - 8 * cells;
    if (x0 < 0) x0 = 0;
    line_window(cv, x0, y0, cells);
    small_text(cv, text, x0 + 8 + 4 * (inner - n), y0 + 8);
}

/* The same window holding the first text line of a game window in the game's own glyphs (four tiles tall). */
static void glyph_window(const Canvas *cv, const Ppu *ppu, const Win *w, int x1, int y0)
{
    for (int r = w->r0 + 1; r + 1 < w->r1; r++) {
        int a = -1, b = -1;
        for (int c = w->c0 + 1; c < w->c1; c++) {
            const int t = tile_at(r, c);
            if (t == kFill || t == 0x7F || is_hedge(t) || is_vedge(t) || t == kCorner) continue;
            if (a < 0) a = c;
            b = c;
        }
        if (a < 0) continue;
        const int n = b - a + 1, inner = n + 4 > 8 ? n + 4 : 8, cells = inner + 2;
        int x0 = x1 - 8 * cells;
        if (x0 < 0) x0 = 0;
        gradient(cv, x0, y0, 8 * cells, 32);
        for (int c = 0; c < cells; c++) {
            const int x = x0 + 8 * c, l = c == 0, rt = c == cells - 1;
            if (l || rt) {
                win_tile(cv, 0x4C, x, y0, l ? kFlipH : 0, 8);
                win_tile(cv, 0x4E, x, y0 + 8, l ? 0 : kFlipH, 8);
                win_tile(cv, 0x4E, x, y0 + 16, l ? 0 : kFlipH, 8);
                win_tile(cv, 0x4C, x, y0 + 24, (l ? kFlipH : 0) | kFlipV, 8);
            } else { win_tile(cv, 0x4D, x, y0, 0, 8); win_tile(cv, 0x4D, x, y0 + 24, kFlipV, 8); }
        }
        const int tx = x0 + 8 + 4 * (inner - n);
        for (int k = 0; k < n; k++) {
            snes_cell(cv, ppu, s_map[r][a + k], tx + 8 * k, y0 + 8);
            snes_cell(cv, ppu, s_map[r + 1][a + k], tx + 8 * k, y0 + 16);
        }
        return;
    }
}

/* ---------------------------------------------------------------- the frame */

enum { kStateOther, kStateBar, kStateActs, kStateEnemy, kStateAlly, kStateMember };

static int battle_state(void)
{
    const uint8_t *r = g_ram;
    if (r[0x0F01] == 0x08) return r[0x0F02] == 0x04 ? kStateOther : kStateBar;   /* 4: cancel is closing the bar */
    if (r[0x0F01] == 0x0C && r[0x0F0C] == 0x04) return kStateActs;
    if (r[0x0F01] == 0x12 && r[0x0F0C] == 0x00 && r[0x0F06] == 0x06) return kStateEnemy;
    if (r[0x0F01] == 0x0C && (r[0x0F04] == 4 || (r[0x0F04] == 5 && r[0x0F02] == 0))) return kStateMember;   /* ORDR, SWAP: whom */
    if (r[0x0F01] == 0x18 && r[0x0F02] == 0x06) return kStateAlly;
    return kStateOther;
}

/* The frames between the command screens (issue #5). While commands are chosen, the game animates its own strip
 * windows between one screen and the next: the icon bar opening at the start of a turn ($0F01 = $02-$06), the bar
 * giving way to the actions ($0A, then $0C until $0F0C = 4), the actions going back to the bar ($0E), a sub-menu
 * opening and closing ($10, $14), the pause after an action is chosen ($26), the member box sliding to the next
 * member ($0A), and the windows closing once every command is in ($1E while $0F02 is 0 or 2, before any action
 * plays). Those frames belong to the GBA screens on either side of them, so they are drawn the same way: the strip
 * holds only the panels, and only a window that reaches above the strip (a list, a description) shows.
 * Cancel on the bar closes it ($08 with $0F02 = 4) and the game then waits in $02 for confirm, as it does after a
 * round: the box goes away with the bar, or it would look open and dead (issue 13). STAT, ORDR and SWAP are $0C too,
 * with the bar's cursor ($0F04) on 3-5; they are screens of their own, so the game's windows show.
 * A sub-menu that is up ($12: the item icons, a list, a spell's target) and everything after the commands keep the
 * game's own windows in the GBA style, as before. */
static int command_transition(void)
{
    const uint8_t *r = g_ram;
    switch (r[0x0F01]) {
    case 0x08: case 0x02: case 0x04: case 0x06: case 0x0A: case 0x0E: case 0x10: case 0x14: case 0x26: return 1;
    case 0x0C: return r[0x0F04] < 3 || (r[0x0F04] == 5 && r[0x0F02] == 0x02);   /* SWAP: its list opening */
    case 0x1E: return r[0x0F02] <= 0x02;
    default: return 0;
    }
}

/* The command screen shown last (kStateBar or kStateActs, or -1): held over the frames between it and the next
 * screen, so the GBA command window does not blink out while the game swaps its own windows. */
static int s_hold = -1;

static int s_logged = -1;

static void battle_faces(const Canvas *cv);

int BofGbaUiDraw(uint32_t *px, int stride, int w, int h)
{
    const Ppu *ppu = g_ppu;
    if (!BofGbaUiActive() || !ppu || !(g_ram[0x0088] & 0x80) || PPU_forcedBlank(ppu) || !PPU_brightness(ppu)) return 0;
    if ((ppu->bgmode & 7) != 1 || (ppu->hScroll[1] & 0x3FF) != 0) return 0;
    if (!s_ctable) load_char_table();
    s_english = !strcmp(BofLangCode(), "en");
    s_vs = ppu->vScroll[1] & 0x3FF;
    if (s_vs & 0x300) s_vs -= 0x400;   /* a small negative scroll */
    memset(s_map, 0, sizeof s_map);
    for (int y = 0; y < 224; y++) {
        const int row = cell_row_of(y), line = (y + s_vs + 1) & 0x3FF;
        for (int c = 0; c < 32; c++) s_map[row][c] = map_entry(ppu, 1, c, line >> 3);
    }
    /* The member boxes, all on one bottom row in the strip (box 0 at column 2, or sliding in from 0-4). */
    int slots[4] = { 0 }, box_r = -1, c0 = 2, count = 0;
    static const int kStart[5] = { 2, 1, 3, 0, 4 };
    for (int r = 31; r >= cell_row_of(kStripTop) && box_r < 0; r--)
        for (int i = 0; i < 5 && box_r < 0; i++)
            if (is_box(r, kStart[i])) { box_r = r; c0 = kStart[i]; }
    if (box_r >= 0)
        for (int k = 0; k < 4; k++) if (is_box(box_r, c0 + 7 * k)) { slots[k] = 1; count++; }
    /* A window opening over the boxes covers them one after another; until the last is gone, its rest is still a box. */
    static int s_box_r = -1, s_box_c0, s_box_slots[4], s_box_count;
    if (box_r >= 0) { s_box_r = box_r; s_box_c0 = c0; s_box_count = count; memcpy(s_box_slots, slots, sizeof slots); }
    else if (s_box_r >= 7) {
        /* a piece as high as a box, no wider, at the left or right edge of a box that was there; a piece anywhere else
         * belongs to a wide window that took the boxes' place */
        int rest = 0, wide = 0;
        trace_windows(-1);
        for (int i = 0; i < s_nwins; i++) {
            const Win *b = &s_wins[i];
            if (b->r0 != s_box_r - 7 || b->r1 != s_box_r) continue;
            int hit = 0;
            for (int k = 0; k < 4; k++)
                hit |= s_box_slots[k] && b->c1 - b->c0 <= 6 && (b->c0 == s_box_c0 + 7 * k || b->c1 == s_box_c0 + 7 * k + 6);
            if (hit) rest = 1; else wide = 1;
        }
        if (rest && !wide) { box_r = s_box_r; count = s_box_count; memcpy(slots, s_box_slots, sizeof slots); }
        else s_box_r = -1;
    }
    trace_windows(box_r);

    Canvas cv = { px, stride, w, h, 0, PPU_brightness(ppu) };
    const int fw = w / 2;
    cv.ox = fw > 256 ? 2 * ((fw - 256) / 2) : 0;

    const int state = battle_state();
    const int transition = state == kStateOther && command_transition();
    if (state == kStateBar || state == kStateActs) s_hold = state;
    else if (!transition || g_ram[0x0F01] == 0x02 || g_ram[0x0F01] == 0x08) s_hold = -1;
    const int panel_y = box_r >= 0 ? 8 * (box_r - 2) - 1 - s_vs + 2 : kPanelY;
    int drew = 0;
    static int s_prev_state = -1;
    if (state != kStateOther || transition) {
        /* The GBA's way: the strip holds only the party's panels (every front-row member, as on the GBA); the command
         * windows, the header and the target's name sit over the battle, and the game's windows in the strip are
         * hidden. A window that reaches above the strip (the item description) stays, in the GBA style. */
        s_mask_on = 0;
        const int strip_row = cell_row_of(kStripTop) + 1;
        fill(&cv, 0, kStripBlack, 256, 224 - kStripBlack, 0xFF000000u);
        const int raised = state == kStateAlly ? g_ram[0x0F0A] : -1;
        for (int k = 0; k < 4; k++) {
            const unsigned blk = 0x1000u + (unsigned)k * 0xA0u;
            if (fights(k)) draw_panel(&cv, 16 + 56 * k, kPanelY - (k == raised ? 8 : 0), blk);
        }
        reskin_windows(&cv, ppu, strip_row);
        int m = g_ram[0x0F2B];
        if (m > 3 || !g_ram[0x1000 + m * 0xA0]) m = 0;
        if (state == kStateBar || state == kStateActs || (transition && s_hold >= 0)) {
            draw_header(&cv, ppu, 0x1000u + (unsigned)m * 0xA0u);
            draw_command(&cv, (transition ? s_hold : state) == kStateActs);
        } else if (state == kStateEnemy || state == kStateMember) {
            /* the target's name, from the game's own target window (the lowest one in the strip) */
            const Win *best = NULL;
            for (int i = 0; i < s_nwins; i++)
                if (s_wins[i].r0 >= strip_row - 1 && (!best || s_wins[i].r0 > best->r0)) best = &s_wins[i];
            /* Once a target is chosen the game closes this window, over the bar behind it: the name goes away with the
             * first frame of that, or the pieces would show in its place (issue 41). */
            static Win s_target;
            static int s_target_wins, s_target_shut;
            if (state != s_prev_state) { s_target_shut = 0; s_target_wins = s_nwins; if (best) s_target = *best; }
            if (state == kStateEnemy && (!best || s_nwins != s_target_wins || memcmp(best, &s_target, sizeof s_target))) s_target_shut = 1;
            if (s_target_shut) best = NULL;
            char name[24];
            if (best && s_english && window_text(best, name, sizeof name)) message_window(&cv, name, 0, 240, 8);
            else if (best) glyph_window(&cv, ppu, best, 240, 8);
        }
        drew = 1;
    } else {
        /* Everything else: the panels replace the member boxes (phase 2), and every game window is redrawn in the GBA
         * style in front of them. */
        s_mask_on = 1;
        if (s_nwins) leftovers(&cv, ppu, box_r);   /* under the panels */
        if (box_r >= 0 && slots[0]) {
            const int box_top = box_r - 7;
            for (int y = kStripTop; y < 224; y++) {
                const int row = cell_row_of(y);
                if (row < box_top || row > box_r) continue;
                for (int x = 0; x < 256; x++) plot(&cv, x, y, 0xFF000000u);
            }
            int members[4] = { -1, -1, -1, -1 };
            if (count == 1) {
                int m = g_ram[0x0F2B];
                if (m > 3 || g_ram[0x1000 + m * 0xA0] == 0) m = 0;
                members[0] = m;
            } else {
                for (int k = 0; k < 4; k++) if (slots[k]) members[k] = k;
            }
            for (int k = 0; k < 4; k++) {
                if (members[k] < 0) continue;
                const unsigned blk = 0x1000u + (unsigned)members[k] * 0xA0u;
                if (fights(members[k])) draw_panel(&cv, 16 + 56 * k, panel_y, blk);
            }
            drew = 1;
        }
        s_mask_on = 0;
        reskin_windows(&cv, ppu, -1);
        spell_window(&cv);
        battle_faces(&cv);
        if (s_nwins) drew = 1;
    }
    s_prev_state = state;
    if (getenv("BOF_HUD_LOG") && s_logged != (g_ram[0x0F01] << 12 | state << 8 | count << 4 | s_nwins)) {
        s_logged = g_ram[0x0F01] << 12 | state << 8 | count << 4 | s_nwins;
        fprintf(stderr, "[gbaui] f=%d $0F01=%02X state %d%s, %d box(es) (bottom row %d), %d window(s):", snes_frame_counter,
                g_ram[0x0F01], state, transition ? " (between screens)" : "", count, box_r, s_nwins);
        for (int i = 0; i < s_nwins; i++) fprintf(stderr, " %d,%d-%d,%d%s", s_wins[i].r0, s_wins[i].c0, s_wins[i].r1, s_wins[i].c1, s_wins[i].full ? "" : "p");
        fputc('\n', stderr);
    }
    return drew;
}

/* The game's own faces in the windows of the action phase (the damage window's, issue 13), as in the menus: character
 * id n is tiles $280 + 16n on, 4x4. Drawn after the windows, so nothing covers them. */
/* The soldiers who join for a while (ids 8-10) have no face slot of their own: the game puts them in Ox's, tiles
 * $2B0-$2BF, and the second and third swap a few tiles for their own ones in Gobi's (issue 43; read from the map of the
 * party list with each of them). Tile k (0-15) of soldier id's face. */
static int soldier_tile(int id, int k)
{
    if (id == 9) return k == 9 ? 0x2C3 : k >= 12 && k <= 14 ? 0x2C0 + k - 12 : 0x2B0 + k;
    if (id == 10) return k == 11 ? 0x2C8 : k >= 12 ? 0x2C4 + k - 12 : 0x2B0 + k;
    return 0x2B0 + k;
}

/* Whether those tiles hold soldiers now: one is in the party, and Ox, who joins much later, is not. */
static int soldiers_here(void)
{
    int soldier = 0;
    for (unsigned b = 0x1000; b < 0x1500; b += 0xA0) {
        if (!g_ram[b] || !g_ram[b + 0x4A]) continue;
        if (g_ram[b + 0x0E] == 3) return 0;
        if (g_ram[b + 0x0E] >= 8 && g_ram[b + 0x0E] <= 10) soldier = 1;
    }
    return soldier;
}

/* A soldier's face over cell (r, c) of a battle window: his id and the face's tile there, or 0. At least one more
 * cell of the same face has to show; the one with the most cells in place is his. */
static int battle_soldier(int r, int c, int *tile)
{
    const int t = s_map[r][c] & 0x3FF;
    int best = 0, best_n = 1;
    for (int id = 8; id <= 10; id++)
        for (int k = 0; k < 16; k++) {
            if (soldier_tile(id, k) != t) continue;
            int n = 0;
            for (int j = 0; j < 16; j++) n += tile_at(r - (k >> 2) + (j >> 2), c - (k & 3) + (j & 3)) == soldier_tile(id, j);
            if (n > best_n) { best_n = n; best = id; *tile = k; }
        }
    return best;
}

static void battle_faces(const Canvas *cv)
{
    const int soldiers = soldiers_here();
    for (int r = 0; r < 32; r++)
        for (int c = 0; c < 32; c++) {
            /* cell by cell, so a face partly behind another window is the GBA's too; a face's cell has another one
             * of the same face beside it, above or below */
            const int t = s_map[r][c] & 0x3FF;
            int id = (t - 0x280) >> 4, tx = t & 3, ty = (t >> 2) & 3;
            if (t < 0x280 || id >= 8 || (s_map[r][c] & (kFlipH | kFlipV))) continue;
            if (soldiers && t >= 0x2B0 && t <= 0x2C8) {
                int k = 0;
                if (!(id = battle_soldier(r, c, &k))) continue;
                tx = k & 3; ty = k >> 2;
            } else if (!(tx && tile_at(r, c - 1) == t - 1) && !(tx < 3 && tile_at(r, c + 1) == t + 1)
                && !(ty && tile_at(r - 1, c) == t - 4) && !(ty < 3 && tile_at(r + 1, c) == t + 4)) continue;
            for (int y = 0; y < 8; y++)
                for (int x = 0; x < 8; x++) plot(cv, 8 * c + x, row_y(r) + y, s_port_rgb[id][s_big[id][8 * ty + y][8 * tx + x]]);
        }
}

/* Up, Down, L and R in the GBA command windows (issues 13 and 30). The game's own bar is one row that only knows Left
 * and Right, so each of these goes to it together with one press of Right, and where the game has worked out the new
 * cursor ($83:BF96, BofGbaUiBarMove) it becomes the command meant. One press moves once and sounds once, and nothing is
 * passed on the way: a confirm pressed early cannot start AUTO or RUN. The hook goes by the buttons the game reads, so
 * a rewind, a replay and the other side of a net game see the same. */
enum { kPadUp = 0x0010, kPadDown = 0x0020, kPadRight = 0x0080, kPadL = 0x0400, kPadR = 0x0800 };

static int bar_target(int acts, int cur, unsigned pad)
{
    static const int kRows[4] = { 0, 3, 4, 5 };
    if (cur > (acts ? 3 : 5)) return cur;
    if (pad & (kPadUp | kPadDown)) {
        const int step = pad & kPadDown ? 1 : 3;
        if (acts) return (cur + step) & 3;
        return kBarRow[cur] < 0 ? 0 : kRows[(kBarRow[cur] + step) & 3];   /* from AUTO and RUN to FGHT */
    }
    if (acts) return cur;
    return pad & kPadL ? 1 : pad & kPadR ? 2 : cur;   /* AUTO, RUN */
}

/* $83:BF96, the bar's cursor step: A = the new cursor, Y = its byte in page $0F00, $0CAA/$0CAB = the pad. */
uint32 BofGbaUiBarMove(CpuState *cpu, uint32 pc24)
{
    (void)pc24;
    if (!BofGbaUiActive() || !(g_ram[0x0088] & 0x80)) return 0;
    const int state = battle_state(), acts = state == kStateActs, y = cpu->Y & 0xFF;
    if ((state != kStateBar && !acts) || y != (acts ? 5 : 4)) return 0;
    const unsigned hi = g_ram[0x0CAB], lo = g_ram[0x0CAA];
    const unsigned pad = (hi & 0x08 ? kPadUp : 0) | (hi & 0x04 ? kPadDown : 0) | (lo & 0x20 ? kPadL : 0) | (lo & 0x10 ? kPadR : 0);
    const int cur = g_ram[0x0F00 + y];
    if (pad && !(hi & 0x02)) {
        const int to = bar_target(acts, cur, pad);
        if (to != cur) cpu->A = (uint16)((cpu->A & 0xFF00) | to);
    }
    return 0;
}

uint32_t BofGbaUiTitleInputs(uint32_t human)
{
    enum { kKeys = kPadUp | kPadDown | kPadL | kPadR, kRepeatFirst = 22, kRepeat = 8, kSettle = 16 };
    static uint16_t was, want;
    static int hold, wait, from, age, tries, screen, fresh;
    const uint16_t pad = SnesInputSeat(human, 0), keys = pad & kKeys;
    const int state = BofGbaUiActive() && (g_ram[0x0088] & 0x80) ? battle_state() : kStateOther;
    if ((state != kStateBar && state != kStateActs) || state != screen || (pad & 0x0FFF & ~kKeys)) {
        screen = state; was = keys; want = 0; hold = wait = age = tries = fresh = 0;
        return 0;
    }
    const int acts = state == kStateActs, cur = g_ram[acts ? 0x0F05 : 0x0F04];
    const int one = keys && !(keys & (keys - 1)), updown = keys & (kPadUp | kPadDown);
    age = keys && keys == was ? age + 1 : 0;
    if (one && (keys != was || (updown && age >= kRepeatFirst && (age - kRepeatFirst) % kRepeat == 0))) {
        want = keys; fresh = 1; tries = 0;
    }
    was = keys;
    if (hold > 0) { hold--; return SnesInputPackSeat(want | kPadRight, 0); }
    if (wait > 0) {   /* the game has to see Right let go, and may be busy: try again if the cursor stays */
        wait--;
        if (cur == from || wait > kSettle - 2) return 0;
        wait = 0;
        if (!fresh) want = 0;
    }
    if (!want) return 0;
    if (bar_target(acts, cur, want) == cur || ++tries > 4) { want = 0; return 0; }
    from = cur; hold = 1; wait = kSettle; fresh = 0;
    return SnesInputPackSeat(want | kPadRight, 0);
}

/* Mouse cells of the GBA command windows (src/bof_mouse.c), in the 256x224 picture: the cursor index under (x, y), or
 * -1. kind 0: the party bar, 1: the actions after Fight. */
int BofGbaUiCommandAt(int kind, int x, int y)
{
    if (!BofGbaUiActive()) return -2;
    if (y < kCmdY + 14 || y >= kCmdY + 62) return -1;
    const int row = (y - (kCmdY + 14)) / 12;
    if (kind == 1) return x >= kCmdX + 16 && x < kCmdX + 64 && row < 4 ? row : -1;
    if (x >= kCmdX + 4 && x < kCmdX + 20) return 1;                 /* AUTO */
    if (x >= kCmdX + 60 && x < kCmdX + 76) return 2;                /* RUN */
    if (x >= kCmdX + 20 && x < kCmdX + 60 && row < 4) { static const int kRow[4] = { 0, 3, 4, 5 }; return kRow[row]; }
    return -1;
}

/* ---------------------------------------------------------------- Portraits: GBA (portraits.txt)
 *
 * The SNES game's own 32x32 faces, outside battle: the party list under the field menu bar, Equip, Magic, the status
 * sheet (ST), Order and Swap (any other screen that shows them the same way gets them too). Every one is the same 4x4 block of BG1 or BG2 tiles: character id n is
 * tiles $280 + 16n ... $28F + 16n, laid row by row, all in one palette (verified in VRAM dumps of each screen: the
 * game loads each member's face into the slot of its id, wherever the screen puts it). The GBA's 32x32 face of the
 * same id (its ids are the SNES ones, as the battle panels use) is drawn 1:1 over it, pixel for pixel in the same
 * square, so nothing else on the screen moves or is covered. A pixel of the face that a layer in front of it hides
 * (a window opened over the list) stays hidden: each pixel is checked against the layers the PPU draws in front. */

enum { kPortTile0 = 0x280, kPortIds = 8 };

int BofGbaPortraitsActive(void) { return s_ports && s_status == kGbaOk; }

/* The colour index (0 transparent) of BG layer `layer` at picture pixel (x, y), and its tile's priority bit. Mode 1:
 * BG1 and BG2 are 4bpp, BG3 2bpp; 16x16 tiles are not used by this game's menus and count as transparent. */
static int bg_pixel(const Ppu *ppu, int layer, int x, int y, int *prio)
{
    *prio = 0;
    if (PPU_bigTiles(ppu, layer)) return 0;
    const int mx = (x + (ppu->hScroll[layer] & 0x3FF)) & 0x3FF, my = (y + (ppu->vScroll[layer] & 0x3FF) + 1) & 0x3FF;
    const uint16_t e = map_entry(ppu, layer, mx >> 3, my >> 3);
    *prio = (e >> 13) & 1;
    const int bpp = layer < 2 ? 4 : 2;
    const int fx = (e & kFlipH) ? 7 - (mx & 7) : (mx & 7), fy = (e & kFlipV) ? 7 - (my & 7) : (my & 7);
    const unsigned base = PPU_bgTileAdr(ppu, layer) + (unsigned)(e & 0x3FF) * (unsigned)(bpp * 4);
    const uint16_t p01 = ppu->vram[(base + (unsigned)fy) & 0x7FFF];
    int v = ((p01 >> (7 - fx)) & 1) | ((p01 >> (15 - fx)) & 1) << 1;
    if (bpp == 4) {
        const uint16_t p23 = ppu->vram[(base + 8u + (unsigned)fy) & 0x7FFF];
        v |= ((p23 >> (7 - fx)) & 1) << 2 | ((p23 >> (15 - fx)) & 1) << 3;
    }
    return v;
}

/* Whether a layer the PPU draws in front of the face (mode 1, main screen) shows an opaque pixel at (x, y). */
static int face_hidden(const Ppu *ppu, int layer, int prio, int x, int y)
{
    const unsigned on = ppu->screenEnabled[0];
    int p;
    const int other = layer ^ 1;   /* BG1 over BG2 at the same priority; a high BG2 over a low BG1 */
    if ((on & (1u << other)) && bg_pixel(ppu, other, x, y, &p) &&
        (other == 0 ? p >= prio : (p && !prio))) return 1;
    if ((on & 4u) && PPU_bg3priority(ppu) && bg_pixel(ppu, 2, x, y, &p) && p) return 1;   /* BG3 high, in front of all */
    return 0;
}

/* Character id of the face whose top-left cell is (col, row) of `layer`'s map, or -1. */
static int face_at(const Ppu *ppu, int layer, int col, int row, int soldiers)
{
    const uint16_t e0 = map_entry(ppu, layer, col, row);
    const int t0 = e0 & 0x3FF;
    if (t0 < kPortTile0 || t0 >= kPortTile0 + 16 * kPortIds || (t0 - kPortTile0) & 15 || (e0 & (kFlipH | kFlipV))) return -1;
    if (soldiers && t0 == soldier_tile(8, 0)) {
        for (int id = 8; id <= 10; id++) {
            int k = 1;
            while (k < 16 && map_entry(ppu, layer, col + (k & 3), row + (k >> 2)) == ((e0 & 0xFC00) | soldier_tile(id, k))) k++;
            if (k == 16) return id;
        }
        return -1;
    }
    for (int k = 1; k < 16; k++) {
        const uint16_t e = map_entry(ppu, layer, col + (k & 3), row + (k >> 2));
        if ((e & 0x3FF) != t0 + k || (e & 0xFC00) != (e0 & 0xFC00)) return -1;
    }
    return (t0 - kPortTile0) >> 4;
}

/* A shop darkens the faces of those who cannot wear the item, by a darker palette: the GBA's face follows. */
static int face_dark(const Ppu *ppu, uint16_t e)
{
    int top = 0;
    for (int i = 1; i < 16; i++) {
        const uint16_t c = ppu->cgram[(((e >> 10) & 7) * 16 + i) & 0xFF];
        for (int k = 0; k < 15; k += 5) if (((c >> k) & 31) > top) top = (c >> k) & 31;
    }
    return top < 20;
}

static int s_ports_logged = -1;

int BofGbaPortraitsDraw(uint32_t *px, int stride, int w, int h)
{
    const Ppu *ppu = g_ppu;
    if (!BofGbaPortraitsActive() || !ppu || PPU_forcedBlank(ppu) || !PPU_brightness(ppu)) return 0;
    if (PPU_mode(ppu) != 1 || (g_ram[0x0088] & 0x80)) return 0;   /* the field's menus (battle has no faces here) */
    Canvas cv = { px, stride, w, h, 0, PPU_brightness(ppu) };
    const int fw = w / 2;
    cv.ox = fw > 256 ? 2 * ((fw - 256) / 2) : 0;
    s_mask_on = 0;
    const int soldiers = soldiers_here();
    int drew = 0, found = 0;
    for (int layer = 0; layer < 2; layer++) {
        if (!(ppu->screenEnabled[0] & (1u << layer))) continue;
        const int hs = ppu->hScroll[layer] & 0x3FF, vs = ppu->vScroll[layer] & 0x3FF;
        /* every map cell that can reach the picture (with the scroll's fine offset) */
        for (int r = 0; r < 30; r++)
            for (int c = 0; c < 33; c++) {
                const int col = ((hs >> 3) + c) & 63, row = (((vs + 1) >> 3) + r) & 63;
                const int id = face_at(ppu, layer, col, row, soldiers);
                if (id < 0) continue;
                found |= 1 << id;
                const int x0 = ((hs >> 3) + c) * 8 - hs, y0 = ((((vs + 1) >> 3) + r) * 8) - (vs + 1);
                const int prio = (map_entry(ppu, layer, col, row) >> 13) & 1;
                const uint32_t *pal = face_dark(ppu, map_entry(ppu, layer, col, row)) ? s_port_dim[id] : s_port_rgb[id];
                for (int y = 0; y < 32; y++)
                    for (int x = 0; x < 32; x++) {
                        const int sx = x0 + x, sy = y0 + y;
                        if (sx < 0 || sx > 255 || sy < 0 || sy > 223 || face_hidden(ppu, layer, prio, sx, sy)) continue;
                        plot(&cv, sx, sy, pal[s_big[id][y][x]]);
                    }
                drew = 1;
            }
    }
    if (getenv("BOF_HUD_LOG") && s_ports_logged != found) {
        s_ports_logged = found;
        fprintf(stderr, "[gbaui] portraits: ids drawn mask %02x\n", found);
    }
    return drew;
}

/* ---------------------------------------------------------------- wiring */

void BofGbaUiOnMachineReady(void)
{
    if (!snes_mod_hook_arm(0x83BF96u, true)) fprintf(stderr, "[gbaui] no mod_hook at $83BF96 in this build\n");
    char word[16];
    read_first_line("battle_ui.txt", word, sizeof word);
    const char *e = getenv("BOF_BATTLE_UI");   /* tests; never saved */
    if (e) snprintf(word, sizeof word, "%s", e);
    s_gba = !strcmp(word, "gba");
    read_first_line("gba_colors.txt", word, sizeof word);
    e = getenv("BOF_GBA_COLORS");   /* tests; never saved */
    if (e) snprintf(word, sizeof word, "%s", e);
    s_colors = strcmp(word, "gba") != 0;
    read_first_line("portraits.txt", word, sizeof word);
    e = getenv("BOF_PORTRAITS");   /* tests; never saved */
    if (e) snprintf(word, sizeof word, "%s", e);
    s_ports = !strcmp(word, "gba");
    read_first_line("icons.txt", word, sizeof word);
    e = getenv("BOF_ICONS");   /* tests; never saved */
    if (e) snprintf(word, sizeof word, "%s", e);
    s_icons = !strcmp(word, "gba");
    read_first_line("gba_rom.txt", s_path, sizeof s_path);
    e = getenv("BOF_GBA_ROM");
    if (e) snprintf(s_path, sizeof s_path, "%s", e);
    s_status = load_rom(s_path);
    update_label();
    if (s_status != kGbaNotSet && (s_gba || s_ports || s_icons || s_status != kGbaOk)) log_status();

    SnesSettingItem it;
    memset(&it, 0, sizeof it);
    it.kind = kSnesSetting_Choice;
    it.label = "BATTLE UI";
    it.choices = kUiTexts;
    it.count = 2;
    it.get = ui_get;
    it.set = ui_set;
    it.dimmed = ui_dimmed;
    it.help = "GBA: the party's status panels from the Game Boy Advance version along the bottom of battles. Needs your "
              "own Breath of Fire (USA) GBA ROM (the GBA ROM row below, or the Companion); until then it stays SNES. "
              "Only the picture changes. Applies at once.";
    snes_settings_menu_add(&it);

    memset(&it, 0, sizeof it);
    it.kind = kSnesSetting_Choice;
    it.label = "GBA COLOURS";
    it.choices = kColorTexts;
    it.count = 2;
    it.get = colors_get;
    it.set = colors_set;
    it.dimmed = ui_dimmed;
    it.indent = 1;
    it.help = "The colours of the GBA panels. The GBA's art was made for its unlit screen, so on a modern monitor it can look "
              "bright and saturated. CORRECTED (default): a standard GBA screen colour "
              "correction, softer and warmer (gold turns tan, blue turns teal). AS ON THE GBA: the ROM's colours unchanged. Only the GBA art changes, never the SNES picture. Applies at once.";
    snes_settings_menu_add(&it);

    memset(&it, 0, sizeof it);
    it.kind = kSnesSetting_Choice;
    it.label = "PORTRAITS";
    it.choices = kUiTexts;
    it.count = 2;
    it.get = ports_get;
    it.set = ports_set;
    it.dimmed = ui_dimmed;
    it.indent = 1;
    it.help = "GBA: the party's faces in the menus (the party list, Equip, Magic, ST, Order, Swap) are the Game Boy Advance "
              "version's, the same size and place as the SNES ones. Works with either Battle UI. Needs your own Breath "
              "of Fire (USA) GBA ROM; until then it stays SNES. Applies at once.";
    snes_settings_menu_add(&it);

    memset(&it, 0, sizeof it);
    it.kind = kSnesSetting_Choice;
    it.label = "ICONS";
    it.choices = kUiTexts;
    it.count = 2;
    it.get = icons_get;
    it.set = icons_set;
    it.dimmed = ui_dimmed;
    it.indent = 1;
    it.help = "GBA: items, weapons, armour and spells get the Game Boy Advance version's icons in every list: the bag, "
              "shops, Equip, Magic and battle. With Battle UI on GBA, battles also say what the chosen spell does. "
              "Needs your own Breath of Fire (USA) GBA ROM; until then it stays SNES. Applies at once.";
    snes_settings_menu_add(&it);

#ifdef _WIN32
    memset(&it, 0, sizeof it);
    it.kind = kSnesSetting_Action;
    it.label = s_rom_label;
    it.action = choose_rom;
    it.indent = 1;
    it.help = "A: choose your own Breath of Fire (USA) Game Boy Advance ROM in a file picker. It is checked (size, game "
              "code ABFE, SHA-256) and read in memory only; nothing is copied or stored but its path.";
    snes_settings_menu_add(&it);
#endif
}
