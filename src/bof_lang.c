/*
 * Breath of Fire: languages from the player's own translation patch.
 *
 * Nothing translated ships with the game. The player puts a fan translation's IPS file in `languages/` beside
 * the executable. At boot the patch is applied to a private copy of the USA ROM (the file on disk is never
 * written), the result is identified by its SHA-256 against the pinned table below, and only the patch's DATA
 * changes are copied into the in-memory cartridge: dialogue, its pointer table and dictionary, name tables,
 * the font, and for French and Italian the 2 MB expansion. Its code changes are left out. Where a translation
 * repoints the text engine, it does so through immediate operands declared `mod_operand`, set at run time to
 * the values in the player's patched image, so those routines stay compiled. The install runs during the
 * title's initialization; the engine then reselects native bodies against the loaded image, so a body that
 * depends on a changed byte moves to the interpreter (snesrecomp docs/NATIVE_SOURCE_DEPENDENCIES.md).
 *
 * The language is picked by BOF_LANG, else by `language.txt` in the data folder (one code), else English.
 * An unknown, missing or refused language falls back to English with one line on stderr saying why.
 *
 * One choice is English too: the rewritten script of Breath of Fire Definitive Edition 4.1 (its text comes from the
 * War of the Goddess hack), read from the player's own Definitive Edition patch in the same way. That patch changes
 * the whole game, so only the text listed in kScriptTake is copied; everything else stays with the original or with
 * the separate Definitive switches. See "The Definitive script" below.
 */
#include "bof_lang.h"

#include "common_cpu_infra.h"
#include "content_pack.h"
#include "host_paths.h"
#include "program_sources.h"
#include "program_module.h"
#include "mod_operand.h"
#include "mod_hook.h"
#include "cpu_state.h"
#include "common_rtl.h"
#include "snes_settings_menu.h"
#include "achievements/snes_ra.h"
#include "sha256.h"
#include "snes/snes.h"
#include "snes/ppu.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <dirent.h>
#endif

typedef struct BofRange { uint32_t off, end; const char *why; } BofRange;

static uint8_t *g_stock;            /* the USA ROM as read, before anything touched it */
static size_t g_stock_size;

enum { kScriptEnglish = 1, kScriptFrench = 2 };

typedef struct BofLanguage {
    const char *code;          /* BOF_LANG / language.txt value */
    const char *name;          /* shown to the player */
    const char *credit;        /* the translators, as their readme gives them */
    int headered;              /* the usual release was made against a ROM with a 512-byte copier header (tried
                                * first; the other mode is tried too, since releases of one patch differ) */
    const char *out_sha256[3]; /* SHA-256 of each correctly patched, headerless image a known release gives
                                * (the releases differ only in bytes that are skipped); NULL-terminated */
    const BofRange *skip;      /* changed bytes that are not taken (code, header) */
    int skip_count;
    int expanded;              /* the patch fills the 2 MB expansion ($B0-$BF); copied as it is */
    /* Rebuild tables the translation moved through long addresses (not switchable operands) back where the
     * stock code reads them; NULL when none. `rom` is the loaded image, `image` the patched one. */
    void (*relocate)(uint8_t *rom, size_t rom_size, const uint8_t *image, size_t image_size);
    int script;                /* one of the scripts built on War of the Goddess, below: kScriptEnglish shares the original's
                                * saves and memory layout, kScriptFrench has its own */
} BofLanguage;

/* Immediate operands a translation may repoint, declared `mod_operand` in recomp/bank00/03/07.cfg so the
 * routines stay compiled. The value comes from the player's patched image, never from this file; the
 * instruction's bytes are never copied into the loaded image. `len` is the operand width in bytes. */
typedef struct BofOperand { uint32_t pc24; uint8_t len; } BofOperand;
static const BofOperand kOperands[] = {
    { 0x80B4F3, 1 }, { 0x80B4F5, 2 }, { 0x80B4FA, 1 },   /* LDA #high bank, CPX #split, LDA #low bank */
    { 0x80B5C0, 1 }, { 0x80B5C2, 2 }, { 0x80B5C7, 1 },   /* LDX, CMP, LDX */
    { 0x80BBE1, 1 }, { 0x80BBE3, 2 }, { 0x80BBE8, 1 },
    { 0x83D5A9, 1 },                                     /* LDA #bank */
    { 0x87B4F7, 2 }, { 0x87B500, 2 }, { 0x87B509, 2 }, { 0x87B512, 2 }, { 0x87B527, 2 },  /* LDY #label */
};
enum { kOperandCount = (int)(sizeof kOperands / sizeof kOperands[0]) };

static uint32_t lorom_offset(uint32_t pc24) { return ((pc24 >> 16) & 0x7F) * 0x8000u + (pc24 & 0x7FFF); }

/* The internal header ($7FC0-$7FFF) is never taken: a translation's title or checksum is not data the game
 * reads, and the engine treats header edits as program changes. */
#define BOF_SKIP_HEADER { 0x7FC0, 0x8000, "internal header" }

static const BofRange kSkipBr[] = { BOF_SKIP_HEADER };
/* Spanish retargets two calls of the graphics loader, `JSL $80:8EAE` at $80:9B07 and $80:9C30, to its own
 * routine at $AF:9800, which loads redrawn Yes/No, Run and End buttons. Those are code: left out, so the buttons
 * stay English. Its routine and tiles in free space at $AF are copied but never reached. */
static const BofRange kSkipEs[] = { BOF_SKIP_HEADER,
    { 0x1B08, 0x1B0B, "JSL operand at $80:9B07" }, { 0x1C31, 0x1C34, "JSL operand at $80:9C30" } };

/* French moves the dialogue to $B0-$B3 and repoints the text banks and split through the operands above. Its
 * reset vector is patched to `JML $B4:8000` for an added intro screen: code, left out (the game starts as
 * usual; the intro code in the expansion is copied but never reached). */
