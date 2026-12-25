/*
 * Breath of Fire: music packs (MSU-1 audio tracks in place of the sound chip's songs).
 *
 * The game has no MSU-1 support of its own. Every song starts through one routine, $0A:DDDE (JSL, song in A):
 * it keeps the previous song in $7E:FFFE, stores the new one in $7E:FFFD, and uploads the song to the sound
 * chip ($0A:DCFC). Map "music selectors" ($80 and up) are resolved to a song before that call, so the routine
 * only ever sees songs $10-$44.
 *
 *   $0A:DDEC  BofMusicStart    the song is stored, the upload is next. With a track file for it, the track
 *                              starts and the chip uploads song $30 (silence) instead; $7E:FFFD keeps the real
 *                              song, so the game's own same-song checks, the song kept for Flying Nina, and
 *                              RetroAchievements see exactly what they see without a pack. A song with no
 *                              track plays on the chip as usual and stops any track that was playing.
 *   $00:8494  BofMusicCommand  the NMI hands the chip the next queued command. Read from the driver's own
 *                              command table (SPC $0522): $F0 stop all, $F1 stop sound effects, $F2 stop music,
 *                              $F3/$F4 pause/resume music, $F5/$F6 fade (16-bit rate in $03C3:$03C2,X; rate 0
 *                              is full volume at once), $F7/$F8 a driver flag. A track follows the music ones.
 *   $00:8463  BofMusicTick     the command sender runs once per frame in the NMI: it steps a fade.
 *
 * Fade length: measured on the chip (per-voice volume in the DSP register trace), rate $0100 takes about 215
 * frames to reach silence and scales inversely with the rate.
 *
 * Track N is song id N (decimal): $10 = 16 ... $44 = 68; docs/MUSIC.md lists them. Short jingles play once.
 * The pack is the `music` folder beside the executable (any file prefix; the chip picks the one with the most
 * tracks) unless SNESRECOMP_MSU1 names another. `music.txt` containing "original" turns the pack off.
 *
 * Which tracks exist is read once at start-up; nothing the game sees depends on anything else. Run-ahead's
 * speculative frames change the song the same way but never touch the chip.
 */
#include "bof_music.h"

#include "bof_ffaudio.h"

#include "common_rtl.h"
#include "host_paths.h"
#include "mod_hook.h"
#include "snes/msu1.h"
#include "snes_settings_menu.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    kStartHook = 0x0ADDEC, kTickHook = 0x008463, kCommandHook = 0x008494,
    kFirstSong = 0x10, kLastSong = 0x44, kSilence = 0x30,
    kSongNow = 0xFFFD,              /* $7E:FFFD */
    kQueue = 0x03C0,                /* command queue: 4 bytes per entry, $F6 rate at +2 (low) and +3 (high) */
    kFadeFramesAtRate100 = 215,
};

/* Songs that play once (the album's sub-12-second cues): Sleep, Solution, Bonds, Holy, Fishing, Release. */
static int is_jingle(unsigned song)
{
    return song == 0x1E || song == 0x27 || song == 0x28 || song == 0x31 || song == 0x36 || song == 0x37;
}

static uint8_t s_present[kLastSong + 1];
static int s_found, s_armed, s_original;
static unsigned s_track;           /* song whose track is selected; 0 = none */
static double s_volume = 255, s_target = 255, s_step;
static int s_last_command_key = -1;
/* Which track played from which frame on (0 = none). Rewind snapshots leave the MSU-1 out; this is how a rewind finds
 * the track of the moment it goes back to. */
static struct { int frame; unsigned track; } s_past[32];
static int s_past_count;
static char s_status[160] = "No music pack";
static int s_sound_log;            /* BOF_SOUND_LOG=1 (tests): every song start and chip command, pack or not */
static int s_log;                  /* BOF_MUSIC_LOG=1: one stderr line per track start, stop and fade */
#define MLOG(...) do { if (s_log && !RtlSpeculativeFrame()) { fprintf(stderr, "[music] f=%d ", snes_frame_counter); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)

static void chip(uint16_t reg, uint8_t value)
{
    if (!RtlSpeculativeFrame()) msu1_write(reg, value);
}

static void set_volume(double v)
{
    s_volume = v < 0 ? 0 : v > 255 ? 255 : v;
    chip(0x2006, (uint8_t)(s_volume + 0.5));
}

static void note_track(unsigned track)
{
    enum { kPast = (int)(sizeof s_past / sizeof *s_past) };
    if (s_past_count == kPast) memmove(s_past, s_past + 1, sizeof *s_past * (size_t)--s_past_count);
    s_past[s_past_count].frame = snes_frame_counter;
    s_past[s_past_count++].track = track;
}

