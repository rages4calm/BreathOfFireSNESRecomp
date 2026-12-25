# Replacement music (MSU-1 packs)

The game can play CD-quality recordings in place of its original music, one
file per song. Sound effects are not affected, and a song with no file plays
the original music, so a pack can cover only some songs.

## 1. Get a pack

No MSU-1 pack exists for the first Breath of Fire yet (checked 2026-12-15;
the packs on zeldix.net are for Breath of Fire II). Any pack made to the track
list below will work. The launcher's Music page lists known packs once there
are some; its button only opens the pack's download page.

A pack is a set of MSU-1 `.pcm` files: the 4 bytes `MSU1`, a 32-bit loop
point in samples, then 44.1 kHz 16-bit stereo audio. Each file name ends in
its track number (`bof-16.pcm`, `track16.pcm`, `16 - Starting the Journey.pcm`).

## 2. Import it

In the Companion Launcher, open **Music** and press **Import ZIP…** or
**Import folder…**. Every track is checked and copied into the `music` folder
beside the game. Nothing is renamed, patched or changed in the ROM. The page
says how many tracks were found, which songs have none (those play the original
music), and which files were not used.

### By hand

Put the `.pcm` files in a folder named `music` beside the game. Any file
prefix works; the game uses the prefix that most files share.
`SNESRECOMP_MSU1=<folder>` points the game at another folder for one run.

## 3. Go back to the original music

The launcher's **Use original music** switch, or **MUSIC: ORIGINAL** in the
in-game settings menu (Esc), plays the original music without removing the
pack. Both write `music.txt` beside the game (`original` or `pack`); the
choice applies the next time the game starts. **Remove pack** on the Music
page deletes the imported tracks.

## Track list

Track N is the game's song N (decimal; the game numbers its songs `$10`-`$44`,
so tracks run from 16 to 68). Song names are those of the official soundtrack
album (*Breath of Fire Original Soundtrack Special Box*, 2006, discs 1-2), as
RetroAchievements' notes for the game name them. "Scene" is where the game
plays the song, read from the game's code; blank where it is not yet traced.

| Track | Song | Album | Scene | Plays |
|---:|---|---|---|---|
| 16 | Starting the Journey | 1-06 | World map, act 1 | loops |
| 17 | Distant View | 1-22 | World map, act 2 | loops |
| 18 | Expedition | 2-11 | World map, act 3 | loops |
| 19 | Beginning of Battle | 1-10 | Battle | loops |
| 20 | Battling | 2-08 | Battle (later areas) | loops |
| 21 | A Brave General | 1-19 | Boss battle | loops |
| 22 | Emperor | — | Boss battle (special bosses) | loops |
| 23 | Day and Night | 1-07 | Towns (Romero, Tantar, Carmen, Spring, Camlon after their events) | loops |
| 24 | Gentle Breeze | 1-12 | | loops |
| 25 | Trade City | 2-06 | | loops |
| 26 | A Road | 2-01 | Gant, Spring (after their events) | loops |
| 27 | Profit | 1-08 | | loops |
| 28 | Small Hermitage | 1-25 | Prima inn, Carmen's house | loops |
| 29 | Strong Fortress | 1-14 | Camlon and Nabal castles | loops |
| 30 | Sleep | 1-13 | Jingle | once |
| 31 | White Dragon | 1-03 | | loops |
| 32 | Fate | 1-05 | Tock Top, Cerl's castle (vanished) | loops |
| 33 | Deep Forest | 1-20 | | loops |
| 34 | Culvert | 1-17 | Tock Top | loops |
| 35 | Skyscraper | 1-18 | | loops |
| 36 | Ancient Ruins | 2-14 | | loops |
| 37 | Dejection | 2-09 | Romero before the tower, Gant after Prima | loops |
| 38 | Victory Song | 1-11 | After a won battle | loops |
| 39 | Solution | 1-15 | Jingle | once |
| 40 | Bonds | 1-16 | Jingle | once |
| 41 | Flying | 2-16 | Flying on Nina | loops |
| 42 | Swimming | 2-07 | Tock Top (resolved) | loops |
| 43 | A Drunk's Life | 2-02 | | loops |
| 44 | A Powerful Emperor | 2-18 | | loops |
| 45 | Premature Death | 2-10 | | loops |
| 46 | Quickening | 1-04 | Carmen's time distortion, Cerl's castle (opened) | loops |
| 47 | Blood Relation | 1-01 | Opening | loops |
| 49 | Holy | 1-21 | Jingle | once |
| 50 | The Dragon Warrior | 1-02 | | loops |
| 51 | Dawn | 2-22 | | loops |
| 52 | Song and Dance | 2-13 | Tantar's wedding, Camlon's party | loops |
| 53 | Secret City | 2-03 | | loops |
| 54 | Fishing (success) | 1-23 | Jingle | once |
| 55 | Release | 1-24 | Jingle | once |
| 56 | Sand Palace | 2-04 | | loops |
| 57 | Sorrow | 1-09 | Romero's zombies, Carmen (Nicholai hurt) | loops |
| 58 | God's Footprints | 2-19 | Agua temple seal, Cerl's castle (locked) | loops |
| 59 | The Final Level | 2-20 | Agua temple seal room (after the keys) | loops |
| 60 | The Empire | 2-17 | | loops |
| 61 | (unused) | — | | loops |
| 62 | The Lost Hero | — | | loops |
| 63 | Return | 2-23 | | loops |
| 64 | Emergency | 2-15 | Stone robot attack; Prima inn after Gills; Nabal after the ship | loops |
| 65 | Memories | 2-05 | | loops |
| 66 | Music City | 2-12 | | loops |
| 67 | Rumbling | — | | loops |
| 68 | Great Achievement | 2-24 | | loops |

Song 48 (`$30`) is the game's silence and has no track. A looping track
repeats from its loop point; a "once" track plays to its end, after which the
game starts the next song itself.

## How it works

The game has no MSU-1 support of its own; `src/bof_music.c` adds it at run
time with three `mod_hook`s (snesrecomp `docs/MOD_HOOK.md`), armed only while
a pack is in use:

- Every song starts through one routine, `$0A:DDDE`. At `$0A:DDEC` the song is
  stored and its upload to the sound chip is next. With a track for it, the
  track starts and the chip uploads silence instead. The game's own record of
  the playing song stays the real one, so its logic and its saves see the
  same song numbers as without a pack.
- `$00:8494` hands the sound chip its next command. The track follows the
  driver's music commands, read from its command table: `$F0`/`$F2` stop,
  `$F3`/`$F4` pause and resume, `$F5`/`$F6` fade.
- `$00:8463` runs once a frame and steps a fade. Fade length was measured on
  the sound chip: rate `$0100` takes about 215 frames.
- A save state holds the track and its place. A rewind goes back to the track
  that played at that moment.

Checked with a fake pack of silent tracks (never a real one): the full test
route passes, with track starts, stops, missing-track fallbacks and fades
logged (`BOF_MUSIC_LOG=1`). Without a pack nothing is armed, and the game's
memory matches the reference on every frame.

With a pack the game is not frame-for-frame the same. Silence is a much
shorter upload than a real song, so a scene where a track starts can finish
loading a few frames sooner; in the test route the memory first differs the
frame after the first track starts, in the upload routine's own pointers. MSU-1
patches on real hardware skip the upload the same way. Nothing the player keeps
changes: story, items and saves follow the same rules. An input script timed by
frame number, recorded without a pack, can drift with one.

**RetroAchievements stay on with a pack.** Achievements check the game's story,
item and party memory, which follows the same rules with or without a pack,
and the song numbers in memory stay the real ones.
