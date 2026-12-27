/* Screen wave effects: On / Off (accessibility). On by default, which is the game as it is.
 *
 * The wave. On map load $8B:F920 (stat_0BF920) starts the field ripple for some maps (JSR $F9AC per effect; Prima
 * $0FD, the Ocean Floor $11F and the Undersea Volcano $0E4-$0E7 get effects 0+2; $08B, $090 and $07F effect 4; $056
 * effect 6; $11A effect 0; $0EC and $0ED effect 2; with the Definitive field changes also Arad $0B9 and Prima's
 * interiors $154-$165, src/bof_definitive.c). Each effect has a slot: slot 1 ($7E:6010 non-zero) uses the camera
 * block at $0CC0, slot 2 ($7E:6020) the one at $0D20. Each frame $8B:FA57 rebuilds per-line scroll offsets, and
 * indirect HDMA (mode 2) writes a BGnHOFS on every line: the slot's camera X plus an offset of a few pixels, one
 * 32-line period repeated down the screen. Which PPU layer a slot moves depends on the map (measured): Arad and the
 * Ocean Floor ripple BG1 and BG2 (channels 7 and 6, $210D and $210F, from $7E:4C00 / $7E:4800, slots 1 and 2);
 * $07F and $090 ripple BG2 ($210F) around slot 1's camera; $056 ripples BG1 ($210D) around slot 2's. So the layers
 * are taken from the enabled HDMA channels aimed at a BGnHOFS, and each line is matched to the nearest active
 * slot's camera. On a map without the ripple the registers simply hold the camera blocks' words ($0CC6 / $0D26 for
 * X, $0CC9 / $0D29 for Y, mod 1024; checked on Arad and on map $0CC).
 *
 * Event waves. Every BG scroll HDMA in the game goes through one allocator ($80:A79F, descriptors at $8A:F800); the
 * horizontal ones are the ripple's (6, 7, 19, 20) and four that field event scripts start (bank $82: $82:DA39
 * desc 12 and $82:DBAC desc 15 on BG1, $82:E023 desc 16 on BG2, $82:E406 desc 27 on BG3; bank $8A: $8A:D79B desc
 * 12). Their tables are built from the same camera words. $82:DBAC is a wobble whose amplitude grows to the end of
 * the effect; the others slide or step bands of lines (a split, a sweep). No battle code sets up a BG scroll HDMA. Off
 * also holds an event effect still while it is a wave: on the previous field drawn, every HDMA line of the layer lay
 * within kNear pixels of a camera word, on both sides of it. A slide (one side) or a sweep that leaves the screen is
 * left as the game draws it, so a scene's own movement is never cut half-way.
 *
 * Off holds it still at display time only: the field is drawn line by line as the framework's beam driver draws it
 * (snes_beam_frame_driver_draw_ppu_frame_observed: replay the line's register writes, draw it), and between the two
 * the rippling layers' scroll is set back to the camera the HDMA offsets were added to. Nothing the game owns is
 * touched: the HDMA tables, WRAM and the guest's registers are as they were (ppu_rasterRenderEnd puts the guest's
 * register file back after the picture), so saves, rewind, run-ahead, netplay and achievements see the same game.
 *
 * Which camera. Each line's value is the picture's camera X plus an offset of the ripple's 32-line period (Arad:
 * -3..+2). The camera block at $0CC6 / $0D26 is a frame ahead of the picture: the game moves it after the NMI has
 * written the registers, so the field drawn after a frame shows the value the block held when that frame began
 * (measured walking in Arad: the lines' span is -3..+2 around the block's value at the frame's start on every frame,
 * still or walking, and BGnVOFS likewise equals the vertical word from the frame's start). BofWaveBeforeFrame takes
 * that value. A line more than kNear pixels from every active slot's camera is left alone, and so is everything
 * during a battle, so a scene that uses HDMA scroll for something else keeps its own.
 *
 * Option: wave.txt ("on" / "off") beside the game; the launcher writes it, the in-game row too. BOF_WAVE=on|off
 * overrides it for tests. BOF_WAVE_LOG=1 prints, for each field drawn while a ripple runs, each layer's offsets
 * around the held camera (the proof that it is the right one: they stay one fixed span, walking or not). */
