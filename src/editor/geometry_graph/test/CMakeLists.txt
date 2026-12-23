set(_target "editor_geometry_graph_tests")
add_executable(${_target}
    group_instance.cpp
    group_instance.hpp
    main.cpp
    test_graph_owner.cpp
    test_group_instance.cpp
    test_group_threads.cpp
    test_nodes.cpp
    test_part_nodes.cpp
    test_schematic.cpp
    test_timing.cpp
    # The editor sources under test are compiled directly into the test executable (the editor is an executable, not a
    # library). The node types and the editing that need more of the editor are behind IGeometry_graph_services.
    ${CMAKE_CURRENT_SOURCE_DIR}/../../editor_log.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../graph_editor/embedded_group.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../graph_editor/graph_editor_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../graph_editor/graph_editor_widgets.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../graph_editor/graph_layout_operation.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../graph_editor/group_boundary.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../graph_editor/preview_texture_size.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../operations/operation.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_blocks.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_frame.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/floor_polygon.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_layout.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_layout_connectors.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_layout_values.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_mesh_builder.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_part_blocks.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_part_list.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_piece.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_standard_property.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_random.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/kit_shape.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/level_repeat.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/stairs_fit.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/stairs_mesh.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../level/surface_options.cpp
    # The codegen enums of Surface_options, which the kit records hold.
    ${_config_out}/surface_snap_rest.cpp
    ${_config_out}/surface_support.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../renderers/sdf_raymarch_renderer.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../schematic/scene_schematic.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../schematic/schematic_driver.cpp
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
    ${CMAKE_CURRENT_SOURCE_DIR}/../geometry_payload.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../graph_mesh.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../graph_mesh_serialization.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../render_geometries.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/boolean_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/compare_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/conway_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/frame_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/geometry_unary_operation_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/group_nodes.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/group_value.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/instance_nodes.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/join_geometry_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/math_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/mesh_box_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/mesh_cone_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/mesh_disc_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/mesh_sphere_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/mesh_torus_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/part_nodes.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/passthrough_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/random_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/sdf_function_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/subdivide_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/switch_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/transform_node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/value_nodes.cpp
)
if (${ERHE_VOXEL_LIBRARY} STREQUAL "openvdb")
    target_sources(${_target} PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/sdf_function_from_grid_node.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/sdf_nodes.cpp
    )
    target_link_libraries(${_target} PRIVATE erhe::voxel)
endif ()

# "geometry_graph/..." is reached relative to the editor source root, "config/generated/..." and "scene/generated/..."
# relative to its build root.
target_include_directories(${_target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../.. ${_codegen_out}/../..)
erhe_codegen_source_settings(${_config_out}/surface_snap_rest.cpp ${_config_out}/surface_support.cpp)
add_dependencies(${_target} editor_config_codegen editor_scene_codegen)

target_link_libraries(${_target}
    PRIVATE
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
        GTest::gtest
        imgui
        nlohmann_json::nlohmann_json
        Taskflow
)

erhe_target_settings(${_target} "erhe/tests")

add_dependencies(erhe_tests ${_target})

erhe_add_test(${_target})
