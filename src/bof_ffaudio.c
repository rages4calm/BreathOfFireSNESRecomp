/*
 * Breath of Fire: what fast-forward sounds like, and how fast it runs.
 *
 * Holding Turbo runs the game several times faster. Its sound chip (the SPC700 and S-DSP) runs just as fast, so
 * the host hears a fresh splinter of later music every audio callback: the right pitch, but chopped into 16-80 ms
 * pieces with about 12 clicks a second. FAST-FORWARD MUSIC chooses what to hear instead:
 *
 *   NORMAL TEMPO  a shadow sound chip plays at 1x on the audio device while the game's own chip runs fast,
 *                 unheard. The shadow is a private Apu that is never g_snes->apu:
 *                 - when Turbo goes on it is a copy of the game's chip (apu_saveload, plus the queued port
 *                   writes), and it first plays what was still in the host's cushion, so the music carries on
 *                   without a skip. The cushion itself is emptied at that moment: left alone it plays over the
 *                   shadow and then, run dry, loops its last few milliseconds (issue #45). Measured: with nothing sent, its output is the game's own 1x output sample
 *                   for sample (42 s compared), so its tempo and pitch are the game's;
 *                 - BoF's own commands are forwarded to it as the game sends them ($00:8494, the NMI's sender:
 *                   sound effects, stop, pause, fades), using the game's own port protocol and its own ack
 *                   counter, at most one per 1x frame. Music commands all go, in order. Sound effects are the
 *                   game's events at Turbo speed, many per real frame: the newest waiting one plays, at most
 *                   every 4 frames, and the rest (and any older than 250 ms) are dropped, so a burst of fast
 *                   frames never plays as a burst of effects cutting each other off;
 *                 - after any upload to the chip ($0A:DCFC finished, hook at $0A:DDC6: a new song, sound-effect
 *                   set or driver) the shadow is copied again from the game's chip at the end of that frame,
 *                   so a song change catches up to the song the game really plays, from its start (blended
 *                   over 5 ms from the last sample heard);
 *                 - a state load or rewind also re-copies it (snes_mod_audio_reset_generation).
 *                 The game's chip keeps running and answers every handshake as before: only its samples are
 *                 not published (dsp_set_output_suppressed). Nothing the game sees changes.
 *                 When Turbo is released the game's chip is heard again from where the game really is; the
 *                 shadow plays on for the few frames the host needs to refill its cushion, then fades out over
 *                 one mix block, so there is no gap.
 *                 With BATTLE SPEED on (src/bof_battlespeed.c) fast-forward goes on and off several times in one
 *                 battle, and each release would skip the song ahead by what was never heard. So in such a battle
 *                 the shadow is held: it stays the one heard at 1x too, and the game's chip comes back when the
 *                 game changes the song or the battle ends, where there is no tune left to skip.
 *   SPED UP       the original behaviour: the game's own chip, fast.
 *   MUTE          the game's chip is silent while Turbo is held (a music pack's track still plays). The cushion
 *                 goes the same way: the shadow starts on it and fades out at once.
 *
 * A music pack's MSU-1 track already plays at 1x; with NORMAL TEMPO the shadow then carries the sound effects.
 *
 * FAST-FORWARD SPEED: as fast as possible (the default) or 2x..16x, through the host's capped Turbo
 * (snesrecomp_desktop_config_set: config.ini [General] TurboSpeed, applied at once and saved).
 *
 * The music choice is kept in ff_music.txt beside the executable (normal, original or mute); the speed in
 * config.ini. Both are launcher rows (launcher/NativeConfig.cs) and in-game settings rows, and apply at once.
 */
#include "bof_ffaudio.h"

#include "bof_battlespeed.h"
#include "bof_music.h"
#include "common_cpu_infra.h"
#include "common_rtl.h"
#include "host_main.h"
#include "host_paths.h"
#include "mod_audio.h"
#include "snes/apu.h"
#include "snes/dsp.h"
#include "snes/saveload.h"
#include "snes/snes.h"
#include "snes_settings_menu.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { kNormal, kOriginal, kMute, kModes };
enum {
    kCommandHook = 0x008494, kUploadHook = 0x0ADDC6,
    kAck = 0xFFFB,                       /* $7E:FFFB: the sender's copy of the chip's port-2 count */
    kRate = 32040,                       /* S-DSP output rate */
    kFrameNatives = 534,                 /* one 1x frame of output: the game sends at most one command a frame */
    kStaleNatives = kRate / 4,           /* sound effects older than 250 ms of shadow time are dropped */
    kSfxNatives = kFrameNatives * 4,     /* sound effects at most every 4 frames (67 ms) */
    kDeclickNatives = 160,               /* 5 ms blend from the last sample heard into a fresh copy */
    kStallNatives = kRate,               /* no ack for 1 s: copy the game's chip again */
    kQueueLen = 64,
    kFadeFrames = 8,                     /* game frames from Turbo-off to stopping the stream */
    kFadeOutAt = 3,                      /* ... and the frame (counting down) the shadow fades out on */
};

