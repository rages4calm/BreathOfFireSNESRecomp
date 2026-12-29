# GBA battle UI: uses your own GBA ROM

An optional look for battles, from the **Game Boy Advance** release of Breath of Fire (Capcom, 2001):
the party's status panels along the bottom (portrait, gold HP and AP numbers, a red HP bar and a green
AP bar), the GBA command window with its lavender highlight, the portrait-and-level header, and the
GBA's gold-framed gradient windows with its own font for messages, names and lists. It is off by
default; with it off the game looks exactly as before.

## It needs your own GBA ROM

No GBA art comes with this port. The game reads the panels from **your own Breath of Fire (USA) GBA
ROM** each time it starts, in memory only: nothing is extracted to disk, copied or changed, and only
the ROM's path is saved (in `gba_rom.txt` beside the game).

The ROM is checked before anything is read from it:

| Check | Value |
|---|---|
| File (No-Intro name) | `Breath of Fire (USA).gba` |
| Size | 4,194,304 bytes |
| Header game code | `ABFE` |
| SHA-256 | `3289aec193497c86c3c769b42c1024a1d491d48f15b90fcb58910dca0a79647a` |

Only the USA ROM is accepted. The European ROM (code `ABFP`) is refused and the refusal says so. If
the file is missing or fails a check, the game quietly keeps the SNES look and logs one line.

## Turning it on

- **Companion:** Battles page, **GBA ROM (optional)**: choose the file, then press **Check GBA ROM**
  ("GBA ROM verified" or why it was refused). Then set **Battle UI** to GBA. Battle UI refuses GBA
  until a verified GBA ROM is set.
- **In the game:** Esc (or Select+L) opens the settings; **GBA ROM** (press A to choose the file) and
  **BATTLE UI** (SNES / GBA, dimmed until the GBA ROM is verified). It applies at once.

## GBA colours

The GBA's art was made for its unlit, non-backlit screen, so on a modern monitor its colours can look
bright and saturated. **GBA colours** (Companion Battles page, and the in-game row under BATTLE UI)
is **Corrected** by default: the GBA art's palettes go through the standard GBA screen colour
correction of libretro's `gba-color` shader (sRGB profile: gamma 2.2, its colour matrix, luminance
0.91), once when the palettes are read: softer and warmer, with the gold frames turning tan and the blue
windows teal. **As on the GBA** shows the ROM's colours unchanged. The same setting colours the portraits. Only the
GBA panels and windows change, never the SNES picture; it applies at once.

## What changes, and what does not

Only the picture changes. The controls, the cursor and everything the game decides are the SNES
game's own; the GBA windows are drawn over the SNES picture from what the game shows.

- **Command window.** While a member's command is chosen, the GBA command window sits over the
  battlefield where the GBA puts it, with the GBA's lavender bar on the game's cursor. The party bar
  is the GBA's three-column window: FGHT, STAT, ORDR and SWAP in the middle, AUTO down the left,
  RUN down the right (the GBA's words; STAT, ORDR and SWAP are new four-letter words for commands the
  GBA does not have). A member's actions are ATTK, DFND, SPEL and ITEM. The mouse (Mouse in menus)
  clicks these words.
- **Moving in it:** Up and Down go through the middle column, **L** jumps to AUTO and **R** to RUN. Left and Right
  step through the commands in the SNES game's order.
- **Between screens.** While commands are chosen, the SNES game animates its own windows from one screen to
  the next (the icon bar opening, the actions sliding in, the member box moving to the next member, a list opening
  or closing). Those frames are drawn as GBA frames too: the command window stays up until the next one replaces
  it, and the strip shows only the panels. The game's lists, their description and AP windows, and the item icons
  still show, in the GBA style.
- **Header.** Above it, the member's 32x32 GBA portrait and "Name LV.nn" in the GBA's thin font.
  Names the font lacks fall back to the game's own letters.
- **Party panels.** During command choice and targeting all four front-row panels show along the
  bottom, as on the GBA; the member a spell or item is aimed at has its panel raised, as on the GBA.
  While actions play, the panels sit under the game's action window. Values over 999 (uncapped or
  Definitive play) use a fourth cell or a narrower five-digit form. A defeated member's portrait is
  dimmed; a dragon form or a fusion keeps the member's own portrait.