static const BofRange kSkipFr[] = { BOF_SKIP_HEADER, { 0x0000, 0x0005, "reset hook JML $B4:8000" } };

/* Italian (A and B share all code and layout) moves the dialogue to $B2/$B4 (banks through the operands above),
 * the pointer table from $8E:F000 to $B1:8000 and the dictionary from $8C:B400 to $B0:8000, both through the
 * long address of an `LDA long,X`, plus the dictionary's `ADC #base` and `LDA #bank`. Those instructions are
 * left stock (skipped below) and relocate_it rebuilds both tables where the stock code reads them. Its three
 * retargeted calls of the graphics loader (translated title graphics) are code, left out. */
static const BofRange kSkipIt[] = { BOF_SKIP_HEADER,
    { 0x34F0, 0x3520, "text lookup 1 ($80:B4F0)" }, { 0x35BE, 0x35E0, "text lookup 2 ($80:B5BE)" },
    { 0x3970, 0x39A0, "dictionary lookup ($80:B970)" }, { 0x3BE0, 0x3C00, "text lookup 3 ($80:BBE0)" },
    { 0x1D5A9, 0x1D5C0, "text lookup 4 ($83:D5A9)" }, { 0x3D027, 0x3D02A, "JSL operand at $87:D026" },
    { 0x75AB, 0x75AE, "JSL operand at $80:F5AA" }, { 0xA6F92, 0xA6F95, "JSL operand at $94:EF91" } };

enum { kTableAt = 0x77000, kTableBytes = 0xE00,      /* $8E:F000, 0x700 16-bit message pointers */
       kDictAt = 0x63400, kDictTable = 0x200,        /* $8C:B400, 256 16-bit word offsets */
       kWordsAt = 0x60000, kWordsEnd = 0x63400 };    /* $8C:8000: block A, emptied by Italian */

static void relocate_it(uint8_t *rom, size_t rom_size, const uint8_t *image, size_t image_size)
{
    const size_t table = 0x188000, dict = 0x180000;   /* $B1:8000, $B0:8000 in the patched image */
    if (image_size < table + kTableBytes || rom_size < kTableAt + kTableBytes) return;
    memcpy(rom + kTableAt, image + table, kTableBytes);
    /* Dictionary: offsets are relative to the table's own start; the words follow it. Words go to $8C:8000,
     * and each offset becomes new address - $B400 (the stock ADC #$B400, 16-bit, carry clear). */
    size_t words_end = dict + kDictTable;
    for (int i = 0; i < 256; ++i) {
        size_t w = dict + (image[dict + 2 * i] | (image[dict + 2 * i + 1] << 8));
        if (w >= words_end && w < dict + 0x8000) {
            size_t len = (size_t)image[w] + 1;          /* length-prefixed */
            if (w + len > words_end) words_end = w + len;
        }
    }
    size_t words = words_end - (dict + kDictTable);
    if (words > kWordsEnd - kWordsAt) { fprintf(stderr, "[lang] dictionary too large to relocate\n"); return; }
    memcpy(rom + kWordsAt, image + dict + kDictTable, words);
    for (int i = 0; i < 256; ++i) {
        uint16_t off = image[dict + 2 * i] | (image[dict + 2 * i + 1] << 8);
        uint16_t addr = (uint16_t)(0x8000 + (off - kDictTable));
        uint16_t v = (uint16_t)(addr - 0xB400);
        rom[kDictAt + 2 * i] = (uint8_t)v;
        rom[kDictAt + 2 * i + 1] = (uint8_t)(v >> 8);
    }
}

/* ---- The Definitive script -------------------------------------------------------------------------------
 *
 * The patch keeps the game's 0x700 message ids, letter codes, control codes and dictionary. It moves the messages to
 * $B0:9500-$B4:9C9F and gives them a table of 24-bit pointers at $B0:8000 (3 bytes per id), so it rewrote the four
 * routines that turn an id into an address. Those routines stay the original's here; a mod_hook at the end of each
 * (BofScriptText1-4 below) puts the script's pointer in place of the one they read from $8E:F000.
 *
 * Its letters are the original's drawn thinner, plus icons and pairs of letters in one cell for long names, so the
 * font ($A4), the letter-to-tile map ($81:8905) and the tile words that used the replaced cells come along. The
 * field menu's picture labels (Spell, Swap...) are raw tiles at $8E:9200 that the patch uploads with its own code;
 * here they go to $B5:8000 and the graphics table's entry for those labels ($A0:8000) points at them, which the
 * original loader reads as an uncompressed block. */
static const BofRange kScriptTake[] = {
    { 0x08905, 0x08D05, "letter code to tile map ($81:8905)" },
    { 0x0FB84, 0x0FC15, "gear kind labels" },
    { 0x0FDC7, 0x0FDDE, "shop names" },
    { 0x580C0, 0x58B90, "menus, status words, name entry, the opening and dream text ($8B:80C0)" },
    { 0x5B700, 0x5B7F8, "battle action names" },
    { 0x124A41, 0x126540, "font ($A4:CA41)" },
    { 0x13FB0A, 0x13FBE8, "place names" },
    { 0x180000, 0x1A1CA0, "message table and messages ($B0:8000-$B4:9C9F)" },
};
/* Names inside records whose other bytes are the game's rules: 8 bytes each, `count` of them `stride` apart. */
static const struct { uint32_t off; int stride, count; } kScriptNames[] = {
    { 0x09608, 0x30, 13 },     /* the heroes and guests ($81:9608) */
    { 0x5900C, 17, 80 },       /* spells ($8B:900C) */
    { 0x59706, 15, 9 }, { 0x5978D, 12, 5 }, { 0x597CC, 15, 3 },   /* dragon and fusion forms ($8B:9706) */
};
enum { kScriptIds = 0x700, kScriptTable = 0x180000,
       kLabelsFrom = 0x71200, kLabelsTo = 0x1A8000, kLabelsBytes = 0x1000,   /* $8E:9200 -> $B5:8000 */
       kLabelsEntry = 0x100000 };                                            /* $A0:8000, entry 0: address, length */

