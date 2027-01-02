message(STATUS "Configuring executable 'editor'.")

set(_target "editor")
if (ERHE_TARGET_OS_ANDROID)
    # SDL3's Java shim dlopen()s a shared library named "main" (see
    # android.app.lib_name in AndroidManifest.xml). Compile the editor as
    # libmain.so on Android.
    add_library(${_target} SHARED)
    set_target_properties(${_target} PROPERTIES OUTPUT_NAME "main")
    target_link_libraries(${_target} PRIVATE log android)
else ()
    add_executable(${_target})
endif ()

erhe_target_sources_grouped(
    ${_target} TREE "${PROJECT_SOURCE_DIR}" FILES

    config/editor/commands.json
    config/editor/commands_cuboctahedron.json
    config/editor/commands_default_scene.json
    config/editor/default_layout.json
    config/editor/desktop_windows.json
    config/editor/editor_settings.json
    config/editor/erhe_graphics.json
    config/editor/graphics_presets.json
    config/editor/logging.json
    config/editor/mcp_tools.json
    config/editor/mesh_memory.json
    config/editor/openxr_commands_default_scene.json
    config/editor/openxr_windows.json
    config/editor/renderer.json
    config/editor/text_renderer.json

    res/editor/shaders/ddgi_blend.comp
    res/editor/shaders/ddgi_trace.comp
    res/editor/shaders/ddgi_relocate.comp
    res/editor/shaders/ddgi_sample.comp
    res/editor/shaders/ddgi_reference.comp
    res/editor/shaders/erhe_ddgi_border.glsl
    res/editor/shaders/erhe_ddgi_ray.glsl
    res/editor/shaders/rc_merge.comp
    res/editor/shaders/rc_preview.comp
    res/editor/shaders/rc_reduce.comp
    res/editor/shaders/rc_trace.comp
    res/editor/shaders/rc_visibility.comp
    res/editor/shaders/brdf_slice.frag
    res/editor/shaders/brdf_slice.vert
    res/editor/shaders/brush.frag
    res/editor/shaders/brush.vert
    res/editor/shaders/compose.frag
    res/editor/shaders/depth_to_color.frag
    res/editor/shaders/depth_to_color.vert
    res/editor/shaders/downsample.frag
    res/editor/shaders/downsample_lowpass.frag
    res/editor/shaders/downsample_x.frag
    res/editor/shaders/downsample_y.frag
    res/editor/shaders/post_processing.vert
    res/editor/shaders/shadow_debug.frag
    res/editor/shaders/shadow_debug.vert
    res/editor/shaders/sky.frag
    res/editor/shaders/sky.vert
    res/editor/shaders/grid.frag
    res/editor/shaders/grid.vert
    res/editor/shaders/tool.frag
    res/editor/shaders/tool.vert
    res/editor/shaders/upsample.frag

    res/shaders/compute_before_line.comp
    res/shaders/content_line_ribbon.vert
    res/shaders/edge_lines.frag
    res/shaders/edge_lines.vert
    res/shaders/erhe_bxdf.glsl
    res/shaders/erhe_ddgi.glsl
    res/shaders/erhe_ddgi_tiles.glsl
    res/shaders/erhe_camera_view.glsl
    res/shaders/erhe_clip_quads.glsl
    res/shaders/erhe_ggx.glsl
    res/shaders/erhe_light.glsl
    res/shaders/erhe_light_cluster.glsl
    res/shaders/light_cluster_bin.comp
    res/shaders/erhe_math.glsl
    res/shaders/erhe_ray_hit.glsl
    res/shaders/erhe_srgb.glsl
    res/shaders/erhe_texture.glsl
    res/shaders/erhe_tonemap.glsl
    #res/shaders/error.frag
    #res/shaders/error.vert
    res/shaders/line_after_compute.frag
    res/shaders/line_after_compute.vert
    res/shaders/content_line_after_compute.frag
    res/shaders/standard.frag
    res/shaders/standard.vert
    res/shaders/text.frag
    res/shaders/text.vert
    res/shaders/textured.frag
    res/shaders/textured.vert
)

