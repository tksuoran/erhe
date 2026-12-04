set(_target "erhe_voxel_tests")
add_executable(${_target}
    main.cpp
    test_grid.cpp
    test_grid_function_glsl.cpp
    test_nanovdb.cpp
    test_openvdb_smoke.cpp
    test_sdf_rasterize.cpp
    test_voxel_log.cpp
)

target_link_libraries(${_target}
    PRIVATE
        erhe::voxel
        erhe::geometry
        erhe::log
        erhe::math
        erhe::sdf
        nanovdb
        openvdb
        GTest::gtest
)

if (MSVC)
    # OpenVDB's template-heavy headers overflow the default COFF section limit.
    target_compile_options(${_target} PRIVATE /bigobj)
endif ()

erhe_target_settings(${_target} "erhe/tests")

include(GoogleTest)
gtest_discover_tests(${_target})
add_dependencies(erhe_tests ${_target})

# Device-backed only (see src/erhe/renderer/test/CMakeLists.txt).
if (TARGET erhe::gpu_test_support)
    set(_gpu_target "erhe_voxel_gpu_tests")
    add_executable(${_gpu_target}
        gpu_main.cpp
        test_grid_glsl_gpu.cpp
        test_pnanovdb_gpu.cpp
    )

    target_link_libraries(${_gpu_target}
        PRIVATE
            erhe::gpu_test_support
            erhe::voxel
            erhe::graphics
            erhe::log
            erhe::verify
            GTest::gtest
    )

    # Shaders load from res/shaders/ relative to the working directory;
    # gpu_main.cpp changes to the repository root.
    target_compile_definitions(${_gpu_target}
        PRIVATE
            "ERHE_VOXEL_TEST_REPO_ROOT=\"${PROJECT_SOURCE_DIR}\""
    )

    if (MSVC)
        target_compile_options(${_gpu_target} PRIVATE /bigobj)
    endif ()

    erhe_target_settings(${_gpu_target} "erhe/tests")
    erhe_add_gpu_test(${_gpu_target})
    add_dependencies(erhe_tests ${_gpu_target})
endif ()