static const char *const kNames[kModes] = { "normal", "original", "mute" };
static const char *const kChoices[kModes] = { "NORMAL TEMPO", "SPED UP", "MUTE" };
static const int kSpeeds[] = { 0, 2, 3, 4, 6, 8, 16 };
static const char *const kSpeedChoices[] = { "MAX", "2X", "3X", "4X", "6X", "8X", "16X" };
enum { kSpeedCount = (int)(sizeof kSpeeds / sizeof *kSpeeds) };

typedef struct { uint8_t cmd; uint16_t rate; uint64_t stamp; } Command;

/* Main thread only. */
static int s_mode, s_turbo, s_log, s_fade, s_hooks;
static int s_hold;                       /* fast-forward is over but the shadow is still the one heard (battle speed) */
static volatile int s_resync;            /* set by the upload hook or the audio thread's stall watchdog */
static uint32_t s_generation;
static SNESModAudioStream s_stream;

/* Under RtlApuLock (the stream's pull runs on the audio thread with it held). */
static Apu *s_shadow;                    /* NULL until the first copy; never g_snes->apu */
static int s_live;                       /* the shadow is a valid copy and may be run */
static uint8_t s_ack;
static uint64_t s_clock, s_last_send, s_wait_since, s_last_sfx;
static int16_t s_held[2];                /* the last sample handed out, for the blend after a copy */
static int s_declick;                    /* natives of the blend still to do */
static Command s_queue[kQueueLen];
static unsigned s_qhead, s_qtail;
static ApuPortSched s_sched;             /* big: static */
static uint32_t s_dropped, s_sent, s_copies;
static uint64_t s_clock0, s_cycles0;     /* diagnostics: natives out vs SPC cycles run since the last copy */
static FILE *s_dump_game, *s_dump_shadow;    /* test only: BOF_FF_DUMP_GAME / BOF_FF_DUMP_SHADOW */

#define FLOG(...) do { if (s_log) { fprintf(stderr, "[ffaudio] f=%d ", snes_frame_counter); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)

/* ---- copying the game's chip -------------------------------------------------------------------------- */

typedef struct { SaveLoadInfo base; uint8_t *data; size_t size, pos; int load, error; } MemSli;

static void mem_func(SaveLoadInfo *sli, void *data, size_t n)
{
    MemSli *m = (MemSli *)sli;
    if (m->error) return;
    if (m->load) {
        if (m->pos + n > m->size) { m->error = 1; return; }
        memcpy(data, m->data + m->pos, n);
    } else {
        if (m->pos + n > m->size) {
            size_t cap = m->size ? m->size : 1u << 17;
            while (cap < m->pos + n) cap *= 2;
            uint8_t *grown = realloc(m->data, cap);
            if (!grown) { m->error = 1; return; }
            m->data = grown; m->size = cap;
        }
        memcpy(m->data + m->pos, data, n);
    }
    m->pos += n;
}

/* Main thread, between frames. The shadow becomes the game's chip as it is now, with the port writes the game
 * has queued but the chip has not reached yet, and the sender's ack count from WRAM. */
static DspOutputRing s_ring;            /* big: static */

