cmake_minimum_required(VERSION 3.22.1)
project(WhiteEternityNative LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(WE_BUILD_TESTS "Build host GoogleTest unit tests" OFF)

add_subdirectory(third_party)

add_library(we_core STATIC
    src/wepk.cpp
    src/vfs.cpp
    src/engine_api.cpp
)

target_include_directories(we_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(we_core PUBLIC
    we::xxhash
    we::nlohmann_json
    we::webpdecoder
    we::freetype
    we::opusfile
    we::zstd
)

target_compile_options(we_core PRIVATE
    -Wall
    -Wextra
    -Wpedantic
)

if(ANDROID)
    find_package(game-activity REQUIRED CONFIG)
    find_package(games-frame-pacing REQUIRED CONFIG)
    find_package(oboe REQUIRED CONFIG)

    add_library(white_eternity SHARED
        src/android_main.cpp
    )

    target_compile_options(white_eternity PRIVATE
        -Wall
        -Wextra
        -Wpedantic
    )

    # Enforce 16 KiB ELF segment alignment for Android 15+ devices.
    target_link_options(white_eternity PRIVATE
        -Wl,-z,max-page-size=16384
    )

    target_link_libraries(white_eternity PRIVATE
        we_core
        game-activity::game-activity_static
        games-frame-pacing::swappy_static
        oboe::oboe
        EGL
        GLESv3
        android
        log
    )
endif()

if(WE_BUILD_TESTS AND NOT ANDROID)
    enable_testing()
    find_package(GTest REQUIRED)

    add_executable(we_core_tests
        tests/wepk_test.cpp
        tests/engine_integration_test.cpp
    )

    target_link_libraries(we_core_tests PRIVATE
        we_core
        GTest::gtest_main
    )

    target_compile_options(we_core_tests PRIVATE
        -Wall
        -Wextra
        -Wpedantic
    )
endif()

# Optional per-subsystem CMake fragments (avoids merge conflicts across parallel engine tracks).
include(cmake/vm.cmake OPTIONAL)
include(cmake/render.cmake OPTIONAL)
include(cmake/audio.cmake OPTIONAL)

if(TARGET we_core_tests)
    include(GoogleTest)
    gtest_discover_tests(we_core_tests)
endif()
