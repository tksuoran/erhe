set(_target "power_deluxe_core_tests")
add_executable(${_target}
    game_fixture.cpp
    game_fixture.hpp
    main.cpp
    random_game.cpp
    random_game.hpp
    test_battle_oracle.cpp
    test_building.cpp
    test_capture.cpp
    test_cargo.cpp
    test_combat.cpp
    test_commands.cpp
    test_definition_hash.cpp
    test_definitions.cpp
    test_disband.cpp
    test_edge_triangles.cpp
    test_elimination.cpp
    test_full_view.cpp
    test_game_setup.cpp
    test_icon_cache.cpp
    test_icon_levels.cpp
    test_low_mode.cpp
    test_map.cpp
    test_map_projection.cpp
    test_movement.cpp
    test_player_view.cpp
    test_production.cpp
    test_random.cpp
    test_random_game.cpp
    test_ranged_attack.cpp
    test_replay.cpp
    test_resign.cpp
    test_state_hash.cpp
    test_terrain_damage.cpp
    test_touch_drag.cpp
    test_touch_layout.cpp
    test_turn_limit.cpp
    test_turn_order.cpp
    test_turn_start.cpp
    test_view_update.cpp
    test_vision.cpp
)

target_link_libraries(${_target}
    PRIVATE
        erhe::file
        erhe::log
        power_deluxe_core
        nlohmann_json::nlohmann_json
        GTest::gtest
)

target_compile_definitions(${_target} PRIVATE POWER_DELUXE_TEST_RESOURCE_DIR="${CMAKE_SOURCE_DIR}/res/power_deluxe" POWER_DELUXE_TEST_UNIT_TYPES="${CMAKE_SOURCE_DIR}/src/power_deluxe/core/test/unit_types_powerbattle_8037.json")

erhe_target_settings(${_target} "erhe/tests")

erhe_add_test(${_target})
add_dependencies(erhe_tests ${_target})