static size_t install_names_fr(uint8_t *rom, const uint8_t *image);

static size_t install_script(uint8_t *rom, size_t rom_size, const uint8_t *image, size_t image_size, int kind)
{
    size_t taken = 0;
    if (image_size < 0x200000 || rom_size < 0x200000) return 0;
    for (size_t i = 0; i < sizeof kScriptTake / sizeof kScriptTake[0]; ++i) {
        memcpy(rom + kScriptTake[i].off, image + kScriptTake[i].off, kScriptTake[i].end - kScriptTake[i].off);
        taken += kScriptTake[i].end - kScriptTake[i].off;
    }
    for (size_t t = 0; t < sizeof kScriptNames / sizeof kScriptNames[0]; ++t)
        for (int k = 0; k < kScriptNames[t].count; ++k, taken += 8)
            memcpy(rom + kScriptNames[t].off + (size_t)(k * kScriptNames[t].stride),
                   image + kScriptNames[t].off + (size_t)(k * kScriptNames[t].stride), 8);
    if (kind == kScriptFrench) return taken + install_names_fr(rom, image);
    /* The bags of money (items 0-7, "150GP"): Zenny in the script. */
    for (int k = 0; k < 8; ++k) {
        uint8_t *p = rom + 0x13F200 + 14 * k, d[4];
        int n = 0;
        while (n < 4 && p[n] >= '0' && p[n] <= '9') { d[n] = p[n]; ++n; }
        if (!n || p[n] != 0xC7 || p[n + 1] != 0xD0) continue;
        memset(p, 0, 8);
        memset(p, 0x7F, 6);
        memcpy(p + 4 - n, d, (size_t)n);
        p[4] = 0xDA;
    }
    /* The status sheet's EXP line is relabelled Next, because the hack prints the EXP still needed there. The game
     * prints the total, and this port has its own NEXT row (src/bof_menuinfo.c): the line stays EXP. */
    static const uint8_t next[4] = { 0xCE, 0x85, 0x98, 0x94 }, exp[4] = { 0xC5, 0xD8, 0xD0, 0x7F };
    for (size_t at = 0x580C0; at < 0x580F0; ++at)
        if (!memcmp(rom + at, next, 4)) { memcpy(rom + at, exp, 4); break; }
    static const uint8_t entry[5] = { 0x00, 0x80, 0xB5, 0x00, 0x10 };
    memcpy(rom + kLabelsTo, image + kLabelsFrom, kLabelsBytes);
    memcpy(rom + kLabelsEntry, entry, sizeof entry);
    return taken + kLabelsBytes;
}

static void put24(CpuState *cpu, uint16_t at, uint32_t v)
{
    for (int i = 0; i < 3; ++i) cpu->ram[(uint16_t)(at + i)] = (uint8_t)(v >> (8 * i));
}

/* ---- Bad Company's French War of the Goddess ---------------------------------------------------------------
 *
 * The same hack in French: the same message ids and table at $B0:8000, the messages up to $B5:E398. It also moved three
 * things and added code to read them there. The tables go back to where the original reads them:
 *   - the word list ($8C:B400) to $BF:8000, with plain addresses instead of offsets;
 *   - the menu strings ($8B:8000) to $BF:F000. They are longer than the original's place, so they stay in $BF and the
 *     routine that finds one ($80:BD9D) gets its bank from three operands;
 *   - the first 8 letters of item, gear and enemy names (the rest of each record is the game's) to $8D:8000, $8D:8800
 *     and $8D:A000. Enemy names have 10 letters there; BofScriptEnemyName below shows them, in the wider window.
 * Its font is laid out anew, so the few places that draw a letter by its tile number get the new one.
 * The letter grid for a hero's name stays the original's: the French one needs the patch's cursor code. */
enum { kFrWords = 0x1F8000, kFrWordsEnd = 0x1F8AB9, kFrMenu = 0x1FF000, kFrMenuEnd = 0x1FFE15, kFrMenuCount = 94,
       kFrNames = 0x68000, kFrLabelsTo = 0x1F8000,   /* the button labels go where the word list was */
       kFrGrid = 41, kGridAt = 0x583A9, kGridBytes = 0xDB,
       kFrEnemies = 0x6A000, kFrEnemyCount = 128, kFrEnemyLetters = 10 };
static const struct { uint32_t pc24; uint16_t value; } kFrOperands[] = {
    { 0x80BD9D, 0xBF }, { 0x80BDB2, 0xBF }, { 0x80BDC8, 0xBF },          /* the menu strings' bank */
    { 0x8BEC28, 0x04C8 }, { 0x8BEC34, 0x04C8 },                          /* an attack's window: the name two letters further left, */
    { 0x83C207, 0x0548 }, { 0x83C20A, 0x0011 }, { 0x83C2C3, 0x0548 },    /* and the game's HP bar under it */
    { 0x8389CB, 0x2011 }, { 0x8389D0, 0x2016 }, { 0x83B69D, 0x6E },      /* tile numbers of letters */
    { 0x87F826, 0x203C }, { 0x87F82D, 0x203D },
};
static const uint32_t kFrHooks[] = { 0x80D687, 0x8389DE };

