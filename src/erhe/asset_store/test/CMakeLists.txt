set(_target "erhe_asset_store_tests")
add_executable(${_target}
    main.cpp
    test_asset_store.cpp
    test_key.cpp
    test_read_throughput.cpp
)

target_link_libraries(${_target}
    PRIVATE
        erhe::asset_store
        erhe::file
        erhe::log
        GTest::gtest
)

# The SQLite of erhe_asset_store, to change a value in a file that a test makes
target_include_directories(${_target} SYSTEM PRIVATE "${sqlite3_SOURCE_DIR}")

erhe_target_settings(${_target} "erhe/tests")

erhe_add_test(${_target})
add_dependencies(erhe_tests ${_target})