static void copy_game_chip(int keep_heard)
{
    static MemSli save;
    if (!g_snes || !g_snes->apu) return;
    if (!s_shadow) {
        s_shadow = apu_init();
        if (!s_shadow) return;
        apu_reset(s_shadow);
    }
    RtlApuLock();
    save.base.func = mem_func; save.base.peek = NULL;
    save.pos = 0; save.load = 0; save.error = 0;
    apu_saveload(g_snes->apu, &save.base);
    apu_port_sched_save(g_snes->apu, &s_sched);
    int ok = !save.error;
    if (ok) {
        MemSli load = { { mem_func, NULL }, save.data, save.pos, 0, 1, 0 };
        apu_saveload(s_shadow, &load.base);
        ok = !load.error;
    }
    if (ok) {
        apu_port_sched_restore(s_shadow, &s_sched);
        s_shadow->holdActive = false;
        s_shadow->held = false;
        dsp_set_output_suppressed(s_shadow->dsp, false);
        /* At Turbo-on the player has yet to hear the host's cushion (about 65 ms the delivery already took from
         * the ring; the ring still has those samples behind its read position) and what is left in the ring:
         * the shadow plays both first, so the music goes on without a skip. Later copies start fresh. */
        if (keep_heard) {
            const uint32_t left = dsp_available(g_snes->apu->dsp), queued = RtlAudioQueuedNatives();
            uint32_t cushion = queued > left ? queued - left : 0;
            if (cushion > DSP_SAMPLE_RING - left) cushion = DSP_SAMPLE_RING - left;
            dsp_output_ring_save(g_snes->apu->dsp, &s_ring);
            if (cushion > s_ring.read) cushion = s_ring.read;   /* just started: nothing older was written */
            s_ring.read -= cushion;
            dsp_output_ring_restore(s_shadow->dsp, &s_ring);
            dsp_trimSamples(g_snes->apu->dsp, 0);   /* heard once, from the shadow */
            RtlAudioResetDelivery();
            FLOG("the shadow starts on %u natives of cushion and %u of the ring", cushion, left);
        } else {
            dsp_trimSamples(s_shadow->dsp, 0);
            s_declick = kDeclickNatives;    /* a new song starts mid-wave: blend into it */
        }
        s_clock0 = s_clock; s_cycles0 = s_shadow->portClock;
        s_ack = g_ram[kAck];
        s_qhead = s_qtail = 0;           /* everything sent so far is in the copy */
        s_last_send = s_clock;
        s_wait_since = s_clock;
        s_copies++;
    }
    s_live = ok;
    RtlApuUnlock();
    s_resync = 0;
    FLOG("copied the game's chip (%s, ack %02X, copy %u)", ok ? "ok" : "FAILED", s_ack, s_copies);
}

/* ---- the shadow on the audio thread ------------------------------------------------------------------- */

/* Under the APU lock. The $00:8463 protocol against the shadow: when the chip's port 2 shows the count the
 * sender expects, port 1 = 0, ($F6: ports 2-3 = the rate), port 0 = the command, count + 1. */
static void send(const Command *c)
{
    s_ack = (uint8_t)(s_shadow->outPorts[2] + 1);
    apu_writePortNow(s_shadow, 1, 0);
    if (c->cmd == 0xF6) {
        apu_writePortNow(s_shadow, 2, (uint8_t)c->rate);
        apu_writePortNow(s_shadow, 3, (uint8_t)(c->rate >> 8));
    }
    apu_writePortNow(s_shadow, 0, c->cmd);
    s_last_send = s_clock;
    s_wait_since = s_clock;
    if (c->cmd < 0xF0) s_last_sfx = s_clock;
    s_sent++;
}

/* Under the APU lock. One command per 1x frame, as the game sends them. Music commands ($F0 and up: stop,
 * pause, fades) all go, in order. Sound effects are the game's events at Turbo speed, many per real frame:
 * they go no closer than kSfxNatives apart and only the newest one waiting is played (it belongs to what is
 * on screen now); the older ones, and any that waited past kStaleNatives, are dropped. A burst of
 * effects one frame apart would cut each other off and click. */
static void feed(void)
{
    if (s_qhead == s_qtail) { s_wait_since = s_clock; return; }
    if (s_clock - s_last_send < kFrameNatives) return;
    if (s_shadow->outPorts[2] != s_ack) {
        if (s_clock - s_wait_since > kStallNatives) s_resync = 1;
        return;
    }
    for (unsigned i = s_qhead; i != s_qtail; i++)
        if (s_queue[i % kQueueLen].cmd >= 0xF0) {
            const Command c = s_queue[i % kQueueLen];
            for (unsigned j = i; j != s_qhead; j--) s_queue[j % kQueueLen] = s_queue[(j - 1) % kQueueLen];
            s_qhead++;
            send(&c);
            return;
        }
    const int sfx_ready = s_clock - s_last_sfx >= kSfxNatives;
    const Command newest = s_queue[(s_qtail - 1) % kQueueLen];
    if (s_clock - newest.stamp > kStaleNatives) {      /* all of them are stale */
        s_dropped += s_qtail - s_qhead;
        s_qhead = s_qtail;
        return;
    }
    if (!sfx_ready) return;
    s_dropped += s_qtail - s_qhead - 1;
    s_qhead = s_qtail;
    send(&newest);
}

