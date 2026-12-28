# erhe_graphics is two targets (doc/erhe/graphics.md "Interface and backend
# targets"):
#
#   erhe_graphics_interface  The backend-neutral half: every public header and
#                            each translation unit that includes no backend
#                            header. An object library whose dependencies are
#                            the neutral ones only - no volk, VMA, erhe::gl,
#                            metal-cpp or SPIRV-Cross - so a backend include in
#                            one of its sources fails to compile on the OpenGL,
#                            Vulkan and Metal backends.
#
#   erhe_graphics            The backend half, and the target consumers link as
#                            erhe::graphics: the selected backend directory plus
#                            the translation units of the interface classes that
#                            include a backend header (the pimpl bridges:
#                            device.cpp, buffer.cpp, texture.cpp, ...). It
#                            archives the interface objects, so one library
#                            holds both halves and no consumer links the
#                            interface target directly.
#
# The rule for placing a file: a header or a translation unit that includes
# only erhe_graphics/*.hpp and neutral dependencies goes to the interface
# target; a translation unit that includes erhe_graphics/<backend>/, erhe_gl/,
# volk, metal-cpp or vulkan_external_creators.hpp goes to the backend target.

set(_interface_target "erhe_graphics_interface")
add_library(${_interface_target} OBJECT)
erhe_target_sources_grouped(
    ${_interface_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
    erhe_graphics/acceleration_structure.hpp
    erhe_graphics/bind_group_layout.hpp
    erhe_graphics/blit_command_encoder.hpp
    erhe_graphics/block_compressor.hpp
    erhe_graphics/buffer.hpp
    erhe_graphics/buffer_transfer_queue.cpp
    erhe_graphics/build_statistics.cpp
    erhe_graphics/build_statistics.hpp
    erhe_graphics/buffer_transfer_queue.hpp
    erhe_graphics/buffer_upload_region.hpp
    erhe_graphics/command_buffer.hpp
    erhe_graphics/command_encoder.cpp
    erhe_graphics/command_encoder.hpp
    erhe_graphics/compute_command_encoder.hpp
    erhe_graphics/compute_pipeline_state.hpp
    erhe_graphics/debug_label_buffer.hpp
    erhe_graphics/device.hpp
    erhe_graphics/draw_indirect.hpp
    erhe_graphics/enums.cpp
    erhe_graphics/enums.hpp
    erhe_graphics/fragment_output.cpp
    erhe_graphics/fragment_output.hpp
    erhe_graphics/fragment_outputs.cpp
    erhe_graphics/fragment_invocation_capture.hpp
    erhe_graphics/fragment_outputs.hpp
    erhe_graphics/glsl_file_loader.cpp
    erhe_graphics/glsl_file_loader.hpp
    erhe_graphics/glsl_format_source.cpp
    erhe_graphics/glsl_format_source.hpp
    erhe_graphics/gpu_timer.hpp
    erhe_graphics/graphics_log.cpp
    erhe_graphics/graphics_log.hpp
    erhe_graphics/image_file_limits.cpp
    erhe_graphics/image_file_limits.hpp
    erhe_graphics/image_loader.hpp
    erhe_graphics/image_loader_dds.cpp
    erhe_graphics/basis_encoder.hpp
    erhe_graphics/image_encoder.cpp
    erhe_graphics/image_encoder.hpp
    erhe_graphics/image_loader_dds.hpp
    erhe_graphics/image_loader_ktx2.cpp
    erhe_graphics/image_loader_ktx2.hpp
    erhe_graphics/ktx2_container.cpp
    erhe_graphics/ktx2_container.hpp
    erhe_graphics/zstd_codec.cpp
    erhe_graphics/zstd_codec.hpp
    erhe_graphics/image_loader_wuffs.cpp
    erhe_graphics/image_loader_wuffs.hpp
    erhe_graphics/image_writer.hpp
    erhe_graphics/image_writer_fpng.hpp
    erhe_graphics/image_writer_null.hpp
    erhe_graphics/indirect_count_draws.hpp
    erhe_graphics/multi_copy_buffer.cpp
    erhe_graphics/multi_copy_buffer.hpp
    erhe_graphics/native_format.hpp
    erhe_graphics/present_calibration.hpp
    erhe_graphics/present_calibration_cache.cpp
    erhe_graphics/present_calibration_cache.hpp
    erhe_graphics/present_calibration_runner.cpp
    erhe_graphics/present_calibration_runner.hpp
    erhe_graphics/render_command_encoder.hpp
    erhe_graphics/render_pass.hpp
    erhe_graphics/render_pipeline.hpp
    erhe_graphics/render_pipeline_state.cpp
    erhe_graphics/render_pipeline_state.hpp
    erhe_graphics/ring_buffer.cpp
    erhe_graphics/ring_buffer.hpp
    erhe_graphics/ring_buffer_client.cpp
    erhe_graphics/ring_buffer_client.hpp
    erhe_graphics/ring_buffer_pool.cpp
    erhe_graphics/ring_buffer_pool.hpp
    erhe_graphics/ring_buffer_range.cpp
    erhe_graphics/ring_buffer_range.hpp
    erhe_graphics/sampler.hpp
    erhe_graphics/scoped_container_access.hpp
    erhe_graphics/scoped_debug_group.hpp
    erhe_graphics/scoped_gpu_zone.hpp
    erhe_graphics/scoped_transient_object_pool.hpp
    erhe_graphics/scoped_worker_context.hpp
    erhe_graphics/shader_dependency.hpp
    erhe_graphics/shader_monitor.hpp
    erhe_graphics/shader_resource.cpp
    erhe_graphics/shader_resource.hpp
    erhe_graphics/shader_source_cache.cpp
    erhe_graphics/shader_source_cache.hpp
    erhe_graphics/shader_stages.hpp
    erhe_graphics/span.hpp
    erhe_graphics/state/color_blend_state.cpp
    erhe_graphics/state/color_blend_state.hpp
    erhe_graphics/state/depth_stencil_state.cpp
    erhe_graphics/state/depth_stencil_state.hpp
    erhe_graphics/state/input_assembly_state.cpp
    erhe_graphics/state/input_assembly_state.hpp
    erhe_graphics/state/multisample_state.cpp
    erhe_graphics/state/multisample_state.hpp
    erhe_graphics/state/rasterization_state.cpp
    erhe_graphics/state/rasterization_state.hpp
    erhe_graphics/state/scissor_state.cpp
    erhe_graphics/state/scissor_state.hpp
    erhe_graphics/state/vertex_input_state.hpp
    erhe_graphics/state/viewport_state.cpp
    erhe_graphics/state/viewport_state.hpp
    erhe_graphics/surface.hpp
    erhe_graphics/swapchain.hpp
    erhe_graphics/texture.hpp
    erhe_graphics/texture_heap.hpp
    erhe_graphics/texture_properties.cpp
    erhe_graphics/texture_properties.hpp
    erhe_graphics/texture_reference.hpp
)

if (ERHE_SPIRV)
    erhe_target_sources_grouped(
        ${_interface_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
        erhe_graphics/glsl_includer.cpp
        erhe_graphics/glsl_includer.hpp
        erhe_graphics/glsl_to_spirv.hpp
        erhe_graphics/shader_variant_report.hpp
        erhe_graphics/spirv_cache.cpp
        erhe_graphics/spirv_cache.hpp
    )
    # glsl_includer.hpp and spirv_cache.hpp include glslang.
    target_link_libraries(${_interface_target}
        PUBLIC
            glslang
            glslang::glslang-default-resource-limits
    )
endif()

target_include_directories(${_interface_target} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

target_link_libraries(${_interface_target}
    PUBLIC
        concurrentqueue
        erhe::circular_ring_buffer
        erhe::dataformat
        erhe::frame_pacing
        erhe::hash
        erhe::item
        erhe::math
        fmt::fmt
        glm::glm-header-only
        mango-core
        # Buffer_transfer_queue entries carry an erhe::utility::Memory_budget_lease
        erhe::utility
        erhe::profile
    PRIVATE
        etl::etl
        nlohmann_json::nlohmann_json
        erhe::file
        erhe::log
        erhe::time
        erhe::verify
        erhe::version
        erhe::window
)

# KTX2 / Basis Universal transcoder (image_loader_ktx2): compiled straight
# into the interface target from the download-only basis_universal package,
# like fpng below. BASISD defaults already enable KTX2 + zstd supercompression
# support; the zstd source bundled with basis_universal provides the ZSTD_*
# symbols.
target_sources(${_interface_target} PRIVATE
    "${basis_universal_SOURCE_DIR}/transcoder/basisu_transcoder.cpp"
    "${basis_universal_SOURCE_DIR}/zstd/zstd.c"
)
# External sources must not consume this target's C++ precompiled header
# (zstd.c is C and PCH consumption is a hard error there).
set_source_files_properties(
    "${basis_universal_SOURCE_DIR}/transcoder/basisu_transcoder.cpp"
    "${basis_universal_SOURCE_DIR}/zstd/zstd.c"
    PROPERTIES SKIP_PRECOMPILE_HEADERS ON
)
if (CMAKE_C_COMPILER_ID MATCHES "Clang")
    # zstd picks its BMI2 path at compile time. The MSVC branch is
    #   #elif defined(_MSC_VER) && defined(__AVX2__) -> STATIC_BMI2 1
    # ("MSVC does not have a BMI2 specific flag, but every CPU that supports
    # AVX2 also supports BMI2"), and BIT_getLowerBits then calls _bzhi_u64.
    # clang-cl defines _MSC_VER, and Clang.cmake gives the whole build an AVX2
    # baseline (-mavx2 ...) for Jolt ABI / PCH consistency - so __AVX2__ IS
    # defined, but that flag list carries -mbmi (BMI1), not -mbmi2, and clang
    # rejects the intrinsic outright: "always_inline function '_bzhi_u64'
    # requires target feature 'bmi2'". cl.exe never reaches the branch, because
    # nothing defines __AVX2__ there.
    # Turning the static path off - rather than widening the ISA baseline with
    # -mbmi2 - leaves zstd on the runtime dispatch clang selects anyway through
    # DYNAMIC_BMI2, and changes the code generated for no other file.
    set_source_files_properties(
        "${basis_universal_SOURCE_DIR}/zstd/zstd.c"
        PROPERTIES COMPILE_DEFINITIONS "STATIC_BMI2=0"
    )
endif ()
if (MSVC)
    # Third-party source: exempt from warnings-as-errors; C4828 fires on a
    # non-UTF-8 byte inside a basis_universal comment under /utf-8. The
    # warning also fires in the files that include the offending header:
    # those keep /WX and disable only C4828.
    set_source_files_properties(
        "${basis_universal_SOURCE_DIR}/transcoder/basisu_transcoder.cpp"
        "${basis_universal_SOURCE_DIR}/zstd/zstd.c"
        PROPERTIES COMPILE_OPTIONS "/WX-;/wd4828"
    )
    set_source_files_properties(
        erhe_graphics/image_encoder.cpp
        erhe_graphics/image_loader_ktx2.cpp
        PROPERTIES COMPILE_OPTIONS "/wd4828"
    )
else ()
    # Same third-party exemption for GCC / Clang: -Wno-error follows the
    # target's -Werror on the command line. The enum arithmetic inside
    # basisu_transcoder_internal.h is upstream's code; its warning is also
    # silenced so it does not drown out erhe's own diagnostics.
    if (CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        set(_basisu_enum_warning "-Wno-deprecated-anon-enum-enum-conversion")
    else ()
        # GCC also reports upstream's always-true range checks.
        set(_basisu_enum_warning "-Wno-deprecated-enum-enum-conversion;-Wno-type-limits")
    endif ()
    set_source_files_properties(
        "${basis_universal_SOURCE_DIR}/transcoder/basisu_transcoder.cpp"
        PROPERTIES COMPILE_OPTIONS "-Wno-error;${_basisu_enum_warning}"
    )
endif ()
target_include_directories(${_interface_target} SYSTEM PRIVATE "${basis_universal_SOURCE_DIR}")
target_include_directories(${_interface_target} SYSTEM PRIVATE "${avir_SOURCE_DIR}")
# wuffs-v0.4.c, which image_loader_wuffs.cpp includes
target_include_directories(${_interface_target} SYSTEM PRIVATE "${wuffs_SOURCE_DIR}/release/c")

# ASTC codec: decoder for image_loader_ktx2 (raw ASTC on devices without ASTC
# sampling) and encoder for image_encoder (load-time texture reduction,
# doc/plans/memory_budget.md), from the download-only astcenc package. The
# SIMD level is picked by astcenc_mathlib.h from the compiler's target macros
# (SSE2/AVX2 on x64, NEON on arm64).
set(_astcenc_sources
    astcenc_averages_and_directions.cpp
    astcenc_block_sizes.cpp
    astcenc_color_quantize.cpp
    astcenc_color_unquantize.cpp
    astcenc_compress_symbolic.cpp
    astcenc_compute_variance.cpp
    astcenc_decompress_symbolic.cpp
    astcenc_diagnostic_trace.cpp
    astcenc_entry.cpp
    astcenc_find_best_partitioning.cpp
    astcenc_ideal_endpoints_and_weights.cpp
    astcenc_image.cpp
    astcenc_integer_sequence.cpp
    astcenc_mathlib.cpp
    astcenc_mathlib_softfloat.cpp
    astcenc_partition_tables.cpp
    astcenc_percentile_tables.cpp
    astcenc_pick_best_endpoint_format.cpp
    astcenc_quantization.cpp
    astcenc_symbolic_physical.cpp
    astcenc_weight_align.cpp
    astcenc_weight_quant_xfer_tables.cpp
)
list(TRANSFORM _astcenc_sources PREPEND "${astcenc_SOURCE_DIR}/Source/")
set_source_files_properties(${_astcenc_sources} PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
if (MSVC)
    # Third-party source: exempt from warnings-as-errors.
    set_source_files_properties(${_astcenc_sources} PROPERTIES COMPILE_OPTIONS "/WX-;/W0")
else ()
    set_source_files_properties(${_astcenc_sources} PROPERTIES COMPILE_OPTIONS "-Wno-error;-w")
endif ()
target_include_directories(${_interface_target} SYSTEM PRIVATE "${astcenc_SOURCE_DIR}/Source")

# BC7 encoder and mip resampler for image_encoder: the self-contained scalar
# port of bc7e and the resampler with its filters, from the download-only
# basis_universal package (built on every platform, unlike the encoder below).
set(_basisu_standalone_sources
    "${basis_universal_SOURCE_DIR}/encoder/basisu_bc7e_scalar.cpp"
    "${basis_universal_SOURCE_DIR}/encoder/basisu_bc15_spmd.cpp"
    "${basis_universal_SOURCE_DIR}/encoder/basisu_resampler.cpp"
    "${basis_universal_SOURCE_DIR}/encoder/basisu_resample_filters.cpp"
)
set_source_files_properties(${_basisu_standalone_sources} PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
# BC4 and BC5 encoders (scalar): the SSE 4.1 kernel is not built.
set_source_files_properties(
    "${basis_universal_SOURCE_DIR}/encoder/basisu_bc15_spmd.cpp"
    PROPERTIES COMPILE_DEFINITIONS "BASISU_SUPPORT_SSE=0;BASISU_SUPPORT_OPENCL=0;BASISU_SUPPORT_ASTCENC=0"
)
if (MSVC)
    set_source_files_properties(${_basisu_standalone_sources} PROPERTIES COMPILE_OPTIONS "/WX-;/W0")
else ()
    set_source_files_properties(${_basisu_standalone_sources} PROPERTIES COMPILE_OPTIONS "-Wno-error;-w")
endif ()

# The encoder sources above are their own library so that Debug can optimize
# them (doc/cmake_conventions.md "Dependencies"); MSVC keeps its Debug flags,
# whose /RTC1 excludes /O2.
set(_encoders_target "erhe_graphics_encoders")
add_library(${_encoders_target} STATIC ${_astcenc_sources} ${_basisu_standalone_sources})
target_compile_features(${_encoders_target} PRIVATE cxx_std_20)
target_include_directories(${_encoders_target} SYSTEM PRIVATE "${astcenc_SOURCE_DIR}/Source" "${basis_universal_SOURCE_DIR}")
if (XCODE)
    # Xcode drops per-config compile options; its optimization level is a build setting.
    set_target_properties(${_encoders_target} PROPERTIES "XCODE_ATTRIBUTE_GCC_OPTIMIZATION_LEVEL[variant=Debug]" "2")
elseif (NOT MSVC)
    target_compile_options(${_encoders_target} PRIVATE "$<$<CONFIG:Debug>:-O2>")
endif ()
target_link_libraries(${_interface_target} PUBLIC ${_encoders_target})

# Basis Universal encoder (basis_encoder: Export's Basis texture items,
# doc/erhe/graphics.md "Basis Universal encoder"), from the same download as
# the transcoder above, which it links against; bc7e_scalar, bc15_spmd and the resampler are listed above.
# Without ERHE_BASIS_ENCODER (Android) basis_encoder_none.cpp reports it absent.
if (ERHE_BASIS_ENCODER)
    set(_basisu_encoder_sources
        basisu_astc_hdr_6x6_enc.cpp
        basisu_astc_hdr_common.cpp
        basisu_astc_ldr_common.cpp
        basisu_astc_ldr_encode.cpp
        basisu_astc_ldr_fencode.cpp
        basisu_backend.cpp
        basisu_basis_file.cpp
        basisu_bc15_spmd_sse.cpp
        basisu_bc7enc.cpp
        basisu_comp.cpp
        basisu_dds_export.cpp
        basisu_enc.cpp
        basisu_etc.cpp
        basisu_frontend.cpp
        basisu_gpu_texture.cpp
        basisu_kernels_sse.cpp
        basisu_opencl.cpp
        basisu_pvrtc1_4.cpp
        basisu_ssim.cpp
        basisu_tinyexr.cpp
        basisu_uastc_enc.cpp
        basisu_uastc_hdr_4x4_enc.cpp
        basisu_xbc7_encode.cpp
        jpgd.cpp
        pvpngreader.cpp
        3rdparty/android_astc_decomp.cpp
    )
    list(TRANSFORM _basisu_encoder_sources PREPEND "${basis_universal_SOURCE_DIR}/encoder/")
    target_sources(${_interface_target} PRIVATE ${_basisu_encoder_sources})
    erhe_target_sources_grouped(
        ${_interface_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
        erhe_graphics/basis_encoder.cpp
    )
    # The scalar paths: no SSE 4.1 baseline is assumed, no OpenCL, no astcenc inside basisu.
    # Its own image decoders: its Wuffs would be a second one beside erhe's.
    set(_basisu_encoder_definitions "BASISU_SUPPORT_SSE=0;BASISU_SUPPORT_OPENCL=0;BASISU_SUPPORT_ASTCENC=0;BASISU_USE_WUFFS_LDR_LOADER=0")
    set_source_files_properties(
        ${_basisu_encoder_sources} erhe_graphics/basis_encoder.cpp
        PROPERTIES COMPILE_DEFINITIONS "${_basisu_encoder_definitions}"
    )
    set_source_files_properties(${_basisu_encoder_sources} PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
    if (MSVC)
        set_source_files_properties(${_basisu_encoder_sources} PROPERTIES COMPILE_OPTIONS "/WX-;/W0")
        set_source_files_properties(erhe_graphics/basis_encoder.cpp PROPERTIES COMPILE_OPTIONS "/wd4828")
    else ()
        set_source_files_properties(${_basisu_encoder_sources} PROPERTIES COMPILE_OPTIONS "-Wno-error;-w")
    endif ()
else ()
    erhe_target_sources_grouped(
        ${_interface_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
        erhe_graphics/basis_encoder_none.cpp
    )
endif ()

# DDS reader (image_loader_dds): header-only dds_image package fetched
# download-only at the top level (dds_image_SOURCE_DIR).
target_include_directories(${_interface_target} SYSTEM PRIVATE "${dds_image_SOURCE_DIR}/include")

# Image writer backend selection. The fpng (fast PNG) backend is used whenever
# ERHE_USE_FPNG is set; this is independent of ERHE_WINDOW_LIBRARY so a headless
# build can still save images. fpng is a single source file fetched download-only
# at the top level (fpng_SOURCE_DIR); it is compiled straight into the interface
# target. The null backend is compiled otherwise.
if (ERHE_USE_FPNG)
    erhe_target_sources_grouped(
        ${_interface_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
        erhe_graphics/image_writer_fpng.cpp
    )
    target_sources(${_interface_target} PRIVATE "${fpng_SOURCE_DIR}/src/fpng.cpp")
    target_include_directories(${_interface_target} PRIVATE "${fpng_SOURCE_DIR}/src")
    # Third-party source: exempt from warnings-as-errors, as basisu above.
    # The uint8_t-vs-4096 tautological compare is upstream fpng code
    # (harmless dead branch on this platform).
    if (MSVC)
        set_source_files_properties(
            "${fpng_SOURCE_DIR}/src/fpng.cpp"
            PROPERTIES COMPILE_OPTIONS "/WX-"
        )
    elseif (CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        set_source_files_properties(
            "${fpng_SOURCE_DIR}/src/fpng.cpp"
            PROPERTIES COMPILE_OPTIONS "-Wno-error;-Wno-tautological-constant-out-of-range-compare"
        )
    else ()
        set_source_files_properties(
            "${fpng_SOURCE_DIR}/src/fpng.cpp"
            PROPERTIES COMPILE_OPTIONS "-Wno-error;-Wno-type-limits"
        )
    endif ()
else ()
    erhe_target_sources_grouped(
        ${_interface_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
        erhe_graphics/image_writer_null.cpp
    )
endif ()

erhe_target_settings(${_interface_target} "erhe")

# ---- Backend target ----

set(_target "erhe_graphics")
add_library(${_target})
add_library(erhe::graphics ALIAS ${_target})
erhe_target_sources_grouped(
    ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
    erhe_graphics/acceleration_structure.cpp
    erhe_graphics/bind_group_layout.cpp
    erhe_graphics/blit_command_encoder.cpp
    erhe_graphics/block_compression_validation.cpp
    erhe_graphics/block_compression_validation.hpp
    erhe_graphics/block_compressor.cpp
    erhe_graphics/buffer.cpp
    erhe_graphics/command_buffer.cpp
    erhe_graphics/compute_command_encoder.cpp
    erhe_graphics/compute_pipeline_state.cpp
    erhe_graphics/device.cpp
    erhe_graphics/display_refresh_resolver.cpp
    erhe_graphics/gpu_timer.cpp
    erhe_graphics/indirect_count_draws.cpp
    erhe_graphics/native_format.cpp
    erhe_graphics/render_command_encoder.cpp
    erhe_graphics/render_pass.cpp
    erhe_graphics/render_pipeline.cpp
    erhe_graphics/renderdoc_app.h
    erhe_graphics/sampler.cpp
    erhe_graphics/scoped_container_access.cpp
    erhe_graphics/scoped_debug_group.cpp
    erhe_graphics/readback_conversion.cpp
    erhe_graphics/readback_conversion.hpp
    erhe_graphics/scoped_gpu_zone.cpp
    erhe_graphics/scoped_transient_object_pool.cpp
    erhe_graphics/scoped_worker_context.cpp
    erhe_graphics/shader_monitor.cpp
    erhe_graphics/shader_stages.cpp
    erhe_graphics/shader_stages_create_info.cpp
    erhe_graphics/state/vertex_input_state.cpp
    erhe_graphics/surface.cpp
    erhe_graphics/swapchain.cpp
    erhe_graphics/texture.cpp
    erhe_graphics/texture_heap.cpp
    erhe_graphics/thermal_state.cpp
    erhe_graphics/thermal_state.hpp
    erhe_graphics/vulkan_external_creators.hpp
)

if (APPLE)
    erhe_target_sources_grouped(
        ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
        erhe_graphics/clock_monitor_apple.hpp
        erhe_graphics/clock_monitor_apple.mm
        erhe_graphics/present_calibration_key_apple.mm
        erhe_graphics/thermal_state_apple.mm
    )
    target_link_libraries(${_target} PRIVATE "-framework Foundation" "-framework IOKit" "-framework AppKit" "-framework CoreGraphics")
endif ()

if (ERHE_SPIRV)
    # Glslang_shader_stages takes the backend's Shader_stages_prototype_impl.
    erhe_target_sources_grouped(
        ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
        erhe_graphics/glsl_to_spirv.cpp
        erhe_graphics/shader_variant_report.cpp
        erhe_graphics/spirv_target.cpp
        erhe_graphics/spirv_target.hpp
    )
    # The SPIR-V optimizer and disassembler (Graphics_config::spirv_optimization,
    # shader_variant_browser_directory); nlohmann_json for the browser's
    # variants/manifest.json.
    target_link_libraries(${_target} PRIVATE SPIRV-Tools-opt SPIRV-Tools-static nlohmann_json::nlohmann_json)
endif()

if (ERHE_GRAPHICS_API_OPENGL)
    erhe_target_sources_grouped(
        ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
        erhe_graphics/gl/gl_acceleration_structure.cpp
        erhe_graphics/gl/gl_acceleration_structure.hpp
        erhe_graphics/gl/gl_bind_group_layout.cpp
        erhe_graphics/gl/gl_bind_group_layout.hpp
        erhe_graphics/gl/gl_render_pipeline.cpp
        erhe_graphics/gl/gl_render_pipeline.hpp
        erhe_graphics/gl/gl_blit_command_encoder.cpp
        erhe_graphics/gl/gl_blit_command_encoder.hpp
        erhe_graphics/gl/gl_buffer.cpp
        erhe_graphics/gl/gl_buffer.hpp
        erhe_graphics/gl/gl_command_buffer.cpp
        erhe_graphics/gl/gl_command_buffer.hpp
        erhe_graphics/gl/gl_command_encoder.cpp
        erhe_graphics/gl/gl_command_encoder.hpp
        erhe_graphics/gl/gl_compute_command_encoder.cpp
        erhe_graphics/gl/gl_compute_command_encoder.hpp
        erhe_graphics/gl/gl_compute_pipeline.cpp
        erhe_graphics/gl/gl_compute_pipeline.hpp
        erhe_graphics/gl/gl_debug.cpp
        erhe_graphics/gl/gl_debug.hpp
        erhe_graphics/gl/gl_device.cpp
        erhe_graphics/gl/gl_device.hpp
        erhe_graphics/gl/gl_helpers.cpp
        erhe_graphics/gl/gl_helpers.hpp
        erhe_graphics/gl/gl_binding_state.cpp
        erhe_graphics/gl/gl_binding_state.hpp
        erhe_graphics/gl/gl_objects.cpp
        erhe_graphics/gl/gl_objects.hpp
        erhe_graphics/gl/gl_gpu_timer.cpp
        erhe_graphics/gl/gl_gpu_timer.hpp
        erhe_graphics/gl/gl_state_tracker.cpp
        erhe_graphics/gl/gl_state_tracker.hpp
        erhe_graphics/gl/gl_render_command_encoder.cpp
        erhe_graphics/gl/gl_render_command_encoder.hpp
        erhe_graphics/gl/gl_render_pass.cpp
        erhe_graphics/gl/gl_render_pass.hpp
        erhe_graphics/gl/gl_sampler.cpp
        erhe_graphics/gl/gl_sampler.hpp
        erhe_graphics/gl/gl_scoped_debug_group.cpp
        erhe_graphics/gl/gl_scoped_debug_group.hpp
        erhe_graphics/gl/gl_shader_stages.cpp
        erhe_graphics/gl/gl_shader_stages.hpp
        erhe_graphics/gl/gl_shader_stages_prototype.cpp
        erhe_graphics/gl/gl_surface.cpp
        erhe_graphics/gl/gl_surface.hpp
        erhe_graphics/gl/gl_swapchain.cpp
        erhe_graphics/gl/gl_swapchain.hpp
        erhe_graphics/gl/gl_texture.cpp
        erhe_graphics/gl/gl_texture.hpp
        erhe_graphics/gl/gl_texture_heap.cpp
        erhe_graphics/gl/gl_texture_heap.hpp
        erhe_graphics/gl/gl_context_index.cpp
        erhe_graphics/gl/gl_context_index.hpp
        erhe_graphics/gl/gl_vertex_input_state.cpp
        erhe_graphics/gl/gl_vertex_input_state.hpp
    )
    target_link_libraries(${_target} PRIVATE erhe::gl)

endif ()
if (ERHE_GRAPHICS_API_VULKAN)
    erhe_target_sources_grouped(
        ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
        erhe_graphics/vulkan/vulkan_acceleration_structure.cpp
        erhe_graphics/vulkan/vulkan_acceleration_structure.hpp
        erhe_graphics/vulkan/vulkan_bind_group_layout.cpp
        erhe_graphics/vulkan/vulkan_bind_group_layout.hpp
        erhe_graphics/vulkan/vulkan_render_pipeline.cpp
        erhe_graphics/vulkan/vulkan_render_pipeline.hpp
        erhe_graphics/vulkan/vulkan_blit_command_encoder.cpp
        erhe_graphics/vulkan/vulkan_blit_command_encoder.hpp
        erhe_graphics/vulkan/vulkan_block_compressor.cpp
        erhe_graphics/vulkan/vulkan_block_compressor.hpp
        erhe_graphics/vulkan/vulkan_buffer.cpp
        erhe_graphics/vulkan/vulkan_buffer.hpp
        erhe_graphics/vulkan/vulkan_command_buffer.cpp
        erhe_graphics/vulkan/vulkan_command_buffer.hpp
        erhe_graphics/vulkan/vulkan_command_encoder.cpp
        erhe_graphics/vulkan/vulkan_command_encoder.hpp
        erhe_graphics/vulkan/vulkan_compute_command_encoder.cpp
        erhe_graphics/vulkan/vulkan_compute_command_encoder.hpp
        erhe_graphics/vulkan/vulkan_compute_pipeline.cpp
        erhe_graphics/vulkan/vulkan_compute_pipeline.hpp
        erhe_graphics/vulkan/vulkan_debug.hpp
        erhe_graphics/vulkan/vulkan_metal_layer_mac.hpp
        erhe_graphics/vulkan/vulkan_descriptor_bindings.cpp
        erhe_graphics/vulkan/vulkan_descriptor_bindings.hpp
        erhe_graphics/vulkan/vulkan_descriptor_set_allocator.cpp
        erhe_graphics/vulkan/vulkan_descriptor_set_allocator.hpp
        erhe_graphics/vulkan/vulkan_descriptor_usage.cpp
        erhe_graphics/vulkan/vulkan_descriptor_usage.hpp
        erhe_graphics/vulkan/vulkan_device.cpp
        erhe_graphics/vulkan/vulkan_device_display_refresh_calibration.cpp
        erhe_graphics/vulkan/vulkan_device_present_calibration.cpp
        erhe_graphics/vulkan/vulkan_device_debug.cpp
        erhe_graphics/vulkan/vulkan_barrier_side.hpp
        erhe_graphics/vulkan/vulkan_device_init.cpp
        erhe_graphics/vulkan/vulkan_device_requirements.cpp
        erhe_graphics/vulkan/vulkan_device_requirements.hpp
        erhe_graphics/vulkan/vulkan_synchronization2_lowering.cpp
        erhe_graphics/vulkan/vulkan_synchronization2_lowering.hpp
        erhe_graphics/vulkan/vulkan_device.hpp
        erhe_graphics/vulkan/vulkan_pipeline_cache_file.cpp
        erhe_graphics/vulkan/vulkan_pipeline_cache_file.hpp
        erhe_graphics/vulkan/vulkan_pipeline_cache_writer.cpp
        erhe_graphics/vulkan/vulkan_pipeline_cache_writer.hpp
        erhe_graphics/vulkan/vulkan_helpers.cpp
        erhe_graphics/vulkan/vulkan_helpers.hpp
        erhe_graphics/vulkan/vulkan_fragment_invocation_capture.cpp
        erhe_graphics/vulkan/vulkan_fragment_invocation_capture.hpp
        erhe_graphics/vulkan/vulkan_gpu_timer.cpp
        erhe_graphics/vulkan/vulkan_gpu_timer.hpp
        erhe_graphics/vulkan/vulkan_render_command_encoder.cpp
        erhe_graphics/vulkan/vulkan_render_command_encoder.hpp
        erhe_graphics/vulkan/vulkan_render_pass.cpp
        erhe_graphics/vulkan/vulkan_render_pass.hpp
        erhe_graphics/vulkan/vulkan_sampler.cpp
        erhe_graphics/vulkan/vulkan_sampler.hpp
        erhe_graphics/vulkan/vulkan_scoped_debug_group.cpp
        erhe_graphics/vulkan/vulkan_scoped_debug_group.hpp
        erhe_graphics/vulkan/vulkan_shader_stages.cpp
        erhe_graphics/vulkan/vulkan_shader_stages.hpp
        erhe_graphics/vulkan/vulkan_shader_stages_prototype.cpp
        erhe_graphics/vulkan/vulkan_device_sync_pool.cpp
        erhe_graphics/vulkan/vulkan_device_sync_pool.hpp
        erhe_graphics/vulkan/vulkan_emulated_swapchain.cpp
        erhe_graphics/vulkan/vulkan_emulated_swapchain.hpp
        erhe_graphics/vulkan/vulkan_surface.cpp
        erhe_graphics/vulkan/vulkan_surface.hpp
        erhe_graphics/vulkan/vulkan_swapchain.cpp
        erhe_graphics/vulkan/vulkan_swapchain.hpp
        erhe_graphics/vulkan/vulkan_texture.cpp
        erhe_graphics/vulkan/vulkan_texture.hpp
        erhe_graphics/vulkan/vulkan_texture_heap.cpp
        erhe_graphics/vulkan/vulkan_texture_heap.hpp
        erhe_graphics/vulkan/vulkan_vertex_input_state.cpp
        erhe_graphics/vulkan/vulkan_vertex_input_state.hpp
        erhe_graphics/vulkan/vma_usage.cpp
    )

    if (APPLE)
        erhe_target_sources_grouped(
            ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
            erhe_graphics/vulkan/vulkan_metal_layer_mac.mm
        )
    endif ()

    target_compile_definitions(
        ${_target}
        PRIVATE
            VMA_STATIC_VULKAN_FUNCTIONS
            VMA_DYNAMIC_VULKAN_FUNCTIONS=0
    )

    target_link_libraries(
        ${_target}
        PRIVATE
            volk::volk
            GPUOpen::VulkanMemoryAllocator
            # Block_compressor (vulkan_block_compressor.cpp)
            mango-vulkan-codec
    )
endif ()
if (ERHE_GRAPHICS_API_METAL4)
    erhe_target_sources_grouped(
        ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
        erhe_graphics/metal4/metal4_acceleration_structure.cpp
        erhe_graphics/metal4/metal4_acceleration_structure.hpp
        erhe_graphics/metal4/metal4_bind_group_layout.cpp
        erhe_graphics/metal4/metal4_bind_group_layout.hpp
        erhe_graphics/metal4/metal4_render_pipeline.cpp
        erhe_graphics/metal4/metal4_render_pipeline.hpp
        erhe_graphics/metal4/metal4_blit_command_encoder.cpp
        erhe_graphics/metal4/metal4_blit_command_encoder.hpp
        erhe_graphics/metal4/metal4_buffer.cpp
        erhe_graphics/metal4/metal4_buffer.hpp
        erhe_graphics/metal4/metal4_command_buffer.cpp
        erhe_graphics/metal4/metal4_command_buffer.hpp
        erhe_graphics/metal4/metal4_command_encoder.cpp
        erhe_graphics/metal4/metal4_command_encoder.hpp
        erhe_graphics/metal4/metal4_compute_command_encoder.cpp
        erhe_graphics/metal4/metal4_compute_command_encoder.hpp
        erhe_graphics/metal4/metal4_compute_pipeline.cpp
        erhe_graphics/metal4/metal4_compute_pipeline.hpp
        erhe_graphics/metal4/metal4_debug.cpp
        erhe_graphics/metal4/metal4_scoped_debug_group.cpp
        erhe_graphics/metal4/metal4_scoped_debug_group.hpp
        erhe_graphics/metal4/metal4_device.cpp
        erhe_graphics/metal4/metal4_device.hpp
        erhe_graphics/metal4/metal4_device_present_calibration.cpp
        erhe_graphics/metal4/metal4_pipeline_archive_file.cpp
        erhe_graphics/metal4/metal4_pipeline_archive_file.hpp
        erhe_graphics/metal4/metal4_pipeline_compiler.cpp
        erhe_graphics/metal4/metal4_pipeline_compiler.hpp
        erhe_graphics/metal4/metal4_pipeline_state_cache.cpp
        erhe_graphics/metal4/metal4_pipeline_state_cache.hpp
        erhe_graphics/metal4/metal4_pixel_format_table.cpp
        erhe_graphics/metal4/metal4_pixel_format_table.hpp
        erhe_graphics/metal4/metal4_gpu_prewarm.cpp
        erhe_graphics/metal4/metal4_gpu_prewarm.hpp
        erhe_graphics/metal4/metal4_gpu_timer.cpp
        erhe_graphics/metal4/metal4_gpu_timer.hpp
        erhe_graphics/metal4/metal4_helpers.cpp
        erhe_graphics/metal4/metal4_helpers.hpp
        erhe_graphics/metal4/metal4_indirect_count_draws.cpp
        erhe_graphics/metal4/metal4_indirect_count_draws.hpp
        erhe_graphics/metal4/metal4_error_handler.mm
        erhe_graphics/metal4/metal4_implementation.mm
        erhe_graphics/metal4/metal4_render_command_encoder.cpp
        erhe_graphics/metal4/metal4_render_command_encoder.hpp
        erhe_graphics/metal4/metal4_render_pass.cpp
        erhe_graphics/metal4/metal4_render_pass.hpp
        erhe_graphics/metal4/metal4_sampler.cpp
        erhe_graphics/metal4/metal4_sampler.hpp
        erhe_graphics/metal4/metal4_shader_stages.cpp
        erhe_graphics/metal4/metal4_shader_stages.hpp
        erhe_graphics/metal4/metal4_shader_stages_prototype.cpp
        erhe_graphics/metal4/metal4_submission.cpp
        erhe_graphics/metal4/metal4_submission.hpp
        erhe_graphics/metal4/metal4_surface.mm
        erhe_graphics/metal4/metal4_surface.hpp
        erhe_graphics/metal4/metal4_swapchain.cpp
        erhe_graphics/metal4/metal4_swapchain.hpp
        erhe_graphics/metal4/metal4_texture.cpp
        erhe_graphics/metal4/metal4_texture.hpp
        erhe_graphics/metal4/metal4_texture_heap.cpp
        erhe_graphics/metal4/metal4_texture_heap.hpp
        erhe_graphics/metal4/metal4_vertex_input_state.cpp
        erhe_graphics/metal4/metal4_vertex_input_state.hpp
    )
elseif (ERHE_GRAPHICS_API_METAL)
    erhe_target_sources_grouped(
        ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
        erhe_graphics/metal/metal_acceleration_structure.cpp
        erhe_graphics/metal/metal_acceleration_structure.hpp
        erhe_graphics/metal/metal_bind_group_layout.cpp
        erhe_graphics/metal/metal_bind_group_layout.hpp
        erhe_graphics/metal/metal_render_pipeline.cpp
        erhe_graphics/metal/metal_render_pipeline.hpp
        erhe_graphics/metal/metal_blit_command_encoder.cpp
        erhe_graphics/metal/metal_blit_command_encoder.hpp
        erhe_graphics/metal/metal_buffer.cpp
        erhe_graphics/metal/metal_buffer.hpp
        erhe_graphics/metal/metal_command_buffer.cpp
        erhe_graphics/metal/metal_command_buffer.hpp
        erhe_graphics/metal/metal_command_encoder.cpp
        erhe_graphics/metal/metal_command_encoder.hpp
        erhe_graphics/metal/metal_compute_command_encoder.cpp
        erhe_graphics/metal/metal_compute_command_encoder.hpp
        erhe_graphics/metal/metal_compute_pipeline.cpp
        erhe_graphics/metal/metal_compute_pipeline.hpp
        erhe_graphics/metal/metal_debug.cpp
        erhe_graphics/metal/metal_scoped_debug_group.cpp
        erhe_graphics/metal/metal_scoped_debug_group.hpp
        erhe_graphics/metal/metal_device.cpp
        erhe_graphics/metal/metal_device.hpp
        erhe_graphics/metal/metal_device_present_calibration.cpp
        erhe_graphics/metal/metal_pixel_format_table.cpp
        erhe_graphics/metal/metal_pixel_format_table.hpp
        erhe_graphics/metal/metal_gpu_prewarm.cpp
        erhe_graphics/metal/metal_gpu_prewarm.hpp
        erhe_graphics/metal/metal_gpu_timer.cpp
        erhe_graphics/metal/metal_gpu_timer.hpp
        erhe_graphics/metal/metal_helpers.cpp
        erhe_graphics/metal/metal_helpers.hpp
        erhe_graphics/metal/metal_indirect_count_draws.cpp
        erhe_graphics/metal/metal_indirect_count_draws.hpp
        erhe_graphics/metal/metal_error_handler.mm
        erhe_graphics/metal/metal_implementation.mm
        erhe_graphics/metal/metal_render_command_encoder.cpp
        erhe_graphics/metal/metal_render_command_encoder.hpp
        erhe_graphics/metal/metal_render_pass.cpp
        erhe_graphics/metal/metal_render_pass.hpp
        erhe_graphics/metal/metal_sampler.cpp
        erhe_graphics/metal/metal_sampler.hpp
        erhe_graphics/metal/metal_shader_stages.cpp
        erhe_graphics/metal/metal_shader_stages.hpp
        erhe_graphics/metal/metal_shader_stages_prototype.cpp
        erhe_graphics/metal/metal_surface.mm
        erhe_graphics/metal/metal_surface.hpp
        erhe_graphics/metal/metal_swapchain.cpp
        erhe_graphics/metal/metal_swapchain.hpp
        erhe_graphics/metal/metal_texture.cpp
        erhe_graphics/metal/metal_texture.hpp
        erhe_graphics/metal/metal_texture_heap.cpp
        erhe_graphics/metal/metal_texture_heap.hpp
        erhe_graphics/metal/metal_vertex_input_state.cpp
        erhe_graphics/metal/metal_vertex_input_state.hpp
    )
endif ()
# Sources, link and include setup shared by the Metal family (metal and metal4).
if (ERHE_GRAPHICS_API_METAL)
    erhe_target_sources_grouped(
        ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
        erhe_graphics/compute_block_compressor.cpp
        erhe_graphics/compute_block_compressor.hpp
    )
    target_link_libraries(${_target}
        PRIVATE
            # Block_compressor's kernels (compute_block_compressor.cpp)
            mango-image
            spirv-cross-msl
            "-framework Metal"
            "-framework QuartzCore"
            "-framework Foundation"
    )

    target_include_directories(${_target} PRIVATE ${metal-cpp_SOURCE_DIR})
endif ()
if (ERHE_GRAPHICS_API_NONE)
    erhe_target_sources_grouped(
        ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
        erhe_graphics/null/null_acceleration_structure.cpp
        erhe_graphics/null/null_acceleration_structure.hpp
        erhe_graphics/null/null_bind_group_layout.cpp
        erhe_graphics/null/null_bind_group_layout.hpp
        erhe_graphics/null/null_render_pipeline.cpp
        erhe_graphics/null/null_render_pipeline.hpp
        erhe_graphics/null/null_blit_command_encoder.cpp
        erhe_graphics/null/null_blit_command_encoder.hpp
        erhe_graphics/null/null_buffer.cpp
        erhe_graphics/null/null_buffer.hpp
        erhe_graphics/null/null_command_buffer.cpp
        erhe_graphics/null/null_command_buffer.hpp
        erhe_graphics/null/null_command_encoder.cpp
        erhe_graphics/null/null_command_encoder.hpp
        erhe_graphics/null/null_compute_command_encoder.cpp
        erhe_graphics/null/null_compute_command_encoder.hpp
        erhe_graphics/null/null_compute_pipeline.cpp
        erhe_graphics/null/null_compute_pipeline.hpp
        erhe_graphics/null/null_debug.cpp
        erhe_graphics/null/null_scoped_debug_group.cpp
        erhe_graphics/null/null_scoped_debug_group.hpp
        erhe_graphics/null/null_device.cpp
        erhe_graphics/null/null_device.hpp
        erhe_graphics/null/null_gpu_timer.cpp
        erhe_graphics/null/null_gpu_timer.hpp
        erhe_graphics/null/null_render_command_encoder.cpp
        erhe_graphics/null/null_render_command_encoder.hpp
        erhe_graphics/null/null_render_pass.cpp
        erhe_graphics/null/null_render_pass.hpp
        erhe_graphics/null/null_sampler.cpp
        erhe_graphics/null/null_sampler.hpp
        erhe_graphics/null/null_shader_stages.cpp
        erhe_graphics/null/null_shader_stages.hpp
        erhe_graphics/null/null_shader_stages_prototype.cpp
        erhe_graphics/null/null_surface.cpp
        erhe_graphics/null/null_surface.hpp
        erhe_graphics/null/null_swapchain.cpp
        erhe_graphics/null/null_swapchain.hpp
        erhe_graphics/null/null_texture.cpp
        erhe_graphics/null/null_texture.hpp
        erhe_graphics/null/null_texture_heap.cpp
        erhe_graphics/null/null_texture_heap.hpp
        erhe_graphics/null/null_vertex_input_state.cpp
        erhe_graphics/null/null_vertex_input_state.hpp
    )
endif ()

# Graphics config codegen
set(_gfx_config_defs "${CMAKE_CURRENT_SOURCE_DIR}/definitions")
set(_gfx_config_out  "${CMAKE_CURRENT_BINARY_DIR}/erhe_graphics/generated")

# Every generated file is declared as a custom-command output (OUTPUTS) so
# ninja recompiles dependents in the same build that regenerated them - the
# serialize/deserialize .cpp files compile in the editor target, and the ninja
# graph is global, so the cross-directory dependency still connects.
set(_gfx_config_generated
    ${_gfx_config_out}/graphics_config.hpp
    ${_gfx_config_out}/graphics_config_serialization.hpp
    ${_gfx_config_out}/graphics_config.cpp
    ${_gfx_config_out}/opengl_config.hpp
    ${_gfx_config_out}/opengl_config_serialization.hpp
    ${_gfx_config_out}/opengl_config.cpp
    ${_gfx_config_out}/vulkan_config.hpp
    ${_gfx_config_out}/vulkan_config_serialization.hpp
    ${_gfx_config_out}/vulkan_config.cpp
    ${_gfx_config_out}/metal_config.hpp
    ${_gfx_config_out}/metal_config_serialization.hpp
    ${_gfx_config_out}/metal_config.cpp
)
erhe_codegen_generate(
    TARGET          ${_target}
    DEFINITIONS_DIR "${_gfx_config_defs}"
    OUTPUT_DIR      "${_gfx_config_out}"
    OUTPUTS         ${_gfx_config_generated}
)

# Only the struct headers -- serialize/deserialize .cpp compiles in the editor
# to avoid simdjson ABI mismatch across targets with different arch flags.
set(_gfx_config_hpps
    ${_gfx_config_out}/graphics_config.hpp
    ${_gfx_config_out}/opengl_config.hpp
    ${_gfx_config_out}/vulkan_config.hpp
    ${_gfx_config_out}/metal_config.hpp
)
erhe_codegen_source_settings(${_gfx_config_hpps})
target_sources(${_target} PRIVATE ${_gfx_config_hpps})
source_group("codegen generated" FILES ${_gfx_config_hpps})

# The generated config headers live in the binary directory; device.cpp, the
# backend Device_impl headers and the consumers' serialization sources include
# them.
target_include_directories(${_target} PUBLIC ${CMAKE_CURRENT_BINARY_DIR})

target_link_libraries(${_target}
    PUBLIC
        ${_interface_target}
        erhe::profile
        erhe::window
    PRIVATE
        etl::etl
        erhe::file
        erhe::hash
        erhe::log
        erhe::time
        erhe::utility
        erhe::verify
)

if (${ERHE_BUILD_TESTS} STREQUAL "ON")
    add_subdirectory(test)
endif ()

erhe_target_settings(${_target} "erhe")
