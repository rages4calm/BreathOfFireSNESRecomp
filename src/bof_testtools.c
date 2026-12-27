/* Developer test commands for the robot player (tools/robot): Lua's game.command(name, args). Compiled only with
 * SNESRECOMP_ENABLE_LUA, which no player build has.
 *   shot FILE.bmp      the picture as drawn, side areas included
 *   look               the picture in numbers: brightness, then for the left side, the middle and the right side the share of
 *                      the commonest colour in percent and that colour, and a sum of the middle
 *   pad MASK           player 1 holds these buttons (hex), as from a real pad: through the title's own input code
 *   formation F [BG]   the next battle fights this formation (hex), on this battle ground */
#include "bof_testtools.h"

#if !defined(SNESRECOMP_ENABLE_LUA) || !SNESRECOMP_ENABLE_LUA
void BofTestToolsOnMachineReady(void) {}
#else

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bof_teleport.h"
#include "common_rtl.h"
#include "lua_bridge.h"
#include "snes/ppu.h"

extern Ppu *g_ppu;
extern uint32_t g_bof_test_pad;   /* src/main.c */

static void WriteBmp(const char *path)
{
    const int w = 256 + g_ppu->extraFrameLeft + g_ppu->extraFrameRight, h = 224;
    const uint32_t row = ((uint32_t)w * 3u + 3u) & ~3u, img = row * (uint32_t)h, size = 54 + img;
    FILE *f = fopen(path, "wb");
    if (!f) return;
    uint8_t head[54] = {'B', 'M'}, *line = calloc(1, row);
    memcpy(head + 2, &size, 4);
    head[10] = 54; head[14] = 40;
    memcpy(head + 18, &w, 4);
    memcpy(head + 22, &h, 4);
    head[26] = 1; head[28] = 24;
    memcpy(head + 34, &img, 4);
    fwrite(head, 1, sizeof head, f);
    for (int y = h - 1; line && y >= 0; y--) {
        const uint8_t *src = g_ppu->renderBuffer + (size_t)y * g_ppu->renderPitch;
        for (int x = 0; x < w; x++) memcpy(line + x * 3, src + x * 4, 3);
        fwrite(line, 1, row, f);
    }
    free(line);
    fclose(f);
}

static void Look(char *result, size_t cap)
{
    const int l = g_ppu->extraFrameLeft, r = g_ppu->extraFrameRight, x0[4] = { 0, l, l + 256, l + 256 + r };
    unsigned share[3] = { 0 }, colour[3] = { 0 }, h = 2166136261u;
    for (int part = 0; part < 3; part++) {
        static uint16_t count[32768];
        memset(count, 0, sizeof count);
        unsigned n = 0, best = 0;
        for (int y = 2; y < 222; y += 2) for (int x = x0[part]; x < x0[part + 1]; x += 2) {
            const uint8_t *p = g_ppu->renderBuffer + (size_t)y * g_ppu->renderPitch + (size_t)x * 4;
            const unsigned c = (unsigned)(p[0] >> 3 | (p[1] >> 3) << 5 | (p[2] >> 3) << 10);
            n++;
            if (++count[c] > count[best]) best = c;
            if (part == 1) h = (h ^ c) * 16777619u;
        }
        share[part] = n ? count[best] * 100u / n : 0;
        colour[part] = best;
    }
    snprintf(result, cap, "%d %u %u %u %u %u %u %08X", g_ppu->inidisp & 0x80 ? -1 : g_ppu->inidisp & 15,
             share[0], colour[0], share[1], colour[1], share[2], colour[2], h);
}

static int GameCommand(const char *name, const char *args, char *result, size_t cap)
{
    if (!strcmp(name, "__reset")) { BofTestNextBattle(-1, -1); return 1; }
    if (!strcmp(name, "formation")) {
        unsigned f, bg = 0;
        const int n = sscanf(args, "%x %x", &f, &bg);
        if (n < 1 || f > 0xFF || bg > 0xFF) { snprintf(result, cap, "formation wants 00-FF [00-FF]"); return 0; }
        BofTestNextBattle((int)f, n > 1 ? (int)bg : -1);
        return 1;
    }
    if (!g_ppu || !g_ppu->renderBuffer) { snprintf(result, cap, "no picture yet"); return 0; }
    if (!strcmp(name, "pad")) { g_bof_test_pad = (uint32_t)strtoul(args, NULL, 16); return 1; }
    if (!strcmp(name, "shot")) { WriteBmp(args); return 1; }
    if (!strcmp(name, "look")) { Look(result, cap); return 1; }
    snprintf(result, cap, "unknown command %s", name);
    return 0;
}

void BofTestToolsOnMachineReady(void) { lua_bridge_set_game_command_handler(GameCommand); }
#endif
