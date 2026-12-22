/* Speedrun timer core (M10). Off by default.
 *
 * Clocks (docs/research/design-audio.md ยง5):
 *   game time (IGT)  emulated frames from the start, counted after each real frame (never run-ahead's
 *                    speculative ones), / 60.0988 for seconds. Lag frames count, as on a console with a capture
 *                    card; time frozen in the Esc menu does not (no frame runs).
 *   real time (RTA)  wall clock from the start.
 * Start: "New game" (the first frame of the prologue after a name was entered on the title) or "Load a save"
 * (the first frame of play after a save was loaded from the title); see src/bof_stats.c.
 * Splits come from the observer in src/bof_stats.c:
 *   boss:XX          a battle started with script XX ($94:EC40) was won. Boss scripts from the battle design
 *                    (formation = $8B:B3FF + script).
 *   map:XXX          map XXX entered ($7E:0C8E changed).
 * The built-in list is every boss in any order, ending on the last Goddess phase (script 33). A runner's own
 * list goes in speedrun/splits.json: {"ordered": true, "splits": [{"name": "Frog", "event": "boss:01"}, ...]}.
 * In an ordered list the next split advances; an event that matches a later split is recorded as out of order
 * and does not move the pointer, so a route change never loses a split. The last split ends the run.
 *
 * A save state or rewind during a run marks it as practice (a console reset does not): it still times, but never sets a PB or
 * a gold. Files in the data folder: speedrun/current.json (written at each split), speedrun/pb.json (PB split
 * times and best segments, game time), speedrun/splits.example.json (the built-in list, to copy and edit).
 * LiveSplit Server output is planned, not built. */
#include "bof_timer.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <direct.h>
#else
#include <sys/stat.h>
#include <time.h>
#endif

#include "common_rtl.h"
#include "host_paths.h"
#include "snes_settings_menu.h"
#include "snes_overlay_draw.h"
#include "bof_stats.h"
#include "bof_hud.h"

enum { kMaxSplits = 96 };
static const double kFps = 60.0988;

typedef struct Split {
    char name[48];
    char event[16];
    uint32_t frames;      /* IGT when reached, 0 = not yet */
    double rta;
    int out_of_order;
    uint32_t pb;          /* PB cumulative IGT frames (0 = none) */
    uint32_t gold;        /* best segment, frames (0 = none) */
} Split;

/* Boss battle scripts (docs/research/design-battle.md ง3.5), in the order the built-in list shows them. Their
 * names are read from the player's ROM at start-up (formation $8B:B3FF + script, then the formation's first
 * enemy record at $8B:A000 + id * 31), so a translation shows its own names and nothing from the ROM is in
 * this file. The last entry ends the run: the final Goddess phase. */
static const uint8_t kBossScripts[] = {
    0x01, 0x02, 0x09, 0x0A, 0x08, 0x07, 0x04, 0x05, 0x06, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1A,
    0x1B, 0x1C, 0x1D, 0x1E, 0x1F, 0x2C, 0x2D, 0x2E, 0x2F, 0x28, 0x30, 0x31, 0x3C, 0x3D, 0x3E, 0x41, 0x43, 0x44,
    0x45, 0x29, 0x32, 0x33,
};
enum { kBossCount = (int)(sizeof kBossScripts / sizeof kBossScripts[0]) };

static int map_name_char(unsigned c)
{
    if (c == 0x7F) return ' ';
    if (c >= 0x81 && c <= 0x9A) return 'a' + (int)(c - 0x81);
    if (c >= 0xC1 && c <= 0xDA) return 'A' + (int)(c - 0xC1);
    if (c == ')') return '\'';
    if (c >= 0x20 && c < 0x7F && c != '"' && c != '\\') return (int)c;
    return -1;
}

