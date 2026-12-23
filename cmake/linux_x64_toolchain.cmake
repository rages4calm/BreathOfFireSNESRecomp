# Builds the Linux game on another system with clang + lld against a Debian 11 sysroot (glibc 2.31), so it runs on
# any distribution from 2020 on. LINUX_SYSROOT names the sysroot folder: usr/include, usr/lib/x86_64-linux-gnu,
# usr/lib/gcc/x86_64-linux-gnu/10, lib/x86_64-linux-gnu and lib64 of a Debian 11 with SDL's build packages.
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
file(TO_CMAKE_PATH "$ENV{LINUX_SYSROOT}" CMAKE_SYSROOT)
if(NOT EXISTS "${CMAKE_SYSROOT}/usr/include/stdio.h")
    message(FATAL_ERROR "Set LINUX_SYSROOT to a Debian 11 sysroot")
endif()
set(CMAKE_C_COMPILER clang)
set(CMAKE_CXX_COMPILER clang++)
set(CMAKE_ASM_COMPILER clang)
foreach(_lang C CXX ASM)
    set(CMAKE_${_lang}_COMPILER_TARGET x86_64-linux-gnu)
    set(CMAKE_${_lang}_FLAGS_INIT "--gcc-toolchain=${CMAKE_SYSROOT}/usr")
endforeach()
set(CMAKE_AR llvm-ar)
set(CMAKE_RANLIB llvm-ranlib)
# The C++ runtime goes into the program: distributions differ in which one they have.
set(CMAKE_EXE_LINKER_FLAGS_INIT "-fuse-ld=lld -static-libgcc -static-libstdc++")
set(CMAKE_SHARED_LINKER_FLAGS_INIT "-fuse-ld=lld -static-libgcc -static-libstdc++")
set(CMAKE_LIBRARY_ARCHITECTURE x86_64-linux-gnu)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
set(ENV{PKG_CONFIG_SYSROOT_DIR} "${CMAKE_SYSROOT}")
set(ENV{PKG_CONFIG_LIBDIR} "${CMAKE_SYSROOT}/usr/lib/x86_64-linux-gnu/pkgconfig;${CMAKE_SYSROOT}/usr/share/pkgconfig")
# pkgconf on Windows otherwise guesses each package's prefix from where its .pc file lies, wrong for Debian's layout.
set(ENV{PKG_CONFIG_DONT_DEFINE_PREFIX} 1)
# SDL opens the desktop's libraries while the game runs, by the name it finds here: libX11.so is a link to libX11.so.6.x and
# SDL takes "libX11.so.6" from that. In a sysroot unpacked on Windows it is a plain copy, and SDL would ask for "libX11.so",
# which only developers have installed: no window and no sound for a player. So SDL is given the full file names.
foreach(_lib X11 Xext Xcursor Xi Xfixes Xrandr Xrender Xss Xtst asound pulse jack udev drm gbm pipewire-0.3 decor-0
        wayland-client wayland-cursor wayland-egl xkbcommon)
    file(GLOB _real "${CMAKE_SYSROOT}/usr/lib/x86_64-linux-gnu/lib${_lib}.so.*.*.*")
    if(_real)
        list(GET _real 0 _real)
        string(TOUPPER "${_lib}" _name)
        string(REPLACE "-" "_" _name "${_name}")
        set(${_name}_LIB "${_real}" CACHE FILEPATH "Library SDL opens at run time" FORCE)
    endif()
endforeach()
file(GLOB _real "${CMAKE_SYSROOT}/usr/lib/x86_64-linux-gnu/libusb-1.0.so.0")     # taken as it is
if(_real)
    list(GET _real 0 _real)
    set(LibUSB_LIBRARY "${_real}" CACHE FILEPATH "Library SDL opens at run time" FORCE)
endif()
