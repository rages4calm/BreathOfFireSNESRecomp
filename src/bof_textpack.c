/* Text packs (trial, issue 15): dialogue in a script the game's 256-letter font cannot hold, such as Chinese.
 *
 * A pack is a UTF-8 text file in the languages folder of the data folder (languages/<name>.tsv) plus a TrueType or
 * OpenType font beside it (languages/<name>.ttf, .otf or .ttc, else the first font there). Both are the player's own;
 * nothing ships with the game. docs/TEXT_PACKS.md has the format. One line replaces one page of dialogue, named by
 * the ROM address where that page starts. Pages the pack does not have stay English.
 *
 * How it works. The game's text reader keeps its place in the message at [$0F42] and writes each letter as two tiles
 * into the map buffer at $7E:2000 (bof_text.c). While that place is inside a page of the pack, the two cells just
 * written are turned into the window's blank tile, mirrored: it looks the same, no other text uses it, and which way
 * it is mirrored says the line (1-3). So the game keeps its own timing, buttons, sounds and scrolling. Each picture
 * then shows where those cells are, and the pack's text is drawn there, inside the window, as much of it as the game
 * has typed. Everything is read from the game's memory each time, nothing is remembered, so save states, rewind and
 * run-ahead need nothing special. With the option off, no cell is touched.
 *
 * Trial limits: dialogue outside battle only, at most three lines a page, and no pages with a name or number the
 * game fills in (codes other than new line, dictionary word, colour and choice). Such lines are left out with a note in
 * the log. Menus, battle text, item names and name entry stay English.
 *
 * Choice: text_pack.txt ("off" or a pack name); launcher row "Text pack", in-game row TEXT PACK (applies at once).
 * Tests: BOF_TEXTPACK=<name> picks a pack for this run (not saved). */
#include "bof_textpack.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dirent.h>
#include <strings.h>
#define _stricmp strcasecmp
#endif

#include "host_paths.h"
#include "snes/cart.h"
#include "snes/ppu.h"
#include "snes/snes.h"
#include "snes_overlay_draw.h"
#include "snes_settings_menu.h"
#include "bof_lang.h"
#include "cpu_state.h"

extern Snes *g_snes;

#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#endif
#include "stb_truetype.h"
#if defined(__clang__)
#pragma clang diagnostic pop
#endif

enum { kMaxPacks = 24, kMaxLines = 3, kMaxSegments = 4, kMaxPageBytes = 512, kMaxFile = 8 << 20, kMaxFont = 64 << 20 };
enum { kBlank = 0x003, kFlipH = 0x4000, kFlipV = 0x8000 };
enum { kWindowCells = 26 };                           /* between the frames of the dialogue window */
enum { kMaskW = 480, kMaskH = 2 * 16 * kMaxLines };   /* canvas pixels: twice the picture's */

typedef struct Page {
    uint32_t start, end;                       /* ROM offsets: the first byte, and the 04 or 01 that ends the page */
    uint8_t column[kMaxLines][kMaxSegments];   /* where the English line's pieces start (pieces: two spaces or more between) */
    char *text;                                /* UTF-8, with "\n" as line feeds and colour switches as \x05 */
} Page;

static Page *s_pages;                          /* by start */
static int s_page_count;

static uint8_t *s_font_data;
static stbtt_fontinfo s_font;
static int s_font_ok, s_size = 12;             /* the font's size in the game's pixels */

static char s_names[kMaxPacks][64], s_choice_buf[kMaxPacks][40];
static const char *s_choice[kMaxPacks];
static int s_pack_count, s_pick;

/* ---------------------------------------------------------------- the original text */

static const uint8_t *rom(void) { return g_snes && g_snes->cart ? g_snes->cart->rom : NULL; }
static uint32_t rom_size(void) { return g_snes && g_snes->cart ? (uint32_t)g_snes->cart->romImageSize : 0; }
static uint32_t rom_offset(unsigned bank, unsigned addr) { return (uint32_t)(bank & 0x7F) * 0x8000u + (addr & 0x7FFF); }