erhe_target_sources_grouped(
    ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
    animation/animation_keying.cpp
    animation/animation_keying.hpp
    animation/animation_window.cpp
    animation/animation_window.hpp
    animation/key_mark_cache.cpp
    animation/key_mark_cache.hpp
    animation/playback_time.cpp
    animation/playback_time.hpp
    animation/frame_time.cpp
    animation/frame_time.hpp
    animation/snapping.hpp
    animation/time_axis.cpp
    animation/time_axis.hpp
    animation/time_axis_draw.cpp
    animation/pose_adoption.cpp
    animation/pose_adoption.hpp
    animation/scene_animation.cpp
    animation/scene_animation.hpp
    animation/timeline_drag.cpp
    animation/timeline_drag.hpp
    animation/timeline_window.cpp
    animation/timeline_window.hpp
    animation/transport_controls.cpp
    animation/transport_controls.hpp
    ai_driver.cpp
    ai_driver.hpp
    app_context.cpp
    app_context.hpp
    benchmark_driver.cpp
    benchmark_driver.hpp
    crash_handler.cpp
    crash_handler.hpp
    app_message.hpp
    app_message_bus.cpp
    app_message_bus.hpp
    app_rendering.cpp
    app_rendering.hpp
    app_scenes.cpp
    app_scenes.hpp
    app_settings.cpp
    app_settings.hpp
    app_windows.cpp
    app_windows.hpp
    asset_browser/asset_browser.cpp
    asset_browser/asset_browser.hpp
    assets/asset_archive.cpp
    assets/asset_archive.hpp
    assets/asset_download.cpp
    assets/asset_download.hpp
    assets/asset_fetch.cpp
    assets/asset_fetch.hpp
    assets/asset_key.cpp
    assets/asset_key.hpp
    assets/asset_load_task.cpp
    assets/asset_load_task.hpp
    assets/asset_load_tick_context.cpp
    assets/asset_load_tick_context.hpp
    assets/asset_manager.cpp
    assets/asset_manager.hpp
    assets/pending_item_removals.cpp
    assets/pending_item_removals.hpp
    assets/asset_paths.cpp
    assets/asset_paths.hpp
    assets/asset_reference.cpp
    assets/asset_reference.hpp
    assets/asset_reference_config.cpp
    assets/asset_reference_config.hpp
    assets/asset_workflow.cpp
    assets/asset_workflow.hpp
    assets/derived_data_cache.cpp
    assets/derived_data_cache.hpp
    assets/editor_asset.cpp
    assets/editor_asset.hpp
    assets/item_keys.cpp
    assets/item_keys.hpp
    assets/local_mesh_items.cpp
    assets/local_mesh_items.hpp
    assets/editor_asset_load.cpp
    assets/editor_asset_load.hpp
    assets/scene_export.cpp
    assets/scene_export.hpp
    assets/graph_program_item.cpp
    assets/graph_program_item.hpp
    assets/prepared_asset.cpp
    assets/prepared_asset.hpp
    assets/prepared_keys.cpp
    assets/prepared_keys.hpp
    assets/prepared_status.cpp
    assets/prepared_status.hpp
    assets/load_memory_budget.cpp
    assets/load_memory_budget.hpp
    assets/gltf_load_task.cpp
    assets/gltf_load_task.hpp
    brushes/brush.cpp
    brushes/brush.hpp
    brushes/brush_geometry_queue.cpp
    brushes/brush_geometry_queue.hpp
    brushes/brush_geometry_slot.cpp
    brushes/brush_geometry_slot.hpp
    brushes/brush_thumbnail.cpp
    brushes/brush_thumbnail.hpp
    brushes/brush_placement.cpp
    brushes/brush_placement.hpp
    brushes/brush_tool.cpp
    brushes/brush_tool.hpp
    brushes/reference_frame.cpp
    brushes/reference_frame.hpp
    CMakeLists.txt
    content_library/brdf_slice.cpp
    content_library/brdf_slice.hpp
    content_library/content_library.cpp
    content_library/content_library.hpp
    content_library/material_library.cpp
    content_library/material_library.hpp
    content_library/style.cpp
    content_library/style.hpp
    create/create.cpp
    create/create.hpp
    create/create_box.cpp
    create/create_box.hpp
    create/create_capsule.cpp
    create/create_capsule.hpp
    create/create_cone.cpp
    create/create_cone.hpp
    create/create_preview_settings.hpp
    create/create_shape.cpp
    create/create_shape.hpp
    create/create_torus.cpp
    create/create_torus.hpp
    create/create_uv_sphere.cpp
    create/create_uv_sphere.hpp
    developer/clipboard_window.cpp
    developer/clipboard_window.hpp
    developer/commands_window.cpp
    developer/commands_window.hpp
    developer/composer_window.cpp
    developer/composer_window.hpp
    developer/ddgi_window.cpp
    developer/ddgi_window.hpp
    developer/nsight_graphics.cpp
    developer/nsight_graphics.hpp
    developer/radiance_cascades_window.cpp
    developer/radiance_cascades_window.hpp
    developer/depth_visualization_window.cpp
    developer/depth_visualization_window.hpp
    developer/icon_browser.cpp
    developer/icon_browser.hpp
    developer/layers_window.cpp
    developer/layers_window.hpp
    developer/post_processing_window.cpp
    developer/post_processing_window.hpp
    developer/ray_trace_window.cpp
    developer/ray_trace_window.hpp
    developer/rendergraph_window.cpp
    developer/rendergraph_window.hpp
    developer/selection_window.cpp
    developer/selection_window.hpp
    developer/tool_properties_window.cpp
    developer/tool_properties_window.hpp
    editor.cpp
    editor_item_bits.cpp
    editor_item_bits.hpp
    editor.hpp
    editor_default_layout.cpp
    editor_default_layout.hpp
    editor_log.cpp
    editor_log.hpp
    render_thread.cpp
    render_thread.hpp
    editor_settings_store.cpp
    editor_settings_store.hpp
    experiments/gradient_editor.cpp
    experiments/gradient_editor.hpp
    experiments/network_window.cpp
    experiments/network_window.hpp
    experiments/sheet_window.cpp
    experiments/sheet_window.hpp
    background_apply_meter.cpp
    background_apply_meter.hpp
    background_work.hpp
    executor_status.cpp
    executor_status.hpp
    frame_tick_history.cpp
    frame_tick_history.hpp
    thread_pools.cpp
    thread_pools.hpp
    GenerateIconFontCppHeaders.py
    init_status_display.cpp
    init_status_display.hpp
    input_bindings_store.cpp
    input_bindings_store.hpp
    game/bot_driver.cpp
    game/bot_driver.hpp
    game/bot_types.hpp
    game/character_controller.cpp
    game/character_controller.hpp
    game/character_debug_shape.hpp
    game/character_driver.hpp
    game/character_input.hpp
    game/character_navigation_defaults.cpp
    game/character_navigation_defaults.hpp
    game/character_properties.cpp
    game/character_properties.hpp
    game/character_settings.hpp
    game/character_state.hpp
    game/follow_camera.cpp
    game/follow_camera.hpp
    game/game.cpp
    game/game.hpp
    game/game_play.cpp
    game/game_play.hpp
    game/pickup_properties.cpp
    game/pickup_properties.hpp
    game/player_driver.cpp
    game/player_driver.hpp
    game/scene_characters.cpp
    game/scene_characters.hpp
    game/scripted_driver.cpp
    game/scripted_driver.hpp
    geometry_graph/geometry_embedded_group.cpp
    geometry_graph/geometry_embedded_group.hpp
    geometry_graph/geometry_graph.cpp
    geometry_graph/geometry_graph.hpp
    geometry_graph/material_reference_parameter.cpp
    geometry_graph/material_reference_parameter.hpp
    geometry_graph/geometry_graph_mesh.cpp
    geometry_graph/geometry_graph_mesh.hpp
    geometry_graph/geometry_graph_mesh_system.cpp
    geometry_graph/geometry_graph_mesh_system.hpp
    geometry_graph/geometry_graph_residency.cpp
    geometry_graph/geometry_graph_residency.hpp
    geometry_graph/mesh_reports.cpp
    geometry_graph/mesh_reports.hpp
    geometry_graph/preview_highlight.cpp
    geometry_graph/preview_highlight.hpp
    geometry_graph/render_geometries.cpp
    geometry_graph/render_geometries.hpp
    geometry_graph/selection_input.cpp
    geometry_graph/selection_input.hpp
    geometry_graph/geometry_graph_level.cpp
    geometry_graph/geometry_graph_level.hpp
    geometry_graph/geometry_group_edit.cpp
    geometry_graph/geometry_group_edit.hpp
    geometry_graph/geometry_group_file.cpp
    geometry_graph/geometry_group_file.hpp
    geometry_graph/geometry_group_parameter.cpp
    geometry_graph/geometry_group_parameter.hpp
    geometry_graph/geometry_node_grouping.cpp
    geometry_graph/geometry_node_grouping.hpp
    geometry_graph/geometry_graph_services.cpp
    geometry_graph/geometry_graph_services.hpp
    geometry_graph/geometry_graph_snapshot.cpp
    geometry_graph/geometry_graph_snapshot.hpp
    geometry_graph/geometry_graph_timing.cpp
    geometry_graph/geometry_graph_timing.hpp
    geometry_graph/graph_mesh.cpp
    geometry_graph/graph_mesh.hpp
    geometry_graph/graph_mesh_bake_item.cpp
    geometry_graph/graph_mesh_bake_item.hpp
    geometry_graph/graph_mesh_serialization.cpp
    geometry_graph/graph_mesh_serialization.hpp
    geometry_graph/geometry_graph_node.cpp
    geometry_graph/geometry_graph_node.hpp
    geometry_graph/geometry_graph_node_factory.cpp
    geometry_graph/geometry_graph_node_factory.hpp
    geometry_graph/geometry_graph_owner.hpp
    geometry_graph/geometry_graph_operations.cpp
    geometry_graph/geometry_graph_operations.hpp
    geometry_graph/geometry_graph_window.cpp
    geometry_graph/geometry_graph_window.hpp
    geometry_graph/geometry_payload.cpp
    geometry_graph/geometry_payload.hpp
    geometry_graph/nodes/block_part_node.cpp
    geometry_graph/nodes/block_part_node.hpp
    geometry_graph/nodes/selection_consumer_node.cpp
    geometry_graph/nodes/selection_consumer_node.hpp
    geometry_graph/nodes/selection_nodes.cpp
    geometry_graph/nodes/selection_nodes.hpp
    geometry_graph/decimate_mesh.cpp
    geometry_graph/decimate_mesh.hpp
    geometry_graph/nodes/modifier_nodes.cpp
    geometry_graph/nodes/modifier_nodes.hpp
    geometry_graph/nodes/selection_consumer_nodes.cpp
    geometry_graph/nodes/selection_consumer_nodes.hpp
    geometry_graph/nodes/tag_faces_node.cpp
    geometry_graph/nodes/tag_faces_node.hpp
    geometry_graph/nodes/boolean_node.cpp
    geometry_graph/nodes/boolean_node.hpp
    geometry_graph/nodes/compare_node.cpp
    geometry_graph/nodes/compare_node.hpp
    geometry_graph/nodes/conway_node.cpp
    geometry_graph/nodes/conway_node.hpp
    geometry_graph/nodes/curve_outline_node.cpp
    geometry_graph/nodes/curve_outline_node.hpp
    geometry_graph/nodes/expression_node.cpp
    geometry_graph/nodes/expression_node.hpp
    geometry_graph/nodes/extrusion_node.cpp
    geometry_graph/nodes/extrusion_node.hpp
    geometry_graph/nodes/for_each_index_node.cpp
    geometry_graph/nodes/for_each_index_node.hpp
    geometry_graph/nodes/formula_inputs.cpp
    geometry_graph/nodes/formula_inputs.hpp
    geometry_graph/nodes/faces_nodes.cpp
    geometry_graph/nodes/faces_nodes.hpp
    geometry_graph/nodes/formula_points_node.cpp
    geometry_graph/nodes/formula_points_node.hpp
    geometry_graph/nodes/formula_profile_node.cpp
    geometry_graph/nodes/formula_profile_node.hpp
    geometry_graph/nodes/formula_rows_node.cpp
    geometry_graph/nodes/formula_rows_node.hpp
    geometry_graph/nodes/formulas_node.cpp
    geometry_graph/nodes/formulas_node.hpp
    geometry_graph/nodes/frame_node.cpp
    geometry_graph/nodes/frame_node.hpp
    geometry_graph/nodes/geometry_output_node.cpp
    geometry_graph/nodes/geometry_output_node.hpp
    geometry_graph/nodes/geometry_source_nodes.cpp
    geometry_graph/nodes/geometry_source_nodes.hpp
    geometry_graph/nodes/geometry_part_nodes.cpp
    geometry_graph/nodes/geometry_part_nodes.hpp
    geometry_graph/nodes/geometry_unary_operation_node.cpp
    geometry_graph/nodes/geometry_unary_operation_node.hpp
    geometry_graph/nodes/group_nodes.cpp
    geometry_graph/nodes/group_nodes.hpp
    geometry_graph/nodes/group_value.cpp
    geometry_graph/nodes/group_value.hpp
    geometry_graph/nodes/instance_nodes.cpp
    geometry_graph/nodes/instance_nodes.hpp
    geometry_graph/nodes/join_geometry_node.cpp
    geometry_graph/nodes/join_geometry_node.hpp
    geometry_graph/nodes/lattice_node.cpp
    geometry_graph/nodes/lattice_node.hpp
    geometry_graph/nodes/material_node.cpp
    geometry_graph/nodes/material_node.hpp
    geometry_graph/nodes/lathe_nodes.cpp
    geometry_graph/nodes/lathe_nodes.hpp
    geometry_graph/nodes/leaf_arc_nodes.cpp
    geometry_graph/nodes/leaf_arc_nodes.hpp
    geometry_graph/nodes/loft_nodes.cpp
    geometry_graph/nodes/loft_nodes.hpp
    geometry_graph/nodes/outline_pieces.cpp
    geometry_graph/nodes/outline_pieces.hpp
    geometry_graph/nodes/math_node.cpp
    geometry_graph/nodes/math_node.hpp
    geometry_graph/nodes/mesh_count.cpp
    geometry_graph/nodes/mesh_count.hpp
    geometry_graph/nodes/mesh_box_node.cpp
    geometry_graph/nodes/mesh_box_node.hpp
    geometry_graph/nodes/mesh_cone_node.cpp
    geometry_graph/nodes/mesh_cone_node.hpp
    geometry_graph/nodes/mesh_disc_node.cpp
    geometry_graph/nodes/mesh_disc_node.hpp
    geometry_graph/nodes/mesh_measure_nodes.cpp
    geometry_graph/nodes/mesh_measure_nodes.hpp
    geometry_graph/nodes/mesh_sphere_node.cpp
    geometry_graph/nodes/mesh_sphere_node.hpp
    geometry_graph/nodes/mesh_torus_node.cpp
    geometry_graph/nodes/mesh_torus_node.hpp
    geometry_graph/nodes/nature_nodes.cpp
    geometry_graph/nodes/nature_nodes.hpp
    geometry_graph/nodes/part_nodes.cpp
    geometry_graph/nodes/part_nodes.hpp
    geometry_graph/nodes/passthrough_node.cpp
    geometry_graph/nodes/passthrough_node.hpp
    geometry_graph/nodes/point_at_node.cpp
    geometry_graph/nodes/point_at_node.hpp
    geometry_graph/nodes/random_node.cpp
    geometry_graph/nodes/random_node.hpp
    geometry_graph/nodes/region_from_curve_node.cpp
    geometry_graph/nodes/region_from_curve_node.hpp
    geometry_graph/nodes/region_nodes.cpp
    geometry_graph/nodes/region_nodes.hpp
    geometry_graph/nodes/region_outline.hpp
    geometry_graph/nodes/region_solid_nodes.cpp
    geometry_graph/nodes/region_solid_nodes.hpp
    geometry_graph/nodes/sdf_curve_profile_node.cpp
    geometry_graph/nodes/sdf_curve_profile_node.hpp
    geometry_graph/nodes/sdf_function_node.cpp
    geometry_graph/nodes/sdf_function_node.hpp
    geometry_graph/nodes/sdf_function_output_node.cpp
    geometry_graph/nodes/sdf_function_output_node.hpp
    geometry_graph/nodes/sdf_raymarch_node.cpp
    geometry_graph/nodes/sdf_raymarch_node.hpp
    geometry_graph/nodes/shape_member_nodes.cpp
    geometry_graph/nodes/shape_member_nodes.hpp
    geometry_graph/nodes/shape_output_node.cpp
    geometry_graph/nodes/shape_output_node.hpp
    geometry_graph/nodes/shape_rows.hpp
    geometry_graph/nodes/shape_run_nodes.cpp
    geometry_graph/nodes/shape_run_nodes.hpp
    geometry_graph/nodes/shown_text_node.cpp
    geometry_graph/nodes/shown_text_node.hpp
    geometry_graph/nodes/subdivide_node.cpp
    geometry_graph/nodes/subdivide_node.hpp
    geometry_graph/nodes/switch_node.cpp
    geometry_graph/nodes/switch_node.hpp
    geometry_graph/nodes/terrain_nodes.cpp
    geometry_graph/nodes/terrain_nodes.hpp
    geometry_graph/nodes/transform_from_node.cpp
    geometry_graph/nodes/transform_from_node.hpp
    geometry_graph/nodes/transform_node.cpp
    geometry_graph/nodes/transform_node.hpp
    geometry_graph/nodes/value_nodes.cpp
    geometry_graph/nodes/value_nodes.hpp
    graph/add.cpp
    graph/add.hpp
    graph/constant.cpp
    graph/constant.hpp
    graph/divide.cpp
    graph/divide.hpp
    graph/graph_window.cpp
    graph/graph_window.hpp
    graph/load.cpp
    graph/load.hpp
    graph/multiply.cpp
    graph/multiply.hpp
    graph/node_properties.cpp
    graph/node_properties.hpp
    graph/passthrough.cpp
    graph/passthrough.hpp
    graph/payload.cpp
    graph/payload.hpp
    graph/shader_graph.cpp
    graph/shader_graph.hpp
    graph/shader_graph_node.cpp
    graph/shader_graph_node.hpp
    graph/store.cpp
    graph/store.hpp
    graph/subtract.cpp
    graph/subtract.hpp
    graph_editor/embedded_group.cpp
    graph_editor/embedded_group.hpp
    graph_editor/graph_asset.hpp
    graph_editor/graph_clipboard.hpp
    graph_editor/graph_editor_node.cpp
    graph_editor/graph_editor_node.hpp
    graph_editor/graph_editor_palette_window.cpp
    graph_editor/graph_editor_palette_window.hpp
    graph_editor/graph_editor_widgets.cpp
    graph_editor/graph_editor_widgets.hpp
    graph_editor/graph_editor_window_base.cpp
    graph_editor/graph_editor_window_base.hpp
    graph_editor/graph_link_routing.hpp
    graph_editor/graph_node_drag_payload.hpp
    graph_editor/graph_node_property_bridge.hpp
    graph_editor/graph_layout_operation.cpp
    graph_editor/graph_layout_operation.hpp
    graph_editor/graph_operations.hpp
    graph_editor/graph_pin_filter.cpp
    graph_editor/graph_pin_filter.hpp
    graph_editor/graph_serialization.hpp
    graph_editor/group_boundary.cpp
    graph_editor/group_boundary.hpp
    graph_editor/json_number.hpp
    graph_editor/node_edge.hpp
    graph_editor/preview_texture_size.cpp
    graph_editor/preview_texture_size.hpp
    graphics/gradients.cpp
    graphics/gradients.hpp
    graphics/icon_set.cpp
    graphics/icon_set.hpp
    graphics/texture_file_decode.cpp
    graphics/texture_file_decode.hpp
    graphics/texture_file_loader.cpp
    graphics/texture_file_loader.hpp
    graphics/thumbnails.cpp
    graphics/thumbnails.hpp
    grid/grid.cpp
    grid/grid.hpp
    grid/grid_frame.hpp
    grid/grid_tool.cpp
    grid/grid_tool.hpp
    input_state.cpp
    input_state.hpp
    items.cpp
    items.hpp
    ImViewGuizmo.cpp
    ImViewGuizmo.h
    level/kit_check_text.cpp
    level/kit_check_text.hpp
    level/kit_connector.cpp
    level/kit_connector.hpp
    level/kit_connector_indicators.cpp
    level/kit_connector_indicators.hpp
    level/kit_connector_snap.cpp
    level/kit_connector_snap.hpp
    level/kit_item.cpp
    level/kit_item.hpp
    level/kit_item_payload.hpp
    level/kit_item_slot.cpp
    level/kit_item_slot.hpp
    level/kit_layout.cpp
    level/kit_layout_connectors.cpp
    level/kit_layout_connectors.hpp
    level/kit_layout.hpp
    level/kit_layout_editor.cpp
    level/kit_layout_editor.hpp
    level/kit_layout_indicators.cpp
    level/kit_layout_indicators.hpp
    level/kit_layout_outline.cpp
    level/kit_layout_outline.hpp
    level/kit_layout_region_tool.cpp
    level/kit_layout_region_tool.hpp
    level/kit_layout_values.cpp
    level/kit_layout_values.hpp
    level/kit_leaf.cpp
    level/kit_leaf.hpp
    level/kit_leaf_arc.cpp
    level/kit_leaf_arc.hpp
    level/kit_light.cpp
    level/kit_light.hpp
    level/kit_blocks.cpp
    level/kit_blocks.hpp
    level/kit_enum_name.hpp
    level/kit_field_reader.hpp
    level/kit_foliage.cpp
    level/kit_foliage.hpp
    level/kit_frame.cpp
    level/kit_frame.hpp
    level/kit_grid_solid.cpp
    level/kit_grid_solid.hpp
    level/kit_graph_shape.cpp
    level/kit_graph_shape.hpp
    level/kit_geometry.cpp
    level/kit_geometry.hpp
    level/kit_mesh_builder.cpp
    level/kit_mesh_builder.hpp
    level/kit_random.cpp
    level/kit_random.hpp
    level/kit_lattice.cpp
    level/kit_lattice.hpp
    level/kit_ring_wall.cpp
    level/kit_ring_wall.hpp
    level/kit_rock.cpp
    level/kit_rock.hpp
    level/kit_rock_face.cpp
    level/kit_rock_face.hpp
    level/kit_rock_shaft.cpp
    level/kit_rock_shaft.hpp
    level/kit_handle_kind.hpp
    level/kit_handle_drag_input.cpp
    level/kit_handle_drag_input.hpp
    level/kit_handle_readout.cpp
    level/kit_handle_readout.hpp
    level/kit_handle_view.cpp
    level/kit_handle_view.hpp
    level/kit_parameter_handle.cpp
    level/kit_parameter_handle.hpp
    level/kit_part_blocks.cpp
    level/kit_part_blocks.hpp
    level/kit_part_list.cpp
    level/kit_part_list.hpp
    level/kit_profile.hpp
    level/kit_region_blocks.cpp
    level/kit_region_blocks.hpp
    level/kit_region_section.cpp
    level/kit_region_section.hpp
    level/kit_piece_handle_drag.cpp
    level/kit_piece_handle_drag.hpp
    level/kit_piece_handle_tool.cpp
    level/kit_piece_handle_tool.hpp
    level/kit_parameter_rows.cpp
    level/kit_parameter_rows.hpp
    level/kit_piece.cpp
    level/kit_piece.hpp
    level/kit_piece_light.cpp
    level/kit_piece_light.hpp
    level/kit_piece_operation.cpp
    level/kit_piece_operation.hpp
    level/kit_replace.cpp
    level/kit_replace.hpp
    level/kit_shape.cpp
    level/kit_shape.hpp
    level/kit_shape_checks.cpp
    level/kit_shape_checks.hpp
    level/kit_shape_fields.cpp
    level/kit_shape_fields.hpp
    level/kit_shape_instances.cpp
    level/kit_shape_instances.hpp
    level/kit_shape_change.cpp
    level/kit_shape_change.hpp
    level/kit_shape_drag.cpp
    level/kit_shape_drag.hpp
    level/kit_shape_edits.cpp
    level/kit_shape_edits.hpp
    level/kit_shape_files.cpp
    level/kit_shape_files.hpp
    level/kit_shape_home.cpp
    level/kit_shape_home.hpp
    level/kit_shape_library.cpp
    level/kit_shape_library.hpp
    level/kit_shape_member.cpp
    level/kit_shape_member.hpp
    level/kit_shape_products.hpp
    level/kit_shapes.hpp
    level/kit_shapes_architecture.cpp
    level/kit_shapes_basic.cpp
    level/kit_shapes_build_13_16.cpp
    level/kit_shapes_build_17_20.cpp
    level/kit_shapes_build_21_24.cpp
    level/kit_shapes_extra_01_08.cpp
    level/kit_shapes_extra_09_16.cpp
    level/kit_shapes_extra_17_24.cpp
    level/kit_shapes_extra_25_32.cpp
    level/kit_shapes_extra_33_36.cpp
    level/kit_shapes_machine_01_08.cpp
    level/kit_shapes_machine_09_18.cpp
    level/kit_shapes_classical.cpp
    level/kit_shapes_japanese.cpp
    level/kit_shapes_medieval.cpp
    level/kit_shapes_nature.cpp
    level/kit_shapes_nature_plants.cpp
    level/kit_shapes_nature_terrain.cpp
    level/kit_shapes_nature_rocks.cpp
    level/kit_shapes_roof.cpp
    level/kit_surface_attachment.cpp
    level/kit_surface_attachment.hpp
    level/kit_thumbnails.cpp
    level/kit_thumbnails.hpp
    level/level_kit_create_menu.cpp
    level/level_kit_create_menu.hpp
    level/level_kit_window.cpp
    level/level_kit_window.hpp
    level/level_kits.cpp
    level/level_kits.hpp
    level/level_kits_attachment.cpp
    level/level_kits_layout.cpp
    level/level_kits_surface_attachment.cpp
    level/level_group.cpp
    level/level_group.hpp
    level/level_queries.cpp
    level/level_queries.hpp
    level/level_region.cpp
    level/level_region.hpp
    level/level_repeat.cpp
    level/level_repeat.hpp
    level/stairs_fit.cpp
    level/stairs_fit.hpp
    level/floor_polygon.cpp
    level/kit_standard_property.cpp
    level/kit_standard_property.hpp
    level/kit_connection_flow.cpp
    level/kit_connection_flow.hpp
    level/floor_polygon.hpp
    level/foliage_index.cpp
    level/foliage_index.hpp
    level/foliage_palette.cpp
    level/foliage_palette.hpp
    level/foliage_sampler.cpp
    level/foliage_sampler.hpp
    level/foliage_system.cpp
    level/foliage_system.hpp
    level/foliage_paint_tool.cpp
    level/foliage_paint_tool.hpp
    level/foliage_stroke.cpp
    level/foliage_stroke.hpp
    level/stairs_mesh.cpp
    level/stairs_mesh.hpp
    level/surface_base_frame.cpp
    level/surface_base_frame.hpp
    level/surface_options.cpp
    level/surface_options.hpp
    level/surface_settings_ui.cpp
    level/surface_settings_ui.hpp
    main.cpp
    mcp/mcp_auth_token.cpp
    mcp/mcp_auth_token.hpp
    mcp/mcp_http_server.cpp
    mcp/mcp_http_server.hpp
    mcp/mcp_server.cpp
    mcp/mcp_server.hpp
    mcp/mcp_server_animation.cpp
    mcp/mcp_server_assets.cpp
    mcp/mcp_server_file_io.cpp
    mcp/mcp_server_graphs.cpp
    mcp/mcp_server_input_bindings.cpp
    mcp/mcp_server_material.cpp
    mcp/mcp_server_properties.cpp
    mcp/mcp_server_pvs.cpp
    mcp/mcp_server_curves.cpp
    mcp/mcp_server_level.cpp
    mcp/mcp_server_lod.cpp
    mcp/mcp_server_mesh_components.cpp
    mcp/mcp_server_game.cpp
    mcp/mcp_server_navigation.cpp
    mcp/mcp_process_memory.cpp
    mcp/mcp_process_memory.hpp
    mcp/mcp_server_references.cpp
    mcp/mcp_server_rig.cpp
    mcp/mcp_server_sequence.cpp
    mcp/mcp_server_overdraw.cpp
    mcp/mcp_server_shader_cost.cpp
    mcp/mcp_server_shader_variants.cpp
    mcp/mcp_server_physics.cpp
    mcp/mcp_server_scene_action.cpp
    mcp/mcp_server_scene_query.cpp
    mcp/mcp_server_schematic_handles.cpp
    mcp/mcp_server_shared.cpp
    mcp/mcp_server_shared.hpp
    mcp/mcp_server_skinning.cpp
    mcp/mcp_server_terrain.cpp
    mcp/mcp_server_tool_list.cpp
    mcp/mcp_server_ui.cpp
    navigation/navigation_seeds.cpp
    navigation/navigation_seeds.hpp
    operations/amount_limit.cpp
    operations/amount_limit.hpp
    operations/animation_edit_operation.cpp
    operations/animation_edit_operation.hpp
    operations/async_raytrace_kickoff_operation.cpp
    operations/async_raytrace_kickoff_operation.hpp
    operations/center_transform.cpp
    operations/center_transform.hpp
    operations/compound_operation.cpp
    operations/compound_operation.hpp
    operations/kind_scope_operation.cpp
    operations/kind_scope_operation.hpp
    operations/library_attach_operation.cpp
    operations/library_attach_operation.hpp
    operations/geometry_operations.cpp
    operations/geometry_operations.hpp
    operations/normal_commands.cpp
    operations/normal_commands.hpp
    operations/normal_weld.cpp
    operations/normal_weld.hpp
    operations/operation.cpp
    operations/operation.hpp
    operations/import_gltf_operation.cpp
    operations/import_gltf_operation.hpp
    operations/item_insert_remove_operation.cpp
    operations/item_insert_remove_operation.hpp
    operations/item_parent_change_operation.cpp
    operations/item_parent_change_operation.hpp
    operations/item_reposition_in_parent_operation.cpp
    operations/item_reposition_in_parent_operation.hpp
    operations/material_change_operation.cpp
    operations/property_set_operation.cpp
    operations/property_set_operation.hpp
    operations/create_physics_body_operation.cpp
    operations/create_physics_body_operation.hpp
    operations/curve_set_operation.cpp
    operations/curve_set_operation.hpp
    operations/style_set_operation.cpp
    operations/style_set_operation.hpp
    operations/variant_select_operation.cpp
    operations/variant_select_operation.hpp
    operations/material_change_operation.hpp
    operations/mesh_material_assign_operation.cpp
    operations/mesh_material_assign_operation.hpp
    operations/scene_builder_floor_resources_operation.cpp
    operations/scene_builder_floor_resources_operation.hpp
    operations/scene_builder_viewport_resources_operation.cpp
    operations/scene_builder_viewport_resources_operation.hpp
    operations/scene_content_ready_operation.cpp
    operations/scene_content_ready_operation.hpp
    operations/merge_operation.cpp
    operations/merge_operation.hpp
    operations/merge_static_subtree_operation.cpp
    operations/merge_static_subtree_operation.hpp
    operations/corner_frame_edit.cpp
    operations/corner_frame_edit.hpp
    operations/mesh_primitive_swap.cpp
    operations/mesh_primitive_swap.hpp
    operations/mesh_operation.cpp
    operations/mesh_operation.hpp
    operations/move_mesh_vertices_operation.cpp
    operations/move_mesh_vertices_operation.hpp
    operations/paint_colors_operation.cpp
    operations/paint_colors_operation.hpp
    operations/paint_weights_operation.cpp
    operations/paint_weights_operation.hpp
    operations/separate_operation.cpp
    operations/separate_operation.hpp
    operations/sequence_edit_operation.cpp
    operations/sequence_edit_operation.hpp
    operations/sequence_edits.cpp
    operations/sequence_edits.hpp
    operations/sequence_live_edit.cpp
    operations/sequence_live_edit.hpp
    operations/flip_joint_operation.cpp
    operations/flip_joint_operation.hpp
    operations/exclusivity_refusal.cpp
    operations/exclusivity_refusal.hpp
    operations/exclusivity_resolution.cpp
    operations/exclusivity_resolution.hpp
    operations/fork_geometry_operation.cpp
    operations/fork_geometry_operation.hpp
    operations/item_set_flag_bits_operation.cpp
    operations/item_set_flag_bits_operation.hpp
    operations/lightmap_tile_overrides_operation.cpp
    operations/lightmap_tile_overrides_operation.hpp
    operations/scene_settings_edit.cpp
    operations/scene_settings_edit.hpp
    operations/scene_settings_operation.cpp
    operations/scene_settings_operation.hpp
    operations/node_transform_operation.cpp
    operations/node_transform_operation.hpp
    operations/pose_adoption_operation.cpp
    operations/pose_adoption_operation.hpp
    operations/play_gate_scope.cpp
    operations/play_gate_scope.hpp
    operations/operations_window.cpp
    operations/operations_window.hpp
    operations/follow_up.hpp
    operations/live_edit.cpp
    operations/live_edit.hpp
    operations/operation_group.cpp
    operations/operation_group.hpp
    operations/operation_record.cpp
    operations/operation_record.hpp
    operations/saved_point.cpp
    operations/saved_point.hpp
    operations/operation_stack_selection.cpp
    operations/operation_stack_selection.hpp
    operations/operation_stack.cpp
    operations/operation_stack.hpp
    operations/scene_open_operation.cpp
    operations/scene_open_operation.hpp
    operations/set_geometry_attribute_operation.cpp
    operations/set_geometry_attribute_operation.hpp
    operations/set_edge_sharpness_operation.cpp
    operations/set_edge_sharpness_operation.hpp
    parsers/geogram.cpp
    parsers/geogram.hpp
    parsers/gltf.cpp
    parsers/gltf.hpp
    parsers/gltf_extensions_export.cpp
    parsers/gltf_extensions_export.hpp
    parsers/gltf_extensions_import.cpp
    parsers/gltf_extensions_import.hpp
    parsers/gltf_extensions_names.hpp
    parsers/gltf_physics_import.cpp
    parsers/gltf_physics_import.hpp
    parsers/physics_export.cpp
    parsers/physics_export.hpp
    parsers/physics_import.cpp
    parsers/physics_import.hpp
    parsers/json_polyhedron.cpp
    parsers/json_polyhedron.hpp
    parsers/usd.cpp
    parsers/usd.hpp
    prefabs/instance_structure.cpp
    prefabs/instance_structure.hpp
    prefabs/prefab_library.cpp
    prefabs/prefab_library.hpp
    physics/collision_generator.hpp
    physics/physics_drag_constraint.cpp
    physics/physics_drag_constraint.hpp
    physics/physics_tool.cpp
    physics/physics_tool.hpp
    physics/physics_window.cpp
    physics/physics_window.hpp
    preview/brush_preview.cpp
    preview/brush_preview.hpp
    preview/material_preview.cpp
    preview/material_preview.hpp
    preview/preview_texture_pool.cpp
    preview/preview_texture_pool.hpp
    preview/scene_preview.cpp
    preview/scene_preview.hpp
    quad_view.cpp
    quad_view.hpp
    renderable.hpp
    renderers/composer.cpp
    renderers/composer.hpp
    renderers/composition_pass.cpp
    renderers/composition_pass.hpp
    renderers/id_renderer.cpp
    renderers/offline_compiler.cpp
    renderers/offline_compiler.hpp
    renderers/shader_analytics.cpp
    renderers/shader_analytics.hpp
    renderers/shader_variant_service.cpp
    renderers/shader_variant_service.hpp
    renderers/id_pass_prepared.hpp
    renderers/id_renderer.hpp
    renderers/material_set_factory.cpp
    renderers/material_set_factory.hpp
    renderers/prepared_frame_values.hpp
    renderers/prewarm.cpp
    renderers/prewarm.hpp
    renderers/programs.cpp
    renderers/programs.hpp
    renderers/pvs_bake_node.cpp
    renderers/pvs_bake_node.hpp
    renderers/pvs_baker.cpp
    renderers/pvs_baker.hpp
    renderers/render_context.cpp
    renderers/render_context.hpp
    renderers/lod_drawn_levels.cpp
    renderers/lod_drawn_levels.hpp
    renderers/render_frame_results.hpp
    renderers/content_draws.hpp
    renderers/render_settings.cpp
    renderers/render_settings.hpp
    renderers/render_settings_access.hpp
    renderers/render_style.cpp
    renderers/render_style.hpp
    renderers/render_texture_reference.cpp
    renderers/render_texture_reference.hpp
    renderers/lightmap_baker.cpp
    renderers/lightmap_baker.hpp
    renderers/lightmap_partitioner.cpp
    renderers/lightmap_partitioner.hpp
    renderers/lightmap_report.cpp
    renderers/lightmap_report.hpp
    renderers/lightmap_streamer.cpp
    renderers/lightmap_streamer.hpp
    renderers/lightmap_tile_io.cpp
    renderers/lightmap_tile_io.hpp
    renderers/ddgi_renderer.cpp
    renderers/ddgi_renderer.hpp
    renderers/content_bounds.cpp
    renderers/content_bounds.hpp
    renderers/indirect_diffuse.cpp
    renderers/indirect_diffuse.hpp
    renderers/indirect_light_change_tracker.cpp
    renderers/indirect_light_change_tracker.hpp
    renderers/indirect_light_changes.hpp
    renderers/probe_grid.cpp
    renderers/probe_grid.hpp
    renderers/radiance_cascades_layout.cpp
    renderers/radiance_cascades_layout.hpp
    renderers/radiance_cascades_renderer.cpp
    renderers/radiance_cascades_renderer.hpp
    renderers/ray_trace_renderer.cpp
    renderers/ray_trace_renderer.hpp
    renderers/ray_trace_scene.cpp
    renderers/ray_trace_scene.hpp
    renderers/scene_tlas.cpp
    renderers/scene_tlas.hpp
    renderers/sdf_raymarch_renderer.cpp
    renderers/sdf_raymarch_renderer.hpp
    renderers/sky_renderer.cpp
    renderers/sky_renderer.hpp
    renderers/trace_lights.cpp
    renderers/trace_lights.hpp
    renderers/viewport_config.cpp
    renderers/viewport_config.hpp
    rig/bone_bind.cpp
    rig/bone_bind.hpp
    rig/bone_commands.cpp
    rig/bone_commands.hpp
    rig/bone_connect.cpp
    rig/bone_connect.hpp
    rig/bone_hierarchy.cpp
    rig/bone_hierarchy.hpp
    rig/bone_mirror.cpp
    rig/bone_mirror.hpp
    rig/bone_naming.cpp
    rig/bone_naming.hpp
    rig/bone_pose.cpp
    rig/bone_pose.hpp
    rig/bone_roll.cpp
    rig/bone_roll.hpp
    rig/bone_structure.cpp
    rig/bone_structure.hpp
    rig/bone_tail.cpp
    rig/bone_tail.hpp
    rig/rig_system.cpp
    rig/rig_system.hpp
    rig/rigid_skin.cpp
    rig/rigid_skin.hpp
    rendergraph/overdraw_node.cpp
    rendergraph/overdraw_node.hpp
    rendergraph/overdraw_source.hpp
    rendergraph/post_processing.cpp
    rendergraph/post_processing.hpp
    rendergraph/shadow_render_node.cpp
    rendergraph/shadow_render_node.hpp
    rendergraph/viewport_overlay_node.cpp
    rendergraph/viewport_overlay_node.hpp
    manual.cpp
    manual.hpp
    mesh_rendertarget_view.cpp
    mesh_rendertarget_view.hpp
    rendertarget_imgui_host.cpp
    rendertarget_imgui_host.hpp
    rendertarget_mesh.cpp
    rendertarget_mesh.hpp
    rendertarget_view.hpp
    schematic/scene_schematic.cpp
    schematic/scene_schematic.hpp
    schematic/scene_schematic_edits.cpp
    schematic/schematic_accepted_values.hpp
    schematic/schematic_connections.cpp
    schematic/schematic_connections.hpp
    schematic/schematic_connector_rows.cpp
    schematic/schematic_connector_rows.hpp
    schematic/schematic_copied_links.cpp
    schematic/schematic_copied_links.hpp
    schematic/schematic_drive_operation.cpp
    schematic/schematic_drive_operation.hpp
    schematic/schematic_driver.cpp
    schematic/schematic_driver.hpp
    schematic/schematic_anchor_row.cpp
    schematic/schematic_anchor_row.hpp
    schematic/schematic_handle.hpp
    schematic/schematic_handle_nodes.cpp
    schematic/schematic_handle_nodes.hpp
    schematic/schematic_handle_tool.cpp
    schematic/schematic_handle_tool.hpp
    schematic/schematic_piece_node.cpp
    schematic/schematic_piece_node.hpp
    schematic/schematic_piece_rows.cpp
    schematic/schematic_piece_rows.hpp
    schematic/schematic_value_preview.cpp
    schematic/schematic_value_preview.hpp
    schematic/schematic_window.cpp
    schematic/schematic_window.hpp
    schematic/schematic_properties.cpp
    schematic/schematic_properties.hpp
    schematic/schematic_shown_system.cpp
    schematic/schematic_shown_system.hpp
    scene/child_prim_types.cpp
    scene/child_prim_types.hpp
    scene/camera_roll_monitor.cpp
    scene/camera_roll_monitor.hpp
    scene/collision_shape_from_mesh.cpp
    scene/collision_shape_from_mesh.hpp
    scene/four_view.cpp
    scene/four_view.hpp
    scene/frame_controller.cpp
    scene/frame_controller.hpp
    scene/headlamp.cpp
    scene/headlamp.hpp
    scene/ik_properties.cpp
    scene/ik_properties.hpp
    scene/draw_mode_properties.cpp
    scene/draw_mode_properties.hpp
    scene/draw_mode_cards.cpp
    scene/draw_mode_cards.hpp
    scene/draw_mode_renderer.cpp
    scene/draw_mode_renderer.hpp
    scene/draw_mode_system.cpp
    scene/draw_mode_system.hpp
    scene/joint.cpp
    scene/joint_system.cpp
    scene/joint.hpp
    scene/joint_system.hpp
    scene/node_physics.cpp
    scene/node_physics.hpp
    scene/node_physics_system.cpp
    scene/node_physics_system.hpp
    scene/node_raytrace.cpp
    scene/node_raytrace.hpp
    scene/node_raytrace_mask.hpp
    scene/rig_properties.cpp
    scene/rig_properties.hpp
    scene/make_mesh_config.hpp
    scene/scene_builder.cpp
    scene/scene_commit_queue.cpp
    scene/scene_commit_queue.hpp
    scene/scene_payload_release.cpp
    scene/scene_payload_release.hpp
    scene/scene_builder.hpp
    scene/scene_commands.cpp
    scene/scene_commands.hpp
    scene/analytic_hover_provider.hpp
    scene/animation_physics_exclusivity.cpp
    scene/animation_physics_exclusivity.hpp
    scene/draw_list_scene_dependencies.cpp
    scene/draw_list_scene_dependencies.hpp
    scene/hover_placement.cpp
    scene/hover_placement.hpp
    scene/item_lookup.cpp
    scene/item_lookup.hpp
    scene/scene_id_capture.cpp
    scene/scene_id_capture.hpp
    scene/scene_image_capture.cpp
    scene/scene_image_capture.hpp
    scene/scene_exclusivity.cpp
    scene/scene_exclusivity.hpp
    scene/scene_play.cpp
    scene/scene_play_controls.cpp
    scene/scene_play_controls.hpp
    scene/scene_play.hpp
    scene/scene_root.cpp
    scene/scene_root.hpp
    scene/scene_save_service.cpp
    scene/scene_save_service.hpp
    scene/job_cancel.hpp
    scene/scene_setting_properties.cpp
    scene/scene_setting_properties.hpp
    scene/scene_settings_defaults.cpp
    scene/static_mesh_set.cpp
    scene/static_mesh_set.hpp
    scene/world_space_bake.cpp
    scene/world_space_bake.hpp
    scene/mesh_form.hpp
    scene/world_space_form.cpp
    scene/world_space_form.hpp
    scene/world_space_validity.cpp
    scene/world_space_validity.hpp
    scene/scene_settings_defaults.hpp
    scene/variant_table.cpp
    scene/variant_table.hpp
    scene/scene_view.cpp
    scene/scene_view.hpp
    scene/shadow_fit_debug.cpp
    scene/shadow_fit_debug.hpp
    scene/viewport_render_state.hpp
    scene/viewport_scene_view.cpp
    scene/viewport_scene_view.hpp
    scene/viewport_scene_views.cpp
    scene/viewport_scene_views.hpp
    texture_graph/bake_compression.cpp
    texture_graph/bake_compression.hpp
    texture_graph/bake_encode_jobs.cpp
    texture_graph/bake_encode_jobs.hpp
    texture_graph/bake_key.cpp
    texture_graph/bake_key.hpp
    texture_graph/bake_schedule.cpp
    texture_graph/bake_profile.cpp
    texture_graph/bake_profile.hpp
    texture_graph/bake_run.cpp
    texture_graph/bake_run.hpp
    texture_graph/bake_schedule.hpp
    texture_graph/block_family.cpp
    texture_graph/block_family.hpp
    texture_graph/bake_key_builder.cpp
    texture_graph/bake_key_builder.hpp
    texture_graph/graph_attribution.hpp
    texture_graph/graph_time_json.hpp
    texture_graph/graph_bake_export.cpp
    texture_graph/graph_bake_export.hpp
    texture_graph/graph_bake_store.cpp
    texture_graph/graph_bake_store.hpp
    texture_graph/node_bake.cpp
    texture_graph/node_bake.hpp
    texture_graph/graph_texture.cpp
    texture_graph/graph_texture.hpp
    texture_graph/graph_texture_serialization.cpp
    texture_graph/graph_texture_serialization.hpp
    texture_graph/embedded_descriptor.cpp
    texture_graph/embedded_descriptor.hpp
    texture_graph/texture_embedded_group.cpp
    texture_graph/texture_embedded_group.hpp
    texture_graph/material_maker_expression.cpp
    texture_graph/material_maker_expression.hpp
    texture_graph/material_maker_file.cpp
    texture_graph/material_maker_file.hpp
    texture_graph/material_maker_import.cpp
    texture_graph/material_maker_import.hpp
    texture_graph/material_maker_import_structure.cpp
    texture_graph/material_maker_import_structure.hpp
    texture_graph/material_maker_import_window.cpp
    texture_graph/material_maker_import_window.hpp
    texture_graph/material_maker_type_map.cpp
    texture_graph/material_maker_type_map.hpp
    texture_graph/texture_graph.cpp
    texture_graph/texture_graph.hpp
    texture_graph/texture_graph_baker.cpp
    texture_graph/texture_graph_baker.hpp
    texture_graph/texture_graph_compose.cpp
    texture_graph/texture_graph_compose.hpp
    texture_graph/texture_graph_expressions.cpp
    texture_graph/texture_graph_expressions.hpp
    texture_graph/texture_graph_node.cpp
    texture_graph/texture_graph_node.hpp
    texture_graph/texture_graph_node_factory.cpp
    texture_graph/texture_graph_node_factory.hpp
    texture_graph/texture_graph_operations.cpp
    texture_graph/texture_graph_operations.hpp
    texture_graph/texture_graph_properties.cpp
    texture_graph/texture_graph_properties.hpp
    texture_graph/texture_graph_ungroup.cpp
    texture_graph/texture_graph_ungroup.hpp
    texture_graph/texture_graph_widgets.cpp
    texture_graph/texture_graph_widgets.hpp
    texture_graph/texture_graph_window.cpp
    texture_graph/texture_graph_window.hpp
    texture_graph/texture_group_document.cpp
    texture_graph/texture_group_document.hpp
    texture_graph/texture_group_library.cpp
    texture_graph/texture_group_library.hpp
    texture_graph/texture_payload.cpp
    texture_graph/texture_payload.hpp
    texture_graph/texture_renderer.cpp
    texture_graph/texture_renderer.hpp
    texture_graph/texture_target_pool.cpp
    texture_graph/texture_target_pool.hpp
    texture_graph/nodes/texture_buffer_node.cpp
    texture_graph/nodes/texture_buffer_node.hpp
    texture_graph/nodes/texture_descriptor_node.cpp
    texture_graph/nodes/texture_descriptor_node.hpp
    texture_graph/nodes/texture_group_node.cpp
    texture_graph/nodes/texture_group_node.hpp
    texture_graph/nodes/texture_image_node.cpp
    texture_graph/nodes/texture_image_node.hpp
    texture_graph/nodes/texture_iterate_node.cpp
    texture_graph/nodes/texture_iterate_node.hpp
    texture_graph/nodes/texture_material_output_node.cpp
    texture_graph/nodes/texture_material_output_node.hpp
    texture_graph/nodes/texture_node_builder.hpp
    texture_graph/nodes/texture_node_includes.cpp
    texture_graph/nodes/texture_node_includes.hpp
    texture_graph/nodes/texture_target_size.cpp
    texture_graph/nodes/texture_target_size.hpp
    texture_graph/nodes/texture_target_tables.cpp
    texture_graph/nodes/texture_target_tables.hpp
    texture_graph/nodes/texture_sdf_render_node.cpp
    texture_graph/nodes/texture_sdf_render_node.hpp
    texture_graph/nodes/descriptors/texture_nodes_generators.cpp
    texture_graph/nodes/descriptors/texture_nodes_gradients.cpp
    texture_graph/nodes/descriptors/texture_nodes_patterns.cpp
    texture_graph/nodes/descriptors/texture_nodes_filters.cpp
    texture_graph/nodes/descriptors/texture_nodes_transforms.cpp
    texture_graph/nodes/descriptors/texture_nodes_color.cpp
    texture_graph/nodes/descriptors/texture_nodes_channels.cpp
    texture_graph/nodes/descriptors/texture_nodes_utility.cpp
    texture_graph/nodes/descriptors/texture_nodes_filters_small.cpp
    texture_graph/nodes/descriptors/texture_nodes_filters_sampling.cpp
    texture_graph/nodes/descriptors/texture_nodes_patterns_more.cpp
    texture_graph/nodes/descriptors/texture_nodes_sdf_shapes_a.cpp
    texture_graph/nodes/descriptors/texture_nodes_sdf_shapes_b.cpp
    texture_graph/nodes/descriptors/texture_nodes_sdf_operators.cpp
    texture_graph/nodes/descriptors/texture_nodes_fill.cpp
    texture_graph/nodes/descriptors/texture_nodes_bricks_more.cpp
    texture_graph/nodes/descriptors/texture_nodes_tilers.cpp
    texture_graph/nodes/descriptors/texture_nodes_values.cpp
    texture_graph/nodes/descriptors/texture_nodes_legacy.cpp
    texture_graph/nodes/descriptors/texture_nodes_variations.cpp
    texture_graph/nodes/descriptors/texture_nodes_point_lists.cpp
    texture_graph/nodes/descriptors/texture_nodes_groups_plain.cpp
    texture_graph/nodes/descriptors/texture_nodes_groups_blur.cpp
    texture_graph/nodes/descriptors/texture_nodes_groups_height.cpp
    texture_graph/nodes/descriptors/texture_nodes_groups_warp.cpp
    texture_graph/nodes/descriptors/texture_nodes_groups_noise.cpp
    texture_graph/nodes/descriptors/texture_nodes_groups_iterate.cpp
    texture_graph/nodes/descriptors/texture_nodes_shapes_3d.cpp
    texture_graph/nodes/descriptors/texture_nodes_workflow.cpp
    texture_graph/nodes/texture_node_descriptors.cpp
    texture_graph/nodes/texture_node_descriptors.hpp
    texture_graph/nodes/texture_output_node.cpp
    texture_graph/nodes/texture_output_node.hpp
    task_guard.cpp
    task_guard.hpp
    terrain/terrain.cpp
    terrain/terrain_surface_properties.cpp
    terrain/terrain.hpp
    terrain/terrain_content_follow.cpp
    terrain/terrain_content_follow.hpp
    terrain/terrain_create_operation.cpp
    terrain/terrain_create_operation.hpp
    terrain/terrain_region_operation.cpp
    terrain/terrain_region_operation.hpp
    terrain/terrain_settings.cpp
    terrain/terrain_settings.hpp
    terrain/terrain_stroke.cpp
    terrain/terrain_stroke.hpp
    terrain/terrain_stroke_operation.cpp
    terrain/terrain_stroke_operation.hpp
    terrain/terrain_store.cpp
    terrain/terrain_store.hpp
    terrain/terrain_store_result.hpp
    terrain/terrain_system.cpp
    terrain/terrain_system.hpp
    terrain/terrain_texture_map_job.cpp
    terrain/terrain_texture_map_job.hpp
    terrain/terrain_tool.cpp
    terrain/terrain_tool.hpp
    terrain/terrain_ui.cpp
    terrain/terrain_ui.hpp
    time.cpp
    time.hpp
    tools/bone_visualization.cpp
    tools/bone_visualization.hpp
    tools/channel_brush.cpp
    tools/channel_brush.hpp
    tools/channel_paint.cpp
    tools/channel_paint.hpp
    tools/clipboard.cpp
    tools/clipboard.hpp
    tools/debug_visualizations.cpp
    tools/debug_visualizations.hpp
    tools/light_hover_provider.cpp
    tools/light_hover_provider.hpp
    tools/joint_constraint_visualization.cpp
    tools/joint_constraint_visualization.hpp
    tools/joint_visualization.cpp
    tools/joint_visualization.hpp
    tools/fly_camera_tool.cpp
    tools/fly_camera_tool.hpp
    tools/hotbar.cpp
    tools/hotbar.hpp
    tools/hover_tool.cpp
    tools/hover_tool.hpp
    tools/hud.cpp
    tools/hud.hpp
    tools/corner_mark.cpp
    tools/corner_mark.hpp
    tools/curve_tool.cpp
    tools/curve_tool.hpp
    tools/lattice_tool.cpp
    tools/lattice_tool.hpp
    tools/material_paint_tool.cpp
    tools/material_paint_tool.hpp
    tools/mesh_component_selection.cpp
    tools/mesh_component_selection.hpp
    tools/gesture_options_imgui.cpp
    tools/gesture_options_imgui.hpp
    tools/mesh_component_selection_tool.cpp
    tools/mesh_component_selection_tool.hpp
    tools/vertex_walk.hpp
    tools/weld_state_cache.cpp
    tools/weld_state_cache.hpp
    tools/dot_view.cpp
    tools/dot_view.hpp
    tools/mesh_frame_gizmo_tool.cpp
    tools/mesh_frame_gizmo_tool.hpp
    tools/mesh_frame_overlay.cpp
    tools/mesh_frame_overlay.hpp
    tools/mesh_frame_tip_tool.cpp
    tools/mesh_frame_tip_tool.hpp
    tools/navigation_gizmo_tool.cpp
    tools/navigation_gizmo_tool.hpp
    tools/paint_tool.cpp
    tools/paint_tool.hpp
    tools/point_set_tool.cpp
    tools/point_set_tool.hpp
    tools/screen_snap.cpp
    tools/screen_snap.hpp
    tools/selection_tool.cpp
    tools/selection_snapshot.hpp
    tools/selection_tool.hpp
    tools/tool.cpp
    tools/tool.hpp
    tools/tool_window.cpp
    tools/tool_window.hpp
    tools/tools.cpp
    tools/tools.hpp
    tools/weight_display.cpp
    tools/weight_display.hpp
    tools/weight_paint_tool.cpp
    tools/weight_paint_tool.hpp
    transform/handle_enums.cpp
    transform/handle_enums.hpp
    transform/channel_locks.cpp
    transform/channel_locks.hpp
    transform/handle_visualizations.cpp
    transform/handle_visualizations.hpp
    transform/amount_scale.cpp
    transform/amount_scale.hpp
    transform/amount_scale_draw.cpp
    transform/amount_scale_draw.hpp
    transform/component_edit_limit.hpp
    transform/mesh_component_extrude.cpp
    transform/mesh_component_extrude.hpp
    transform/ik_constraint.cpp
    transform/ik_constraint.hpp
    transform/ik_drag.cpp
    transform/ik_drag.hpp
    transform/ik_solver.cpp
    transform/ik_solver.hpp
    transform/live_vertex_writer.cpp
    transform/live_vertex_writer.hpp
    transform/mesh_component_transform.cpp
    transform/mesh_component_transform.hpp
    transform/mesh_edit_target.cpp
    transform/mesh_edit_target.hpp
    transform/mesh_frame_transform.cpp
    transform/mesh_frame_transform.hpp
    transform/move_tool.cpp
    transform/move_tool.hpp
    transform/node_edit.cpp
    transform/node_edit.hpp
    transform/physics_driven_drag.cpp
    transform/physics_driven_drag.hpp
    transform/point_set_transform.cpp
    transform/point_set_transform.hpp
    transform/protractor.cpp
    transform/protractor.hpp
    transform/rotate_rings.cpp
    transform/rotate_rings.hpp
    transform/rotate_tool.cpp
    transform/rotate_tool.hpp
    transform/sphere_aim.cpp
    transform/sphere_aim.hpp
    transform/rotation_inspector.cpp
    transform/rotation_inspector.hpp
    transform/scale_tool.cpp
    transform/scale_tool.hpp
    transform/subtool.cpp
    transform/subtool.hpp
    transform/transform_snap_toolbar.cpp
    transform/transform_snap_toolbar.hpp
    transform/transform_tool.cpp
    transform/transform_tool.hpp
    transform/transform_tool_settings.hpp
    windows/IconsMaterialDesignIcons.h
    windows/active_scene_highlight.cpp
    windows/active_scene_highlight.hpp
    windows/armed_accent.hpp
    windows/config_ui.cpp
    windows/config_ui.hpp
    windows/editor_windows.cpp
    windows/editor_windows.hpp
    windows/controller_inputs_window.cpp
    windows/controller_inputs_window.hpp
    windows/frame_pacing_window.cpp
    windows/frame_pacing_window.hpp
    windows/licenses_window.cpp
    windows/licenses_window.hpp
    windows/lightmap_texture_window.cpp
    windows/lightmap_texture_window.hpp
    windows/lightmap_window.cpp
    windows/lightmap_window.hpp
    windows/light_mixer_window.cpp
    windows/light_mixer_window.hpp
    windows/lod_window.cpp
    windows/lod_window.hpp
    windows/pvs_window.cpp
    windows/pvs_window.hpp
    windows/scene_control_window.cpp
    windows/scene_control_window.hpp
    windows/window_placement.cpp
    windows/window_placement.hpp
    windows/inventory_slot_payload.hpp
    windows/geometry_spreadsheet_model.cpp
    windows/geometry_spreadsheet_model.hpp
    windows/geometry_spreadsheet_window.cpp
    windows/geometry_spreadsheet_window.hpp
    windows/input_bindings_window.cpp
    windows/input_bindings_window.hpp
    windows/inventory_window.cpp
    windows/inventory_window.hpp
    windows/dragged_item.cpp
    windows/item_reference.cpp
    windows/item_reference.hpp
    windows/item_tree_window.cpp
    windows/item_tree_window.hpp
    windows/item_tree_state_store.cpp
    windows/item_tree_state_store.hpp
    windows/attached_property_listing.cpp
    windows/attached_property_listing.hpp
    windows/dependency_property_rows.cpp
    windows/dependency_property_rows.hpp
    windows/properties.cpp
    windows/properties_terrain.cpp
    windows/properties.hpp
    windows/property_editor.cpp
    windows/property_editor.hpp
    windows/property_row_id.hpp
    windows/selected_element_rows.cpp
    windows/selected_element_rows.hpp
    windows/property_group_states.cpp
    windows/property_group_states.hpp
    windows/property_origin.cpp
    windows/property_origin.hpp
    windows/scene_view_config_window.cpp
    windows/scene_view_config_window.hpp
    windows/settings_window.cpp
    windows/settings_window.hpp
    windows/status_line.cpp
    windows/status_line.hpp
    windows/toolbar_button.cpp
    windows/toolbar_button.hpp
    windows/transform_update_stats.cpp
    windows/transform_update_stats.hpp
    windows/viewport_context_menu.cpp
    windows/viewport_context_menu.hpp
    windows/viewport_config_window.cpp
    windows/viewport_config_window.hpp
    windows/viewport_window.cpp
    windows/viewport_window.hpp
)

