set(_target "editor_game_tests")
add_executable(${_target}
    main.cpp
    # The editor sources under test are compiled directly into the test
    # executable: the editor itself is an executable, so there is no editor
    # library to link against. The character types need erhe::physics and glm only; Bot_driver
    # reads the navigation path result's header-only types.
    ${CMAKE_CURRENT_SOURCE_DIR}/../bot_driver.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../character_controller.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../follow_camera.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../game.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../player_driver.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../scripted_driver.cpp
    test_bot_driver.cpp
    test_character_controller.cpp
    test_follow_camera.cpp
    test_game.cpp
    test_player_driver.cpp
    test_scripted_driver.cpp
)

# "game/character_controller.hpp" is reached relative to the editor source root.
target_include_directories(${_target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../..)

target_link_libraries(${_target}
    PRIVATE
        erhe::physics
        erhe::file
        erhe::item
        erhe::log
        glm::glm-header-only
        GTest::gtest
)

erhe_target_settings(${_target} "erhe/tests")

add_dependencies(erhe_tests ${_target})

include(GoogleTest)
gtest_discover_tests(${_target})
