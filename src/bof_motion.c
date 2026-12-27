/* Smooth motion (M20): pictures between two 60 Hz frames on faster screens.
 *
 * The host keeps the last shown fields as records (snesrecomp docs/SMOOTH_MOTION.md) and, while presentation
 * is decoupled, asks for a picture at alpha between frame N-1 and frame N. This file draws frame N's record
 * again with everything that moved put back by (1 - alpha) of its last step, at k sub-pixel phases, so a
 * 1 px/frame walk shows at 1/k px positions. Nothing is blended and nothing is invented: an in-between only
 * ever shows N's own content, moved. At alpha = 1 it is frame N exactly.
 *
 * What moves (measured, docs/research/design-motion.md):
 *   layers   per line and layer, the scroll register's step between the two records (10-bit wrap). The world
 *            map's sea (BG2) wraps every 32 px, so a -31/+31 step is folded to +1/-1. A line moves only when
 *            both records show the same picture on it (mode, maps, tile bases, main/sub screen) and neither is
 *            dark, and a layer only when its step is at most kReach px.
 *   sprites  matched to the object that drew them. The game's sprite builder ($84:EFBA) calls the object list
 *            ($84:F05A), which calls the per-object emitter $84:F23E once per object with X = the object and
 *            Y = the OAM staging address its pieces go to ($0180 + 4 * slot). Three observation hooks note
 *            (object, first slot, screen anchor) per object; the build whose pieces are the OAM the record
 *            shows is the one that describes it. A piece moves by its object's step on screen (world step
 *            minus camera step), so walk-cycle tiles and facing flips do not break the match. The hero's
 *            step on screen is 0 (the camera follows it), so it stays exactly where the game draws it.
 *            Sprites no object drew (HUD, cursors) never move.
 *   cuts     no motion at all across: a map change, a menu ($0C8A), a battle, a Mode 7 picture, a refused
 *            record or a history cut (reset, state load, rewind). Per layer and per object: a step over
 *            kReach px (doors and warps move the camera thousands of px while the screen is black).
 *
 * k (the sub-pixel scale) follows the display refresh: 2 at 120 Hz (alpha 0.5 exactly), 3 at 144-165 Hz,
 * 4 at 240 Hz, and 4 at 75-90 Hz where alpha falls on fifths and there is time to spare.
 *
 * Presentation only: the hooks only read, the records are the host's copies, and the guest runs the same
 * frames with the option on or off. Off by default; smooth_motion.txt beside the executable keeps it.
 *
 * Test aids (never saved): BOF_MOTION=0/1 overrides the option, BOF_MOTION_HZ=<hz> stands in for the display
 * refresh (headless runs have none), BOF_MOTION_K=<k> forces k, BOF_MOTION_VSYNC=0/1 forces
 * who paces, BOF_MOTION_WAIT=<ms> makes each frame wait while the display paces, BOF_MOTION_TEST=<dir> renders every shown
 * field at alpha 0.5 and 1 and checks alpha 1 against the field (BOF_MOTION_TEST_FROM/_TO dump pictures).
 */
#include "bof_motion.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "common_rtl.h"
#include "host_main.h"
#include "host_paths.h"
#include "snes/ppu.h"
#include "snes_motion.h"
#include "snes_settings_menu.h"
#include "bof_widescreen.h"

