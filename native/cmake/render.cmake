# Phase 2B render subsystem (owned by @asset-arch).
# Portable decode/text/scene files compile into we_core (Linux host + Android).
# GLES 3.0 backend compiles into white_eternity on Android only.

target_sources(we_core PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/../src/render/image_decoder.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../src/render/text_renderer.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../src/render/scene_state.cpp
)

if(ANDROID AND TARGET white_eternity)
    target_sources(white_eternity PRIVATE
        ${CMAKE_CURRENT_LIST_DIR}/../src/render/gles_renderer.cpp
    )
endif()

if(TARGET we_core_tests)
    target_sources(we_core_tests PRIVATE
        ${CMAKE_CURRENT_LIST_DIR}/../tests/render_test.cpp
    )
endif()
