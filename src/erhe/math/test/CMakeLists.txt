set(_target "erhe_math_tests")
add_executable(${_target}
    main.cpp
    test_angle_of_rotation.cpp
    test_box_hull.cpp
    test_curve_path.cpp
    test_detail_blend.cpp
    test_euler_angles.cpp
    test_hermite.cpp
    test_layer_height_blend.cpp
    test_projection.cpp
    test_sphere.cpp
    test_shadow_fit_bench.cpp
    test_shadow_fit_replay.cpp
)

target_link_libraries(${_target}
    PRIVATE
        erhe::math
        erhe::profile
        erhe::verify
        GTest::gtest
)

erhe_target_settings(${_target} "erhe/tests")

include(GoogleTest)
gtest_discover_tests(${_target})
add_dependencies(erhe_tests ${_target})
