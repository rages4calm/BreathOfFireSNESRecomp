#!/usr/bin/env bash
# Package a ready-built Linux game with the Breath of Fire Companion:
#   dist/breathoffire-<VERSION>-linux-x64.zip        the folder (the Companion's updater installs this one)
#   dist/BreathOfFire-<VERSION>-Linux-x64.AppImage   one file, for desktops and RecompLauncher
# Neither holds a ROM, a patch, music, saves, a sign-in token or anyone's settings: only the files named below go in.
# No recomp-ui: the launcher is the Companion.
#
# Usage: DEFAULT_CONFIG=<config.default.ini> scripts/package_linux.sh [build folder]
#   DEFAULT_CONFIG: the game's own first-run config.ini; scripts/package_release.sh leaves one in dist/<windows release>/.
#   For the AppImage: GENSQUASHFS=<gensquashfs of squashfs-tools-ng>, APPIMAGE_RUNTIME=<runtime-x86_64 of
#   github.com/AppImage/type2-runtime, release 20251108>. Without them only the zip is made.
# Needs: build-linux-x64/ built (natively, or with cmake/linux_x64_toolchain.cmake), llvm-strip, the .NET SDK, python + Pillow.
# Runs on Windows as well: file permissions are written into the archives, not read from the disk.
set -euo pipefail
trap 'echo "package_linux.sh failed at line ${LINENO}: ${BASH_COMMAND}" >&2' ERR
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"; cd "$ROOT"
BUILD="${1:-build-linux-x64}"; VERSION="$(tr -d ' \r\n' < VERSION)"
NAME="breathoffire-$VERSION-linux-x64"; STAGE="dist/$NAME"; IMAGE="dist/BreathOfFire-$VERSION-Linux-x64.AppImage"
: "${DEFAULT_CONFIG:?set DEFAULT_CONFIG to config.default.ini}"
grep -q '^SNESRECOMP_BUILD_PROFILE:STRING=release' "$BUILD/CMakeCache.txt" || { echo "$BUILD is a quick test build (-O1): configure it with -DSNESRECOMP_BUILD_PROFILE=release" >&2; exit 1; }
[ -f "$BUILD/libSDL3.so.0" ] || { echo "no $BUILD/libSDL3.so.0: the launcher would list no controllers" >&2; exit 1; }

rm -rf "$STAGE"; mkdir -p "$STAGE/mods/preloaded/packages" "$STAGE/docs"
echo "== game"
"${STRIP:-llvm-strip}" --strip-all -o "$STAGE/BreathOfFireSNESRecomp" "$BUILD/BreathOfFireSNESRecomp"
cp "$BUILD/libSDL3.so.0" "$STAGE/"
mkdir -p "$STAGE/assets"; cp -r "$BUILD/assets/shaders" "$STAGE/assets/"   # only these: an old build folder can hold other things
rm -rf "$STAGE"/assets/shaders/*.slangp "$STAGE/assets/shaders/slang-shaders"
cp "$BUILD/mods/preloaded/state.toml" "$STAGE/mods/preloaded/" 2>/dev/null || true
cp "$DEFAULT_CONFIG" "$STAGE/config.default.ini"
printf '%s\n' "$VERSION" > "$STAGE/VERSION"

echo "== Breath of Fire Companion"
MSBUILDDISABLENODEREUSE=1 DOTNET_CLI_USE_MSBUILD_SERVER=0 dotnet publish launcher/desktop/Game.Companion.Desktop.csproj -c Release -r linux-x64 \
  --self-contained -o "$STAGE" --nologo -v quiet -p:DebugType=none -p:PublishSingleFile=true
rm -f "$STAGE"/*.pdb "$STAGE"/*.dbg

echo "== docs, licenses, Archipelago world, recomplauncher.json"
cp README.md LICENSE "$STAGE/"
cp docs/CONTROLS.md docs/GBA_BATTLE_UI.md docs/LANGUAGES.md docs/TEXT_PACKS.md docs/MUSIC.md docs/RETROACHIEVEMENTS.md docs/ARCHIPELAGO.md "$STAGE/docs/"
cp launcher/README.md "$STAGE/docs/COMPANION.md"
python -I tools/apworld/build_apworld.py --out "$STAGE/archipelago/bof.apworld"
python -I scripts/make_recomplauncher.py "$STAGE/config.default.ini" "$STAGE/recomplauncher.json"

echo "== check: nothing private"
bad="$(cd "$STAGE" && find . -type f \( -iname '*.sfc' -o -iname '*.smc' -o -iname '*.ips' -o -iname '*.bps' -o -iname '*.srm' -o -iname '*.sav' -o -iname '*.state' -o -iname '*.pcm' -o -iname '*.msu' -o -iname '*.gba' -o -iname '*.token' -o -iname 'config.ini' -o -iname 'keybinds.ini' -o -iname 'rom.cfg' \) ; find . -type d \( -name saves -o -name music -o -name languages -o -name logs -o -name research \))"
if [ -n "$bad" ]; then echo "refusing to package private files:" >&2; echo "$bad" >&2; exit 1; fi
if find "$STAGE" | grep -qi 'recomp.ui'; then echo "recomp-ui must never ship" >&2; exit 1; fi

echo "== check: only libraries every desktop has"     # see the end of cmake/linux_x64_toolchain.cmake
python -I - "$STAGE/BreathOfFireSNESRecomp" "$STAGE/libSDL3.so.0" <<'PY'
import sys
for path in sys.argv[1:]:
    data = open(path, "rb").read()
    for lib in (b"libX11.so", b"libpulse.so", b"libasound.so", b"libwayland-client.so", b"libusb-1.0.so", b"libGLX.so.0"):     # libGLX: linked with libOpenGL.so.0, which SDL itself only tries
        if lib + b"\0" in data:
            sys.exit(f"{path} asks for {lib.decode()}, which players may not have")
PY

echo "== archives"
python -I scripts/pack_linux.py "$STAGE" "dist/$NAME.zip" packaging/linux assets/icons/bof-launcher.png "$IMAGE" "${GENSQUASHFS:-}" "${APPIMAGE_RUNTIME:-}"
( cd dist && for f in "$NAME.zip" "$(basename "$IMAGE")"; do if [ -f "$f" ]; then sha256sum "$f" > "$f.sha256"; ls -l "$f"; fi; done )
