target_sources(we_core PRIVATE
    src/audio/opus_stream.cpp
    src/audio/audio_mixer.cpp
    src/audio/input_backend.cpp
    src/audio/file_save_backend.cpp
    src/audio/video_backend.cpp
)

if(ANDROID)
    target_sources(white_eternity PRIVATE
        src/audio/oboe_driver.cpp
    )
endif()

if(WE_BUILD_TESTS AND TARGET we_core_tests)
    target_sources(we_core_tests PRIVATE
        tests/audio_test.cpp
    )
endif()
