# TLS for Linux and Android: Mbed TLS 3.6 LTS (Apache-2.0), built in and pinned by SHA-256. Windows uses Schannel.
# Certificates are the system's own, read from the folder below; none ship with the game. Android keeps one file per
# authority there; every common Linux distribution has the folder too (Fedora links it to its bundle).
FetchContent_Declare(mbedtls
    URL https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-3.6.8/mbedtls-3.6.8.tar.bz2
    URL_HASH SHA256=bc54b818e87f49c0b3281dd85d24adaede0e63b4e822e3fbd49c005a38b9595b
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    EXCLUDE_FROM_ALL)
set(ENABLE_PROGRAMS OFF CACHE BOOL "" FORCE)
set(ENABLE_TESTING OFF CACHE BOOL "" FORCE)
set(MBEDTLS_FATAL_WARNINGS OFF CACHE BOOL "" FORCE)
set(GEN_FILES OFF CACHE BOOL "" FORCE)
set(DISABLE_PACKAGE_CONFIG_AND_INSTALL ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(mbedtls)
# Achievements and Archipelago each have a thread of their own.
foreach(_t mbedcrypto mbedx509 mbedtls)
    set_target_properties(${_t} PROPERTIES POSITION_INDEPENDENT_CODE ON)
    target_compile_definitions(${_t} PUBLIC MBEDTLS_THREADING_C MBEDTLS_THREADING_PTHREAD)
endforeach()

set(CURL_USE_MBEDTLS ON CACHE BOOL "" FORCE)
set(CURL_USE_SCHANNEL OFF CACHE BOOL "" FORCE)
set(MBEDTLS_INCLUDE_DIR ${mbedtls_SOURCE_DIR}/include CACHE PATH "" FORCE)
set(MBEDTLS_LIBRARY mbedtls CACHE STRING "" FORCE)
set(MBEDX509_LIBRARY mbedx509 CACHE STRING "" FORCE)
set(MBEDCRYPTO_LIBRARY mbedcrypto CACHE STRING "" FORCE)
set(HAVE_MBEDTLS_DES_CRYPT_ECB 1 CACHE INTERNAL "")   # not built yet when curl would test for it
set(CURL_CA_BUNDLE none CACHE STRING "" FORCE)
if(ANDROID)
    set(CURL_CA_PATH /system/etc/security/cacerts CACHE STRING "" FORCE)
else()
    set(CURL_CA_PATH /etc/ssl/certs CACHE STRING "" FORCE)
endif()
set(CURL_CA_PATH_SET TRUE CACHE INTERNAL "")
