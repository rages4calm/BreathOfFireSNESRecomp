/* Definitive Edition gameplay switches (the Breath of Fire Definitive Edition 4.1 hack, reimplemented on the original
 * game; none of its text). Each is off by default, and off it changes nothing: every hook returns 0, every operand
 * and data byte is the original. docs/DEFINITIVE.md describes them for players.
 *
 * DEFINITIVE FIELD CHANGES (de_field.txt)
 *  - Warp to Prima. The towns the Warp list shows are flags $F0-$FE, set as each town's map is entered ($80:D450,
 *    list $81:90B9). Entry 15 of that list ($02E, Romero House Basement) sets flag $FF, which no menu shows. On:
 *    entering Prima ($0FD) sets flag $FF instead, and the list ($87:CE3B) gets a sixth row whose first slot is Prima
 *    (place name 22, the other two empty); picking it ($87:C7F3 accepts index 15) goes to Prima's Dragon Shrine
 *    ($156) at $0C68,$A76C ($87:98C2). A save that visited Romero House Basement already has flag $FF, so Prima
 *    shows from the start there.
 *  - Warp underwater: the spell ($87:C9D2) works only on the world map (map 0); on, also on the Ocean Floor ($11F).
 *  - Woods ($8F:EB14, the world-map woods test): Bo leading passes, Karn leading passes only as Shin. On: any fusion
 *    that has Bo in it (Shin, Doof, Puka; the hack's code lets Debo through too, against its own readme).
 *  - The underwater ripple Prima and the Ocean Floor get ($8B:F920) also on Arad ($0B9) and Prima's interiors
 *    ($154-$165).
 *  - Scande shortcut: once Nina has rejoined as an adult (flag $1D), the first flag set while byte $549B holds only
 *    $DF (the G.Bar traded for the Icicle) also sets $D8 (the broken elevator examined) and $DE (Jade asked about the
 *    D.Heart), so the D.Heart and B.Parts can be had without going back to Scande. Checked after every flag set
 *    ($80:CE11), as the hack does.
 *  - Camlon exit: object flag $59 removes the ten rubble objects (type $59, records $8A:B20E-B23B) that block the
 *    middle of Camlon castle 1F (map $00D) until the story clears it. On, the first flag set while byte $5484
 *    holds exactly flags $21, $24 and $27 (Sara's stone scene, the frog killed, the intro chest) also sets object
 *    flag $59 ($7E:54EB bit 1), so after the frog the way out is straight down. Checked headless: walking up from
 *    the 1F entrance stops at the rubble without the flag and reaches map $00F with it.
 *
 * KARN FUSION ORDER (de_fusion.txt): Definitive swaps Karn's first two fusions, so the one learned first is Debo
 * (Karn, Ox, Gobi) and the second Shin (Karn, Bo, Gobi). The form in $7E:5030 (high nibble 1-4) keeps its number;
 * everything that names a fusion by that number changes together:
 *  - the names in the fusion records ($8B:97BD, $8B:97CC: 8 bytes each);
 *  - the damage multiplier of a fused attacker ($81:F3B6, word by battle form 0-3, read at $84:DDF8: Shin $1B4,
 *    Debo $200), as the hack swaps it;
 *  - data the battle and the field read by form: the members each fusion takes in battle ($81:EFF6 + 3n), the
 *    battle tables at $81:F05B, $81:F063 (sprite), $81:F0CE, $81:F0D5, $81:F0F7, the field palettes ($81:F40E) and
 *    sprite sets ($81:F43F), and the event scripts' form masks ($81:F821; the hack leaves this one, so a script that
 *    reacts to Shin would react to Debo);
 *  - code: Shin's field actions ($87:8C38, $87:A630), Debo's ($84:FF79), the fusion that needs $0DE1 bit 2
 *    ($87:CA79), which followers hide ($8A:E262/E272), the members the field check needs ($8A:E2B0 jump table), and
 *    the woods test above. The AP costs and learn levels stay with the order (the records' other bytes).
 *
 * CONTINUE AFTER THE ENDING (de_ngplus.txt): the ending's last step ($85:FD94, cutscene $1C state $0E) warps to the
 * title screen (map $68). On, as the hack: flags $40-$47 become $7B, flags $C6, $C9 and $CA are set (the hack
 * toggles them), every member but the leader is back in the party ($48 bit 6 clear), +$83/$84 of all eight blocks are
 * cleared (the hack skips the leader's, which the ending leaves set and which then freezes him),
 * $0C89, $1082 and $0DE1 are cleared and $0CAE = 1, and the warp goes to Drogen (map $01) at $0E88,$C4BC instead,
 * with the party, levels, items and gold as they were. Nothing is saved: the player saves as usual.
 *  Kaiser: the hack also sets $1049 bit 6 there (the leader's, Ryu's, status bit 6: "zombie" in the original) and
 *  turns that status into Ryu's Kaiser form. Its zombie stat rule ($80:DFF6) becomes INT 255, ACT 255, ATK and DEF
 *  x2 (cap 999), with no night penalty; Ryu's two status palettes ($8F:DB40 field, $8F:DE00 battle) are recoloured
 *  gold; the bit makes him immune to sleep and silence ($B4:9E90/9EA0 from $84:D040/D06E) and survives the inn and
 *  cures ($80:CD74, $94:FC08/FC15, the Light bangle). Everything else that reads the bit is the original's zombie
 *  code, so in the hack Kaiser Ryu also has a red name in battle and his whole dragon list greyed out.
 *  Here the bit stays a status. "Kaiser" is one byte of the game block, $7E:53C0 = 'K' ($4B): nothing in the game
 *  reads or writes $53C0-$53F1 (between the eight member records and $53F2), new games clear it ($80:F6E6), and it
 *  travels with the battery save and save states. With this switch on and the byte set, Ryu (id 0) gets the stats
 *  ($80:DFEF here, and the C recalc in src/bof_debalance.c), the gold palettes ($84:EB0E field, $83:B4B1 battle,
 *  and the party rotate's copy in src/bof_defx.c) and the sleep/silence immunity (exactly the hack's: the rest of
 *  those handlers still runs). None of the zombie side effects: his name stays white and his dragons stay usable.
 *
 * DEFINITIVE BALANCE (de_balance.txt): the hack's battle math, spells, enemy stats, gear and its effects, dragons,
 * and its gear in shops, chests and the flea market: src/bof_debalance.c.
 *
 * DEFINITIVE LEVELS (de_levels.txt): the hack's EXP table ($8B:C000), growth per level and join records ($81:9608).
 * Members who join later start at higher levels. The hack joins everyone with 0 EXP and lets its shared pool lift
 * them; here they join with the EXP their level needs, so the switch also works without the pool.
 *
 * DEFINITIVE ART (de_art.txt): the hack's portraits, sprite touch-ups and palettes, read from the player's own patch
 * (nothing of it is in this repository). The hack uploads its portraits, raw tiles, with its own code; here they go
 * above the game's 1.5 MB ($B5:9000, $B5:A000) and the graphics table's two entries point there.
 *
 * Diagnostics only (BOF_DE_PROBE): every object that loads with its type/flag, every object flag test.
 * mod_hooks and mod_operands in recomp/bank00, 02, 03, 04, 05, 07, 0a, 0b, 0f.cfg. */