static int letter(unsigned c)   /* the English letters, as in src/bof_tts.c */
{
    if (c >= 0x81 && c <= 0x9A) return 'a' + (int)c - 0x81;
    if (c >= 0xC1 && c <= 0xDA) return 'A' + (int)c - 0xC1;
    switch (c) {
    case 0x7F: return ' ';
    case '>': return '!';
    case '<': return '.';
    case ')': return '\'';
    case '\'': return ':';
    case '%': return ',';
    default: return c >= 0x20 && c < 0x7F ? (int)c : -1;
    }
}

/* Reads the page at `at`: its end, the columns of each line's pieces and its text (with \n and \x05). 0: not a page
 * this trial can replace. */
static int read_page(uint32_t at, Page *p, char *text, size_t cap)
{
    const uint8_t *r = rom();
    const uint32_t size = rom_size();
    size_t n = 0;
    int line = 0, col = 0, piece = 0, spaces = 2;
    memset(p, 0, sizeof *p);
    p->start = at;
    for (uint32_t i = at; i < size && i < at + kMaxPageBytes; i++) {
        const unsigned c = r[i];
        uint8_t one[2] = { (uint8_t)c, 3 };
        const uint8_t *w = one;
        if (c == 0x01 || c == 0x04) { p->end = i; text[n] = 0; return i > at; }
        if (c == 0x02) {
            if (++line >= kMaxLines) return 0;
            col = 0; piece = 0; spaces = 2;
            if (n + 1 < cap) text[n++] = '\n';
            continue;
        }
        if (c == 0x05) { if (n + 1 < cap) text[n++] = 5; continue; }
        if (c == 0x08) { i++; continue; }                       /* a choice: which one */
        if (c == 0x03) {                                        /* a word of the dictionary, up to its own 03 */
            const uint32_t table = rom_offset(0x8C, 0xB400), entry = table + 2u * r[i + 1];
            w = r + table + (r[entry] | (uint32_t)r[entry + 1] << 8);
            i++;
        } else if (c < 0x0E) return 0;
        for (int k = 0; k < 32 && w + k < r + size && w[k] != 3; k++) {
            const int ch = letter(w[k]);
            if (ch < 0) return 0;
            if (ch == ' ') spaces++;
            else {
                if (spaces >= 2 && piece < kMaxSegments) p->column[line][piece++] = (uint8_t)col;
                spaces = 0;
            }
            col++;
            if (n + 1 < cap) text[n++] = (char)ch;
        }
    }
    return 0;
}

/* The page the text on the screen belongs to, and how much of it is typed (0-256), from the game's own reader. */
static const Page *page_now(int *typed, int *line)
{
    const uint32_t at = rom_offset(g_ram[0x0F44], g_ram[0x0F42] | g_ram[0x0F43] << 8);
    int lo = 0, hi = s_page_count;
    while (lo < hi) { const int mid = (lo + hi) / 2; if (s_pages[mid].start < at) lo = mid + 1; else hi = mid; }
    if (!lo) return NULL;                                        /* s_pages[lo - 1] starts before `at` */
    const Page *p = &s_pages[lo - 1];
    if (at > p->end + 1) return NULL;                            /* at end + 1 the page is complete and waits */
    if (typed) *typed = at >= p->end ? 256 : (int)((at - p->start) * 256 / (p->end - p->start));
    if (line) {
        const uint8_t *r = rom();
        *line = 0;
        for (uint32_t i = p->start; i < at && i < p->end; i++) {
            if (r[i] == 0x03 || r[i] == 0x08) i++;
            else if (r[i] == 0x02) ++*line;
        }
    }
    return p;
}

/* Did this page begin with the pack on? Its first letter stands at the window's frame; later ones have our cells before
 * them. A page the option was switched on in the middle of stays English to its end. */
static int page_is_ours(unsigned cell, int line)
{
    if (!line && cell >= 2 && g_ram[0x2000 + cell - 2] == 0xF0 && !(g_ram[0x2000 + cell - 1] & 3)) return 1;
    for (unsigned a = 0x2000; a < 0x2800; a += 2)
        if (g_ram[a] == kBlank && !(g_ram[a + 1] & 3) && (g_ram[a + 1] & 0xC0)) return 1;
    return 0;
}

