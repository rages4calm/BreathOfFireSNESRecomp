/*
 * Breath of Fire: the jukebox core (M15). docs/JUKEBOX.md is the player- and launcher-facing description.
 *
 * The game's sound driver plays every song from data in the ROM alone, so a private second sound chip -- an Apu of
 * our own, never g_snes->apu -- can play any song without running the game:
 *
 *   upload table $91:8000, 3 bytes per index (pointer | $8000, bank | $80); an index's data is a list of
 *   [len16][addr16][bytes] blocks ended by len 0 + a jump address:
 *     index 0      the driver ($02C0, entered through the IPL ROM)
 *     index 1      the field sound effects ($1620)
 *     index 2      the shared instruments: directory $2800 and BRR samples
 *     index A+1    song A, $10-$44 (sequence data only, at $0D20)
 *
 *   $0A:DCFC (Y = command) is the game's loader, ported here: index 0 boots through the IPL; any other index waits for
 *   port 2 == the command counter ($7E:FFFB), writes Y to port 0 ($F9 data, $FA song), then runs the standard $CC
 *   block protocol against the driver's own copy of it. After it the counter is 1. Power-on ($0A:DCE3) loads indexes
 *   0, 1 and 2 with $F9; $0A:DDDE loads a song with $FA.
 *   $00:8463 sends one queued command a frame: it waits for port 2 == the counter, bumps the counter, writes port 1 = 0,
 *   for $F6 the fade rate to ports 2/3, then the command to port 0.
 *
 * The driver does all the music: nothing here knows how a song is played. The private chip runs the same SPC700 and
 * S-DSP code as the game's, so a song sounds as it does in the game.
 *
 * Loops: while a song plays the driver keeps each track's sequence pointer in its direct page; a looping song jumps
 * a pointer back. BofJbLoops counts the jumps of the first track that has one (see find_loop()).
 */
#include "bof_jukebox.h"
#include "bof_playtest.h"

#include "snes/apu.h"
#include "snes/dsp.h"
#include "snes/spc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    kTable = 0x918000,
    kFirstSong = 0x10, kLastSong = 0x44, kSilenceSong = 0x30,
    kWaitBudget = 4000000,        /* SPC cycles any one handshake may take (about 4 s of chip time) */
    kSongBase = 0x0D20,
};

struct BofJb {
    Apu *apu;
    uint8_t rom[0x300000];
    size_t rom_size;
    uint8_t ack;                  /* $7E:FFFB: the command counter the driver echoes on port 2 */
    int song;
    uint64_t position;
    /* Loop detection (find_loop): the track watched, its loop jump's address and target, its last position. */
    int loop_track;               /* -1: the song has no loop (a jingle) */
    uint16_t loop_jump, loop_target, last_ptr;
    int loops;
};

/* ---- ROM ------------------------------------------------------------------------------------------------------ */

static uint8_t rom_byte(const BofJb *jb, uint32_t addr)
{
    const size_t off = (size_t)((addr >> 16) & 0x7F) * 0x8000 + (addr & 0x7FFF);
    return off < jb->rom_size ? jb->rom[off] : 0;
}

typedef struct Reader { const BofJb *jb; uint32_t bank, y; } Reader;

static uint8_t rd_byte(Reader *r)
{
    const uint8_t v = rom_byte(r->jb, (r->bank << 16) | 0x8000 | r->y);
    if (++r->y >= 0x8000) { r->y = 0; r->bank++; }   /* $0A:DD4B: INY; BPL; LDY #0; INC bank */
    return v;
}

static uint16_t rd_word(Reader *r) { const uint8_t lo = rd_byte(r); return (uint16_t)(lo | rd_byte(r) << 8); }

static Reader table_entry(const BofJb *jb, int index)
{
    const uint32_t at = kTable + 3u * (uint32_t)index;
    Reader r = { jb, (uint32_t)(rom_byte(jb, at + 2) | 0x80), (uint32_t)((rom_byte(jb, at) | rom_byte(jb, at + 1) << 8) & 0x7FFF) };
    return r;
}

/* ---- the private chip ----------------------------------------------------------------------------------------- */

static void drain(BofJb *jb) { dsp_advance(jb->apu->dsp, dsp_available(jb->apu->dsp)); }

/* Run the chip until out-port `port` reads `value` (and port+1 reads `value2` when it is >= 0). */
static int wait_port(BofJb *jb, int port, uint8_t value, int value2)
{
    for (long spent = 0; spent < kWaitBudget; spent += 32) {
        if (jb->apu->outPorts[port] == value && (value2 < 0 || jb->apu->outPorts[port + 1] == (uint8_t)value2)) return 0;
        apu_runCycles(jb->apu, 32);
        if (dsp_available(jb->apu->dsp) > DSP_SAMPLE_RING / 2) drain(jb);
    }
    return -1;
}

static void port(BofJb *jb, int p, uint8_t v) { apu_writePortNow(jb->apu, (uint8_t)p, v); }