static int pull(void *user, int16_t *dst, int max_frames)
{
    (void)user;
    if (!s_live || !s_shadow) return 0;  /* silent until the first copy */
    int done = 0, guard = 0;
    while (done < max_frames) {
        feed();
        uint32_t have = dsp_available(s_shadow->dsp);
        if (have == 0) {
            if (++guard > 4096) break;   /* a wedged chip: return what there is (silence follows) */
            apu_runCycles(s_shadow, 32u * 32u);
            continue;
        }
        int n = max_frames - done;
        if (n > 32) n = 32;              /* command granularity: 1 ms */
        if ((uint32_t)n > have) n = (int)have;
        int16_t *out = dst + 2 * done;
        n = (int)dsp_getSamples(s_shadow->dsp, out, n);
        for (int i = 0; i < n && s_declick > 0; i++, s_declick--) {
            const int w = s_declick;         /* weight of the held sample, kDeclickNatives..1 */
            for (int ch = 0; ch < 2; ch++)
                out[2 * i + ch] = (int16_t)((s_held[ch] * w + out[2 * i + ch] * (kDeclickNatives - w)) / kDeclickNatives);
        }
        if (n > 0) { s_held[0] = out[2 * n - 2]; s_held[1] = out[2 * n - 1]; }
        if (s_dump_shadow) fwrite(dst + 2 * done, 4, (size_t)n, s_dump_shadow);   /* test only */
        done += n;
        s_clock += (uint64_t)n;
    }
    return done;
}

/* ---- what the game does ------------------------------------------------------------------------------- */

void BofFfAudioCommand(unsigned cmd, unsigned rate)
{
    if (!s_turbo || s_mode != kNormal || RtlSpeculativeFrame()) return;
    RtlApuLock();
    if (s_qtail - s_qhead >= kQueueLen) {
        s_qhead++;                       /* full: the oldest goes (only ever stale sound effects) */
        s_dropped++;
    }
    s_queue[s_qtail % kQueueLen] = (Command){ (uint8_t)cmd, (uint16_t)rate, s_clock };
    s_qtail++;
    RtlApuUnlock();
}

uint32 BofFfUploadDone(CpuState *cpu, uint32 pc24)
{
    (void)cpu; (void)pc24;
    if (s_turbo && s_mode == kNormal && !RtlSpeculativeFrame()) s_resync = 1;
    return 0;
}

/* ---- turbo on and off --------------------------------------------------------------------------------- */

static void suppress_game(bool on)
{
    if (!g_snes || !g_snes->apu) return;
    RtlApuLock();
    dsp_set_output_suppressed(g_snes->apu->dsp, on);
    RtlApuUnlock();
}

static void arm_hooks(int on)
{
    if (on == s_hooks) return;
    if (!snes_mod_hook_arm(kUploadHook, on != 0) && on)
        fprintf(stderr, "[ffaudio] no mod_hook at $%06X in this build\n", (unsigned)kUploadHook);
    /* $00:8494 is shared with music packs: leave it armed while a pack needs it. */
    if (on || !BofMusicHooksArmed())
        if (!snes_mod_hook_arm(kCommandHook, on != 0) && on)
            fprintf(stderr, "[ffaudio] no mod_hook at $%06X in this build\n", (unsigned)kCommandHook);
    s_hooks = on;
}

static void stop_stream(void)
{
    if (s_stream != SNES_MOD_AUDIO_STREAM_INVALID) {
        FLOG("stream stopped (sent %u, dropped %u, underruns %u; %llu natives over %llu SPC cycles since the last copy)",
             s_sent, s_dropped, snes_mod_audio_stream_underruns(s_stream),
             (unsigned long long)(s_clock - s_clock0), (unsigned long long)(s_shadow ? s_shadow->portClock - s_cycles0 : 0));
        snes_mod_audio_stop_stream(s_stream);
    }
    s_stream = SNES_MOD_AUDIO_STREAM_INVALID;
    s_fade = 0;
    RtlApuLock();
    s_live = 0;
    RtlApuUnlock();
}