static size_t install_names_fr(uint8_t *rom, const uint8_t *image)
{
    size_t taken = 0;
    /* The word list: 256 addresses, then the words. */
    for (int i = 0; i < 256; ++i) {
        const uint16_t from = (uint16_t)(image[kFrWords + 2 * i] | image[kFrWords + 2 * i + 1] << 8);
        const uint16_t v = (uint16_t)(from - 0x8200 + 0x8000 - 0xB400);
        rom[kDictAt + 2 * i] = (uint8_t)v;
        rom[kDictAt + 2 * i + 1] = (uint8_t)(v >> 8);
    }
    memcpy(rom + kWordsAt, image + kFrWords + kDictTable, kFrWordsEnd - kFrWords - kDictTable);
    /* The menu strings, with their addresses where the original keeps them. */
    memcpy(rom + 0x58000, image + kFrMenu, 2 * kFrMenuCount);
    /* The original gives 0 and 1 (the status page) and 41 and 42 the same string. In the patch 1 and 42 are the next one
     * along, because its code asks for 16 on the status page; the original's code still asks for 1. */
    memcpy(rom + 0x58000 + 2 * 1, rom + 0x58000, 2);
    memcpy(rom + 0x58000 + 2 * (kFrGrid + 1), rom + 0x58000 + 2 * kFrGrid, 2);
    memcpy(rom + kFrMenu, image + kFrMenu, kFrMenuEnd - kFrMenu);
    uint8_t grid[kGridBytes];
    memcpy(grid, g_stock + kGridAt, sizeof grid);
    static const uint8_t kWords[3][2][3] = {   /* FWD, BCK, End: Av. Rt. Fin, as the patch has them */
        { { 0xC6, 0xD7, 0xC4 }, { 0xC1, 0x96, 0x3C } }, { { 0xC2, 0xC3, 0xCB }, { 0xD2, 0x94, 0x3C } },
        { { 0xC5, 0x8E, 0x84 }, { 0xC6, 0x89, 0x8E } } };
    for (int k = 0; k < 3; ++k)
        for (size_t at = 0; at + 3 <= sizeof grid; ++at)
            if (!memcmp(grid + at, kWords[k][0], 3)) { memcpy(grid + at, kWords[k][1], 3); break; }
    memcpy(rom + kGridAt, grid, sizeof grid);   /* the letter under the cursor is read from here */
    const uint16_t shown = (uint16_t)(image[kFrMenu + 2 * kFrGrid] | image[kFrMenu + 2 * kFrGrid + 1] << 8);
    if (shown >= 0xF000 && shown + kGridBytes <= 0x10000) memcpy(rom + 0x1F0000 + shown, grid, sizeof grid);
    /* Names. */
    enum { kItems = 128, kGear = 238 };   /* what the shops sell is right behind the gear, at $A7:F0E0 */
    for (int k = 0; k < kItems; ++k) memcpy(rom + 0x13F200 + 14 * k, image + kFrNames + 14 * k, 8);
    for (int k = 0; k < kGear; ++k) memcpy(rom + 0x13E200 + 16 * k, image + kFrNames + 0x800 + 16 * k, 8);
    for (int k = 0; k < kFrEnemyCount; ++k) memcpy(rom + 0x5A000 + 31 * k, image + kFrEnemies + kFrEnemyLetters * k, 8);
    memcpy(rom + kFrEnemies, image + kFrEnemies, kFrEnemyLetters * kFrEnemyCount);
    /* Some spell names still use the hack's two-letters-in-one cells, which this font no longer has. */
    static const struct { uint8_t was[8], now[8]; } kFix[] = {
        { { 0xD2, 0x85, 0xDE, 0xDF, 0xE0, 0xE1, 0xE2, 0x85 }, { 0xD2, 0x85, 0x8A, 0x95, 0x96, 0x85, 0x8E, 0x3C } },   /* Rejuven. */
        { { 0xD2, 0x81, 0x67, 0x85, 0xC4, 0x85, 0x81, 0x84 }, { 0xD2, 0x81, 0x89, 0x93, 0xC4, 0x85, 0x81, 0x84 } },   /* RaisDead */
        { { 0xD2, 0x85, 0x93, 0x95, 0x92, 0x92, 0xE3, 0xE4 }, { 0xD2, 0x85, 0x93, 0x95, 0x92, 0x92, 0x85, 0x83 } },   /* Resurrec */
        { { 0xCC, 0x6B, 0x6C, 0x6D, 0xD0, 0x68, 0x69, 0x6A }, { 0xCC, 0x85, 0x85, 0x83, 0x88, 0xD0, 0x97, 0x92 } },   /* LeechPwr */
        { { 0xC6, 0xDC, 0xDD, 0x82, 0x8C, 0x81, 0x93, 0x94 }, { 0xC6, 0x89, 0x92, 0x82, 0x8C, 0x81, 0x93, 0x94 } },   /* Firblast */
        { { 0xCC, 0x89, 0x87, 0x88, 0x94, 0x8E, 0xE5, 0xE6 }, { 0xCC, 0x89, 0x87, 0x88, 0x94, 0x8E, 0x89, 0x8E } },   /* Lightnin */
    };
    for (int k = 0; k < 80; ++k)
        for (size_t f = 0; f < sizeof kFix / sizeof kFix[0]; ++f)
            if (!memcmp(rom + 0x5900C + 17 * k, kFix[f].was, 8)) { memcpy(rom + 0x5900C + 17 * k, kFix[f].now, 8); break; }
    static const struct { uint32_t off, end; } kMore[] = {
        { 0x08F33, 0x08F38 }, { 0x092E2, 0x092E3 }, { 0x092EC, 0x092ED },   /* the wider enemy window; two letters' tiles */
        { 0x0FB60, 0x0FB90 },                                               /* gear kinds */
        { 0x59996, 0x59A01 },                                               /* what happened to a hero, in battle */
        { 0x124800, 0x124A41 }, { 0x126540, 0x126640 },                     /* the rest of the font */
        { 0x5D31E, 0x5D329 },                                               /* the title's PRESS START */
        { 0x14DFD8, 0x14E333 },                                             /* the credits */
        { 0x1A1CA0, 0x1AE398 },                                             /* the rest of the messages */
    };
    for (size_t i = 0; i < sizeof kMore / sizeof kMore[0]; ++i) {
        memcpy(rom + kMore[i].off, image + kMore[i].off, kMore[i].end - kMore[i].off);
        taken += kMore[i].end - kMore[i].off;
    }
    static const uint8_t entry[5] = { 0x00, 0x80, 0xBF, 0x00, 0x10 };
    memcpy(rom + kFrLabelsTo, image + kLabelsFrom, kLabelsBytes);
    memcpy(rom + kLabelsEntry, entry, sizeof entry);
    return taken + kLabelsBytes + (kFrMenuEnd - kFrMenu) + (kFrWordsEnd - kFrWords);
}