/* $0A:DCFC for upload index `index`, command `cmd`; index 0 boots through the IPL. */
static int upload(BofJb *jb, int index, uint8_t cmd)
{
    Reader r = table_entry(jb, index);
    if (index != 0) {
        if (wait_port(jb, 2, jb->ack, -1)) return -1;
        port(jb, 0, cmd);
    }
    if (wait_port(jb, 0, 0xAA, 0xBB)) return -2;                  /* ready: $BBAA */
    uint8_t kick = 0xCC;
    for (int blocks = 0; blocks < 64; ++blocks) {
        const uint16_t len = rd_word(&r), addr = rd_word(&r);
        port(jb, 2, (uint8_t)addr); port(jb, 3, (uint8_t)(addr >> 8));
        port(jb, 1, len ? 1 : 0);
        port(jb, 0, kick);
        if (wait_port(jb, 0, kick, -1)) return -3;
        if (!len) { jb->ack = 1; drain(jb); return 0; }            /* jumped: $7E:FFFB = 1 */
        uint8_t counter = 0;
        for (unsigned i = 0; i < len; ++i) {
            counter = (uint8_t)i;
            port(jb, 1, rd_byte(&r));
            port(jb, 0, counter);
            if (wait_port(jb, 0, counter, -1)) return -4;
        }
        kick = (uint8_t)(counter + 4);                             /* ADC #3 with carry; never 0 */
        if (!kick) kick = 4;
    }
    return -5;
}

int BofJbCommand(BofJb *jb, uint8_t cmd, uint16_t rate)
{
    if (wait_port(jb, 2, jb->ack, -1)) return -1;
    jb->ack++;
    port(jb, 1, 0);
    if (cmd == 0xF6) { port(jb, 2, (uint8_t)rate); port(jb, 3, (uint8_t)(rate >> 8)); }
    port(jb, 0, cmd);
    return 0;
}

BofJb *BofJbCreate(const uint8_t *rom, size_t size, char *err, size_t errcap)
{
    if (size % 1024 == 512) { rom += 512; size -= 512; }
    BofJb *jb = (BofJb *)calloc(1, sizeof *jb);
    if (!jb) { snprintf(err, errcap, "out of memory"); return NULL; }
    if (size > sizeof jb->rom || size < 0x90000) { snprintf(err, errcap, "the ROM is not the expected size"); free(jb); return NULL; }
    memcpy(jb->rom, rom, size);
    jb->rom_size = size;
    jb->apu = apu_init();
    apu_reset(jb->apu);
    int rc;
    if ((rc = upload(jb, 0, 0xF9)) || (rc = upload(jb, 1, 0xF9)) || (rc = upload(jb, 2, 0xF9))) {
        snprintf(err, errcap, "the sound driver did not start (step %d)", rc);
        BofJbFree(jb);
        return NULL;
    }
    jb->loop_track = -1;
    return jb;
}

void BofJbFree(BofJb *jb)
{
    if (!jb) return;
    if (jb->apu) apu_free(jb->apu);
    free(jb);
}

/* A song is 8 big-endian track addresses (0 = unused) and the tracks. A looping track ends `16 hi lo 17`: jump to
 * hi:lo, then the end mark; a track that plays once ends `E0 17`. While a song plays the driver keeps track k's
 * read address in direct page $07-k (low) and $0F-k (high). */
static void parse_loop(BofJb *jb, int song)
{
    uint8_t data[0x1000];
    Reader r = table_entry(jb, song + 1);
    const uint16_t len = rd_word(&r);
    rd_word(&r);                                                  /* $0D20 */
    const unsigned n = len < sizeof data ? len : sizeof data;
    for (unsigned i = 0; i < n; ++i) data[i] = rd_byte(&r);
    jb->loop_track = -1;
    uint16_t start[8];
    for (int k = 0; k < 8; ++k) start[k] = (uint16_t)(n >= 16 ? data[2 * k] << 8 | data[2 * k + 1] : 0);
    for (int k = 0; k < 8 && jb->loop_track < 0; ++k) {
        if (start[k] < kSongBase + 16) continue;
        unsigned end = kSongBase + n;                            /* this track ends where the next one starts */
        for (int o = 0; o < 8; ++o) if (start[o] > start[k] && start[o] < end) end = start[o];
        const unsigned j = end - 4 - kSongBase;
        if (end - start[k] < 4 || data[j] != 0x16 || data[j + 3] != 0x17) continue;
        jb->loop_track = k;
        jb->loop_jump = (uint16_t)(end - 4);
        jb->loop_target = (uint16_t)(data[j + 1] << 8 | data[j + 2]);
    }
}

static uint16_t track_ptr(const BofJb *jb, int k) { return (uint16_t)(jb->apu->ram[7 - k] | jb->apu->ram[15 - k] << 8); }

int BofJbPlaySong(BofJb *jb, int song)
{
    if (song < kFirstSong || song > kLastSong) return -1;
    /* The game plays song $30 (silence) at power-on, and some songs keep the volume and echo the previous one set:
     * every song here starts from that same state, so it sounds as the game plays it after a fresh start. */
    if (song != kSilenceSong && upload(jb, kSilenceSong + 1, 0xFA)) return -2;
    if (song != kSilenceSong) { int16_t settle[2 * 256]; for (int i = 0; i < 16; ++i) BofJbRender(jb, settle, 256); }
    if (upload(jb, song + 1, 0xFA)) return -2;
    jb->song = song;
    jb->position = 0;
    jb->loops = 0;
    parse_loop(jb, song);
    jb->last_ptr = 0;
    return 0;
}

/* One loop: the watched track's read address went from its loop jump back to the jump's target. */
static void find_loop(BofJb *jb)
{
    if (jb->loop_track < 0) return;
    const uint16_t p = track_ptr(jb, jb->loop_track);
    if (jb->last_ptr >= jb->loop_jump - 8 && jb->last_ptr <= jb->loop_jump + 3 && p >= jb->loop_target && p < jb->last_ptr)
        jb->loops++;
    jb->last_ptr = p;
}

