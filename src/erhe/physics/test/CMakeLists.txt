set(_target "erhe_physics_tests")
add_executable(${_target}
    main.cpp
    test_body_activation.cpp
    test_character.cpp
    test_collision_filter_properties.cpp
    test_joint_drives.cpp
    test_joint_limits.cpp
    test_joint_reach.cpp
    test_joint_settings_properties.cpp
    test_motion_mode_change.cpp
    test_overlap_query.cpp
    test_rigid_body_shape_swap.cpp
    test_scene_queries.cpp
    test_six_dof_classifier.cpp
    test_world_gravity.cpp
)

# The limits each backend enforces (erhe::physics::get_enforced_joint_limits).
if (${ERHE_PHYSICS_LIBRARY} STREQUAL "jolt")
    target_sources(${_target} PRIVATE test_convex_hull_jolt.cpp test_enforced_joint_limits_jolt.cpp test_penetration_depth_jolt.cpp test_shape_scale_jolt.cpp)
endif ()

# Box3d_world internals (collision filter interning, hull point generation,
# six-DOF joint classification, shape descriptors) and the activation and sensor
# events that Box3d_world synthesizes itself.
if (${ERHE_PHYSICS_LIBRARY} STREQUAL "box3d")
    target_sources(${_target}
        PRIVATE
            test_collision_filter_table.cpp
            test_enforced_joint_limits_box3d.cpp
            test_hull_builder.cpp
            test_shape_descriptor.cpp
            test_world_events.cpp
    )
endif ()

target_link_libraries(${_target}
    PRIVATE
        erhe::physics
        erhe::file
        erhe::item
        erhe::property
        erhe::log
        erhe::profile
        erhe::verify
        glm::glm-header-only
        GTest::gtest
)

erhe_target_settings(${_target} "erhe/tests")

include(GoogleTest)
gtest_discover_tests(${_target})
add_dependencies(erhe_tests ${_target})