if (${ERHE_XR_LIBRARY} STREQUAL "openxr")
    erhe_target_sources_grouped(
        ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
        xr/controller_visualization.cpp
        xr/controller_visualization.hpp
        xr/hand_tracker.cpp
        xr/hand_tracker.hpp
        xr/headset_overdraw_visualization.cpp
        xr/headset_overdraw_visualization.hpp
        xr/headset_travel_tool.cpp
        xr/headset_travel_tool.hpp
        xr/headset_view.cpp
        xr/headset_view.hpp
        xr/headset_view_resources.cpp
        xr/headset_view_resources.hpp
        xr/xr_perf_metric_plot.cpp
        xr/xr_perf_metric_plot.hpp
        xr/theremin.cpp
        xr/theremin.hpp
    )
else ()
    erhe_target_sources_grouped(
        ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
        xr/null_headset_view.cpp
        xr/null_headset_view.hpp
    )
endif ()

# The session program list, its offline compiler analysis and the Shader
# Variants window read the SPIR-V modules (doc/editor/shader_analytics.md).
if (ERHE_SPIRV)
    erhe_target_sources_grouped(
        ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
        renderers/shader_analytics_service.cpp
        renderers/shader_analytics_service.hpp
        renderers/shader_session_programs.cpp
        renderers/shader_session_programs.hpp
        windows/shader_variants_window.cpp
        windows/shader_variants_window.hpp
    )