/* $80:D687, a name about to be drawn: $10-$12 its address, $03 its last letter, Y the fighter's record ($1280 on: the
 * enemies, kind at +$0E). A full name of an enemy comes from the list of 10-letter ones. */
uint32 BofScriptEnemyName(CpuState *cpu, uint32 pc24)
{
    (void)pc24;
    if (cpu->Y < 0x1280 || cpu->ram[0x0003] != 7) return 0;
    const uint8_t kind = cpu->ram[(uint16_t)(cpu->Y + 0x0E)];
    if (kind >= kFrEnemyCount) return 0;
    put24(cpu, 0x0010, 0x8DA000u + kFrEnemyLetters * kind);
    cpu->ram[0x0003] = kFrEnemyLetters - 1;
    return 0;
}
/* $83:89DE: a letter's lower half is the next tile in the original's font, 16 further in this one. */
uint32 BofScriptLowerHalf(CpuState *cpu, uint32 pc24)
{
    (void)pc24;
    cpu->A = (uint16_t)(cpu->A + 0x0F);
    return 0;
}

/* The script's 24-bit address of message `x2` / 2 (the routines hold the id doubled), 0 when there is none. */
static uint32_t script_address(uint16_t x2)
{
    const uint32_t id = x2 >> 1;
    if (id >= kScriptIds || !g_snes || !g_snes->cart || g_snes->cart->romSize < 0x200000) return 0;
    const uint8_t *p = g_snes->cart->rom + kScriptTable + 3 * id;
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16;
}
/* $80:B51E, the dialogue window: A = the address, $0F44 its bank, X = the id doubled. */
uint32 BofScriptText1(CpuState *cpu, uint32 pc24)
{
    (void)pc24;
    const uint32_t a = script_address(cpu->X);
    if (a) { cpu->A = (uint16_t)a; cpu->ram[0x0F44] = (uint8_t)(a >> 16); }
    return 0;
}
/* $80:B5E7: the address and bank are in $0F42-$0F44. The first routine comes through here too, once it has written its
 * message with the numbers and names filled in to $7E:5900 (a battle's "n EP and n GP acquired"): that address stays. */
uint32 BofScriptText2(CpuState *cpu, uint32 pc24)
{
    (void)pc24;
    if (cpu->ram[0x0F44] == 0x7E) return 0;
    const uint32_t a = script_address(cpu->X);
    if (a) put24(cpu, 0x0F42, a);
    return 0;
}
/* $80:BC07: in direct page $02-$04. */
uint32 BofScriptText3(CpuState *cpu, uint32 pc24)
{
    (void)pc24;
    const uint32_t a = script_address(cpu->X);
    if (a) put24(cpu, (uint16_t)(cpu->D + 0x02), a);
    return 0;
}
/* $83:D5C0, messages in battle: A = the address, direct page $12 its bank. */
uint32 BofScriptText4(CpuState *cpu, uint32 pc24)
{
    (void)pc24;
    const uint32_t a = script_address(cpu->X);
    if (a) { cpu->A = (uint16_t)a; cpu->ram[(uint16_t)(cpu->D + 0x12)] = (uint8_t)(a >> 16); }
    return 0;
}

static const BofLanguage kLanguages[] = {
    /* Hexagon v1.1 comes in three files that all give the same data. `BoFBR1.1.ips` (2001, the translators' own)
     * is made for a ROM with a copier header; `Breath of Fire (U) [T+Bra11_Hexagon].ips` is the same patch moved
     * for a headerless ROM; the 2010 repack `Breath of Fire (U) [!] [I-BR T-Varios G-Hexagon V-1.1 P-100%
     * A-2001].ips` also corrects the internal checksum ($7FDC-$7FDF, skipped as header), hence its own digest. */
    { "pt-BR", "Portugues (Brasil)", "Hexagon Traducoes, v1.1", 0,
      { "c5aca4ca1266e450201cfb84531af2a151364156ed4e6fafc3d06dd14c2ed508",
        "7fc9347bfe21d6459f6ad7d301436dac89a375d3c4862e9dccd9622eb7f6a763" },
      kSkipBr, (int)(sizeof kSkipBr / sizeof kSkipBr[0]), 0, NULL },
    { "fr", "Francais", "Terminus Traduction, final (2013) or pre-final (2007)", 0,
      { "7447c91d804fddabb80f4bae4247d012d5aabe5b679e3914fa3516c264decad1",
        "06af07c5a96b5e32ed0826f339d73dc95dd82b22ce428c498f5dca052f9aa4d1" },
      kSkipFr, (int)(sizeof kSkipFr / sizeof kSkipFr[0]), 1, NULL },
    { "it", "Italiano", "Clomax, v1.0 A (everything translated)", 0,
      { "9141f9ff1e3c4dabf5124dda63467fcaab872d83a5ad830a715ce6301002c1a2" },
      kSkipIt, (int)(sizeof kSkipIt / sizeof kSkipIt[0]), 1, relocate_it },
    { "it-b", "Italiano (nomi in inglese)", "Clomax, v1.0 B (item, spell and enemy names in English)", 0,
      { "d8a8c8ad0a8806a4d7c724493b3474688afc1a1215af6b94ca9de0748e4793a0" },
      kSkipIt, (int)(sizeof kSkipIt / sizeof kSkipIt[0]), 1, relocate_it },
    { "es", "Espanol", "Vegetal Translations, v1.3", 1,
      { "2e2fa9741e5e3bf1ef83817a01967962afb3a88fa935d08f0b30e6b824d103c4" },
      kSkipEs, (int)(sizeof kSkipEs / sizeof kSkipEs[0]), 0, NULL },
    { "en-definitive", "English, Definitive script", "Breath of Fire Definitive Edition 4.1 (script from War of the Goddess)", 0,
      { "850e3cb39a0e896c1bd9e0d79491d9a9e80b8fefdf9c4931cf94e0f1ff8692c3" },
      NULL, 0, 0, NULL, kScriptEnglish },
    { "fr-wotg", "Francais, War of the Goddess", "Bad Company, Definitive Edition 2025 Rev.2", 0,
      { "309f2be3b001caabf9a3c21d87f8d4033fda0f3a6126c1f4482bfd8e1093d823" },
      NULL, 0, 0, NULL, kScriptFrench },
};
enum { kLanguageCount = (int)(sizeof kLanguages / sizeof kLanguages[0]) };