static void stop_track(void)
{
    if (!s_track) return;
    MLOG("stop track %u", s_track);
    chip(0x2007, 0x00);
    s_track = 0;
    note_track(0);
}

static void start_track(unsigned song)
{
    s_target = s_volume = 255; s_step = 0;
    chip(0x2006, 0xFF);
    chip(0x2004, (uint8_t)song);
    chip(0x2005, 0);
    chip(0x2007, is_jingle(song) ? 0x01 : 0x03);
    s_track = song;
    note_track(song);
    MLOG("song $%02X from track %u%s", song, song, is_jingle(song) ? " (once)" : "");
}

uint32 BofMusicStart(CpuState *cpu, uint32 pc24)
{
    (void)pc24;
    const unsigned song = cpu->A & 0xFF;
    const unsigned stored = cpu->ram[kSongNow];
    if (s_sound_log && !RtlSpeculativeFrame())
        fprintf(stderr, "[sound] f=%d song $%02X map %03X\n", snes_frame_counter, song, cpu->ram[0x0C8E] | (cpu->ram[0x0C8F] & 1) << 8);
    /* Already replaced: the hook ran again for the same instruction after A became $30. */
    if (song == kSilence && stored != kSilence && stored <= kLastSong && s_present[stored]) return 0;
    if (song <= kLastSong && s_present[song]) {
        cpu->A = (uint16)((cpu->A & 0xFF00) | kSilence);
        if (RtlSpeculativeFrame()) return 0;
        start_track(song);
    } else if (!RtlSpeculativeFrame()) {
        if (s_track) MLOG("song $%02X has no track: the original plays", song);
        stop_track();
    }
    return 0;
}

uint32 BofMusicCommand(CpuState *cpu, uint32 pc24)
{
    (void)pc24;
    if (RtlSpeculativeFrame()) return 0;
    /* The STA $2140 runs through the interpreter for its port write, which can call the hook twice. */
    const unsigned slot = cpu->X & 0xFF;
    const int key = (snes_frame_counter << 8) | (int)slot;
    if (key == s_last_command_key) return 0;
    s_last_command_key = key;
    const unsigned cmd = cpu->A & 0xFF;
    /* Fast-forward's shadow sound chip hears every command the game sends (src/bof_ffaudio.c). */
    BofFfAudioCommand(cmd, cmd == 0xF6 ? (unsigned)(cpu->ram[kQueue + 2 + slot] | cpu->ram[kQueue + 3 + slot] << 8) : 0);
    if (s_sound_log)
        fprintf(stderr, "[sound] f=%d command $%02X rate %02X%02X\n", snes_frame_counter, cmd, cpu->ram[kQueue + 3 + slot], cpu->ram[kQueue + 2 + slot]);
    if (!s_track || cmd < 0xF0) return 0;
    MLOG("command $%02X", cmd);
    switch (cmd) {
    case 0xF0: case 0xF2:
        stop_track();
        break;
    case 0xF3:
        chip(0x2007, 0x00);                                   /* pause: the position is kept */
        break;
    case 0xF4:
        chip(0x2007, is_jingle(s_track) ? 0x01 : 0x03);
        break;
    case 0xF5: case 0xF6: {
        const unsigned rate = cpu->ram[kQueue + 2 + slot] | cpu->ram[kQueue + 3 + slot] << 8;
        if (!rate) { s_step = 0; s_target = 255; set_volume(255); break; }
        double frames = (double)kFadeFramesAtRate100 * 0x100 / rate;
        if (frames < 1) frames = 1;
        s_target = cmd == 0xF6 ? 0 : 255;
        s_step = 255 / frames;
        note_track(cmd == 0xF6 ? 0 : s_track);
        MLOG("fade %s over %.0f frames (rate $%04X)", cmd == 0xF6 ? "out" : "in", frames, rate);
        break;
    }
    default:
        break;
    }
    return 0;
}

uint32 BofMusicTick(CpuState *cpu, uint32 pc24)
{
    (void)cpu; (void)pc24;
    if (RtlSpeculativeFrame() || !s_track || s_step <= 0) return 0;
    if (s_volume < s_target) set_volume(s_volume + s_step > s_target ? s_target : s_volume + s_step);
    else if (s_volume > s_target) set_volume(s_volume - s_step < s_target ? s_target : s_volume - s_step);
    if (s_volume == s_target) {
        s_step = 0;
        if (s_target == 0) stop_track();                      /* faded out: the chip's song has stopped too */
    }
    return 0;
}

