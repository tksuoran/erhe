set(_target "bfxr_model_tests")
add_executable(${_target}
    recording_output.cpp
    recording_output.hpp
    test_collection.cpp
    test_collection_files.cpp
    test_sound_tab.cpp
)

target_link_libraries(${_target}
    PRIVATE
        bfxr_model
        GTest::gtest_main
        nlohmann_json::nlohmann_json
)

erhe_target_settings(${_target} "erhe/tests")

erhe_add_test(${_target})
add_dependencies(erhe_tests ${_target})