static const BofLanguage *g_active; /* NULL: English */
static int g_applied;
static char g_status[256] = "English";

void BofLangOnRomLoaded(const uint8_t *rom, size_t size)
{
    free(g_stock);
    g_stock = (uint8_t *)malloc(size);
    g_stock_size = g_stock ? size : 0;
    if (g_stock) memcpy(g_stock, rom, size);
}

static void set_status(const char *fmt, const char *a, const char *b)
{
    snprintf(g_status, sizeof g_status, fmt, a ? a : "", b ? b : "");
    fprintf(stderr, "[lang] %s\n", g_status);
}

static const char *wanted_code(char *buf, size_t cap)
{
    const char *env = getenv("BOF_LANG");
    if (env && *env) return env;
    char path[1024];
    if (!snesrecomp_exe_dir_path("language.txt", path, sizeof path)) return "en";
    FILE *f = fopen(path, "rb");
    if (!f) return "en";
    size_t n = fread(buf, 1, cap - 1, f);
    fclose(f);
    buf[n] = 0;
    for (char *p = buf; *p; ++p)
        if (*p == '\r' || *p == '\n' || *p == ' ' || *p == '\t') { *p = 0; break; }
    return *buf ? buf : "en";
}

static uint8_t *read_file(const char *path, size_t *size)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *data = n > 0 && n < (16 << 20) ? (uint8_t *)malloc((size_t)n) : NULL;
    if (data && fread(data, 1, (size_t)n, f) != (size_t)n) { free(data); data = NULL; }
    fclose(f);
    *size = data ? (size_t)n : 0;
    return data;
}

/* Apply `patch` to a copy of the stock image, with a 512-byte copier header in front when `headered` (stripped
 * from the result); NULL unless the result has one of `lang`'s pinned hashes. */
static uint8_t *patched_image_as(const BofLanguage *lang, int headered, const uint8_t *patch, size_t patch_size,
                                 size_t *out_size)
{
    size_t src_size = g_stock_size + (headered ? 0x200 : 0);
    uint8_t *src = (uint8_t *)calloc(1, src_size);
    if (!src) return NULL;
    memcpy(src + (headered ? 0x200 : 0), g_stock, g_stock_size);
    uint8_t *out = NULL;
    size_t size = 0;
    char err[128];
    int ok = cp_patch_apply(src, src_size, patch, patch_size, &out, &size, err, sizeof err);
    free(src);
    if (!ok) return NULL;
    if (headered) {
        if (size < 0x200) { free(out); return NULL; }
        memmove(out, out + 0x200, size - 0x200);
        size -= 0x200;
    }
    uint8_t digest[32], want[32];
    sha256_compute(out, size, digest);
    for (int i = 0; i < 3 && lang->out_sha256[i]; ++i)
        if (cp_hash_parse(lang->out_sha256[i], want) && !memcmp(digest, want, 32)) { *out_size = size; return out; }
    free(out);
    return NULL;
}

/* A patch is tried both for a headerless ROM and for one with a copier header: releases of one translation
 * differ in which they were made for, and the pinned hash settles which reading is right. */
static uint8_t *patched_image(const BofLanguage *lang, const uint8_t *patch, size_t patch_size, size_t *out_size)
{
    uint8_t *out = patched_image_as(lang, lang->headered, patch, patch_size, out_size);
    return out ? out : patched_image_as(lang, !lang->headered, patch, patch_size, out_size);
}

/* Every *.ips in languages/; the first that yields `lang`'s pinned image wins. */
static uint8_t *find_language_image(const BofLanguage *lang, size_t *out_size)
{
    char dir[1024];
    if (!snesrecomp_install_dir_path("languages", dir, sizeof dir)) return NULL;
    uint8_t *found = NULL;
#ifdef _WIN32
    char pattern[1100];
    snprintf(pattern, sizeof pattern, "%s\\*.ips", dir);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return NULL;
    do {
        char path[1400];
        snprintf(path, sizeof path, "%s\\%s", dir, fd.cFileName);
#else
    DIR *d = opendir(dir);
    if (!d) return NULL;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        size_t n = strlen(ent->d_name);
        if (n < 4 || strcmp(ent->d_name + n - 4, ".ips")) continue;
        char path[1400];
        snprintf(path, sizeof path, "%s/%s", dir, ent->d_name);
#endif
        size_t patch_size = 0;
        uint8_t *patch = read_file(path, &patch_size);
        if (patch) {
            found = patched_image(lang, patch, patch_size, out_size);
            free(patch);
        }
#ifdef _WIN32
    } while (!found && FindNextFileA(h, &fd));
    FindClose(h);
#else
        if (found) break;
    }
    closedir(d);
