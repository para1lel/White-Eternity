include(FetchContent)

if(POLICY CMP0169)
    cmake_policy(SET CMP0169 OLD)
endif()

# Ensure older upstream CMakeLists (e.g. libogg, freetype) configure cleanly under CMake 4.x.
set(CMAKE_POLICY_VERSION_MINIMUM 3.5 CACHE STRING "" FORCE)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(FETCHCONTENT_QUIET ON)

# --- 1. xxHash v0.8.3 (header-only XXH3_64bits) ---
FetchContent_Declare(
    xxhash
    URL https://github.com/Cyan4973/xxHash/archive/refs/tags/v0.8.3.tar.gz
    URL_HASH SHA256=aae608dfe8213dfd05d909a57718ef82f30722c392344583d3f39050c7f29a80
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_GetProperties(xxhash)
if(NOT xxhash_POPULATED)
    FetchContent_Populate(xxhash)
endif()

add_library(we_xxhash INTERFACE)
target_include_directories(we_xxhash SYSTEM INTERFACE "${xxhash_SOURCE_DIR}")
target_compile_definitions(we_xxhash INTERFACE XXH_INLINE_ALL)
add_library(we::xxhash ALIAS we_xxhash)

# --- 2. nlohmann/json v3.11.3 (single-header json.hpp) ---
FetchContent_Declare(
    nlohmann_json
    URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.hpp
    URL_HASH SHA256=9bea4c8066ef4a1c206b2be5a36302f8926f7fdc6087af5d20b417d0cf103ea6
    DOWNLOAD_NO_EXTRACT TRUE
)
FetchContent_GetProperties(nlohmann_json)
if(NOT nlohmann_json_POPULATED)
    FetchContent_Populate(nlohmann_json)
endif()

set(WE_NLOHMANN_INC "${CMAKE_CURRENT_BINARY_DIR}/nlohmann_inc")
file(MAKE_DIRECTORY "${WE_NLOHMANN_INC}/nlohmann")
configure_file(
    "${nlohmann_json_SOURCE_DIR}/json.hpp"
    "${WE_NLOHMANN_INC}/nlohmann/json.hpp"
    COPYONLY
)
add_library(we_nlohmann_json INTERFACE)
target_include_directories(we_nlohmann_json SYSTEM INTERFACE "${WE_NLOHMANN_INC}")
add_library(we::nlohmann_json ALIAS we_nlohmann_json)

# --- 3. libwebp v1.5.0 (decode-only webpdecoder target) ---
set(WEBP_BUILD_ANIM_UTILS OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_CWEBP OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_DWEBP OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_GIF2WEBP OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_IMG2WEBP OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_VWEBP OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_WEBPINFO OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_LIBWEBPMUX OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_WEBPMUX OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_EXTRAS OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_WEBP_JS OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_FUZZTEST OFF CACHE BOOL "" FORCE)
set(WEBP_LINK_STATIC ON CACHE BOOL "" FORCE)
FetchContent_Declare(
    libwebp
    URL https://github.com/webmproject/libwebp/archive/refs/tags/v1.5.0.tar.gz
    URL_HASH SHA256=668c9aba45565e24c27e17f7aaf7060a399f7f31dba6c97a044e1feacb930f37
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    EXCLUDE_FROM_ALL
)
FetchContent_MakeAvailable(libwebp)

add_library(we_webpdecoder INTERFACE)
target_link_libraries(we_webpdecoder INTERFACE webpdecoder)
target_include_directories(we_webpdecoder SYSTEM INTERFACE "${libwebp_SOURCE_DIR}/src")
add_library(we::webpdecoder ALIAS we_webpdecoder)

# --- 4. FreeType v2.13.3 (TTF glyph rasterization for LXGW WenKai) ---
set(FT_DISABLE_ZLIB ON CACHE BOOL "" FORCE)
set(FT_DISABLE_BZIP2 ON CACHE BOOL "" FORCE)
set(FT_DISABLE_PNG ON CACHE BOOL "" FORCE)
set(FT_DISABLE_HARFBUZZ ON CACHE BOOL "" FORCE)
set(FT_DISABLE_BROTLI ON CACHE BOOL "" FORCE)
set(SKIP_INSTALL_ALL ON CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    freetype
    URL https://github.com/freetype/freetype/archive/refs/tags/VER-2-13-3.tar.gz
    URL_HASH SHA256=bc5c898e4756d373e0d991bab053036c5eb2aa7c0d5c67e8662ddc6da40c4103
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(freetype)

add_library(we_freetype INTERFACE)
target_link_libraries(we_freetype INTERFACE freetype)
target_include_directories(we_freetype SYSTEM INTERFACE "${freetype_SOURCE_DIR}/include")
add_library(we::freetype ALIAS we_freetype)

# --- 5. libogg v1.3.5 ---
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(INSTALL_DOCS OFF CACHE BOOL "" FORCE)
set(INSTALL_PKG_CONFIG_MODULE OFF CACHE BOOL "" FORCE)
set(INSTALL_CMAKE_PACKAGE_MODULE OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    libogg
    URL https://github.com/xiph/ogg/archive/refs/tags/v1.3.5.tar.gz
    URL_HASH SHA256=f6f1b04cfa4e98b70ffe775d5e302d9c6b98541f05159af6de2d6617817ed7d6
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(libogg)

add_library(we_ogg INTERFACE)
target_link_libraries(we_ogg INTERFACE ogg)
target_include_directories(we_ogg SYSTEM INTERFACE
    "${libogg_SOURCE_DIR}/include"
    "${libogg_BINARY_DIR}/include"
)
add_library(we::ogg ALIAS we_ogg)

# --- 6. libopus v1.5.2 ---
set(OPUS_BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(OPUS_BUILD_PROGRAMS OFF CACHE BOOL "" FORCE)
set(OPUS_BUILD_SHARED_LIBRARY OFF CACHE BOOL "" FORCE)
set(OPUS_INSTALL_PKG_CONFIG_MODULE OFF CACHE BOOL "" FORCE)
set(OPUS_INSTALL_CMAKE_CONFIG_MODULE OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    libopus
    URL https://github.com/xiph/opus/archive/refs/tags/v1.5.2.tar.gz
    URL_HASH SHA256=9480e329e989f70d69886ded470c7f8cfe6c0667cc4196d4837ac9e668fb7404
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(libopus)

add_library(we_opus INTERFACE)
target_link_libraries(we_opus INTERFACE opus)
target_include_directories(we_opus SYSTEM INTERFACE "${libopus_SOURCE_DIR}/include")
add_library(we::opus ALIAS we_opus)

# --- 7. opusfile v0.12 (streaming Ogg Opus decoder, memory/callback only, no HTTP/OpenSSL) ---
FetchContent_Declare(
    opusfile
    URL https://github.com/xiph/opusfile/archive/refs/tags/v0.12.tar.gz
    URL_HASH SHA256=a20a1dff1cdf0719d1e995112915e9966debf1470ee26bb31b2f510ccf00ef40
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_GetProperties(opusfile)
if(NOT opusfile_POPULATED)
    FetchContent_Populate(opusfile)
endif()

add_library(we_opusfile STATIC
    "${opusfile_SOURCE_DIR}/src/info.c"
    "${opusfile_SOURCE_DIR}/src/internal.c"
    "${opusfile_SOURCE_DIR}/src/opusfile.c"
    "${opusfile_SOURCE_DIR}/src/stream.c"
)
target_include_directories(we_opusfile SYSTEM PUBLIC "${opusfile_SOURCE_DIR}/include")
target_include_directories(we_opusfile PRIVATE "${opusfile_SOURCE_DIR}/src")
target_link_libraries(we_opusfile PUBLIC we::ogg we::opus)
target_compile_options(we_opusfile PRIVATE -w)
add_library(we::opusfile ALIAS we_opusfile)

# --- 8. zstd v1.5.7 (decode-only for WepkCodec::kZstdR8 dissolve & gaiji masks) ---
set(ZSTD_BUILD_PROGRAMS OFF CACHE BOOL "" FORCE)
set(ZSTD_BUILD_SHARED OFF CACHE BOOL "" FORCE)
set(ZSTD_BUILD_STATIC ON CACHE BOOL "" FORCE)
set(ZSTD_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(ZSTD_BUILD_COMPRESSION OFF CACHE BOOL "" FORCE)
set(ZSTD_BUILD_DECOMPRESSION ON CACHE BOOL "" FORCE)
set(ZSTD_LEGACY_SUPPORT OFF CACHE BOOL "" FORCE)
set(ZSTD_MULTITHREAD_SUPPORT OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    zstd
    URL https://github.com/facebook/zstd/archive/refs/tags/v1.5.7.tar.gz
    URL_HASH SHA256=37d7284556b20954e56e1ca85b80226768902e2edabd3b649e9e72c0c9012ee3
    SOURCE_SUBDIR build/cmake
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(zstd)

add_library(we_zstd INTERFACE)
target_link_libraries(we_zstd INTERFACE libzstd_static)
target_include_directories(we_zstd SYSTEM INTERFACE "${zstd_SOURCE_DIR}/lib")
add_library(we::zstd ALIAS we_zstd)
