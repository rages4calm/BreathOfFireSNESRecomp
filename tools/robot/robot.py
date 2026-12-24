#!/usr/bin/env python3
"""The robot player for Breath of Fire: starts a test build hidden, silent and unpaced, and gives it orders in Lua. README.md has the rest.

  robot.py --exe build-lua/BreathOfFireSNESRecomp.exe --rom ROM --work DIR --name N --start STATE.sav --live     keeps the game open
  robot.py --work DIR --ask N [--goal NAME] "lua"       one order; prints what happened. --goal: worked, so save a state and keep the order
  robot.py ... --name N --start STATE.sav FILE.lua ...  plays files to their end
"""
import argparse, json, os, re, shutil, subprocess, sys, time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE.parents[1] / "snesrecomp" / "tools"), str(HERE.parents[1] / "tools" / "route" / "lua")]
from luaroute import connect  # noqa: E402

BASE = {"text_speed.txt": "instant", "run.txt": "hold_b", "party_rotate.txt": "lr"}
QOL = dict(BASE, **{"enemy_hp.txt": "on", "battle_speed.txt": "fast", "menu_owned.txt": "on", "menu_spell.txt": "on", "stats.txt": "on", "timer.txt": "on",
                    "smooth_motion.txt": "on", "bag_sort.txt": "on", "fix_damage_overflow.txt": "on", "mouse.txt": "on"})
DE = dict(QOL, **{f"{k}.txt": "on" for k in "de_balance de_field de_fusion de_names".split()})
SETUPS = {   # files beside the game, environment
    "original": (BASE, {"BOF_WS": "0"}),
    "wide": (BASE, {"BOF_WS": "1", "BOF_WS_ASPECT": "16:9"}),
    "everything": (QOL, {"BOF_WS": "1", "BOF_WS_ASPECT": "32:9"}),
    "rules": (DE, {"BOF_WS": "1", "BOF_WS_ASPECT": "16:9"}),
    "gba": (dict(QOL, **{"battle_ui.txt": "gba", "portraits.txt": "gba"}), {"BOF_WS": "1", "BOF_WS_ASPECT": "32:9"}),
}


def slim(text):   # the bridge takes 64 KB at once
    return "\n".join("" if s.startswith("--") else re.sub(r"\s+-- [^\"']*$", "", s) for s in (line.strip() for line in text.splitlines()))


