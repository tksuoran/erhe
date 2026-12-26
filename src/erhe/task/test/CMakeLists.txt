set(_target "erhe_task_tests")
add_executable(${_target}
    main.cpp
    test_exceptions.cpp
    test_executor.cpp
    test_executors.cpp
    test_for_each_index.cpp
    test_parallel_batch.cpp
)

target_link_libraries(${_target}
    PRIVATE
        erhe::file
        erhe::log
        erhe::task
        erhe::verify
        GTest::gtest
)

erhe_target_settings(${_target} "erhe/tests")

erhe_add_test(${_target})
add_dependencies(erhe_tests ${_target})
