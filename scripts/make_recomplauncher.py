"""make_recomplauncher.py DEFAULT_INI OUT_JSON

Writes recomplauncher.json for the ready-built release: the player's USA ROM is checked by size and
CRC32, and start opens the Breath of Fire Companion with it. RecompLauncher creates config.ini from "new" (the game's
own first-run file). It shows no settings of its own: they are all in the Companion and in the game's settings menu (Esc).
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
            # RecompLauncher opens the Breath of Fire Companion, never the game itself: every setting is there, and players get the
            # same thing as from GitHub. The Companion finds the saves and settings in {data} by itself (launcher/DataFolder.cs).
            # One file for every system: the first program made for the player's own is the one that runs. In the AppImage,
            # --companion makes AppRun open the Companion although it has arguments.
            "program": ["Breath of Fire Companion.exe", "BreathOfFire-Linux-x64.AppImage", "Breath of Fire Companion"],
            "args": ["--companion", "--launcher", "--rom", "{input:game}"],     # --launcher: the window in Big Picture mode too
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
    }
    with open(out, "w", encoding="utf-8", newline="\n") as f:
        json.dump(manifest, f, indent=2)
        f.write("\n")


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