void BofJbRender(BofJb *jb, int16_t *out, int frames)
{
    Dsp *dsp = jb->apu->dsp;
    int have = 0;
    while (have < frames) {
        uint32_t avail = dsp_available(dsp);
        if (!avail) {
            int want = frames - have;
            if (want > 32) want = 32;                            /* 1 ms steps: the loop watch sees every jump */
            apu_runCycles(jb->apu, 32u * (uint32_t)want);
            if (jb->song) find_loop(jb);
            continue;
        }
        if (avail > (uint32_t)(frames - have)) avail = (uint32_t)(frames - have);
        for (uint32_t i = 0; i < avail; ++i) dsp_peek(dsp, i, &out[2 * (have + i)], &out[2 * (have + i) + 1]);
        dsp_advance(dsp, avail);
        have += (int)avail;
    }
    jb->position += (uint64_t)frames;
}

int BofJbLoops(const BofJb *jb) { return jb->loops; }
uint64_t BofJbPosition(const BofJb *jb) { return jb->position; }

int BofJbSilent(const BofJb *jb)
{
    for (int v = 0; v < 8; ++v)
        if (dsp_read(jb->apu->dsp, (uint8_t)(v << 4 | 0x08))) return 0;   /* ENVX */
    return 1;
}

/* ==== the track list ============================================================================================ */

/* Songs that play once and end on silence: the six short jingles (src/bof_music.c) and three long story songs.
 * Every other song's first track ends in a loop jump (checked against the ROM: parse_loop finds one in each). */
int BofJbIsJingle(int song)
{
    return song == 0x1E || song == 0x27 || song == 0x28 || song == 0x31 || song == 0x36 || song == 0x37 ||
           song == 0x1F || song == 0x2C || song == 0x44;
}

/* Our own names: where the game plays each song. "Seen" places were observed in the game (BOF_SOUND_LOG with a
 * BOF_TP_LIST sweep of every door destination from an early save, the title from power-on, a won battle); the
 * others come from the scenes traced in the game's code (docs/MUSIC.md). Songs not yet placed are "Story scene". */
static const char *const kSongNames[kLastSong - kFirstSong + 1] = {
    [0x10 - kFirstSong] = "World map I",                       /* seen: the world map, early game */
    [0x11 - kFirstSong] = "World map II",
    [0x12 - kFirstSong] = "World map III",
    [0x13 - kFirstSong] = "Battle",                            /* seen */
    [0x14 - kFirstSong] = "Battle, later lands",
    [0x15 - kFirstSong] = "Boss battle",
    [0x16 - kFirstSong] = "Great boss battle",
    [0x17 - kFirstSong] = "Spring, Tantar, fairy forest",      /* seen */
    [0x18 - kFirstSong] = "Winlan and Gust",                   /* seen */
    [0x19 - kFirstSong] = "Prima",                             /* seen */
    [0x1A - kFirstSong] = "Auria",                             /* seen */
    [0x1B - kFirstSong] = "Inns and shops",                    /* seen: 27 inns, shops and pubs */
    [0x1C - kFirstSong] = "Houses",                            /* seen: 138 houses and rooms */
    [0x1D - kFirstSong] = "Castles",                           /* seen: Camlon, Winlan, Nanai, Nabal, Tunlan */
    [0x1E - kFirstSong] = "Jingle 1",
    [0x1F - kFirstSong] = "Story scene 1",
    [0x20 - kFirstSong] = "Tock Top",
    [0x21 - kFirstSong] = "Forests",                           /* seen */
    [0x22 - kFirstSong] = "Caves",                             /* seen: 57 cave maps */
    [0x23 - kFirstSong] = "Towers and keeps",                  /* seen: Karma Tower, Frog Keep */
    [0x24 - kFirstSong] = "Temples and ruins",                 /* seen: Gaia temple, the stone robot */
    [0x25 - kFirstSong] = "Towns in trouble",                  /* seen: Drogen, Romero */
    [0x26 - kFirstSong] = "Victory",                           /* seen: after a won battle */
    [0x27 - kFirstSong] = "Jingle 2",
    [0x28 - kFirstSong] = "Jingle 3",
    [0x29 - kFirstSong] = "Flying on Nina",
    [0x2A - kFirstSong] = "Tock Top, set right",
    [0x2B - kFirstSong] = "Nanai's pub",                       /* seen */
    [0x2C - kFirstSong] = "Story scene 2",
    [0x2D - kFirstSong] = "Story scene 3",
    [0x2E - kFirstSong] = "Carmen and Cerl's castle",          /* seen */
    [0x2F - kFirstSong] = "Opening",                           /* seen: Drogen chief's house, upstairs */
    [0x31 - kFirstSong] = "Jingle 4",
    [0x32 - kFirstSong] = "Title screen",                      /* seen: from power-on */
    [0x33 - kFirstSong] = "Story scene 4",
    [0x34 - kFirstSong] = "Wedding and party",
    [0x35 - kFirstSong] = "Bleak",                             /* seen */
    [0x36 - kFirstSong] = "Jingle 5",
    [0x37 - kFirstSong] = "Jingle 6",
    [0x38 - kFirstSong] = "Arad and the islands",              /* seen: Arad, Solitude Island */
    [0x39 - kFirstSong] = "Sorrow; Camlon in ruins",           /* seen: Camlon ruined, Cerl's heart castle */
    [0x3A - kFirstSong] = "Dragon temples and Wisdon",         /* seen */
    [0x3B - kFirstSong] = "Zog's castle and the Obelisk",      /* seen */
    [0x3C - kFirstSong] = "Scande",                            /* seen */
    /* $3D: eight empty tracks, silent; not listed. */
    [0x3E - kFirstSong] = "Story scene 5",
    [0x3F - kFirstSong] = "Story scene 6",
    [0x40 - kFirstSong] = "Emergency; the Dark Dragon ship",   /* seen: Dark Dragon port and ship, Gant */
    [0x41 - kFirstSong] = "Dragon shrines",                    /* seen: every shrine (save points) */
    [0x42 - kFirstSong] = "Tunlan",                            /* seen */
    [0x43 - kFirstSong] = "Story scene 7",
    [0x44 - kFirstSong] = "Story scene 8",
};

