set(_target "editor_ik_solver_tests")
add_executable(${_target}
    main.cpp
    # The editor sources under test are compiled directly into the test
    # executable: the editor itself is an executable, so there is no editor
    # library to link against. ik_solver.cpp is pure (glm + std only);
    # ik_properties.cpp and rig_properties.cpp (Ik.rest_rotation defaults to
    # Rig.rest_rotation) need erhe::scene (their registered properties), and
    # rig_properties.cpp the Rig.tail default (rig/bone_tail.cpp).
    # tools/channel_brush.cpp and amount_scale.cpp are pure (glm + std only).
    ${CMAKE_CURRENT_SOURCE_DIR}/../amount_scale.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../ik_solver.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../rig/bone_tail.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../scene/ik_properties.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../scene/rig_properties.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../tools/channel_brush.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../tools/joint_visualization.cpp
    test_amount_scale.cpp
    test_channel_brush.cpp
    test_ik_properties.cpp
    test_ik_solver.cpp
    test_ik_swing_boundary.cpp
    test_joint_visualization.cpp
)

# "transform/ik_solver.hpp" is reached relative to the editor source root.
target_include_directories(${_target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../..)

target_link_libraries(${_target}
    PRIVATE
        erhe::physics
        erhe::scene
        erhe::log
        glm::glm-header-only
        GTest::gtest
)

erhe_target_settings(${_target} "erhe/tests")

add_dependencies(erhe_tests ${_target})

erhe_add_test(${_target})
