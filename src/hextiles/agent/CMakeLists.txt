# The AI agent client: one seat of a network game as an MCP server on standard input and output;
# links no graphics, window or ImGui library (doc/hextiles.md "Agent program")
set(_library "hextiles_agent_lib")
add_library(${_library} STATIC)
erhe_target_sources_grouped(
    ${_library} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
    agent_connection.cpp
    agent_connection.hpp
    agent_log.cpp
    agent_log.hpp
    agent_server.cpp
    agent_server.hpp
    agent_settings.cpp
    agent_settings.hpp
    bot_process.cpp
    bot_process.hpp
    host_silence.cpp
    host_silence.hpp
    line_reader.cpp
    line_reader.hpp
    mcp_envelope.cpp
    mcp_envelope.hpp
    outcome_file.cpp
    outcome_file.hpp
)

target_include_directories(${_library} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

target_link_libraries(${_library}
    PUBLIC
        hextiles_core
        hextiles_net
        hextiles_play
    PRIVATE
        erhe::file
        erhe::log
        erhe::verify
        fmt::fmt
        nlohmann_json::nlohmann_json
)

erhe_target_settings(${_library} "erhe-executables")

set(_target "hextiles_agent")
add_executable(${_target})
erhe_target_sources_grouped(
    ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
    main.cpp
)

target_link_libraries(${_target}
    PRIVATE
        cxxopts
        erhe::file
        erhe::log
        erhe::net
        erhe::verify
        erhe::version
        fmt::fmt
        hextiles_agent_lib
)

erhe_target_settings(${_target} "erhe-executables")
erhe_target_windows_manifest(${_target})

if (${ERHE_BUILD_TESTS} STREQUAL "ON")
    add_subdirectory(test)
endif ()
