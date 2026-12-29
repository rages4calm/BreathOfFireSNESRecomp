/*
 * The slow-game log. Players' logs showed the game at 50 frames a second on fast PCs without saying why, so the
 * session log now holds:
 *
 *   [speed] settings: ...   the options that can matter for speed, at the start and whenever one of them changed
 *   [speed] slow: ...       the speed over the last 300 frames and where the time of a frame went, when it was under 95 %
 *   [speed] normal again    after a slow stretch
 *
 * Read-only: it listens to the host's own stage timings (host_observation) on the simulation thread and changes
 * nothing. Speed is guest time over real time, so a frame that the game itself lets last two periods is not slow.
 * Fast-forward and gaps over 250 ms (a menu, a pause, a dragged window) start the count over.
 *
 * Test aid: BOF_SLOWLOG_WAIT=<ms> makes every frame that much longer.
 */
#include "bof_slowlog.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common_rtl.h"
#include "config.h"
#include "host_main.h"
#include "host_report.h"
#include "host_paths.h"
#include "desktop/sdl_compat.h"
#ifndef __ANDROID__
#include "opengl.h"
#endif

enum { kFrames = 300, kMaxReports = 24, kPhases = SNES_HOST_PHASE_COUNT };
static const double kPeriod = 1.0 / 60.0988, kSlow = 0.95, kGap = 0.25;

static struct {
    double start, last, periods;               /* the window: its first frame's end, the latest one's, guest time in it */
    int frames, over20, over30;
    double sum[kPhases], max[kPhases], cpu[kPhases];
    unsigned count[kPhases];
    double asked, longest;                     /* what the timer was asked to wait; the longest frame */
    unsigned pictures;
} s_w;
static int s_reports, s_was_slow, s_fast;   /* s_fast: fast-forward or a faster battle speed */
static double s_last_report;

void BofSlowLogTurboChanged(int on) { s_fast = on; s_w.last = 0; }   /* the count starts over */

static double ms(double seconds) { return seconds * 1000; }

/* Options kept in their own files that change how much is drawn or done. */
static void title_options(char *out, size_t cap)
{
    static const char *const names[] = { "smooth_motion", "battle_ui", "portraits", "icons", "battle_speed", "de_art", "de_names",
        "language", "widescreen", "stretch", "timer", "stats", "fieldguide_window", "palette_pack", "tts", "ff_music" };
    size_t at = 0;
    out[0] = 0;
    for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
        char leaf[40], path[1024], word[40] = "";
        snprintf(leaf, sizeof leaf, "%s.txt", names[i]);
        if (!snesrecomp_exe_dir_path(leaf, path, sizeof path)) continue;
        FILE *f = fopen(path, "rb");
        if (!f) continue;
        const int got = fscanf(f, "%39s", word);
        fclose(f);
        if (got != 1) continue;
        const int n = snprintf(out + at, cap - at, " %s=%s", names[i], word);
        if (n < 0 || at + (size_t)n >= cap) { out[at] = 0; break; }
        at += (size_t)n;
    }
}

/* A shader's file name only: its folder can hold the player's name. */
static const char *leaf_of(const char *path)
{
    const char *leaf = path && *path ? path : "none";
    for (const char *p = leaf; *p; p++) if ((*p == '/' || *p == '\\') && p[1]) leaf = p + 1;
    return leaf;
}

static void log_settings(void)
{
    static char last[1024];
    char now[1024], own[600];
    title_options(own, sizeof own);
    snprintf(now, sizeof now,
             "renderer=%s shader=%s fullscreen=%d scale=%d vsync=%d pacing=%d run_ahead=%d rewind=%d widescreen=%d "
             "integer=%d smoothing=%d blend=%d color=%s mode7=%d reports=%d turbo=%d%s",
             g_config.renderer[0] ? g_config.renderer : "default", leaf_of(g_config.shader), g_config.fullscreen,
             g_config.window_scale, g_config.vsync, g_config.frame_pacing, g_config.run_ahead, g_config.rewind_enabled,
             g_config.widescreen, g_config.integer_scaling, g_config.linear_filtering, g_config.frame_blend,
             g_config.color_filter[0] ? g_config.color_filter : "none", g_config.mode7.enabled, g_config.problem_reports,
             g_config.turbo_speed, own);
    if (!strcmp(now, last)) return;
    memcpy(last, now, sizeof last);
    host_report_breadcrumb("[speed] settings: %s", now);
}

