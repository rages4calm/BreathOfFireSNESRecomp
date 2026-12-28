# Linux and Android

Both need your own Breath of Fire (USA) ROM, as on Windows. Nothing of the game is included.

The newest Android file is in [**0.3.37**](https://github.com/rages4calm/BreathOfFireSNESRecomp/releases/tag/v0.3.37), the newest Linux files are in
[**0.3.34**](https://github.com/rages4calm/BreathOfFireSNESRecomp/releases/tag/v0.3.34). A release that changes nothing for them is Windows only.

## Android

1. Download `breathoffire-x.y.z-android-arm64.apk` on the phone or tablet and open it. Android asks once to allow
   installing from your browser or file manager. Needs a 64-bit ARM device with Android 8 or newer.
2. Open **Breath of Fire**, press **Choose your ROM** and pick your `.sfc` or `.smc` file. The app keeps its own copy.
3. Press **Play**.

**Touch controls.** The buttons say what they do and change with the situation: **Talk** in town becomes
**Select** or **OK** in menus, and **Run** becomes **Back**. On the title screen the
Map button is a red **START**: press it to begin. While you walk around it opens the
Field Guide's map. The stick is a floating one: put your thumb down near it and push. Hold the
phone upright for the game on top and the controls below, or sideways for the whole screen. The **…** button opens
the pause panel: settings, the Field Guide, save states, rewind, the SNES Start and Select buttons, touch options (size, vibration and more) and
**Move buttons**, where you drag each button where you want it. The controls fade when unused, and vanish when you
press a button on a connected controller; touch the screen to bring them back.

**Your saves.** The game saves when you leave the app, so a call or a dead battery costs nothing already saved in
the game. **Uninstalling the app deletes its saves**: on the Companion's **Saves** page, *Save a copy elsewhere…*
first, and *Add a backup from a file…* brings them back.

**Updates.** The Companion says when a newer version is out, and *Download in the browser* fetches it (versions up to
0.3.37 do not find updates). Install the newer APK over the old one, without uninstalling; saves and settings stay.

Not on Android: the desktop picture shaders, keyboard and mouse settings, the field guide in its own window, reading
dialogue aloud, and installing Breath of Fire into Archipelago (joining a room works).

## Linux and Steam Deck

Either file works on 64-bit PCs with a distribution from about 2020 or newer (glibc 2.29, OpenGL):

- **`BreathOfFire-x.y.z-Linux-x64.AppImage`**: mark it executable (file manager, *Properties*, or `chmod +x`) and
  open it. The game, its settings and your saves live in `~/.local/share/breath-of-fire-recomp`; a newer AppImage
  updates that folder and keeps your files. If it says FUSE is missing, start it with `--appimage-extract-and-run`.
- **`breathoffire-x.y.z-linux-x64.zip`**: unzip it anywhere and open **Breath of Fire Companion**. Settings and saves
  stay in that folder, as on Windows.

On a Steam Deck, add either one to Steam as a non-Steam game from Desktop Mode.

Not on Linux: the RetroArch slang shaders (the built-in ones are there) and reading dialogue aloud, which
uses Windows' voices.

## Building them

- Linux: `cmake -S . -B build-linux-x64 -G Ninja -DCMAKE_BUILD_TYPE=Release`, then `scripts/package_linux.sh`. On another
  system add `-DCMAKE_TOOLCHAIN_FILE=cmake/linux_x64_toolchain.cmake` (that file says what it needs).
- Android: configure with the NDK's toolchain file, then `scripts/package_android.sh`.
