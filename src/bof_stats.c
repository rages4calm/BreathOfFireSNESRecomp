/* Lifetime stats (M10), and the battle/field observer the speedrun timer and the Field Guide read.
 *
 * What is counted, and where it comes from (docs/research/design-battle.md; addresses checked by disassembly
 * and headless runs):
 *   battle start/end  $0088 bit 7 rises when a battle starts and falls when it ends. At the falling edge:
 *                     won = no enemy standing ($0F27 low nibble 0); wiped = every active party battler has
 *                     +$49 bit 7; otherwise fled. $0FB0 EXP and $0FB2 gold are final there (after bof_assist).
 *   story battles     $94:EC40 (battle start), A = bg << 8 | script, script 0 = random.
 *   enemies           $84:C16D, the one enemy-defeated handler (D = the battler, id at +$0E); seen at the
 *                     loader's store $84:8188 (A = id).
 *   hits              $0F14 = damage waiting to drain into the target's HP. A rise is a new hit; the battler
 *                     whose HP (+$4E) falls in the next frames is the target (enemies are $1580 + n*$80).
 *                     A battler whose HP rises instead was healed: not a hit.
 *   KOs               a party battler's +$49 bit 7 rising.
 *   fish              $87:85FB adds the catch (item in $00) with JSL $94:EA6C; carry clear after = caught.
 *   steps             $87:9E1B, the D-pad step start (hook owned by src/bof_run.c, which calls us).
 *   play time         emulated frames with a game in WRAM ("CAPCOM!!" at $7E:5002), real frames only.
 *
 * Per save: the game keeps three SRAM slots ($80:FC5C copies slot A into the game block $7E:5000, $80:FC8E
 * copies it back, $80:F6E6 clears it on the way to the title; the slot in play is $7E:FFFC). The stats shown for "this
 * save" are the ones stored with that slot when it was loaded, plus everything since. An in-game save stores
 * them with the slot, so reloading an older save brings back that save's numbers, like its gold. The global
 * totals count everything ever played and never go back. Nothing is written to SRAM.
 *
 * Save states, rewind and reset move WRAM under us. The host reports every load (on_state_loaded) and the console
 * reset is an on_reset with the frame counter back at 0; on either the observer re-reads the battle state without
 * counting anything (no phantom hits, kills or battle ends), counting goes on, and if the state is of another save
 * slot the stats switch to that slot's saved ones. The engine runs a mod_hook once per execution, so the hooks
 * count every call.
 *
 * File: save.stats beside the battery save in use (saves/, or the folder of a translation, a randomizer seed or an
 * Archipelago room, whose slots are other games), key=value text,
 * written to a temporary file and renamed, the previous one kept as .bak. Written at every battle end, every
 * in-game save, every minute of play and at exit. */
#include "bof_stats.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <direct.h>
#else
#include <sys/stat.h>
#endif

#include "common_rtl.h"
#include "host_paths.h"
#include "snes_settings_menu.h"
#include "desktop/host_api.h"
#include "bof_assist.h"
#include "bof_lang.h"

enum {
    kHookLoad = 0x80FC5Cu, kHookSave = 0x80FC8Eu, kHookNew = 0x80F6E6u, kHookSeen = 0x848188u,
    kHookDefeat = 0x84C16Du, kHookBattle = 0x94EC40u, kHookFishTry = 0x8785FBu, kHookFishDone = 0x8785FFu,
};
enum { kPartyBase = 0x1000, kEnemyBase = 0x1580, kStride = 0x80, kPartySlots = 11, kEnemySlots = 8,
       kBattlers = kPartySlots + kEnemySlots, kFileVersion = 1, kWriteEveryFrames = 3600 };

typedef struct Record {
    uint32_t v[kBofStat_Count];
    uint32_t kills[kBofStatsEnemyIds];
    uint32_t seen[kBofStatsEnemyIds];
    uint32_t fish[kBofStatsFishKinds];
} Record;

static const char *const kKeys[kBofStat_Count] = {
    "battles", "battles_story", "won", "fled", "wiped", "enemies", "biggest_hit", "biggest_taken", "kos",
    "fish", "steps", "gold", "exp", "frames", "assisted_battles",
};

