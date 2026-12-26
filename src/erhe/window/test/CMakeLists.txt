set(_target "erhe_window_tests")
add_executable(${_target}
    main.cpp
    test_browser.cpp
    test_device_input.cpp
    test_file_drop.cpp
    test_emulated_screen.cpp
    test_background.cpp
    test_finger.cpp
    test_gesture_recognizer.cpp
    test_mouse_as_finger.cpp
    test_text.cpp
)

target_link_libraries(${_target}
    PRIVATE
        erhe::file
        erhe::log
        erhe::window
        glm::glm-header-only
        GTest::gtest
)

erhe_target_settings(${_target} "erhe/tests")

erhe_add_test(${_target})
add_dependencies(erhe_tests ${_target})