static void turbo_set(int on)
{
    s_hold = 0;
    s_turbo = on != 0;
    FLOG("turbo %s, mode %s", on ? "on" : "off", kNames[s_mode]);
    if (s_turbo) {
        if (s_mode == kOriginal) return;
        if (s_mode == kNormal) arm_hooks(1);
        RtlApuLock();                    /* the cushion and the shadow change places between two mix blocks */
        suppress_game(true);
        s_generation = snes_mod_audio_reset_generation();
        copy_game_chip(1);
        if (s_stream != SNES_MOD_AUDIO_STREAM_INVALID && snes_mod_audio_stream_active(s_stream)) {
            snes_mod_audio_set_stream_gain(s_stream, 100);   /* back on during the release fade */
            s_declick = kDeclickNatives;
            s_fade = 0;
        } else {
            s_stream = snes_mod_audio_play_stream(pull, NULL, kRate, 2, 100);
            if (s_stream == SNES_MOD_AUDIO_STREAM_INVALID && s_mode == kNormal) {
                fprintf(stderr, "[ffaudio] no free audio stream: fast-forward plays the game's own sound\n");
                suppress_game(false);
            }
        }
        if (s_mode == kMute) snes_mod_audio_set_stream_gain(s_stream, 0);   /* ramps over the next mix block */
        RtlApuUnlock();
    } else {
        suppress_game(false);
        arm_hooks(0);
        /* The game's chip needs a few frames to refill the host's cushion: the shadow keeps playing until
         * then, and fades out over one mix block as the game comes back. */
        if (s_stream != SNES_MOD_AUDIO_STREAM_INVALID) s_fade = kFadeFrames;
    }
}

static int shadow_playing(void)
{
    return s_turbo && s_mode == kNormal && s_live && s_stream != SNES_MOD_AUDIO_STREAM_INVALID && snes_mod_audio_stream_active(s_stream);
}

void BofFfAudioTurboChanged(int on)
{
    if (on && s_hold) { s_hold = 0; FLOG("turbo on, shadow still playing"); return; }
    if (!on && BofBattleSpeedInBattle() && !s_resync && shadow_playing()) { s_hold = 1; FLOG("turbo off, shadow held"); return; }
    turbo_set(on);
}

/* Real frames, main thread. */
void BofFfAudioAfterFrame(void)
{
    if (s_dump_game && g_snes && g_snes->apu && !RtlSpeculativeFrame()) {
        /* Test only (BOF_FF_DUMP_GAME): every native the game's chip wrote this frame, before the host's
         * resampler, so a shadow can be compared with the game sample for sample. */
        static uint32_t last;
        static int started;
        RtlApuLock();
        dsp_output_ring_save(g_snes->apu->dsp, &s_ring);
        dsp_trimSamples(g_snes->apu->dsp, 0);   /* never let the ring fill and drop natives (silences the run) */
        RtlApuUnlock();
        if (!started) { last = s_ring.write; started = 1; }
        for (; last != s_ring.write; last++) fwrite(&s_ring.samples[(last & (DSP_SAMPLE_RING - 1)) * 2], 4, 1, s_dump_game);
    }
    if (s_fade) {
        --s_fade;
        if (s_fade == kFadeOutAt) snes_mod_audio_set_stream_gain(s_stream, 0);   /* ramps over the next mix block */
        if (s_fade == 0) stop_stream();
    }
    /* A new song, a state load, the end of the battle or the option turned off: back to the game's own chip. */
    if (s_hold && (s_resync || !BofBattleSpeedInBattle() || !shadow_playing() || snes_mod_audio_reset_generation() != s_generation)) {
        s_resync = 0;
        turbo_set(0);
    }
    if (!s_turbo || s_mode == kOriginal) return;
    if (s_log && g_snes && g_snes->apu) {   /* the game's chip must publish nothing while it is suppressed */
        static uint32_t w;
        const uint32_t now = dsp_output_ring_write(g_snes->apu->dsp);
        if (w && now != w) FLOG("game chip published %u natives while suppressed", now - w);
        w = now;
    }
    suppress_game(true);                 /* a speculative or rollback frame may have cleared it */
    if (s_mode != kNormal || s_stream == SNES_MOD_AUDIO_STREAM_INVALID) return;
    const uint32_t generation = snes_mod_audio_reset_generation();
    if (generation != s_generation) { s_generation = generation; s_resync = 1; }   /* state load, reset */
    if (s_resync) copy_game_chip(0);
}