void BofTextPackAfterGlyph(CpuState *cpu)
{
    int line;
    if (!s_page_count || !s_font_ok || cpu->D != 0x0F40 || (g_ram[0x0088] & 0x80) || !page_now(NULL, &line)) return;
    const unsigned cell = ((g_ram[0x0F48] | g_ram[0x0F49] << 8) - 2) & 0xFFFF;   /* the letter's place in the map; it moved on */
    if (cell > 0x7BE || line >= kMaxLines || !page_is_ours(cell, line)) return;
    static const uint16_t kMirror[kMaxLines] = { kFlipH, kFlipV, kFlipH | kFlipV };
    for (unsigned a = 0x2000 + cell; a <= 0x2040 + cell; a += 0x40) {
        g_ram[a] = kBlank;
        g_ram[a + 1] = (uint8_t)((g_ram[a + 1] & 0x3C) | kMirror[line] >> 8);
    }
}

/* ---------------------------------------------------------------- drawing */

/* The page laid out: for each canvas pixel how much ink (0-255), and which letter it belongs to, so that a part of
 * the page can be shown. Made once per page. */
static uint8_t s_ink[kMaxLines][32][kMaskW];
static uint16_t s_order[kMaxLines][32][kMaskW];
static uint8_t s_coloured[1024];
static int s_letters;
static const Page *s_laid;

/* `margin`: where line 1 starts. The game indents the lines after it by one cell (BofTextPackDraw), which looks uneven in
 * Chinese, so line 1 gets the same. Returns the width of line 1. */
static float lay_out_at(const Page *p, float margin)
{
    s_laid = p;
    s_letters = 0;
    memset(s_ink, 0, sizeof s_ink);
    const int em = 2 * s_size;
    const float scale = stbtt_ScaleForMappingEmToPixels(&s_font, (float)em);
    int ascent, descent, gap;
    stbtt_GetFontVMetrics(&s_font, &ascent, &descent, &gap);
    /* the letters' box in the middle of the line's 32 canvas pixels, on whole pixels of the game */
    const int base = 2 * (int)((32.0f - (float)(ascent - descent) * scale) / 4.0f + (float)ascent * scale / 2.0f + 0.5f);
    int line = 0, piece = 0, spaces = 2, coloured = 0, missing = 0;
    float x = 0, first = 0;
    const char *t = p->text;
    for (uint32_t c; (c = snes_ovl_next_codepoint(&t)) != 0;) {
        if (c == '\n') { if (++line >= kMaxLines) break; x = 0; piece = 0; spaces = 2; continue; }
        if (c == 5) { coloured ^= 1; continue; }
        if (c == ' ' || c == 0x3000) { x += c == ' ' ? 16.0f : (float)em; spaces += c == ' ' ? 1 : 2; continue; }
        if (spaces >= 2 && piece < kMaxSegments) {               /* a new piece starts where the English one does */
            if (p->column[line][piece] || !piece) x = 16.0f * p->column[line][piece];
            if (!line && !piece && x < margin) x = margin;      /* later pieces stay: the cursor of a choice is there */
            piece++;
        }
        spaces = 0;
        const int glyph = stbtt_FindGlyphIndex(&s_font, (int)c);
        if (!glyph) missing++;
        int advance, bearing, x0, y0, x1, y1;
        stbtt_GetGlyphHMetrics(&s_font, glyph, &advance, &bearing);
        stbtt_GetGlyphBitmapBox(&s_font, glyph, scale, scale, &x0, &y0, &x1, &y1);
        const int gw = x1 - x0, gh = y1 - y0, ox = (int)(x + 0.5f);
        if (gw > 0 && gh > 0 && gw <= 128 && gh <= 128 && s_letters < (int)sizeof s_coloured) {
            uint8_t bits[128 * 128];
            stbtt_MakeGlyphBitmap(&s_font, bits, gw, gh, gw, scale, scale, glyph);
            for (int y = 0; y < gh; y++)
                for (int k = 0; k < gw; k++) {
                    const int px = ox + x0 + k, py = base + y0 + y;
                    if (px < 0 || px >= kMaskW || py < 0 || py >= 32 || bits[y * gw + k] <= s_ink[line][py][px]) continue;
                    s_ink[line][py][px] = bits[y * gw + k];
                    s_order[line][py][px] = (uint16_t)s_letters;
                }
        }
        if (s_letters < (int)sizeof s_coloured) s_coloured[s_letters++] = (uint8_t)coloured;
        x += (float)advance * scale;
        if (!line) first = x;
    }
    if (missing) fprintf(stderr, "[textpack] the font has no picture for %d letter%s of page $%02X:%04X\n", missing, missing == 1 ? "" : "s",
                         (unsigned)(p->start >> 15), (unsigned)(p->start & 0x7FFF) | 0x8000u);
    return first;
}