static Record s_global, s_session, s_live;      /* live = the save in play */
static Record s_slot[kBofStatsSlots];           /* as stored with each SRAM slot */
static int s_slot_present[kBofStatsSlots];
static int s_cur_slot = -1;
static int s_title, s_title_named;              /* on the title after a boot; a name was entered there */
static int s_enabled = 1;
static int s_log;                               /* BOF_STATS_LOG: one stderr line per event (tests) */
static int s_dirty;
static uint32_t s_since_write;

/* Observer state. */
static int s_synced;                            /* the previous-frame values below are valid */
static int s_in_battle, s_battle_tracked;
static int s_pending_script = -1, s_pending_bg;
static int s_battle_script, s_battle_bg;
static uint16_t s_prev_0f14;
static int s_wipe_seen;                         /* every party battler was down at some frame */
static uint16_t s_prev_hp[kBattlers];
static uint8_t s_prev_dead[kBattlers];
static int s_hit_value, s_hit_age;              /* a hit waiting for its target; age < 0: none */
static unsigned s_prev_map;
static int s_fish_item = -1;
static uint8_t s_seen_battle[kBofStatsEnemyIds];   /* the loader runs twice per enemy: count each id once a battle */

static uint64_t s_loads_seen;                  /* RtlStateLoadCount() as of the last load handled */
static int s_frames_since_jump;

static BofEventListener s_listeners[8];

/* ---------------------------------------------------------------- helpers */

static uint16_t rd16(unsigned a) { return (uint16_t)(g_ram[a] | g_ram[a + 1] << 8); }
/* Party battlers are in play with +$00 = 3 (other values there are not party members); an enemy slot is in
 * play with any non-zero value (1 while it appears, 3 after). */
static unsigned battler(int i) { return i < kPartySlots ? kPartyBase + i * kStride : kEnemyBase + (i - kPartySlots) * kStride; }
static int active(int i) { const uint8_t a = g_ram[battler(i)]; return i < kPartySlots ? a == 3 : a != 0; }
static int live(void) { return snesrecomp_host_frame_is_live(); }

int BofStatsInGame(void) { return memcmp(&g_ram[0x5002], "CAPCOM!!", 8) == 0; }

static int wram_slot(void) { const int s = g_ram[0x1FFFC]; return s < kBofStatsSlots ? s : -1; }

static void emit(BofEventKind kind, int a, int b, int c)
{
    BofEvent ev = { kind, a, b, c, (uint32_t)snes_frame_counter };
    for (int i = 0; i < 8; i++) if (s_listeners[i]) s_listeners[i](&ev);
}

void BofStatsListen(BofEventListener fn)
{
    for (int i = 0; i < 8; i++) if (!s_listeners[i] || s_listeners[i] == fn) { s_listeners[i] = fn; return; }
}

static void add(BofStatId id, uint32_t n)
{
    s_global.v[id] += n; s_session.v[id] += n; s_live.v[id] += n; s_dirty = 1;
}
static void record_max(BofStatId id, uint32_t n)
{
    Record *r[3] = { &s_global, &s_session, &s_live };
    for (int i = 0; i < 3; i++) if (n > r[i]->v[id]) { r[i]->v[id] = n; s_dirty = 1; }
}

static Record *scope_record(BofStatScope scope)
{
    return scope == kBofScope_Global ? &s_global : scope == kBofScope_Session ? &s_session : &s_live;
}

uint32_t BofStatsGet(BofStatScope scope, BofStatId id) { return id < kBofStat_Count ? scope_record(scope)->v[id] : 0; }
uint32_t BofStatsEnemyKills(BofStatScope scope, int id) { return id >= 0 && id < kBofStatsEnemyIds ? scope_record(scope)->kills[id] : 0; }
uint32_t BofStatsEnemySeenCount(BofStatScope scope, int id) { return id >= 0 && id < kBofStatsEnemyIds ? scope_record(scope)->seen[id] : 0; }
uint32_t BofStatsFishKind(BofStatScope scope, int k) { return k >= 0 && k < kBofStatsFishKinds ? scope_record(scope)->fish[k] : 0; }
uint32_t BofStatsSlotGet(int slot, BofStatId id) { return slot >= 0 && slot < kBofStatsSlots && id < kBofStat_Count ? s_slot[slot].v[id] : 0; }
const char *BofStatsKey(BofStatId id) { return id < kBofStat_Count ? kKeys[id] : "?"; }
int BofStatsSlot(void) { return BofStatsInGame() ? s_cur_slot : -1; }