static void restart(double at)
{
    memset(&s_w, 0, sizeof s_w);
    s_w.start = s_w.last = at;
}

static void report(const SnesHostObservation *o, double speed)
{
    static const char *const names[kPhases] = { "game", "raster", "acquire", "compose", "present", "trace", "hooks",
                                                "events", "wait" };
    const double seconds = s_w.last - s_w.start, n = s_w.frames;
    char parts[700], audio[700] = "";
    size_t at = 0;
    double known = 0;
    for (int i = 0; i < kPhases; i++) {
        if (!s_w.count[i]) continue;
        known += s_w.sum[i];
        const int k = snprintf(parts + at, sizeof parts - at, " %s=%.2f/%.1f/%.2f", names[i], ms(s_w.sum[i] / n),
                               ms(s_w.max[i]), ms(s_w.cpu[i] / n));
        if (k < 0 || at + (size_t)k >= sizeof parts) break;
        at += (size_t)k;
    }
    parts[at] = 0;
    int interval = -2;
    unsigned flags = 0;
#ifndef __ANDROID__
    interval = snesrecomp_opengl_swap_interval();
#endif
    if (o->window) flags = (unsigned)SDL_GetWindowFlags(o->window);
    host_report_breadcrumb("[speed] slow: %.1f%% (%.2f fps), %.0f frames in %.2f s, %u pictures, frames over 20 ms: %d, "
                           "over 30 ms: %d, longest %.1f ms", speed * 100, n / seconds, n, seconds, s_w.pictures,
                           s_w.over20, s_w.over30, ms(s_w.longest));
    host_report_breadcrumb("[speed] ms per frame (mean/longest/processor):%s; timer asked for %.2f; not in any part %.2f",
                           parts, ms(s_w.asked / n), ms((seconds - known) / n));
    host_report_breadcrumb("[speed] screen: %s %dx%d at %.2f Hz, swap interval %d, window flags 0x%x, shader %d",
                           o->backend ? o->backend : "?", o->width, o->height, o->refresh_hz, interval, flags,
                           o->shader_loaded);
    RtlAudioDeliveryStatsJson(audio, sizeof audio);
    host_report_breadcrumb("[speed] sound: %s", audio);
}

static void end_window(const SnesHostObservation *o)
{
    const double speed = s_w.periods * kPeriod / (s_w.last - s_w.start);
    if (speed < kSlow) {
        /* The first slow stretch, then one a minute; a run of them says no more than the first. */
        if (s_reports < kMaxReports && (!s_was_slow || o->at - s_last_report > 60)) {
            report(o, speed);
            s_reports++;
            s_last_report = o->at;
        }
        s_was_slow = 1;
    } else if (s_was_slow) {
        s_was_slow = 0;
        host_report_breadcrumb("[speed] normal again: %.1f%%", speed * 100);
    }
}

static void frame_done(const SnesHostObservation *o)
{
    static double wait = -1;
    if (wait < 0) { const char *e = getenv("BOF_SLOWLOG_WAIT"); wait = e ? atof(e) : 0; }
    if (wait > 0) SDL_Delay((Uint32)wait);

    const double took = o->at - s_w.last;
    if (!s_w.last || took > kGap || took < 0 || s_fast) {
        if (!s_fast) log_settings();
        restart(o->at);
        return;
    }
    s_w.last = o->at;
    s_w.frames++;
    s_w.periods += RtlLastFramePeriods();
    s_w.over20 += took > 0.020;
    s_w.over30 += took > 0.030;
    if (took > s_w.longest) s_w.longest = took;
    if (s_w.frames < kFrames) return;
    end_window(o);
    restart(o->at);
}

void BofSlowLogObserve(const SnesHostObservation *o)
{
    if (o->kind == SNES_HOST_EVENT) {
        if (o->phase == SNES_HOST_WAIT && o->wanted_seconds > 0) s_w.asked += o->wanted_seconds;
        return;
    }
    if (o->kind != SNES_HOST_PHASE || (int)o->phase < 0 || (int)o->phase >= kPhases) return;
    s_w.sum[o->phase] += o->seconds;
    s_w.count[o->phase]++;
    if (o->seconds > s_w.max[o->phase]) s_w.max[o->phase] = o->seconds;
    if (o->thread_cpu_seconds > 0) s_w.cpu[o->phase] += o->thread_cpu_seconds;
    if (o->phase == SNES_HOST_PRESENT) s_w.pictures++;
    if (o->phase == SNES_HOST_GUEST) frame_done(o);
}
