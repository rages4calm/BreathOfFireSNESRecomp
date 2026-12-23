# RetroAchievements

The game earns the official
[Breath of Fire set on RetroAchievements](https://retroachievements.org/game/449)
while you play, in **Casual** mode.

## What you need

- **The USA ROM**, `Breath of Fire (USA).sfc` (MD5 `cdef890e99a0fb62c4d449d867c4244a`).
  It is the ROM this port is built on and one of the dumps RetroAchievements links
  to the set. Use it unpatched: translations are added separately (see
  [LANGUAGES.md](LANGUAGES.md)).
- A [retroachievements.org](https://retroachievements.org) account. No account yet?
  Make one at <https://retroachievements.org/createaccount.php>.
- An internet connection while you play.

## Signing in

1. Open **Breath of Fire Companion** (the launcher beside the game) and go to the
   **RetroAchievements** page.
2. Type your RetroAchievements user name and password and press **Sign in**.
3. Start the game as usual. A message shows how many achievements you have when the
   game starts, and each unlock appears the same way.

Your password is sent once, over HTTPS, to retroachievements.org to get a sign-in
token. It is never stored, shown or logged. Only your user name and that token are
kept, in `retroachievements.token` beside the game. Treat that file like a password:
anyone who has it can earn achievements as you.

**Signing out:** **Sign out** on the same page, or delete `retroachievements.token`.

**Turning it off without signing out:** untick **Use RetroAchievements** on that
page, or put `RetroAchievements = 0` under `[General]` in `config.ini`. Without a
token file the game never contacts RetroAchievements, whatever `config.ini` says.

## What to expect

- **Casual mode only.** RetroAchievements does not accept Hardcore from PC ports like
  this one: they have save states, rewind and run-ahead. Your unlocks count as Casual
  (softcore).
- **Internet needed.** Unlocks are sent as they happen. If the connection drops for a
  moment, the game says so and keeps retrying while you play.
- **No connection, a server error or a wrong ROM never stops the game.** You just
  play without achievements.

## What keeps it on and what turns it off

The defaults (English, the game's own music or a music pack, every display, sound
and controller setting) keep achievements working. A translation, the Definitive Edition's rewritten story, the
randomizer and Archipelago turn them off.

| Setting | Achievements | Why |
|---|---|---|
| Language: English | on | The set was written for the English game |
| Language: any translation | **off** for the session | A translation changes the text in memory the set was not written for; the game says `Achievements need the English game (playing in …)` |
| Definitive Edition: rewritten story | **off** for the session | It replaces the text, as a translation does |
| Definitive Edition: everything else | on | |
| Randomizer or Archipelago | **off** for the session | The items are not where the set expects them |
| Music pack (MSU-1) | on | Only the music changes; story, items and party memory follow the same rules, and the song numbers in memory stay the real ones ([MUSIC.md](MUSIC.md)) |
| Use original music | on | The game's own music |
| Display, sound, run-ahead, controller | on | Only the picture, sound or input changes |

The launcher shows the same rule: its RetroAchievements note and the Language page
say when a choice turns achievements off.

## How it works

The game runs as native code, not in an emulator, but its memory is the SNES memory
the set was written for. The official
[rcheevos](https://github.com/RetroAchievements/rcheevos) library
(`snesrecomp/third_party/rcheevos`) checks the set's conditions after every frame,
reading the SNES work RAM and the cartridge's save RAM. The game is recognised by your
ROM file itself, not by the copy in memory.

Requests go out with the User-Agent `BreathOfFireRecomp/<version> (Windows)` plus the
rcheevos version, and nothing about you or your computer. The launcher's sign-in
sends `BreathOfFireCompanion` instead. A build made with
`-DSNESRECOMP_DISABLE_RETROACHIEVEMENTS=ON` has no RetroAchievements code at all.

## Checks done

- RetroAchievements' own `gameid` lookup maps the USA ROM's MD5 to game 449.
- The launcher and the game read and write the same token file in the same format
  (user name, then token).
- What blocks achievements in the game (`src/bof_lang.c`, `src/bof_rando.c`, `src/bof_ap.c`) blocks them in the launcher
  too (`launcher/Conflicts.cs`), with the reason shown.
- With a music pack, the full test route passes its checkpoints and the song numbers
  in memory are the real ones.
- A live session on default settings (English, no music pack, no `config.ini`):
  signed in through the launcher, the game loaded the 59-achievement set for the USA
  ROM and showed the player's progress at start-up.
