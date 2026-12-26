# Deviceless: the culling lanes (test_cull_lanes.cpp) are pure arithmetic over
# arrays; the light cluster binner (test_light_cluster.cpp) runs on real
# Light / Camera nodes resolved and projected without a shadow map; the
# membership and slot logic of Material_set is pure bookkeeping over
# shared_ptr<Material>, so it is tested with no window, no device, no scene
# and no draw list (doc/erhe/draw_list_material_set.md R16); the shader key
# axes (test_shader_key.cpp) are derived from a Material and a Vertex_format
# (test_shader_axis.cpp: the axis table, the generic key and the packed words);
# the PVS bake's depth layer function (test_pvs_layers.cpp) is float
# arithmetic, the CPU reference of its disocclusion passes
# (test_pvs_disocclusion.cpp) runs over synthetic layered buffers, and the
# PVS page residency policy (test_pvs_residency.cpp) and the streaming's
# queues (test_pvs_streaming.cpp), the shadow map cache's passes
# (test_shadow_map_cache.cpp) and the shader variant build queue
# (test_shader_variant_queue.cpp) are plain bookkeeping.
set(_target "erhe_scene_renderer_tests")
add_executable(${_target}
    main.cpp
    scene_renderer_test_logging.cpp
    scene_renderer_test_logging.hpp
    test_cull_lanes.cpp
    test_light_cluster.cpp
    test_material_animation.cpp
    test_material_set.cpp
    test_pvs_disocclusion.cpp
    test_pvs_disocclusion_cases.cpp
    test_pvs_disocclusion_cases.hpp
    test_pvs_layers.cpp
    test_pvs_residency.cpp
    test_pvs_streaming.cpp
    test_shader_axis.cpp
    test_shader_define_constants.cpp
    test_shader_key.cpp
    test_shader_variant_queue.cpp
    test_shadow_caster_class.cpp
    test_shadow_map_cache.cpp
    test_wind_spectrum.cpp
)

target_link_libraries(${_target}
    PRIVATE
        erhe::scene_renderer
        erhe::file
        erhe::item
        erhe::log
        erhe::property
        erhe::math
        erhe::primitive
        erhe::scene
        erhe::verify
        GTest::gtest
)

erhe_target_settings(${_target} "erhe/tests")

erhe_add_test(${_target} SHARDS 2)
add_dependencies(erhe_tests ${_target})

# Device-backed half (V2). erhe::gpu_test_support is defined by
# src/erhe/graphics/test only where a Device can actually be brought up for the
# configured (api, window) pair, so its existence IS the support condition -
# erhe/graphics is configured before this directory.
if (TARGET erhe::gpu_test_support)
    set(_gpu_target "erhe_scene_renderer_gpu_tests")
    add_executable(${_gpu_target}
        main.cpp
        scene_renderer_test_logging.cpp
        scene_renderer_test_logging.hpp
        shadow_gpu_test_fixture.cpp
        shadow_gpu_test_fixture.hpp
        test_content_line_depth_gpu.cpp
        test_content_line_indexed_gpu.cpp
        test_content_line_width_gpu.cpp
        test_layer_height_blend_gpu.cpp
        test_light_cluster_gpu.cpp
        test_material_set_gpu.cpp
        test_pvs_disocclusion_cases.cpp
        test_pvs_disocclusion_cases.hpp
        test_pvs_disocclusion_gpu.cpp
        test_sdf_lit_gpu.cpp
        test_sdf_shadow_gpu.cpp
        test_shader_variant_cache_gpu.cpp
        test_shader_variant_paths_gpu.cpp
        test_shadow_extra_caster_gpu.cpp
        test_shadow_gpu.cpp
        test_shadow_tint_gpu.cpp
    )

    target_link_libraries(${_gpu_target}
        PRIVATE
            erhe::gpu_test_support
            erhe::dataformat
            erhe::file
            erhe::log
            erhe::math
            erhe::scene_renderer
            erhe::primitive
            erhe::scene
            erhe::sdf
            erhe::item
            erhe::property
            erhe::verify
            GTest::gtest
    )

    # The content wide-line test compiles the editor's line shaders from
    # res/shaders/ in the repository; the shadow tests load res/shaders/ and
    # this directory's shaders/ through Program_interface.
    target_compile_definitions(${_gpu_target}
        PRIVATE
            "ERHE_SCENE_RENDERER_TEST_REPO_ROOT=\"${PROJECT_SOURCE_DIR}\""
    )

    erhe_target_settings(${_gpu_target} "erhe/tests")

    # Needs a Device: labeled "gpu" so a device-less machine can skip it; one
    # ctest test, or one per case with ERHE_GPU_TESTS_PER_PROCESS
    # (cmake/functions.cmake).
    erhe_add_gpu_test(${_gpu_target})
    add_dependencies(erhe_tests ${_gpu_target})
endif ()
