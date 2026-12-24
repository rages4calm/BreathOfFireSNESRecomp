# The robot player

A small Lua player that plays Breath of Fire by itself, with the pad, to test this build. It reads the game's memory to know where it is,
walks by the game's own ground codes, opens doors, talks, fights, and says which story flags changed. `watch.lua` looks at the picture and
the party's numbers meanwhile and writes down what looks wrong. It is a test tool: nothing of it is in a release.

It needs a build with the Lua bridge (`cmake -DSNESRECOMP_ENABLE_LUA=ON`, in its own build folder) and your own ROM. It runs hidden,
silent and as fast as the PC can. Keep the work folder outside the repository: it holds save states, pictures and dialogue.

    robot.py --exe build-lua/BreathOfFireSNESRecomp.exe --rom ROM --work DIR --name a --start STATE.sav --live
    robot.py --work DIR --ask a "look_round()"
    robot.py --work DIR --ask a --goal gust "travel(0x16) talk_all()"     worked: saves DIR/states/gust.sav and keeps the order in DIR/a.goals.lua
    robot.py --work DIR --ask a "reload()"      reads the scripts again;   "quit()" ends it

`--setup original|wide|everything|rules|gba` picks the options, `--width 0|16:9|21:9|32:9` the picture, `--lang fr` a language.
`--film` takes six pictures of how every battle opens (`--film only` ends the order there), `--env NAME=VALUE` sets a switch of the game,
and `--each A-B` plays a file once for every number, given to it as `N`; an error ends only that one.

| Order | What it does |
|---|---|
| `look_round()` | where he is, who can be reached (`#slot at x,y`), which doors can be reached |
| `draw(12)` | the ground as text: `#` closed, `=` ledge, `o` someone, `D` door |
| `go(0x88)` / `travel(0x12A)` | through the door to that map / over as many maps as it takes. 0 is the world map |
| `walk_to(x, y)`, `near(x, y, r)` | "there", "event" (text or a scene began), or nil and why not |
| `talk(slot)`, `talk_at(x, y)`, `talk_all()` | talks and reads to the end; `talk_all` stops when the story moved |
| `push_at(x, y)` | faces that tile and presses A: chests, cabinets, switches |
| `talk_out()` | through text, scenes and battles until he can walk. `say("Down", "A")` sets the next answers |
| `fast()` | strong, healed, rich. `NO_BATTLES = true` for no random battles at all |
| `story_news()`, `story_line()` | which flags, chests, items, party members changed; where the story stands |
| `tp(map, x, y)` | puts him there, with a proper load. Without x, y: at the first door that leads there |
| `battle(formation, background)` | starts that battle (hexadecimal) where random battles happen, then `fight()` |
| `shot("name")` | a picture into the run's `found` folder |

Random battles: three in every area (`PER_AREA`), then none until the next area, so that battles get tested and the chapter gets done.

How to use it well: one order does a whole step of the story. Never repeat a part that worked: go on from its save state. Stuck for three
tries: teleport, or set what the game waits for, and write it down as skipped. A skipped part is not a tested part.

## Test files (`story/`)

Files given to `robot.py` are played in order and it then ends. They are fast: a jump and a picture each, not a walk.

| File | What it covers | Needs |
|---|---|---|
| `sweep.lua` | every map, two entrances each | `STATE`, `FROM`, `TO` (or `MAPS`) |
| `backgrounds.lua` | every battle background | `STATE`, `FROM`, `TO` |
| `battles.lua` | every enemy group, fought to the end | `STATE`, `FROM`, `TO` |
| `people.lua` | everyone on a map: talk, shops, inns, questions | `STATE`; played with `--each 1D-40` (map numbers) |
| `menus.lua` | the field menu, every entry opened twice | `LIST` of states |
| `battle_menus.lua` | the battle's windows and the text after a win | `FIELD`, a state where he can walk |

The names above are Lua globals: set them in a small file of your own given first. `STATE` is a late save state. `sheet.py` puts the
pictures on sheets, with their names above them. Run the menus and `people.lua` again with `--lang` for each translation: a text can be
right in the menus and wrong after a battle.