static void lay_out(const Page *p)
{
    if (lay_out_at(p, 16) > 16 * kWindowCells) lay_out_at(p, 0);   /* line 1 only fits from the frame on */
}

static uint16_t map_entry(int col, int row) { return g_ppu->vram[(PPU_bgTilemapAdr(g_ppu, 2) + (unsigned)(row << 5) + (unsigned)col) & 0x7FFF]; }

static int marked_line(uint16_t e)   /* 1-3: one of our cells, and its line */
{
    if ((e & 0x3FF) != kBlank) return 0;
    return (e & kFlipH ? 1 : 0) | (e & kFlipV ? 2 : 0);
}

static uint32_t ink(int palette)
{
    const uint16_t c = g_ppu->cgram[palette * 4 + 1];
    const unsigned b = PPU_brightness(g_ppu);
    const unsigned r5 = (c & 31) * b / 15, g5 = ((c >> 5) & 31) * b / 15, b5 = ((c >> 10) & 31) * b / 15;
    return (r5 << 3 | r5 >> 2) << 16 | (g5 << 3 | g5 >> 2) << 8 | (b5 << 3 | b5 >> 2);
}

int BofTextPackDraw(uint32_t *px, int stride, int w, int h)
{
    if (!s_page_count || !s_font_ok || !g_ppu || PPU_forcedBlank(g_ppu) || !PPU_brightness(g_ppu)) return 0;
    if (PPU_mode(g_ppu) != 1 || (g_ram[0x0088] & 0x80) || !(g_ppu->screenEnabled[0] & 4)) return 0;
    int typed;
    const Page *p = page_now(&typed, NULL);
    if (!p) return 0;
    /* The first of our cells, and where line 1 would be from it (it may have scrolled out of the window). */
    int row = 0, col = 0, line = 0;
    for (row = 0; row < 28 && !line; row++)
        for (col = 0; col < 32; col++)
            if ((line = marked_line(map_entry(col, row))) != 0) break;
    if (!line) return 0;
    row--;
    if (marked_line(map_entry(col, row + 1)) != line) row--;     /* only its lower half is left */
    /* The window around it: up to the frame on each side. */
    int left = col, right = col, top = row + 1, bottom = row + 1;
    while (left > 0 && (map_entry(left - 1, row + 1) & 0x3FF) != 0x0F0) left--;
    while (right < 31 && (map_entry(right + 1, row + 1) & 0x3FF) != 0x0F0) right++;
    while (top > 0 && (map_entry(left, top - 1) & 0x3FF) != 0x0F2) top--;
    while (bottom < 27 && (map_entry(left, bottom + 1) & 0x3FF) != 0x0F2) bottom++;
    /* Lines after the first start one cell further in, as the game does it; take the first line's start from there. */
    const int text_col = left;
    const int row1 = row - 2 * (line - 1);
    if (s_laid != p) lay_out(p);
    const int shown = s_letters * typed / 256;
    const int hs = g_ppu->hScroll[2] & 0x3FF, vs = g_ppu->vScroll[2] & 0x3FF, pillar = w / 2 > 256 ? (w / 2 - 256) / 2 : 0;
    const int ox = 2 * (pillar + 8 * text_col - (hs > 511 ? hs - 1024 : hs)), oy = 2 * (8 * row1 - (vs > 511 ? vs - 1024 : vs) - 1);
    const int clip_x = ox + 16 * (right - left + 1), clip_y0 = 2 * (8 * top - vs - 1), clip_y1 = 2 * (8 * (bottom + 1) - vs - 1);
    const uint32_t colours[2] = { ink(0), ink(1) };
    for (int l = 0; l < kMaxLines; l++)
        for (int y = 0; y < 32; y++) {
            const int cy = oy + 32 * l + y;
            if (cy < clip_y0 || cy >= clip_y1 || cy < 0 || cy >= h) continue;
            for (int x = 0; x < kMaskW; x++) {
                const unsigned a = s_ink[l][y][x];
                const int cx = ox + (l ? 16 : 0) + x;
                if (!a || s_order[l][y][x] >= shown || cx < 0 || cx >= w || cx >= clip_x) continue;
                px[cy * stride + cx] = a << 24 | colours[s_coloured[s_order[l][y][x]]];
            }
        }
    return 1;
}

