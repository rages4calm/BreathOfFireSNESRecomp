cmake_minimum_required(VERSION 3.20)
project(BreathOfFireSNESRecomp C CXX)

set(CMAKE_C_STANDARD 11)

# Release pin for lobby matching. Release builds stamp the VERSION file so two
# peers can prove they are the same build; everything else stamps "dev".
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" _GAME_VER_RAW)
string(STRIP "${_GAME_VER_RAW}" GAME_RELEASE_VERSION)
set(SNESRECOMP_BUILD_VERSION "" CACHE STRING
    "Lobby release pin (empty = Release uses VERSION, else dev)")
if(SNESRECOMP_BUILD_VERSION STREQUAL "")
    get_property(_is_multi GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
    if(_is_multi)
        set(SNESRECOMP_BUILD_VERSION "$<IF:$<CONFIG:Release>,${GAME_RELEASE_VERSION},dev>")
    elseif(CMAKE_BUILD_TYPE STREQUAL "Release")
        set(SNESRECOMP_BUILD_VERSION "${GAME_RELEASE_VERSION}")
    else()
        set(SNESRECOMP_BUILD_VERSION "dev")
    endif()
endif()

set(SNESRECOMP_ROOT "${CMAKE_SOURCE_DIR}/snesrecomp" CACHE PATH
    "Path to the snesrecomp checkout used by this game")
if(NOT EXISTS "${SNESRECOMP_ROOT}/runner/runner.cmake")
    message(FATAL_ERROR
        "snesrecomp submodule missing at ${SNESRECOMP_ROOT}.\n"
        "Run: git submodule update --init --recursive")
endif()
# Mod packages are part of every project, not an option. The launcher's Mods
# page, the .snesmod loader, the trusted-plugin registry and netplay's mod-set
# gate all hang off this one switch; a build without it cannot exchange mods
# with a peer that has them, and the framework says so at every lobby init.
# Must precede the include: runner.cmake reads it to add the loader sources.
set(SNESRECOMP_ENABLE_MODS ON CACHE BOOL
    "Mod package loader + trusted plugins (required for every title)" FORCE)
# The engine's own default is "quick" (-O1, for test builds). Anyone who builds this game wants the fast one;
# -DSNESRECOMP_BUILD_PROFILE=quick still gives the shorter compile.
set(SNESRECOMP_BUILD_PROFILE release CACHE STRING "quick: shorter compile; release: optimized player build")
if(NOT WIN32)
    include(cmake/portable_deps.cmake)
    set(CMAKE_DISABLE_FIND_PACKAGE_CURL ON)
    # libGL.so.1 is on every desktop; libOpenGL.so.0 is a package of its own that Debian and Ubuntu may lack.
    set(OpenGL_GL_PREFERENCE LEGACY)
endif()
include(${SNESRECOMP_ROOT}/runner/runner.cmake)

if(ANDROID)
    # SDLActivity loads the game as libmain.so.
    add_library(BreathOfFireSNESRecomp SHARED)
    set_target_properties(BreathOfFireSNESRecomp PROPERTIES OUTPUT_NAME main)
    # 16 KB memory pages (Android 15 and newer devices).
    target_link_options(BreathOfFireSNESRecomp PRIVATE -Wl,-z,max-page-size=16384)
else()
    add_executable(BreathOfFireSNESRecomp)
endif()
target_sources(BreathOfFireSNESRecomp PRIVATE
    ${SNESRECOMP_RUNNER_SOURCES}
    src/main.c
    src/host_contract.c
    src/game_rtl.c
    src/gen_stubs.c
    src/bof_lang.c
    src/bof_music.c
    src/bof_battlespeed.c
    src/bof_report.c
    src/bof_slowlog.c
    src/bof_text.c
    src/bof_run.c
    src/bof_teleport.c
    src/bof_testtools.c
    src/bof_assist.c
    src/bof_rando.c
    src/bof_rando_gen.c
    src/bof_gamedata.c
    src/bof_defx.c
    src/bof_definitive.c
    src/bof_debalance.c
    src/bof_romedit.c
    src/bof_debalance_data.c
    src/bof_denames.c
    src/bof_bagnames.c
    src/bof_playtest.c
    src/bof_progress.c
    src/bof_give.c
    src/bof_widescreen.c
    src/bof_stats.c
    src/bof_timer.c
    src/bof_tts.c
    src/bof_wave.c
    src/bof_flash.c
    src/bof_mouse.c
    src/bof_confirm.c
    src/bof_controls.c
    src/bof_menuinfo.c
    src/bof_hud.c
    src/bof_gbaui.c
    src/bof_statspanel.c
    src/bof_ffaudio.c
    src/bof_jukebox.c
    src/bof_motion.c
    src/bof_fieldguide.c
    src/bof_fieldguide_ui.c
    src/bof_palpack.c
    src/bof_textpack.c
    src/bof_touch.c
)

# Exe icon (Explorer, taskbar and the SDL window): original art, see
# assets/icons/README.md.
if(WIN32)
    enable_language(RC)
    target_sources(BreathOfFireSNESRecomp PRIVATE assets/icons/bof-game.rc)
endif()
# The guarded IPS applier, for languages from the player's own patch (src/bof_lang.c).
snesrecomp_target_content_packs(BreathOfFireSNESRecomp)

# ROM identity. rom_identity.txt is the one place the digests live: the build
# turns it into snesrecomp_rom_identity.h (SNESRECOMP_ROM_EXPECTED_SHA256 and
# friends) for src/main.c, and tools/regen.sh, scripts/package_release.sh and
# the release workflow read the same file. A revision bump is one edit there.
snesrecomp_rom_identity(BreathOfFireSNESRecomp ${CMAKE_SOURCE_DIR}/rom_identity.txt)

# Generated recompiler output. Not committed: it is derived from a copyrighted
# ROM, so every developer regenerates it locally from their own copy -- and a
# release does not ship it either. With -DSNESRECOMP_SETUP_HOST=ON and an empty
# src/gen/, this builds the SETUP HOST instead: the same executable minus the
# recompiled code, whose only path is the launcher's Generate & rebuild wizard.
# That is what release zips contain; the player's machine produces the
# playable binary from their own ROM. Without the option an empty src/gen/ is
# still a hard error (the framework owns the message).
snesrecomp_target_generated_code(BreathOfFireSNESRecomp ${CMAKE_SOURCE_DIR}/src/gen)

# The mod catalog. This names WHERE the packages are; the framework owns the
# layout they are staged into beside the executable, and stages them on every
# build OF THE EXECUTABLE -- including the launcher's own Generate & rebuild on
# a player's machine, which builds only this target and would skip a sibling
# ALL target. mods/preloaded/packages/ holds reviewed, default-disabled
# packages; players install .snesmod archives through the launcher.
# snesrecomp/docs/MOD_PACKAGES.md.
#
# It used to be `snesrecomp_target_stage_dir(... ${CMAKE_SOURCE_DIR}/mods mods)`
# -- the destination spelled per title, which is how three ports in the same
# workspace ended up shipping an empty Mods page and nothing said so. Declaring
# it is now also enforced: a project with packages that never calls this fails
# to configure.
snesrecomp_target_mod_catalog(BreathOfFireSNESRecomp ${CMAKE_SOURCE_DIR}/mods/preloaded)
# The toolkit's GLSL presets (CRT, LCD, sharp pixels, xBRZ, HQx) beside the exe
# in assets/shaders, with their licenses. Picked in the settings menu.
snesrecomp_target_shader_presets(BreathOfFireSNESRecomp)
# Optional RetroArch slang presets (CRT-Royale, crt-guest-advanced, crt-geom, crt-easymode,
# ScaleFX, Blargg NTSC) through librashader: only with -DSNESRECOMP_LIBRASHADER=ON and after
# tools/shaders/fetch_slang.sh has filled third_party/ (third-party files, not committed).
set(BOF_SLANG_DIR ${CMAKE_SOURCE_DIR}/third_party/slang-shaders)
set(BOF_LIBRASHADER_DIR ${CMAKE_SOURCE_DIR}/third_party/librashader)
if(SNESRECOMP_LIBRASHADER AND EXISTS ${BOF_SLANG_DIR}/crt AND EXISTS ${BOF_LIBRASHADER_DIR}/librashader.dll)
    file(GLOB BOF_SLANG_WRAPPERS ${CMAKE_SOURCE_DIR}/assets/shaders-slang/*.slangp)
    add_custom_command(TARGET BreathOfFireSNESRecomp POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:BreathOfFireSNESRecomp>/assets/shaders/slang-shaders
        COMMAND ${CMAKE_COMMAND} -E copy_directory ${BOF_SLANG_DIR}/crt $<TARGET_FILE_DIR:BreathOfFireSNESRecomp>/assets/shaders/slang-shaders/crt
        COMMAND ${CMAKE_COMMAND} -E copy_directory ${BOF_SLANG_DIR}/blurs $<TARGET_FILE_DIR:BreathOfFireSNESRecomp>/assets/shaders/slang-shaders/blurs
        COMMAND ${CMAKE_COMMAND} -E copy_directory ${BOF_SLANG_DIR}/edge-smoothing $<TARGET_FILE_DIR:BreathOfFireSNESRecomp>/assets/shaders/slang-shaders/edge-smoothing
        COMMAND ${CMAKE_COMMAND} -E copy_directory ${BOF_SLANG_DIR}/ntsc $<TARGET_FILE_DIR:BreathOfFireSNESRecomp>/assets/shaders/slang-shaders/ntsc
        COMMAND ${CMAKE_COMMAND} -E copy_directory ${BOF_SLANG_DIR}/include $<TARGET_FILE_DIR:BreathOfFireSNESRecomp>/assets/shaders/slang-shaders/include
        COMMAND ${CMAKE_COMMAND} -E copy ${BOF_SLANG_DIR}/stock.slang ${BOF_SLANG_DIR}/README.md $<TARGET_FILE_DIR:BreathOfFireSNESRecomp>/assets/shaders/slang-shaders/
        COMMAND ${CMAKE_COMMAND} -E copy ${BOF_SLANG_WRAPPERS} $<TARGET_FILE_DIR:BreathOfFireSNESRecomp>/assets/shaders/
        COMMAND ${CMAKE_COMMAND} -E copy ${BOF_LIBRASHADER_DIR}/librashader.dll $<TARGET_FILE_DIR:BreathOfFireSNESRecomp>/
        COMMAND ${CMAKE_COMMAND} -E copy ${BOF_LIBRASHADER_DIR}/LICENSE.md $<TARGET_FILE_DIR:BreathOfFireSNESRecomp>/assets/shaders/_licenses/librashader-MPL-2.0.md
        VERBATIM)
endif()
# Any other directory the game reads exe-relative (a translations/ table, ...)
# is staged with snesrecomp_target_stage_dir, never with a separate ALL target.

target_include_directories(BreathOfFireSNESRecomp PRIVATE
    ${SNESRECOMP_RUNNER_INCLUDE_DIRS}
    # common_rtl.c includes "config.h": the desktop key-map / Config contract
    # the framework host supplies (snesrecomp_target_desktop_host below).
    ${SNESRECOMP_ROOT}/runner/src/desktop
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_SOURCE_DIR}/recomp
)
target_link_libraries(BreathOfFireSNESRecomp PRIVATE ${SNESRECOMP_RUNNER_LIBRARIES})
if(NOT WIN32)
    # A few Windows C runtime names in src/bof_*.c (src/bof_port.h).
    file(GLOB _bof_sources CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/src/bof_*.c)
    set_source_files_properties(${_bof_sources} ${SNESRECOMP_ROOT}/runner/src/desktop/host_main.c PROPERTIES COMPILE_OPTIONS "-include;${CMAKE_SOURCE_DIR}/src/bof_port.h")
endif()
# Text-to-speech (src/bof_tts.c) speaks through SAPI 5.
if(WIN32)
    target_link_libraries(BreathOfFireSNESRecomp PRIVATE sapi ole32 advapi32)
endif()
target_compile_definitions(BreathOfFireSNESRecomp PRIVATE
    SNES_GAME_VERSION="${SNESRECOMP_BUILD_VERSION}"
    SNES_GAME_TITLE="Breath of Fire"
)
snesrecomp_target_sdl(BreathOfFireSNESRecomp)

# SDL3.dll for the launcher. The game links SDL3 statically, so nothing beside the exe used to carry an SDL3
# library, and the Companion's controller page (Companion.Launcher.Input's Sdl3ControllerBackend, which loads
# SDL3.dll from the game folder) found none: no controller was ever listed or testable there, whatever its kind
# (Reddit: "not detecting my ROG Ally"). This re-links the same static SDL3 the game uses into SDL3.dll beside the
# exe, so the launcher sees exactly the controllers, gamepad database and HIDAPI drivers the game does.
if(WIN32 AND TARGET SDL3::SDL3-static AND NOT TARGET SDL3::SDL3-shared)
    add_library(bof_sdl3_dll SHARED ${CMAKE_SOURCE_DIR}/cmake/sdl3_dll.c)
    # Spelled out: CMake's WHOLE_ARCHIVE feature emits --push-state, which this toolchain's lld does not take.
    target_link_options(bof_sdl3_dll PRIVATE -Wl,--whole-archive $<TARGET_FILE:SDL3::SDL3-static> -Wl,--no-whole-archive
        -Wl,--export-all-symbols -s)
    target_link_libraries(bof_sdl3_dll PRIVATE SDL3::SDL3-static)
    set_target_properties(bof_sdl3_dll PROPERTIES OUTPUT_NAME SDL3 PREFIX ""
        RUNTIME_OUTPUT_DIRECTORY $<TARGET_FILE_DIR:BreathOfFireSNESRecomp>
        ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/sdl3_dll)
    add_dependencies(BreathOfFireSNESRecomp bof_sdl3_dll)
endif()
# The same for Linux, where the Companion looks for libSDL3.so.0 in the game folder.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND TARGET SDL3::SDL3-static AND NOT TARGET SDL3::SDL3-shared)
    add_library(bof_sdl3_so SHARED ${CMAKE_SOURCE_DIR}/cmake/sdl3_dll.c)
    set_target_properties(SDL3-static PROPERTIES POSITION_INDEPENDENT_CODE ON)
    target_link_options(bof_sdl3_so PRIVATE -Wl,--whole-archive $<TARGET_FILE:SDL3::SDL3-static> -Wl,--no-whole-archive -s)
    target_link_libraries(bof_sdl3_so PRIVATE SDL3::SDL3-static)
    set_target_properties(bof_sdl3_so PROPERTIES OUTPUT_NAME SDL3 SUFFIX .so.0 NO_SONAME ON
        LIBRARY_OUTPUT_DIRECTORY $<TARGET_FILE_DIR:BreathOfFireSNESRecomp>)
    target_link_options(bof_sdl3_so PRIVATE -Wl,-soname,libSDL3.so.0)
    add_dependencies(BreathOfFireSNESRecomp bof_sdl3_so)
endif()

# Archipelago client (src/bof_ap.c, src/bof_ap_net.c, src/bof_ws.c): libcurl + yyjson, fetched pinned
# (cmake/archipelago.cmake), and zlib for permessage-deflate (the toolchain's, which the engine already links).
option(BOF_ARCHIPELAGO "Build the Archipelago multiworld client" ON)
if(BOF_ARCHIPELAGO)
    include(cmake/archipelago.cmake)
    target_sources(BreathOfFireSNESRecomp PRIVATE src/bof_ap.c src/bof_ap_net.c src/bof_ws.c)
    target_link_libraries(BreathOfFireSNESRecomp PRIVATE CURL::libcurl_static bof_yyjson ZLIB::ZLIB)
    target_compile_definitions(BreathOfFireSNESRecomp PRIVATE BOF_ARCHIPELAGO=1)
    if(WIN32)
        # DPAPI for the stored password; BCrypt for the WebSocket key, frame masks and the SHA-1 upgrade check
        target_link_libraries(BreathOfFireSNESRecomp PRIVATE crypt32 bcrypt)
    else()
        # SHA-1 for the WebSocket upgrade; and the same libcurl carries RetroAchievements (the engine's own
        # find_package(CURL) is skipped on Android and would tie a Linux build to the player's distribution).
        target_link_libraries(BreathOfFireSNESRecomp PRIVATE mbedcrypto)
        target_compile_definitions(BreathOfFireSNESRecomp PRIVATE SNESRECOMP_RA_CURL=1)
    endif()
    # The WebSocket client on its own, for tools/test/ws/ws_test.py (not built by default).
    add_executable(bof_ws_test EXCLUDE_FROM_ALL tools/test/ws/ws_client.c src/bof_ws.c)
    target_include_directories(bof_ws_test PRIVATE src)
    target_link_libraries(bof_ws_test PRIVATE CURL::libcurl_static ZLIB::ZLIB $<IF:$<BOOL:${WIN32}>,bcrypt,mbedcrypto>)
else()
    target_sources(BreathOfFireSNESRecomp PRIVATE src/bof_ap.c src/bof_ap_net.c)   # stubs: AP rows say "not in this build"
endif()

# bof.apworld (the Archipelago world, tools/apworld/bof packed as Archipelago's custom_worlds takes it):
# `cmake --build build --target apworld` writes build/archipelago/bof.apworld. Releases pack it too
# (scripts/package_release.sh).
find_package(Python3 COMPONENTS Interpreter)
if(Python3_FOUND)
    add_custom_target(apworld
        COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tools/apworld/build_apworld.py --out ${CMAKE_BINARY_DIR}/archipelago/bof.apworld
        COMMENT "Packing bof.apworld"
        VERBATIM)
endif()

# The desktop host: launcher flow, ROM resolution, config.ini + [KeyMap],
# window + SDL/OpenGL presenters, audio, gamepads, the save-state browser and
# rewind filmstrip, the pacing clock, crash handlers and the post-mortem
# report. src/main.c is the shim that names this title and supplies its
# hooks; the host is the framework's and improves on a submodule pull.
# Add TIER2 once this port reads the interpreter-gap manifest after each run.
snesrecomp_target_desktop_host(BreathOfFireSNESRecomp)
# rom.cfg (the ROM the wizard set this project up from; git-ignored) is
# staged beside the executable when none is there yet, so the first launch
# opens on that dump rather than asking for one.
snesrecomp_target_rom_cache(BreathOfFireSNESRecomp)

# No recomp-ui: the Breath of Fire Companion Launcher (launcher/) is the only launcher. Without
# RECOMP_LAUNCHER the host opens the ROM given on the command line, the cached rom.cfg, or a native
# file picker.

# Netplay is not built into this target.
# No multitap: two seats, one controller per port.

# Randomizer generator self-test (tools/rando/check.c): bof_rando_check <rom.sfc> [seeds]. Same generator source as
# the game; reads the player's ROM and changes nothing.
add_executable(bof_rando_check EXCLUDE_FROM_ALL tools/rando/check.c src/bof_rando_gen.c)
target_include_directories(bof_rando_check PRIVATE src)