const char *BofJbSongName(int song)
{
    if (song < kFirstSong || song > kLastSong || song == kSilenceSong) return NULL;
    return kSongNames[song - kFirstSong];
}

/* ==== command-line modes ======================================================================================== */

#include "host_paths.h"
#include "launcher_cache.h"
#include "snesrecomp_rom_identity.h"

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#else
#include <pthread.h>
#endif

static uint32_t crc32_of(const uint8_t *p, size_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; ++i) {
        c ^= p[i];
        for (int k = 0; k < 8; ++k) c = (c & 1) ? (c >> 1) ^ 0xEDB88320u : c >> 1;
    }
    return ~c;
}

/* The player's ROM, checked: --rom or a positional .sfc/.smc, else rom.cfg, else the usual name beside the game. */
static uint8_t *load_rom(const char *given, size_t *size, char *err, size_t errcap)
{
    char path[1024] = "";
    if (given && *given) snprintf(path, sizeof path, "%s", given);
    else if (!snesrecomp_rom_cache_read(path, sizeof path) || !path[0])
        snesrecomp_install_dir_path(SNESRECOMP_ROM_FILE, path, sizeof path);
    FILE *f = path[0] ? fopen(path, "rb") : NULL;
    if (!f) { snprintf(err, errcap, "No ROM: choose your Breath of Fire (USA) ROM first (--rom <file>)."); return NULL; }
    fseek(f, 0, SEEK_END);
    const long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *rom = n > 0 && n < 16 * 1024 * 1024 ? (uint8_t *)malloc((size_t)n) : NULL;
    if (!rom || fread(rom, 1, (size_t)n, f) != (size_t)n) { fclose(f); free(rom); snprintf(err, errcap, "The ROM could not be read."); return NULL; }
    fclose(f);
    size_t skip = n % 1024 == 512 ? 512 : 0;
    char want[16];
    snprintf(want, sizeof want, "%08x", (unsigned)crc32_of(rom + skip, (size_t)n - skip));
    if (SNESRECOMP_ROM_EXPECTED_CRC32[0] && strcmp(want, SNESRECOMP_ROM_EXPECTED_CRC32)) {
        free(rom);
        snprintf(err, errcap, "This is not the Breath of Fire (USA) ROM (CRC32 %s, expected %s).", want, SNESRECOMP_ROM_EXPECTED_CRC32);
        return NULL;
    }
    *size = (size_t)n;
    return rom;
}

/* stdin commands for --jukebox, read on their own thread. */
static volatile int s_cmd_ready, s_stdin_eof;
static char s_cmd_line[256];

#ifdef _WIN32
static DWORD WINAPI stdin_thread(LPVOID ud)
#else
static void *stdin_thread(void *ud)
#endif
{
    (void)ud;
    char line[256];
    while (fgets(line, sizeof line, stdin)) {
        while (s_cmd_ready) {
#ifdef _WIN32
            Sleep(1);
#else
            struct timespec ts = { 0, 1000000 }; nanosleep(&ts, NULL);
#endif
        }
        snprintf(s_cmd_line, sizeof s_cmd_line, "%s", line);
        s_cmd_ready = 1;
    }
    s_stdin_eof = 1;
    return 0;
}

static void start_stdin_thread(void)
{
#ifdef _WIN32
    HANDLE h = CreateThread(NULL, 0, stdin_thread, NULL, 0, NULL);
    if (h) CloseHandle(h);
#else
    pthread_t t;
    if (!pthread_create(&t, NULL, stdin_thread, NULL)) pthread_detach(t);
#endif
}

#include <stdarg.h>
static void event_line(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    fflush(stderr);
}

/* Linear resampler from the chip's 32000 to the asked rate (a copy at 32000). */
typedef struct Out { int rate; double phase; int16_t prev[2]; int have_prev; uint64_t frames; } Out;

