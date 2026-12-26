# Deviceless tests: std140/std430 layout math and the on-disk shader,
# pipeline and present calibration caches; no graphics Device.
# Built in every configuration (CI-friendly, GPU-less).
set(_deviceless_target "erhe_graphics_tests")
add_executable(${_deviceless_target}
    main.cpp
    test_basis_encoder.cpp
    test_build_statistics.cpp
    test_display_refresh_resolver.cpp
    test_image_encoder.cpp
    test_image_file_limits.cpp
    test_image_loader_malformed.cpp
    test_ktx2_container.cpp
    test_zstd_codec.cpp
    test_present_calibration_cache.cpp
    test_present_calibration_runner.cpp
    test_shader_monitor_watch.cpp
    test_shader_resource_size.cpp
    test_texture_properties.cpp
)

# Spirv_cache exists only with glslang; the pipeline cache file is Vulkan's,
# the pipeline archive file Metal 4's.
if (ERHE_SPIRV)
    target_sources(${_deviceless_target} PRIVATE test_spirv_cache.cpp test_spirv_target.cpp)
endif ()
if (ERHE_GRAPHICS_API STREQUAL "vulkan")
    target_sources(${_deviceless_target} PRIVATE test_pipeline_cache_file.cpp test_pipeline_cache_writer.cpp test_vulkan_descriptor_usage.cpp test_vulkan_device_requirements.cpp test_vulkan_synchronization2_lowering.cpp)
endif ()
if (ERHE_GRAPHICS_API STREQUAL "metal4")
    target_sources(${_deviceless_target} PRIVATE test_metal4_pipeline_archive_file.cpp)
endif ()

target_link_libraries(${_deviceless_target}
    PRIVATE
        erhe::frame_pacing
        erhe::graphics
        erhe::log
        erhe::verify
        GTest::gtest
)

# test_basis_encoder runs the encoder cases where erhe::graphics compiles the encoder in.
if (ERHE_BASIS_ENCODER)
    target_compile_definitions(${_deviceless_target} PRIVATE ERHE_BASIS_ENCODER)
endif ()

# test_image_encoder decodes ASTC with the astcenc package erhe::graphics compiles in.
target_include_directories(${_deviceless_target} SYSTEM PRIVATE "${astcenc_SOURCE_DIR}/Source")

erhe_target_settings(${_deviceless_target} "erhe/tests")

erhe_add_test(${_deviceless_target})
add_dependencies(erhe_tests ${_deviceless_target})

# Real-GPU tests: construct a Device and run actual render / compute work, then
# read results back and assert. The tests render to offscreen textures and never
# present to a swapchain, so they run identically headless or windowed; the only
# requirement is that a Device can be brought up for the configured (api, window)
# pair. The bring-up is the same generic Context_window + Surface + Device path
# the editor uses (a hidden show=false window suffices when a window is needed):
#   - Vulkan brings up a Device with no window (ERHE_WINDOW_LIBRARY=none ->
#     surfaceless headless) OR with a real window, so it is supported for any
#     window library.
#   - OpenGL and Metal need a real context/surface, which requires a real window
#     library (sdl/glfw); they have no validated windowless path, so
#     ERHE_WINDOW_LIBRARY=none is not supported for them.
set(_gpu_tests_supported OFF)
if (ERHE_GRAPHICS_API STREQUAL "vulkan")
    set(_gpu_tests_supported ON)
elseif ((ERHE_GRAPHICS_API STREQUAL "opengl") OR (ERHE_GRAPHICS_API STREQUAL "metal") OR (ERHE_GRAPHICS_API STREQUAL "metal4"))
    if (NOT (ERHE_WINDOW_LIBRARY STREQUAL "none"))
        set(_gpu_tests_supported ON)
    endif ()
endif ()