static void boss_name(int script, char *out, size_t cap)
{
    const uint8_t form = *RomPtr(0x8BB3FFu + (uint32_t)script);
    const uint8_t *t = RomPtr(0x8BB900u + form * 2u);
    const uint8_t enemy = *RomPtr(0x8BB900u + (uint32_t)(t[0] | t[1] << 8));
    const uint8_t *n = RomPtr(0x8BA000u + enemy * 31u);
    size_t k = 0;
    for (int i = 0; i < 8 && n[i] && k + 1 < cap; i++) { const int c = map_name_char(n[i]); if (c >= 0) out[k++] = (char)c; }
    while (k && out[k - 1] == ' ') k--;
    out[k] = 0;
    if (!k) snprintf(out, cap, "Boss %02X", script);
}

enum { kModeOff, kModeRta, kModeIgt, kModeBoth, kModes };
enum { kStartNewGame, kStartLoad, kStarts };
enum { kListBosses, kListFile, kLists };
static const char *const kModeNames[kModes] = { "off", "rta", "igt", "both" };
static const char *const kModeText[kModes] = { "OFF", "REAL TIME", "GAME TIME", "BOTH" };
static const char *const kStartNames[kStarts] = { "newgame", "load" };
static const char *const kStartText[kStarts] = { "NEW GAME", "LOAD A SAVE" };
static const char *const kListNames[kLists] = { "bosses", "file" };
static const char *const kListText[kLists] = { "ALL BOSSES", "SPLITS.JSON" };

enum { kCornerTopRight, kCornerTopLeft, kCornerBottomRight, kCornerBottomLeft, kCornerOff, kCorners };
static const char *const kCornerNames[kCorners] = { "top-right", "top-left", "bottom-right", "bottom-left", "off" };
static const char *const kCornerText[kCorners] = { "TOP RIGHT", "TOP LEFT", "BOTTOM RIGHT", "BOTTOM LEFT", "OFF" };
static int s_corner;
static int s_mode, s_start, s_list;
static int s_start_now;                  /* BOF_TIMER_START=now (tests): start on the first in-game frame */
static int s_log;
static BofTimerState s_state = kBofTimer_Off;
static Split s_splits[kMaxSplits];
static int s_count, s_ordered, s_next, s_practice;
static uint32_t s_frames, s_pb_total;
static double s_rta_start, s_rta_end;

/* ---------------------------------------------------------------- small helpers */

static double now_seconds(void)
{
#ifdef _WIN32
    static LARGE_INTEGER f;
    LARGE_INTEGER c;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart / (double)f.QuadPart;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
#endif
}

void BofTimerFormat(double seconds, char *out, size_t cap)
{
    if (seconds < 0) seconds = 0;
    const unsigned long cs = (unsigned long)(seconds * 100.0 + 0.5);
    const unsigned long s = cs / 100;
    if (s >= 3600) snprintf(out, cap, "%lu:%02lu:%02lu.%02lu", s / 3600, s / 60 % 60, s % 60, cs % 100);
    else snprintf(out, cap, "%lu:%02lu.%02lu", s / 60, s % 60, cs % 100);
}

static int data_path(const char *leaf, char *out, size_t cap)
{
    char d[1024];
    if (!snesrecomp_exe_dir_path("speedrun", d, sizeof d)) return 0;
#ifdef _WIN32
    _mkdir(d);
#else
    mkdir(d, 0755);
#endif
    char l[256];
    snprintf(l, sizeof l, "speedrun/%s", leaf);
    return snesrecomp_exe_dir_path(l, out, cap);
}

static void write_atomic(const char *leaf, const char *text)
{
    char path[1024], tmp[1100];
    if (!data_path(leaf, path, sizeof path)) return;
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) { fprintf(stderr, "[timer] cannot write %s\n", tmp); return; }
    fputs(text, f);
    const int ok = fflush(f) == 0 && !ferror(f);
    fclose(f);
#ifdef _WIN32
    if (!ok || !MoveFileExA(tmp, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) remove(tmp);
#else
    if (!ok || rename(tmp, path)) remove(tmp);
#endif
}

