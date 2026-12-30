# Game state and rules; links no graphics, window or ImGui library
set(_target "power_deluxe_core")
add_library(${_target} STATIC)
erhe_target_sources_grouped(
    ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
    battle_oracle.cpp
    battle_oracle.hpp
    building.cpp
    building.hpp
    cargo.cpp
    cargo.hpp
    city_names.cpp
    city_names.hpp
    combat.cpp
    combat.hpp
    coordinate.hpp
    core_log.cpp
    core_log.hpp
    definitions.cpp
    definitions.hpp
    definition_hash.cpp
    definition_hash.hpp
    edge_triangles.cpp
    edge_triangles.hpp
    file_util.cpp
    file_util.hpp
    full_view.cpp
    full_view.hpp
    game_event.cpp
    game_event.hpp
    game_recording.cpp
    game_recording.hpp
    game_rules.cpp
    game_rules.hpp
    game_setup.cpp
    game_setup.hpp
    game_state.cpp
    game_state.hpp
    icon_cache.cpp
    icon_cache.hpp
    icon_levels.cpp
    icon_levels.hpp
    map.cpp
    map.hpp
    map_projection.cpp
    map_projection.hpp
    movement.cpp
    movement.hpp
    name_text.cpp
    name_text.hpp
    pixel_lookup.cpp
    pixel_lookup.hpp
    player_view.cpp
    player_view.hpp
    random.cpp
    random.hpp
    replay.cpp
    replay.hpp
    rule_helpers.cpp
    rule_helpers.hpp
    state_hash.cpp
    state_hash.hpp
    stream.cpp
    stream.hpp
    terrain_type.cpp
    terrain_type.hpp
    tile_shape.hpp
    tiles.cpp
    tiles.hpp
    touch_drag.hpp
    touch_layout.cpp
    touch_layout.hpp
    types.hpp
    unit_type.cpp
    unit_type.hpp
    view_update.cpp
    view_update.hpp
    vision.cpp
    vision.hpp
)

target_include_directories(${_target} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

target_link_libraries(${_target}
    PUBLIC
        erhe::hash
        erhe::log
        erhe::verify
        etl::etl
        glm::glm-header-only
    PRIVATE
        erhe::file
        fmt::fmt
        nlohmann_json::nlohmann_json
)

erhe_target_settings(${_target} "erhe-executables")

if (${ERHE_BUILD_TESTS} STREQUAL "ON")
    add_subdirectory(test)
endif ()