#ifdef _WIN32
#include <windows.h>
static double NowMs(void)
{
    static LARGE_INTEGER f;
    LARGE_INTEGER c;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart * 1000.0 / (double)f.QuadPart;
}
static void SleepMs(int ms) { Sleep((DWORD)ms); }
#else
static double NowMs(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static void SleepMs(int ms) { struct timespec t = { ms / 1000, ms % 1000 * 1000000L }; nanosleep(&t, NULL); }
#endif

enum {
    kReach = 16,          /* larger steps are cuts (doors, warps, map loads) */
    kSlots = 128,
    kBuilds = 8,
    kStaging = 0x0180,    /* OAM staging low table, $0180-$037F */
    kHookBuild = 0x84F05Au,   /* object list: Y = $0180 */
    kHookEmit = 0x84F23Eu,    /* per-object emitter: X = object, Y = staging address */
    kHookEnd = 0x84EFDEu,     /* after the object list: Y = end of its pieces */
};

static int s_on;            /* the option */
static int s_env = -1;      /* BOF_MOTION override, -1 none */
static int s_vsync_env = -1, s_wait_env;   /* BOF_MOTION_VSYNC, BOF_MOTION_WAIT */
static double s_refresh;    /* last display refresh the host reported */
static double s_hz_env;     /* BOF_MOTION_HZ */
static int s_k_env;         /* BOF_MOTION_K */

static uint16_t W(uint32_t a) { return (uint16_t)(g_ram[a] | g_ram[a + 1] << 8); }

/* ---- the sprite builder's objects --------------------------------------------------------------------- */

typedef struct Emit { uint16_t obj, y0; int16_t ax, ay; } Emit;
typedef struct Build {
    unsigned n;
    int closed;
    uint16_t end_y;
    Emit e[kSlots];
    uint8_t staging[kSlots * 4];
} Build;
static Build s_builds[kBuilds];
static int s_build = -1;   /* the open (or newest) build */

static int16_t AnchorX(unsigned obj) { return (int16_t)(W(obj + 6) - W(0x0CC6)); }
static int16_t AnchorY(unsigned obj) { return (int16_t)(W(obj + 9) - W(0x0CC9)); }

uint32 BofMotionBuildBegin(CpuState *cpu, uint32 pc24)
{
    (void)cpu; (void)pc24;
    s_build = (s_build + 1) % kBuilds;
    Build *b = &s_builds[s_build];
    b->n = 0;
    b->closed = 0;
    return 0;
}

uint32 BofMotionEmit(CpuState *cpu, uint32 pc24)
{
    (void)pc24;
    if (s_build < 0) return 0;
    Build *b = &s_builds[s_build];
    if (b->closed || b->n >= kSlots) return 0;
    const unsigned x = cpu->X & 0xFFFF;
    b->e[b->n++] = (Emit){ (uint16_t)x, (uint16_t)(cpu->Y & 0xFFFF), AnchorX(x), AnchorY(x) };
    return 0;
}

uint32 BofMotionBuildEnd(CpuState *cpu, uint32 pc24)
{
    (void)pc24;
    if (s_build < 0) return 0;
    Build *b = &s_builds[s_build];
    if (b->closed) return 0;
    b->end_y = (uint16_t)(cpu->Y & 0xFFFF);
    memcpy(b->staging, &g_ram[kStaging], sizeof b->staging);
    b->closed = 1;
    return 0;
}

static int s_keep;   /* widescreen wants the builds too (BofMotionKeepBuilds) */

static void ArmHooks(int on)
{
    on = on || s_keep;
    static int armed = -1;
    if (armed == on) return;
    armed = on;
    int ok = snes_mod_hook_arm(kHookBuild, on != 0);
    ok &= snes_mod_hook_arm(kHookEmit, on != 0);
    ok &= snes_mod_hook_arm(kHookEnd, on != 0);
    if (!ok) fprintf(stderr, "[motion] sprite-builder hooks missing in this build; sprites will not move\n");
    if (!on) s_build = -1;
}

/* ---- the record's title data ------------------------------------------------------------------------- */

typedef struct BofMotion {
    uint16_t map;
    uint8_t menu, battle, owned;
    uint16_t owner[kSlots];        /* object that drew the slot, 0: none */
    int16_t ax[kSlots], ay[kSlots];   /* that object's screen anchor */
} BofMotion;
_Static_assert(sizeof(BofMotion) <= BOF_MOTION_GAME_BYTES, "BOF_MOTION_GAME_BYTES");

static int Active(void) { return s_env >= 0 ? s_env : s_on; }

int BofMotionRecord(void) { return Active(); }

/* The build whose object pieces are exactly what the record's OAM shows. */
static const Build *MatchOam(const uint16_t *oam)
{
    if (!oam) return NULL;
    for (int back = 0; back < kBuilds; back++) {
        const Build *b = &s_builds[((s_build - back) % kBuilds + kBuilds) % kBuilds];
        if (!b->closed || !b->n) continue;
        int ok = 1;
        for (unsigned i = 0; i < b->n && ok; i++) {
            const unsigned y1 = i + 1 < b->n ? b->e[i + 1].y0 : b->end_y;
            for (unsigned y = b->e[i].y0; y < y1 && ok; y += 4) {
                if (y < kStaging || y >= kStaging + kSlots * 4) { ok = 0; break; }
                const unsigned s = (y - kStaging) / 4;
                ok = !memcmp(&oam[2 * s], &b->staging[4 * s], 4);
            }
        }
        if (ok) return b;
    }
    return NULL;
}

static const Build *MatchBuild(const SnesMotionRecord *r) { return MatchOam(r->oam[0]); }

void BofMotionKeepBuilds(int on)
{
    if (s_keep == (on != 0)) return;
    s_keep = on != 0;
    ArmHooks(Active());
}

int BofMotionSlotAnchors(const uint16_t *oam, int16_t ax[128], uint8_t owned[128])
{
    memset(owned, 0, 128);
    const Build *b = MatchOam(oam);
    if (!b) return 0;
    for (unsigned i = 0; i < b->n; i++) {
        const unsigned y1 = i + 1 < b->n ? b->e[i + 1].y0 : b->end_y;
        for (unsigned y = b->e[i].y0; y < y1; y += 4) {
            const unsigned s = (y - kStaging) / 4;
            if (s >= kSlots) break;
            owned[s] = 1;
            ax[s] = b->e[i].ax;
        }
    }
    return 1;
}

static void TestField(const SnesMotionRecord *r);
static void WatchPace(void);

void BofMotionCapture(struct SnesMotionRecord *r)
{
    WatchPace();
    BofMotion *m = (BofMotion *)r->game;
    if (!m) return;
    m->map = W(0x0C8E);
    m->menu = g_ram[0x0C8A];
    m->battle = (uint8_t)(BofWideInBattle() || ((g_ram[0x0088] & 0x80) && (g_ram[0x0028] & 0x80)));
    const Build *b = r->refused ? NULL : MatchBuild(r);
    if (b) {
        m->owned = 1;
        for (unsigned i = 0; i < b->n; i++) {
            const unsigned y1 = i + 1 < b->n ? b->e[i + 1].y0 : b->end_y;
            for (unsigned y = b->e[i].y0; y < y1; y += 4) {
                const unsigned s = (y - kStaging) / 4;
                if (s >= kSlots) break;
                m->owner[s] = b->e[i].obj;
                m->ax[s] = b->e[i].ax;
                m->ay[s] = b->e[i].ay;
            }
        }
    }
    TestField(r);
}

/* ---- planning a picture between two records ---------------------------------------------------------- */

typedef struct Plan {
    double c;                       /* half an output pixel, in source pixels: round to the nearest 1/k */
    float mx[kSnesMotionLines][4], my[kSnesMotionLines][4];   /* how far each layer is put back, px */
    float sx[kSlots], sy[kSlots];   /* how far each sprite is put back, px */
    uint8_t line[kSnesMotionLines]; /* any layer moved on the line */
    uint8_t sprite[kSlots];
    int layers_moved, sprites_moved;
    const char *cut;                /* why nothing moves, or NULL */
    int raw[2][2], used[2][2];      /* BG1/BG2 steps on line 100, as read and as used (BOF_MOTION_TEST) */
} Plan;

static int Wrap10(int d) { return ((d + 512) & 1023) - 512; }
static int Fold13(int d) { return ((d + 4096) & 8191) - 4096; }
static int Abs(int v) { return v < 0 ? -v : v; }

static int Dark(const SnesRenderRegisters *g) { return (g->inidisp & 0x80) || !(g->inidisp & 0x0F); }

static int SamePicture(const SnesRenderRegisters *a, const SnesRenderRegisters *b)
{
    return a->bgmode == b->bgmode && !memcmp(a->bgXsc, b->bgXsc, 4) && a->bgTileAdr == b->bgTileAdr &&
           a->screenEnabled[0] == b->screenEnabled[0] && a->screenEnabled[1] == b->screenEnabled[1] &&
           a->obsel == b->obsel;
}

/* Fill the plan for a picture at alpha between p and n. Returns 1 when something moves. */
static int MakePlan(const SnesMotionRecord *n, const SnesMotionRecord *p, double alpha, unsigned k, Plan *pl)
{
    memset(pl, 0, sizeof *pl);
    pl->c = 0.5 / (double)k;
    const double back = 1.0 - alpha;
    const BofMotion *gn = (const BofMotion *)n->game, *gp = (const BofMotion *)p->game;
    if (!gn || !gp) { pl->cut = "no data"; return 0; }
    if (gn->map != gp->map) { pl->cut = "map"; return 0; }
    if (gn->menu || gp->menu) { pl->cut = "menu"; return 0; }
    if (gn->battle || gp->battle) { pl->cut = "battle"; return 0; }
    if (n->width != p->width) { pl->cut = "width"; return 0; }
    const int world = gn->map == 0;
    for (unsigned y = 0; y < kSnesMotionLines; y++) {
        const SnesRenderRegisters *rn = &n->regs[y], *rp = &p->regs[y];
        if ((rn->bgmode & 7) == 7 || (rp->bgmode & 7) == 7) { memset(pl, 0, sizeof *pl); pl->cut = "mode 7"; return 0; }
        if (Dark(rn) || Dark(rp) || !SamePicture(rn, rp)) continue;
        const int mode = rn->bgmode & 7, layers = mode == 0 ? 4 : mode == 1 ? 3 : 2;
        for (int l = 0; l < layers; l++) {
            int dx = Wrap10(rn->hScroll[l] - rp->hScroll[l]), dy = Wrap10(rn->vScroll[l] - rp->vScroll[l]);
            if (y == 100 && l < 2) { pl->raw[l][0] = dx; pl->raw[l][1] = dy; }
            if (world && l == 1) {   /* the sea: a 32 px pattern whose scroll wraps every 32 px */
                if (Abs(dx) > 16) dx -= dx > 0 ? 32 : -32;
                if (Abs(dy) > 16) dy -= dy > 0 ? 32 : -32;
            }
            if ((!dx && !dy) || Abs(dx) > kReach || Abs(dy) > kReach) continue;
            if (y == 100 && l < 2) { pl->used[l][0] = dx; pl->used[l][1] = dy; }
            pl->mx[y][l] = (float)(back * dx);
            pl->my[y][l] = (float)(back * dy);
            pl->line[y] = 1;
            pl->layers_moved = 1;
        }
    }
    if (gn->owned && gp->owned) {
        for (unsigned s = 0; s < kSlots; s++) {
            const uint16_t o = gn->owner[s];
            if (!o) continue;
            int found = -1;
            for (unsigned t = 0; t < kSlots; t++)
                if (gp->owner[t] == o) { found = (int)t; break; }
            if (found < 0) continue;
            const int dx = Fold13(gn->ax[s] - gp->ax[found]), dy = Fold13(gn->ay[s] - gp->ay[found]);
            if ((!dx && !dy) || Abs(dx) > kReach || Abs(dy) > kReach) continue;
            pl->sx[s] = (float)(back * dx);
            pl->sy[s] = (float)(back * dy);
            pl->sprite[s] = 1;
            pl->sprites_moved++;
        }
    }
    if (!pl->layers_moved && !pl->sprites_moved) { pl->cut = "still"; return 0; }
    return 1;
}

/* Layer moved back by m px, sampled at the output pixel's centre: scroll + floor(fx + c - m). */
static void LineFn(void *context, const SnesMotionRecord *record, const SnesMotionPhase *ph, unsigned y,
                   SnesRenderRegisters *regs)
{
    (void)record;
    const Plan *pl = (const Plan *)context;
    if (!pl->line[y]) return;
    for (int l = 0; l < 4; l++) {
        if (pl->mx[y][l] != 0) regs->hScroll[l] = (uint16_t)(regs->hScroll[l] + (int)floor(ph->fx + pl->c - pl->mx[y][l]));
        if (pl->my[y][l] != 0) regs->vScroll[l] = (uint16_t)(regs->vScroll[l] + (int)floor(ph->fy + pl->c - pl->my[y][l]));
    }
}

/* Sprite moved back by m px: position - floor(fx + c + m). */
static void OamFn(void *context, const SnesMotionRecord *record, const SnesMotionPhase *ph, unsigned first_y,
                  uint16_t oam[256], uint8_t high_oam[32])
{
    (void)record; (void)first_y;
    const Plan *pl = (const Plan *)context;
    for (unsigned s = 0; s < kSlots; s++) {
        if (!pl->sprite[s]) continue;
        const unsigned sh = (s & 3) * 2;
        int x = (oam[2 * s] & 0xFF) | ((high_oam[s >> 2] >> sh) & 1) << 8;
        int y = oam[2 * s] >> 8;
        x = (x - (int)floor(ph->fx + pl->c + pl->sx[s])) & 0x1FF;
        y = (y - (int)floor(ph->fy + pl->c + pl->sy[s])) & 0xFF;
        oam[2 * s] = (uint16_t)((x & 0xFF) | y << 8);
        high_oam[s >> 2] = (uint8_t)((high_oam[s >> 2] & ~(1u << sh)) | (unsigned)(x >> 8) << sh);
    }
}

static struct { unsigned calls, drawn; double ms, max_ms; } s_cost;

/* Draw the picture at alpha into a k-times surface. 0: the host shows frame N (enlarged). */
static int DrawAt(uint8_t *dst, size_t pitch, int w, int h, unsigned k, double alpha, int force, Plan *pl,
                  SnesMotionRenderStats *st)
{
    const SnesMotionRecord *n = SnesMotionLatest(), *p = SnesMotionPrevious();
    if (pl) memset(pl, 0, sizeof *pl);
    if (!n || n->refused || n->width != w || n->height != h) { if (pl) pl->cut = "record"; return 0; }
    if (!p || p->refused) { if (pl) pl->cut = "history"; return 0; }
    if (alpha > 1) alpha = 1;
    if (alpha < 0) alpha = 0;
    static Plan s_plan;
    Plan *use = pl ? pl : &s_plan;
    const int moves = MakePlan(n, p, alpha, k, use);
    if (!moves && !force) return 0;
    if (!moves) memset(use, 0, sizeof *use), use->c = 0.5 / (double)k;
    const SnesMotionTransform t = { LineFn, OamFn };
    const double t0 = NowMs();
    const int ok = SnesMotionRender(n, k, &t, use, dst, pitch, st);
    const double ms = NowMs() - t0;
    s_cost.calls++;
    s_cost.drawn += ok != 0;
    s_cost.ms += ms;
    if (ms > s_cost.max_ms) s_cost.max_ms = ms;
    return ok;
}

/* ---- the host's presentation hooks -------------------------------------------------------------------- */

static double Refresh(void) { return s_hz_env > 0 ? s_hz_env : s_refresh; }

double BofMotionPresentationHz(double refresh)
{
    if (refresh > 0) s_refresh = refresh;
    if (!Active()) return 0;
    const double r = Refresh();
    return r >= 65 ? r : 0;   /* a 60 Hz screen already shows every frame once */
}

/* Who paces the pictures: the display (each one waits for its refresh, which is evenest) or the host's timer.
 * Waiting costs more than one refresh on some fast displays: a player's log at 200 Hz (RTX 4060 Ti)
 * shows about 20 ms a picture, so the game ran at 50 frames a second and its sound stuttered. So the display
 * paces only up to kVsyncMaxHz (measured even at 75 Hz), and only while the game keeps its speed that way. */
enum { kVsyncMaxHz = 90, kPaceFrames = 60, kPaceStrikes = 2 };
static int s_too_slow;    /* waiting for the display cost game speed: timer until the option is set again */

int BofMotionPresentationVsync(void)
{
    if (!Active()) return 0;
    if (s_vsync_env >= 0) return s_vsync_env;
    return Refresh() < kVsyncMaxHz && !s_too_slow;
}

/* Once per game frame. Two windows of 60 frames in a row under 57 frames a second: stop waiting. A gap (a menu,
 * a pause, a window being dragged) starts over. */
static void WatchPace(void)
{
    static double start, last;
    static int frames, strikes;
    if (!BofMotionPresentationVsync()) { frames = strikes = 0; last = 0; return; }
    if (s_wait_env > 0) SleepMs(s_wait_env);   /* BOF_MOTION_WAIT: a display that makes every picture wait */
    const double now = NowMs();
    if (!(last > 0) || now - last > 250) { start = now; frames = strikes = 0; }
    last = now;
    if (now == start || ++frames < kPaceFrames) return;
    strikes = (now - start) / frames > 1000.0 / 57 ? strikes + 1 : 0;
    start = now;
    frames = 0;
    if (strikes < kPaceStrikes) return;
    s_too_slow = 1;
    fprintf(stderr, "[motion] waiting for the %.0f Hz display slowed the game; the timer paces the pictures now\n",
            Refresh());
}

/* k from the refresh: the alpha grid is refresh / 60.0988 steps per frame. */
static int ScaleFor(double r)
{
    if (r < 65) return 1;
    if (r < 100) return 4;    /* 75-90 Hz: alpha on fifths, few presents */
    if (r < 130) return 2;    /* 120 Hz: alpha 0.5 */
    if (r < 200) return 3;    /* 144-165 Hz */
    return 4;                 /* 240 Hz: alpha on quarters */
}

int BofMotionPresentScale(int w, int h)
{
    (void)w; (void)h;
    if (!Active()) return 1;
    if (s_k_env >= 1 && s_k_env <= kSnesMotionMaxScale) return s_k_env;
    const SnesMotionRecord *n = SnesMotionLatest();
    if (n && (n->regs[0].bgmode & 7) == 7) return 1;   /* HD Mode 7 draws only at k = 1 */
    return ScaleFor(Refresh());
}

int BofMotionDrawFrameScaled(uint8_t *dst, size_t pitch, const uint8_t *field, int w, int h, int k, double alpha)
{
    (void)field;
    if (!Active() || alpha >= 1 || k < 2) return 0;
    return DrawAt(dst, pitch, w, h, (unsigned)k, alpha, 0, NULL, NULL);
}

/* ---- the option --------------------------------------------------------------------------------------- */

static const char *const kNames[2] = { "off", "on" };
static const char *const kChoices[2] = { "OFF", "ON" };

static int OptGet(void *ud) { (void)ud; return s_on; }
static void OptSet(void *ud, int value)
{
    (void)ud;
    if (value < 0 || value > 1) return;
    s_on = value;
    s_too_slow = 0;
    ArmHooks(Active());
    snesrecomp_desktop_request_clock_reset();
    char path[1100];
    if (!snesrecomp_exe_dir_path("smooth_motion.txt", path, sizeof path)) return;
    FILE *f = fopen(path, "wb");
    if (!f) { fprintf(stderr, "[motion] cannot write %s\n", path); return; }
    fprintf(f, "%s\n", kNames[value]);
    fclose(f);
}

void BofMotionOnMachineReady(void)
{
    char path[1100], word[32] = "";
    if (snesrecomp_exe_dir_path("smooth_motion.txt", path, sizeof path)) {
        FILE *f = fopen(path, "r");
        if (f) {
            if (fscanf(f, "%31s", word) == 1) s_on = !strcmp(word, "on");
            fclose(f);
        }
    }
    const char *e = getenv("BOF_MOTION");
    if (e && *e) s_env = atoi(e) != 0;
    e = getenv("BOF_MOTION_HZ");
    if (e && *e) s_hz_env = atof(e);
    e = getenv("BOF_MOTION_K");
    if (e && *e) s_k_env = atoi(e);
    e = getenv("BOF_MOTION_VSYNC");
    if (e && *e) s_vsync_env = atoi(e) != 0;
    e = getenv("BOF_MOTION_WAIT");
    if (e && *e) s_wait_env = atoi(e);
    ArmHooks(Active());
    SnesSettingItem it;
    memset(&it, 0, sizeof it);
    it.kind = kSnesSetting_Choice;
    it.label = "SMOOTH MOTION";
    it.choices = kChoices;
    it.count = 2;
    it.get = OptGet;
    it.set = OptSet;
    it.help = "On a screen faster than 60 Hz, draws pictures between frames so walking glides. "
              "Adds one frame of input lag; Run-ahead 1 cancels it. Not with a shader.";
    snes_settings_menu_add(&it);
}

void BofMotionOnShutdown(void)
{
    if (s_cost.calls)
        fprintf(stderr, "{\"bof_motion\":{\"renders\":%u,\"drawn\":%u,\"mean_ms\":%.3f,\"max_ms\":%.3f}}\n",
                s_cost.calls, s_cost.drawn, s_cost.ms / s_cost.calls, s_cost.max_ms);
}

/* ---- BOF_MOTION_TEST ---------------------------------------------------------------------------------- */

static void WritePpm(const char *path, const uint8_t *px, size_t pitch, int w, int h)
{
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (int y = 0; y < h; y++) {
        const uint8_t *row = px + (size_t)y * pitch;
        for (int x = 0; x < w; x++) {
            const uint8_t c[3] = { row[x * 4 + 2], row[x * 4 + 1], row[x * 4 + 0] };
            fwrite(c, 1, 3, f);
        }
    }
    fclose(f);
}

/* Every shown field: draw it at alpha 1 through the transform (must equal the field, pixel for pixel, k times)
 * and at alpha 0.5; log what moved and what it cost. */
static void TestField(const SnesMotionRecord *r)
{
    static const char *dir;
    static int init, from = -1, to = -1;
    static FILE *log;
    static uint8_t *buf;
    static size_t cap;
    static unsigned fields, identical, different, skipped;
    if (!init) {
        init = 1;
        dir = getenv("BOF_MOTION_TEST");
        if (dir && !*dir) dir = NULL;
        if (getenv("BOF_MOTION_TEST_FROM")) from = atoi(getenv("BOF_MOTION_TEST_FROM"));
        if (getenv("BOF_MOTION_TEST_TO")) to = atoi(getenv("BOF_MOTION_TEST_TO"));
        if (dir) {
            char path[1200];
            snprintf(path, sizeof path, "%s/motion.csv", dir);
            log = fopen(path, "w");
            if (log) fprintf(log, "frame,serial,map,menu,f02,cut,layers,sprites,owned,identity,renders,ms_half,bg1,bg2,bg1_used,bg2_used\n");
        }
    }
    if (!dir || !log) return;
    const unsigned k = s_k_env >= 2 && s_k_env <= kSnesMotionMaxScale ? (unsigned)s_k_env : 2;
    const int w = r->width, h = r->height;
    const size_t pitch = (size_t)w * k * 4, need = pitch * (size_t)h * k;
    if (need > cap) { free(buf); buf = (uint8_t *)malloc(need); cap = buf ? need : 0; }
    if (!buf) return;
    const BofMotion *g = (const BofMotion *)r->game;
    fields++;
    /* alpha 1, forced through the transform */
    Plan pl;
    SnesMotionRenderStats st = {0};
    int id = -1;
    /* Battles are never moved: the host shows the field itself (with the battle-side blur, not in the record). */
    if (g && g->battle) {
        id = 2;
    } else if (DrawAt(buf, pitch, w, h, k, 1.0, 1, &pl, &st) && g_ppu && g_ppu->renderBuffer) {
        id = 1;
        for (int y = 0; y < h * (int)k && id; y++) {
            const uint32_t *o = (const uint32_t *)(buf + (size_t)y * pitch);
            const uint32_t *fr = (const uint32_t *)(g_ppu->renderBuffer + (size_t)(y / k) * g_ppu->renderPitch);
            for (int x = 0; x < w * (int)k; x++)
                if ((o[x] & 0xFFFFFF) != (fr[x / k] & 0xFFFFFF)) { id = 0; break; }
        }
        if (id) identical++; else different++;
    } else {
        skipped++;
    }
    const int dump = from >= 0 && (int)r->frame >= from && (int)r->frame <= (to >= 0 ? to : from);
    char path[1200];
    if (dump && g_ppu && g_ppu->renderBuffer) {
        snprintf(path, sizeof path, "%s/f%06u_field.ppm", dir, r->frame);
        WritePpm(path, g_ppu->renderBuffer, g_ppu->renderPitch, w, h);
    }
    /* alpha 0.5 */
    memset(&st, 0, sizeof st);
    const double t0 = NowMs();
    const int half = DrawAt(buf, pitch, w, h, k, 0.5, 0, &pl, &st);
    const double ms = NowMs() - t0;
    if (dump && half) {
        snprintf(path, sizeof path, "%s/f%06u_half_k%u.ppm", dir, r->frame, k);
        WritePpm(path, buf, pitch, w * (int)k, h * (int)k);
    }
    fprintf(log, "%u,%u,%X,%u,%02X,%s,%d,%d,%d,%d,%u,%.3f,%d:%d,%d:%d,%d:%d,%d:%d\n", r->frame, r->serial, g ? g->map : 0, g ? g->menu : 0, g_ram[0x0F02],
            half ? "" : (pl.cut ? pl.cut : "?"), pl.layers_moved, pl.sprites_moved, g ? g->owned : 0, id,
            half ? st.renders : 0, half ? ms : 0.0, pl.raw[0][0], pl.raw[0][1], pl.raw[1][0], pl.raw[1][1],
            pl.used[0][0], pl.used[0][1], pl.used[1][0], pl.used[1][1]);
    fflush(log);
    (void)fields; (void)identical; (void)different; (void)skipped;
}
