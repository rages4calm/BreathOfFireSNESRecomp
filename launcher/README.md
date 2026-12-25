# Breath of Fire Companion

The game's launcher, built on the shared Companion Launcher packages (0.8.2). It changes the
game's own files beside the executable and nothing else.

| Page | What it does | Game file |
|---|---|---|
| Play | Checks the ROM is the USA one, then starts the game | — |
| Game | The game folder and your ROM (read, never copied or changed) | launcher settings |
| Display, Audio | Window, scale, pixel shape, smoothing, vsync, run-ahead, sound, volume | `config.ini` |
| Controller | Pad buttons and stick deadzone | `config.ini` `[GamepadMap]`, `[Controller]` |
| RetroAchievements | Sign in, on/off, progress | `retroachievements.token`, `config.ini` |
| Music | Import an MSU-1 pack (ZIP or folder, any file names), remove it, "Use original music" | `music/bof-<n>.pcm`, `music.txt` |
| Language | Pick the language, add a translation patch you own | `language.txt`, `languages/*.ips` |
| Randomizer | On/off, seed (free text), new random seed, preset, Custom's hidden/fishing/trapped rows ([docs/RANDOMIZER.md](../docs/RANDOMIZER.md)) | `randomizer.ini` |
| Saves | Back up and restore | `saves/` (each translation's `saves/<code>/` too) |

The Controller page lists and tests pads through `SDL3.dll` beside the game, built from the same SDL3 the game
uses, so it sees what the game sees: XInput pads, DirectInput and HID gamepads SDL knows, Steam Input's virtual
pads, and pads plugged in or switched on while the launcher is open. A handheld's built-in controls (ROG Ally,
Legion Go) appear when they are in gamepad mode; in a mode that makes them a keyboard and mouse, no program sees
a controller.

Only keys the game reads are written, and only when they changed; comments, order
and unknown keys in `config.ini` stay as they were. Settings are refused while the
game is running, because the game saves its own settings when it closes.

The rules the pages follow are the game's own: the track list is
[docs/MUSIC.md](../docs/MUSIC.md), the translation table mirrors `src/bof_lang.c`
([docs/LANGUAGES.md](../docs/LANGUAGES.md)), and achievements are off only for a
translation ([docs/RETROACHIEVEMENTS.md](../docs/RETROACHIEVEMENTS.md)).

## Build

The packages come from a local feed: by default `../../CompanionLauncher/packages`,
a Companion Launcher checkout beside this repository (see `nuget.config`).

```sh
cd launcher
dotnet build -c Release
```

`Breath of Fire Companion.exe` finds the game in its own folder or a folder above
it; `--game <folder>` opens on another copy.

## Tests

```sh
cd launcher/tests
dotnet run -c Release
```

Runs on a temporary game folder with synthetic files only: settings round trips,
the RetroAchievements rules, IPS records, silent made-up music tracks under foreign
names, controller export and saves. Three optional variables add checks against your
own files, which are read in place and never copied:

- `BOF_ROM` — your USA ROM: ROM check, game 449 and its hash, the launch command.
- `BOF_LANGUAGES` — a folder holding the seven patches: each is
  recognised by what it produces.
- `BOF_EXE` — the built game: it is started headless and silent for 120 frames and
  must find exactly the tracks the launcher imported.

`"Breath of Fire Companion.exe" --game <folder> --smoke-test <new folder>` renders
every page to PNG without showing a window.
