/* Reduce flashing: Off / On (accessibility, issue #8). Off by default, which is the game as it is.
 *
 * Spells, hits and story scenes flash the picture in several ways (palettes to white, the fixed colour, layers off
 * for a few frames, the master brightness), so this looks at the result and not at the cause. Every shown picture
 * is measured in 16 x 16 pixel cells. Each cell has a reference level: it drops at once when the picture gets
 * darker and climbs back slowly. When more than an eighth of the cells are clearly brighter than their reference,
 * the whole picture is shown darker, just enough to end that, and it comes back one brightness step a picture at
 * most, so a pattern that alternates every frame does not turn into dimming that alternates. A white flash barely
 * brightens the screen, and a strobe settles at a steady, darker picture that comes back over about a second.
 * A small step, one that needs less than kBig, is left alone until the third within 60 pictures.
 * Walking is not a flash: the cells lie on the ground and move with the camera, so light and dark ground passing by
 * is not taken for a change of light (issue 29). Cells that come into view start at their own level.
 *
 * Measured on every scripted battle, the intro and the start of a new game (62 runs, tools/test/flash_meter.py):
 * without it seven runs go past WCAG's three flashes a second over a quarter of the picture, up to 30 a second in
 * a Goddess fight.
 *
 * The step a cell may take at once is 0.08 of full relative luminance, below the 0.10 that WCAG 2 counts as a
 * flash. Strong red counts as brighter than it looks, because red flashes are the more dangerous kind.
 *
 * This lowers the risk; it is not a guarantee. Small flashing areas (an eighth of the picture or less) stay, and
 * nobody has certified the result.
 *
 * Display only: the picture is drawn once more with each line's master brightness ($2100) scaled
 * (src/bof_wave.c), between the raster replay's begin and end, which puts the guest's registers back. Saves,
 * rewind, run-ahead, netplay and achievements see the same game, and smooth motion and the GPU renderer record
 * the dimmed lines like any other.
 *
 * Option: flash.txt ("off" / "on") beside the game; the launcher and the in-game row write it. Tests:
 * BOF_FLASH=on|off overrides it; BOF_FLASH_LOG=<file> writes, for every shown picture, the frame number, the
 * brightness and the mean linear R, G, B of each 16 x 16 cell (tools/test/flash_meter.py reads it). */
#include "bof_flash.h"
#include "bof_wave.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common_rtl.h"
#include "host_paths.h"
#include "snes/ppu.h"
#include "snes_settings_menu.h"

extern int snes_frame_counter;

int g_bof_flash_dim = 15;

enum { kSize = 16, kCols = 256 / kSize, kRows = 224 / kSize, kCells = kCols * kRows };
enum { kBig = 11, kRepeat = 3, kSecond = 60 };
static const float kStep = 0.08f;      /* a cell may brighten this much at once */
static const float kRise = 0.5f / 60;  /* and its reference climbs this much a picture */

static int s_on;
static FILE *s_log;
static float s_lin[256];
static float s_ref[kCells];
static int s_have_ref;
static int s_last = 15;   /* the last picture's brightness */
static int s_over;        /* the last picture was too bright as drawn */
static unsigned s_picture = kSecond, s_step[kRepeat];   /* when the latest such steps began, newest first */

static const char *const kOnOff[] = { "off", "on" };
static const char *const kOnOffText[] = { "OFF", "ON" };

static int CompareFloat(const void *a, const void *b)
{
    const float x = *(const float *)a, y = *(const float *)b;
    return (x > y) - (x < y);
}

/* Mean linear R, G, B of the cells of the 256 x 224 middle, every second pixel each way. The grid starts ox, oy pixels
 * outside the picture; the cells that begin there are left out. */
static void Cells(float out[kCells][3], int ox, int oy)
{
    const int size = kSize, cols = kCols, budget = g_ppu->extraLeftRight;
    for (int i = 0; i < kCells; i++) {
        float sum[3] = { 0, 0, 0 };
        if ((ox && i % cols == 0) || (oy && i < cols)) continue;
        for (int y = 0; y < size; y += 2) {
            const uint8_t *px = &g_ppu->renderBuffer[(size_t)(i / cols * size - oy + y) * g_ppu->renderPitch]
                              + 4 * (budget + i % cols * size - ox);
            for (int x = 0; x < size; x += 2, px += 8)
                for (int c = 0; c < 3; c++) sum[c] += s_lin[px[2 - c]];
        }
        for (int c = 0; c < 3; c++) out[i][c] = sum[c] / (float)(size * size / 4);
    }
}

static float Level(const float rgb[3])
{
    const float lum = 0.2126f * rgb[0] + 0.7152f * rgb[1] + 0.0722f * rgb[2];
    const float red = 0.6f * (rgb[0] - rgb[1] - rgb[2]);   /* saturated red */
    return red > lum ? red : lum;
}

static void Log(int dim)
{
    float c[kCells][3];
    uint16_t out[2 + kCells * 3];
    Cells(c, 0, 0);
    out[0] = (uint16_t)snes_frame_counter;
    out[1] = (uint16_t)dim;
    for (int i = 0; i < kCells * 3; i++) out[2 + i] = (uint16_t)(c[i / 3][i % 3] * 65535.0f);
    fwrite(out, sizeof out, 1, s_log);
}

