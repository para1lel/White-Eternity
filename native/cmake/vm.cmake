target_sources(we_core PRIVATE
    src/vm/cp932_table.cpp
    src/vm/hcb_loader.cpp
    src/vm/text_decoder.cpp
    src/vm/save_format.cpp
    src/vm/fvp_vm.cpp
    src/vm/syscalls.cpp
)

if(WE_BUILD_TESTS AND TARGET we_core_tests)
    target_sources(we_core_tests PRIVATE
        tests/vm_test.cpp
        tests/text_test.cpp
        tests/save_test.cpp
    )
endif()
