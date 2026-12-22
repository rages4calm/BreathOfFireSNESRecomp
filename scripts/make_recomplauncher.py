"""make_recomplauncher.py DEFAULT_INI OUT_JSON

Writes recomplauncher.json for the ready-built release: the player's USA ROM is checked by size and
CRC32, and start runs the game with it. RecompLauncher creates config.ini from "new" (the game's own
first-run file, so a settings change made before the first start does not leave a partial file) and
offers a few settings. The game also has every option in its own settings menu (Esc) and in the
Breath of Fire Companion.
"""
import configparser
import json
import sys


def main(default_ini, out):
    cp = configparser.ConfigParser(interpolation=None, strict=False, delimiters=("=",))
    cp.optionxform = str
    with open(default_ini, encoding="utf-8") as f:
        cp.read_file(f)
    new = {f"{s}/{k}": " ".join(v.split()) if s in ("KeyMap", "GamepadMap") else v.strip()
           for s in cp.sections() for k, v in cp.items(s)}

    def choice(id_, label, group, key, help_, choices, default):
        return {"id": id_, "label": label, "group": group, "help": help_,
                "choices": [{"label": l, "set": {key: v}} for l, v in choices],
                "defaults": {key: default}}

    manifest = {
        "$schema": "https://recomplauncher.com/schema/recomplauncher.json",
        "format": 1,
        "name": "Breath of Fire",
        "repo": "rages4calm/BreathOfFireSNESRecomp",
        "inputs": [{
            "id": "game",
            "label": "Your Breath of Fire (USA) SNES ROM (.sfc or .smc). A 512-byte copier header is fine; "
                     "other regions are a different program and are not accepted.",
            "formats": [{"type": "file", "extensions": ["sfc", "smc"]}],
            "dumps": [{"name": "USA", "size": 1572864, "crc32": "c788b696"}],
        }],
        "start": {
            # One file for every system: RecompLauncher runs the first program made for the player's own. On Linux that is
            # the AppImage (it unpacks it and starts AppRun), or the game itself from the zip.
            "program": ["BreathOfFireSNESRecomp.exe", "BreathOfFire-Linux-x64.AppImage", "BreathOfFireSNESRecomp"],
            # Settings, option files and saves go to RecompLauncher's data folder, the one place its rules let a
            # game write and the one an update never replaces (--data-dir moves every writable file there).
            "args": ["--no-launcher", "--data-dir", "{data}", "--rom", "{input:game}"],
            "env": {"SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS": "0"},
        },
        "config": [{
            "id": "main",
            "format": "ini",
            "file": [{"path": "{data}/config.ini"}],
            "new": new,
        }],
        "saves": ["{data}/saves"],
        "folders": {"saves": [{"path": "{data}/saves"}]},
        "exit_codes": {"0": "ok"},
        "settings": [
            choice("window", "Window Mode", "Display", "Graphics/Fullscreen", "Alt+Enter also switches while playing.",
                   [("Windowed", "0"), ("Fullscreen", "1"), ("Exclusive Fullscreen", "2")], new.get("Graphics/Fullscreen", "0")),
            choice("widescreen", "Widescreen", "Display", "Graphics/Widescreen",
                   "Towns, dungeons and the world map fill a widescreen monitor; battles get soft blurred sides.",
                   [("On", "1"), ("Off (4:3)", "0")], new.get("Graphics/Widescreen", "1")),
            choice("pacing", "Frame pacing", "Display", "Graphics/FramePacing",
                   "Lock to refresh gives perfectly even scrolling on 60, 120 or 240 Hz screens.",
                   [("Automatic", "auto"), ("Lock to refresh", "lock"), ("Variable refresh (G-Sync/FreeSync)", "vrr")], "auto"),
            choice("sound", "Sound", "Audio", "Sound/EnableAudio", "Off plays the game silently.",
                   [("On", "1"), ("Off", "0")], new.get("Sound/EnableAudio", "1")),
        ],
    }
    with open(out, "w", encoding="utf-8", newline="\n") as f:
        json.dump(manifest, f, indent=2)
        f.write("\n")


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