#include "bof_definitive.h"
#include "bof_debalance.h"
#include "bof_debalance_data.h"
#include "bof_defx.h"
#include "bof_lang.h"
#include "bof_romedit.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common_cpu_infra.h"
#include "common_rtl.h"
#include "host_paths.h"
#include "mod_operand.h"
#include "snes_settings_menu.h"
#include "snes/snes.h"

extern int snes_frame_counter;

typedef struct Option {
    const char *file, *env, *label, *help;
    const char *const *words, *const *texts;
    int value;
} Option;

static const char *const kOffOn[] = { "off", "on" };
static const char *const kOffOnText[] = { "OFF", "ON" };
static const char *const kOrder[] = { "original", "definitive" };
static const char *const kOrderText[] = { "ORIGINAL", "DEFINITIVE" };

static const char s_art_none[] = "NO .IPS FOUND";
static const char *s_art_text[] = { "OFF", "ON" };

enum { kBalance, kLevels, kField, kFusion, kNgPlus, kArt, kOptions };
static Option s_opt[kOptions] = {
    { "de_balance.txt", "BOF_DE_BALANCE", "DEFINITIVE BALANCE",
      "On: the hack's balance: element weaknesses, Wisdom boosts spells, its spell lists, enemy and gear stats, new gear, dragon AP costs, Ryu's field spells. Saves compatible.",
      kOffOn, kOffOnText, 0 },
    { "de_levels.txt", "BOF_DE_LEVELS", "DEFINITIVE LEVELS",
      "On: the hack's EXP table (high levels come much sooner), smaller gains per level for most, and higher levels for members who join later. Levels you have stay. Saves compatible.",
      kOffOn, kOffOnText, 0 },
    { "de_field.txt", "BOF_DE_FIELD", "DEFINITIVE FIELD CHANGES",
      "On: Warp to Prima (early once Romero's basement is seen) and the sea floor; Bo fusions cross woods; Arad ripples; no Prima torches; desert tiles; Camlon opens after the frog; no Scande trip.",
      kOffOn, kOffOnText, 0 },
    { "de_fusion.txt", "BOF_DE_FUSION", "KARN FUSION ORDER",
      "Definitive: Karn's first fusion is Debo and the second Shin (names, looks and abilities). Change it while Karn is not fused. Saves stay compatible.",
      kOrder, kOrderText, 0 },
    { "de_ngplus.txt", "BOF_DE_NGPLUS", "CONTINUE AFTER THE ENDING",
      "On: after the ending you are back in Drogen with your party, levels and items, and can keep playing and save. Dialogue unchanged; saves stay compatible.",
      kOffOn, kOffOnText, 0 },
    { "de_art.txt", "BOF_DE_ART", "DEFINITIVE ART",
      "On: the hack's portraits, sprite touch-ups and colours, read from its .ips in the languages folder. A screen already open changes when you open it again.",
      kOffOn, s_art_text, 0 },
};