/* ---------------------------------------------------------------- the files */

static uint8_t *read_file(const char *path, size_t cap, size_t *size)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    uint8_t *d = NULL;
    if (!fseek(f, 0, SEEK_END)) {
        const long n = ftell(f);
        if (n > 0 && (size_t)n <= cap && !fseek(f, 0, SEEK_SET) && (d = (uint8_t *)malloc((size_t)n + 1)) != NULL) {
            if (fread(d, 1, (size_t)n, f) == (size_t)n) { d[n] = 0; *size = (size_t)n; }
            else { free(d); d = NULL; }
        }
    }
    fclose(f);
    return d;
}

static int has_ending(const char *name, const char *ending)
{
    const size_t n = strlen(name), e = strlen(ending);
    return n > e && !_stricmp(name + n - e, ending);
}

/* Every file of the languages folder with this ending, given to `take` until it returns 1. */
static void each_file(const char *ending, int (*take)(const char *name, void *ud), void *ud)
{
    char dir[1024];
    if (!snesrecomp_exe_dir_path("languages", dir, sizeof dir)) return;
#ifdef _WIN32
    char pattern[1100];
    snprintf(pattern, sizeof pattern, "%s\\*%s", dir, ending);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do { if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && has_ending(fd.cFileName, ending) && take(fd.cFileName, ud)) break; } while (FindNextFileA(h, &fd));
    FindClose(h);
#else
    DIR *d = opendir(dir);
    if (!d) return;
    for (struct dirent *e; (e = readdir(d)) != NULL;) if (has_ending(e->d_name, ending) && take(e->d_name, ud)) break;
    closedir(d);
#endif
}

/* Every table the font lists lies inside the file: a download that stopped halfway would crash the reader. */
static int font_whole(const uint8_t *d, size_t size, size_t at)
{
    if (at + 12 > size) return 0;
    const unsigned n = (unsigned)d[at + 4] << 8 | d[at + 5];
    if (!n || at + 12 + 16u * n > size) return 0;
    for (unsigned i = 0; i < n; i++) {
        const uint8_t *t = d + at + 12 + 16u * i;
        const uint64_t from = (uint32_t)t[8] << 24 | t[9] << 16 | t[10] << 8 | t[11], len = (uint32_t)t[12] << 24 | t[13] << 16 | t[14] << 8 | t[15];
        if (from + len > size) return 0;
    }
    return 1;
}

static int open_font(const char *name)
{
    char leaf[300], path[1024];
    size_t size = 0;
    snprintf(leaf, sizeof leaf, "languages/%s", name);
    if (!snesrecomp_exe_dir_path(leaf, path, sizeof path) || !(s_font_data = read_file(path, kMaxFont, &size))) return 0;
    const int at = size > 12 ? stbtt_GetFontOffsetForIndex(s_font_data, 0) : -1;
    if (at >= 0 && font_whole(s_font_data, size, (size_t)at) && stbtt_InitFont(&s_font, s_font_data, at)) { fprintf(stderr, "[textpack] font %s\n", name); return 1; }
    fprintf(stderr, "[textpack] %s is not a whole TrueType or OpenType font\n", name);
    free(s_font_data);
    s_font_data = NULL;
    return 0;
}

static int take_font(const char *name, void *ud) { (void)ud; return s_font_ok = open_font(name); }

