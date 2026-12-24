set(_target "erhe_hash_tests")
add_executable(${_target}
    main.cpp
    test_xxhash.cpp
)

target_link_libraries(${_target}
    PRIVATE
        erhe::hash
        GTest::gtest
)

erhe_target_settings(${_target} "erhe/tests")

erhe_add_test(${_target})
add_dependencies(erhe_tests ${_target})
