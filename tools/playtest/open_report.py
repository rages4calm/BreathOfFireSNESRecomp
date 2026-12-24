#!/usr/bin/env python3
"""Opens a player's problem report: snesrecomp/tools/open_report.py, plus this game's own options.

  python tools/playtest/open_report.py REPORT.zip [--game GAME.exe [--before | --check]] [--rom ROM]

Most options are one-word files beside config.ini. The report lists them in game/options.txt (src/bof_report.c), and
the replay goes another way without them, so they are written into the folder the game is run in. A translation or the
Definitive script also needs its .ips in the languages folder beside GAME.exe.
"""
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "snesrecomp" / "tools"))
import open_report  # noqa: E402

toolkit_command = open_report.command


def command(args, folder, state, forced):
    ini = folder / "game" / "config.ini"                   # 0.3.26 put the settings there
    if ini.is_file() and not (folder / "settings.txt").is_file():
        (folder / "settings.txt").write_bytes(ini.read_bytes())
    cmd, data = toolkit_command(args, folder, state, forced)
    options = folder / "game" / "options.txt"
    for line in options.read_text(encoding="utf-8").splitlines() if options.is_file() else []:
        name, _, word = line.partition("=")
        if re.fullmatch(r"[a-z_]{1,40}\.txt", name):       # a report comes from a stranger
            (data / name).write_text(word + "\n", encoding="utf-8")
    seed = folder / "game" / "randomizer.ini"
    if seed.is_file():
        (data / "randomizer.ini").write_bytes(seed.read_bytes())
    return cmd, data


open_report.command = command
if __name__ == "__main__":
    raise SystemExit(open_report.main())
