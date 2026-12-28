set(_target "editor_asset_tests")
add_executable(${_target}
    main.cpp
    # The editor source under test is compiled directly into the test
    # executable: the editor itself is an executable, so there is no editor
    # library to link against.
    ${CMAKE_CURRENT_SOURCE_DIR}/../asset_archive.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../asset_download.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../asset_paths.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../derived_data_cache.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../editor_asset.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../editor_asset_load.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../local_mesh_items.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../item_keys.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../graph_program_item.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../geometry_graph/graph_mesh_bake_item.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../graph_editor/preview_texture_size.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../prepared_asset.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../prepared_status.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../editor_log.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../pending_item_removals.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../operations/center_transform.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../operations/compound_operation.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../operations/operation.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../operations/live_edit.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../operations/operation_group.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../operations/operation_record.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../operations/saved_point.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../operations/operation_stack_selection.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../scene/world_space_validity.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../graphics/texture_file_decode.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../windows/item_tree_state_store.cpp
    test_asset_archive.cpp
    test_asset_download.cpp
    test_asset_paths.cpp
    test_center_transform.cpp
    test_derived_data_cache.cpp
    test_editor_asset.cpp
    test_editor_asset_load.cpp
    test_pending_item_removals.cpp
    test_free_undone_loads.cpp
    test_operation_group.cpp
    test_item_keys.cpp
    test_item_tree_state_store.cpp
    test_json_read.cpp
    test_graph_mesh_bake_item.cpp
    test_preview_texture_size.cpp
    test_prepared_asset.cpp
    test_prepared_status.cpp
    test_texture_file_decode.cpp
    test_world_space_validity.cpp
)

# app_message.hpp (for Removed_items) is reached as "app_message.hpp", which
# only the editor target has on its include path.
target_include_directories(${_target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../.. ${_codegen_out}/../..)
# test_item_keys.cpp includes a scene/generated header.
add_dependencies(${_target} editor_scene_codegen)

target_link_libraries(${_target}
    PRIVATE
        erhe::asset_store
        erhe::codegen
        erhe::dataformat
        erhe::defer
        erhe::item
        erhe::file
        erhe::geometry
        erhe::gltf
        erhe::graphics
        erhe::math
        erhe::primitive
        erhe::raytrace
        erhe::scene
        erhe::time
        erhe::log
        erhe::verify
        GTest::gtest
        httplib::httplib
        miniz
        nlohmann_json::nlohmann_json
        simdjson::simdjson
        Taskflow
)

erhe_target_settings(${_target} "erhe/tests")

erhe_add_test(${_target})
add_dependencies(erhe_tests ${_target})
