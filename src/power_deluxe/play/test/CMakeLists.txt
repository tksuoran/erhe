set(_target "power_deluxe_play_tests")
add_executable(${_target}
    ../../core/test/game_fixture.cpp
    ../../core/test/game_fixture.hpp
    ../../core/test/random_game.cpp
    ../../core/test/random_game.hpp
    ../../map_generator/fbm_noise.cpp
    ../../map_generator/fbm_noise.hpp
    ../../map_generator/simplex_noise.cpp
    ../../map_generator/simplex_noise.hpp
    ../../net/test/main.cpp
    ../../net/test/session_fixture.cpp
    ../../net/test/session_fixture.hpp
    agent_batch_fixture.hpp
    bot_plan_fixture.hpp
    generated_map.cpp
    generated_map.hpp
    islands.hpp
    rules_session.hpp
    transport_fixture.cpp
    transport_fixture.hpp
    test_agent_advice.cpp
    test_agent_format.cpp
    test_agent_orders.cpp
    test_agent_tools.cpp
    test_attack_odds.cpp
    test_bot.cpp
    test_bot_building.cpp
    test_bot_claims.cpp
    test_bot_decisions.cpp
    test_bot_definitions.cpp
    test_bot_siege.cpp
    test_bot_styles.cpp
    test_bot_scouts.cpp
    test_bot_transport.cpp
    test_production_demands.cpp
    test_command_batch.cpp
    test_connection_store.cpp
    test_fbm_noise.cpp
    test_frame_demand.cpp
    test_fuel_range.cpp
    test_generated_map.cpp
    test_host_key_store.cpp
    test_known_state.cpp
    test_map_animation.cpp
    test_map_sounds.cpp
    test_message_texts.cpp
    test_oracle_explorer.cpp
    test_path_search.cpp
    test_player_control.cpp
    test_read_message_store.cpp
    test_rejoin_store.cpp
    test_replay_control.cpp
    test_report.cpp
    test_resume_rejoin.cpp
    test_route_planner.cpp
    test_sample_reader.cpp
    test_state_text.cpp
    test_transport.cpp
    test_transport_planner.cpp
    test_turn_recap.cpp
    test_unit_commands.cpp
    test_unit_order_store.cpp
    test_unit_orders.cpp
    test_view_settings_store.cpp
)

target_link_libraries(${_target}
    PRIVATE
        erhe::file
        erhe::log
        erhe::net
        power_deluxe_core
        power_deluxe_net
        power_deluxe_play
        fmt::fmt
        nlohmann_json::nlohmann_json
        GTest::gtest
)

target_include_directories(${_target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../.. ${CMAKE_CURRENT_SOURCE_DIR}/../../core/test ${CMAKE_CURRENT_SOURCE_DIR}/../../net/test)
target_compile_definitions(${_target} PRIVATE POWER_DELUXE_TEST_RESOURCE_DIR="${CMAKE_SOURCE_DIR}/res/power_deluxe" POWER_DELUXE_TEST_UNIT_TYPES="${CMAKE_SOURCE_DIR}/src/power_deluxe/core/test/unit_types_powerbattle_8037.json")

erhe_target_settings(${_target} "erhe/tests")

if (MSVC)
    # A test holds several Bot of 0.3 MB each on the stack; Windows reserves 1 MB, Linux 8 MB
    target_link_options(${_target} PRIVATE /STACK:8388608)
endif ()

erhe_add_test(${_target})
add_dependencies(erhe_tests ${_target})
