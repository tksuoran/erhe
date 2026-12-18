set(_target "hextiles_play_tests")
add_executable(${_target}
    ../../core/test/game_fixture.cpp
    ../../core/test/game_fixture.hpp
    ../../core/test/random_game.cpp
    ../../core/test/random_game.hpp
    ../../net/test/main.cpp
    ../../net/test/session_fixture.cpp
    ../../net/test/session_fixture.hpp
    test_attack_odds.cpp
    test_bot.cpp
    test_bot_decisions.cpp
    test_connection_store.cpp
    test_known_state.cpp
    test_map_animation.cpp
    test_map_sounds.cpp
    test_oracle_explorer.cpp
    test_path_search.cpp
    test_player_control.cpp
    test_rejoin_store.cpp
    test_replay_control.cpp
    test_report.cpp
    test_sample_reader.cpp
    test_unit_orders.cpp
    test_view_settings_store.cpp
)

target_link_libraries(${_target}
    PRIVATE
        erhe::file
        erhe::log
        erhe::net
        hextiles_core
        hextiles_net
        hextiles_play
        GTest::gtest
)

target_include_directories(${_target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../core/test ${CMAKE_CURRENT_SOURCE_DIR}/../../net/test)
target_compile_definitions(${_target} PRIVATE HEXTILES_TEST_RESOURCE_DIR="${CMAKE_SOURCE_DIR}/res/hextiles")

erhe_target_settings(${_target} "erhe/tests")

erhe_add_test(${_target})
add_dependencies(erhe_tests ${_target})