static void load_font(const char *pack)
{
    static const char *const kEndings[] = { ".ttf", ".otf", ".ttc" };
    for (int i = 0; i < 3 && !s_font_ok; i++) {
        char name[80];
        snprintf(name, sizeof name, "%s%s", pack, kEndings[i]);
        s_font_ok = open_font(name);
    }
    for (int i = 0; i < 3 && !s_font_ok; i++) each_file(kEndings[i], take_font, NULL);
    if (!s_font_ok) fprintf(stderr, "[textpack] no font in the languages folder (.ttf, .otf or .ttc); the text stays English\n");
}

static int by_start(const void *a, const void *b)
{
    const uint32_t x = ((const Page *)a)->start, y = ((const Page *)b)->start;
    return x < y ? -1 : x > y;
}

/* "\n" and "[05]" as they are written in the file; other codes in brackets are the game's own and are left out. */
static char *unescape(const char *s)
{
    char *out = (char *)malloc(strlen(s) + 1), *o = out;
    if (!out) return NULL;
    while (*s) {
        if (s[0] == '\\' && s[1] == 'n') { *o++ = '\n'; s += 2; }
        else if (s[0] == '[' && isxdigit((unsigned char)s[1]) && isxdigit((unsigned char)s[2]) && s[3] == ']') {
            if (s[1] == '0' && s[2] == '5') *o++ = 5;
            s += 4;
        } else *o++ = *s++;
    }
    *o = 0;
    return out;
}

/* The same English, however it is spaced or broken into lines? */
static int same_text(const char *a, const char *b)
{
    for (;;) {
        while (*a == ' ' || *a == '\n' || *a == 5) a++;
        while (*b == ' ' || *b == '\n' || *b == 5) b++;
        if (*a != *b) return 0;
        if (!*a) return 1;
        a++; b++;
    }
}

static void load_pack(const char *name)
{
    for (int i = 0; i < s_page_count; i++) free(s_pages[i].text);
    free(s_pages); free(s_font_data);
    s_pages = NULL; s_font_data = NULL; s_laid = NULL;
    s_page_count = s_font_ok = 0;
    s_size = 12;
    if (!strcmp(name, "off") || !rom()) return;
    if (strcmp(BofLangCode(), "en") || BofLangScript()) {
        fprintf(stderr, "[textpack] text packs replace the original English script; another language or script is on, so %s is not used\n", name);
        return;
    }
    char leaf[80], path[1024];
    size_t size = 0;
    snprintf(leaf, sizeof leaf, "languages/%s.tsv", name);
    char *file = snesrecomp_exe_dir_path(leaf, path, sizeof path) ? (char *)read_file(path, kMaxFile, &size) : NULL;
    if (!file) { fprintf(stderr, "[textpack] cannot read languages/%s.tsv\n", name); return; }
    int cap = 0, left_out = 0, n = 0;
    char *line = file;
    if (!memcmp(line, "\xEF\xBB\xBF", size < 3 ? size : 3)) line += 3;
    for (char *next; *line; line = next) {
        next = line + strcspn(line, "\n");
        if (*next) *next++ = 0;
        n++;
        line[strcspn(line, "\r")] = 0;
        if (!*line) continue;
        if (*line == '#') { sscanf(line, "# size: %d", &s_size); continue; }
        /* $BB:AAAA <tab> English <tab> translation; or without the English */
        unsigned bank, addr;
        char *one = strchr(line, '\t'), *two = one ? strchr(one + 1, '\t') : NULL, english[1024];
        Page p;
        const char *why = NULL;
        if (!one || sscanf(line + (*line == '$'), "%x:%x", &bank, &addr) != 2 || addr < 0x8000 || addr > 0xFFFF) why = "not \"$BB:AAAA<tab>English<tab>translation\"";
        else if (rom_offset(bank, addr) + 2 >= rom_size() || !read_page(rom_offset(bank, addr), &p, english, sizeof english)) why = "this page cannot be replaced yet, or no page starts there";
        else if (two) {
            *two = 0;
            char *want = unescape(one + 1);
            if (!want || !same_text(want, english)) why = "the English is not what the game has there";
            free(want);
        }
        if (!why) {
            p.text = unescape(two ? two + 1 : one + 1);
            int lines = 1;
            for (const char *c = p.text; c && *c; c++) lines += *c == '\n';
            if (!p.text || !*p.text) why = "no translation";
            else if (lines > kMaxLines) why = "more than three lines";
            if (why) free(p.text);
        }
        if (!why && s_page_count == cap) {
            Page *more = (Page *)realloc(s_pages, sizeof *more * (size_t)(cap = cap ? 2 * cap : 64));
            if (!more) { free(p.text); break; }
            s_pages = more;
        }
        if (why) { if (left_out++ < 20) fprintf(stderr, "[textpack] %s.tsv line %d left out: %s\n", name, n, why); continue; }
        s_pages[s_page_count++] = p;
    }
    free(file);
    if (s_size < 8 || s_size > 16) s_size = 12;
    qsort(s_pages, (size_t)s_page_count, sizeof *s_pages, by_start);
    if (s_page_count) load_font(name);
    fprintf(stderr, "[textpack] %s: %d page%s, %d line%s left out\n", name, s_page_count, s_page_count == 1 ? "" : "s", left_out, left_out == 1 ? "" : "s");
}