static int write_pcm(Out *o, const int16_t *in, int n)
{
    int16_t buf[2 * 2048];
    if (o->rate == 32000) {
        o->frames += (uint64_t)n;
        return fwrite(in, 4, (size_t)n, stdout) == (size_t)n ? 0 : -1;
    }
    const double step = 32000.0 / o->rate;
    int m = 0;
    for (int i = 0; i < n; ++i) {
        const int16_t *a = o->have_prev ? o->prev : &in[2 * i];
        const int16_t *b = &in[2 * i];
        while (o->phase < 1.0) {
            for (int c = 0; c < 2; ++c) buf[2 * m + c] = (int16_t)(a[c] + (b[c] - a[c]) * o->phase);
            if (++m == 2048) { if (fwrite(buf, 4, (size_t)m, stdout) != (size_t)m) return -1; o->frames += (uint64_t)m; m = 0; }
            o->phase += step;
        }
        o->phase -= 1.0;
        o->prev[0] = b[0]; o->prev[1] = b[1]; o->have_prev = 1;
    }
    o->frames += (uint64_t)m;
    return m && fwrite(buf, 4, (size_t)m, stdout) != (size_t)m ? -1 : 0;
}

static int valid_track(int t) { return t >= kFirstSong && t <= kLastSong && BofJbSongName(t) != NULL; }

/* One track's lifetime in the --jukebox stream. */
typedef struct Play { int track, fading, ended; uint64_t fade_at, silent_run; int last_loops; } Play;

enum { kFadeSamples = 64000, kRateNative = 32000 };

static int jukebox_mode(int argc, char **argv)
{
    const char *rom_arg = NULL, *what = NULL;
    int loops = 0, rate = kRateNative;
    double seconds = 0;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--jukebox")) { if (i + 1 < argc && argv[i + 1][0] != '-') what = argv[++i]; }
        else if (!strcmp(argv[i], "--rom") && i + 1 < argc) rom_arg = argv[++i];
        else if (!strcmp(argv[i], "--loops") && i + 1 < argc) loops = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--seconds") && i + 1 < argc) seconds = atof(argv[++i]);
        else if (!strcmp(argv[i], "--rate") && i + 1 < argc) rate = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--data-dir") && i + 1 < argc) snesrecomp_set_data_dir(argv[++i]);
        else if (argv[i][0] != '-' && (strstr(argv[i], ".sfc") || strstr(argv[i], ".smc") || strstr(argv[i], ".SFC") || strstr(argv[i], ".SMC"))) rom_arg = argv[i];
    }
    if (what && !strcmp(what, "list")) {                          /* the track list, one JSON object a line */
        for (int t = kFirstSong; t <= kLastSong; ++t)
            if (valid_track(t) && BofJbSongName(t))
                printf("{\"track\":%d,\"name\":\"%s\",\"once\":%s}\n", t, BofJbSongName(t), BofJbIsJingle(t) ? "true" : "false");
        return 0;
    }
#ifdef _WIN32
    _setmode(_fileno(stdout), _O_BINARY);
    _setmode(_fileno(stdin), _O_BINARY);
#endif
    char err[256];
    size_t size = 0;
    uint8_t *rom = load_rom(rom_arg, &size, err, sizeof err);
    if (!rom) { fprintf(stderr, "%s\n", err); return 2; }
    BofJb *jb = BofJbCreate(rom, size, err, sizeof err);
    free(rom);
    if (!jb) { fprintf(stderr, "%s\n", err); return 2; }

    const int all = what && !strcmp(what, "all");
    const int finite = what != NULL;                                   /* a track named: play it and exit */
    int queue[64], queued = 0, next = 0;
    if (all) { for (int s = kFirstSong; s <= kLastSong; ++s) if (valid_track(s) && BofJbSongName(s)) queue[queued++] = s; }
    else if (what) {
        const int t = atoi(what);
        if (!valid_track(t)) { fprintf(stderr, "no track %s (tracks are 16-68; --jukebox list shows them)\n", what); BofJbFree(jb); return 1; }
        queue[queued++] = t;
    }
    if (finite && loops <= 0 && seconds <= 0) loops = 2;
    if (!finite) start_stdin_thread();

    Out out = { rate, 0, {0, 0}, 0, 0 };
    Play play = { 0 };
    int16_t pcm[2 * 512];
    int rc = 0, quit = 0;
    for (;;) {
        if (s_cmd_ready) {
            char verb[32] = ""; int value = 0;
            const int got = sscanf(s_cmd_line, "%31s %d", verb, &value);
            s_cmd_ready = 0;
            if (got >= 1 && !strcmp(verb, "quit")) quit = 1;
            else if (got == 2 && !strcmp(verb, "rate") && value >= 8000 && value <= 192000) { out.rate = value; out.phase = 0; out.have_prev = 0; }
            else if (got == 2 && !strcmp(verb, "play") && valid_track(value)) { queue[0] = value; queued = 1; next = 0; play.track = 0; }
            else if (got >= 1 && !strcmp(verb, "stop")) { BofJbCommand(jb, 0xF2, 0); play.track = 0; }
            else if (got == 2 && !strcmp(verb, "sfx") && value > 0 && value < 0xF0) BofJbCommand(jb, (uint8_t)value, 0);
            else fprintf(stderr, "unknown command: %s", s_cmd_line);
        }
        if (quit || (s_stdin_eof && !s_cmd_ready && !finite)) break;
        if (!play.track && next < queued) {
            memset(&play, 0, sizeof play);
            play.track = queue[next++];
            if (BofJbPlaySong(jb, play.track)) { fprintf(stderr, "track %d did not start\n", play.track); rc = 3; break; }
        }
        if (!play.track && finite && next >= queued) break;
        BofJbRender(jb, pcm, 512);
        if (play.track) {
            const uint64_t pos = BofJbPosition(jb);
            const int l = BofJbLoops(jb);
            if (l != play.last_loops) { play.last_loops = l; event_line("{\"loop\":%d,\"n\":%d}", play.track, l); }
            /* A jingle ends when every voice has been silent for 0.25 s. */
            if (BofJbIsJingle(play.track)) {
                play.silent_run = BofJbSilent(jb) ? play.silent_run + 512 : 0;
                if (pos > 16000 && play.silent_run >= 8000) play.ended = 1;
            }
            if (!play.fading && finite && !BofJbIsJingle(play.track) &&
                ((loops > 0 && l >= loops) || (seconds > 0 && pos >= (uint64_t)(seconds * kRateNative)))) {
                play.fading = 1; play.fade_at = pos - 512;   /* the fade starts with this block */
            }
            if (finite && BofJbIsJingle(play.track) && seconds > 0 && pos >= (uint64_t)(seconds * kRateNative)) play.ended = 1;
            if (play.fading) {
                for (int i = 0; i < 512; ++i) {
                    const double done = (double)(pos - 512 + (uint64_t)i - play.fade_at) / kFadeSamples;
                    const double g = done >= 1 ? 0 : 1 - done;
                    pcm[2 * i] = (int16_t)(pcm[2 * i] * g); pcm[2 * i + 1] = (int16_t)(pcm[2 * i + 1] * g);
                }
                if (pos - play.fade_at >= kFadeSamples) play.ended = 1;
            }
        }
        if (write_pcm(&out, pcm, 512)) break;                       /* the reader went away */
        if (play.track && play.ended) {
            event_line("{\"ended\":%d}", play.track);
            BofJbCommand(jb, 0xF2, 0);
            play.track = 0;
            if (!finite) break;                                         /* the launcher: one process per track */
        }
    }
    fflush(stdout);
    BofJbFree(jb);
    return rc;
}