void BofFfAudioOnShutdown(void)
{
    stop_stream();
    if (s_dump_game) { fclose(s_dump_game); s_dump_game = NULL; }
    if (s_dump_shadow) { fclose(s_dump_shadow); s_dump_shadow = NULL; }
    if (s_shadow) {
        RtlApuLock();
        Apu *shadow = s_shadow;
        s_shadow = NULL;
        RtlApuUnlock();
        apu_free(shadow);
    }
}

/* ---- options ------------------------------------------------------------------------------------------ */

static int read_mode(void)
{
    char path[1024], buf[32] = "";
    if (!snesrecomp_exe_dir_path("ff_music.txt", path, sizeof path)) return kNormal;
    FILE *f = fopen(path, "rb");
    if (!f) return kNormal;
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = 0;
    for (int i = 0; i < kModes; i++)
        if (!strncmp(buf, kNames[i], strlen(kNames[i]))) return i;
    return kNormal;
}

static int mode_get(void *ud) { (void)ud; return s_mode; }
static void mode_set(void *ud, int value)
{
    (void)ud;
    if (value < 0 || value >= kModes || value == s_mode) return;
    const int turbo = s_turbo && !s_hold;
    if (s_turbo) turbo_set(0);
    s_mode = value;
    if (turbo) turbo_set(1);
    char path[1024];
    if (!snesrecomp_exe_dir_path("ff_music.txt", path, sizeof path)) return;
    FILE *f = fopen(path, "wb");
    if (!f) { fprintf(stderr, "[ffaudio] cannot write %s\n", path); return; }
    fprintf(f, "%s\n", kNames[value]);
    fclose(f);
}

static int speed_get(void *ud)
{
    (void)ud;
    /* config.ini may hold any speed the engine takes (2..16), not only the listed ones: show the nearest listed
     * speed at or below it, never MAX for a capped speed. */
    const int speed = snesrecomp_desktop_turbo_speed();
    int best = 0;
    for (int i = 1; i < kSpeedCount; i++) if (speed > 0 && kSpeeds[i] <= speed) best = i;
    return best;
}

static void speed_set(void *ud, int value)
{
    (void)ud;
    if (value < 0 || value >= kSpeedCount) return;
    /* The engine applies [General] TurboSpeed at once and writes it to config.ini, other lines kept. */
    char text[16];
    snprintf(text, sizeof text, "%d", kSpeeds[value]);
    if (snesrecomp_desktop_config_set("General", "TurboSpeed", text) < 0)
        fprintf(stderr, "[ffaudio] TurboSpeed applied, but config.ini could not be written\n");
}

void BofFfAudioOnMachineReady(void)
{
    s_log = getenv("BOF_FFAUDIO_LOG") != NULL;
    if (getenv("BOF_FF_DUMP_GAME")) s_dump_game = fopen(getenv("BOF_FF_DUMP_GAME"), "wb");
    if (getenv("BOF_FF_DUMP_SHADOW")) s_dump_shadow = fopen(getenv("BOF_FF_DUMP_SHADOW"), "wb");
    s_mode = read_mode();
    const char *env = getenv("BOF_FF_MUSIC");    /* test override: normal / original / mute */
    if (env) for (int i = 0; i < kModes; i++) if (!strcmp(env, kNames[i])) s_mode = i;

    SnesSettingItem it;
    memset(&it, 0, sizeof it);
    it.kind = kSnesSetting_Choice;
    it.label = "FAST-FORWARD SPEED";
    it.choices = kSpeedChoices;
    it.count = kSpeedCount;
    it.get = speed_get;
    it.set = speed_set;
#ifdef __ANDROID__
    it.help = "How fast the fast-forward button runs the game. MAX: as fast as your phone can. The others are upper limits.";
#else
    it.help = "How fast holding Turbo (Tab) runs the game. MAX: as fast as your computer can. The others are upper limits.";
#endif
    snes_settings_menu_add(&it);

    memset(&it, 0, sizeof it);
    it.kind = kSnesSetting_Choice;
    it.label = "FAST-FORWARD MUSIC";
    it.choices = kChoices;
    it.count = kModes;
    it.get = mode_get;
    it.set = mode_set;
    it.help = "Normal tempo: music and sounds at their own speed while you fast-forward. Sped up: the original sound. Mute: silence.";
    snes_settings_menu_add(&it);
}