/* ---------------------------------------------------------------- the option */

static int take_pack(const char *name, void *ud)
{
    (void)ud;
    const size_t n = strlen(name) - 4;
    if (n >= sizeof s_names[0]) return 0;
    memcpy(s_names[s_pack_count], name, n);
    s_names[s_pack_count][n] = 0;
    return ++s_pack_count >= kMaxPacks;
}

static int by_name(const void *a, const void *b) { return _stricmp((const char *)a, (const char *)b); }

static int pick_get(void *ud) { (void)ud; return s_pick; }
static void pick_set(void *ud, int v)
{
    (void)ud;
    if (v < 0 || v >= s_pack_count) return;
    s_pick = v;
    load_pack(s_names[v]);
    char path[1024];
    if (!snesrecomp_exe_dir_path("text_pack.txt", path, sizeof path)) return;
    FILE *f = fopen(path, "wb");
    if (!f) { fprintf(stderr, "[textpack] cannot write %s\n", path); return; }
    fprintf(f, "%s\n", s_names[v]);
    fclose(f);
}

void BofTextPackOnMachineReady(void)
{
    snprintf(s_names[0], sizeof s_names[0], "off");
    s_pack_count = 1;
    each_file(".tsv", take_pack, NULL);
    qsort(s_names[1], (size_t)s_pack_count - 1, sizeof s_names[0], by_name);
    char want[64] = "off", path[1024];
    if (snesrecomp_exe_dir_path("text_pack.txt", path, sizeof path)) {
        FILE *f = fopen(path, "r");
        if (f) { if (!fgets(want, sizeof want, f)) want[0] = 0; fclose(f); }
        want[strcspn(want, "\r\n")] = 0;
    }
    const char *e = getenv("BOF_TEXTPACK");
    if (e && *e) snprintf(want, sizeof want, "%s", e);
    s_pick = 0;
    for (int i = 1; i < s_pack_count; i++) if (!_stricmp(s_names[i], want)) s_pick = i;
    if (!s_pick && want[0] && strcmp(want, "off")) fprintf(stderr, "[textpack] no languages/%s.tsv; off\n", want);
    load_pack(s_names[s_pick]);
    for (int i = 0; i < s_pack_count; i++) {
        size_t k = 0;
        for (; s_names[i][k] && k + 1 < sizeof s_choice_buf[i]; k++) s_choice_buf[i][k] = (char)toupper((unsigned char)s_names[i][k]);
        s_choice_buf[i][k] = 0;
        s_choice[i] = s_choice_buf[i];
    }
    SnesSettingItem it;
    memset(&it, 0, sizeof it);
    it.kind = kSnesSetting_Choice;
    it.label = "TEXT PACK (TRIAL)";
    it.choices = s_choice;
    it.count = s_pack_count;
    it.get = pick_get;
    it.set = pick_set;
    it.help = "Story dialogue from a text file and a font you put in the languages folder, for scripts like Chinese "
              "(see the Text packs guide). Lines it does not have stay English.";
    snes_settings_menu_add(&it);
}
