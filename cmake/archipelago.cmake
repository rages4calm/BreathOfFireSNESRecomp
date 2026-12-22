# Archipelago client dependencies (src/bof_ap_net.c, src/bof_ws.c), fetched at configure time and pinned by SHA-256,
# never committed: libcurl (curl licence, MIT-style) for the connection, with Schannel for wss:// so no OpenSSL or CA
# bundle ships; yyjson (MIT) for JSON. BOF_ARCHIPELAGO=OFF builds the game without the client.
# permessage-deflate (src/bof_ws.c) uses zlib, found here: the toolchain's static libz, which the engine's
# persistence core already links, so nothing new is fetched or shipped for it.
include(FetchContent)
find_package(ZLIB 1.2.9 REQUIRED)

FetchContent_Declare(bof_curl
    URL https://curl.se/download/curl-8.24.0.tar.xz
    URL_HASH SHA256=fc2186817a3966cc99567da5d7284bcd5ed0538d654a634f666ebeeeebe4b174
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_Declare(bof_yyjson
    URL https://github.com/ibireme/yyjson/archive/refs/tags/0.13.0.tar.gz
    URL_HASH SHA256=34e0f62a2bc11ab20d601e8ca1cc2b2079503aa45119a19133d89d19b94a0fae
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)

# libcurl: static, HTTP + WebSocket only, Schannel TLS, no optional libraries.
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(BUILD_STATIC_LIBS ON CACHE BOOL "" FORCE)
set(BUILD_CURL_EXE OFF CACHE BOOL "" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(BUILD_LIBCURL_DOCS OFF CACHE BOOL "" FORCE)
set(BUILD_MISC_DOCS OFF CACHE BOOL "" FORCE)
set(ENABLE_CURL_MANUAL OFF CACHE BOOL "" FORCE)
set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(CURL_DISABLE_INSTALL ON CACHE BOOL "" FORCE)
set(HTTP_ONLY ON CACHE BOOL "" FORCE)
set(CURL_DISABLE_WEBSOCKETS OFF CACHE BOOL "" FORCE)
if(WIN32)
    set(CURL_USE_SCHANNEL ON CACHE BOOL "" FORCE)
else()
    include(cmake/mbedtls.cmake)
endif()
set(CURL_USE_OPENSSL OFF CACHE BOOL "" FORCE)
set(CURL_USE_LIBPSL OFF CACHE BOOL "" FORCE)
set(CURL_USE_LIBSSH2 OFF CACHE BOOL "" FORCE)
set(CURL_USE_PKGCONFIG OFF CACHE BOOL "" FORCE)
set(CURL_ZLIB OFF CACHE STRING "" FORCE)
set(CURL_BROTLI OFF CACHE STRING "" FORCE)
set(CURL_ZSTD OFF CACHE STRING "" FORCE)
set(USE_NGHTTP2 OFF CACHE BOOL "" FORCE)
set(USE_LIBIDN2 OFF CACHE BOOL "" FORCE)
set(USE_WIN32_IDN OFF CACHE BOOL "" FORCE)
set(CURL_DISABLE_COOKIES ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(bof_curl)

FetchContent_GetProperties(bof_yyjson)
if(NOT bof_yyjson_POPULATED)
    FetchContent_Populate(bof_yyjson)
endif()
add_library(bof_yyjson STATIC ${bof_yyjson_SOURCE_DIR}/src/yyjson.c)
target_include_directories(bof_yyjson PUBLIC ${bof_yyjson_SOURCE_DIR}/src)
