set(_target "erhe_scene_renderer")
add_library(${_target})
add_library(erhe::scene_renderer ALIAS ${_target})
erhe_target_sources_grouped(
    ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
    erhe_scene_renderer/camera_buffer.cpp
    erhe_scene_renderer/camera_buffer.hpp
    erhe_scene_renderer/content_wide_line_interface.cpp
    erhe_scene_renderer/content_wide_line_interface.hpp
    erhe_scene_renderer/content_wide_line_ribbon_renderer.cpp
    erhe_scene_renderer/content_wide_line_feed.hpp
    erhe_scene_renderer/content_wide_line_renderer.cpp
    erhe_scene_renderer/content_wide_line_renderer.hpp
    erhe_scene_renderer/content_wide_line_view_writer.hpp
    erhe_scene_renderer/cube_instance_buffer.cpp
    erhe_scene_renderer/cube_instance_buffer.hpp
    erhe_scene_renderer/cube_renderer.cpp
    erhe_scene_renderer/cube_renderer.hpp
    erhe_scene_renderer/cull_frame_registry.cpp
    erhe_scene_renderer/cull_frame_registry.hpp
    erhe_scene_renderer/draw_indirect_buffer.cpp
    erhe_scene_renderer/draw_indirect_buffer.hpp
    erhe_scene_renderer/forward_renderer.cpp
    erhe_scene_renderer/forward_renderer.hpp
    erhe_scene_renderer/gpu_cull_classifier.cpp
    erhe_scene_renderer/gpu_cull_classifier.hpp
    erhe_scene_renderer/glyph_buffer.cpp
    erhe_scene_renderer/glyph_buffer.hpp
    erhe_scene_renderer/joint_buffer.cpp
    erhe_scene_renderer/joint_buffer.hpp
    erhe_scene_renderer/joint_poses.cpp
    erhe_scene_renderer/joint_poses.hpp
    erhe_scene_renderer/light_buffer.cpp
    erhe_scene_renderer/light_buffer.hpp
    erhe_scene_renderer/light_cluster.cpp
    erhe_scene_renderer/light_cluster.hpp
    erhe_scene_renderer/light_cluster_gpu_binner.cpp
    erhe_scene_renderer/light_cluster_gpu_binner.hpp
    erhe_scene_renderer/light_set.cpp
    erhe_scene_renderer/light_set.hpp
    erhe_scene_renderer/material_buffer.cpp
    erhe_scene_renderer/material_buffer.hpp
    erhe_scene_renderer/material_set.cpp
    erhe_scene_renderer/material_set.hpp
    erhe_scene_renderer/mesh_memory.cpp
    erhe_scene_renderer/mesh_memory.hpp
    erhe_scene_renderer/overdraw_counter.cpp
    erhe_scene_renderer/overdraw_counter.hpp
    erhe_scene_renderer/buffer_pool.hpp
    erhe_scene_renderer/buffer_pool.cpp
    erhe_scene_renderer/published_vector.hpp
    erhe_scene_renderer/primitive_buffer.cpp
    erhe_scene_renderer/primitive_buffer.hpp
    erhe_scene_renderer/render_bucket_snapshot.cpp
    erhe_scene_renderer/render_pipeline_batch.cpp
    erhe_scene_renderer/render_pipeline_batch.hpp
    erhe_scene_renderer/render_bucket_snapshot.hpp
    erhe_scene_renderer/scene_pass_resources.cpp
    erhe_scene_renderer/scene_pass_resources.hpp
    erhe_scene_renderer/program_interface.cpp
    erhe_scene_renderer/program_interface.hpp
    erhe_scene_renderer/pvs_disocclusion.cpp
    erhe_scene_renderer/pvs_disocclusion.hpp
    erhe_scene_renderer/pvs_disocclusion_pipelines.cpp
    erhe_scene_renderer/pvs_disocclusion_pipelines.hpp
    erhe_scene_renderer/pvs_layers.cpp
    erhe_scene_renderer/pvs_layers.hpp
    erhe_scene_renderer/scene_renderer_log.cpp
    erhe_scene_renderer/scene_renderer_log.hpp
    erhe_scene_renderer/sdf_raymarch_interface.cpp
    erhe_scene_renderer/sdf_raymarch_interface.hpp
    erhe_scene_renderer/shader_key.cpp
    erhe_scene_renderer/shader_key.hpp
    erhe_scene_renderer/shader_variant_build.cpp
    erhe_scene_renderer/shader_variant_cache.cpp
    erhe_scene_renderer/shader_variant_cache.hpp
    erhe_scene_renderer/shader_variant_queue.cpp
    erhe_scene_renderer/shader_variant_queue.hpp
    erhe_scene_renderer/shader_variant_resolution.hpp
    erhe_scene_renderer/startup_builds.cpp
    erhe_scene_renderer/startup_builds.hpp
    erhe_scene_renderer/shadow_caster_class.cpp
    erhe_scene_renderer/shadow_caster_class.hpp
    erhe_scene_renderer/shadow_extra_casters.cpp
    erhe_scene_renderer/shadow_extra_casters.hpp
    erhe_scene_renderer/shadow_renderer.cpp
    erhe_scene_renderer/shadow_renderer.hpp
    erhe_scene_renderer/texel_renderer.cpp
    erhe_scene_renderer/texel_renderer.hpp
    erhe_scene_renderer/wind_spectrum.cpp
    erhe_scene_renderer/wind_spectrum.hpp

    erhe_scene_renderer/caster_extents_identity.hpp
    erhe_scene_renderer/cull_classification.hpp
    erhe_scene_renderer/cull_lanes.cpp
    erhe_scene_renderer/cull_lanes.hpp
    erhe_scene_renderer/draw_list_entry.cpp
    erhe_scene_renderer/draw_list_entry.hpp
    erhe_scene_renderer/draw_list_key.cpp
    erhe_scene_renderer/draw_list_key.hpp
    erhe_scene_renderer/draw_list_object.cpp
    erhe_scene_renderer/draw_list_object.hpp
    erhe_scene_renderer/draw_list_renderer.cpp
    erhe_scene_renderer/draw_list_renderer.hpp
    erhe_scene_renderer/draw_list_scene.cpp
    erhe_scene_renderer/draw_list_scene.hpp
    erhe_scene_renderer/draw_list_scene_gpu_cull.cpp
    erhe_scene_renderer/draw_list_scene_pvs_streaming.cpp
    erhe_scene_renderer/draw_list.cpp
    erhe_scene_renderer/draw_list.hpp
    erhe_scene_renderer/pvs_gpu_database.cpp
    erhe_scene_renderer/pvs_gpu_database.hpp
    erhe_scene_renderer/pvs_page_streamer.cpp
    erhe_scene_renderer/pvs_page_streamer.hpp
    erhe_scene_renderer/pvs_residency.cpp
    erhe_scene_renderer/pvs_residency.hpp
)
target_link_libraries(
    ${_target}
    PUBLIC
        erhe::codegen
        erhe::dataformat
        erhe::graphics
        erhe::math
        erhe::primitive
        erhe::renderer
        erhe::scene
        erhe::ui
        erhe::profile
        erhe::utility
        erhe::task
    PRIVATE
        erhe::file
        erhe::log
)