endif ()

if (ERHE_GRAPHICS_API_OPENGL)
    target_link_libraries(${_target} PRIVATE erhe::gl)
endif ()

# Nsight Graphics GPU Trace / Graphics Capture control
# (doc/editor/nsight_graphics.md); the SDK
# is header-only and loads the injected trace library at run time.
if (ERHE_GRAPHICS_API_VULKAN AND NOT ("${ERHE_NSIGHT_GRAPHICS_SDK_DIR}" STREQUAL ""))
    if (NOT EXISTS "${ERHE_NSIGHT_GRAPHICS_SDK_DIR}/NGFX_GPUTrace_Vulkan.h")
        message(FATAL_ERROR "ERHE_NSIGHT_GRAPHICS_SDK_DIR=${ERHE_NSIGHT_GRAPHICS_SDK_DIR} has no NGFX_GPUTrace_Vulkan.h")
    endif ()
    target_include_directories(${_target} SYSTEM PRIVATE "${ERHE_NSIGHT_GRAPHICS_SDK_DIR}" "${ERHE_VULKAN_HEADERS_INCLUDE_DIR}")
    target_compile_definitions(${_target} PRIVATE ERHE_NSIGHT_GRAPHICS_SDK)
    target_link_libraries(${_target} PRIVATE ${CMAKE_DL_LIBS})
    message(STATUS "Editor built with Nsight Graphics SDK activity control from ${ERHE_NSIGHT_GRAPHICS_SDK_DIR}")
