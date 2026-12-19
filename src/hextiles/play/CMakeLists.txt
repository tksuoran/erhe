# What one player needs to play through a Session; links no graphics, window or ImGui library
set(_target "hextiles_play")
add_library(${_target} STATIC)
erhe_target_sources_grouped(
    ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
    agent_advice.cpp
    agent_advice.hpp
    agent_format.cpp
    agent_format.hpp
    agent_orders.cpp
    agent_orders.hpp
    agent_tools.cpp
    agent_tools.hpp
    attack_odds.cpp
    attack_odds.hpp
    attack_valuation.cpp
    attack_valuation.hpp
    battle_terrain.cpp
    battle_terrain.hpp
    bot.cpp
    bot.hpp
    bot_attack.cpp
    bot_building.cpp
    bot_features.cpp
    bot_player.cpp
    bot_player.hpp
    bot_settings.hpp
    bot_transport.cpp
    bridge_planner.cpp
    bridge_planner.hpp
    command_batch.cpp
    command_batch.hpp
    connection_store.cpp
    connection_store.hpp
    crossing.hpp
    danger_map.cpp
    danger_map.hpp
    delay_valuation.cpp
    delay_valuation.hpp
    duel_details.cpp
    duel_details.hpp
    enemy_memory.cpp
    enemy_memory.hpp
    exchange.cpp
    exchange.hpp
    fuel_range.cpp
    fuel_range.hpp
    goal_costs.hpp
    known_state.cpp
    known_state.hpp
    land_regions.cpp
    land_regions.hpp
    map_animation.cpp
    map_animation.hpp
    map_sounds.cpp
    map_sounds.hpp
    map_view_source.cpp
    map_view_source.hpp
    matchup_matrix.cpp
    matchup_matrix.hpp
    moves_text.cpp
    moves_text.hpp
    oracle_explorer.cpp
    oracle_explorer.hpp
    path_search.cpp
    path_search.hpp
    player_control.cpp
    player_control.hpp
    production_planner.cpp
    production_planner.hpp
    region_map.cpp
    region_map.hpp
    rejoin_store.cpp
    rejoin_store.hpp
    replay_control.cpp
    replay_control.hpp
    replay_timeline.cpp
    replay_timeline.hpp
    report.cpp
    report.hpp
    route_planner.cpp
    route_planner.hpp
    rules_text.cpp
    rules_text.hpp
    sample_reader.cpp
    sample_reader.hpp
    state_text.cpp
    state_text.hpp
    transport.cpp
    transport.hpp
    transport_planner.cpp
    transport_planner.hpp
    travel_field.cpp
    travel_field.hpp
    unit_orders.cpp
    unit_orders.hpp
    unit_purpose.cpp
    unit_purpose.hpp
    view_settings_store.cpp
    view_settings_store.hpp
    view_step.cpp
    view_step.hpp
    way_traffic.cpp
    way_traffic.hpp
)

target_include_directories(${_target} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

target_link_libraries(${_target}
    PUBLIC
        hextiles_core
        hextiles_net
    PRIVATE
        erhe::file
        erhe::log
        erhe::verify
        fmt::fmt
        nlohmann_json::nlohmann_json
)

erhe_target_settings(${_target} "erhe-executables")

if (${ERHE_BUILD_TESTS} STREQUAL "ON")
    add_subdirectory(test)
endif ()
