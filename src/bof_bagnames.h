#pragma once
#include <stdint.h>
/* HUD element: full item names in counted list cells (src/bof_bagnames.c). pillar: field x 0 on the canvas / 2. */
int BofBagNamesDraw(uint32_t *px, int stride, int w, int h, int pillar);
/* With the Definitive names on: the full name of the stackable item a counted cell shows cut to six letters, given
 * the cell's six (top, bottom) BG tile pairs; its character codes (0-terminated) in out, and its length. 0 when the
 * names are off, or no single item matches (src/bof_gbaui.c redraws battle lists in the GBA style with it). */
int BofBagNamesFullName(const uint16_t top[6], const uint16_t bot[6], uint8_t out[9]);
/* A list cell of eight tiles: the name it shows (character codes, 0-terminated), where that name is from (tab 0 items,
 * 1 weapons, 2 armour, 3 spells, 4 Ryu's dragons; the last two only with the GBA icons on) and its count digit, or -1. */
typedef struct BofBagCell { uint8_t name[9]; int len, tab, id, digit; } BofBagCell;
int BofBagNamesCell(const uint16_t top[8], const uint16_t bot[8], BofBagCell *cell);
void BofBagNamesNewPicture(void);   /* before the first BofBagNamesCell of a picture: a switch can change the names */
/* The name to write beside a GBA icon; its length. And the length with a gear name's two-letter type cut off. */
int BofBagNamesText(const BofBagCell *cell, uint8_t out[12]);
int BofBagNamesDropType(const BofBagCell *cell, uint8_t *text, int n);
/* The whole name of a Definitive script spell whose letters are packed into eight cells, or NULL. */
const char *BofBagNamesLongSpell(const uint8_t code[8]);