static int on(int k) { return s_opt[k].value == 1; }
int BofDeFieldOn(void) { return on(kField); }
int BofDeBalanceOn(void) { return on(kBalance); }
int BofDeLevelsOn(void) { return on(kLevels); }
int BofDeFusionOn(void) { return on(kFusion); }

enum { kKaiserAt = 0x53C0, kKaiserMark = 0x4B };   /* 'K' */
int BofDeKaiserSet(const uint8 *r) { return r[kKaiserAt] == kKaiserMark; }
/* Ryu's member block (any of the eight), Kaiser unlocked, the switch on. */
/* Ryu's block with Kaiser unlocked, whatever the switch says. */
static int kaiser_ryu(const uint8 *r, uint16 blk)
{
    return blk >= 0x1000 && blk < 0x1500 && (blk - 0x1000) % 0xA0 == 0 && r[blk] != 0 && r[blk + 0x0E] == 0 &&
           BofDeKaiserSet(r);
}
int BofDeKaiser(const uint8 *r, uint16 blk) { return on(kNgPlus) && kaiser_ryu(r, blk); }

static uint16 map_now(const uint8 *r) { return (uint16)(r[0x0C8E] | r[0x0C8F] << 8); }
static uint32 at(uint32 pc24, uint16 pc) { return (pc24 & 0xFF0000u) | pc; }

/* ---- Definitive field changes ---------------------------------------------------------------------------- */

/* $80:D474 LDA $7E549E (16-bit A): the map matched list entry X/2. On: Romero House Basement ($02E) no longer marks. */
uint32 BofDeWarpVisit(CpuState *cpu, uint32 pc24)
{
    if (!on(kField) || map_now(cpu->ram) != 0x02E) return 0;
    return at(pc24, 0xD484);
}

/* $80:D484 SEP #$20; RTL, the end of the visited-town update. On: Prima ($0FD) sets flag $FF. */
uint32 BofDeWarpVisitPrima(CpuState *cpu, uint32 pc24)
{
    (void)pc24;
    if (on(kField) && map_now(cpu->ram) == 0x0FD) cpu->ram[0x549F] |= 0x80;
    return 0;
}

/* $87:CE7B LDA $87CE94,X; JSL $80E25D: the name of Warp slot X (flag $F0 + X is set). On: slot 15 is Prima (22);
 * slots 16-17 of the sixth row test flags $00/$01 (the 8-bit counter wraps) and draw nothing. */
uint32 BofDeWarpName(CpuState *cpu, uint32 pc24)
{
    if (!on(kField)) return 0;
    const unsigned x = cpu->X & 0xFF;
    if (x < 15) return 0;
    if (x > 15) return at(pc24, 0xCE83);
    cpu->A = (uint16)((cpu->A & 0xFF00) | 22);
    return at(pc24, 0xCE7F);
}

/* $87:98CE LDA $8AFD70,X (16-bit, X = slot * 2): the shrine of the chosen town. On: slot 15 is Prima's ($156). */
uint32 BofDeWarpMap(CpuState *cpu, uint32 pc24)
{
    if (!on(kField) || cpu->X != 30) return 0;
    cpu->A = 0x0156;
    return at(pc24, 0x98D2);
}

/* $87:98E3 CMP #$01CF (A = the map, X/Y the spot): Prima's shrine has its own spot. */
uint32 BofDeWarpXY(CpuState *cpu, uint32 pc24)
{
    if (!on(kField) || cpu->A != 0x0156) return 0;
    cpu->X = 0x0C68;
    cpu->Y = 0xA76C;
    return at(pc24, 0x98EE);
}

/* $87:C9D2 LDX $0C8E; BNE (can't use here): Warp only on the world map. On: also on the Ocean Floor ($11F). */
uint32 BofDeWarpCast(CpuState *cpu, uint32 pc24)
{
    if (!on(kField) || map_now(cpu->ram) != 0x11F) return 0;
    return at(pc24, 0xC9D7);
}

/* $8F:EB2D CMP #$10; BNE $EADE (A = Karn's form, $5030 & $F0; Karn leads): Shin passes the woods. The fusion order
 * moves Shin to form $20; the field switch lets every fusion with Bo pass (all but Debo). A is set so the game's
 * own compare takes the right branch. */
uint32 BofDeWoods(CpuState *cpu, uint32 pc24)
{
    (void)pc24;
    if (!on(kField) && !on(kFusion)) return 0;
    const unsigned f = cpu->A & 0xF0;
    const unsigned shin = on(kFusion) ? 0x20 : 0x10, debo = on(kFusion) ? 0x10 : 0x20;
    const int pass = on(kField) ? (f != 0 && f != debo) : f == shin;
    cpu->A = (uint16)((cpu->A & 0xFF00) | (pass ? 0x10 : 0x00));
    return 0;
}

