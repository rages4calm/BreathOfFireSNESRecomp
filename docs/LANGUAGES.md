# Languages

English is the game's own language and the default. Other languages come from fan translations the player
already has: nothing translated ships with this project.

## For players

1. In Breath of Fire Companion's **Language** page, press **Add translation patch…** and pick the `.ips`
   you downloaded. The launcher checks it against your ROM, says which translation it is, and copies it into
   the `languages` folder beside the executable (putting it there by hand works too). Don't rename it, and
   don't patch your ROM: the game applies it in memory each time it starts, and your ROM file is never changed.
2. Pick the language on the same page, or in the in-game settings (Escape, or Select+L on a pad): GAME, then
   LANGUAGE. It takes effect the next time the game starts. The choice is kept in `language.txt` in the data folder; the
   `BOF_LANG=<code>` environment variable overrides it for one run.
3. Each language keeps its own battery save and save states: English in `saves/`, the others in
   `saves/<code>/`. A translation stores names in its own letter codes, so saves are never shared. The Definitive
   Edition script is the exception: it is English with the same letter codes, so it uses `saves/`.
4. RetroAchievements are for the original English game. In another language, and with the Definitive Edition script,
   they're off for that session, and the
   settings menu says why.

| Code | Language | Translation | Patch |
|---|---|---|---|
| `en` | English | the game itself | none |
| `pt-BR` | Portuguese (Brazil) | Hexagon Traducoes, v1.1 | `BoFBR1.1.ips`, `Breath of Fire (U) [!] [I-BR T-Varios G-Hexagon V-1.1 P-100% A-2001].ips` or `Breath of Fire (U) [T+Bra11_Hexagon].ips` |
| `es` | Spanish | Vegetal Translations, v1.3 | `vegbof.ips` |
| `fr` | French | Terminus Traduction, final version (2013) or pre-final (2007) | `BofFr.ips` |
| `fr-wotg` | French, rewritten story | War of the Goddess in French by Bad Company, Definitive Edition 2025 Rev.2 | `bof1_rev2.ips` |
| `it` | Italian, everything translated | Clomax, v1.0 A | `Breath of Fire (U) [!] - A.ips` |
| `it-b` | Italian, item/spell/enemy names in English | Clomax, v1.0 B | `Breath of Fire (U) [!] - B.ips` |
| `en-definitive` | English, rewritten | the script of Breath of Fire Definitive Edition 4.1 | `Breath of Fire Definitive Edition 4.1.ips` |

A patch is recognised by what it produces, not by its file name. Every patch is tried both for a plain ROM and for
one with a 512-byte copier header, since releases of one translation differ: Hexagon's own `BoFBR1.1.ips` (2001,
from romhackers.org) is made for a headered ROM, the other two are for a plain one, and the 2010 repack also
corrects the internal checksum, so it has its own pinned digest. All three give the same translation. If the wanted language's patch is missing
or is a different version, the game says so in its log and plays in English.

What each translation keeps in English here, because the translation did it with new code rather than data:

- Spanish: the redrawn Yes/No, Run and End buttons.
- French: the added intro screen before the title.
- Italian: the translated title graphics.

