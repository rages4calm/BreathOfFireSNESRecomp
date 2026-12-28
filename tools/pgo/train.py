#!/usr/bin/env python3
"""Train the profile the release build is optimized with (snesrecomp docs/PERFORMANCE.md, "SNESRECOMP_PGO").

  cmake -S . -B build-pgo-gen <all settings of build/, -DSNESRECOMP_LIBRASHADER=ON too> -DSNESRECOMP_PGO=GENERATE && cmake --build build-pgo-gen
  python tools/pgo/train.py --rom ROM --states DIR --battles DIR [--every 5] [--out build-pgo-gen/bof.profdata]
  cmake -S . -B build -DSNESRECOMP_PGO=<that file, full path> && cmake --build build --clean-first

--states: your own save states on the field and the world map; one in EVERY is walked and its menu opened.
--battles: save states inside battles; one in two is fought. Leave the others for timing. Runs are hidden, silent and
unpaced, two at a time. Train again after each regen: a profile belongs to one generated C. Nothing here is committed
or shipped but the program built from it.
"""
import argparse, os, shutil, subprocess, sys, tempfile, time
from pathlib import Path

WALK = """wait 10
press right 70
press down 50
press left 120
press up 90
press x 3
wait 40
press a 3
wait 40
press down 3
wait 10
press a 3
wait 40
press b 3
wait 20
press b 3
wait 20
press b 3
wait 40
press down 60
press right 40
quit
"""
FIGHT = "wait 20\n" + "press a 2\nwait 12\n" * 120 + "quit\n"
WIDE = {"BOF_WS": "1", "BOF_WS_ASPECT": "16:9"}
QUIET = {"SDL_AUDIODRIVER": "dummy", "SDL_VIDEODRIVER": "dummy"}


def main():
    root = Path(__file__).resolve().parents[2]
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--build", type=Path, default=root / "build-pgo-gen")
    ap.add_argument("--rom", required=True); ap.add_argument("--states", type=Path, required=True)
    ap.add_argument("--battles", type=Path, required=True); ap.add_argument("--every", type=int, default=5)
    ap.add_argument("--out", type=Path)
    a = ap.parse_args()
    raw = a.build / "pgo-raw"
    shutil.rmtree(raw, ignore_errors=True)
    jobs = [(s, WALK) for s in sorted(a.states.glob("*.sav"))[::a.every]] + [(s, FIGHT) for s in sorted(a.battles.glob("*.sav"))[::2]]
    exe, running, bad = a.build / "BreathOfFireSNESRecomp.exe", [], []
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp:
        for i, (state, script) in enumerate(jobs):
            d = Path(tmp) / str(i); d.mkdir(); (d / "in.txt").write_text(script)
            env = {k: v for k, v in os.environ.items() if not k.startswith("BOF_")} | QUIET | (WIDE if i % 4 else {"BOF_WS": "0"})   # one in four at 4:3
            running.append((state, subprocess.Popen([str(exe), "--no-launcher", "--rom", a.rom, "--data-dir", str(d), "--load-state", str(state),
                                                     "--unpaced", "--script", str(d / "in.txt")], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)))
            while len(running) >= (2 if i + 1 < len(jobs) else 1):
                for r in [r for r in running if r[1].poll() is not None]:
                    running.remove(r); bad += [r[0].name] if r[1].returncode else []
                time.sleep(0.05)
    if bad: sys.exit(f"these runs failed: {bad}")
    out = a.out or a.build / "bof.profdata"
    subprocess.run(["llvm-profdata", "merge", "-o", str(out), *map(str, raw.glob("*.profraw"))], check=True)
    print(f"{out} written from {len(jobs)} runs")


if __name__ == "__main__":
    main()