/* --render-ui-sounds <dir>: the game's own menu sounds as 44.1 kHz WAVs for the launcher. */
static int write_wav(const char *path, const int16_t *pcm, int frames, int rate)
{
    char tmp[1100];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) return -1;
    const uint32_t data = (uint32_t)frames * 4;
    uint8_t h[44];
    memcpy(h, "RIFF", 4); const uint32_t riff = 36 + data; memcpy(h + 4, &riff, 4); memcpy(h + 8, "WAVEfmt ", 8);
    const uint32_t fmt_len = 16, byte_rate = (uint32_t)rate * 4; const uint16_t pcm_fmt = 1, ch = 2, align = 4, bits = 16;
    memcpy(h + 16, &fmt_len, 4); memcpy(h + 20, &pcm_fmt, 2); memcpy(h + 22, &ch, 2); memcpy(h + 24, &rate, 4);
    memcpy(h + 28, &byte_rate, 4); memcpy(h + 32, &align, 2); memcpy(h + 34, &bits, 2); memcpy(h + 36, "data", 4); memcpy(h + 40, &data, 4);
    const int ok = fwrite(h, 1, 44, f) == 44 && fwrite(pcm, 4, (size_t)frames, f) == (size_t)frames;
    if (fclose(f) || !ok) { remove(tmp); return -1; }
    remove(path);
    return rename(tmp, path);
}

static int render_ui_sounds(int argc, char **argv)
{
    const char *dir = NULL, *rom_arg = NULL;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--render-ui-sounds") && i + 1 < argc) dir = argv[++i];
        else if (!strcmp(argv[i], "--rom") && i + 1 < argc) rom_arg = argv[++i];
        else if (!strcmp(argv[i], "--data-dir") && i + 1 < argc) snesrecomp_set_data_dir(argv[++i]);
    }
    if (!dir) { fprintf(stderr, "--render-ui-sounds wants a folder\n"); return 1; }
    char err[256];
    size_t size = 0;
    uint8_t *rom = load_rom(rom_arg, &size, err, sizeof err);
    if (!rom) { fprintf(stderr, "%s\n", err); return 2; }
    BofJb *jb = BofJbCreate(rom, size, err, sizeof err);
    free(rom);
    if (!jb) { fprintf(stderr, "%s\n", err); return 2; }
    static const struct { uint8_t id; const char *file; } kSounds[] = { { 0x01, "move.wav" }, { 0x02, "accept.wav" }, { 0x03, "back.wav" } };
    enum { kMax = 32000, kOut = 44100 };
    int16_t *pcm = (int16_t *)malloc(sizeof(int16_t) * 2 * kMax), *res = (int16_t *)malloc(sizeof(int16_t) * 2 * (kMax * 2));
    int rc = 0;
    for (unsigned s = 0; s < sizeof kSounds / sizeof *kSounds && pcm && res; ++s) {
        int16_t scratch[2 * 640];
        BofJbRender(jb, scratch, 640);                                /* 20 ms of quiet between sounds */
        BofJbCommand(jb, kSounds[s].id, 0);
        int n = 0, start = -1, quiet = 0;
        while (n < kMax) {
            BofJbRender(jb, pcm + 2 * n, 64);
            for (int i = n; i < n + 64; ++i) if (start < 0 && (pcm[2 * i] || pcm[2 * i + 1])) start = i;
            n += 64;
            quiet = BofJbSilent(jb) ? quiet + 64 : 0;
            if (start >= 0 && quiet >= 640) break;                    /* every voice quiet for 20 ms */
        }
        if (start < 0) { fprintf(stderr, "sound $%02X made no sound\n", kSounds[s].id); rc = 3; continue; }
        /* Trim to the sound, fade the last 10 ms, resample 32000 -> 44100 (linear). */
        int len = n - start;
        const int16_t *src = pcm + 2 * start;
        const int out_len = (int)((int64_t)len * kOut / 32000);
        for (int i = 0; i < out_len; ++i) {
            const double at = (double)i * 32000 / kOut;
            const int a = (int)at; const double t = at - a; const int b = a + 1 < len ? a + 1 : a;
            const int fade_from = out_len - kOut / 100;
            const double g = i > fade_from ? (double)(out_len - i) / (kOut / 100) : 1.0;
            for (int c = 0; c < 2; ++c) res[2 * i + c] = (int16_t)((src[2 * a + c] + (src[2 * b + c] - src[2 * a + c]) * t) * g);
        }
        char path[1100];
        snprintf(path, sizeof path, "%s/%s", dir, kSounds[s].file);
        if (write_wav(path, res, out_len, kOut)) { fprintf(stderr, "cannot write %s\n", path); rc = 4; }
        else fprintf(stderr, "wrote %s (%.0f ms)\n", path, out_len * 1000.0 / kOut);
    }
    free(pcm); free(res);
    BofJbFree(jb);
    return rc;
}

