set(_target "erhe_scene_tests")
add_executable(${_target}
    main.cpp
    test_animation_apply.cpp
    test_animation_clip_edit.cpp
    test_animation_edit.cpp
    test_animation_evaluator.cpp
    test_animation_light_camera.cpp
    test_animation_sampler.cpp
    test_animation_sequence.cpp
    test_camera_light_prims.cpp
    test_camera_properties.cpp
    test_curve_prims.cpp
    test_gprim_display_color.cpp
    test_gprim_double_sided.cpp
    test_imported_defaults.cpp
    test_instance_override_material.cpp
    test_instance_override_nested.cpp
    test_layout_properties.cpp
    test_layout_system.cpp
    test_light_frame.cpp
    test_light_properties.cpp
    test_lod_system.cpp
    test_mesh_primitive_material.cpp
    test_mesh_prims.cpp
    test_node_computed.cpp
    test_node_expressions.cpp
    test_node_identity.cpp
    test_node_properties.cpp
    test_node_systems.cpp
    test_optimized_variant_invalidation.cpp
    test_prim_inheritance.cpp
    test_prim_levels.cpp
    test_pvs_database.cpp
    test_resource_prim_tokens.cpp
    test_scene_properties.cpp
    test_scope_prims.cpp
    test_shared_skin_registration.cpp
    test_transform_observers.cpp
    test_wind_response.cpp
    test_world_space_flag.cpp
    test_xform_op_stack.cpp
)

target_link_libraries(${_target}
    PRIVATE
        erhe::scene
        erhe::log
        erhe::math
        GTest::gtest
)

erhe_target_settings(${_target} "erhe/tests")

erhe_add_test(${_target})
add_dependencies(erhe_tests ${_target})
