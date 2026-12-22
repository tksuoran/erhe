set(_target "editor_texture_graph_tests")
add_executable(${_target}
    main.cpp
    test_bake_key.cpp
    test_bake_schedule.cpp
    test_block_family.cpp
    test_embedded_descriptor.cpp
    test_embedded_group.cpp
    test_generic_arity.cpp
    test_group_boundary.cpp
    test_material_maker_placeholder.cpp
    test_material_maker_file.cpp
    test_material_maker_import.cpp
    test_material_maker_import_groups.cpp
    test_material_maker_import_expressions.cpp
    test_material_maker_import_sdf.cpp
    test_material_maker_import_structure.cpp
    test_material_maker_type_map.cpp
    test_sdf_texgen_names.cpp
    test_target_size.cpp
    test_texture_graph_expressions.cpp
    test_texture_graph_ungroup.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../bake_key.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../bake_schedule.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../block_family.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../embedded_descriptor.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../graph_editor/embedded_group.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../graph_editor/group_boundary.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../material_maker_expression.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../material_maker_file.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../material_maker_import.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../material_maker_import_structure.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../material_maker_type_map.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../texture_embedded_group.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../texture_graph_expressions.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../texture_graph_ungroup.cpp
    # The editor sources under test are compiled directly into the test executable (the editor is an executable, not a library).
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/texture_node_descriptors.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/texture_node_includes.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/texture_target_size.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/texture_target_tables.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/descriptors/texture_nodes_generators.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/descriptors/texture_nodes_gradients.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/descriptors/texture_nodes_patterns.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/descriptors/texture_nodes_filters.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/descriptors/texture_nodes_transforms.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/descriptors/texture_nodes_color.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/descriptors/texture_nodes_channels.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/descriptors/texture_nodes_utility.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/descriptors/texture_nodes_filters_small.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/descriptors/texture_nodes_filters_sampling.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/descriptors/texture_nodes_patterns_more.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/descriptors/texture_nodes_sdf_shapes_a.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/descriptors/texture_nodes_sdf_shapes_b.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/descriptors/texture_nodes_sdf_operators.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/descriptors/texture_nodes_fill.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/descriptors/texture_nodes_bricks_more.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/descriptors/texture_nodes_tilers.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/descriptors/texture_nodes_variations.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/descriptors/texture_nodes_point_lists.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/descriptors/texture_nodes_groups_plain.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/descriptors/texture_nodes_groups_blur.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/descriptors/texture_nodes_groups_height.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/descriptors/texture_nodes_groups_warp.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/descriptors/texture_nodes_groups_noise.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/descriptors/texture_nodes_groups_iterate.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/descriptors/texture_nodes_shapes_3d.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/descriptors/texture_nodes_workflow.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/descriptors/texture_nodes_values.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../nodes/descriptors/texture_nodes_legacy.cpp
)

# "texture_graph/nodes/..." is reached relative to the editor source root, "scene/generated/..." relative to its build root.
target_include_directories(${_target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../.. ${_codegen_out}/../..)
# block_family.cpp includes a scene/generated header.
add_dependencies(${_target} editor_scene_codegen)

target_link_libraries(${_target}
    PRIVATE
        erhe::codegen
        erhe::dataformat
        erhe::graph
        erhe::hash
        erhe::property
        erhe::sdf
        erhe::texgen
        fmt::fmt
        GTest::gtest
        nlohmann_json::nlohmann_json
)

target_compile_definitions(${_target} PRIVATE
    "ERHE_TEXTURE_LIBRARY_DIR=\"${CMAKE_SOURCE_DIR}/res/editor/texture_graph/library\""
    "ERHE_TEXTURE_GRAPH_TEST_FIXTURES_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/fixtures\""
)

erhe_target_settings(${_target} "erhe/tests")

add_dependencies(erhe_tests ${_target})

erhe_add_test(${_target})
