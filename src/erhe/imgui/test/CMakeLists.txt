set(_target "erhe_imgui_tests")
add_executable(${_target}
    main.cpp
    test_clip_scissor.cpp
    test_finger_mouse.cpp
)

target_link_libraries(${_target}
    PRIVATE
        erhe::imgui
        GTest::gtest
)

target_compile_definitions(${_target} PRIVATE ERHE_IMGUI_TEST_FONT="${CMAKE_SOURCE_DIR}/res/fonts/SourceSansPro-Regular.otf")

erhe_target_settings(${_target} "erhe/tests")

erhe_add_test(${_target})
add_dependencies(erhe_tests ${_target})
