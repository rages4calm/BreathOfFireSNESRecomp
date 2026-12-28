/* The HUD layer (snesrecomp snes_hud.h) for Breath of Fire: what is drawn over the game picture each presented frame.
 * Presentation only; nothing here writes guest memory, and the host leaves the HUD out of capture footage, save
 * states, replays and netplay.
 *
 *   menu notes      src/bof_menuinfo.c (M11): shop compare, EXP to next, spell info, items owned.
 *   enemy HP        battle (option, off by default): a bar under each enemy the player can see, from its battler
 *                   ($1580 + n*$80: +$00 in play, +$49 bit 7 defeated, bit 2 "no HP shown" record, +$4C max HP, +$4E
 *                   HP, which the game drains 1 a frame, so the bar falls with the game's own number) at its ground
 *                   point (+$06/+$09 minus the BG1 camera $0CC6/$0CC9). An enemy is "seen" only while a sprite of the
 *                   frame's OAM covers the space just above that point, so one that has not appeared yet, has left or
 *                   is hidden gets no bar. Bar + numbers adds HP/max under it. Unknown HP ($FFFF) shows "??".
 *   GBA battle UI   src/bof_gbaui.c (option, off by default): the GBA release's party panels over the battle strip.
 *   speedrun timer  src/bof_timer.c, in the corner its option names.
 *   captions        src/bof_tts.c: the page being read aloud.
 *   text pack       src/bof_textpack.c (option, off by default): dialogue in the player's own translation and font.
 *
 * All of it hides while the screen is blanked or fading (INIDISP brightness below 15), so nothing floats over a
 * black transition.
 *
 * Tests: BOF_HUD_SHOT="<frame>:<name>,..." with BOF_HUD_SHOT_DIR=<dir> writes <name>.hud.bmp, the field at twice its
 * size with the HUD composited over it as the host would, at the end of the emulated frame whose snes_frame_counter
 * is <frame> (the frame numbers a script's "dump" lines log); "<first>-<last>:<name>" writes <name>_<frame>.hud.bmp for
 * every frame of the range. BOF_ENEMY_HP=off|bar|numbers overrides the option. */
#include "bof_hud.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common_rtl.h"
#include "host_paths.h"
#include "host_main.h"
#include "snes_hud.h"
#include "snes_settings_menu.h"
#include "snes_overlay_draw.h"
#include "snes/ppu.h"
#include "bof_menuinfo.h"
#include "bof_bagnames.h"
#include "bof_timer.h"
#include "bof_tts.h"
#include "bof_gbaui.h"
#include "bof_textpack.h"

static uint16_t rd16(unsigned a) { return (uint16_t)(g_ram[a] | g_ram[a + 1] << 8); }

int BofHudPictureVisible(void)
{
    return g_ppu && !PPU_forcedBlank(g_ppu) && PPU_brightness(g_ppu) == 15;
}

static int pillar_of(int canvas_w) { const int fw = canvas_w / 2; return fw > 256 ? (fw - 256) / 2 : 0; }

/* ---------------------------------------------------------------- enemy HP */

enum { kHpOff, kHpBar, kHpNumbers, kHpModes };
static const char *const kHpNames[kHpModes] = { "off", "bar", "numbers" };
static const char *const kHpText[kHpModes] = { "OFF", "BAR", "BAR + NUMBERS" };
static int s_hp_mode;

/* Sprite sizes by OBSEL bits 5-7 (small, large), square. The 16x32 / 32x64 tall modes are taken as their width. */
static void obj_sizes(int *small, int *large)
{
    static const int kSmall[8] = { 8, 8, 8, 16, 16, 32, 16, 16 }, kLarge[8] = { 16, 32, 64, 32, 64, 64, 32, 32 };
    const int s = (g_ppu->obsel >> 5) & 7;
    *small = kSmall[s]; *large = kLarge[s];
}