/* $8B:F96A CPX #$00FD (16-bit X = the map): Prima and the Ocean Floor get ripple effects 0 and 2. */
uint32 BofDeRipple(CpuState *cpu, uint32 pc24)
{
    if (!on(kField)) return 0;
    const uint16 x = cpu->X;
    if (x != 0x0B9 && !(x >= 0x154 && x < 0x166)) return 0;
    return at(pc24, 0xF974);
}

/* $80:CE25, right after the event-flag setter's store. */
uint32 BofDeFlagSet(CpuState *cpu, uint32 pc24)
{
    (void)pc24;
    if (!on(kField)) return 0;
    uint8 *r = cpu->ram;
    if (r[0x5484] == 0x92) r[0x54EB] |= 0x02;                         /* $21, $24, $27 alone -> object flag $59 */
    if ((r[0x5483] & 0x20) && r[0x549B] == 0x80) r[0x549B] = 0xC1;   /* flag $1D; $DF alone -> + $D8, $DE */
    return 0;
}

static void apply_field(void)
{
    if (!on(kField)) { snes_mod_operand_clear(0x87CE3Eu); snes_mod_operand_clear(0x87C7F3u); return; }
    if (!snes_mod_operand_set(0x87CE3Eu, 5) || !snes_mod_operand_set(0x87C7F3u, 0x10))
        fprintf(stderr, "[de] no mod_operand for the Warp list in this build\n");
}

/* ---- Karn fusion order ----------------------------------------------------------------------------------- */

/* Byte pairs exchanged in the cartridge data (the two fusions' entries), and the two 8-byte names. */
typedef struct Pair { uint32 a, b; uint8 n; } Pair;
static const Pair kFusionData[] = {
    { 0x81EFF6u, 0x81EFF9u, 1 }, { 0x81F05Bu, 0x81F05Du, 1 }, { 0x81F063u, 0x81F064u, 1 }, { 0x81F0CEu, 0x81F0CFu, 1 },
    { 0x81F0D5u, 0x81F0D6u, 1 }, { 0x81F0F7u, 0x81F0F8u, 1 }, { 0x81F40Eu, 0x81F410u, 2 }, { 0x81F43Fu, 0x81F440u, 1 },
    { 0x81F821u, 0x81F822u, 1 }, { 0x8B97BDu, 0x8B97CCu, 8 },
    { 0x81F3B6u, 0x81F3B8u, 2 },   /* the fused attacker's damage multiplier ($84:DDF8, word by battle form): $1B4 / $200 */
};
typedef struct Operand { uint32 pc; uint16 value; } Operand;
static const Operand kFusionOperands[] = {
    { 0x84FF79u, 0x10 }, { 0x878C38u, 0x20 }, { 0x87A630u, 0x20 }, { 0x87CA79u, 0x00 }, { 0x8AE262u, 0x10 }, { 0x8AE272u, 0x20 },
};
static uint8 s_fusion_orig[sizeof kFusionData / sizeof kFusionData[0]][2][8];
static int s_fusion_saved;

static uint32 image_off(uint32 addr) { return ((addr >> 16) & 0x7Fu) * 0x8000u + (addr & 0x7FFFu); }

static void apply_fusion(void)
{
    for (size_t i = 0; i < sizeof kFusionOperands / sizeof kFusionOperands[0]; i++) {
        const Operand *o = &kFusionOperands[i];
        if (!on(kFusion)) snes_mod_operand_clear(o->pc);
        else if (!snes_mod_operand_set(o->pc, o->value)) fprintf(stderr, "[de] no mod_operand at $%06X\n", (unsigned)o->pc);
    }
    BofRomEditRequest();   /* the data pairs: at the next frame boundary (src/bof_romedit.c) */
}

/* The data pairs exchanged while on, the player's bytes while off, written into the edit's copy of the image
 * (src/bof_romedit.c). The first fill sees the player's image and keeps both sides of every pair. */
void BofDefinitiveFillFusion(uint8_t *image, size_t size)
{
    const size_t n = sizeof kFusionData / sizeof kFusionData[0];
    if (!s_fusion_saved) {
        for (size_t i = 0; i < n; i++) {
            const uint32 a = image_off(kFusionData[i].a), b = image_off(kFusionData[i].b);
            if (a + kFusionData[i].n > size || b + kFusionData[i].n > size) continue;
            memcpy(s_fusion_orig[i][0], image + a, kFusionData[i].n);
            memcpy(s_fusion_orig[i][1], image + b, kFusionData[i].n);
        }
        s_fusion_saved = 1;
    }
    const int sw = on(kFusion);
    for (size_t i = 0; i < n; i++) {
        const uint32 a = image_off(kFusionData[i].a), b = image_off(kFusionData[i].b);
        if (a + kFusionData[i].n > size || b + kFusionData[i].n > size) continue;
        memcpy(image + a, s_fusion_orig[i][sw ? 1 : 0], kFusionData[i].n);
        memcpy(image + b, s_fusion_orig[i][sw ? 0 : 1], kFusionData[i].n);
    }
}