int BofJukeboxMain(int argc, char **argv)
{
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--jukebox")) return jukebox_mode(argc, argv);
        if (!strcmp(argv[i], "--render-ui-sounds")) return render_ui_sounds(argc, argv);
    }
    return -1;
}

/* ==== the Esc menu's Jukebox page =============================================================================== */
/*
 * The game is frozen while the menu is open and its own sound chip is never touched: the songs play on the private
 * chip through a host stream (mod_audio.h), which the host keeps audible over the frozen game while
 * BofJukeboxMenuAudio() says so. Leaving the page stops the stream; the game's sound resumes where it was.
 *
 * Threads: the stream's pull runs on the audio thread with the APU lock held. Everything else here runs on the main
 * thread and takes the same lock (RtlApuLock) around anything that touches the private chip.
 */
#include "common_rtl.h"
#include "mod_audio.h"
#include "snes_settings_menu.h"

enum { kModeInOrder, kModeRepeat, kModeShuffle };
enum { kMenuLoops = 2, kMenuRate = 32040 };            /* the rate the host plays the game's own chip at */

static uint8_t *s_rom;
static size_t s_rom_size;
static BofJb *s_jb;
static SNESModAudioStream s_stream;
static int s_mode = kModeInOrder;
static int s_song;                                     /* playing on the page; 0 = none */
static volatile int s_done;                            /* set by pull: the song has ended (or faded out) */
static int s_fading; static uint64_t s_fade_at, s_silent_run;
static char s_labels[kLastSong - kFirstSong + 1][64];
static uint8_t s_order[kLastSong - kFirstSong + 1];
static int s_order_count;
static uint32_t s_shuffle_seed = 0x9E3779B9u;
static uint64_t s_pulled;

void BofJukeboxOnRomLoaded(const uint8_t *rom, size_t size)
{
    free(s_rom);
    s_rom = (uint8_t *)malloc(size);
    s_rom_size = s_rom ? size : 0;
    if (s_rom) memcpy(s_rom, rom, size);
}

static int jb_pull(void *ud, int16_t *dst, int max_frames)
{
    (void)ud;
    if (!s_jb || !s_song || s_done) { memset(dst, 0, sizeof(int16_t) * 2 * (size_t)max_frames); return max_frames; }
    BofJbRender(s_jb, dst, max_frames);
    s_pulled += (uint64_t)max_frames;
    const uint64_t pos = BofJbPosition(s_jb);
    if (BofJbIsJingle(s_song)) {
        s_silent_run = BofJbSilent(s_jb) ? s_silent_run + (uint64_t)max_frames : 0;
        if (pos > 16000 && s_silent_run >= 8000) s_done = 1;
    } else if (!s_fading && s_mode != kModeRepeat && BofJbLoops(s_jb) >= kMenuLoops) {
        s_fading = 1; s_fade_at = pos - (uint64_t)max_frames;   /* the fade starts with this block */
    }
    if (s_fading) {
        for (int i = 0; i < max_frames; ++i) {
            const double done = (double)(pos - (uint64_t)max_frames + (uint64_t)i - s_fade_at) / kFadeSamples;
            const double g = done >= 1 ? 0 : 1 - done;
            dst[2 * i] = (int16_t)(dst[2 * i] * g); dst[2 * i + 1] = (int16_t)(dst[2 * i + 1] * g);
        }
        if (pos - s_fade_at >= kFadeSamples) s_done = 1;
    }
    return max_frames;
}

static void mark_playing(void)
{
    for (int s = kFirstSong; s <= kLastSong; ++s) {
        const char *name = BofJbSongName(s);
        if (name) snprintf(s_labels[s - kFirstSong], sizeof s_labels[0], "%s%s", s == s_song ? "> " : "  ", name);
    }
}

static void stop_song(void)
{
    if (s_stream) {
        const uint32_t under = snes_mod_audio_stream_underruns(s_stream);
        snes_mod_audio_stop_stream(s_stream);
        fprintf(stderr, "[jukebox] stopped: %.1f s played, %u underrun frames\n", s_pulled / (double)kMenuRate, (unsigned)under);
        s_stream = SNES_MOD_AUDIO_STREAM_INVALID;
    }
    s_song = 0;
    mark_playing();
}

