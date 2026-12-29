# Breath of Fire Recomp

A native recompilation of **Breath of Fire** (USA), built on
[snesrecomp](https://github.com/RetroPortingToolKit/snesrecomp).

The game runs natively on Windows, Linux and Android from your own ROM, with options the
original never had. Settings live in the Breath of Fire Companion Launcher
(`launcher/`) and in the in-game settings menu.

**Breath of Fire Definitive Edition is supported, rewritten story included.** It is optional and takes one button:
see [Definitive Edition](#definitive-edition).

**Discord:** `chrono.trigger` (project author) · [**R.A.I.D. — Retro AI Development**](https://discord.gg/Ad9BwSzctP)

<p align="center">
  <img src="docs/images/world-map.png" alt="The world map near the waterfall in 16:9 widescreen" width="49%">
  <img src="docs/images/town.png" alt="A town in 16:9 widescreen" width="49%">
</p>
<p align="center">
  <img src="docs/images/battle.png" alt="A battle in 16:9 widescreen, the ground continuing to both edges" width="49%">
  <img src="docs/images/castle.png" alt="A castle interior in 16:9 widescreen" width="49%">
</p>

> **You must legally own a copy of the game.** No ROM data is distributed with
> this project, in the repository or in any release. The recompiled C is
> generated locally from your own copy and is never committed.

## Quick start (players)

1. Download the latest `breathoffire-x.y.z-windows-x64.zip` from
   [**Releases**](https://github.com/rages4calm/BreathOfFireSNESRecomp/releases/latest) and unzip it anywhere.
   Or install it from [**RecompLauncher**](https://recomplauncher.com).
2. Run **Breath of Fire Companion.exe**, pick your own **Breath of Fire (USA)** SNES ROM (`.sfc`/`.smc`) and
   press **Play**.
3. Change settings in the Companion, or **while playing with Esc** (or **Select+L** on a controller): see
   [Controls and the in-game menu](#controls-and-the-in-game-menu). Updates come
   from the Companion's **Update** button and keep your saves and settings.

Windows 10/11, 64-bit. Questions people ask a lot are answered in the [FAQ](#faq).

**Linux and Steam Deck:** download the `.AppImage` or the `linux-x64.zip`. **Android:** download the `android-arm64.apk`.
The newest Android file is in [**0.3.37**](https://github.com/rages4calm/BreathOfFireSNESRecomp/releases/tag/v0.3.37), the newest Linux files are in
[**0.3.34**](https://github.com/rages4calm/BreathOfFireSNESRecomp/releases/tag/v0.3.34): a release that changes nothing for them is Windows only. The steps are in
[docs/LINUX_ANDROID.md](docs/LINUX_ANDROID.md).

## Definitive Edition

**Yes, it is supported**, on Windows, Linux and Android. The rewritten story, the art and all the gameplay changes of
the **Breath of Fire Definitive Edition** fan hack (version 4.1) are optional. Take all of it or only the parts you like.

1. Download the Definitive Edition **4.1** patch and extract it, so you have the `.ips` file.
2. In the Companion open **Definitive Edition** (second page) and press **Set up Definitive Edition**. Choose the `.ips`.
3. Press **Play**.

- **Do not patch your ROM.** Pick your original USA ROM as usual; the game reads the patch by itself.
- **Your saves carry on**, both ways.
- **Want the changes but the original story?** Press **Only the gameplay, keep the original story**. That needs no `.ips`,
  and RetroAchievements keep working.
- **Changed your mind?** Each part has its own switch, and **Back to the original game** turns them all off.
- Only the rewritten story turns RetroAchievements off. The patch is not included; it is the hack authors' work.

What each part does: [docs/DEFINITIVE.md](docs/DEFINITIVE.md).

## What works together

Almost everything can be mixed. The Companion greys out a setting that cannot work with your other choices and says why.
The full list is in [docs/COMPATIBILITY.md](docs/COMPATIBILITY.md). The ones people ask about:

| | RetroAchievements | Rewritten story | Definitive gameplay and art | Randomizer | Archipelago |
|---|---|---|---|---|---|
| **English (original story)** | yes | - | yes | yes | yes |
| **Rewritten story** | no | - | yes | yes | not tested |
| **Translation** (Portuguese, Spanish, French, Italian) | no | no, one script at a time | yes, but item and enemy names are English only | yes | not tested |
| **Randomizer** | no | yes | yes, shuffled chests and shops win | - | no, one or the other |
| **Archipelago** | no | not tested | yes, shuffled chests win | no, one or the other | - |
| **GBA battle UI and portraits** | yes | yes | yes, GBA portraits replace the hack's | yes | yes |
| **Music packs, widescreen, shaders** | yes | yes | yes | yes | yes |

## Controls and the in-game menu

> **Press Esc in game** (or **Select+L** on a controller) for the **in-game settings menu**. Nearly everything
> in the Companion is also there: display, widescreen, shaders, text speed, battles, music and the jukebox,
> the Field Guide, gameplay switches, language and more, changed while you play. **Controls**, near
> the bottom, changes every key and controller button. A few things, like the ROM and updates, are in the
> Companion only.

You can change the keys and buttons in the game (Esc, then **Controls**) or in the Companion (**Keyboard**,
**Controllers** and **Hotkeys** pages). Controllers work as plugged in: see [docs/CONTROLS.md](docs/CONTROLS.md) for handhelds and the A/B
layout.

| Keyboard | SNES button | | Hotkey | Default |
|---|---|---|---|---|
| Arrow keys | D-pad | | **In-game settings** | **Esc** |
| X | A (confirm) | | Field Guide (automap, bestiary) | M |
| Z | B (cancel, hold to run) | | Fast-forward (hold) | Tab |
| S | X (menu) | | Rewind | F8 |
| A | Y | | Save state, slots 1-4 | Shift+F1 to Shift+F4 |
| C / V | L / R | | Load state, slots 1-4 | F1 to F4 |
| Enter | Start | | Save-state menu, all slots | F7 |
| Right Shift | Select | | Pause / pause and dim | Shift+P / P |
| Q / E | Party rotate (if on) | | Window or fullscreen | Alt+Enter |
| | | | Window size | Ctrl+Up / Ctrl+Down |
| | | | Volume | Keypad + / Keypad - |
| | | | Screenshot | Print Screen |
| | | | Report a problem | F9 |
| | | | Show speed | F |
| | | | Reset | Ctrl+R |

**On a controller:** **Select+L** opens the in-game settings, **Select+R** the save-state menu, **Select+R3**
rewinds, and **L3 / R3** rotate the party when Party rotate is on. All of these can be moved to other buttons on
the **Controllers** page, under **Shortcuts**. **Fast-forward**, **Save state**, **Load state** and the **Field Guide**
can be put on a button there too; they have none until you choose one.

## Screenshots

<p align="center">
  <img src="docs/images/settings-menu.png" alt="The in-game settings menu: display, shader, colour filter and audio rows" width="49%">
  <img src="docs/images/field-guide-map.png" alt="The Field Guide automap of a dungeon floor, with exits, chests and blocked ways counted" width="49%">
</p>
<p align="center">
  <img src="docs/images/field-guide-bestiary.png" alt="The Field Guide bestiary: level, HP, AP, EXP, gold and drop chances for each enemy met" width="49%">
  <img src="docs/images/definitive-names.png" alt="The bag with Definitive names on: Antidote, MultiVit, Moontear and Teardrop in full, with counts, and gear with its type icon" width="49%">
</p>
<p align="center">
  <img src="docs/images/battle-kaiser-damage.png" alt="Kaiser Ryu, gold-haired, hits a D-Flea for 1302 damage with the damage cap lifted" width="49%">
  <img src="docs/images/kaiser-drogen.png" alt="Kaiser Ryu with gold hair in Drogen after the ending" width="49%">
</p>
<p align="center">
  <img src="docs/images/gba-ui-commands.png" alt="The optional GBA battle UI: Ryu's portrait and level header, the GBA command window with FGHT highlighted and AUTO and RUN at the sides, and the four GBA party panels along the bottom" width="49%">
  <img src="docs/images/gba-ui-spells.png" alt="The optional GBA battle UI: the spell list in a gold-framed blue gradient window in the GBA font" width="49%">
</p>
<p align="center">
  <img src="docs/images/gba-ui-target.png" alt="The optional GBA battle UI: the targeted enemy's name in a GBA window, with the four GBA party panels below" width="49%">
  <img src="docs/images/gba-portraits.png" alt="The SNES field menu's party list with the optional GBA portraits" width="49%">
</p>
<p align="center">
  <img src="docs/images/ultrawide-32-9.png" alt="The world map by the waterfall at 32:9 ultrawide" width="98%">
</p>
<p align="center">
  <img src="docs/images/shader-compare.png" alt="The same spot of the world map with no shader, with CRT Soft and with CRT-Royale" width="98%">
</p>

The widescreen shots are the game's own picture at 16:9 (no shader); the menus are shown as they appear in play.
The ultrawide shot is the same game at 32:9. The shader strip is one frame at full size: no shader, **CRT Soft**
(built in) and **CRT-Royale** (ready-built release). The Kaiser battle shot has the stat and damage uncap on
(Ryu's ATK was raised for the picture). The three GBA battle shots are the optional **GBA battle UI**, and the menu
shot the optional **GBA portraits**, both with **GBA colours: Corrected** (the default), drawn from the
player's own GBA ROM (none of its data is in this repository or the download).

## Features

Everything below is optional unless it says otherwise. With every switch off the game plays exactly as
the original. Every setting is in the **Breath of Fire Companion** launcher and/or the in-game settings
menu (Esc, or Select+L on a pad); you never have to edit a config file.

### Picture and display
- **Widescreen, 16:9 up to 32:9.** Towns, dungeons and the world map are widened from the game's own map
  data (nothing is guessed or stretched), and objects past the old screen edge stay alive so nothing pops
  in. Battles continue their ground, walls and slopes to the screen edge with the scene's own tiles (or, if you prefer, a soft blur or black); menus and story
  scenes stay 4:3. Widescreen shape and pixel shape are selectable.
- **Stretch to fill the screen** (off by default): no black bars, but everything looks wider. Meant for playing with
  Widescreen off.
- **Smooth motion** on 75/120/144/240 Hz and variable-refresh screens: in-between pictures with the map
  and characters moved part of the way, at sub-pixel steps, so walking and scrolling glide. Nothing is
  blended. Run-ahead cancels its one frame of lag.
- **Shaders:** eight built-in presets (CRT soft, LCD grid, HQ2x/HQ4x, xBRZ, sharp, warm composite) and,
  in the ready-built release, RetroArch's CRT-Royale, crt-guest-advanced, crt-geom, crt-easymode, ScaleFX
  and Blargg NTSC through librashader. All work in 4:3 and widescreen.
- **Colour-blind filters** (correct or simulate protan, deutan, tritan) with a live before/after split.
- **Palette packs:** human-made recolours of characters and enemies, applied to the picture only
  ([docs/PALETTE_PACKS.md](docs/PALETTE_PACKS.md)).
- **GBA battle UI** (optional): the Game Boy Advance version's battle look: party panels (portraits, gold
  HP/AP numbers, red and green bars), the command window with its lavender highlight, the portrait-and-level
  header, and gold-framed gradient windows in the GBA font for messages, names and lists. Uses your own Breath of Fire (USA) GBA ROM, chosen in the Companion
  or the in-game settings; no GBA data is included ([docs/GBA_BATTLE_UI.md](docs/GBA_BATTLE_UI.md)).
  **GBA colours:** Corrected (default) tones the GBA art down for modern screens, since it was made for the
  GBA's unlit screen; As on the GBA keeps the ROM's colours.
- **GBA portraits** (optional, Portraits: SNES / GBA): the GBA version's faces in the menus' party list, Equip,
  Magic, ST, Order and Swap, same size and place as the SNES faces; works with either battle look. Same GBA ROM
  ([docs/GBA_BATTLE_UI.md](docs/GBA_BATTLE_UI.md#gba-portraits-in-the-snes-menus)).
- **GBA icons** (optional, Icons: SNES / GBA): the GBA version's item, gear and spell icons in every list, and in
  GBA-look battles its line about what each spell does. Same GBA ROM
  ([docs/GBA_BATTLE_UI.md](docs/GBA_BATTLE_UI.md#gba-icons-in-the-lists)).

### Play
- **Text speed:** Original, Fast or Instant.
- **Hold to run:** hold B to walk at twice the speed; followers keep in line, events keep their timing.
- **Battle speed:** attacks, spells and enemy turns at 2x, 3x or 4x, while battle menus and messages keep their
  normal speed. Nothing outside battles changes, and there is no button to hold.
- **Battle options:** random battles on/off (bosses and story battles still happen), encounter rate
  1/4x to 16x, EXP and gold multipliers up to 16x (2x EXP and 3x gold match the GBA version),
  a separate EXP multiplier for bosses,
  and a drop rate multiplier up to 16x.
- **Save anywhere:** save states (F7 opens the menu with every slot; Shift+F1-F4 save, F1-F4 load) and "Resume where you left off". Loading a state
  never changes the saves you made in the game.
- **Fast-forward with clean music:** turbo runs the game fast while the music keeps playing normally
  instead of clicking.
- **Mouse in menus:** hover and click in the game's own menus (the game moves its own cursor).
- **Confirm button:** confirm with B (Nintendo layout, the original) or A (Xbox layout) on a controller; any
  pad SDL knows works, plugged in at any time ([docs/CONTROLS.md](docs/CONTROLS.md)).

### Menus and information
- **Shop compare:** the ATK/DEF change for every member who can wear the highlighted item, and how many
  you already own. From 16:9 it sits in the right widescreen margin, clear of the shop's own windows.
- **Equip compare:** green/red stat changes for any gear. **Take off gear** (optional): an empty place in the list
  takes off a weapon, shield, armour or helmet, as the original does for accessories.
- **Status:** EXP to the next level. **Magic:** spell info. **Help:** accessory effect lines (e.g. ATK +10).
- **Items:** full 64-slot bag from the start, SORT ITEMS NOW and optional auto-sort.
- **Enemy HP bars** (or bars and numbers) in battle.
- **Field Guide (M):** an automap of every room you've visited with opened and unopened chests, the whole
  world map with its places, a bestiary that fills in as you fight, and your own "return later" notes.

### Gameplay switches (design choices, all off by default)
- **Shared EXP:** every member gets the full EXP of a battle, reserve included.
- **Uncapped damage and stats:** damage up to 9,999 and ATK/DEF up to 999.
- **Party rotate:** R3 / L3 on a controller, E / Q on the keyboard (change them in the game or the launcher), like the GBA release.
- **Bug fixes** for known original-game bugs: Nina's EXP curve and the high-ATK damage wrap-around
  ([docs/BUGFIXES.md](docs/BUGFIXES.md)).

### Definitive Edition switches (all off by default)
The parts of the **Breath of Fire Definitive Edition** fan hack, as switches on the original game. How to turn
them on: [Definitive Edition](#definitive-edition). Details in [docs/DEFINITIVE.md](docs/DEFINITIVE.md).
- **Rewritten story:** the hack's whole new script, read from your own 4.1 `.ips`. It uses your normal saves.
- **Definitive art:** the hack's portraits, sprite touch-ups and colours, from the same `.ips`.
- **Definitive levels:** its faster EXP table, its stat growth, and higher levels for members who join later.
- **Definitive names:** full item, gear and enemy names (Antidote, Moontear, MultiVit...) instead of the
  original abbreviations, and gear named with a type icon (sword, bow, shield, helmet...) plus a word,
  drawn in the game's own font.
- **Definitive balance:** the hack's battle math, the Breath of Fire 3/4 style element weaknesses and
  resistances, Wisdom scaling for spells, new spell lists and AP costs, dragon form and breath costs,
  two-hit weapons, the reworked accessories, enemy stats, and the hack's shop, flea market and chest stock.
  Stats update the moment you flip it, and turning it off gives back the original numbers.
- **Definitive field changes:** the Prima and Ocean Floor warps, the woods for Karn fusions, the ripple
  effect on Arad and Prima interiors, the Camlon rubble and the Scande shortcut.
- **Karn fusion order:** the hack's fusion order (Debo and Shin swapped), damage multipliers included.
- **Continue after the ending (New Game+):** after the credits you are back in Drogen with your party, levels,
  items and gold instead of the title screen, and Ryu has his Kaiser form: gold hair, doubled ATK and DEF, INT and
  ACT 255, and no sleep or silence. Kaiser stays through saves and save states, and turning the switch on or off
  recolours him at once.
- **Shared EXP: Definitive pool** and **party rotate with L and R**, as extra choices of the existing options.
- **Still native:** names, balance and fusion order change the game's data through the engine's guarded image
  edit, so all compiled code keeps running natively with any of these switches on.

### Randomizer and multiworld
- **Randomizer:** a seeded "safe shuffle" of chests, hidden spots, fishing catches and shop stock. Key
  items never move, so every seed can be finished ([docs/RANDOMIZER.md](docs/RANDOMIZER.md)).
- **Archipelago multiworld:** play Breath of Fire in an Archipelago game with other players. The client is
  built in, and 350 containers, hidden spots and fishing spots are in the pool, with real names and DeathLink.
  The world (`archipelago\bof.apworld` 0.3.0, which the Companion installs) generates without a ROM, so rooms
  can be hosted on archipelago.gg ([docs/ARCHIPELAGO.md](docs/ARCHIPELAGO.md)).
  - **Key items in the multiworld:** 14 story items (Tablet, Fife, Pass, the Dragon gear and more) can turn up
    in other players' worlds, with logic that follows the story, so every seed can be finished. One that
    arrives early waits and joins your bag at its point in the story. **Key items: Vanilla** on the launcher's
    Archipelago page keeps them in their usual places.
  - **Game-styled messages** for what you send and receive, with other players' items under their real names.
  - **Compressed connection:** the client speaks the WebSocket compression Archipelago's server asks for.
  - **Launcher page:** short setup steps at the top, **What to do next** (checks each step and names the next
    one), **Install Breath of Fire into Archipelago**, **Save player YAML** and **Test connection**, each showing
    its result on its own card next to the settings it uses.

### Music and sound
- **Music packs:** MSU-1-style audio tracks in place of the sound chip's songs ([docs/MUSIC.md](docs/MUSIC.md)).
- **Jukebox:** play any song from the game, in the Esc menu or the Companion ([docs/JUKEBOX.md](docs/JUKEBOX.md)).

### Languages and accessibility
- **Fan translations from your own patch:** Portuguese (Brazil), Spanish, French (two) and Italian. The game
  applies the patch in memory and never changes your ROM ([docs/LANGUAGES.md](docs/LANGUAGES.md)).
- **Read dialogue aloud** (text-to-speech) with rate, voice and on-screen captions. The voice list includes
  the voices added in Windows *Settings > Time & language > Speech* (for example Microsoft Maria for Portuguese
  (Brazil)), each shown with its language. With a translation and the voice on Default, a voice of that
  language is used when one is installed. Each translation's accented letters (and French's own letter codes)
  are read as the real letters, so "você" is spoken as written.
- **Screen wave effects: Off** holds the rippling maps (the underwater places, a misty forest, the lava rooms)
  and story-scene wobbles still, for players who get motion sick. On by default.
- **Reduce flashing: On** dims the picture when a spell, a hit or a scene flashes the screen, so it brightens
  slowly instead. Off by default. It lowers the risk for photosensitive players, but it cannot promise that the
  game is safe: small flashing areas stay, and it has not been certified. If flashing lights are dangerous for
  you, please ask your doctor first.
- **Colour filter** for red-green or blue-yellow colour blindness, with adjustable strength.

### Tracking
- **RetroAchievements** for the English game ([docs/RETROACHIEVEMENTS.md](docs/RETROACHIEVEMENTS.md)).
- **Lifetime stats** per save and overall, and a **speedrun timer** (game time and real time, splits).

### The Companion launcher
- Every setting above, key and button rebinding, shaders, music and translation management, the jukebox,
  and **built-in updates** that keep your folder, saves, settings, music and languages.

## FAQ

**Is this an emulator?** No. The game's code was translated to C and compiled into a normal program for Windows, Linux and Android,
so it runs natively. That is what makes widescreen, smooth motion and the extras possible.

**Do I need the ROM? Is the game included?** You need your own **Breath of Fire (USA)** SNES ROM. Nothing from
the game is in the download or this repository. Other regions and hacked ROMs are refused, because the program
is built from the USA cartridge's code.

**Are there cheats?** There are no Game Genie or Action Replay codes (they patch the original code, which no
longer runs here). The same jobs are done by settings: **God mode**, **Max stats**, **EXP up to the maximum**, **gold up to 16x**, **random battles off** or an
**encounter rate** from 1/4x to 16x, **uncapped damage and stats**, **Shared EXP**, a **full 64-slot bag**,
**save states anywhere** and **fast-forward**. All are off by default.

**Can I use my old save, or a Definitive Edition hack save?** Yes for a normal SNES battery save: copy your
emulator's `.srm` into the `saves` folder as `save.srm`. Saves from the Definitive Edition hack load the same
way; a player has confirmed a v4.0 save works. Turn the Definitive switches on so your items show their
Definitive names. Back the file up first.

**Why was the very first start slow?** The game is one large unsigned program, and Windows Defender scans it
in full the first time it runs (and again after each update). Later starts take a second or two.

**Does it support the Definitive Edition, with the rewritten story?** Yes, all of it, as options. Open the Companion's
**Definitive Edition** page and press **Set up Definitive Edition**: see [Definitive Edition](#definitive-edition).

**I start the game with RecompLauncher or Quiver. Where are my settings and saves?** In the `recompdata` folder inside
the game's folder. From version 0.3.25 the Companion uses them too. If there are saves in both places, it asks which to
use (**Game** page, **Settings and saves**) and changes neither.

**Can I use my already patched Definitive Edition ROM?** No. Pick the original USA ROM and give the Companion the `.ips`
instead. The result is the same, and you can turn the parts on and off.

**Which options can't be used together?** Few. The Companion greys them out with the reason; the table is under
[What works together](#what-works-together).

**Does my controller work? Can I swap A and B?** Any controller SDL knows works, including Xbox, PlayStation,
Switch and handhelds like the ROG Ally or Steam Deck in Windows, plugged in at any time. Every button and key
can be rebound in the Companion. **Confirm button** chooses B (Nintendo, the original) or A (Xbox). See
[docs/CONTROLS.md](docs/CONTROLS.md).

**What is AP / Archipelago?** Archipelago is a multiworld randomizer: several people play their own games and
the items are shuffled between all of them. Support is built into the game, no extra client needed. See
[docs/ARCHIPELAGO.md](docs/ARCHIPELAGO.md).

**How are battles widescreen?** The game builds each battle's ground as one fixed 256-pixel-wide picture with no
art past its edges, so the sides are made up from that picture's own tiles, following the slope of its walls. Very wide
screens (32:9) show some repetition near the edges. Prefer the old look? **Battle sides** in the Companion or the Esc menu: Art, Blur or Black.
Under the battle, the game draws its menus on black, as on the console.

**Some screens go back to 4:3 for a moment. Is that a bug?** No. Before widening, every frame is checked
against the map, and anything that can't be widened correctly (menus drawn over the map, fades, room changes) is
shown in 4:3 rather than drawn wrong.

**Can I turn off the wavy screen effect?** Yes: **Screen wave effects: Off** (Companion Accessibility page or
the Esc menu) holds the ripple of Arad, Prima, the Ocean Floor and the other rippling places still.

**Can I have the GBA version's battle screen?** Yes, as an option: the GBA party panels, command window and
windows. It needs your own Breath of Fire (USA) **GBA** ROM, because none of its art is included. Only the
battle interface changes; sprites, music and the rest of the game stay SNES. See
[docs/GBA_BATTLE_UI.md](docs/GBA_BATTLE_UI.md).

**Are there item descriptions?** Yes. Pick **?** (Help) in the item menu to see what an item does, with the
accessory effects spelled out (e.g. ATK +10). With **Definitive names** on, items also have full names.

**Is there an English retranslation?** There is a rewritten one. The English script is the original by default;
the Definitive Edition's rewritten story is [one button away](#definitive-edition) if you have the hack's 4.1 `.ips`. Fan translations into Portuguese, Spanish, French and
Italian can be applied from your own patch ([docs/LANGUAGES.md](docs/LANGUAGES.md)).

**Does it change the story or the game's difficulty?** Not unless you turn something on. With every switch
off it plays exactly like the original, bugs included (the [bug fixes](docs/BUGFIXES.md) are a switch too).

**Linux, Steam Deck, Android, Mac?** There are Linux (64-bit PC) and Android (64-bit ARM, Android 8 or newer)
builds, both with the Companion launcher and the same features as Windows apart from what a phone has no use for;
see [docs/LINUX_ANDROID.md](docs/LINUX_ANDROID.md). They are new and have been tested far less than the Windows
build, so [reports](https://github.com/rages4calm/BreathOfFireSNESRecomp/issues) are welcome. No Mac build.

**Was AI used?** Yes. The code, tools and docs were written with Claude. The game's graphics, music and text
are Capcom's originals, read from your own ROM.

**Where do I report a bug or ask something?** [Open an issue](https://github.com/rages4calm/BreathOfFireSNESRecomp/issues),
or find us on Discord (below).

**Something went wrong while I was playing. How do I show you?** Press **F9**, or open the in-game settings and choose
**Report a problem**. Write or pick what is wrong and save. You get one zip in the `reports` folder, with a picture, a
save state and the last seconds of play, so we can see the same thing. It never holds your ROM, and account names,
passwords and folders are left out. The game sends nothing: send the file to **chrono.trigger** on Discord in a
private message, and please don't attach it to a public issue.

## ROM identity

| | |
|---|---|
| File | `Breath of Fire (USA).sfc` |
| Publisher | Capcom |
| Developer | — |
| Year | 1994 |
| Mapping | lorom |
| Region | USA (North America) |
| Coprocessor | none |
| CRC32 | `c788b696` |
| SHA-256 | `cbc496a7879ba78f32c51c3df4ba1a1a42f17d78d48a39ea9c709d1ad18cb8df` |

`tools/regen.sh` refuses to run against anything else, so a mismatched
revision fails immediately instead of producing subtly wrong output.

## Build

```sh
git submodule update --init --recursive
bash tools/regen.sh --rom /path/to/Breath of Fire (USA).sfc
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```

The ROM does not have to live in the repository — keeping it on your own
drive is the better habit, and `SNESRECOMP_ROM` sets the path once for a
shell. Without either, `tools/regen.sh` finds `Breath of Fire (USA).sfc` at the repo root,
then the path the setup wizard recorded in `rom.cfg`; `.gitignore` blocks
both from ever being committed.

`tools/regen.sh` verifies the ROM, generates `src/gen/*.c`, and re-syncs
`recomp/funcs.h`. Re-run it whenever you change anything under `recomp/`.

The RetroArch slang shaders are optional third-party files, not part of this
repository: `bash tools/shaders/fetch_slang.sh` downloads librashader and the
needed slang-shaders folders into `third_party/`, and configuring with
`-DSNESRECOMP_LIBRASHADER=ON` copies them beside the game.

A ready-built Windows release (game, Companion, shaders, docs; never a ROM) is
made with `BOF_ROM=/path/to/rom scripts/package_release.sh`, which writes
`dist/breathoffire-<version>-windows-x64.zip`, its `.sha256`, and
`recomplauncher.json` for RecompLauncher.

Release builds are trained on real play first (`tools/pgo/train.py` has the
steps): measured on walks and battles outside the training, the same pictures
for about 17% less processor time. Train again after each regen; the packaging
script refuses an outdated profile. Only the Windows build has been measured.

## Run

```sh
./build/BreathOfFireSNESRecomp                     # launcher picks the ROM
./build/BreathOfFireSNESRecomp /path/to/Breath of Fire (USA).sfc # or name it and skip the launcher
```

With no ROM on the command line the game opens the ROM cached in `rom.cfg` beside the executable,
or asks for one with a native file picker. Settings live in the Companion Launcher (`launcher/`)
and the in-game settings menu. This project does not use recomp-ui.

Either way the ROM is checked against the digests above before anything boots
— a dump that could not have produced this build is refused at the door rather
than mis-executing ten frames in.

## Layout

| Path | What lives there |
|---|---|
| `recomp/` | Analysis input: `bank*.cfg`, `symbols.toml`, generated `funcs.h` |
| `rom_identity.txt` | ROM digests — read by the build, `tools/regen.sh` and CI |
| `src/` | Host code you own: `main.c`, `game_rtl.c` |
| `src/gen/` | Generated C. Never committed — regenerate locally |
| `snesrecomp/` | Framework submodule (owns `lib/recomp-net`, `lib/retcomm-rbengine`) |
| `tools/` | `regen.sh` — the ROM → C pipeline; `widescreen/`, `playtest/`, `route/` — headless test tools |
| `scripts/` | `package_release.sh` — player-facing Windows zip; `package_linux.sh` — Linux zip and AppImage; `package_android.sh` — APK |
| `framework_pins.txt` | Exact framework commits this project was scaffolded against |

## Multiplayer

Single player.

## Credits

This project stands on other people's work. Thank you to all of them.

**Framework and tools**
- [snesrecomp](https://github.com/RetroPortingToolKit/snesrecomp) by mstan and contributors, the static
  recompilation framework this port is built on (this project uses [a fork](https://github.com/rages4calm/snesrecomp)).
- [SDL](https://github.com/libsdl-org/SDL) (window, input, audio) and [curl](https://curl.se/) (Archipelago connection); on Linux and Android also [Mbed TLS](https://github.com/Mbed-TLS/mbedtls) and [zlib](https://zlib.net/).
- The **Breath of Fire Companion** launcher is built on [companion-launcher](https://github.com/rages4calm/companion-launcher).

**Fan work used or reimplemented**
- [Breath of Fire Definitive Edition](https://www.romhacking.net/hacks/7597/), the fan hack (built on the
  *War of the Goddess* hack) whose item, gear and enemy names, gear icons and gameplay ideas the
  Definitive switches reimplement. Its rewritten script and art are not included: the game reads them from
  your own copy of the patch if you choose them.
- **GBA battle UI (optional):** the look of *Breath of Fire* for Game Boy Advance (Capcom, 2001), read at
  runtime from **your own** Breath of Fire (USA) GBA ROM. No GBA data is included. Asset locations were worked
  out with the help of [Normmatt/bof](https://github.com/Normmatt/bof), the GBA disassembly, as a research reference.
- Translations, applied from the player's own patch: **Hexagon Traduções** (Portuguese, Brazil),
  **Vegetal Translations** (Spanish), **Terminus Traduction** and **Bad Company** (French) and **Clomax** (Italian).

**Shaders**
- [stb_truetype](https://github.com/nothings/stb) by Sean Barrett (public domain or MIT) reads the font of a text pack.
- [librashader](https://github.com/SnowflakePowered/librashader) and libretro's
  [slang-shaders](https://github.com/libretro/slang-shaders): CRT-Royale (TroggleMonkey), crt-guest-advanced
  (guest(r)), crt-geom (cgwg), crt-easymode (EasyMode), ScaleFX (Sp00kyFox) and the NTSC filter (blargg).
- The ideas behind the built-in presets: hqx (Maxim Stepin) and xBRZ (Zenju).

**Services**
- [RetroAchievements](https://retroachievements.org/) and the achievement set's authors.
- [Archipelago](https://archipelago.gg/), the multiworld randomizer; its EarthBound client showed how a SNES
  game should behave in a multiworld.

**Other ports studied for ideas** (no code copied)
- [Ship of Harkinian](https://github.com/HarbourMasters/Shipwright): speedrun splits and gameplay stats.
- [Zelda64Recomp](https://github.com/Zelda64Recomp/Zelda64Recomp): what players expect from a recomp.
- [zelda3](https://github.com/snesrev/zelda3): checking a port against the game's own timing.
- [beyond-oasis-recomp](https://github.com/OriginalSwayze/beyond-oasis-recomp): the jukebox.
- [ogre-battle-native](https://github.com/rue9x/ogre-battle-native): music mode and mouse in menus.
- [Lufia2SNESRecomp](https://github.com/Cellenseres/Lufia2SNESRecomp): drawing panels over the game.
- [LiveSplit](https://github.com/LiveSplit/LiveSplit): the splits format.
- [Final Fantasy Mystic Quest recomp](https://github.com/rages4calm/FinalFantasyMysticQuestSNESRecomp): the
  playtest diagnostics and widescreen lessons.
- Capcom's Game Boy Advance release: running and rotating the party.

Breath of Fire is © Capcom. This project is not affiliated with or endorsed by Capcom.

## Community and contact

Discord: **chrono.trigger**

[**R.A.I.D. — Retro AI Development**](https://discord.gg/Ad9BwSzctP) · a Discord for AI-assisted retro reverse-engineering, decomp & recomp. I post my work there; join to discuss this project and the others.

[**Gaia Labs**](https://discord.gg/kmcDSSrYXD) · prefer games the old-fashioned way, with disassembly and ROM hacks? Check out my friends' Discord.

## License

This project's own source is under the license in `LICENSE`. The framework
carries its own terms — see `snesrecomp/LICENSE` and
`snesrecomp/THIRD_PARTY_ATTRIBUTION.md`. Neither covers the game data, which
is not distributed here.
