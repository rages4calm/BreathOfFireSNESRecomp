# Widescreen test tools

Headless checks used while building the widescreen field and battle sides
(`src/bof_widescreen.c`). All runs are unpaced and silent; nothing opens a window.
You need your own ROM and save states; none are included.

| Tool | What it does |
|---|---|
| `capture.sh STATE OUT ASPECT SCRIPT [EVERY]` | Runs from a save state with an input script and writes every Nth presented frame plus a sidecar. Set `BOF_EXE` and `BOF_ROM`. |
| `classify.py OUT...` | Sorts those frames into field (widened), battle (blurred sides), bright-but-4:3 (worth a look) and dark. |
| `fullcheck.py DIR` | For a whole replay run with `BOF_WS_SHOT=all BOF_WS_SHOT_NOPIC=1 BOF_WS_SHOT_TILES=1 BOF_WS_LOG=2`: compares every side tile with the same map cell when it was on screen natively, and lists 4:3 stretches. |

A walk-and-fight script for random battles, in the `--script` grammar:

```
press right 40
press left 40
press a 2
wait 14
...
quit
```

Test switches: `BOF_WS_SHOT`, `BOF_WS_SHOT_DIR`, `BOF_WS_SHOT_NOPIC`, `BOF_WS_SHOT_TILES`,
`BOF_WS_LOG`, `BOF_WS_CULL_OFF`, `BOF_WS_BATTLE_BLUR=0` (black battle sides), `BOF_WS_GUARD=0` (without the shared
check of the side tiles), `BOF_WS_SEA=0` (the world map's sea finds no pattern). `BOF_WS_SHOT_TILES=2` records fades too.
