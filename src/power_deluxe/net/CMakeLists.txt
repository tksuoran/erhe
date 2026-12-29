# The protocol and the sessions of a network game; power_deluxe_core stays free of erhe::net
set(_target "power_deluxe_net")
add_library(${_target} STATIC)
erhe_target_sources_grouped(
    ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
    client_session.cpp
    client_session.hpp
    continued_game.cpp
    continued_game.hpp
    host_session.cpp
    host_session.hpp
    internet_port.cpp
    internet_port.hpp
    invitation.cpp
    invitation.hpp
    json_reader.cpp
    json_reader.hpp
    lan_search.cpp
    lan_search.hpp
    listen_address.cpp
    listen_address.hpp
    program_clock.cpp
    program_clock.hpp
    protocol.cpp
    recording_file.cpp
    recording_file.hpp
    protocol.hpp
    session.cpp
    session.hpp
    session_log.cpp
    session_log.hpp
)

target_include_directories(${_target} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

target_link_libraries(${_target}
    PUBLIC
        erhe::net
        erhe::time
        power_deluxe_core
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