- **Enemy target.** The targeted enemy's name shows in a GBA name window at the top. The GBA has no
  target reticle (the gold ring in some GBA screenshots is a spell effect), so none is added. Our
  enemy HP bars stay as they are, in place of the GBA's small enemy gauge.
- **Every other battle window** (attack names such as "Slam", the action window, the spell and item
  lists, their description and AP windows, the victory message) is redrawn in the GBA style: the GBA's
  gold frame and diagonal gradient, and the game's text in the GBA's bold font. Icons, the list
  cursor, the scroll arrow and the action window's HP bar are the game's own pixels on the GBA
  window, so lists keep the SNES layout (three columns) rather than the GBA's two.
- **Definitive names** show in full in the lists ("Antidote x9"), as they do with the SNES look.
- **Translations:** the translations change the game's font and text codes, so with a translation the
  windows get the GBA frame and gradient but keep the game's own letters.
- In widescreen (16:9 to 32:9) everything sits over the centred 4:3 battle, as the game's windows do.
- Saves, save states, replays, netplay, RetroAchievements and Archipelago are not affected; the
  settings menu and the Field Guide open over a battle as before.

## GBA portraits in the SNES menus

**Portraits** (Companion Battles page, and the in-game PORTRAITS row) is **SNES** by default. **GBA** puts the
GBA version's 32x32 faces in place of the SNES game's own faces wherever the SNES menus show them: the party list
under the menu bar, Equip, Magic, ST (status), Order and Swap. The faces are the same size, so each one sits
exactly in the SNES face's square and nothing else on the screen moves or is covered; a window opened over a face
still covers it. It works with either Battle UI and needs the same verified GBA ROM (until then it stays SNES).
**GBA colours** applies to the faces too, at once. In 4:3 and every widescreen width the faces stay in the centred
menu, as the game's windows do.

Where it does not draw, and why:

- **The SNES battle boxes.** A box is 5 tiles wide inside and every row is taken (the name, then L, H and A), so
  there is no room for even the GBA's 16x16 face without covering the name or a number. With Battle UI = GBA the
  GBA panels show the faces anyway.
- **Dialogue.** Neither version has faces in its text boxes. The GBA's script has no portrait code (its control
  codes are text, names, items and colours, per the Normmatt/bof charmap); when a party member speaks, the line
  names the speaker in the text ("Nina: ..."). In the disassembly the face sheets are referenced only by the battle code and by one
  asset loader that also loads the item icons and the text-box frame, never per text line. With
  nothing to map a text block to, adding faces would mean guessing the speaker from the words, which this port
  does not do.
- A knocked-out member's face is not dimmed in the menus, as the SNES game does not dim it there either (its
  numbers turn red).

## GBA icons in the lists

**Icons** (Companion Battles page, and the in-game ICONS row) is **SNES** by default. **GBA** puts the GBA version's
8x8 icon before every item, weapon, armour, spell and dragon name in a list: the bag, shops, Equip, Magic and the
battle's lists, in the SNES look and in the GBA one, with any translation (`src/bof_bagnames.c` for the SNES look,
`icon_names` in `src/bof_gbaui.c` for the GBA one). The icons, their palette and the table that says which name has
which icon are read from the same verified GBA ROM; the item and spell numbers are the same in both games. A name the
game shows grey gets a dimmed icon. The name, its icon and its count share the eight tiles the game gave the name, so
the letters close up a little. **GBA colours** applies to the icons too.

With Battle UI = GBA as well, the top of the screen says what the spell under the cursor does, in the GBA version's
words. Only in English. With Definitive balance, which changes what spells do, the line is the port's own instead, made
from the running game's data: what the spell does, how much, and whether it reaches one or all.

Without the GBA icons, Definitive names keep the hack's own gear icons. The hack has none for its boomerangs and for a
few names of eight letters; the port draws those.

## Credit

The asset locations in the USA ROM were worked out with the help of
[Normmatt/bof](https://github.com/Normmatt/bof), the GBA disassembly (which targets the European ROM),
as a research reference. Breath of Fire is © Capcom.