#endif
    return found;
}

uint8_t *BofLangDefinitiveImage(size_t *size)
{
    if (!g_stock) return NULL;
    for (int i = 0; i < kLanguageCount; ++i)
        if (kLanguages[i].script == kScriptEnglish) return find_language_image(&kLanguages[i], size);
    return NULL;
}

static int skipped(const BofLanguage *lang, size_t off)
{
    for (int i = 0; i < lang->skip_count; ++i)
        if (off >= lang->skip[i].off && off < lang->skip[i].end) return 1;
    for (int i = 0; i < kOperandCount; ++i) {
        uint32_t at = lorom_offset(kOperands[i].pc24);
        if (off >= at && off <= at + kOperands[i].len) return 1;   /* opcode and operand */
    }
    return 0;
}

/* Set every declared operand the patched image changes; returns how many. */
static int set_operands(const uint8_t *image, size_t size)
{
    int set = 0;
    for (int i = 0; i < kOperandCount; ++i) {
        uint32_t at = lorom_offset(kOperands[i].pc24) + 1;
        if (at + kOperands[i].len > size || at + kOperands[i].len > g_stock_size) continue;
        if (!memcmp(image + at, g_stock + at, kOperands[i].len)) continue;
        uint16_t v = image[at] | (kOperands[i].len > 1 ? (uint16_t)(image[at + 1] << 8) : 0);
        if (snes_mod_operand_set(kOperands[i].pc24, v)) ++set;
        else fprintf(stderr, "[lang] operand at $%06X was refused\n", (unsigned)kOperands[i].pc24);
    }
    return set;
}

void BofLangApply(void)
{
    if (g_applied) return;
    g_applied = 1;
    char buf[64];
    const char *code = wanted_code(buf, sizeof buf);
    if (!strcmp(code, "en")) return;
    const BofLanguage *lang = NULL;
    for (int i = 0; i < kLanguageCount; ++i)
        if (!strcmp(kLanguages[i].code, code)) lang = &kLanguages[i];
    if (!lang) { set_status("unknown language '%s'; playing in English", code, NULL); return; }
    if (!g_stock || !g_snes || !g_snes->cart || !g_snes->cart->rom) {
        set_status("%s: no ROM image yet; playing in English", lang->name, NULL);
        return;
    }
    size_t size = 0;
    uint8_t *image = find_language_image(lang, &size);
    if (!image) {
        set_status("%s: no matching patch in languages/ (%s); playing in English", lang->name, lang->credit);
        return;
    }
    /* Called from the title's initialization, inside SnesInit and before the reset: no guest code has run.
     * The bytes go straight into the loaded image and the engine selects the native bodies again against it,
     * so any body that depends on a changed byte runs on the interpreter instead (docs
     * NATIVE_SOURCE_DEPENDENCIES.md, "Applying a plan"). */
    Cart *cart = g_snes->cart;
    size_t n = cart->romImageSize < size ? cart->romImageSize : size;
    size_t taken = 0;
    if (lang->script) {
        taken = install_script(cart->rom, cart->romSize, image, size, lang->script);
        static const uint32_t kHooks[] = { 0x80B51E, 0x80B5E7, 0x80BC07, 0x83D5C0 };
        int armed = taken != 0;
        for (size_t i = 0; armed && i < sizeof kHooks / sizeof kHooks[0]; ++i)
            armed = snes_mod_hook_arm(kHooks[i], true);
        if (lang->script == kScriptFrench) {
            for (size_t i = 0; armed && i < sizeof kFrHooks / sizeof kFrHooks[0]; ++i) armed = snes_mod_hook_arm(kFrHooks[i], true);
            for (size_t i = 0; armed && i < sizeof kFrOperands / sizeof kFrOperands[0]; ++i)
                armed = snes_mod_operand_set(kFrOperands[i].pc24, kFrOperands[i].value);
        }
        if (!armed) {   /* never half a script */
            for (size_t i = 0; i < sizeof kHooks / sizeof kHooks[0]; ++i) snes_mod_hook_arm(kHooks[i], false);
            for (size_t i = 0; i < sizeof kFrHooks / sizeof kFrHooks[0]; ++i) snes_mod_hook_arm(kFrHooks[i], false);
            for (size_t i = 0; i < sizeof kFrOperands / sizeof kFrOperands[0]; ++i) snes_mod_operand_clear(kFrOperands[i].pc24);
            memcpy(cart->rom, g_stock, g_stock_size < cart->romImageSize ? g_stock_size : cart->romImageSize);
            free(image);
            set_status("%s could not be loaded; playing with the original script", lang->name, NULL);
            return;
        }
    }
    for (size_t i = 0; !lang->script && i < n; ++i)
        if (cart->rom[i] != image[i] && !skipped(lang, i)) { cart->rom[i] = image[i]; ++taken; }
    /* The expansion: the loaded 1.5 MB image is already padded to 2 MB in memory (a mirror of $A0-$A7 that the
     * game never reads, since a real 2 MB cartridge has the translation there). */
    if (lang->expanded && size > cart->romImageSize && cart->romSize >= size) {
        memcpy(cart->rom + cart->romImageSize, image + cart->romImageSize, size - cart->romImageSize);
        taken += size - cart->romImageSize;
    }
    if (lang->relocate) lang->relocate(cart->rom, cart->romImageSize, image, size);
    int operands = lang->script ? 0 : set_operands(image, size);
    fprintf(stderr, "[lang] operands set: %d\n", operands);
    free(image);
    snes_program_sources_apply(snes_program_module_active(), cart->rom, cart->romImageSize, "language");
    fprintf(stderr, "[lang] native bodies invalidated by the language: %u\n", snes_program_sources_invalidated());
    g_active = lang;
    char bytes[32];
    snprintf(bytes, sizeof bytes, "%zu", taken);
    set_status("%s (%s bytes of data)", lang->name, bytes);
}