static char *read_all(const char *leaf)
{
    char path[1024];
    if (!data_path(leaf, path, sizeof path)) return NULL;
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n < 0 || n > (1 << 20)) { fclose(f); return NULL; }
    char *buf = (char *)malloc((size_t)n + 1);
    if (!buf) { fclose(f); return NULL; }
    n = (long)fread(buf, 1, (size_t)n, f);
    buf[n] = 0;
    fclose(f);
    return buf;
}

/* The string value of "key" at or after p, inside the current object (before the next '}'). */
static const char *json_str(const char *p, const char *key, char *out, size_t cap)
{
    char pat[40];
    snprintf(pat, sizeof pat, "\"%s\"", key);
    const char *end = strchr(p, '}');
    const char *k = strstr(p, pat);
    if (!k || (end && k > end)) return NULL;
    const char *q = strchr(k + strlen(pat), '"');
    if (!q) return NULL;
    size_t n = 0;
    for (q++; *q && *q != '"' && n + 1 < cap; q++) out[n++] = *q;
    out[n] = 0;
    return q;
}
static int json_num(const char *p, const char *key, unsigned long *out)
{
    char pat[40];
    snprintf(pat, sizeof pat, "\"%s\"", key);
    const char *end = strchr(p, '}');
    const char *k = strstr(p, pat);
    if (!k || (end && k > end)) return 0;
    k = strchr(k + strlen(pat), ':');
    if (!k) return 0;
    *out = strtoul(k + 1, NULL, 10);
    return 1;
}

/* ---------------------------------------------------------------- lists and PB */

static void builtin_list(void)
{
    s_count = 0;
    s_ordered = 0;
    for (int i = 0; i < kBossCount && s_count < kMaxSplits; i++) {
        Split *sp = &s_splits[s_count++];
        memset(sp, 0, sizeof *sp);
        boss_name(kBossScripts[i], sp->name, sizeof sp->name);
        /* Several phases share a name: number the repeats. */
        int same = 0;
        for (int j = 0; j < s_count - 1; j++) if (!strncmp(s_splits[j].name, sp->name, strlen(sp->name)) && (s_splits[j].name[strlen(sp->name)] == 0 || s_splits[j].name[strlen(sp->name)] == ' ')) same++;
        if (same) { char n[48]; snprintf(n, sizeof n, "%s (%d)", sp->name, same + 1); snprintf(sp->name, sizeof sp->name, "%s", n); }
        snprintf(sp->event, sizeof sp->event, "boss:%02X", kBossScripts[i]);
    }
}

static int file_list(void)
{
    char *text = read_all("splits.json");
    if (!text) return 0;
    s_count = 0;
    const char *o = strstr(text, "\"ordered\"");
    s_ordered = !(o && strstr(o, "false") && strstr(o, "false") < strchr(o, ','));
    for (const char *p = strchr(text, '['); p && (p = strchr(p, '{')) && s_count < kMaxSplits; p++) {
        Split sp;
        memset(&sp, 0, sizeof sp);
        if (!json_str(p, "name", sp.name, sizeof sp.name) || !json_str(p, "event", sp.event, sizeof sp.event)) continue;
        s_splits[s_count++] = sp;
    }
    free(text);
    return s_count > 0;
}

static void write_example(void)
{
    static char buf[16384];
    size_t n = (size_t)snprintf(buf, sizeof buf, "{\n  \"ordered\": false,\n  \"splits\": [\n");
    for (int i = 0; i < kBossCount && n < sizeof buf - 128; i++) {
        char name[48];
        boss_name(kBossScripts[i], name, sizeof name);
        n += (size_t)snprintf(buf + n, sizeof buf - n, "    {\"name\": \"%s\", \"event\": \"boss:%02X\"}%s\n", name,
                              kBossScripts[i], i + 1 < kBossCount ? "," : "");
    }
    snprintf(buf + n, sizeof buf - n, "  ]\n}\n");
    write_atomic("splits.example.json", buf);
}

