#ifndef BOF_FIELDGUIDE_H
#define BOF_FIELDGUIDE_H

/* M14 Field Guide (src/bof_fieldguide.c: recorder, game tables, files and states;
 * src/bof_fieldguide_ui.c: the pause panel). */
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct SaveLoadInfo;
union SDL_Event;

/* ---- the playthrough's record (one per save slot, plus the live one) ------- */

enum {
    kFgChunks = 8192,          /* the global chunk sheet $7E:8000: 256 rows x 32 columns of 256 px chunks */
    kFgNotesMax = 128,
    kFgEnemies = 256,
};

/* Attribute class of a 16x16 cell, from the game's own walk handlers ($8F:EAB6 / EB51 / EBA5 / EBE3). */
enum { kFgCell_Unknown, kFgCell_Floor, kFgCell_Wall, kFgCell_Edge, kFgCell_Switch };

typedef struct FgChunk {
    uint8_t seen[32];    /* 16x16 cells, bit (cy*16+cx) */
    uint8_t chest[32];   /* the cell's map metatile is the chest metatile (houses, dungeons) */
    uint8_t attr[128];   /* the walk attribute nibble per cell, high nibble = even cell */
    uint8_t kind;        /* $0C90 when recorded: 0 world, 1 town, 2 house, 3 dungeon */
    uint8_t pad;
    uint16_t map;        /* $0C8E when last recorded */
} FgChunk;

typedef struct FgNote {
    uint16_t x, y, map;  /* sheet pixels of the first piece seen, the map it was on */
    uint8_t flag;        /* the object's own flag: $7E:54E0 bit (flag & 7), byte flag >> 3 */
    uint8_t pieces;
} FgNote;

int  BofFgCellSeen(int chunk, int cx, int cy);
int  BofFgCellAttr(int chunk, int cx, int cy);
int  BofFgCellChest(int chunk, int cx, int cy);
const FgChunk *BofFgChunk(int chunk);
int  BofFgDoorUsed(uint16_t record_offset);
int  BofFgMapEntered(int map);
int  BofFgEnemySeen(int id);
int  BofFgEnemyDefeated(int id);
/* Where the hero last walked the field (map, tileset kind, sheet pixels); 0 before any field frame. */
int  BofFgHere(int *map, int *kind, unsigned *x, unsigned *y);
int  BofFgNoteCount(void);
const FgNote *BofFgNote(int i);
int  BofFgNoteSolved(const FgNote *n);
/* The island of non-void chunks around `chunk` (8-connected, sheet rows 32-255): marks it, returns its size. */
int  BofFgIslandOf(int chunk, uint8_t *mark /* kFgChunks bytes */);
int  BofFgChunkIndex(unsigned x, unsigned y, int world);
/* The cell class of an attribute nibble for a tileset kind. */
int  BofFgClass(int kind, int attr);
/* The hero may stand on sheet pixel (x, y) of the map on screen (not the world map); 2 = that cell leaves the area. */
int  BofFgWalkable(unsigned x, unsigned y);

/* ---- the game's tables, read from the player's ROM ------------------------- */

typedef struct FgDoor {
    uint16_t offset;          /* record address in bank $A7: the door's key */
    uint16_t sx, sy, dx, dy;  /* source and destination, sheet pixels (the hero's exact spot) */
    uint16_t dst_map;
} FgDoor;
/* The door records of `map` ($A7:AA00, read by $87:ABE2). Returns the count, up to `cap`. */
int  BofFgDoors(int map, FgDoor *out, int cap);
/* A chest of `map` at sheet cell (x & ~15, y & ~15): 1 opened, 0 closed, -1 none ($8A:A000, flags $7E:5400). */
typedef struct FgChest { uint16_t x, y; uint8_t opened; } FgChest;
/* The map's chests from the game's own list, with their opened flags as of now. */
int  BofFgChests(int map, FgChest *out, int cap);

typedef struct FgEnemy {
    int used;                 /* met in a random group, the world map or a story battle */
    char name[12];
    unsigned hp, ap, level, exp, gold;
    int drop_common, drop_rare;   /* item ids */
    unsigned drop_chance256;      /* (chance + 1) of 256: the roll for the last enemy defeated */
    int world, story;             /* found on the world map / in a story battle */
    uint16_t maps[48]; int nmaps; /* rooms whose random groups hold it */
} FgEnemy;
const FgEnemy *BofFgEnemy(int id);
void BofFgItemName(int item, char *out, size_t cap);
/* Places of the game's own place list ($87:CE94 -> names at $A7:FB00 + 8n), visited flag $F0 + i. */
int  BofFgPlaceCount(void);
void BofFgPlaceName(int i, char *out, size_t cap);
int  BofFgPlaceVisited(int i);
/* The warp-list place whose town is `map` (the map a world entrance leads to), or -1. */
int  BofFgPlaceOfMap(int map);

/* ---- options ---------------------------------------------------------------- */
int  BofFgDetailsAlways(void);  /* bestiary: show an enemy's numbers before it is defeated */
int  BofFgWindowOn(void);       /* the map also in a second window */
int  BofFieldGuideKey(void);    /* its letter, 0 when off */
int  BofFieldGuideSetKey(int letter);   /* 1: kept; 0: not one of its letters, and it has none now */
int  BofFgFreeField(void);      /* the hero is walking the field: no battle, dialogue, menu, fade or scene */

/* ---- host wiring (src/main.c, src/game_rtl.c) ------------------------------- */
void BofFieldGuideOnMachineReady(void);
void BofFieldGuideAfterFrame(void);
void BofFieldGuideOnShutdown(void);
void BofFieldGuideOnStateLoaded(int source);
int  BofFieldGuideHandleEvent(const union SDL_Event *ev);
uint32_t BofFieldGuideTitleInputs(uint32_t human);
void BofFieldGuideStateSave(struct SaveLoadInfo *sli);
void BofFieldGuideStateLoad(struct SaveLoadInfo *sli, uint32_t version);
int  BofFieldGuideStatePreflight(const void *data, size_t size);

/* UI side (src/bof_fieldguide_ui.c). */
void BofFgUiRegister(void);
void BofFgUiRequestOpen(void);
void BofFgUiRequestMap(void);    /* on the page that shows where he is: Map, or World on the world map */
int  BofFgUiIsOpen(void);
void BofFgUiTestFrame(void);   /* BOF_FG_PUSH_KEYS test hook, once per real frame */
/* SnesDesktopHostGame.secondary_view: the map in a second OS window when the Map window option is on. */
struct SnesSecondaryView;
int  BofFgSecondaryView(const uint8_t *field, int width, int height, unsigned index,
                        int drawable_width, int drawable_height, struct SnesSecondaryView *out);

#ifdef __cplusplus
}
#endif

#endif