endif ()

# Navigation mesh (doc/plans/navigation_mesh.md N1): Detour for the mesh itself, Recast for its build.
if (ERHE_USE_DETOUR)
    erhe_target_sources_grouped(
        ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
        assets/navigation_item.cpp
        assets/navigation_item.hpp
        navigation/make_navigation_build_settings.cpp
        navigation/make_navigation_build_settings.hpp
        navigation/navigation_build_settings.hpp
        navigation/navigation_check.cpp
        navigation/navigation_check.hpp
        navigation/navigation_mesh.cpp
        navigation/navigation_mesh.hpp
        navigation/navigation_mesh_io.cpp
        navigation/navigation_mesh_io.hpp
        navigation/navigation_span_tops.cpp
        navigation/navigation_span_tops.hpp
        scene/navigation_paint_stroke.cpp
        scene/navigation_paint_stroke.hpp
        scene/navigation_visualization.cpp
        scene/navigation_visualization.hpp
        tools/navigation_paint_tool.cpp
        tools/navigation_paint_tool.hpp
        scene/scene_navigation.cpp
        scene/scene_navigation.hpp
    )
endif ()
if (ERHE_USE_RECAST)
    erhe_target_sources_grouped(
        ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
        navigation/navigation_build.cpp
        navigation/navigation_build.hpp
        scene/navigation_build_job.cpp
        scene/navigation_build_job.hpp
    )