/* ---- Levels, field data and art: more cartridge data (src/bof_romedit.c) ----------------------------------- */

enum { kMaxLevelRuns = 512, kMaxFieldRuns = 16 };
static uint8_t s_level_orig[kMaxLevelRuns][16], s_field_orig[kMaxFieldRuns][16];
static int s_extra_saved;

static void overlay(uint8_t *image, size_t size, const BofDeBytes *t, int n, uint8_t (*orig)[16], int is_on)
{
    for (int i = 0; i < n; i++) {
        const uint32 o = image_off(t[i].pc24);
        if (o + t[i].n > size) continue;
        if (!s_extra_saved) memcpy(orig[i], image + o, t[i].n);
        memcpy(image + o, is_on ? t[i].bytes : orig[i], t[i].n);
    }
}

typedef struct ArtRange { uint32 from; uint16 n; } ArtRange;   /* in the original's own places */
static const ArtRange kArtRange[] = {
    { 0x8F860E, 0x0A }, { 0x8F8C9A, 0x02 }, { 0x8F9406, 0x82 }, { 0x8FC032, 0x03 }, { 0x8FC08C, 0x30 },
    { 0x8FC4A2, 0x1E }, { 0x8FCDAC, 0x04 }, { 0x8FCF16, 0x07 },                               /* palettes */
    { 0x95C66C, 0x4C9 }, { 0xA5D46C, 0x6A }, { 0xA6B96C, 0x03 }, { 0xA6BDE1, 0x39 }, { 0xA6BEA1, 0x39 },
    { 0xA6C0A0, 0x38 }, { 0xA0B960, 0x38 },                                                   /* tiles */
};
enum { kArtRanges = (int)(sizeof kArtRange / sizeof kArtRange[0]), kArtMax = 0x900,
       kFaces = 0x70000, kFacesBytes = 0x1200,   /* $8E:8000 in the hack: the eight, then grown-up Nina */
       kFacesTo = 0x1A9000,                               /* $B5:9000 and $B5:A000 */
       kFacesEntry = 0x100005, kNinaEntry = 0x100208 };   /* $A0:8000 + 5 * record 1 and 0x68 */
static uint8_t s_art_new[kArtMax], s_art_orig[kArtMax], s_faces[kFacesBytes], s_entry_orig[2][5];
static int s_art = -1;   /* -1 not looked for, 0 no patch, 1 read */

static void read_art(void)
{
    size_t size = 0;
    uint8_t *de = BofLangDefinitiveImage(&size);
    s_art = 0;
    if (de && size > 0x180000u) {
        size_t at_ = 0;
        for (int i = 0; i < kArtRanges; at_ += kArtRange[i].n, i++)
            memcpy(s_art_new + at_, de + image_off(kArtRange[i].from), kArtRange[i].n);
        memcpy(s_faces, de + kFaces, kFacesBytes);
        s_art = 1;
    } else
        fprintf(stderr, "[de] no Definitive Edition 4.1 patch in the languages folder: the art stays the original's\n");
    free(de);
    s_art_text[1] = s_art ? "ON" : s_art_none;
}

static void fill_art(uint8_t *image, size_t size)
{
    size_t at_ = 0;
    if (!s_extra_saved) {
        for (int i = 0; i < kArtRanges; at_ += kArtRange[i].n, i++)
            memcpy(s_art_orig + at_, image + image_off(kArtRange[i].from), kArtRange[i].n);
        memcpy(s_entry_orig[0], image + kFacesEntry, 5);
        memcpy(s_entry_orig[1], image + kNinaEntry, 5);
        at_ = 0;
    }
    if (on(kArt) && s_art != 1) read_art();   /* asked again each time it is turned on: the patch may be there now */
    const int want = on(kArt) && s_art == 1;
    for (int i = 0; i < kArtRanges; at_ += kArtRange[i].n, i++)
        memcpy(image + image_off(kArtRange[i].from), (want ? s_art_new : s_art_orig) + at_, kArtRange[i].n);
    /* The portraits need the memory above the game's 1.5 MB, which some translations fill. */
    Cart *cart = g_snes->cart;
    const int faces = want && !BofLangExpanded() && size <= kFacesTo && cart->romSize >= kFacesTo + kFacesBytes;
    if (faces) memcpy(cart->rom + kFacesTo, s_faces, kFacesBytes);
    static const uint8_t kEntry[2][5] = { { 0x00, 0x90, 0xB5, 0x00, 0x10 }, { 0x00, 0xA0, 0xB5, 0x00, 0x02 } };
    memcpy(image + kFacesEntry, faces ? kEntry[0] : s_entry_orig[0], 5);
    memcpy(image + kNinaEntry, faces ? kEntry[1] : s_entry_orig[1], 5);
}