/* Is any sprite on screen within [x0, x1) x [y0, y1) (field pixels of the 256-wide picture)? */
static int oam_covers(int x0, int y0, int x1, int y1)
{
    int small, large;
    obj_sizes(&small, &large);
    for (int i = 0; i < 128; i++) {
        const uint16_t a = g_ppu->oam[2 * i];
        const int hi = (g_ppu->highOam[i >> 2] >> ((i & 3) * 2)) & 3;
        int x = (a & 0xFF) | (hi & 1) << 8, y = a >> 8;
        if (x >= 256) x -= 512;
        if (y >= 224) y -= 256;   /* sprites hidden at y 224..255 wrap above the top */
        const int sz = hi & 2 ? large : small;
        if (y + sz <= 0) continue;
        if (x < x1 && x + sz > x0 && y < y1 && y + sz > y0) return 1;
    }
    return 0;
}

static int s_hp_logged[8];

/* Enemies standing close together (the eight of formation $70): a bar and number that would cover another's goes to the
 * nearest free place above or below. Field pixels; a place once taken is kept until its own place is clear by a margin. */
typedef struct { int x0, y0, x1, y1; } HpBox;
static HpBox s_hp_box[8];
static int s_hp_boxes, s_hp_off[8];

static int hp_free(int x, int y, int half, int tall, int room)
{
    if (y < 4 || y > 140) return 0;
    for (int i = 0; i < s_hp_boxes; i++) {
        const HpBox *b = &s_hp_box[i];
        if (x - half - room < b->x1 && x + half + room > b->x0 && y - room < b->y1 && y + tall + room > b->y0) return 0;
    }
    return 1;
}

static int hp_place(int n, int x, int y, int half, int tall)
{
    int off = 0, found = hp_free(x, y, half, tall, s_hp_off[n] ? 3 : 0);
    if (!found && s_hp_off[n]) { off = s_hp_off[n]; found = hp_free(x, y + off, half, tall, 0); }
    for (int d = 0; d <= 110 && !found; d++) {
        off = d; found = hp_free(x, y + off, half, tall, 0);
        if (!found) { off = -d; found = hp_free(x, y + off, half, tall, 0); }
    }
    if (!found) off = 0;
    s_hp_off[n] = off;
    y += off;
    s_hp_box[s_hp_boxes++] = (HpBox){ x - half, y, x + half, y + tall };
    return y;
}

/* A window of the game (BG2, the only thing there in a battle) lies over field point x, y: the status screen. */
static int window_at(int x, int y)
{
    if ((g_ppu->bgmode & 7) != 1 || x < 0 || x > 255 || y < 0 || y > 223) return 0;
    return BofGbaUiMapTile(x, y) != 0;
}

static int draw_enemy_hp(uint32_t *px, int stride, int w, int h)
{
    if (s_hp_mode == kHpOff || !(g_ram[0x0088] & 0x80) || !g_ppu || !BofHudPictureVisible()) return 0;
    const int ox = 2 * pillar_of(w);
    const int camx = rd16(0x0CC6), camy = rd16(0x0CC9);
    int drew = 0;
    s_hp_boxes = 0;
    for (int n = 0; n < 8; n++) {
        const unsigned b = 0x1580 + n * 0x80;
        if (!g_ram[b] || (g_ram[b + 0x49] & 0x80)) { s_hp_logged[n] = 0; continue; }
        const int ax = (int)rd16(b + 0x06) - camx, ay = (int)rd16(b + 0x09) - camy;
        if (ax < 0 || ax > 255 || ay < 8 || ay > 223) continue;
        if (!oam_covers(ax - 10, ay - 40, ax + 10, ay - 4)) continue;
        const int max = rd16(b + 0x4C), hp = rd16(b + 0x4E);
        if (!max && !hp) continue;   /* not an enemy: the second body the game draws while a boss attacks (issue 33) */
        const int unknown = (g_ram[b + 0x49] & 0x04) || max == 0xFFFF || max == 0;
        char buf[16];
        if (unknown) snprintf(buf, sizeof buf, "??");
        else snprintf(buf, sizeof buf, "%d", hp);
        const int tw = 16 * (int)strlen(buf), numbers = s_hp_mode == kHpNumbers || unknown;
        const int bw = 28, bx = ax - bw / 2, half = numbers && tw / 2 > bw ? tw / 4 + 1 : bw / 2 + 1;
        const int by = hp_place(n, ax, ay + 3 > 140 ? 140 : ay + 3, half, numbers ? 13 : 5);
        if (window_at(ax, by) || window_at(ax, by + 6)) continue;
        /* canvas: 2x the field */
        snes_ovl_fill_rect(px, stride, h, ox + 2 * bx - 2, 2 * by - 2, 2 * bw + 4, 8, 0xE0101018u);
        if (!unknown) {
            const int fill = hp >= max ? 2 * bw : 2 * bw * hp / max;
            const uint32_t col = hp * 4 <= max ? 0xFFFF5040u : hp * 2 <= max ? 0xFFFFD040u : 0xFF50E060u;
            snes_ovl_fill_rect(px, stride, h, ox + 2 * bx, 2 * by, fill, 4, col);
        }
        if (numbers) {
            snes_ovl_fill_rect(px, stride, h, ox + 2 * ax - tw / 2 - 2, 2 * by + 6, tw + 4, 18, 0xC0101018u);
            snes_ovl_draw_text(px, stride, h, ox + 2 * ax - tw / 2, 2 * by + 7, buf, 0xFFFFFFFFu, 2);
        }
        if (getenv("BOF_HUD_LOG") && s_hp_logged[n] != hp + 1) {
            s_hp_logged[n] = hp + 1;
            fprintf(stderr, "[hud] enemy %d id %02X at %d,%d HP %d/%d%s\n", n, g_ram[b + 0x0E], ax, ay, hp, max, unknown ? " (??)" : "");
        }
        drew = 1;
    }
    return drew;
}