void BofStatsFormatTime(uint32_t frames, char *out, size_t cap)
{
    const unsigned long s = (unsigned long)(frames / 60.0988);
    snprintf(out, cap, "%lu:%02lu:%02lu", s / 3600, s / 60 % 60, s % 60);
}

/* ---------------------------------------------------------------- file */

static int stats_path(char *out, size_t cap)
{
    char leaf[1024];
    RtlSramFilePath(leaf, sizeof leaf);   /* saves/save.srm, or the one of the translation, the seed or the room */
    char *name = strrchr(leaf, '/');
    if (!name || (size_t)(name - leaf) + sizeof "/save.stats" > sizeof leaf) return 0;
    strcpy(name, "/save.stats");
    return snesrecomp_exe_dir_path(leaf, out, cap);
}

static void write_record(FILE *f, const char *section, const Record *r)
{
    fprintf(f, "\n[%s]\n", section);
    for (int i = 0; i < kBofStat_Count; i++) fprintf(f, "%s=%u\n", kKeys[i], r->v[i]);
    char t[32];
    BofStatsFormatTime(r->v[kBofStat_Frames], t, sizeof t);
    fprintf(f, "play_time=%s\n", t);   /* readable only; frames is the value */
    for (int i = 0; i < kBofStatsEnemyIds; i++) if (r->kills[i]) fprintf(f, "kills.%02X=%u\n", i, r->kills[i]);
    for (int i = 0; i < kBofStatsEnemyIds; i++) if (r->seen[i]) fprintf(f, "seen.%02X=%u\n", i, r->seen[i]);
    for (int i = 0; i < kBofStatsFishKinds; i++) if (r->fish[i]) fprintf(f, "fish.%d=%u\n", i, r->fish[i]);
}

static void make_dirs(const char *path)
{
    char d[1024];
    snprintf(d, sizeof d, "%s", path);
    for (char *p = d + 1; *p; p++) {
        if (*p != '/' && *p != '\\') continue;
        const char c = *p; *p = 0;
#ifdef _WIN32
        _mkdir(d);
#else
        mkdir(d, 0755);
#endif
        *p = c;
    }
}

static int replace_file(const char *from, const char *to)
{
#ifdef _WIN32
    return MoveFileExA(from, to, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
    return rename(from, to) == 0;
#endif
}

static void stats_write(void)
{
    char path[1024], tmp[1100], bak[1100];
    if (!s_enabled || !stats_path(path, sizeof path)) return;
    make_dirs(path);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    snprintf(bak, sizeof bak, "%s.bak", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) { fprintf(stderr, "[stats] cannot write %s\n", tmp); return; }
    fprintf(f, "# Breath of Fire lifetime stats. [global] counts everything played; [slotN] is what is stored\n"
               "# with save slot N as of its last in-game save. Play time = frames / 60.0988.\n"
               "version=%d\n", kFileVersion);
    write_record(f, "global", &s_global);
    for (int i = 0; i < kBofStatsSlots; i++) {
        if (!s_slot_present[i]) continue;
        char sec[16];
        snprintf(sec, sizeof sec, "slot%d", i + 1);
        write_record(f, sec, &s_slot[i]);
    }
    fprintf(f, "\n[end]\n");
    const int ok = fflush(f) == 0 && !ferror(f);
    fclose(f);
    if (!ok) { remove(tmp); fprintf(stderr, "[stats] write failed: %s\n", tmp); return; }
    FILE *old = fopen(path, "rb");
    if (old) { fclose(old); replace_file(path, bak); }
    if (!replace_file(tmp, path)) fprintf(stderr, "[stats] cannot replace %s\n", path);
    s_dirty = 0;
    s_since_write = 0;
}

static int stats_read_file(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    Record global, slot[kBofStatsSlots];
    int present[kBofStatsSlots] = { 0 }, complete = 0, version = 0;
    memset(&global, 0, sizeof global);
    memset(slot, 0, sizeof slot);
    Record *cur = NULL;
    char line[256];
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (line[0] == '#' || !line[0]) continue;
        if (line[0] == '[') {
            int n;
            if (!strcmp(line, "[global]")) cur = &global;
            else if (sscanf(line, "[slot%d]", &n) == 1 && n >= 1 && n <= kBofStatsSlots) { cur = &slot[n - 1]; present[n - 1] = 1; }
            else if (!strcmp(line, "[end]")) { complete = 1; cur = NULL; }
            else cur = NULL;
            continue;
        }
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        const char *key = line;
        const unsigned long val = strtoul(eq + 1, NULL, 10);
        if (!strcmp(key, "version")) { version = (int)val; continue; }
        if (!cur) continue;
        unsigned id;
        if (sscanf(key, "kills.%x", &id) == 1 && id < kBofStatsEnemyIds) { cur->kills[id] = (uint32_t)val; continue; }
        if (sscanf(key, "seen.%x", &id) == 1 && id < kBofStatsEnemyIds) { cur->seen[id] = (uint32_t)val; continue; }
        if (sscanf(key, "fish.%u", &id) == 1 && id < kBofStatsFishKinds) { cur->fish[id] = (uint32_t)val; continue; }
        for (int i = 0; i < kBofStat_Count; i++) if (!strcmp(key, kKeys[i])) cur->v[i] = (uint32_t)val;
    }
    fclose(f);
    if (!complete || version != kFileVersion) return 0;   /* torn or foreign: try the backup */
    s_global = global;
    memcpy(s_slot, slot, sizeof slot);
    memcpy(s_slot_present, present, sizeof present);
    return 1;
}

