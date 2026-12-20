set(_target "erhe_net_tests")
add_executable(${_target}
    main.cpp
    test_local_address.cpp
    test_loopback.cpp
    test_ring_buffer.cpp
    test_shared_key.cpp
    test_socket_options.cpp
    test_tls_connection.cpp
)

target_link_libraries(${_target}
    PRIVATE
        erhe::net
        erhe::file
        erhe::log
        GTest::gtest
)

erhe_target_settings(${_target} "erhe/tests")

erhe_add_test(${_target})
add_dependencies(erhe_tests ${_target})