void BofDefinitiveFillExtras(uint8_t *image, size_t size)
{
    if (size < 0x180000u) return;
    overlay(image, size, kBofDeLevels, kBofDeLevelsCount < kMaxLevelRuns ? kBofDeLevelsCount : kMaxLevelRuns, s_level_orig, on(kLevels));
    overlay(image, size, kBofDeField, kBofDeFieldCount < kMaxFieldRuns ? kBofDeFieldCount : kMaxFieldRuns, s_field_orig, on(kField));
    fill_art(image, size);
    s_extra_saved = 1;
}

/* $8A:E2B0 JMP ($E2B4,X) (X = fusion slot * 2): the members each fusion needs on the field. Slots 0 and 1 exchange. */
uint32 BofDeFusionNeeds(CpuState *cpu, uint32 pc24)
{
    (void)pc24;
    if (!on(kFusion)) return 0;
    if (cpu->X == 0) cpu->X = 2;
    else if (cpu->X == 2) cpu->X = 0;
    return 0;
}

/* ---- Continue after the ending --------------------------------------------------------------------------- */

/* $85:FDA1 LDA #$68; LDX #$0080; LDY #$707C, then JSR $8000 (warp) at $85:FDA9. */
uint32 BofDeEndingWarp(CpuState *cpu, uint32 pc24)
{
    if (!on(kNgPlus)) return 0;
    uint8 *r = cpu->ram;
    r[0x5488] = 0x7B;                 /* flags $40-$47 */
    r[0x5498] |= 0x40;                /* $C6 */
    r[0x5499] |= 0x06;                /* $C9, $CA */
    /* The hack clears +$83/+$84 of the followers only (and one block past the party). The ending leaves a
     * scene offset in the leader's +$83 too, which freezes him in Drogen, so all eight blocks are cleared. */
    for (unsigned b = 0x1000; b < 0x1500; b += 0xA0) {
        if (b != 0x1000 && r[b] != 0) r[b + 0x48] &= (uint8)~0x40;
        r[b + 0x83] = 0; r[b + 0x84] = 0;
    }
    r[0x0C89] = 0; r[0x1082] = 0; r[0x0DE1] = 0;
    r[0x0CAE] = 1; r[0x0CAF] = 0;
    r[kKaiserAt] = kKaiserMark;       /* the hack: $1049 |= $40 */
    BofDeBalanceRequestRecalc();      /* Kaiser's stats before the first menu, not only after the next battle */
    cpu->A = 0x0001;
    cpu->X = 0x0E88;
    cpu->Y = 0xC4BC;
    fprintf(stderr, "[de] continue after the ending: Drogen at frame %d\n", snes_frame_counter);
    return at(pc24, 0xFDA9);
}

/* ---- Kaiser (Ryu after the ending) ----------------------------------------------------------------------- */

/* Ryu's stats as the hack's rewritten zombie rule gives them, from the ATK and DEF just calculated the usual way. */
void BofDeKaiserStats(uint8 *b)
{
    unsigned atk = (unsigned)(b[0x5D] | b[0x5E] << 8) * 2u, def = (unsigned)(b[0x5F] | b[0x60] << 8) * 2u;
    if (atk > 999) atk = 999;
    if (def > 999) def = 999;
    b[0x5D] = (uint8)atk; b[0x5E] = (uint8)(atk >> 8);
    b[0x5F] = (uint8)def; b[0x60] = (uint8)(def >> 8);
    b[0x61] = 0xFF; b[0x62] = 0xFF;   /* INT, ACT */
}

/* $80:DFEF LDA $49 (D = the member block, 8-bit A): the stat recalc's zombie step. On for Kaiser Ryu: his stats, then
 * the step's RTL ($E035); MAG follows from INT and ACT as usual. */
uint32 BofDeKaiserRecalc(CpuState *cpu, uint32 pc24)
{
    if (!BofDeKaiser(cpu->ram, cpu->D)) return 0;
    BofDeKaiserStats(&cpu->ram[cpu->D]);
    return at(pc24, 0xE035);
}

static void kaiser_palette(uint8 *r, unsigned at_, const uint8 *pal)
{
    for (unsigned i = 0; i < 32; i++) { r[(0x0500 + at_ + i) & 0xFFFF] = pal[i]; r[(0x0700 + at_ + i) & 0xFFFF] = pal[i]; }
}

/* Where Ryu's battle palette was last loaded and the colours the game loaded there: flipping CONTINUE AFTER THE
 * ENDING in battle swaps them in place at once (kaiser_refresh). The field reloads his palette instead. */
static struct { int valid; unsigned at; uint8 normal[32]; } s_kbattle;
static int s_kpal_pending;

/* After the game (or the party rotate) copied Ryu's usual 32 bytes to $0500/$0700 + at: note them, then Kaiser's
 * colours over them while the switch is on. */
