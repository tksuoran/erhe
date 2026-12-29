set(_target "power_deluxe_agent_tests")
add_executable(${_target}
    ../../core/test/game_fixture.cpp
    ../../core/test/game_fixture.hpp
    ../../core/test/random_game.cpp
    ../../core/test/random_game.hpp
    main.cpp
    ../../net/test/session_fixture.cpp
    ../../net/test/session_fixture.hpp
    test_agent_connection.cpp
    test_agent_server.cpp
    test_line_reader.cpp
    test_mcp_envelope.cpp
)

target_link_libraries(${_target}
    PRIVATE
        erhe::file
        erhe::log
        erhe::net
        power_deluxe_agent_lib
        fmt::fmt
        nlohmann_json::nlohmann_json
        GTest::gtest
)

target_include_directories(${_target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../core/test ${CMAKE_CURRENT_SOURCE_DIR}/../../net/test)
target_compile_definitions(${_target} PRIVATE POWER_DELUXE_TEST_RESOURCE_DIR="${CMAKE_SOURCE_DIR}/res/power_deluxe" POWER_DELUXE_TEST_UNIT_TYPES="${CMAKE_SOURCE_DIR}/src/power_deluxe/core/test/unit_types_powerbattle_8037.json")

erhe_target_settings(${_target} "erhe/tests")

erhe_add_test(${_target})
add_dependencies(erhe_tests ${_target})
