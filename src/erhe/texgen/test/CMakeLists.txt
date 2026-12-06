set(_target "erhe_texgen_tests")
add_executable(${_target}
    main.cpp
    test_descriptors.hpp
    test_assembly.cpp
    test_gradient_curve.cpp
    test_includes.cpp
    test_inputs.cpp
    test_instance.cpp
    test_point_nodes_glsl.hpp
    test_point_parameters.cpp
    test_sampler_source.cpp
    test_substitution.cpp
    test_value_type.cpp
    test_variants.cpp
    test_variation.cpp
    test_variation_nodes_glsl.hpp
    test_variation_nodes.cpp
    test_vec4_array_uniform.cpp
)

target_link_libraries(${_target}
    PRIVATE
        erhe::texgen
        fmt::fmt
        GTest::gtest
)

erhe_target_settings(${_target} "erhe/tests")

include(GoogleTest)
gtest_discover_tests(${_target})
add_dependencies(erhe_tests ${_target})
