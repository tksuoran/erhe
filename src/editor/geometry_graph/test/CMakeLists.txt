# The geometry graph and the level kit shapes without an editor: editor_level_tests links them too, as a kit shape can be a
# graph (res/editor/kit_shapes).
set(_objects "editor_graph_and_kit_objects")
add_library(${_objects} OBJECT EXCLUDE_FROM_ALL
    # The editor sources under test are compiled once for both test executables (the editor is an executable, not a
    # library). The node types and the editing that need more of the editor are behind IGeometry_graph_services.
    ${CMAKE_CURRENT_SOURCE_DIR}/../../editor_log.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../graph_editor/embedded_group.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../graph_editor/graph_editor_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../graph_editor/graph_editor_widgets.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../graph_editor/graph_layout_operation.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../graph_editor/graph_pin_filter.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../graph_editor/group_boundary.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../graph_editor/preview_texture_size.cpp
    # The reference shapes of the graph shapes.
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_blocks.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_check_text.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_connector.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_foliage.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_frame.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/floor_polygon.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_layout.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_layout_connectors.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_layout_values.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_geometry.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_graph_shape.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_leaf.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_leaf_arc.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_light.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_mesh_builder.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_handle_readout.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_parameter_handle.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_part_blocks.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_region_blocks.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_region_section.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_part_list.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_piece.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_replace.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_standard_property.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_random.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_ring_wall.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_rock.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_rock_face.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_rock_shaft.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_grid_solid.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_lattice.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_shape.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/level_repeat.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/stairs_fit.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/stairs_mesh.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/surface_options.cpp
    # The codegen enums of Surface_options, which the kit records hold.
    ${_config_out}/surface_snap_rest.cpp
    ${_config_out}/surface_support.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_shape_checks.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_shape_fields.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_shape_files.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_shape_home.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_shape_instances.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_shape_library.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_shape_member.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_shapes_architecture.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_shapes_basic.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_shapes_build_13_16.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_shapes_build_17_20.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_shapes_build_21_24.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_shapes_classical.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_shapes_extra_01_08.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_shapes_extra_09_16.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_shapes_extra_17_24.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_shapes_extra_25_32.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_shapes_extra_33_36.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_shapes_japanese.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_shapes_machine_01_08.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_shapes_machine_09_18.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_shapes_medieval.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_shapes_nature.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_shapes_nature_plants.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_shapes_nature_rocks.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_shapes_nature_terrain.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_shapes_roof.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../operations/operation.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../renderers/sdf_raymarch_renderer.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../schematic/scene_schematic.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../schematic/schematic_connections.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../schematic/schematic_connector_rows.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../schematic/schematic_driver.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../schematic/schematic_handle_nodes.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/schematic_anchor_row_stub.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../schematic/schematic_piece_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../schematic/schematic_properties.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../schematic/schematic_shown_system.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../windows/dragged_item.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../geometry_embedded_group.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../geometry_graph.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../geometry_graph_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../geometry_graph_node_factory.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../geometry_graph_snapshot.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../geometry_graph_timing.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../geometry_group_file.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../assets/asset_paths.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../geometry_group_parameter.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../geometry_node_grouping.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../geometry_payload.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../graph_mesh.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../mesh_reports.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../graph_mesh_serialization.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../preview_highlight.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../render_geometries.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../selection_input.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/block_part_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/boolean_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/selection_consumer_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/selection_nodes.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/selection_consumer_nodes.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../operations/amount_limit.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../decimate_mesh.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/modifier_nodes.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/tag_faces_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/compare_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/conway_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/expression_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/extrusion_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/for_each_index_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/formula_inputs.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/faces_nodes.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/formula_points_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/formula_profile_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/formula_rows_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/formulas_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/frame_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/geometry_part_nodes.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/geometry_unary_operation_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/group_nodes.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/group_value.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/instance_nodes.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/join_geometry_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/math_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/mesh_box_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/mesh_count.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/mesh_cone_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/mesh_disc_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/mesh_measure_nodes.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/mesh_sphere_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/mesh_torus_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/lathe_nodes.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/loft_nodes.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/outline_pieces.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/leaf_arc_nodes.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/nature_nodes.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/terrain_nodes.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/part_nodes.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/passthrough_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/point_at_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/random_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/region_nodes.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/region_solid_nodes.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/sdf_function_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/shape_member_nodes.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/shape_output_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/shape_run_nodes.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/shown_text_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/subdivide_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/switch_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/transform_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/value_nodes.cpp
)
if (${ERHE_VOXEL_LIBRARY} STREQUAL "openvdb")
    target_sources(${_objects} PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/sdf_function_from_grid_node.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/sdf_nodes.cpp
    )
    target_link_libraries(${_objects} PUBLIC erhe::voxel)
endif ()

# "geometry_graph/..." is reached relative to the editor source root, "config/generated/..." and "scene/generated/..."
# relative to its build root.
target_include_directories(${_objects} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/../.. ${_codegen_out}/../..)
erhe_codegen_source_settings(${_config_out}/surface_snap_rest.cpp ${_config_out}/surface_support.cpp)
add_dependencies(${_objects} editor_config_codegen editor_scene_codegen)

target_link_libraries(${_objects}
    PUBLIC
        erhe::asset_store
        erhe::codegen
        erhe::dataformat
        erhe::defer
        erhe::file
        erhe::geometry
        erhe::graph
        erhe::graphics
        erhe::hash
        erhe::imgui
        erhe::item
        erhe::log
        erhe::math
        erhe::message_bus
        erhe::physics
        erhe::primitive
        erhe::profile
        erhe::property
        erhe::renderer
        erhe::scene
        erhe::scene_renderer
        erhe::sdf
        erhe::task
        erhe::utility
        erhe::verify
        erhe::xr # Headset_config, which the editor settings hold
        fmt::fmt
        geogram
        imgui
        nlohmann_json::nlohmann_json
        Taskflow
)

erhe_target_settings(${_objects} "erhe/tests")

set(_target "editor_geometry_graph_tests")
add_executable(${_target}
    group_instance.cpp
    group_instance.hpp
    main.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/test/kit_shape_compare.cpp
    test_geometry_part.cpp
    test_graph_owner.cpp
    test_group_instance.cpp
    test_group_parameter.cpp
    test_group_threads.cpp
    test_kit_shape_files.cpp
    test_kit_shape_instances.cpp
    test_facet_tags.cpp
    test_mesh_measure_nodes.cpp
    test_mesh_report_nodes.cpp
    test_nature_nodes.cpp
    test_node_grouping.cpp
    test_for_each_part.cpp
    test_nodes.cpp
    test_part_nodes.cpp
    test_pin_filter.cpp
    test_region_nodes.cpp
    test_region_solids.cpp
    test_schematic.cpp
    test_modifier_nodes.cpp
    test_selection_nodes.cpp
    test_timing.cpp
    test_wrong_values.cpp
)

target_link_libraries(${_target} PRIVATE ${_objects} GTest::gtest)

target_compile_definitions(${_target} PRIVATE
    "ERHE_KIT_SHAPE_DIR=\"${CMAKE_SOURCE_DIR}/res/editor/kit_shapes\""
    "ERHE_NEW_KIT_SHAPE_FILE=\"${CMAKE_SOURCE_DIR}/res/editor/kit_shape_templates/box.json\""
    "ERHE_KIT_SHAPE_FIXTURES_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/kit_shapes\""
)

erhe_target_settings(${_target} "erhe/tests")

add_dependencies(erhe_tests ${_target})

erhe_add_test(${_target} SHARDS 24)