static void stats_read(void)
{
    char path[1024], bak[1100];
    if (!stats_path(path, sizeof path)) return;
    snprintf(bak, sizeof bak, "%s.bak", path);
    if (stats_read_file(path)) return;
    if (stats_read_file(bak)) { fprintf(stderr, "[stats] %s unreadable; using the backup\n", path); return; }
}

/* ---------------------------------------------------------------- slots */

static void use_slot(int slot)
{
    s_cur_slot = slot;
    if (slot >= 0) s_live = s_slot[slot];
    else memset(&s_live, 0, sizeof s_live);
}

uint32 BofStatsSlotLoad(CpuState *cpu, uint32 pc24)
{
    (void)pc24;
    if (!live()) return 0;
    const int slot = cpu->A & 0xFF;
    if (slot < kBofStatsSlots) {
        use_slot(slot);
        if (s_title && s_title_named) memset(&s_live, 0, sizeof s_live);   /* a new game in this slot */
    }
    if (s_log) fprintf(stderr, "[stats] slot %d loaded at frame %d\n", slot + 1, snes_frame_counter);
    emit(kBofEv_SlotLoaded, slot, 0, 0);
    return 0;
}

uint32 BofStatsSlotSave(CpuState *cpu, uint32 pc24)
{
    (void)pc24;
    if (!live()) return 0;
    const int slot = cpu->A & 0xFF;
    if (slot < kBofStatsSlots) {
        s_cur_slot = slot;
        if (s_title && s_title_named) memset(&s_live, 0, sizeof s_live);   /* a new game's first save */
        s_slot[slot] = s_live;
        s_slot_present[slot] = 1;
        stats_write();
    }
    if (s_log) fprintf(stderr, "[stats] slot %d saved at frame %d\n", slot + 1, snes_frame_counter);
    emit(kBofEv_SlotSaved, slot, 0, 0);
    return 0;
}

/* $80:F6E6 clears the game block on the way to the title (power-on and reset, checked headless: it is not the
 * New Game choice). From here until play begins we are on the title: a name entered there
 * ($011F = 3) means a new game, whose slot then starts with empty stats even if it held an older save. */
uint32 BofStatsNewGame(CpuState *cpu, uint32 pc24)
{
    (void)cpu; (void)pc24;
    if (!live()) return 0;
    s_title = 1;
    s_title_named = 0;
    use_slot(-1);
    if (s_log) fprintf(stderr, "[stats] title (game block cleared) at frame %d\n", snes_frame_counter);
    emit(kBofEv_TitleBoot, 0, 0, 0);
    return 0;
}

