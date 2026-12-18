# What one player needs to play through a Session; links no graphics, window or ImGui library
set(_target "hextiles_play")
add_library(${_target} STATIC)
erhe_target_sources_grouped(
    ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
    bot.cpp
    bot.hpp
    connection_store.cpp
    connection_store.hpp
    known_state.cpp
    known_state.hpp
    path_search.cpp
    path_search.hpp
    player_control.cpp
    player_control.hpp
    rejoin_store.cpp
    rejoin_store.hpp
    report.cpp
    report.hpp
    unit_orders.cpp
    unit_orders.hpp
)

target_include_directories(${_target} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

target_link_libraries(${_target}
    PUBLIC
        hextiles_core
        hextiles_net
    PRIVATE
        erhe::file
        erhe::log
        fmt::fmt
        nlohmann_json::nlohmann_json
)

erhe_target_settings(${_target} "erhe-executables")

if (${ERHE_BUILD_TESTS} STREQUAL "ON")
    add_subdirectory(test)
endif ()
