set(_target "erhe_bfxr_tests")
add_executable(${_target}
    golden.cpp
    golden.hpp
    main.cpp
    parity.cpp
    parity.hpp
    reference_tool.cpp
    reference_tool.hpp
    required_synths.cpp
    required_synths.hpp
    test_decoder.cpp
    test_definitions.cpp
    test_editor_state.cpp
    test_file_formats.cpp
    test_js.cpp
    test_log.cpp
    test_log.hpp
    test_old_files.cpp
    test_parity.cpp
    test_puredata.cpp
    test_random.cpp
    test_silhouette.cpp
    test_synth.cpp
)

target_link_libraries(${_target}
    PRIVATE
        erhe::bfxr
        erhe::file
        erhe::log
        fmt::fmt
        GTest::gtest
        nlohmann_json::nlohmann_json
)

# The tests use the inline functions of js_math.hpp
target_compile_options(${_target} PRIVATE ${_bfxr_fp_options})

find_package(Python3 COMPONENTS Interpreter REQUIRED)
target_compile_definitions(${_target} PRIVATE
    ERHE_BFXR_TEST_PYTHON="${Python3_EXECUTABLE}"
    ERHE_BFXR_TEST_REFERENCE_TOOL="${CMAKE_SOURCE_DIR}/scripts/bfxr_reference.py"
    ERHE_BFXR_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/.."
)

erhe_target_settings(${_target} "erhe/tests")

erhe_add_test(${_target} SHARDS 12)
add_dependencies(erhe_tests ${_target})
