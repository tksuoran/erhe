set(_target "erhe_primitive_tests")
add_executable(${_target}
    main.cpp
    test_attribute_encodings.cpp
    test_wind_vertex_encoding.cpp
    test_material_authored_values.cpp
    test_material_style.cpp
    test_material_textures.cpp
    test_material_prim.cpp
    test_material_layers.cpp
    test_mesh_optimizer.cpp
    test_optimized_variant_build.cpp
    test_empty_geometry_build.cpp
    test_lod.cpp
    test_mesh_pieces.cpp
    test_stored_colocation.cpp
    test_prepared_primitive.cpp
    test_derived_triangles.cpp
    test_bake_transform.cpp
    test_build_timing.cpp
    test_triangle_soup_formats.cpp
    test_triangle_soup_release.cpp
    mesh_compare.hpp
)

target_link_libraries(${_target}
    PRIVATE
        erhe::primitive
        erhe::buffer
        erhe::dataformat
        erhe::file
        erhe::geometry
        erhe::graphics
        erhe::item
        erhe::log
        erhe::property
        erhe::raytrace
        erhe::verify
        GTest::gtest
)

erhe_target_settings(${_target} "erhe/tests")

erhe_add_test(${_target})
add_dependencies(erhe_tests ${_target})