Read Dialogue Aloud (`src/bof_tts.c`) has a table of each translation's letter codes: Portuguese, Spanish and
Italian add accented letters to the USA codes, and French redraws the whole lower case (with "il", "li" and "ll"
drawn as one glyph each). Every entry was read from the translation's own font, so the voice gets "você", "está"
and "não" spelled correctly (issue #6). Captions draw them as the base letter, since their font is ASCII.

## How it works (src/bof_lang.c)

At start-up, during the title's initialization and before the console reset:

1. The patch is applied to a private copy of the USA ROM, without and then with a 512-byte copier header (added
   and stripped by the loader; Spanish and Hexagon's `BoFBR1.1.ips` need one). The result must match one of the
   language's pinned SHA-256 digests of the correctly patched image.
2. Every changed byte is copied into the loaded image, except the ones listed for that language: the internal
   header, and code. Code changes were found with `tools/i18n/patch_scan.py`, which marks a change as code when
   it touches an instruction the recompiler decoded, and checked by hand where the code never ran in our
   coverage (French's reset hook, Italian's graphics-loader calls).
3. French and Italian also fill the 2 MB expansion ($B0-$BF). The loaded 1.5 MB image is already padded to
   2 MB in memory, so the expansion is copied there.
4. Where a translation repoints the text engine with a different immediate operand (text banks, the message
   split, French's menu-label addresses), the instruction is declared `mod_operand` in `recomp/bank00.cfg`,
   `bank03.cfg` and `bank07.cfg`. The loader sets it to the value found in the patched image, so the routine
   stays compiled. Under region-paced timing these instructions run on the interpreter; English is unchanged
   (WRAM identical every frame, native share the same).
5. Italian moves the pointer table and the dictionary through long addresses, which cannot be switched. Those
   instructions stay stock, and `relocate_it` rebuilds both tables where the stock code reads them.
6. The engine then reselects native code against the loaded image. Up to snesrecomp `52ebe0c3` any language
   moved the same 526 compiled bodies to the interpreter (they were generated with a whole-image dependency),
   and native share of time on the Lua route went from 81.96% (English) to 81.10-81.12%. Since that version they
   stay native: with each of the four languages the boot log says `native bodies
   invalidated by the language: 0` and `excluded=0` (checked 2026-12-20).

## The Definitive Edition script

Only text comes from the hack's patch, never its code (`install_script` in `src/bof_lang.c`). The hack's gameplay
changes are separate switches: see [DEFINITIVE.md](DEFINITIVE.md).

- The hack keeps the game's message numbers, control codes and dictionary, but moves the messages to `$B0:9500`-
  `$B4:9C9F` with 24-bit pointers at `$B0:8000`, and rewrote the four routines that look a message up. Those routines
  stay the original's here. A hook at the end of each (`$80:B51E`, `$80:B5E7`, `$80:BC07`, `$83:D5C0`) puts the
  script's address in place of the one just read.
- The font, the letter-to-tile map, menu text and the 8-letter names inside the records come along. The other bytes of
  those records are game rules and stay.
- The field menu's picture labels go to `$B5:8000`, and the graphics table's entry for them points there.
- If any part cannot be installed, the whole script is taken back and the game plays in its original English.
- Native code stays native: the boot log says `excluded=0`.

### War of the Goddess in French (`fr-wotg`, 2026-12-25)

Bad Company's patch is the same hack in French, so it goes through the same routines and hooks. Only its text, font and
button labels are used: running with B, the changed fusions and its other gameplay changes are not. It differs in a few ways:

- It moved the word list, the menu strings and the item, gear and enemy names, and added code to read them there.
  `install_names_fr` puts those tables back where the original reads them. The menu strings are longer than their old
  place, so they stay in bank `$BF`, and three `mod_operand`s in `recomp/bank00.cfg` point the lookup there.
- Enemy names have 10 letters: a hook at `$80:D687` shows them, and the name in an attack's window starts two letters further left.
- Its font is laid out anew, so five places that draw a letter by tile number are switched (`bank03.cfg`, `bank07.cfg`).
- Spell names are English in the patch. Six of them still use two-letters-in-one cells that its font no longer has, which
  shows as blocks; here they are spelled with single letters ("Lightnin").
- A hero's name is typed on the original's letter grid, because the patch's grid needs its own cursor code.
- It has its own saves, in `saves/fr-wotg/`.

## Verification (2026-12-15)

The Lua route (new game to the field menu, with a battle, a save and a reload) passes in every language. The
name-entry segment knows the Spanish letter grid and French's letter codes. Screens from the opening were
checked by eye in each language: dialogue, accented letters and the file menu render correctly.

Changing the language in the settings menu was checked headlessly (`SNESRECOMP_SETTINGS_SCRIPT`): the row
shows the running language, marks a different choice NEXT LAUNCH, and writes `language.txt`. The route's save
and reload went to `saves/fr/save.srm` in French and `saves/save.srm` in English.

## Chinese, Japanese, Korean: text packs (trial)

A script with thousands of characters does not fit the game's 256-letter font. For those there is a trial that reads
dialogue from a text file and draws it with a font, both the player's own: [TEXT_PACKS.md](TEXT_PACKS.md).

## German: tried, then dropped (2026-12-15)

The German translation (snes-projects.de v1.10) was made to work and then taken out on purpose. It is not
supported.

- **It doesn't fit the loader's approach.** The other five translations are data: text, tables, font. German
  replaces the text engine with its own variable-width font code and grows the ROM to 3 MB. It worked by taking
  that code as is, on a cartridge grown through the host's `prepare_rom` hook, with a UPS reader in the loader.
- **The translators' code could only ever run interpreted.** Native share of time fell from 82% (English) to
  67%, and half of the interpreted work was German's own text routine at `$B0:80AD`. Compiling it would mean
  recompiling a patched ROM, which the toolkit deprecates, and putting the translators' code (C generated from
  their assembly) in this open-source repository, when their licence lets the patch be shared only unapplied,
  with its readme. The only clean way to make it native is an independent variable-width text renderer written
  from scratch: a large job for one language that already ran at full speed.
- **Not worth carrying.** Supporting it meant a second cartridge size, a second patch format and a language
  whose code paths the recompiler cannot cover, for no gain a player would feel.

The working version is in the history (commit 9f15c26, reverted in b6c5312) if this is ever revisited.
`tools/i18n/patch_scan.py --image` stays: it scans an already-patched image in any format.