def ask(a):
    d = a.work / a.ask
    if not (d / "alive").exists(): sys.exit("no game is running under that name")
    (d / "answer.txt").unlink(missing_ok=True)
    (d / "ask.tmp").write_text(json.dumps({"goal": a.goal, "lua": " ".join(a.story), "limit": a.order}), encoding="utf-8")
    os.replace(d / "ask.tmp", d / "ask.json")
    end = time.monotonic() + a.order + 15
    while not (d / "answer.txt").exists():
        if time.monotonic() > end: sys.exit("no answer: is the game still running?")
        time.sleep(0.05)
    time.sleep(0.05)
    sys.stdout.reconfigure(encoding="utf-8")
    print((d / "answer.txt").read_text(encoding="utf-8")[-9000:], end="")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--exe"); ap.add_argument("--rom"); ap.add_argument("--work", required=True, type=Path)
    ap.add_argument("--name", default="run"); ap.add_argument("--start"); ap.add_argument("--port", type=int, default=4700)
    ap.add_argument("--setup", default="original", choices=SETUPS); ap.add_argument("--width", help="0, 16:9, 21:9 or 32:9")
    ap.add_argument("--lang"); ap.add_argument("--data", type=Path, help="folder with files to copy beside the saves (translations)")
    ap.add_argument("--gba"); ap.add_argument("--film", nargs="?", const="all", choices=["all", "only"], help="pictures of how each battle opens; only: end the order there"); ap.add_argument("--env", action="append", default=[], help="NAME=VALUE"); ap.add_argument("--each", help="hex numbers A-B or A,B,C: the file is played once for each, as N; an error ends only that one"); ap.add_argument("--live", action="store_true"); ap.add_argument("--ask"); ap.add_argument("--goal")
    ap.add_argument("--order", type=float, default=90); ap.add_argument("--minutes", type=float, default=30); ap.add_argument("story", nargs="*")
    a = ap.parse_args()
    if a.ask: ask(a); return
    data = (a.work / a.name).resolve()
    if data.exists(): shutil.rmtree(data)
    (data / "found").mkdir(parents=True)
    states = a.work.resolve() / "states"; states.mkdir(exist_ok=True)
    (data / "config.ini").write_text("[General]\nAutosave = 0\nRetroAchievements = 0\n")
    files, extra = SETUPS[a.setup]
    for k, v in files.items(): (data / k).write_text(v + "\n")
    if a.data: shutil.copytree(a.data, data, dirs_exist_ok=True)
    if a.lang: (data / "language.txt").write_text(a.lang + "\n")
    env = {k: v for k, v in os.environ.items() if not k.startswith("BOF_")}
    env.update(extra, SDL_AUDIODRIVER="dummy", SDL_VIDEODRIVER="dummy", SNESRECOMP_LUA_PORT=str(a.port), SNESRECOMP_LUA_PAUSED="1",
               BOF_TTS_LOG=str(data / "text.txt"), BOF_TTS="on")   # with a log and no WAV the pages are only written down, never spoken
    if a.width: env.update({"BOF_WS": "0"} if a.width == "0" else {"BOF_WS": "1", "BOF_WS_ASPECT": a.width})
    if a.gba: env["BOF_GBA_ROM"] = a.gba
    env.update(e.split("=", 1) for e in a.env)
    cmd = [str(Path(a.exe).resolve()), "--no-launcher", "--rom", a.rom, "--data-dir", str(data), "--unpaced"]
    if a.start: cmd += ["--load-state", str(Path(a.start).resolve())]
    log = open(data / "game.log", "w")
    proc = subprocess.Popen(cmd, env=env, stdout=log, stderr=subprocess.STDOUT, cwd=data,
                            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0) | getattr(subprocess, "BELOW_NORMAL_PRIORITY_CLASS", 0))
    book = open(data / "run.txt", "a+", encoding="utf-8")
    ok, t0 = True, time.monotonic()

    def take(r):
        if r.get("output"): book.write(r["output"] if r["output"].endswith("\n") else r["output"] + "\n"); book.flush()

    def play(text, limit):
        """Runs a script to its end; the error, or None."""
        try: r = c.run(slim(text))
        except RuntimeError as e:   # an error in the script's first frame; the game itself is still there
            if proc.poll() is None: return str(e)
            raise
        take(r)
        end = time.monotonic() + limit
        while True:
            st = c.command("status"); take(st)
            if st["error"]: return st["error"]
            if not st["running"]: return None
            if time.monotonic() > end:
                c.command("stop")
                take(c.eval("print('  stopped at '..diag()) print('  before: '..table.concat(history,' / ',math.max(1,#history-6)))"))
                return "too long; stopped"
            time.sleep(0.02)

    def order(text, limit, goal=None):
        at, pages = book.seek(0, 2), data / "text.txt"
        was = pages.stat().st_size if pages.exists() else 0
        err = play(" " + text, limit)
        if goal and not err:
            play(f'savestate.save("{(states / (goal + ".sav")).as_posix()}") emu.frameadvance() print("GOAL {goal} "..diag())', 20)
            with open(a.work / f"{a.name}.goals.lua", "a", encoding="utf-8") as f: f.write(f"-- {goal}\n{text}\n")
            with open(a.work / "progress.txt", "a", encoding="utf-8") as f: f.write(f"{time.strftime('%H:%M')} {a.name} {goal} done\n")
        book.flush(); book.seek(at); said = book.read(); book.seek(0, 2)
        if pages.exists():
            with open(pages, "rb") as f: f.seek(was); lines = f.read().decode("utf-8", "replace").splitlines()
            said += "".join(f'  " {t}\n' for i, t in enumerate(lines) if t not in lines[max(0, i - 6):i])
        return said + (f"ERROR {err}\n" if err else ""), err

    try:
        with connect(a.port, proc) as c:
            def teach():
                c.eval(slim((HERE / "player.lua").read_text(encoding="utf-8")))
                c.eval(f'OUT = "{(data / "found").as_posix()}/" STATES = "{states.as_posix()}/" RUN = {str(files.get("run.txt") == "hold_b").lower()}')
                if a.film: c.eval(f'FILM = "{a.film}"')
                c.eval(slim((HERE / "watch.lua").read_text(encoding="utf-8")))
            teach()
            play("frames(4) story_news()", 20)
            if a.each:
                ns = [n for part in a.each.split(",") for lo, _, hi in [part.partition("-")] for n in range(int(lo, 16), int(hi or lo, 16) + 1)]
                text = Path(a.story.pop(0)).read_text(encoding="utf-8")
                for n in ns:
                    if time.monotonic() - t0 > a.minutes * 60: print(f"STOPPED before {n:X}: out of time"); break
                    said, err = order(f"N = {n}\n{text}", 60)
                    print("".join(l + "\n" for l in said.splitlines() if not l.startswith('  "')), end="", flush=True)
            for f in a.story:
                said, err = order(Path(f).read_text(encoding="utf-8"), a.minutes * 60)
                print(said, end="")
                if err: ok = False; break
            if a.live and ok:
                print("ready", flush=True)
                (data / "alive").touch()
                q, idle = data / "ask.json", time.monotonic()
                while time.monotonic() - idle < a.minutes * 60 and proc.poll() is None:
                    if not q.exists(): time.sleep(0.05); continue
                    job = json.loads(q.read_text(encoding="utf-8")); q.unlink()
                    if job["lua"].strip() == "quit()": (data / "answer.txt").write_text("bye\n"); break
                    if job["lua"].strip() == "reload()":   # the scripts again, without a new game
                        teach(); (data / "answer.txt").write_text("reloaded\n"); continue
                    said, _ = order(job["lua"], job["limit"], job["goal"])
                    (data / "answer.tmp").write_text(said, encoding="utf-8"); os.replace(data / "answer.tmp", data / "answer.txt")
                    idle = time.monotonic()
    except (OSError, RuntimeError) as e:
        ok = False
        time.sleep(0.5)
        why = f"CRASH: the game went away: {e}; exit code {proc.poll()}\n"
        print(why)
        (data / "answer.txt").write_text(why)
    finally:
        (data / "alive").unlink(missing_ok=True)
        if proc.poll() is None: proc.kill()
        proc.wait(); log.close(); book.close()
    text = (data / "game.log").read_text(errors="replace")
    for line in sorted(set(re.findall(r".*(?:refus|mismatch|assert|unhandled|corrupt|FATAL|Error).*", text)))[:8]: print("LOG " + line[:300])
    print(f"{'DONE' if ok else 'NOT DONE'} {a.name} in {time.monotonic() - t0:.0f} s")
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
