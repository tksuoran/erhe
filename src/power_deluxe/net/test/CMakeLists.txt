set(_target "power_deluxe_net_tests")
add_executable(${_target}
    ../../core/test/game_fixture.cpp
    ../../core/test/game_fixture.hpp
    ../../core/test/random_game.cpp
    ../../core/test/random_game.hpp
    main.cpp
    network_game_fixture.cpp
    network_game_fixture.hpp
    session_fixture.cpp
    session_fixture.hpp
    test_continue.cpp
    test_internet_port.cpp
    test_invitation.cpp
    test_lan_search.cpp
    test_listen_address.cpp
    test_lobby.cpp
    test_messages.cpp
    test_network_game.cpp
    test_observer.cpp
    test_program_clock.cpp
    test_protocol.cpp
    test_recording_file.cpp
    test_rejoin.cpp
    test_turn_limit.cpp
    test_untrusted_input.cpp
)

target_link_libraries(${_target}
    PRIVATE
        erhe::file
        erhe::log
        erhe::net
        power_deluxe_core
        power_deluxe_net
        power_deluxe_play
        nlohmann_json::nlohmann_json
        GTest::gtest
)

target_include_directories(${_target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../core/test)
target_compile_definitions(${_target} PRIVATE POWER_DELUXE_TEST_RESOURCE_DIR="${CMAKE_SOURCE_DIR}/res/power_deluxe" POWER_DELUXE_TEST_UNIT_TYPES="${CMAKE_SOURCE_DIR}/src/power_deluxe/core/test/unit_types_powerbattle_8037.json")

erhe_target_settings(${_target} "erhe/tests")

erhe_add_test(${_target} SHARDS 4)
add_dependencies(erhe_tests ${_target})