if (_gpu_tests_supported)
    # The device bring-up and the per-test frame / readback helpers are shared
    # with the other libraries' GPU test targets (erhe_scene_renderer_tests'
    # device-backed half), so they are a library rather than sources compiled
    # into this executable. It is defined here because this is where the
    # device-support condition above is decided; erhe/graphics is configured
    # before every library that consumes it.
    set(_gpu_support_target "erhe_gpu_test_support")
    add_library(${_gpu_support_target} STATIC
        gpu_test_environment.cpp
        gpu_test_environment.hpp
        gpu_test_fixture.cpp
        gpu_test_fixture.hpp
        gpu_test_flip.cpp
        gpu_test_flip.hpp
        gpu_test_golden.cpp
        gpu_test_pfm.cpp
        gpu_test_pfm.hpp
        gpu_test_results.cpp
        gpu_test_results.hpp
        gpu_test_sdf.hpp
    )
    target_link_libraries(${_gpu_support_target}
        PUBLIC
            erhe::graphics
            erhe::window
            erhe::dataformat
            GTest::gtest
        PRIVATE
            erhe::log
            erhe::math
            erhe::verify
            nlohmann_json::nlohmann_json
    )
    target_include_directories(${_gpu_support_target} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
    # Golden files are read from and (in update mode) written to the source
    # tree, so the binary works from any working directory.
    target_compile_definitions(${_gpu_support_target}
        PRIVATE
            "ERHE_GRAPHICS_TEST_GOLDEN_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/golden\""
    )
    # NVIDIA FLIP single header (fetched download-only at the top level). Only
    # gpu_test_flip.cpp includes it; that file is exempt from the project's
    # warnings-as-errors because the warnings would be in third-party code.
    target_include_directories(${_gpu_support_target} SYSTEM PRIVATE "${flip_SOURCE_DIR}/src/cpp")
    if (MSVC)
        set_source_files_properties(gpu_test_flip.cpp PROPERTIES COMPILE_OPTIONS "/WX-")
    elseif (CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
        set_source_files_properties(gpu_test_flip.cpp PROPERTIES COMPILE_OPTIONS "-w")
    endif ()
    set_source_files_properties(gpu_test_flip.cpp PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
    erhe_target_settings(${_gpu_support_target} "erhe/tests")
    add_library(erhe::gpu_test_support ALIAS ${_gpu_support_target})

    set(_gpu_target "erhe_graphics_gpu_tests")
    add_executable(${_gpu_target}
        gpu_test_main.cpp
        test_m1_device_up.cpp
        test_block_compressor.cpp
        test_two_frames_open.cpp
        test_m2_clear_color.cpp
        test_m3_triangle.cpp
        test_m4_compute_ssbo.cpp
        test_m5_blend.cpp
        test_m5_depth.cpp
        test_depth_compare.cpp
        test_fragment_invocation_capture.cpp
        test_depth_clamp.cpp
        test_buffer_transfer.cpp
        test_raster_state.cpp
        test_mrt.cpp
        test_texture_sample.cpp
        test_vertex_index.cpp
        test_compute_ubo.cpp
        test_instanced.cpp
        test_draw_indirect.cpp
        test_texture_upload.cpp
        test_compute_2d.cpp
        test_topology.cpp
        test_stencil.cpp
        test_copy.cpp
        test_copy_texture.cpp
        test_blit_framebuffer.cpp
        test_load_action.cpp
        test_render_target_subresource.cpp
        test_blend_premultiplied.cpp
        test_blend_factors.cpp
        test_blend_ops.cpp
        test_sampler_modes.cpp
        test_sampler_comparison.cpp
        test_depth_readback.cpp
        test_float32_render.cpp
        test_portable_program.cpp
        test_snorm_render.cpp
        test_struct_types.cpp
        test_msaa_resolve.cpp
        test_device_caps.cpp
        test_mipmaps.cpp
        test_texture_array.cpp
        test_texture_3d.cpp
        test_texture_cube.cpp
        test_texture_gather.cpp
        test_texel_fetch.cpp
        test_texgen_render.cpp
        test_worker_context.cpp
        test_multi_copy_buffer.cpp
        test_compute_atomics.cpp
        test_compute_shared.cpp
        test_compute_multi_dispatch.cpp
        test_buffer_bindings.cpp
        test_storage_image.cpp
        test_resource_barriers.cpp
        test_vertex_stage_sampler.cpp
        test_ray_query.cpp
        test_ray_query_attributes.cpp
        test_sdf_glsl.cpp
        test_render_pipeline_variants.cpp
    )

    if (ERHE_GRAPHICS_API STREQUAL "vulkan")
        target_sources(${_gpu_target} PRIVATE test_descriptor_bindings_vulkan.cpp test_texture_heap_vulkan.cpp)
        # vulkan_device.hpp has members of the portability subset types
        set_source_files_properties(test_descriptor_bindings_vulkan.cpp PROPERTIES COMPILE_DEFINITIONS VK_ENABLE_BETA_EXTENSIONS)
    endif ()

    # GL-specific worker-context tests: worker-side texture upload and
    # context-index introspection reach GL internals (Device::get_impl(),
    # erhe_graphics/gl headers, raw gl:: calls), so they exist only on the
    # OpenGL backend.
    if (ERHE_GRAPHICS_API STREQUAL "opengl")
        target_sources(${_gpu_target} PRIVATE test_worker_context_gl.cpp)
        target_link_libraries(${_gpu_target} PRIVATE erhe::gl)
    endif ()

    target_link_libraries(${_gpu_target}
        PRIVATE
            erhe::gpu_test_support
            erhe::graphics
            erhe::texgen
            erhe::window
            erhe::dataformat
            erhe::sdf
            erhe::verify
            GTest::gtest
    )

    # test_block_compressor decodes ASTC with the astcenc package erhe::graphics compiles in.
    target_include_directories(${_gpu_target} SYSTEM PRIVATE "${astcenc_SOURCE_DIR}/Source")
    # ... and BC with mango-image.
    target_link_libraries(${_gpu_target} PRIVATE mango-image)

    erhe_target_settings(${_gpu_target} "erhe/tests")

    # One ctest test, or one per case with ERHE_GPU_TESTS_PER_PROCESS
    # (cmake/functions.cmake); labeled "gpu" so a device-less machine leaves
    # it out (ctest -LE gpu).
    erhe_add_gpu_test(${_gpu_target})
    if (ERHE_GRAPHICS_API STREQUAL "vulkan")
        # What the backend does without these features (doc/testing.md "Labels")
        erhe_add_gpu_test(${_gpu_target}
            VARIANT     fallbacks
            ENVIRONMENT "ERHE_VULKAN_DISABLE=descriptorIndexing,synchronization2,pushDescriptor,vertexPipelineStoresAndAtomics" "ERHE_GPU_TEST_RESULTS_DIR=gpu_test_results_fallbacks"
        )
    endif ()
    add_dependencies(erhe_tests ${_gpu_target})
else ()
    message(STATUS "erhe_graphics_gpu_tests skipped: no Device bring-up path for ERHE_GRAPHICS_API='${ERHE_GRAPHICS_API}' + ERHE_WINDOW_LIBRARY='${ERHE_WINDOW_LIBRARY}' (need vulkan with any window library, or opengl/metal/metal4 with a non-none window library)")
endif ()