endif ()

if (${ERHE_VOXEL_LIBRARY} STREQUAL "openvdb")
    erhe_target_sources_grouped(
        ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
        geometry_graph/nodes/sdf_function_from_grid_node.cpp
        geometry_graph/nodes/sdf_function_from_grid_node.hpp
        geometry_graph/nodes/sdf_nodes.cpp
        geometry_graph/nodes/sdf_nodes.hpp
        geometry_graph/nodes/sdf_rasterize_node.cpp
        geometry_graph/nodes/sdf_rasterize_node.hpp
    )
    target_link_libraries(${_target} PRIVATE erhe::voxel)
endif ()

# oneTBB is linked whenever the build has it (Linux, and OpenVDB builds): its workers start at startup (thread_pools.cpp).
if (TARGET TBB::tbb)
    target_link_libraries(${_target} PRIVATE TBB::tbb)
    target_compile_definitions(${_target} PRIVATE ERHE_TBB)
endif ()

if (${ERHE_USD_LIBRARY} STREQUAL "lightusd")
    target_link_libraries(${_target} PRIVATE erhe::usd)
endif ()

if (DEFINED ERHE_MALLOC_TARGET)
    target_link_libraries(${_target} PUBLIC ${ERHE_MALLOC_TARGET})
endif ()

# Editor config / library definition dirs (shared by the scene and config codegen
# units below). The scene unit references the editor config structs (Sky_config,
# Grid_config, ...) from Scene_settings, so it must load the same reference-only
# definition dirs the config unit uses (config itself plus graphics/renderer/
# scene_renderer/xr), otherwise validate_references() fails on editor_settings_config.
set(_config_defs         "${CMAKE_CURRENT_SOURCE_DIR}/config/definitions")
set(_gfx_config_defs     "${CMAKE_SOURCE_DIR}/src/erhe/graphics/definitions")
set(_renderer_defs       "${CMAKE_SOURCE_DIR}/src/erhe/renderer/definitions")
set(_scene_renderer_defs "${CMAKE_SOURCE_DIR}/src/erhe/scene_renderer/definitions")
set(_xr_config_defs      "${CMAKE_SOURCE_DIR}/src/erhe/xr/definitions")

# Scene codegen - generate into build directory. Gltf_source_reference is
# used by the content library; Scene_settings carries per-scene setting
# overrides (#239) persisted in the ERHE_scene glTF extension. (The legacy
# .erhescene scene.json serial types were removed with scene_serialization
# in the glTF scene roundtrip phase 5.)
set(_codegen_defs "${CMAKE_CURRENT_SOURCE_DIR}/scene/definitions")
set(_codegen_out  "${CMAKE_CURRENT_BINARY_DIR}/scene/generated")

set(_codegen_sources
    ${_codegen_out}/gltf_source_reference.hpp
    ${_codegen_out}/gltf_source_reference_serialization.hpp
    ${_codegen_out}/gltf_source_reference.cpp
    ${_codegen_out}/lightmap_tile_override.hpp
    ${_codegen_out}/lightmap_tile_override_serialization.hpp
    ${_codegen_out}/lightmap_tile_override.cpp
    ${_codegen_out}/variant_selection.hpp
    ${_codegen_out}/variant_selection_serialization.hpp
    ${_codegen_out}/variant_selection.cpp
    ${_codegen_out}/graph_bake_block_family.hpp
    ${_codegen_out}/graph_bake_block_family.cpp
    ${_codegen_out}/graph_bake_encoder.hpp
    ${_codegen_out}/graph_bake_encoder.cpp
    ${_codegen_out}/graph_bake_format.hpp
    ${_codegen_out}/graph_bake_format.cpp
    ${_codegen_out}/graph_evaluation.hpp
    ${_codegen_out}/graph_evaluation.cpp
    ${_codegen_out}/level_settings.hpp
    ${_codegen_out}/level_settings_serialization.hpp
    ${_codegen_out}/level_settings.cpp
    ${_codegen_out}/scene_settings.hpp
    ${_codegen_out}/scene_settings_serialization.hpp
    ${_codegen_out}/scene_settings.cpp
)
erhe_codegen_generate(
    TARGET          ${_target}
    DEFINITIONS_DIR "${_codegen_defs}"
    OUTPUT_DIR      "${_codegen_out}"
    ORDER_TARGET    editor_scene_codegen
    OUTPUTS         ${_codegen_sources}
    EXTRA_DEFINITIONS_DIRS
        "${_config_defs}:config/generated/"
        "${_gfx_config_defs}:erhe_graphics/generated/"
        "${_renderer_defs}:erhe_renderer/generated/"
        "${_scene_renderer_defs}:erhe_scene_renderer/generated/"
        "${_xr_config_defs}:erhe_xr/generated/"
    DEFINITIONS
        "${_codegen_defs}/gltf_source_reference.py"
        "${_codegen_defs}/lightmap_tile_override.py"
        "${_codegen_defs}/variant_selection.py"
        "${_codegen_defs}/graph_bake_block_family.py"
        "${_codegen_defs}/graph_bake_encoder.py"
        "${_codegen_defs}/graph_bake_format.py"
        "${_codegen_defs}/graph_evaluation.py"
        "${_codegen_defs}/level_settings.py"
        "${_codegen_defs}/scene_settings.py"
)
erhe_codegen_unity(TARGET ${_target} OUTPUT_DIR "${_codegen_out}" SOURCES ${_codegen_sources})
source_group("codegen generated/scene" FILES ${_codegen_sources})

# Editor config codegen - generate into build directory
# (_config_defs / _gfx_config_defs / _renderer_defs / _scene_renderer_defs /
#  _xr_config_defs are defined above, before the scene codegen unit.)
set(_config_out  "${CMAKE_CURRENT_BINARY_DIR}/config/generated")