static void read_pb(void)
{
    s_pb_total = 0;
    char *text = read_all("pb.json");
    if (!text) return;
    unsigned long v;
    if (json_num(text, "pb_total", &v)) s_pb_total = (uint32_t)v;
    const char *arr = strstr(text, "\"splits\"");
    for (const char *p = arr; p && (p = strchr(p, '{')); p++) {
        char ev[16];
        if (!json_str(p, "event", ev, sizeof ev)) continue;
        for (int i = 0; i < s_count; i++) {
            if (strcmp(s_splits[i].event, ev)) continue;
            if (json_num(p, "pb", &v)) s_splits[i].pb = (uint32_t)v;
            if (json_num(p, "gold", &v)) s_splits[i].gold = (uint32_t)v;
        }
    }
    free(text);
}

static void write_pb(void)
{
    static char buf[16384];
    size_t n = (size_t)snprintf(buf, sizeof buf, "{\n  \"timing\": \"game time, frames at 60.0988\",\n  \"pb_total\": %u,\n  \"splits\": [\n", s_pb_total);
    for (int i = 0; i < s_count && n < sizeof buf - 160; i++)
        n += (size_t)snprintf(buf + n, sizeof buf - n, "    {\"name\": \"%s\", \"event\": \"%s\", \"pb\": %u, \"gold\": %u}%s\n",
                              s_splits[i].name, s_splits[i].event, s_splits[i].pb, s_splits[i].gold, i + 1 < s_count ? "," : "");
    snprintf(buf + n, sizeof buf - n, "  ]\n}\n");
    write_atomic("pb.json", buf);
}

static void write_current(void)
{
    static char buf[24576];
    const char *state = s_state == kBofTimer_Running ? "running" : s_state == kBofTimer_Finished ? "finished" : "waiting";
    size_t n = (size_t)snprintf(buf, sizeof buf,
        "{\n  \"state\": \"%s\",\n  \"practice\": %s,\n  \"game_frames\": %u,\n  \"game_seconds\": %.3f,\n  \"real_seconds\": %.3f,\n  \"ordered\": %s,\n  \"splits\": [\n",
        state, s_practice ? "true" : "false", s_frames, s_frames / kFps, BofTimerRealSeconds(), s_ordered ? "true" : "false");
    for (int i = 0; i < s_count && n < sizeof buf - 200; i++) {
        const Split *sp = &s_splits[i];
        n += (size_t)snprintf(buf + n, sizeof buf - n,
            "    {\"name\": \"%s\", \"event\": \"%s\", \"game_frames\": %u, \"real_seconds\": %.3f, \"out_of_order\": %s}%s\n",
            sp->name, sp->event, sp->frames, sp->rta, sp->out_of_order ? "true" : "false", i + 1 < s_count ? "," : "");
    }
    snprintf(buf + n, sizeof buf - n, "  ]\n}\n");
    write_atomic("current.json", buf);
}

/* ---------------------------------------------------------------- the run */

static void load_list(void)
{
    if (s_list != kListFile || !file_list()) builtin_list();
    read_pb();
}

static void reset_run(void)
{
    for (int i = 0; i < s_count; i++) { s_splits[i].frames = 0; s_splits[i].rta = 0; s_splits[i].out_of_order = 0; }
    s_next = 0; s_frames = 0; s_practice = 0; s_rta_end = 0;
    s_state = s_mode == kModeOff ? kBofTimer_Off : kBofTimer_Waiting;
}

static void start_run(void)
{
    reset_run();
    if (s_state == kBofTimer_Off) return;
    s_state = kBofTimer_Running;
    s_rta_start = now_seconds();
    if (s_log) fprintf(stderr, "[timer] start at frame %d\n", snes_frame_counter);
    write_current();
}