static void title_frame(int in_game)
{
    if (!s_title) return;
    if (g_ram[0x011F] == 3) s_title_named = 1;
    /* The title's screens (name entry, options, file menu) run with $0088 = $26 and the map at 0; play runs with
     * bit 5 clear (checked headless: $26 until the prologue loads, then $02). */
    if (in_game && !(g_ram[0x0088] & 0x20)) {
        s_title = 0;
        if (s_log) fprintf(stderr, "[stats] game started (%s, slot %d) at frame %d\n", s_title_named ? "new game" : "loaded save",
                           s_cur_slot + 1, snes_frame_counter);
        emit(kBofEv_GameStarted, s_title_named, s_cur_slot, 0);
    }
}

/* ---------------------------------------------------------------- battle hooks */

uint32 BofStatsBattleStart(CpuState *cpu, uint32 pc24)
{
    (void)pc24;
    if (!live()) return 0;
    s_pending_script = cpu->A & 0xFF;
    s_pending_bg = cpu->A >> 8 & 0xFF;
    return 0;
}

uint32 BofStatsEnemySeen(CpuState *cpu, uint32 pc24)
{
    (void)pc24;
    if (!live()) return 0;
    const int id = cpu->A & 0xFF;
    if (s_seen_battle[id]) return 0;
    s_seen_battle[id] = 1;
    emit(kBofEv_EnemySeen, id, 0, 0);   /* the Field Guide's bestiary listens with the stats off too */
    if (!s_enabled) return 0;
    s_global.seen[id]++; s_session.seen[id]++; s_live.seen[id]++;
    return 0;
}

uint32 BofStatsEnemyDefeated(CpuState *cpu, uint32 pc24)
{
    (void)pc24;
    if (!live()) return 0;
    if (s_in_battle && !s_battle_tracked) return 0;   /* the rest of a battle a save state dropped us into */
    const int id = g_ram[(cpu->D + 0x0E) & 0xFFFF];
    if (!s_enabled) { emit(kBofEv_EnemyDefeated, id, 0, 0); return 0; }
    add(kBofStat_Enemies, 1);
    s_global.kills[id]++; s_session.kills[id]++; s_live.kills[id]++;
    if (s_log) fprintf(stderr, "[stats] enemy %02X defeated at frame %d\n", id, snes_frame_counter);
    emit(kBofEv_EnemyDefeated, id, 0, 0);
    return 0;
}

uint32 BofStatsFishTry(CpuState *cpu, uint32 pc24)
{
    (void)cpu; (void)pc24;
    s_fish_item = live() ? g_ram[0x0000] : -1;
    return 0;
}

uint32 BofStatsFishDone(CpuState *cpu, uint32 pc24)
{
    (void)pc24;
    const int item = s_fish_item;
    s_fish_item = -1;
    if (!live() || !s_enabled || item < 0 || cpu->_flag_C) return 0;   /* carry set: bag full */
    add(kBofStat_Fish, 1);
    if (item >= 0x47 && item < 0x47 + kBofStatsFishKinds) {
        const int k = item - 0x47;
        s_global.fish[k]++; s_session.fish[k]++; s_live.fish[k]++;
    }
    if (s_log) fprintf(stderr, "[stats] fish %02X caught at frame %d\n", item, snes_frame_counter);
    return 0;
}

/* $87:9E1B starts a D-pad step (one tile, 16 px), but it also runs every frame the hero pushes against a wall,
 * and sometimes twice a frame (checked headless: 126 calls for 114 tiles walked). So it does not count steps
 * itself: it opens a 20-frame window in which the hero's movement ($7E:0C94/$0C96, same map, outside battle) is
 * added up, and every 16 px is a step. Event scripts move the hero without this call and are not counted. */
static int s_step_window;
static unsigned s_step_px, s_step_map, s_step_x, s_step_y;

void BofStatsOnPadStep(void)
{
    if (!live() || !s_enabled || !BofStatsInGame()) return;
    s_step_window = 20;
}