static int hp_get(void *ud) { (void)ud; return s_hp_mode; }
static void hp_set(void *ud, int v)
{
    (void)ud;
    if (v < 0 || v >= kHpModes) return;
    s_hp_mode = v;
    char path[1024];
    if (!snesrecomp_exe_dir_path("enemy_hp.txt", path, sizeof path)) return;
    FILE *f = fopen(path, "wb");
    if (f) { fprintf(f, "%s\n", kHpNames[v]); fclose(f); }
}

/* ---------------------------------------------------------------- the registered elements */

static int draw_menus(uint32_t *px, int stride, int w, int h)
{
    const int a = BofBagNamesDraw(px, stride, w, h, pillar_of(w));
    return BofMenuInfoDraw(px, stride, w, h, pillar_of(w)) | a;
}
static int draw_timer(uint32_t *px, int stride, int w, int h) { return BofTimerHudDraw(px, stride, w, h); }
static int draw_captions(uint32_t *px, int stride, int w, int h) { return BofTtsCaptionDraw(px, stride, w, h); }

/* ---------------------------------------------------------------- test shots */

typedef struct Shot { uint32_t frame, last; char name[48]; } Shot;
static Shot s_shots[32];
static int s_shot_count;
static char s_shot_dir[512];

static void put16(uint8_t *p, unsigned v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, unsigned v) { put16(p, v & 0xFFFF); put16(p + 2, v >> 16); }

static void write_shot(const uint8_t *field, const char *name)
{
    const int fw = snesrecomp_desktop_frame_width(), fh = snesrecomp_desktop_frame_height();
    const int cw = 2 * fw, ch = 2 * fh;
    uint32_t *canvas = (uint32_t *)calloc((size_t)cw * ch, 4);
    uint8_t *frame = (uint8_t *)malloc((size_t)cw * ch * 4);
    if (!canvas || !frame) { free(canvas); free(frame); return; }
    for (int y = 0; y < ch; y++)
        for (int x = 0; x < cw; x++)
            memcpy(frame + ((size_t)y * cw + x) * 4, field + ((size_t)(y / 2) * fw + x / 2) * 4, 4);
    SnesHudRect dirty = { 0, 0, 0, 0 };
    if (snes_hud_compose(canvas, cw, ch, &dirty)) snes_hud_blit(frame, cw * 4, cw, ch, canvas, cw, ch, &dirty);
    char path[1024];
    snprintf(path, sizeof path, "%s/%s.hud.bmp", s_shot_dir, name);
    FILE *f = fopen(path, "wb");
    if (f) {
        const int row = cw * 3;
        uint8_t hdr[54] = { 'B', 'M' };
        put32(hdr + 2, 54u + (unsigned)(row * ch)); put32(hdr + 10, 54); put32(hdr + 14, 40);
        put32(hdr + 18, (unsigned)cw); put32(hdr + 22, (unsigned)ch); put16(hdr + 26, 1); put16(hdr + 28, 24);
        put32(hdr + 34, (unsigned)(row * ch));
        fwrite(hdr, 1, sizeof hdr, f);
        uint8_t *line = (uint8_t *)malloc((size_t)row);
        for (int y = ch - 1; y >= 0 && line; y--) {
            for (int x = 0; x < cw; x++) memcpy(line + x * 3, frame + ((size_t)y * cw + x) * 4, 3);
            fwrite(line, 1, (size_t)row, f);
        }
        free(line);
        fclose(f);
        fprintf(stderr, "[hud] shot %s (frame %d, %dx%d)\n", path, snes_frame_counter, cw, ch);
    }
    free(canvas);
    free(frame);
}

