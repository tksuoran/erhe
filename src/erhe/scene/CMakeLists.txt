set(_target "erhe_scene")
add_library(${_target})
add_library(erhe::scene ALIAS ${_target})
erhe_target_sources_grouped(
    ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
    erhe_scene/animation.cpp
    erhe_scene/animation.hpp
    erhe_scene/animation_clip_edit.cpp
    erhe_scene/animation_clip_edit.hpp
    erhe_scene/animation_edit.cpp
    erhe_scene/animation_edit.hpp
    erhe_scene/animation_evaluator.cpp
    erhe_scene/animation_evaluator.hpp
    erhe_scene/animation_sequence.cpp
    erhe_scene/animation_sequence.hpp
    erhe_scene/boundable.cpp
    erhe_scene/boundable.hpp
    erhe_scene/camera.cpp
    erhe_scene/camera.hpp
    erhe_scene/camera_snapshot.cpp
    erhe_scene/camera_snapshot.hpp
    erhe_scene/curve.cpp
    erhe_scene/curve.hpp
    erhe_scene/draw_mode_description.cpp
    erhe_scene/draw_mode_description.hpp
    erhe_scene/gprim.cpp
    erhe_scene/gprim.hpp
    erhe_scene/imageable.cpp
    erhe_scene/imageable.hpp
    erhe_scene/instance_override.cpp
    erhe_scene/instance_override.hpp
    erhe_scene/layout.cpp
    erhe_scene/layout.hpp
    erhe_scene/layout_system.cpp
    erhe_scene/layout_system.hpp
    erhe_scene/light.cpp
    erhe_scene/light.hpp
    erhe_scene/light_frustum_fit.cpp
    erhe_scene/light_frustum_fit.hpp
    erhe_scene/light_snapshot.cpp
    erhe_scene/light_snapshot.hpp
    erhe_scene/lod.cpp
    erhe_scene/lod.hpp
    erhe_scene/lod_system.cpp
    erhe_scene/lod_system.hpp
    erhe_scene/mesh.cpp
    erhe_scene/mesh.hpp
    erhe_scene/mesh_raytrace.cpp
    erhe_scene/mesh_raytrace.hpp
    erhe_scene/node.cpp
    erhe_scene/node.hpp
    erhe_scene/node_system.cpp
    erhe_scene/node_system.hpp
    erhe_scene/physics_description.hpp
    erhe_scene/point_instancer.cpp
    erhe_scene/point_instancer.hpp
    erhe_scene/pvs_database.cpp
    erhe_scene/pvs_database.hpp
    erhe_scene/projection.cpp
    erhe_scene/projection.hpp
    erhe_scene/scene.cpp
    erhe_scene/scene.hpp
    erhe_scene/scene_host.cpp
    erhe_scene/scene_host.hpp
    erhe_scene/scene_log.cpp
    erhe_scene/scene_log.hpp
    erhe_scene/skin.cpp
    erhe_scene/skin.hpp
    erhe_scene/transform.cpp
    erhe_scene/transform.hpp
    erhe_scene/transform_observer.cpp
    erhe_scene/transform_observer.hpp
    erhe_scene/trs_transform.cpp
    erhe_scene/trs_transform.hpp
    erhe_scene/wind_response.cpp
    erhe_scene/wind_response.hpp
    erhe_scene/xform.cpp
    erhe_scene/xform.hpp
    erhe_scene/xform_op.cpp
    erhe_scene/xform_op.hpp
)

target_include_directories(${_target} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

target_link_libraries(
    ${_target}
    PUBLIC
        erhe::item
        erhe::math
        erhe::primitive
        erhe::profile
        glm::glm-header-only
    PRIVATE
        erhe::hash
        erhe::utility
        erhe::log
        fmt::fmt
)

erhe_target_settings(${_target} "erhe")

if (${ERHE_BUILD_TESTS} STREQUAL "ON")
    add_subdirectory(test)
endif ()
