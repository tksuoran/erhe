set(_target "erhe_sdf_tests")
add_executable(${_target}
    main.cpp
    test_sdf_descriptor.cpp
    test_sdf_glsl_emit.cpp
)

target_link_libraries(${_target}
    PRIVATE
        erhe::sdf
        erhe::math
        GTest::gtest
)

erhe_target_settings(${_target} "erhe/tests")

include(GoogleTest)
gtest_discover_tests(${_target})
add_dependencies(erhe_tests ${_target})