#include "bof_wave.h"
#include "bof_flash.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common_cpu_infra.h"
#include "common_rtl.h"
#include "host_paths.h"
#include "snes/dma.h"
#include "snes/ppu.h"
#include "snes/snes.h"
#include "snes_settings_menu.h"

enum { kLines = 224, kNear = 32 };

static int s_on = 1;   /* the game as it is */
static int s_log = -1;

static const char *const kOnOff[] = { "off", "on" };
static const char *const kOnOffText[] = { "OFF", "ON" };

static unsigned W(unsigned a) { return g_ram[a] | (unsigned)g_ram[a + 1] << 8; }
static int Dist(unsigned a, unsigned b) { const int d = (int)((a - b) & 0x3FF); return d > 512 ? 1024 - d : d; }

static const unsigned kCamX[2] = { 0x0CC6, 0x0D26 };
static unsigned s_frame_cam_y;
static unsigned s_frame_cam[2];   /* the camera blocks as the frame being run began: what its picture shows */

void BofWaveBeforeFrame(void)
{
    for (int k = 0; k < 2; k++) s_frame_cam[k] = W(kCamX[k]) & 0x3FF;
    s_frame_cam_y = W(0x0CC9) & 0x3FF;
}

void BofWaveCamera(unsigned *x, unsigned *y) { *x = s_frame_cam[0]; *y = s_frame_cam_y; }

/* BG1-BG3 whose BGnHOFS an enabled HDMA channel writes (bit n = BG n+1). */
static unsigned HdmaScrollLayers(void)
{
    unsigned layers = 0;
    if (!g_dma) return 0;
    for (int c = 0; c < 8; c++) {
        const DmaChannel *ch = &g_dma->channel[c];
        if (!(g_snesrecomp_last_hdmaen >> c & 1) || ch->fromB) continue;
        if (ch->bAdr == 0x0D || ch->bAdr == 0x0F || ch->bAdr == 0x11) layers |= 1u << ((ch->bAdr - 0x0D) / 2);
    }
    return layers;
}

static int s_event_wave[3];   /* per layer: the last field drawn showed an event wave on it */