static void start_song(int song)
{
    char err[160];
    RtlApuLock();
    if (!s_jb && s_rom) s_jb = BofJbCreate(s_rom, s_rom_size, err, sizeof err);
    int ok = s_jb && !BofJbPlaySong(s_jb, song);
    s_song = ok ? song : 0;
    s_done = 0; s_fading = 0; s_silent_run = 0; s_pulled = 0;
    RtlApuUnlock();
    if (!ok) { fprintf(stderr, "[jukebox] song $%02X did not start%s%s\n", song, s_jb ? "" : ": ", s_jb ? "" : err); stop_song(); return; }
    if (!s_stream) s_stream = snes_mod_audio_play_stream(jb_pull, NULL, kMenuRate, 2, 100);
    fprintf(stderr, "[jukebox] song $%02X: %s\n", song, BofJbSongName(song));
    mark_playing();
}

static int next_song(int after)
{
    int at = 0;
    for (int i = 0; i < s_order_count; ++i) if (s_order[i] == after) at = i;
    if (s_mode == kModeRepeat) return after;
    if (s_mode == kModeShuffle) {
        s_shuffle_seed = s_shuffle_seed * 1664525u + 1013904223u;
        int pick = (int)((s_shuffle_seed >> 8) % (uint32_t)(s_order_count - 1));
        if (pick >= at) pick++;                         /* never the same song twice in a row */
        return s_order[pick];
    }
    return s_order[(at + 1) % s_order_count];
}

/* The host asks on every menu pump: also the moment to move on to the next song. */
static int s_jb_page = -1;

/* Asked on every pump of the settings menu, so the MARK key is checked here too (src/bof_playtest.c). */
int BofJukeboxMenuAudio(void)
{
    if (snes_settings_menu_is_open()) BofPlaytestPanelPump(snes_settings_menu_page() == s_jb_page ? "jukebox" : "settings menu");
    if (s_song && s_done && snes_settings_menu_is_open()) start_song(next_song(s_song));
    return s_stream != SNES_MOD_AUDIO_STREAM_INVALID;
}

static void play_action(void *ud) { start_song((int)(intptr_t)ud); }
static void stop_action(void *ud) { (void)ud; stop_song(); }
static void page_left(void *ud) { (void)ud; stop_song(); }
static int mode_get(void *ud) { (void)ud; return s_mode; }
static void mode_set(void *ud, int v) { (void)ud; s_mode = v; }
static void now_text(void *ud, int v, char *out, size_t cap)
{
    (void)ud; (void)v;
    if (!s_song) { snprintf(out, cap, "NOTHING"); return; }
    const unsigned sec = (unsigned)(BofJbPosition(s_jb) / 32000);
    snprintf(out, cap, "%u:%02u", sec / 60, sec % 60);
}
static void now_name(void *ud, int v, char *out, size_t cap)
{
    (void)ud; (void)v;
    snprintf(out, cap, "%s", s_song ? BofJbSongName(s_song) : "");
}

void BofJukeboxOnMachineReady(void)
{
    s_order_count = 0;
    for (int s = kFirstSong; s <= kLastSong; ++s) if (BofJbSongName(s)) s_order[s_order_count++] = (uint8_t)s;
    mark_playing();
    if (!s_rom || !s_order_count) return;

    const int page = snes_settings_menu_new_page();
    s_jb_page = page;
    SnesSettingItem it;
    memset(&it, 0, sizeof it);
    it.kind = kSnesSetting_Page; it.label = "JUKEBOX"; it.target = page; it.page_left = page_left;
    it.help = "Play any of the game's songs on a second sound chip. The game stays paused and hears nothing.";
    snes_settings_menu_add(&it);

    memset(&it, 0, sizeof it);
    it.kind = kSnesSetting_Info; it.label = "NOW PLAYING"; it.value_text = now_text; it.page = page;
    snes_settings_menu_add(&it);
    memset(&it, 0, sizeof it);
    it.kind = kSnesSetting_Info; it.label = ""; it.value_text = now_name; it.indent = 1; it.page = page;
    snes_settings_menu_add(&it);

    static const char *const kModes[] = { "IN ORDER", "REPEAT ONE", "SHUFFLE" };
    memset(&it, 0, sizeof it);
    it.kind = kSnesSetting_Choice; it.label = "AFTER A SONG"; it.choices = kModes; it.count = 3;
    it.get = mode_get; it.set = mode_set; it.page = page;
    it.help = "In order and shuffle play each song twice through, then fade to the next. Repeat one keeps it going.";
    snes_settings_menu_add(&it);

    memset(&it, 0, sizeof it);
    it.kind = kSnesSetting_Action; it.label = "STOP"; it.action = stop_action; it.page = page;
    snes_settings_menu_add(&it);

    memset(&it, 0, sizeof it);
    it.kind = kSnesSetting_Header; it.label = "SONGS"; it.page = page;
    snes_settings_menu_add(&it);
    for (int i = 0; i < s_order_count; ++i) {
        const int s = s_order[i];
        memset(&it, 0, sizeof it);
        it.kind = kSnesSetting_Action; it.label = s_labels[s - kFirstSong]; it.action = play_action;
        it.ud = (void *)(intptr_t)s; it.page = page;
        it.help = "A plays this song. B goes back; leaving the page stops the music.";
        snes_settings_menu_add(&it);
    }
}