static void kaiser_loaded(uint8 *r, uint16 blk, unsigned at_, int battle)
{
    if (!kaiser_ryu(r, blk)) return;
    at_ &= 0xFFFF;
    if (battle) {
        s_kbattle.valid = 1; s_kbattle.at = at_;
        for (unsigned i = 0; i < 32; i++) s_kbattle.normal[i] = r[(0x0500 + at_ + i) & 0xFFFF];
    }
    if (on(kNgPlus)) kaiser_palette(r, at_, battle ? kBofDeKaiserBattle : kBofDeKaiserField);
}

void BofDeKaiserFieldLoaded(uint8 *r, uint16 blk, unsigned at_) { kaiser_loaded(r, blk, at_, 0); }

/* $84:EB0E SEP #$20, after a member's field palette was copied to $0500/$0700 + slot * 32 (Y is past its end). */
uint32 BofDeKaiserFieldPal(CpuState *cpu, uint32 pc24)
{
    (void)pc24;
    kaiser_loaded(cpu->ram, cpu->D, (uint16)(cpu->Y - 32), 0);
    return 0;
}

/* $83:B4B1 SEP #$20, after a battler's palette was copied (Y is past its end). Ryu in his own form only: a dragon
 * keeps its palette. */
uint32 BofDeKaiserBattlePal(CpuState *cpu, uint32 pc24)
{
    (void)pc24;
    if (!(cpu->ram[(uint16)(cpu->D + 0x48)] & 0x08)) kaiser_loaded(cpu->ram, cpu->D, (uint16)(cpu->Y - 32), 1);
    return 0;
}

/* The switch flipped. On the field, Ryu's palette is reloaded the way the game loads it (src/bof_defx.c, the
 * party rotate's copy of $84:EA92), which the Kaiser hook colours; with the field menu open, after it closes. In
 * battle, where a buffer still holds exactly the colours Ryu had before (his usual ones, or Kaiser's), the other
 * set goes there and the game uploads the buffers ($00A3 bit 1, as the battle loader does); "before" is what the
 * battle loader last loaded for him, or, with no load seen since start-up (a save state loaded mid-battle), the
 * plain choice the loader makes. A buffer that holds anything else (a dragon form, a status palette, a fade in
 * progress) is left to the game's next load, which the hooks colour.
 * Returns 0 to try again at the next frame. */
static int kaiser_refresh(uint8 *r)
{
    if (!BofDeKaiserSet(r)) return 1;
    if (r[0x1001] == 2 && !r[0x0C89]) {   /* the field ($80:E3CC's test, as the party rotate) */
        if (r[0x0C8A]) return 0;
        for (uint16 blk = 0x1000; blk < 0x1500; blk += 0xA0)
            if (kaiser_ryu(r, blk) && r[blk + 0x0F] < 4) BofDefxMemberPalette(r, blk);
        return 1;
    }
    if (!r[0x0C89]) return 1;   /* neither field nor battle: the next load colours him */
    const int now = on(kNgPlus);
    int any = 0;
    for (uint16 blk = 0x1000; blk < 0x1500; blk += 0xA0) {
        if (!kaiser_ryu(r, blk) || (r[blk + 0x48] & 0x08)) continue;   /* a dragon keeps its colours */
        const unsigned at_ = (unsigned)r[blk + 0x0F] * 32u;           /* $83:B483: the battler's slot x 32 */
        uint8 normal[32];
        if (s_kbattle.valid && s_kbattle.at == at_) memcpy(normal, s_kbattle.normal, 32);
        else if (!(r[blk + 0x48] & 0x20) && g_snes && g_snes->cart && g_snes->cart->rom) {
            /* no load seen since start-up (a save state loaded in battle): $83:B45B's plain choice,
             * $8F:8000 + the word at $81:F045 + id x 2 (Ryu: id 0) */
            const uint8 *rom = g_snes->cart->rom;
            const uint32 t = image_off(0x81F045u);
            const uint16 y = (uint16)(rom[t] | rom[t + 1] << 8);
            for (unsigned i = 0; i < 32; i++) normal[i] = rom[image_off(0x8F8000u) + ((y + i) & 0x7FFFu)];
        } else continue;
        const uint8 *from = now ? normal : kBofDeKaiserBattle, *to = now ? kBofDeKaiserBattle : normal;
        int same = 1;
        for (unsigned i = 0; i < 32 && same; i++)
            same = r[(0x0500 + at_ + i) & 0xFFFF] == from[i] && r[(0x0700 + at_ + i) & 0xFFFF] == from[i];
        if (!same) continue;
        kaiser_palette(r, at_, to);
        any = 1;
    }
    if (any) r[0x00A3] |= 2;
    return 1;
}

/* src/main.c, at a frame boundary before the frame runs. */
void BofDefinitiveBeforeFrame(void)
{
    if (s_kpal_pending && kaiser_refresh(g_ram)) s_kpal_pending = 0;
}

/* $84:D040 AND #$3F; ORA #$40; STA $0074,Y (sleep lands on Y) and $84:D06E ORA #$80; STA $0074,Y (silence): Kaiser
 * is immune. As in the hack only the status store is skipped; the rest of each handler runs. */