set(_config_sources
    ${_config_out}/base_variant_load.hpp
    ${_config_out}/base_variant_load.cpp
    ${_config_out}/camera_controls_config.hpp
    ${_config_out}/camera_controls_config_serialization.hpp
    ${_config_out}/camera_controls_config.cpp
    ${_config_out}/connector_snap_axis_mode.hpp
    ${_config_out}/connector_snap_axis_mode.cpp
    ${_config_out}/connector_snap_orientation.hpp
    ${_config_out}/connector_snap_orientation.cpp
    ${_config_out}/surface_drag_direction.hpp
    ${_config_out}/surface_drag_direction.cpp
    ${_config_out}/surface_snap_rest.hpp
    ${_config_out}/surface_snap_rest.cpp
    ${_config_out}/surface_support.hpp
    ${_config_out}/surface_support.cpp
    ${_config_out}/cpu_mesh_data_retention.hpp
    ${_config_out}/cpu_mesh_data_retention.cpp
    ${_config_out}/developer_config.hpp
    ${_config_out}/developer_config_serialization.hpp
    ${_config_out}/developer_config.cpp
    ${_config_out}/grid_config.hpp
    ${_config_out}/grid_config_serialization.hpp
    ${_config_out}/grid_config.cpp
    ${_config_out}/hotbar_anchor.hpp
    ${_config_out}/hotbar_anchor.cpp
    ${_config_out}/hotbar_config.hpp
    ${_config_out}/hotbar_config_serialization.hpp
    ${_config_out}/hotbar_config.cpp
    ${_config_out}/hud_config.hpp
    ${_config_out}/hud_config_serialization.hpp
    ${_config_out}/hud_config.cpp
    ${_config_out}/selection_config.hpp
    ${_config_out}/selection_config_serialization.hpp
    ${_config_out}/selection_config.cpp
    ${_config_out}/item_placement_config.hpp
    ${_config_out}/item_placement_config_serialization.hpp
    ${_config_out}/item_placement_config.cpp
    ${_config_out}/shader_analytics_config.hpp
    ${_config_out}/shader_analytics_config_serialization.hpp
    ${_config_out}/shader_analytics_config.cpp
    ${_config_out}/operation_params.hpp
    ${_config_out}/operation_params_serialization.hpp
    ${_config_out}/operation_params.cpp
    ${_config_out}/asset_reference_data.hpp
    ${_config_out}/asset_reference_data_serialization.hpp
    ${_config_out}/asset_reference_data.cpp
    ${_config_out}/inventory_slot.hpp
    ${_config_out}/inventory_slot_serialization.hpp
    ${_config_out}/inventory_slot.cpp
    ${_config_out}/inventory_config.hpp
    ${_config_out}/inventory_config_serialization.hpp
    ${_config_out}/inventory_config.cpp
    ${_config_out}/id_renderer_config.hpp
    ${_config_out}/id_renderer_config_serialization.hpp
    ${_config_out}/id_renderer_config.cpp
    ${_config_out}/ray_trace_config.hpp
    ${_config_out}/ray_trace_config_serialization.hpp
    ${_config_out}/ray_trace_config.cpp
    ${_config_out}/ddgi_config.hpp
    ${_config_out}/ddgi_config_serialization.hpp
    ${_config_out}/ddgi_config.cpp
    ${_config_out}/radiance_cascades_config.hpp
    ${_config_out}/radiance_cascades_config_serialization.hpp
    ${_config_out}/radiance_cascades_config.cpp
    ${_config_out}/indirect_diffuse_source.hpp
    ${_config_out}/indirect_diffuse_source.cpp
    ${_config_out}/culling_classification.hpp
    ${_config_out}/culling_classification.cpp
    ${_config_out}/bake_instancing.hpp
    ${_config_out}/bake_instancing.cpp
    ${_config_out}/texture_supercompression.hpp
    ${_config_out}/texture_supercompression.cpp
    ${_config_out}/texture_encoding.hpp
    ${_config_out}/texture_encoding.cpp
    ${_config_out}/pvs_mode.hpp
    ${_config_out}/pvs_mode.cpp
    ${_config_out}/graph_texture_export.hpp
    ${_config_out}/graph_texture_export.cpp
    ${_config_out}/navigation_mode.hpp
    ${_config_out}/navigation_mode.cpp
    ${_config_out}/navigation_partitioning.hpp
    ${_config_out}/navigation_partitioning.cpp
    ${_config_out}/navigation_settings.hpp
    ${_config_out}/navigation_settings_serialization.hpp
    ${_config_out}/navigation_settings.cpp
    ${_config_out}/scene_export_settings.hpp
    ${_config_out}/scene_export_settings_serialization.hpp
    ${_config_out}/scene_export_settings.cpp
    ${_config_out}/light_cluster_binning.hpp
    ${_config_out}/light_cluster_binning.cpp
    ${_config_out}/mouse_wheel_direction_setting.hpp
    ${_config_out}/mouse_wheel_direction_setting.cpp
    ${_config_out}/radiance_cascades_merge_mode.hpp
    ${_config_out}/radiance_cascades_merge_mode.cpp
    ${_config_out}/radiance_cascades_direction_jitter.hpp
    ${_config_out}/radiance_cascades_direction_jitter.cpp
    ${_config_out}/radiance_cascades_probe_overlay.hpp
    ${_config_out}/radiance_cascades_probe_overlay.cpp
    ${_config_out}/indirect_diffuse_bounces.hpp
    ${_config_out}/indirect_diffuse_bounces.cpp
    ${_config_out}/lightmap_config.hpp
    ${_config_out}/lightmap_config_serialization.hpp
    ${_config_out}/lightmap_config.cpp
    ${_config_out}/lod_attribute_set.hpp
    ${_config_out}/lod_attribute_set.cpp
    ${_config_out}/lod_border_mode.hpp
    ${_config_out}/lod_border_mode.cpp
    ${_config_out}/lod_seam_mode.hpp
    ${_config_out}/lod_seam_mode.cpp
    ${_config_out}/lod_fallback_mode.hpp
    ${_config_out}/lod_fallback_mode.cpp
    ${_config_out}/level_kit_config.hpp
    ${_config_out}/level_kit_config_serialization.hpp
    ${_config_out}/level_kit_config.cpp
    ${_config_out}/surface_snap_config.hpp
    ${_config_out}/surface_snap_config_serialization.hpp
    ${_config_out}/surface_snap_config.cpp
    ${_config_out}/foliage_paint_config.hpp
    ${_config_out}/foliage_paint_config_serialization.hpp
    ${_config_out}/foliage_paint_config.cpp
    ${_config_out}/paint_brush_config.hpp
    ${_config_out}/paint_brush_config_serialization.hpp
    ${_config_out}/paint_brush_config.cpp
    ${_config_out}/paint_brush_target.hpp
    ${_config_out}/paint_brush_target.cpp
    ${_config_out}/paint_brush_blend.hpp
    ${_config_out}/paint_brush_blend.cpp
    ${_config_out}/paint_brush_channel.hpp
    ${_config_out}/paint_brush_channel.cpp
    ${_config_out}/terrain_tool_config.hpp
    ${_config_out}/terrain_tool_config_serialization.hpp
    ${_config_out}/terrain_tool_config.cpp
    ${_config_out}/terrain_brush_operation.hpp
    ${_config_out}/terrain_brush_operation.cpp
    ${_config_out}/terrain_brush_shape.hpp
    ${_config_out}/terrain_brush_shape.cpp
    ${_config_out}/terrain_smudge_patch_anchor.hpp
    ${_config_out}/terrain_smudge_patch_anchor.cpp
    ${_config_out}/navigation_paint_config.hpp
    ${_config_out}/navigation_paint_config_serialization.hpp
    ${_config_out}/navigation_paint_config.cpp
    ${_config_out}/navigation_paint_area.hpp
    ${_config_out}/navigation_paint_area.cpp
    ${_config_out}/lod_config.hpp
    ${_config_out}/lod_config_serialization.hpp
    ${_config_out}/lod_config.cpp
    ${_config_out}/load_config.hpp
    ${_config_out}/load_config_serialization.hpp
    ${_config_out}/load_config.cpp
    ${_config_out}/network_config.hpp
    ${_config_out}/network_config_serialization.hpp
    ${_config_out}/network_config.cpp
    ${_config_out}/physics_config.hpp
    ${_config_out}/physics_config_serialization.hpp
    ${_config_out}/physics_config.cpp
    ${_config_out}/renderer_config.hpp
    ${_config_out}/renderer_config_serialization.hpp
    ${_config_out}/renderer_config.cpp
    ${_config_out}/scene_config.hpp
    ${_config_out}/scene_config_serialization.hpp
    ${_config_out}/scene_config.cpp
    ${_config_out}/shadow_frustum_fit_config.hpp
    ${_config_out}/shadow_frustum_fit_config_serialization.hpp
    ${_config_out}/shadow_frustum_fit_config.cpp
    ${_config_out}/sky_config.hpp
    ${_config_out}/sky_config_serialization.hpp
    ${_config_out}/sky_config.cpp
    ${_config_out}/text_renderer_config.hpp
    ${_config_out}/text_renderer_config_serialization.hpp
    ${_config_out}/text_renderer_config.cpp
    ${_config_out}/threading_config.hpp
    ${_config_out}/threading_config_serialization.hpp
    ${_config_out}/threading_config.cpp
    ${_config_out}/render_thread_mode.hpp
    ${_config_out}/render_thread_mode.cpp
    ${_config_out}/thumbnails_config.hpp
    ${_config_out}/thumbnails_config_serialization.hpp
    ${_config_out}/thumbnails_config.cpp
    ${_config_out}/ortho_zoom_mode.hpp
    ${_config_out}/ortho_zoom_mode.cpp
    ${_config_out}/perspective_zoom_mode.hpp
    ${_config_out}/perspective_zoom_mode.cpp
    ${_config_out}/zoom_glide_direction.hpp
    ${_config_out}/zoom_glide_direction.cpp
    ${_config_out}/rotate_sector_anchoring.hpp
    ${_config_out}/rotate_sector_anchoring.cpp
    ${_config_out}/transform_tool_config.hpp
    ${_config_out}/transform_tool_config_serialization.hpp
    ${_config_out}/transform_tool_config.cpp
    ${_config_out}/viewport_config_data.hpp
    ${_config_out}/viewport_config_data_serialization.hpp
    ${_config_out}/viewport_config_data.cpp
    ${_config_out}/wind_config.hpp
    ${_config_out}/wind_config_serialization.hpp
    ${_config_out}/wind_config.cpp
    ${_config_out}/window_config.hpp
    ${_config_out}/window_config_serialization.hpp
    ${_config_out}/window_config.cpp
    ${_config_out}/imgui_settings_config.hpp
    ${_config_out}/imgui_settings_config_serialization.hpp
    ${_config_out}/imgui_settings_config.cpp
    ${_config_out}/icon_settings_config.hpp
    ${_config_out}/icon_settings_config_serialization.hpp
    ${_config_out}/icon_settings_config.cpp
    ${_config_out}/shadow_filter_mode.hpp
    ${_config_out}/shadow_filter_mode.cpp
    ${_config_out}/shadow_bias_mode.hpp
    ${_config_out}/shadow_bias_mode.cpp
    ${_config_out}/shadow_cull_mode.hpp
    ${_config_out}/shadow_cull_mode.cpp
    ${_config_out}/shadow_technique_mode.hpp
    ${_config_out}/shadow_technique_mode.cpp
    ${_config_out}/light_shading_mode.hpp
    ${_config_out}/light_shading_mode.cpp
    ${_config_out}/specular_anti_aliasing_mode.hpp
    ${_config_out}/specular_anti_aliasing_mode.cpp
    ${_config_out}/lod_cpu_selection.hpp
    ${_config_out}/lod_cpu_selection.cpp
    ${_config_out}/xr_selection_mode.hpp
    ${_config_out}/xr_selection_mode.cpp
    ${_config_out}/shadow_mode.hpp
    ${_config_out}/shadow_mode.cpp
    ${_config_out}/shader_variant_path_setting.hpp
    ${_config_out}/shader_variant_path_setting.cpp
    ${_config_out}/graphics_preset_entry.hpp
    ${_config_out}/graphics_preset_entry_serialization.hpp
    ${_config_out}/graphics_preset_entry.cpp
    ${_config_out}/graphics_presets_config.hpp
    ${_config_out}/graphics_presets_config_serialization.hpp
    ${_config_out}/graphics_presets_config.cpp
    ${_config_out}/fly_camera_config.hpp
    ${_config_out}/fly_camera_config_serialization.hpp
    ${_config_out}/fly_camera_config.cpp
    ${_config_out}/mesh_vector_elements.hpp
    ${_config_out}/mesh_vector_elements.cpp
    ${_config_out}/geometry_edit_mode.hpp
    ${_config_out}/geometry_edit_mode.cpp
    ${_config_out}/joint_constraint_filter.hpp
    ${_config_out}/joint_constraint_filter.cpp
    ${_config_out}/navigation_mesh_visualization.hpp
    ${_config_out}/navigation_mesh_visualization.cpp
    ${_config_out}/mesh_transform_mode.hpp
    ${_config_out}/mesh_transform_mode.cpp
    ${_config_out}/item_placement_mode.hpp
    ${_config_out}/item_placement_mode.cpp
    ${_config_out}/editor_settings_config.hpp
    ${_config_out}/editor_settings_config_serialization.hpp
    ${_config_out}/editor_settings_config.cpp
    ${_config_out}/user_state_config.hpp
    ${_config_out}/user_state_config_serialization.hpp
    ${_config_out}/user_state_config.cpp
    ${_config_out}/input_binding_override.hpp
    ${_config_out}/input_binding_override_serialization.hpp
    ${_config_out}/input_binding_override.cpp
    ${_config_out}/input_bindings_config.hpp
    ${_config_out}/input_bindings_config_serialization.hpp
    ${_config_out}/input_bindings_config.cpp
    ${_config_out}/property_group_state.hpp
    ${_config_out}/property_group_state_serialization.hpp
    ${_config_out}/property_group_state.cpp
    ${_config_out}/render_style_data.hpp
    ${_config_out}/render_style_data_serialization.hpp
    ${_config_out}/render_style_data.cpp
    ${_config_out}/render_style_appearance.hpp
    ${_config_out}/render_style_appearance_serialization.hpp
    ${_config_out}/render_style_appearance.cpp
    ${_config_out}/selection_outline_style.hpp
    ${_config_out}/selection_outline_style_serialization.hpp
    ${_config_out}/selection_outline_style.cpp
    ${_config_out}/preview_edge_lines_config.hpp
    ${_config_out}/preview_edge_lines_config_serialization.hpp
    ${_config_out}/preview_edge_lines_config.cpp
    ${_config_out}/graph_node_previews_config.hpp
    ${_config_out}/graph_node_previews_config_serialization.hpp
    ${_config_out}/graph_node_previews_config.cpp
    ${_config_out}/mesh_component_style.hpp
    ${_config_out}/mesh_component_style_serialization.hpp
    ${_config_out}/mesh_component_style.cpp
    ${_config_out}/debug_visualizations_config.hpp
    ${_config_out}/debug_visualizations_config_serialization.hpp
    ${_config_out}/debug_visualizations_config.cpp
    ${_config_out}/debug_visualizations_settings.hpp
    ${_config_out}/debug_visualizations_settings_serialization.hpp
    ${_config_out}/debug_visualizations_settings.cpp
    ${_config_out}/debug_visualizations_style.hpp
    ${_config_out}/debug_visualizations_style_serialization.hpp
    ${_config_out}/debug_visualizations_style.cpp
    ${_config_out}/scene_and_camera_settings.hpp
    ${_config_out}/scene_and_camera_settings_serialization.hpp
    ${_config_out}/scene_and_camera_settings.cpp
    ${_config_out}/scene_view_settings.hpp
    ${_config_out}/scene_view_settings_serialization.hpp
    ${_config_out}/scene_view_settings.cpp
    ${_config_out}/dock_direction.hpp
    ${_config_out}/dock_direction.cpp
    ${_config_out}/dock_placement.hpp
    ${_config_out}/dock_placement_serialization.hpp
    ${_config_out}/dock_placement.cpp
    ${_config_out}/default_layout_config.hpp
    ${_config_out}/default_layout_config_serialization.hpp
    ${_config_out}/default_layout_config.cpp
    ${_config_out}/make_mesh_args.hpp
    ${_config_out}/make_mesh_args_serialization.hpp
    ${_config_out}/make_mesh_args.cpp
    ${_config_out}/add_lights_args.hpp
    ${_config_out}/add_lights_args_serialization.hpp
    ${_config_out}/add_lights_args.cpp
    ${_config_out}/add_room_args.hpp
    ${_config_out}/add_room_args_serialization.hpp
    ${_config_out}/add_room_args.cpp
    ${_config_out}/add_cameras_args.hpp
    ${_config_out}/add_cameras_args_serialization.hpp
    ${_config_out}/add_cameras_args.cpp
    ${_config_out}/viewport_config.hpp
    ${_config_out}/viewport_config_serialization.hpp
    ${_config_out}/viewport_config.cpp
)
erhe_codegen_generate(
    TARGET          ${_target}
    DEFINITIONS_DIR "${_config_defs}"
    OUTPUT_DIR      "${_config_out}"
    ORDER_TARGET    editor_config_codegen
    OUTPUTS         ${_config_sources}
    EXTRA_DEFINITIONS_DIRS
        "${_gfx_config_defs}:erhe_graphics/generated/"
        "${_renderer_defs}:erhe_renderer/generated/"
        "${_scene_renderer_defs}:erhe_scene_renderer/generated/"
        "${_xr_config_defs}:erhe_xr/generated/"
)
erhe_codegen_unity(TARGET ${_target} OUTPUT_DIR "${_config_out}" SOURCES ${_config_sources})
source_group("codegen generated/config" FILES ${_config_sources})