void BofHudEndSimFrame(const uint8_t *field, unsigned number)
{
    (void)number;
    const uint32_t n = (uint32_t)snes_frame_counter;
    for (int i = 0; i < s_shot_count; i++) {
        const Shot *s = &s_shots[i];
        if (n < s->frame || n > s->last) continue;
        if (s->last == s->frame) { write_shot(field, s->name); continue; }
        char name[64];
        snprintf(name, sizeof name, "%s_%06u", s->name, n);
        write_shot(field, name);
    }
}

/* ---------------------------------------------------------------- wiring */

void BofHudOnMachineReady(void)
{
    char path[1024], word[16] = "";
    if (snesrecomp_exe_dir_path("enemy_hp.txt", path, sizeof path)) {
        FILE *f = fopen(path, "rb");
        if (f) { if (fscanf(f, "%15s", word) == 1) for (int i = 0; i < kHpModes; i++) if (!strcmp(word, kHpNames[i])) s_hp_mode = i; fclose(f); }
    }
    const char *e = getenv("BOF_ENEMY_HP");
    if (e) for (int i = 0; i < kHpModes; i++) if (!strcmp(e, kHpNames[i])) s_hp_mode = i;

    e = getenv("BOF_HUD_SHOT");
    const char *dir = getenv("BOF_HUD_SHOT_DIR");
    snprintf(s_shot_dir, sizeof s_shot_dir, "%s", dir && *dir ? dir : ".");
    while (e && *e && s_shot_count < (int)(sizeof s_shots / sizeof s_shots[0])) {
        Shot *s = &s_shots[s_shot_count];
        int used = 0;
        if (sscanf(e, "%u-%u:%47[^,]%n", &s->frame, &s->last, s->name, &used) == 3 && s->last >= s->frame) {
        } else if (used = 0, sscanf(e, "%u:%47[^,]%n", &s->frame, s->name, &used) >= 2) {
            s->last = s->frame;
        } else break;
        s_shot_count++;
        e += used;
        if (*e == ',') e++;
    }

    snes_hud_register_draw(BofGbaPortraitsDraw);   /* the faces first: the menu notes go over them */
    snes_hud_register_draw(BofTextPackDraw);
    snes_hud_register_draw(draw_menus);
    snes_hud_register_draw(draw_enemy_hp);
    snes_hud_register_draw(BofGbaUiDraw);   /* under the captions and the timer */
    snes_hud_register_draw(draw_captions);
    snes_hud_register_draw(draw_timer);

    SnesSettingItem it;
    memset(&it, 0, sizeof it);
    it.kind = kSnesSetting_Choice;
    it.label = "ENEMY HP";
    it.choices = kHpText;
    it.count = kHpModes;
    it.get = hp_get;
    it.set = hp_set;
    it.help = "In battle, a bar under each enemy you can see shows its HP, falling as the game takes damage off. "
              "Bar + numbers adds the HP under it. Applies at once.";
    snes_settings_menu_add(&it);

    BofGbaUiOnMachineReady();   /* BATTLE UI and the GBA ROM rows, after ENEMY HP */
}