/* After a save state or a rewind: the track, and what this file knows of it, belong to the moment that was loaded. */
void BofMusicOnStateLoaded(int source)
{
    if (!s_found || s_original) return;
    s_last_command_key = -1;
    if (source == kRtlStateLoadRewind) {
        while (s_past_count && s_past[s_past_count - 1].frame > snes_frame_counter) s_past_count--;
        const unsigned track = s_past_count ? s_past[s_past_count - 1].track : 0;
        if (!track) stop_track();
        else if (track != s_track) start_track(track);
        else { s_step = 0; set_volume(255); }
        return;
    }
    /* The state brought the MSU-1's own playback along, or stopped it when it was made without a pack. */
    uint8_t image[MSU1_PLAYBACK_STATE_SIZE];
    msu1_capture_playback(image);
    s_track = image[5] & 1 ? image[8] | (unsigned)image[9] << 8 : 0;
    s_volume = s_target = image[6];
    s_step = 0;
    s_past_count = 0;
    note_track(s_track);
    MLOG("state loaded: track %u", s_track);
}

/* ---- choice: pack or original music ------------------------------------------------------------------- */

static int wants_original(void)
{
    char path[1024], buf[32] = "";
    if (!snesrecomp_exe_dir_path("music.txt", path, sizeof path)) return 0;
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = 0;
    return !strncmp(buf, "original", 8);
}

static int music_get(void *ud) { (void)ud; return wants_original() ? 1 : 0; }
static int music_running(void *ud) { (void)ud; return s_original ? 1 : 0; }
static void music_set(void *ud, int value)
{
    (void)ud;
    char path[1024];
    if (!snesrecomp_exe_dir_path("music.txt", path, sizeof path)) return;
    FILE *f = fopen(path, "wb");
    if (!f) { fprintf(stderr, "[music] cannot write %s\n", path); return; }
    fputs(value ? "original\n" : "pack\n", f);
    fclose(f);
}

const char *BofMusicStatus(void) { return s_status; }
int BofMusicHooksArmed(void) { return s_armed; }

static void arm(int on)
{
    const uint32_t hooks[] = { kStartHook, kTickHook, kCommandHook };
    for (unsigned i = 0; i < sizeof hooks / sizeof *hooks; ++i)
        if (!snes_mod_hook_arm(hooks[i], on != 0) && on)
            fprintf(stderr, "[music] no mod_hook at $%06X in this build; music packs are unavailable\n", (unsigned)hooks[i]);
    s_armed = on;
}

void BofMusicOnMachineReady(void)
{
    s_log = getenv("BOF_MUSIC_LOG") != NULL;
    s_original = wants_original();
    const char *env = getenv("SNESRECOMP_MSU1");
    char dir[1024] = "";
    if (!env || !*env) {
        if (!snesrecomp_exe_dir_path("music", dir, sizeof dir)) snprintf(dir, sizeof dir, "music");
#ifdef _WIN32
        _putenv_s("SNESRECOMP_MSU1", dir);
#else
        setenv("SNESRECOMP_MSU1", dir, 1);
#endif
    }
    msu1_init();
    memset(s_present, 0, sizeof s_present);
    s_found = 0;
    if (msu1_enabled()) {
        for (unsigned song = kFirstSong; song <= kLastSong; ++song) {
            if (song == kSilence) continue;
            msu1_write(0x2004, (uint8_t)song);
            msu1_write(0x2005, 0);
            s_present[song] = (msu1_read(0x2000) & 0x08) == 0;   /* error bit clear: the file opened */
            s_found += s_present[song];
        }
        msu1_write(0x2007, 0);
        msu1_init();                                              /* back to a clean chip */
    }
    const int total = kLastSong - kFirstSong;                     /* every song but silence */
    if (!s_found)
        snprintf(s_status, sizeof s_status, "No music pack");
    else if (s_original)
        snprintf(s_status, sizeof s_status, "Music pack: %d of %d tracks, original music chosen", s_found, total);
    else
        snprintf(s_status, sizeof s_status, "Music pack: %d of %d tracks", s_found, total);
    fprintf(stderr, "[music] %s (%s)\n", s_status, dir[0] ? dir : env);
    s_sound_log = getenv("BOF_SOUND_LOG") != NULL;
    arm((s_found && !s_original) || s_sound_log);

    static const char *const kChoices[] = { "PACK", "ORIGINAL" };
    SnesSettingItem it;
    memset(&it, 0, sizeof it);
    it.kind = kSnesSetting_Choice;
    it.label = "MUSIC";
    it.choices = kChoices;
    it.count = 2;
    it.get = music_get;
    it.set = music_set;
    it.running = music_running;
    it.restart = 1;
    it.help = s_found ? "Pack: the imported tracks. Original: the SNES music." : "No pack imported: the SNES music plays.";
    snes_settings_menu_add(&it);
}
