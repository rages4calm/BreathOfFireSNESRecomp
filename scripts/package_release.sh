#!/usr/bin/env bash
# Package a ready-built Breath of Fire release for Windows, like the Illusion of Gaia port:
#   dist/breathoffire-<VERSION>-windows-x64.zip (+ .sha256)
# The zip holds the built game, the Breath of Fire Companion (the launcher), the shader presets,
# docs and licenses. It never holds a ROM, a patch, music, saves, a sign-in token or anyone's
# settings: only files named below are copied, and the finished folder is checked for them.
# No recomp-ui: the launcher is the Companion.
#
# Usage: BOF_ROM=<your USA ROM> scripts/package_release.sh
#   BOF_ROM is read (never copied) to let the built game write its own first-run config.ini,
#   shipped as config.default.ini and used for recomplauncher.json's new-file defaults.
# Needs: build/ built (cmake --build build; -DSNESRECOMP_LIBRASHADER=ON and
#   tools/shaders/fetch_slang.sh for the slang shaders), the .NET 8 SDK, python.
set -euo pipefail
trap 'echo "package_release.sh failed at line ${LINENO}: ${BASH_COMMAND}" >&2' ERR

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"
VERSION="$(tr -d ' \r\n' < VERSION)"
NAME="breathoffire-${VERSION}-windows-x64"
BUILD="${BUILD_DIR:-build}"
EXE="$BUILD/BreathOfFireSNESRecomp.exe"
: "${BOF_ROM:?set BOF_ROM to your Breath of Fire (USA) ROM; it is read, never copied}"
[ -f "$EXE" ] || { echo "no $EXE: build the game first" >&2; exit 1; }
grep -q '^SNESRECOMP_BUILD_PROFILE:STRING=release' "$BUILD/CMakeCache.txt" || { echo "$BUILD is a quick test build (-O1): configure it with -DSNESRECOMP_BUILD_PROFILE=release" >&2; exit 1; }
# Release builds are trained on real play (tools/pgo/train.py). A profile belongs to one generated C.
PGO="$(sed -n 's/^SNESRECOMP_PGO:STRING=//p' "$BUILD/CMakeCache.txt")"
if [ -z "$PGO" ]; then
  [ "${ALLOW_NO_PGO:-}" = 1 ] || { echo "$BUILD is built without a profile: see tools/pgo/train.py, or set ALLOW_NO_PGO=1" >&2; exit 1; }
elif [ "$PGO" = GENERATE ]; then echo "$BUILD is the slow training build: package the one built from its profile" >&2; exit 1
elif [ ! -f "$PGO" ] || [ -n "$(find src/gen -name '*.c' -newer "$PGO" -print -quit)" ] || [ "$PGO" -nt "$EXE" ]; then
  echo "the profile $PGO is missing, older than the generated C or newer than the game: train and build again (tools/pgo/train.py)" >&2; exit 1
fi

STAGE="$ROOT/dist/$NAME"
rm -rf "$STAGE" "dist/$NAME.zip" "dist/$NAME.zip.sha256"
mkdir -p "$STAGE"

echo "== game"
cp "$EXE" "$STAGE/"
# The Companion's controller page loads SDL3.dll from the game folder (CMakeLists.txt, "SDL3.dll for the launcher").
[ -f "$BUILD/SDL3.dll" ] || { echo "no $BUILD/SDL3.dll: the launcher would list no controllers; rebuild the game" >&2; exit 1; }
cp "$BUILD/SDL3.dll" "$STAGE/"
mkdir -p "$STAGE/assets"; cp -r "$BUILD/assets/shaders" "$STAGE/assets/"   # only these: an old build folder can hold other things
mkdir -p "$STAGE/mods/preloaded/packages"
cp "$BUILD/mods/preloaded/state.toml" "$STAGE/mods/preloaded/" 2>/dev/null || true
[ -f "$BUILD/librashader.dll" ] || [ "${ALLOW_NO_SLANG:-}" = 1 ] || { echo "no $BUILD/librashader.dll: configure with -DSNESRECOMP_LIBRASHADER=ON (every release has the slang shaders), or set ALLOW_NO_SLANG=1" >&2; exit 1; }
if [ -f "$BUILD/librashader.dll" ]; then cp "$BUILD/librashader.dll" "$STAGE/"; else echo "   (no librashader.dll: slang shaders left out)"; rm -f "$STAGE"/assets/shaders/*.slangp; rm -rf "$STAGE/assets/shaders/slang-shaders"; fi

echo "== default config (the game's own first run, in an empty folder)"
TMP="$(mktemp -d)"
cp "$EXE" "$TMP/"
printf 'quit\n' > "$TMP/q.txt"
( cd "$TMP" && SDL_AUDIODRIVER=dummy SDL_VIDEODRIVER=dummy ./BreathOfFireSNESRecomp.exe --no-launcher --rom "$BOF_ROM" --unpaced --script q.txt > log 2>&1 )
[ -f "$TMP/config.ini" ] || { echo "the game wrote no config.ini" >&2; exit 1; }
cp "$TMP/config.ini" "$STAGE/config.default.ini"
rm -rf "$TMP"

echo "== Breath of Fire Companion"
dotnet publish launcher/Game.Companion.csproj -c Release -o "$STAGE" --nologo -v quiet -p:DebugType=none
rm -f "$STAGE"/*.pdb

echo "== docs and licenses"
cp README.md LICENSE "$STAGE/"
mkdir -p "$STAGE/docs"
cp docs/CONTROLS.md docs/GBA_BATTLE_UI.md docs/LANGUAGES.md docs/TEXT_PACKS.md docs/MUSIC.md docs/RETROACHIEVEMENTS.md docs/ARCHIPELAGO.md "$STAGE/docs/"

echo "== archipelago/bof.apworld (the launcher's Archipelago page installs it into Archipelago)"
python -I tools/apworld/build_apworld.py --out "$STAGE/archipelago/bof.apworld"
cp launcher/README.md "$STAGE/docs/COMPANION.md"

echo "== recomplauncher.json"
python -I scripts/make_recomplauncher.py "$STAGE/config.default.ini" "$STAGE/recomplauncher.json"
cp "$STAGE/recomplauncher.json" recomplauncher.json

echo "== check: nothing private"
bad="$(cd "$STAGE" && find . -type f \( -iname '*.sfc' -o -iname '*.smc' -o -iname '*.ips' -o -iname '*.bps' -o -iname '*.srm' -o -iname '*.sav' -o -iname '*.state' -o -iname '*.pcm' -o -iname '*.msu' -o -iname '*.token' -o -iname 'config.ini' -o -iname 'keybinds.ini' -o -iname 'rom.cfg' \) ; find . -type d \( -name saves -o -name music -o -name languages -o -name logs -o -name research \))"
if [ -n "$bad" ]; then echo "refusing to package private files:" >&2; echo "$bad" >&2; exit 1; fi
if [ -d "$STAGE/recomp-ui" ] || ls "$STAGE" | grep -qi 'recomp.ui'; then echo "recomp-ui must never ship" >&2; exit 1; fi

echo "== zip"
( cd dist && rm -f "$NAME.zip" && python -I -c "import shutil,sys; shutil.make_archive(sys.argv[1], 'zip', '.', sys.argv[1])" "$NAME" )
( cd dist && sha256sum "$NAME.zip" > "$NAME.zip.sha256" )
ls -la "dist/$NAME.zip"; cat "dist/$NAME.zip.sha256"
