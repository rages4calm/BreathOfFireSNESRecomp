# Linux and Android: zlib built in, pinned by SHA-256. The engine's save-state store needs uncompress2 (zlib 1.2.9),
# which Android's own libz only exports on newer systems, and a Linux player should not have to match our distro.
# Windows keeps the toolchain's static libz.
include(FetchContent)
FetchContent_Declare(ZLIB
    URL https://github.com/madler/zlib/releases/download/v1.3.1/zlib-1.3.1.tar.xz
    URL_HASH SHA256=38ef96b8dfe510d42707d9c781877914792541133e1870841463bfa73f883e32
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    EXCLUDE_FROM_ALL
    OVERRIDE_FIND_PACKAGE)
set(ZLIB_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SKIP_INSTALL_ALL ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(ZLIB)
set_target_properties(zlibstatic PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(zlibstatic INTERFACE
    $<BUILD_INTERFACE:${zlib_SOURCE_DIR}> $<BUILD_INTERFACE:${zlib_BINARY_DIR}>)
if(NOT TARGET ZLIB::ZLIB)
    add_library(ZLIB::ZLIB ALIAS zlibstatic)
endif()
# The engine's save-state store test-compiles against ZLIB::ZLIB before using it. That separate test project cannot see
# a target built here, so answer for it: this zlib is built by the same compiler.
set(RECOMP_PERSISTENCE_SYSTEM_ZLIB_USABLE ON CACHE INTERNAL "")