# Serialize/deserialize .cpp from library codegen must compile here (same
# target as other simdjson users) to avoid ABI mismatch from differing arch flags.
set(_gfx_gen "${CMAKE_BINARY_DIR}/src/erhe/graphics/erhe_graphics/generated")
set(_gfx_ser_sources
    ${_gfx_gen}/graphics_config_serialization.hpp
    ${_gfx_gen}/graphics_config.cpp
    ${_gfx_gen}/opengl_config_serialization.hpp
    ${_gfx_gen}/opengl_config.cpp
    ${_gfx_gen}/vulkan_config_serialization.hpp
    ${_gfx_gen}/vulkan_config.cpp
    ${_gfx_gen}/metal_config_serialization.hpp
    ${_gfx_gen}/metal_config.cpp
)
erhe_codegen_unity(TARGET ${_target} OUTPUT_DIR "${_gfx_gen}" SOURCES ${_gfx_ser_sources})
source_group("codegen generated/graphics" FILES ${_gfx_ser_sources})

set(_renderer_gen "${CMAKE_BINARY_DIR}/src/erhe/renderer/erhe_renderer/generated")
set(_renderer_ser_sources
    ${_renderer_gen}/visualization_mode.hpp
    ${_renderer_gen}/visualization_mode.cpp
)
erhe_codegen_unity(TARGET ${_target} OUTPUT_DIR "${_renderer_gen}" SOURCES ${_renderer_ser_sources})
source_group("codegen generated/renderer" FILES ${_renderer_ser_sources})

set(_scene_renderer_gen "${CMAKE_BINARY_DIR}/src/erhe/scene_renderer/erhe_scene_renderer/generated")
set(_scene_renderer_ser_sources
    ${_scene_renderer_gen}/primitive_color_source.hpp
    ${_scene_renderer_gen}/primitive_color_source.cpp
    ${_scene_renderer_gen}/mesh_memory_config_serialization.hpp
    ${_scene_renderer_gen}/mesh_memory_config.cpp
)
erhe_codegen_unity(TARGET ${_target} OUTPUT_DIR "${_scene_renderer_gen}" SOURCES ${_scene_renderer_ser_sources})
source_group("codegen generated/scene_renderer" FILES ${_scene_renderer_ser_sources})

set(_xr_gen "${CMAKE_BINARY_DIR}/src/erhe/xr/erhe_xr/generated")
set(_xr_ser_sources
    ${_xr_gen}/headset_config_serialization.hpp
    ${_xr_gen}/headset_config.cpp
    ${_xr_gen}/perf_settings_level.cpp
    ${_xr_gen}/foveation_level.cpp
)
erhe_codegen_unity(TARGET ${_target} OUTPUT_DIR "${_xr_gen}" SOURCES ${_xr_ser_sources})
source_group("codegen generated/xr" FILES ${_xr_ser_sources})

target_link_libraries(
    ${_target}
    PRIVATE
        erhe::asset_store
        erhe::codegen
        erhe::utility
        erhe::commands
        httplib::httplib
        miniz
        nlohmann_json::nlohmann_json
        cxxopts
        erhe::defer
        erhe::dataformat
        erhe::file
        erhe::geometry
        erhe::geometry_renderer
        erhe::gltf
        erhe::graph
        erhe::graphics
        erhe::hash
        erhe::imgui
        erhe::licenses
        erhe::log
        erhe::math
        erhe::message_bus
        erhe::net
        erhe::physics
        erhe::primitive
        erhe::profile
        erhe::renderer
        erhe::rendergraph
        erhe::scene
        erhe::scene_renderer
        erhe::sdf
        erhe::task
        erhe::terrain
        erhe::texgen
        erhe::time
        erhe::ui
        erhe::verify
        erhe::version
        geogram
        imgui
        imgui_gradient::imgui_gradient
        rapidjson
        RectangleBinPack
        # reflectcpp::reflectcpp
        Taskflow
        tinyexpr
)

# Icon font download and process
find_package(Python3 COMPONENTS Interpreter)
if (NOT ${Python3_FOUND})
    message(FATAL_ERROR "Python3 is needed to generate sources.")
endif ()
# The Material Design Icons webfont is served from a CDN with a pinned version,
# so that configure does not depend on the raw github.com endpoint, which is
# rate limited for anonymous requests.
set(ICON_FONT_MDI_VERSION   "7.4.47")
set(ICON_FONT_MDI_DATA_URI  "https://cdn.jsdelivr.net/npm/@mdi/font@${ICON_FONT_MDI_VERSION}/css/materialdesignicons.css")
set(ICON_FONT_MDI_DATA_SHA  "cd66a937a12b4368031fb980d57346803260c6cfa5e737bbad526aed2c5cda0e")
set(ICON_FONT_MDI_DATA_FILE "${CMAKE_CURRENT_SOURCE_DIR}/res/fonts/materialdesignicons.css")
set(ICON_FONT_MDI_TTF_URI   "https://cdn.jsdelivr.net/npm/@mdi/font@${ICON_FONT_MDI_VERSION}/fonts/materialdesignicons-webfont.ttf")
set(ICON_FONT_MDI_TTF_SHA   "61e8aba5a4e981fe22cf7c8e8bcdbea00476e75c62c37f01bf7ee33361d68428")
set(ICON_FONT_MDI_TTF_FILE  "${CMAKE_CURRENT_SOURCE_DIR}/res/fonts/materialdesignicons-webfont.ttf")
erhe_download_pinned_file(
    URI         "${ICON_FONT_MDI_DATA_URI}"
    FILE        "${ICON_FONT_MDI_DATA_FILE}"
    SHA256      "${ICON_FONT_MDI_DATA_SHA}"
    DESCRIPTION "Material Design Icons font .css"
)
erhe_download_pinned_file(
    URI         "${ICON_FONT_MDI_TTF_URI}"
    FILE        "${ICON_FONT_MDI_TTF_FILE}"
    SHA256      "${ICON_FONT_MDI_TTF_SHA}"
    DESCRIPTION "Material Design Icons font .ttf"
)
set(ICON_FONT_MDI_HEADER_FILE "${CMAKE_CURRENT_SOURCE_DIR}/windows/IconsMaterialDesignIcons.h")
message(STATUS "Running GenerateIconFontCppHeaders.py to generate MaterialDesignIcon font header file")
execute_process(
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/GenerateIconFontCppHeaders.py"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    RESULT_VARIABLE ICON_FONT_MDI_GENERATE_RESULT
    OUTPUT_STRIP_TRAILING_WHITESPACE
)
if (NOT ICON_FONT_MDI_GENERATE_RESULT EQUAL 0)
    message(FATAL_ERROR "GenerateIconFontCppHeaders.py failed : ${ICON_FONT_MDI_GENERATE_RESULT}")
endif ()
if (NOT EXISTS "${ICON_FONT_MDI_HEADER_FILE}")
    message(
        FATAL_ERROR
        "GenerateIconFontCppHeaders.py did not generate ${ICON_FONT_MDI_HEADER_FILE}.\n"
        "Check ${ICON_FONT_MDI_DATA_FILE} for the icon definitions the script parses."
    )
endif ()

if (${ERHE_GUI_LIBRARY} STREQUAL "imgui")
    target_link_libraries(${_target} PRIVATE imgui)
endif ()
if (${ERHE_SVG_LIBRARY} STREQUAL "plutosvg")
    target_link_libraries(${_target} PRIVATE plutosvg)
endif ()
if (${ERHE_AUDIO_LIBRARY} STREQUAL "miniaudio")
    target_link_libraries(${_target} PRIVATE miniaudio)
endif ()
if (ERHE_USE_DETOUR)
    target_link_libraries(${_target} PRIVATE RecastNavigation::Detour)
    target_compile_definitions(${_target} PRIVATE ERHE_USE_DETOUR)
endif ()
if (ERHE_USE_RECAST)
    target_link_libraries(${_target} PRIVATE RecastNavigation::Recast)
    target_compile_definitions(${_target} PRIVATE ERHE_USE_RECAST)
endif ()
# erhe::xr is always linked because it owns Headset_config (used by editor
# settings serialization regardless of XR backend). The OpenXR loader is only
# linked when the OpenXR backend is enabled.
target_link_libraries(${_target} PRIVATE erhe::xr)
if (${ERHE_XR_LIBRARY} STREQUAL "openxr")
    target_link_libraries(${_target} PRIVATE openxr_loader)
endif ()
target_include_directories(${_target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_BINARY_DIR} ${_codegen_out})

# dbghelp provides MiniDumpWriteDump for the crash handler (crash_handler.cpp).
if (WIN32)
    target_link_libraries(${_target} PRIVATE dbghelp)
endif ()

set_target_properties(
    ${_target} PROPERTIES
    CXX_STANDARD          20
    CXX_STANDARD_REQUIRED YES
    CXX_EXTENSIONS        NO
)

erhe_target_settings(${_target} "erhe-executables")
erhe_target_windows_manifest(${_target})

# Not in a package: the other commands_*.json and benchmark_*.json that scripts of a clone name, res/editor/assets and
# models (test scenes), graphs (of a test), icons (the sources of icons.ttf) and images (unused)
set(_openxr_config "")
if (${ERHE_XR_LIBRARY} STREQUAL "openxr")
    set(_openxr_config
        graphics_presets_openxr.json
        openxr_commands_default_scene.json
        openxr_editor_settings.json
        openxr_hud_imgui.ini
        openxr_windows.json
    )
endif ()
erhe_install_program(${_target}
    CONFIG
        commands.json
        commands_default_scene.json
        default_layout.json
        default_viewport_config.json
        desktop_default_windows.json
        desktop_windows.json
        editor_settings.json
        erhe_graphics.json
        graphics_presets.json
        logging.json
        mcp_tools.json
        mesh_memory.json
        renderer.json
        text_renderer.json
        window.json
        ${_openxr_config}
    RESOURCES
        res/editor/kit_shape_templates
        res/editor/kit_shapes
        res/editor/polyhedra
        res/editor/shaders
        res/editor/texture_graph
        res/fonts
        res/shaders
    EXCLUDE
        res/fonts/SourceSansPro-Semibold.otf # of power_deluxe
        res/fonts/materialdesignicons.css # for GenerateIconFontCppHeaders.py
    MANUAL
)

if (MSVC)
    # editor.cpp exceeds the default COFF section limit (C1128).
    set_source_files_properties(editor.cpp PROPERTIES COMPILE_OPTIONS "/bigobj")
endif ()

########

if (NOT ERHE_TARGET_OS_ANDROID)
    set(_target "net-test")
    add_executable(${_target})
    erhe_target_sources_grouped(
        ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
        net_test.cpp
    )

    if (DEFINED ERHE_MALLOC_TARGET)
        target_link_libraries(${_target} PUBLIC ${ERHE_MALLOC_TARGET})
    endif ()

    target_link_libraries(
        ${_target}
        PRIVATE
            geogram
            erhe::log
            erhe::net
            cxxopts
            RectangleBinPack
            rapidjson
    )
    if (${ERHE_TERMINAL_LIBRARY} STREQUAL "cpp-terminal")
        target_link_libraries(${_target} PRIVATE cpp-terminal)
    endif ()

    target_include_directories(${_target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

    # MSVC only target_link_options(${_target} PRIVATE "/MAP:${CMAKE_CURRENT_SOURCE_DIR}/editor.map")

    erhe_target_settings(${_target} "erhe-executables")
endif ()

if (${ERHE_BUILD_TESTS})
    # The committed configuration files are of the version the programs write.
    add_test(
        NAME    check_config_versions
        COMMAND ${ERHE_PYTHON3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/scripts/check_config_versions.py"
    )
    # The rules of AGENTS.md that a pattern can decide.
    add_test(
        NAME    check_source_rules
        COMMAND ${ERHE_PYTHON3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/scripts/check_source_rules.py"
    )
    add_subdirectory(assets/test)
    add_subdirectory(brushes/test)
    # The character controller tests drive the backend's character (doc/editor/character_controller.md).
    if ((${ERHE_PHYSICS_LIBRARY} STREQUAL "jolt") OR (${ERHE_PHYSICS_LIBRARY} STREQUAL "box3d"))
        add_subdirectory(game/test)
    endif ()
    add_subdirectory(geometry_graph/test)
    add_subdirectory(level/test)
    add_subdirectory(mcp/test)
    if (ERHE_USE_RECAST)
        add_subdirectory(navigation/test)
    endif ()
    add_subdirectory(renderers/test)
    add_subdirectory(rig/test)
    add_subdirectory(texture_graph/test)
    add_subdirectory(transform/test)
endif ()
