# Runs the rules without a game window to measure them; links no graphics, window or ImGui library
set(_target "hextiles_sim")
add_executable(${_target})
erhe_target_sources_grouped(
    ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
    main.cpp
    matchup_summary.cpp
    matchup_summary.hpp
    matchups.cpp
    matchups.hpp
)

target_link_libraries(${_target}
    PRIVATE
        cxxopts
        erhe::file
        erhe::log
        erhe::verify
        fmt::fmt
        hextiles_core
        hextiles_play
        nlohmann_json::nlohmann_json
)

erhe_target_settings(${_target} "erhe-executables")