/* The camera's way since the last picture, 10-bit wrapped. */
static int CameraStep(unsigned now, unsigned before) { return (int)((now - before + 512) & 1023) - 512; }

/* Lay the grid on the ground: its origin, and the references moved by the whole cells the camera went. A cell whose
 * ground was not in the picture before has no reference (below zero). A jump of a cell or more is a cut, not a walk. */
static void FollowCamera(int *ox, int *oy)
{
    static unsigned lx, ly;
    unsigned x, y;
    BofWaveCamera(&x, &y);
    const int dx = CameraStep(x, lx), dy = CameraStep(y, ly);
    *ox = (int)(x % kSize); *oy = (int)(y % kSize);
    if (s_have_ref && (dx || dy) && abs(dx) < kSize && abs(dy) < kSize) {
        const int cx = ((int)(lx % kSize) + dx + kSize) / kSize - 1, cy = ((int)(ly % kSize) + dy + kSize) / kSize - 1;
        float old[kCells];
        memcpy(old, s_ref, sizeof old);
        for (int r = 0; r < kRows; r++)
            for (int c = 0; c < kCols; c++) {
                const int fr = r + cy, fc = c + cx;
                s_ref[r * kCols + c] = fr >= 0 && fr < kRows && fc >= 0 && fc < kCols ? old[fr * kCols + fc] : -1;
            }
    }
    lx = x; ly = y;
}

int BofFlashMeasure(void)
{
    if ((!s_on && !s_log) || !g_ppu || !g_ppu->renderBuffer) return 15;
    if (g_bof_flash_dim < 15) { if (s_log) Log(g_bof_flash_dim); return 15; }   /* the second draw */
    int dim = 15;
    if (s_on) {
        float rgb[kCells][3], lv[kCells], gain[kCells];
        int ox, oy, n = 0;
        FollowCamera(&ox, &oy);
        Cells(rgb, ox, oy);
        for (int i = 0; i < kCells; i++) {
            if ((ox && i % kCols == 0) || (oy && i < kCols)) { lv[i] = -1; s_ref[i] = -1; continue; }
            lv[i] = Level(rgb[i]);
            if (!s_have_ref || s_ref[i] < 0) s_ref[i] = lv[i];
            const float top = s_ref[i] + kStep;
            gain[n++] = lv[i] > top ? top / lv[i] : 1.0f;
        }
        s_have_ref = 1;
        qsort(gain, (size_t)n, sizeof gain[0], CompareFloat);
        /* The master brightness scales the picture before the display's gamma. Rounded down, and never to black. */
        dim = (int)(15.0f * powf(gain[n / 8], 1.0f / 2.2f) + 0.001f);
        if (dim < 1) dim = 1;
        s_picture++;
        if (dim < 15 && !s_over) {
            memmove(s_step + 1, s_step, sizeof s_step - sizeof s_step[0]);
            s_step[0] = s_picture;
        }
        s_over = dim < 15;
        if (s_last == 15 && dim > kBig && s_picture - s_step[kRepeat - 1] >= kSecond) dim = 15;
        if (dim > s_last + 1) dim = s_last + 1;
        s_last = dim;
        const float shown = powf((float)dim / 15.0f, 2.2f);
        for (int i = 0; i < kCells; i++) {
            if (lv[i] < 0) continue;
            const float now = lv[i] * shown, up = s_ref[i] + kRise;
            s_ref[i] = now < up ? now : up;
        }
    }
    if (dim == 15 && s_log) Log(15);
    return dim;
}

/* ---------------------------------------------------------------- option */

static int OnGet(void *ud) { (void)ud; return s_on; }
static void OnSet(void *ud, int v)
{
    (void)ud;
    s_on = v != 0;
    s_have_ref = 0;
    s_last = 15;
    char path[1024];
    if (!snesrecomp_exe_dir_path("flash.txt", path, sizeof path)) return;
    FILE *f = fopen(path, "wb");
    if (!f) { fprintf(stderr, "[flash] cannot write %s\n", path); return; }
    fprintf(f, "%s\n", kOnOff[s_on]);
    fclose(f);
}

void BofFlashOnMachineReady(void)
{
    char path[1024], word[16] = "";
    for (int i = 0; i < 256; i++) s_lin[i] = powf((float)i / 255.0f, 2.2f);
    if (snesrecomp_exe_dir_path("flash.txt", path, sizeof path)) {
        FILE *f = fopen(path, "rb");
        if (f) { if (fscanf(f, "%15s", word) == 1) s_on = !strcmp(word, "on"); fclose(f); }
    }
    const char *e = getenv("BOF_FLASH");
    if (e) s_on = !strcmp(e, "on");
    e = getenv("BOF_FLASH_LOG");
    if (e && *e && !s_log) s_log = fopen(e, "wb");

    SnesSettingItem it;
    memset(&it, 0, sizeof it);
    it.kind = kSnesSetting_Choice;
    it.label = "REDUCE FLASHING";
    it.choices = kOnOffText;
    it.count = 2;
    it.get = OnGet;
    it.set = OnSet;
    it.help = "On: when a spell, hit or scene flashes the screen, the picture is dimmed so it brightens slowly. "
              "Lowers the risk for photosensitive players but cannot promise the game is safe. Applies at once.";
    snes_settings_menu_add(&it);
}