# Primitive_color_source enum codegen
set(_scene_renderer_defs "${CMAKE_CURRENT_SOURCE_DIR}/definitions")
set(_scene_renderer_gen  "${CMAKE_CURRENT_BINARY_DIR}/erhe_scene_renderer/generated")

# OUTPUTS: see erhe_codegen_generate.cmake - declaring the generated files as
# custom-command outputs makes ninja recompile dependents in the same build.
set(_scene_renderer_generated
    ${_scene_renderer_gen}/primitive_color_source.hpp
    ${_scene_renderer_gen}/primitive_color_source.cpp
    ${_scene_renderer_gen}/mesh_memory_config.hpp
    ${_scene_renderer_gen}/mesh_memory_config_serialization.hpp
    ${_scene_renderer_gen}/mesh_memory_config.cpp
)
erhe_codegen_generate(
    TARGET          ${_target}
    DEFINITIONS_DIR "${_scene_renderer_defs}"
    OUTPUT_DIR      "${_scene_renderer_gen}"
    OUTPUTS         ${_scene_renderer_generated}
)

# Only the enum header -- serialize/deserialize .cpp compiles in the editor
erhe_codegen_source_settings(${_scene_renderer_gen}/primitive_color_source.hpp)
target_sources(${_target} PRIVATE ${_scene_renderer_gen}/primitive_color_source.hpp)
source_group("codegen generated" FILES ${_scene_renderer_gen}/primitive_color_source.hpp)

# Mesh_memory_config struct -- header only here, serialization .cpp compiles in the editor
erhe_codegen_source_settings(${_scene_renderer_gen}/mesh_memory_config.hpp)
target_sources(${_target} PRIVATE ${_scene_renderer_gen}/mesh_memory_config.hpp)
source_group("codegen generated" FILES ${_scene_renderer_gen}/mesh_memory_config.hpp)

target_include_directories(${_target} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_BINARY_DIR})

erhe_target_settings(${_target} "erhe")

# The culling lanes (the masks and the level of detail selection of
# doc/plans/lod_gpu_selection.md section 2) are the ones
# res/shaders/cull_classify.comp evaluates with every intermediate precise,
# the light binner's fp32 tests those of res/shaders/light_cluster_bin.comp
# (doc/plans/clustered_lights.md C4), and the PVS cone rectangles those of
# res/shaders/erhe_pvs_disocclusion.glsl (doc/plans/pvs.md "Bake" 5): no
# multiply-add may be fused, so the CPU and GPU results agree bit for bit.
# Clang fuses by default (-ffp-contract=on, also clang-cl under /fp:precise)
# and GCC too (-ffp-contract=fast); MSVC cl does not without /fp:contract.
if (CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    if (CMAKE_CXX_SIMULATE_ID STREQUAL "MSVC")
        set(_erhe_no_fp_contract "/clang:-ffp-contract=off")
    else ()
        set(_erhe_no_fp_contract "-ffp-contract=off")
    endif ()
    set_source_files_properties(
        erhe_scene_renderer/cull_lanes.cpp
        erhe_scene_renderer/light_cluster.cpp
        erhe_scene_renderer/pvs_disocclusion.cpp
        PROPERTIES COMPILE_OPTIONS "${_erhe_no_fp_contract}"
    )
endif ()

if (${ERHE_BUILD_TESTS} STREQUAL "ON")
    add_subdirectory(test)
endif ()