static void finish_run(void)
{
    s_state = kBofTimer_Finished;
    s_rta_end = now_seconds();
    if (!s_practice) {
        /* Golds: each split's segment is the time since the split reached just before it in this run. */
        for (int i = 0; i < s_count; i++) {
            if (!s_splits[i].frames) continue;
            uint32_t prev = 0;
            for (int j = 0; j < s_count; j++)
                if (s_splits[j].frames && s_splits[j].frames < s_splits[i].frames && s_splits[j].frames > prev) prev = s_splits[j].frames;
            const uint32_t seg = s_splits[i].frames - prev;
            if (!s_splits[i].gold || seg < s_splits[i].gold) s_splits[i].gold = seg;
        }
        if (!s_pb_total || s_frames < s_pb_total) {
            s_pb_total = s_frames;
            for (int i = 0; i < s_count; i++) s_splits[i].pb = s_splits[i].frames;
        }
        write_pb();
    }
    char t[32];
    BofTimerFormat(s_frames / kFps, t, sizeof t);
    if (s_log) fprintf(stderr, "[timer] finished at frame %d: game time %s (%u frames)%s\n", snes_frame_counter, t, s_frames, s_practice ? " practice" : "");
    write_current();
}

static void on_split_event(const char *event)
{
    if (s_state != kBofTimer_Running) return;
    for (int i = 0; i < s_count; i++) {
        Split *sp = &s_splits[i];
        if (sp->frames || strcmp(sp->event, event)) continue;
        sp->frames = s_frames ? s_frames : 1;
        sp->rta = now_seconds() - s_rta_start;
        if (s_ordered) {
            if (i == s_next) { while (s_next < s_count && s_splits[s_next].frames) s_next++; }
            else sp->out_of_order = 1;
        }
        char t[32];
        BofTimerFormat(sp->frames / kFps, t, sizeof t);
        if (s_log) fprintf(stderr, "[timer] split %d %s (%s) at game time %s, %u frames%s\n", i + 1, sp->name, event, t, sp->frames,
                           sp->out_of_order ? " out of order" : "");
        if (i == s_count - 1) finish_run();
        else write_current();
        return;
    }
}

static void on_event(const BofEvent *ev)
{
    if (s_mode == kModeOff) return;
    char e[16];
    switch (ev->kind) {
    case kBofEv_GameStarted:
        /* New game: the first frame of the prologue after a name was entered (a new run every time).
         * Load a save: the first frame of play after a save is loaded from the title, unless a run is going. */
        if (ev->a && s_start == kStartNewGame) start_run();
        else if (!ev->a && s_start == kStartLoad && s_state != kBofTimer_Running) start_run();
        break;
    case kBofEv_BattleEnd:
        if (ev->a > 0 && ev->b == kBofOutcome_Won) { snprintf(e, sizeof e, "boss:%02X", ev->a); on_split_event(e); }
        break;
    case kBofEv_MapChanged:
        snprintf(e, sizeof e, "map:%03X", ev->a);
        on_split_event(e);
        break;
    case kBofEv_TimelineJump:
        /* A console reset is part of a run (IGT goes on counting the frames after it); a save state or rewind
         * is not. */
        if (s_state == kBofTimer_Running && !s_practice && !ev->a) {
            s_practice = 1;
            if (s_log) fprintf(stderr, "[timer] timeline jump: this run is practice now\n");
            write_current();
        }
        break;
    default:
        break;
    }
}

BofTimerState BofTimerGetState(void) { return s_state; }
uint32_t BofTimerGameFrames(void) { return s_frames; }
double BofTimerRealSeconds(void)
{
    if (s_state == kBofTimer_Running) return now_seconds() - s_rta_start;
    if (s_state == kBofTimer_Finished) return s_rta_end - s_rta_start;
    return 0;
}
int BofTimerPractice(void) { return s_practice; }
int BofTimerSplitCount(void) { return s_count; }
const char *BofTimerSplitName(int i) { return i >= 0 && i < s_count ? s_splits[i].name : ""; }
uint32_t BofTimerSplitFrames(int i) { return i >= 0 && i < s_count ? s_splits[i].frames : 0; }

void BofTimerAfterFrame(void)
{
    if (s_state == kBofTimer_Waiting && s_start_now && BofStatsInGame()) start_run();
    if (s_state == kBofTimer_Running) s_frames++;
}

