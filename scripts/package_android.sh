#!/usr/bin/env bash
# Build the Android app around an already built game library:
#   dist/breathoffire-<VERSION>-android-<arm64|x64>.apk (+ .sha256)
# It never holds a ROM, a patch, music, saves, a sign-in token or anyone's settings: only the files named below go in.
# No recomp-ui: the launcher is the Companion.
#
# Usage: DEFAULT_CONFIG=<config.default.ini> scripts/package_android.sh [arm64|x64] [build folder]
#   DEFAULT_CONFIG: the game's own first-run config.ini; scripts/package_release.sh leaves one in dist/<windows release>/.
#   Signing: BOF_KEYSTORE, BOF_KEY_ALIAS, BOF_KEYSTORE_PASS_FILE (the password on two lines, the same twice: apksigner reads one line per password). Without them the APK gets this
#   machine's debug key: fine for testing, never for a release, since Android only updates an app signed with the same key.
# Needs: build-android-<arch>/libmain.so, the Android SDK + NDK, JDK 21, the .NET 10 SDK with the android workload.
set -euo pipefail
trap 'echo "package_android.sh failed at line ${LINENO}: ${BASH_COMMAND}" >&2' ERR
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"; cd "$ROOT"
ARCH="${1:-arm64}"; BUILD="${2:-build-android-$ARCH}"
case "$ARCH" in arm64) ABI=arm64-v8a; RID=android-arm64;; x64) ABI=x86_64; RID=android-x64;; *) echo "arm64 or x64" >&2; exit 1;; esac
: "${DEFAULT_CONFIG:?set DEFAULT_CONFIG to config.default.ini}"
SDK="${ANDROID_HOME:-$LOCALAPPDATA/Android/Sdk}"; NDK="${ANDROID_NDK_HOME:-$(ls -d "$SDK"/ndk/* | sort -V | tail -1)}"
STRIP="$(ls "$NDK"/toolchains/llvm/prebuilt/*/bin/llvm-strip* | head -1)"
VERSION="$(tr -d ' \r\n' < VERSION)"; APP=launcher/android; NAME="breathoffire-$VERSION-android-$ARCH"

grep -q '^SNESRECOMP_BUILD_PROFILE:STRING=release' "$BUILD/CMakeCache.txt" || { echo "$BUILD is a quick test build (-O1): configure it with -DSNESRECOMP_BUILD_PROFILE=release" >&2; exit 1; }
grep -aqF "$VERSION" "$BUILD/libmain.so" || { echo "$BUILD/libmain.so is not version $VERSION: build it first (cmake -S . -B $BUILD && cmake --build $BUILD)" >&2; exit 1; }
mkdir -p "$APP/native/$ABI" dist
"$STRIP" --strip-unneeded -o "$APP/native/$ABI/libmain.so" "$BUILD/libmain.so"
rm -rf "$APP/package"; mkdir -p "$APP/package"
cp "$DEFAULT_CONFIG" "$APP/package/config.default.ini"
cp LICENSE README.md "$APP/package/"

SIGN=()
if [ -n "${BOF_KEYSTORE:-}" ]; then
  SIGN=(-p:AndroidKeyStore=true "-p:AndroidSigningKeyStore=$BOF_KEYSTORE" "-p:AndroidSigningKeyAlias=${BOF_KEY_ALIAS:?}"
        "-p:AndroidSigningStorePass=file:${BOF_KEYSTORE_PASS_FILE:?}" "-p:AndroidSigningKeyPass=file:$BOF_KEYSTORE_PASS_FILE")
fi
MSBUILDDISABLENODEREUSE=1 DOTNET_CLI_USE_MSBUILD_SERVER=0 dotnet publish "$APP/Game.Companion.Android.csproj" -c Release -r "$RID" --nologo -v minimal \
  "-p:AndroidSdkDirectory=$SDK" ${JAVA_HOME:+"-p:JavaSdkDirectory=$JAVA_HOME"} "-p:SdlJava=$(pwd -W 2>/dev/null || pwd)/$BUILD/_deps/sdl3-src/android-project/app/src/main/java" "${SIGN[@]}" ${EXTRA_MSBUILD:-}
APK="$(ls -t "$APP"/bin/Release/net10.0-android/"$RID"/publish/*-Signed.apk | head -1)"
cp "$APK" "dist/$NAME.apk"

if unzip -l "dist/$NAME.apk" | grep -iE '\.(sfc|smc|ips|bps|srm|sav|state|pcm|msu|gba|token)$|/config\.ini$|keybinds\.ini|rom\.cfg|recomp.ui'; then echo "refusing: private files in the APK" >&2; exit 1; fi
( cd dist && sha256sum "$NAME.apk" > "$NAME.apk.sha256" ); ls -l "dist/$NAME.apk"
