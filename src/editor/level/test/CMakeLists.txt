set(_target "editor_level_tests")
add_executable(${_target}
    main.cpp
    kit_shape_rows_starter.cpp
    kit_shape_rows_graph.cpp
    kit_shape_rows_build_13_16.cpp
    kit_shape_rows_build_17_20.cpp
    kit_shape_rows_build_21_24.cpp
    kit_shape_rows_extra_01_08.cpp
    kit_shape_rows_extra_09_16.cpp
    kit_shape_rows_extra_17_24.cpp
    kit_shape_rows_extra_25_32.cpp
    kit_shape_rows_extra_33_36.cpp
    kit_shape_rows_machine_01_08.cpp
    kit_shape_rows_machine_09_18.cpp
    kit_shape_compare.cpp
    kit_shape_test_support.cpp
    # The kit shape library, with the graph shapes, is in editor_graph_and_kit_objects (geometry_graph/test); the other
    # editor sources under test are compiled here, as the editor is an executable, not a library. The snap to surface
    # search (surface_snap_search.hpp) is header-only.
    ${CMAKE_CURRENT_SOURCE_DIR}/../kit_connection_flow.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../kit_item.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../kit_item_slot.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../kit_layout_outline.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../kit_piece_handle_drag.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../kit_surface_attachment.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../level_group.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../level_region.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../foliage_index.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../foliage_palette.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../foliage_sampler.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../foliage_system.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../surface_base_frame.cpp
    test_kit_shape_compare.cpp
    test_kit_attachment.cpp
    test_kit_blocks.cpp
    test_kit_check_text.cpp
    test_kit_collision.cpp
    test_kit_detail.cpp
    test_kit_connection_flow.cpp
    test_kit_connector.cpp
    test_kit_item_slot.cpp
    test_kit_layout.cpp
    test_kit_layout_connectors.cpp
    test_kit_layout_outline.cpp
    test_kit_layout_values.cpp
    test_kit_light.cpp
    test_kit_mesh_builder_texcoords.cpp
    test_kit_handle_readout.cpp
    test_kit_parameter_handle.cpp
    test_kit_part_list.cpp
    test_kit_random.cpp
    test_kit_texcoords.cpp
    test_kit_replace.cpp
    test_kit_shapes.cpp
    test_kit_shapes_architecture.cpp
    test_kit_shapes_basic.cpp
    test_kit_shapes_build_13_16.cpp
    test_kit_shapes_build_17_20.cpp
    test_kit_shapes_build_21_24.cpp
    test_kit_shapes_extra_01_08.cpp
    test_kit_shapes_extra_09_16.cpp
    test_kit_shapes_extra_17_24.cpp
    test_kit_shapes_extra_25_32.cpp
    test_kit_shapes_extra_33_36.cpp
    test_kit_shapes_machine_01_08.cpp
    test_kit_shapes_machine_09_18.cpp
    test_kit_shapes_medieval.cpp
    test_kit_shapes_nature.cpp
    test_kit_shapes_nature_plants.cpp
    test_kit_shapes_nature_rocks.cpp
    test_kit_surface_attachment.cpp
    test_level_group.cpp
    test_level_region.cpp
    test_level_repeat.cpp
    test_stairs_fit.cpp
    test_floor_polygon.cpp
    test_foliage_index.cpp
    test_foliage_palette.cpp
    test_foliage_sampler.cpp
    test_foliage_system.cpp
    test_schematic_shown.cpp
    test_stairs_mesh.cpp
    test_surface_base_frame.cpp
    test_surface_drag_anchor.cpp
    test_surface_snap_search.cpp
)

target_link_libraries(${_target} PRIVATE editor_graph_and_kit_objects GTest::gtest)
target_compile_definitions(${_target} PRIVATE "ERHE_KIT_SHAPE_DIR=\"${CMAKE_SOURCE_DIR}/res/editor/kit_shapes\"")

erhe_target_settings(${_target} "erhe/tests")

add_dependencies(erhe_tests ${_target})

erhe_add_test(${_target} SHARDS 16)