void BofTimerOnShutdown(void)
{
    if (s_state == kBofTimer_Running) write_current();
}

/* ---------------------------------------------------------------- on-screen timer (HUD, src/bof_hud.c) */

/* The timer box in its corner of the HUD canvas (twice the field): real and/or game time as the mode says, the last
 * split reached, PRACTICE for a practice run; gold once finished. Shown while a run is going or finished. */
int BofTimerHudDraw(uint32_t *px, int stride, int w, int h)
{
    if (s_corner == kCornerOff || s_mode == kModeOff) return 0;
    if (s_state != kBofTimer_Running && s_state != kBofTimer_Finished) return 0;
    char line[3][48];
    int n = 0;
    char r[32], g[32];
    BofTimerFormat(BofTimerRealSeconds(), r, sizeof r);
    BofTimerFormat(s_frames / kFps, g, sizeof g);
    if (s_mode == kModeRta || s_mode == kModeBoth) snprintf(line[n++], sizeof line[0], "%s", r);
    if (s_mode == kModeIgt) snprintf(line[n++], sizeof line[0], "%s", g);
    if (s_mode == kModeBoth) snprintf(line[n++], sizeof line[0], "IGT %s", g);
    int last = -1;
    uint32_t best = 0;
    for (int i = 0; i < s_count; i++) if (s_splits[i].frames && s_splits[i].frames >= best) { best = s_splits[i].frames; last = i; }
    if (s_practice) snprintf(line[n++], sizeof line[0], "PRACTICE");
    else if (last >= 0) snprintf(line[n++], sizeof line[0], "%.14s", s_splits[last].name);
    int tw = 0;
    for (int i = 0; i < n; i++) { const int lw = 16 * (int)strlen(line[i]); if (lw > tw) tw = lw; }
    const int bw = tw + 12, bh = n * 20 + 8, m = 8;
    const int right = s_corner == kCornerTopRight || s_corner == kCornerBottomRight;
    const int bottom = s_corner == kCornerBottomRight || s_corner == kCornerBottomLeft;
    const int x = right ? w - bw - m : m, y = bottom ? h - bh - m : m;
    snes_ovl_fill_rect(px, stride, h, x, y, bw, bh, 0xC0000000u);
    const uint32_t main_col = s_state == kBofTimer_Finished ? 0xFFFFD24Du : 0xFFFFFFFFu;
    for (int i = 0; i < n; i++) {
        const uint32_t col = i == 0 ? main_col : (s_practice && i == n - 1) ? 0xFFFF8060u : 0xFFB0B8C8u;
        snes_ovl_draw_text(px, stride, h, x + 6, y + 6 + 20 * i, line[i], col, 2);
    }
    return 1;
}

/* ---------------------------------------------------------------- options */

typedef struct Opt { const char *file, *env; const char *const *names; int count; int *value; } Opt;
static Opt s_opts[] = {
    { "timer.txt", "BOF_TIMER", kModeNames, kModes, &s_mode },
    { "timer_start.txt", "BOF_TIMER_START", kStartNames, kStarts, &s_start },
    { "splits.txt", "BOF_SPLITS", kListNames, kLists, &s_list },
    { "timer_corner.txt", "BOF_TIMER_CORNER", kCornerNames, kCorners, &s_corner },
};