static void step_frame(void)
{
    const unsigned map = rd16(0x0C8E), x = rd16(0x0C94), y = rd16(0x0C96);
    if (s_step_window > 0 && map == s_step_map && !(g_ram[0x0088] & 0x80)) {
        s_step_window--;
        const unsigned d = (unsigned)(abs((int)x - (int)s_step_x) + abs((int)y - (int)s_step_y));
        if (d < 8) s_step_px += d;   /* larger jumps are warps, not walking */
        while (s_step_px >= 16) { s_step_px -= 16; add(kBofStat_Steps, 1); }
    } else if (map != s_step_map) {
        s_step_window = 0;
    }
    s_step_map = map; s_step_x = x; s_step_y = y;
}

/* ---------------------------------------------------------------- per-frame observer */

static void snapshot_battlers(void)
{
    for (int i = 0; i < kBattlers; i++) {
        const unsigned b = battler(i);
        s_prev_hp[i] = rd16(b + 0x4E);
        s_prev_dead[i] = g_ram[b + 0x49] & 0x80;
    }
    s_prev_0f14 = rd16(0x0F14);
    s_hit_age = -1;
}

/* Re-read everything as it is now, counting nothing. */
static void resync(void)
{
    s_in_battle = g_ram[0x0088] & 0x80;
    s_battle_tracked = 0;   /* a battle already running when we jumped in is not counted */
    snapshot_battlers();
    s_prev_map = rd16(0x0C8E);
    s_step_window = 0;
    s_step_map = rd16(0x0C8E); s_step_x = rd16(0x0C94); s_step_y = rd16(0x0C96);
    memset(s_seen_battle, 0, sizeof s_seen_battle);
    s_synced = 1;
}

/* Every party battler down. Checked each battle frame: by the time $0088 falls after a wipe the game has
 * already revived the party (HP refilled, +$49 cleared). */
static int party_wiped(void)
{
    int n = 0;
    for (int i = 0; i < kPartySlots; i++) {
        if (!active(i)) continue;
        n++;
        if (!(g_ram[battler(i) + 0x49] & 0x80)) return 0;
    }
    return n > 0;
}

static void battle_frame(void)
{
    /* Knock-outs. */
    for (int i = 0; i < kPartySlots; i++) {
        const unsigned b = battler(i);
        const uint8_t dead = g_ram[b + 0x49] & 0x80;
        if (active(i) && dead && !s_prev_dead[i]) add(kBofStat_Kos, 1);
    }
    if (party_wiped()) s_wipe_seen = 1;
    /* Hits: a rise of $0F14 is a new hit; its target is the battler whose HP falls. */
    const uint16_t pool = rd16(0x0F14);
    if (pool > s_prev_0f14) { s_hit_value = pool; s_hit_age = 0; }
    if (s_hit_age >= 0) {
        int target = -1, healed = 0;
        for (int i = 0; i < kBattlers; i++) {
            if (!active(i)) continue;
            const uint16_t hp = rd16(battler(i) + 0x4E);
            if (hp < s_prev_hp[i] && target < 0) target = i;
            else if (hp > s_prev_hp[i]) healed = 1;
        }
        if (target >= 0) {
            const BofStatId id = target >= kPartySlots ? kBofStat_BiggestHit : kBofStat_BiggestTaken;
            record_max(id, (uint32_t)s_hit_value);
            if (s_log) fprintf(stderr, "[stats] hit %d to %s %d at frame %d\n", s_hit_value,
                               target >= kPartySlots ? "enemy" : "party", target >= kPartySlots ? target - kPartySlots : target,
                               snes_frame_counter);
            s_hit_age = -1;
        } else if (healed || ++s_hit_age > 60) {   /* the drain starts ~11 frames after the hit */
            s_hit_age = -1;
        }
    }
    for (int i = 0; i < kBattlers; i++) {
        const unsigned b = battler(i);
        s_prev_hp[i] = rd16(b + 0x4E);
        s_prev_dead[i] = g_ram[b + 0x49] & 0x80;
    }
    s_prev_0f14 = pool;
}