void BofWaveDrawFrame(SnesBeamRasterObserver *observer, void *context)
{
    if (s_log < 0) s_log = getenv("BOF_WAVE_LOG") ? atoi(getenv("BOF_WAVE_LOG")) : 0;
    static int no_slots = -1;   /* BOF_WAVE_NO_SLOTS=1 (tests): ignore the ripple slots, so a ripple map goes the event way */
    if (no_slots < 0) no_slots = getenv("BOF_WAVE_NO_SLOTS") != NULL;
    const unsigned slots = no_slots ? 0 : (g_ram[0x6010] ? 1u : 0u) | (g_ram[0x6020] ? 2u : 0u);
    const int in_battle = (g_ram[0x0088] & 0x80) && (g_ram[0x0028] & 0x80);
    const unsigned layers = in_battle ? 0 : HdmaScrollLayers();
    if (!layers) memset(s_event_wave, 0, sizeof s_event_wave);
    const int dim = g_bof_flash_dim;   /* 15 = none (src/bof_flash.c) */
    if ((dim == 15 && ((s_on && !s_log) || !layers)) || !g_ppu || !PpuPixelsRequested() || !ppu_rasterReplayReady()) {
        snes_beam_frame_driver_draw_ppu_frame_observed(observer, context);
        return;
    }
    /* As snes_beam_frame_driver_draw_ppu_frame_observed draws, with the rippling layers' scroll set between a
     * line's register writes and its pixels. A ripple map holds to its slots' cameras; otherwise a layer the last
     * field showed waving holds to the nearer camera word. */
    int lo[3] = { 1024, 1024, 1024 }, hi[3] = { -1024, -1024, -1024 }, held[3] = { 0, 0, 0 }, far[3] = { 0, 0, 0 };
    int near_lines[3] = { 0, 0, 0 }, cam_of[3] = { -1, -1, -1 };
    ppu_rasterRenderBegin(g_ppu);
    for (int line = 1; line <= kLines; line++) {
        ppu_rasterApplyLine(g_ppu, line - 1);
        for (int b = 0; b < 3; b++) {
            if (!(layers >> b & 1)) continue;
            const unsigned h = g_ppu->hScroll[b];
            const unsigned cams = slots ? slots : 3u;
            int best = -1, best_d = kNear + 1;
            for (int k = 0; k < 2; k++)
                if ((cams >> k & 1) && Dist(h, s_frame_cam[k]) < best_d) { best = k; best_d = Dist(h, s_frame_cam[k]); }
            if (best < 0) { far[b]++; continue; }
            const unsigned still = s_frame_cam[best];
            const int off = (int)((h - still + 512) & 0x3FF) - 512;
            if (off < lo[b]) lo[b] = off;
            if (off > hi[b]) hi[b] = off;
            near_lines[b]++;
            cam_of[b] = best;
            if (!s_on && (slots || s_event_wave[b])) { g_ppu->hScroll[b] = (uint16_t)still; held[b]++; }
        }
        const uint8_t bright = g_ppu->inidisp;
        if (dim < 15 && (bright & 15)) {
            const int b = (bright & 15) * dim / 15;
            g_ppu->inidisp = (uint8_t)((bright & 0xF0) | (b ? b : 1));
        }
        if (!g_snes->disableRender || observer) ppu_renderRasterLine(g_ppu, line);
        if (observer) observer(g_ppu, (unsigned)line, context);
        g_ppu->inidisp = bright;
    }
    ppu_rasterRenderEnd(g_ppu);
    for (int b = 0; b < 3; b++) {
        s_event_wave[b] = !slots && (layers >> b & 1) && !far[b] && near_lines[b] >= 32 && lo[b] < 0 && hi[b] > 0;
        if (s_log && (layers >> b & 1))
            fprintf(stderr, "[wave] f=%d BG%d %s cam=%d still=%u offsets=[%d..%d] far=%d held=%d lines\n",
                    snes_frame_counter, b + 1, slots ? "ripple" : s_event_wave[b] ? "event-wave" : "other",
                    cam_of[b] + 1, cam_of[b] >= 0 ? s_frame_cam[cam_of[b]] : 0, lo[b], hi[b], far[b], held[b]);
    }
}

/* ---------------------------------------------------------------- option */

static void WriteWord(const char *file, const char *word)
{
    char path[1024];
    if (!snesrecomp_exe_dir_path(file, path, sizeof path)) return;
    FILE *f = fopen(path, "wb");
    if (f) { fprintf(f, "%s\n", word); fclose(f); }
}

static int ReadWord(const char *file, char *out, size_t cap)
{
    char path[1024];
    out[0] = 0;
    if (!snesrecomp_exe_dir_path(file, path, sizeof path)) return 0;
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    char fmt[16];
    snprintf(fmt, sizeof fmt, "%%%ds", (int)cap - 1);
    const int ok = fscanf(f, fmt, out) == 1;
    fclose(f);
    return ok;
}

static int OnGet(void *ud) { (void)ud; return s_on; }
static void OnSet(void *ud, int v) { (void)ud; s_on = v != 0; WriteWord("wave.txt", kOnOff[s_on]); }

void BofWaveOnMachineReady(void)
{
    char word[16];
    if (ReadWord("wave.txt", word, sizeof word)) s_on = strcmp(word, "off") != 0;
    const char *e = getenv("BOF_WAVE");
    if (e) s_on = strcmp(e, "off") != 0;

    SnesSettingItem it;
    memset(&it, 0, sizeof it);
    it.kind = kSnesSetting_Choice;
    it.label = "SCREEN WAVE EFFECTS";
    it.choices = kOnOffText;
    it.count = 2;
    it.get = OnGet;
    it.set = OnSet;
    it.help = "Ripples in the underwater places, a misty forest, the lava rooms and some story scenes. Off holds "
              "the picture still, for motion sickness. Applies at once.";
    snes_settings_menu_add(&it);
}