/* The game uploads its letters (tile t from $A4:C740 + 16t, or $A4:C640 + 16t from $100 on) twice, as 2bpp tiles at
 * VRAM word $4000 and as the low planes of 4bpp tiles at word 0 (battle menus), once, at boot; later loads touch only a few of them. A save state made in another language brings that language's
 * letters along, and the text would be drawn with them until the next boot. So each tile of a loaded state that is
 * still the original's letter gets this language's. A tile that holds anything else is the game's and stays. */
void BofLangAfterStateLoad(void)
{
    if (!g_active || !g_stock || !g_ppu || !g_snes || !g_snes->cart || g_stock_size < 0x126640) return;
    const uint8_t *rom = g_snes->cart->rom;
    int hits = 0;
    for (int t = 0x10; t < 0x200; ++t) {
        const size_t at = (t >= 0x100 ? 0x124640u : 0x124740u) + 16u * (size_t)t;
        if (!memcmp(g_stock + at, rom + at, 16)) continue;
        for (int copy = 0; copy < 2; ++copy) {
            uint16_t *v = &g_ppu->vram[copy ? 16 * t : 0x4000 + 8 * t];
            int same = 1;
            for (int y = 0; same && y < 8; ++y) same = v[y] == (uint16_t)(g_stock[at + 2 * y] | g_stock[at + 2 * y + 1] << 8);
            if (!same) continue;
            for (int y = 0; y < 8; ++y) v[y] = (uint16_t)(rom[at + 2 * y] | rom[at + 2 * y + 1] << 8);
            ++hits;
        }
    }
    if (hits) fprintf(stderr, "[lang] state from the original English: %d letter tiles replaced\n", hits);
}

const char *BofLangCode(void) { return g_active && g_active->script != kScriptEnglish ? g_active->code : "en"; }
int BofLangScript(void) { return g_active && g_active->script; }
int BofLangExpanded(void) { return g_active && (g_active->expanded || g_active->script == kScriptFrench); }
const char *BofLangStatus(void) { return g_status; }

/* ---- After the machine exists (host hook on_machine_ready) ---------------------------------------------- */

extern void MkDir(const char *path);   /* desktop host */

/* Choices for the settings row: English, then every language this build knows, in kLanguages order. */
static const char *g_choice_labels[1 + kLanguageCount];
static char g_choice_text[1 + kLanguageCount][48];

static int choice_of(const char *code)
{
    for (int i = 0; i < kLanguageCount; ++i)
        if (!strcmp(code, kLanguages[i].code)) return 1 + i;
    return 0;
}
static int lang_get(void *ud) { (void)ud; char buf[32]; return choice_of(wanted_code(buf, sizeof buf)); }
static int lang_running(void *ud) { (void)ud; return g_active ? choice_of(g_active->code) : 0; }
static void lang_set(void *ud, int value)
{
    (void)ud;
    char path[1024];
    if (value < 0 || value > kLanguageCount || !snesrecomp_exe_dir_path("language.txt", path, sizeof path)) return;
    FILE *f = fopen(path, "wb");
    if (!f) { fprintf(stderr, "[lang] cannot write %s\n", path); return; }
    fputs(value ? kLanguages[value - 1].code : "en", f);
    fclose(f);
}

void BofLangOnMachineReady(void)
{
    /* Saves: a translation stores names and text in its own letter codes, so each language keeps its own
     * battery save and save states (saves/<code>/). English stays in saves/ as before. */
    if (g_active && g_active->script == kScriptEnglish) {
        /* The same letters and the same save as the original English game, so it shares its saves. */
        SnesRa_SetBlocked("Achievements need the original English script");
    } else if (g_active) {
        char root[64];
        snprintf(root, sizeof root, "saves/%s", g_active->code);
        MkDir("saves");
        MkDir(root);
        if (!RtlSetSaveBaseRoot(root)) fprintf(stderr, "[lang] could not use %s for saves\n", root);
        /* Achievements are defined against the English game; a translation changes the text in memory they
         * may read. Off for this session, with the reason shown. */
        static char reason[128];
        snprintf(reason, sizeof reason, "Achievements need the English game (playing in %s)", g_active->name);
        SnesRa_SetBlocked(reason);
    }

    for (int i = 0; i <= kLanguageCount; ++i) {
        const char *name = i ? kLanguages[i - 1].name : "English";
        size_t n = 0;
        for (; name[n] && n + 1 < sizeof g_choice_text[i]; ++n)
            g_choice_text[i][n] = (char)(name[n] >= 'a' && name[n] <= 'z' ? name[n] - 32 : name[n]);
        g_choice_text[i][n] = 0;
        g_choice_labels[i] = g_choice_text[i];
    }
    SnesSettingItem it;
    memset(&it, 0, sizeof it);
    it.kind = kSnesSetting_Header;
    it.label = "GAME";
    snes_settings_menu_add(&it);
    memset(&it, 0, sizeof it);
    it.kind = kSnesSetting_Choice;
    it.label = "LANGUAGE";
    it.choices = g_choice_labels;
    it.count = 1 + kLanguageCount;
    it.get = lang_get;
    it.set = lang_set;
    it.running = lang_running;
    it.restart = 1;
    it.help = "Needs its .ips in the languages folder. Translations have their own saves.";
    snes_settings_menu_add(&it);
}