static void battle_end(void)
{
    const int won = (g_ram[0x0F27] & 0x0F) == 0;
    const BofOutcome outcome = won ? kBofOutcome_Won : s_wipe_seen || party_wiped() ? kBofOutcome_Wiped : kBofOutcome_Fled;
    const uint16_t exp = rd16(0x0FB0), gold = rd16(0x0FB2);
    if (outcome == kBofOutcome_Won) {
        add(kBofStat_Won, 1);
        add(kBofStat_Gold, gold);
        add(kBofStat_Exp, exp);
        if (BofAssistRewardsMultiplied()) add(kBofStat_AssistedBattles, 1);
    } else add(outcome == kBofOutcome_Wiped ? kBofStat_Wiped : kBofStat_Fled, 1);
    const int formation = s_battle_script > 0 ? *RomPtr(0x8BB3FFu + (uint32_t)s_battle_script) : -1;
    if (s_log)
        fprintf(stderr, "[stats] battle end frame %d: %s script %02X formation %02X exp %u gold %u | battles %u won %u fled %u wiped %u enemies %u biggest %u taken %u kos %u\n",
                snes_frame_counter, outcome == kBofOutcome_Won ? "won" : outcome == kBofOutcome_Wiped ? "wiped" : "fled",
                s_battle_script, formation & 0xFF, exp, gold, s_session.v[kBofStat_Battles], s_session.v[kBofStat_Won],
                s_session.v[kBofStat_Fled], s_session.v[kBofStat_Wiped], s_session.v[kBofStat_Enemies],
                s_session.v[kBofStat_BiggestHit], s_session.v[kBofStat_BiggestTaken], s_session.v[kBofStat_Kos]);
    emit(kBofEv_BattleEnd, s_battle_script, outcome, formation);
    stats_write();
}

void BofStatsAfterFrame(void)
{
    const int in_game = BofStatsInGame();
    if (!s_synced) {
        resync();
        /* A state loaded before the first frame (Resume where you left off): the stats of its save slot. */
        if (in_game && wram_slot() >= 0) use_slot(wram_slot());
    }
    if (in_game && s_enabled) {
        add(kBofStat_Frames, 1);
        if (++s_since_write >= kWriteEveryFrames && s_dirty) stats_write();
    }
    title_frame(in_game);
    step_frame();
    const int battle = g_ram[0x0088] & 0x80;
    if (battle && !s_in_battle) {
        s_battle_tracked = 1;
        s_battle_script = s_pending_script > 0 ? s_pending_script : 0;
        s_battle_bg = s_pending_bg;
        s_pending_script = -1;
        s_wipe_seen = 0;
        add(kBofStat_Battles, 1);
        if (s_battle_script) add(kBofStat_BattlesStory, 1);
        snapshot_battlers();
        if (s_log) fprintf(stderr, "[stats] battle start frame %d script %02X bg %02X\n", snes_frame_counter, s_battle_script, s_battle_bg);
        emit(kBofEv_BattleStart, s_battle_script, s_battle_bg, 0);
    } else if (battle && s_battle_tracked) {
        battle_frame();
    } else if (!battle && s_in_battle && s_battle_tracked) {
        battle_end();
        s_battle_tracked = 0;
    }
    if (!battle && s_in_battle) {
        memset(s_seen_battle, 0, sizeof s_seen_battle);
    }
    s_in_battle = battle;
    const unsigned map = rd16(0x0C8E);
    if (map != s_prev_map) {
        if (in_game) emit(kBofEv_MapChanged, (int)map, (int)s_prev_map, 0);
        s_prev_map = map;
    }
    s_frames_since_jump++;
}

static void timeline_jump(int reset)
{
    resync();
    s_title = 0;
    s_frames_since_jump = 0;
    if (BofStatsInGame()) {
        const int slot = wram_slot();
        if (slot != s_cur_slot && slot >= 0) use_slot(slot);
    }
    if (s_log) fprintf(stderr, "[stats] timeline jump (%s) at frame %d\n", reset ? "reset" : "state", snes_frame_counter);
    emit(kBofEv_TimelineJump, reset, 0, 0);
}

void BofStatsOnReset(void)
{
    /* The host calls this after a console reset, after a load (then on_state_loaded follows) and whenever a panel
     * that froze the game closes. Only a reset restarts the frame counter. */
    if (RtlStateLoadCount() != s_loads_seen) return;
    if (snes_frame_counter == 0 && s_frames_since_jump > 0) timeline_jump(1);
}

void BofStatsOnStateLoaded(int source)
{
    (void)source;
    s_loads_seen = RtlStateLoadCount();
    if (!s_synced) return;   /* loaded before the first frame (--load-state): the first frame reads it all */
    timeline_jump(0);
}