static void opt_load(Opt *o)
{
    char path[1024], word[32] = "";
    if (snesrecomp_exe_dir_path(o->file, path, sizeof path)) {
        FILE *f = fopen(path, "rb");
        if (f) { if (fscanf(f, "%31s", word) == 1) for (int i = 0; i < o->count; i++) if (!strcmp(word, o->names[i])) *o->value = i; fclose(f); }
    }
    const char *e = getenv(o->env);
    if (e) for (int i = 0; i < o->count; i++) if (!strcmp(e, o->names[i])) *o->value = i;
}
static int opt_get(void *ud) { return *((Opt *)ud)->value; }
static void opt_set(void *ud, int value)
{
    Opt *o = (Opt *)ud;
    if (value < 0 || value >= o->count) return;
    const int was_off = s_mode == kModeOff;
    *o->value = value;
    char path[1024];
    if (snesrecomp_exe_dir_path(o->file, path, sizeof path)) {
        FILE *f = fopen(path, "wb");
        if (f) { fprintf(f, "%s\n", o->names[value]); fclose(f); }
    }
    if (o->value == &s_list) load_list();
    if (o->value == &s_mode) {
        if (s_mode == kModeOff) s_state = kBofTimer_Off;
        else if (was_off) reset_run();
    }
}
static int timer_dimmed(void *ud) { (void)ud; return s_mode == kModeOff; }

static int info_get(void *ud) { (void)ud; return 0; }
static void info_text(void *ud, int value, char *out, size_t cap)
{
    (void)ud; (void)value;
    if (s_state == kBofTimer_Off) { snprintf(out, cap, "OFF"); return; }
    if (s_state == kBofTimer_Waiting) { snprintf(out, cap, "WAITING FOR %s", s_start == kStartNewGame ? "NEW GAME" : "A LOAD"); return; }
    char r[32], g[32];
    BofTimerFormat(BofTimerRealSeconds(), r, sizeof r);
    BofTimerFormat(s_frames / kFps, g, sizeof g);
    int done = 0;
    for (int i = 0; i < s_count; i++) done += s_splits[i].frames != 0;
    if (s_mode == kModeRta) snprintf(out, cap, "%s  %d/%d%s", r, done, s_count, s_practice ? " PRACTICE" : "");
    else if (s_mode == kModeIgt) snprintf(out, cap, "%s  %d/%d%s", g, done, s_count, s_practice ? " PRACTICE" : "");
    else snprintf(out, cap, "%s IGT %s %d/%d%s", r, g, done, s_count, s_practice ? " P" : "");
}

void BofTimerOnMachineReady(void)
{
    for (size_t i = 0; i < sizeof s_opts / sizeof s_opts[0]; i++) opt_load(&s_opts[i]);
    const char *e = getenv("BOF_TIMER_START");
    s_start_now = e && !strcmp(e, "now");
    s_log = getenv("BOF_TIMER_LOG") != NULL;
    load_list();
    reset_run();
    if (s_mode != kModeOff) write_example();
    BofStatsListen(on_event);

    static const char *const help[] = {
        "Speedrun timer. Real time is the wall clock; game time counts the game's frames (60.0988 a second, lag included, this menu excluded). Times and splits are kept in the speedrun folder. It shows on screen in the corner chosen below, and here.",
        "When the timer starts: on New Game, or when a save is loaded.",
        "All bosses: a split for each boss, in any order, ending on the last Goddess phase. splits.json: your own list in the speedrun folder (see splits.example.json).",
        "Where the timer shows over the game: a corner, or off (it still times, and shows here).",
    };
    static const char *const labels[] = { "SPEEDRUN TIMER", "TIMER START", "SPLITS", "TIMER ON SCREEN" };
    static const char *const *choices[] = { kModeText, kStartText, kListText, kCornerText };
    for (int i = 0; i < 4; i++) {
        SnesSettingItem it;
        memset(&it, 0, sizeof it);
        it.kind = kSnesSetting_Choice;
        it.label = labels[i];
        it.choices = choices[i];
        it.count = s_opts[i].count;
        it.get = opt_get;
        it.set = opt_set;
        it.ud = &s_opts[i];
        it.help = help[i];
        it.indent = i > 0;
        if (i > 0) it.dimmed = timer_dimmed;
        snes_settings_menu_add(&it);
    }
    SnesSettingItem it;
    memset(&it, 0, sizeof it);
    it.kind = kSnesSetting_Info;
    it.label = "TIME";
    it.get = info_get;
    it.value_text = info_text;
    it.indent = 1;
    snes_settings_menu_add(&it);
}
