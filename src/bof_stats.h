#ifndef BOF_STATS_H
#define BOF_STATS_H

/* Lifetime stats (M10) and the battle/field observer other features read (src/bof_stats.c). */
#include <stddef.h>
#include <stdint.h>

#include "mod_hook.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum BofStatId {
    kBofStat_Battles,          /* battles started (random + story) */
    kBofStat_BattlesStory,     /* of which scripted (bosses, story fights) */
    kBofStat_Won,
    kBofStat_Fled,
    kBofStat_Wiped,
    kBofStat_Enemies,          /* enemies defeated */
    kBofStat_BiggestHit,       /* biggest single hit dealt to an enemy */
    kBofStat_BiggestTaken,     /* biggest single hit taken by the party */
    kBofStat_Kos,              /* party members knocked out */
    kBofStat_Fish,             /* fish caught */
    kBofStat_Steps,            /* D-pad steps on the field and world map */
    kBofStat_Gold,             /* gold won in battle (as given, multipliers included) */
    kBofStat_Exp,              /* EXP won in battle (as given) */
    kBofStat_Frames,           /* emulated frames with a game loaded (play time = frames / 60.0988) */
    kBofStat_AssistedBattles,  /* battles won while an EXP, gold or drop rate multiplier was on */
    kBofStat_Count
} BofStatId;

typedef enum BofStatScope {
    kBofScope_Save,     /* the save being played: as it was loaded, plus play since */
    kBofScope_Session,  /* since the game started */
    kBofScope_Global,   /* everything ever played with this data folder */
} BofStatScope;

enum { kBofStatsEnemyIds = 256, kBofStatsFishKinds = 8, kBofStatsSlots = 3 };

uint32_t BofStatsGet(BofStatScope scope, BofStatId id);
uint32_t BofStatsEnemyKills(BofStatScope scope, int enemy_id);
uint32_t BofStatsEnemySeenCount(BofStatScope scope, int enemy_id);
uint32_t BofStatsFishKind(BofStatScope scope, int kind);   /* 0..7 = Srdine .. Puffer */
/* Stats saved with an in-game save slot (0..2) as of that save; 0 for an empty slot. */
uint32_t BofStatsSlotGet(int slot, BofStatId id);
const char *BofStatsKey(BofStatId id);    /* the file key, e.g. "battles" */
/* The save slot being played (0..2), or -1 with no game loaded. */
int BofStatsSlot(void);
/* Nonzero while a game (new or loaded) is in WRAM. */
int BofStatsInGame(void);
/* "12:34:56" from a frame count. */
void BofStatsFormatTime(uint32_t frames, char *out, size_t cap);

/* Events other features (speedrun timer, Field Guide) listen to. Delivered on live frames only. */
typedef enum BofEventKind {
    kBofEv_TitleBoot,      /* the game block was cleared: power-on or reset, on the way to the title */
    kBofEv_GameStarted,    /* play begins after the title: a = 1 for a new game, 0 for a loaded save; b = slot */
    kBofEv_SlotLoaded,     /* a = slot */
    kBofEv_SlotSaved,      /* a = slot */
    kBofEv_BattleStart,    /* a = script (0 = random), b = background */
    kBofEv_BattleEnd,      /* a = script, b = outcome (BofOutcome), c = formation (scripted only, else -1) */
    kBofEv_EnemyDefeated,  /* a = enemy id; also with the stats off */
    kBofEv_MapChanged,     /* a = new map, b = old map */
    kBofEv_TimelineJump,   /* WRAM moved under the game: a = 1 for a console reset, 0 for a save state or rewind */
    kBofEv_EnemySeen,      /* a = enemy id, once per battle (the loader at $84:8188); also with the stats off */
} BofEventKind;
typedef enum BofOutcome { kBofOutcome_Won, kBofOutcome_Fled, kBofOutcome_Wiped } BofOutcome;
typedef struct BofEvent { BofEventKind kind; int a, b, c; uint32_t frame; } BofEvent;
typedef void (*BofEventListener)(const BofEvent *ev);
void BofStatsListen(BofEventListener fn);

/* Host wiring (src/main.c). */
void BofStatsOnMachineReady(void);
void BofStatsAfterFrame(void);
void BofStatsOnReset(void);
void BofStatsOnStateLoaded(int source);   /* SnesDesktopHostGame.on_state_loaded */
void BofStatsOnShutdown(void);
/* From src/bof_run.c's D-pad step hook ($87:9E1B), which owns that PC. */
void BofStatsOnPadStep(void);

/* mod_hook callbacks declared in recomp/bank80.cfg, bank84 (bank04.cfg), bank94 (bank14.cfg), bank87 (bank07.cfg). */
uint32 BofStatsSlotLoad(CpuState *cpu, uint32 pc24);
uint32 BofStatsSlotSave(CpuState *cpu, uint32 pc24);
uint32 BofStatsNewGame(CpuState *cpu, uint32 pc24);
uint32 BofStatsEnemySeen(CpuState *cpu, uint32 pc24);
uint32 BofStatsEnemyDefeated(CpuState *cpu, uint32 pc24);
uint32 BofStatsBattleStart(CpuState *cpu, uint32 pc24);
uint32 BofStatsFishTry(CpuState *cpu, uint32 pc24);
uint32 BofStatsFishDone(CpuState *cpu, uint32 pc24);

#ifdef __cplusplus
}
#endif

#endif