void BofStatsOnShutdown(void)
{
    if (s_dirty) stats_write();
}

/* ---------------------------------------------------------------- settings: option and the STATS page */

static int opt_get(void *ud) { (void)ud; return s_enabled ? 0 : 1; }
static void opt_set(void *ud, int value)
{
    (void)ud;
    s_enabled = value == 0;
    char path[1024];
    if (!snesrecomp_exe_dir_path("stats.txt", path, sizeof path)) return;
    FILE *f = fopen(path, "wb");
    if (f) { fprintf(f, "%s\n", s_enabled ? "on" : "off"); fclose(f); }
}

typedef struct InfoRow { const char *label; int kind; } InfoRow;   /* kind: stat id, or -1 W/F/W, -2 play time */
static int info_get(void *ud) { (void)ud; return 0; }
static void info_text(void *ud, int value, char *out, size_t cap)
{
    (void)value;
    const InfoRow *row = (const InfoRow *)ud;
    const Record *r = &s_live;
    if (row->kind == -1) snprintf(out, cap, "%u / %u / %u", r->v[kBofStat_Won], r->v[kBofStat_Fled], r->v[kBofStat_Wiped]);
    else if (row->kind == -2) {
        char a[32], b[32];
        BofStatsFormatTime(r->v[kBofStat_Frames], a, sizeof a);
        BofStatsFormatTime(s_global.v[kBofStat_Frames], b, sizeof b);
        snprintf(out, cap, "%s (ALL %s)", a, b);
    } else snprintf(out, cap, "%u", r->v[row->kind]);
}

static const InfoRow kInfo[] = {
    { "BATTLES", kBofStat_Battles }, { "WON / FLED / WIPED", -1 }, { "ENEMIES DEFEATED", kBofStat_Enemies },
    { "BIGGEST HIT", kBofStat_BiggestHit }, { "BIGGEST HIT TAKEN", kBofStat_BiggestTaken }, { "KNOCK-OUTS", kBofStat_Kos },
    { "FISH CAUGHT", kBofStat_Fish }, { "STEPS", kBofStat_Steps }, { "GOLD WON", kBofStat_Gold }, { "PLAY TIME", -2 },
};

static const char *const kOnOffText[] = { "ON", "OFF" };

void BofStatsOnMachineReady(void)
{
    char path[1024], word[16] = "";
    if (snesrecomp_exe_dir_path("stats.txt", path, sizeof path)) {
        FILE *f = fopen(path, "rb");
        if (f) { if (fscanf(f, "%15s", word) == 1 && !strcmp(word, "off")) s_enabled = 0; fclose(f); }
    }
    const char *e = getenv("BOF_STATS");   /* test override: on / off */
    if (e) s_enabled = strcmp(e, "off") != 0;
    s_log = getenv("BOF_STATS_LOG") ? atoi(getenv("BOF_STATS_LOG")) : 0;
    stats_read();
    const uint32 hooks[] = { kHookLoad, kHookSave, kHookNew, kHookSeen, kHookDefeat, kHookBattle, kHookFishTry, kHookFishDone };
    for (size_t i = 0; i < sizeof hooks / sizeof hooks[0]; i++)
        if (!snes_mod_hook_arm(hooks[i], true))
            fprintf(stderr, "[stats] no mod_hook at $%06X in this build\n", (unsigned)hooks[i]);

    SnesSettingItem it;
    memset(&it, 0, sizeof it);
    it.kind = kSnesSetting_Choice;
    it.label = "LIFETIME STATS";
    it.choices = kOnOffText;
    it.count = 2;
    it.get = opt_get;
    it.set = opt_set;
    it.help = "Counts battles, enemies, the biggest hit, fish, steps, gold and play time for each save. Kept in saves/save.stats; the game's saves are not touched.";
    snes_settings_menu_add(&it);
    for (size_t i = 0; i < sizeof kInfo / sizeof kInfo[0]; i++) {
        memset(&it, 0, sizeof it);
        it.kind = kSnesSetting_Info;
        it.label = kInfo[i].label;
        it.get = info_get;
        it.value_text = info_text;
        it.ud = (void *)&kInfo[i];
        it.indent = 1;
        snes_settings_menu_add(&it);
    }
}
