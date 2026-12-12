set(_target "erhe_terrain_tests")
add_executable(${_target}
    main.cpp
    test_area_transport.cpp
    test_brush.cpp
    test_chunk.cpp
    test_color.cpp
    test_isotropic_map.cpp
    test_raycast.cpp
    test_region_bytes.cpp
    test_resample.cpp
    test_surface.cpp
    test_terrain_data.cpp
    test_texture_map.cpp
    test_walkability.cpp
)

target_link_libraries(${_target}
    PRIVATE
        erhe::terrain
        erhe::verify
        erhe::file
        erhe::log
        GTest::gtest
)

erhe_target_settings(${_target} "erhe/tests")

erhe_add_test(${_target} SHARDS 6)
add_dependencies(erhe_tests ${_target})