uint32 BofDeKaiserSleep(CpuState *cpu, uint32 pc24)
{
    return BofDeKaiser(cpu->ram, cpu->Y) ? at(pc24, 0xD047) : 0;
}
uint32 BofDeKaiserSilence(CpuState *cpu, uint32 pc24)
{
    return BofDeKaiser(cpu->ram, cpu->Y) ? at(pc24, 0xD073) : 0;
}

/* ---- Diagnostics ----------------------------------------------------------------------------------------- */

static int s_probe;

/* $82:A00C STA $39: an object from the records at $8A:AD00 (Y) loads with its type, which is also its flag. */
uint32 BofDeObjectProbe(CpuState *cpu, uint32 pc24)
{
    (void)pc24;
    if (s_probe) fprintf(stderr, "[de] object f=%d map=%03X rec=$8A:%04X type=%02X\n", snes_frame_counter,
                         map_now(cpu->ram), (unsigned)(0xAD00u + cpu->Y) & 0xFFFF, cpu->A & 0xFF);
    return 0;
}

/* $84:E2B3 STA $0010 (A = the object flag tested). */
uint32 BofDeBFlagProbe(CpuState *cpu, uint32 pc24)
{
    (void)pc24;
    if (s_probe) fprintf(stderr, "[de] object flag test f=%d map=%03X flag=%02X\n", snes_frame_counter,
                         map_now(cpu->ram), cpu->A & 0xFF);
    return 0;
}

/* ---- Options --------------------------------------------------------------------------------------------- */

static int word_value(const Option *o, const char *w)
{
    for (int i = 0; i < 2; i++)
        if (!strcmp(w, o->words[i])) return i;
    return -1;
}

static void load(Option *o)
{
    char path[1024], word[32] = "";
    if (snesrecomp_exe_dir_path(o->file, path, sizeof path)) {
        FILE *f = fopen(path, "r");
        if (f) {
            if (fscanf(f, "%31s", word) == 1 && word_value(o, word) >= 0) o->value = word_value(o, word);
            fclose(f);
        }
    }
    const char *e = getenv(o->env);   /* test override; never saved */
    if (e && word_value(o, e) >= 0) o->value = word_value(o, e);
}

static int opt_get(void *ud) { return ((Option *)ud)->value; }
static void opt_set(void *ud, int value)
{
    Option *o = (Option *)ud;
    if (value < 0 || value > 1) return;
    o->value = value;
    if (o == &s_opt[kField]) { apply_field(); BofRomEditRequest(); }
    if (o == &s_opt[kLevels] || o == &s_opt[kArt]) BofRomEditRequest();
    if (o == &s_opt[kFusion]) apply_fusion();
    if (o == &s_opt[kBalance]) { BofDeBalanceApply(); BofDefxApplyCaps(); }
    if (o == &s_opt[kNgPlus]) { BofDeBalanceRequestRecalc(); s_kpal_pending = 1; }   /* Kaiser's stats and colours */
    char path[1024];
    if (!snesrecomp_exe_dir_path(o->file, path, sizeof path)) return;
    FILE *f = fopen(path, "wb");
    if (!f) { fprintf(stderr, "[de] cannot write %s\n", path); return; }
    fprintf(f, "%s\n", o->words[value]);
    fclose(f);
}

static void arm(uint32 pc)
{
    if (!snes_mod_hook_arm(pc, true)) fprintf(stderr, "[de] no mod_hook at $%06X in this build\n", (unsigned)pc);
}

void BofDefinitiveOnMachineReady(void)
{
    for (int i = 0; i < kOptions; i++) load(&s_opt[i]);
    /* Every hook returns 0 while its switch is off; armed once, so a switch flipped in the menu applies at once. */
    static const uint32 kHooks[] = { 0x80D474u, 0x80D484u, 0x80CE25u, 0x87CE7Bu, 0x8798CEu, 0x8798E3u, 0x87C9D2u,
                                     0x8FEB2Du, 0x8BF96Au, 0x8AE2B0u, 0x85FDA1u, 0x80DFEFu, 0x84EB0Eu,
                                     0x83B4B1u, 0x84D040u, 0x84D06Eu };
    for (size_t i = 0; i < sizeof kHooks / sizeof kHooks[0]; i++) arm(kHooks[i]);
    s_probe = getenv("BOF_DE_PROBE") != NULL;
    if (s_probe) { arm(0x82A00Cu); arm(0x84E2B3u); }
    apply_field();
    apply_fusion();
    BofDeBalanceOnMachineReady();
    BofDefxApplyCaps();   /* the caps the balance switch shares with uncap (src/bof_defx.c, set up before this) */
    for (int i = 0; i < kOptions; i++) {
        SnesSettingItem it;
        memset(&it, 0, sizeof it);
        it.kind = kSnesSetting_Choice;
        it.label = s_opt[i].label;
        it.choices = s_opt[i].texts;
        it.count = 2;
        it.get = opt_get;
        it.set = opt_set;
        it.ud = &s_opt[i];
        it.help = s_opt[i].help;
        snes_settings_menu_add(&it);
    }
}
