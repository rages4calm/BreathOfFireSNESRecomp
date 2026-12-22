/* Battle speed (issue #10): attacks, spells and enemy turns at 2x, 3x or 4x, everything the player reads or picks
 * from at the normal speed. Off (1x) by default; battle_speed.txt beside the game holds the number.
 *
 * The battle's menu machine ($0F00, see src/bof_mouse.c) says which part is running: $0F01 = $1E is the round being
 * played out (with $0F02 = 0 or 2 the command windows are still closing). Every command screen, the results text
 * ($24) and the fades around a battle are other values, so they stay at 1x. Two kinds of message can come up during
 * the round: a line in the battle's own window ("Frog seems alright.", $0F02 = $22-$26 while it opens and prints, then
 * up for about 45 frames), and the text engine's, which moves its pointer ($0F42; none seen in 25 boss fights). From
 * either, and for kReadFrames after, the game is at 1x too.
 *
 * Only the pace changes: the host runs the same frames sooner (its title speed), so results, random numbers, replays
 * and saves are what they would be at 1x. The player's own fast-forward wins while it is held. */
#include "bof_battlespeed.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common_rtl.h"
#include "host_main.h"
#include "host_paths.h"
#include "snes_settings_menu.h"

enum { kReadFrames = 90, kSpeeds = 4 };

static const char *const kChoices[kSpeeds] = { "NORMAL", "2X", "3X", "4X" };
static int s_speed = 1;      /* 1..4 */
static int s_read;           /* frames left at 1x for a message */
static unsigned s_text;      /* the text pointer last frame */

static int round_playing(void)
{
    return (g_ram[0x0088] & 0x80) && g_ram[0x0F01] == 0x1E && g_ram[0x0F02] >= 0x04;
}

int BofBattleSpeedInBattle(void) { return s_speed > 1 && (g_ram[0x0088] & 0x80); }

void BofBattleSpeedBeforeFrame(void)
{
    const unsigned text = g_ram[0x0F42] | g_ram[0x0F43] << 8;
    const int line = round_playing() && g_ram[0x0F02] >= 0x22 && g_ram[0x0F02] <= 0x26;
    if (line || text != s_text) s_read = kReadFrames;
    else if (s_read) s_read--;
    s_text = text;
    const int want = s_speed > 1 && round_playing() && !s_read ? s_speed : 0;   /* 0 = normal */
    if (want == snesrecomp_desktop_title_speed()) return;
    snesrecomp_desktop_set_title_speed(want);
    if (getenv("BOF_BATTLE_SPEED_LOG"))
        fprintf(stderr, "[battlespeed] frame %d: speed %d ($0F01=%02X $0F02=%02X)\n", snes_frame_counter, want, g_ram[0x0F01], g_ram[0x0F02]);
}

static int speed_get(void *ud) { (void)ud; return s_speed - 1; }
static void speed_set(void *ud, int value)
{
    (void)ud;
    if (value < 0 || value >= kSpeeds) return;
    s_speed = value + 1;
    char path[1024];
    if (!snesrecomp_exe_dir_path("battle_speed.txt", path, sizeof path)) return;
    FILE *f = fopen(path, "wb");
    if (!f) { fprintf(stderr, "[battlespeed] cannot write %s\n", path); return; }
    fprintf(f, "%d\n", s_speed);
    fclose(f);
}

static int parse(const char *text)
{
    const int v = text ? atoi(text) : 1;
    return v >= 1 && v <= kSpeeds ? v : 1;
}

void BofBattleSpeedOnMachineReady(void)
{
    char path[1024], buf[16] = "";
    if (snesrecomp_exe_dir_path("battle_speed.txt", path, sizeof path)) {
        FILE *f = fopen(path, "rb");
        if (f) { buf[fread(buf, 1, sizeof buf - 1, f)] = 0; fclose(f); }
    }
    s_speed = parse(buf);
    const char *env = getenv("BOF_BATTLE_SPEED");   /* tests; never saved */
    if (env) s_speed = parse(env);

    SnesSettingItem it;
    memset(&it, 0, sizeof it);
    it.kind = kSnesSetting_Choice;
    it.label = "BATTLE SPEED";
    it.choices = kChoices;
    it.count = kSpeeds;
    it.get = speed_get;
    it.set = speed_set;
    it.help = "How fast attacks, spells and enemy turns play out. Battle menus and messages keep their normal speed. "
              "The music follows FAST-FORWARD MUSIC.";
    snes_settings_menu_add(&it);
}
