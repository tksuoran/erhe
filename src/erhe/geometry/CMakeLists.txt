set(_target "erhe_geometry")
add_library(${_target})
add_library(erhe::geometry ALIAS ${_target})
erhe_target_sources_grouped(
    ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
    erhe_geometry/corner_frame.cpp
    erhe_geometry/corner_frame.hpp
    erhe_geometry/edit_mesh.cpp
    erhe_geometry/edit_mesh.hpp
    erhe_geometry/geometry.cpp
    erhe_geometry/geometry.hpp
    erhe_geometry/geometry_log.cpp
    erhe_geometry/geometry_log.hpp
    erhe_geometry/geogram_format.hpp
    erhe_geometry/geogram_input.cpp
    erhe_geometry/geogram_input.hpp
    erhe_geometry/geometry_progress.cpp
    erhe_geometry/geometry_progress.hpp
    erhe_geometry/geometry_serialization.cpp
    erhe_geometry/geometry_serialization.hpp
    erhe_geometry/geometry_tangents.cpp
    erhe_geometry/normal_style.hpp
    erhe_geometry/plane_intersection.cpp
    erhe_geometry/plane_intersection.hpp
    erhe_geometry/self_intersection.cpp
    erhe_geometry/self_intersection.hpp
    erhe_geometry/topology.cpp
    erhe_geometry/topology.hpp

    erhe_geometry/operation/csg/boolean_mode.hpp
    erhe_geometry/operation/csg/difference.cpp
    erhe_geometry/operation/csg/difference.hpp
    erhe_geometry/operation/csg/intersection.cpp
    erhe_geometry/operation/csg/intersection.hpp
    erhe_geometry/operation/csg/union.cpp
    erhe_geometry/operation/csg/union.hpp

    erhe_geometry/operation/conway/ambo.cpp
    erhe_geometry/operation/conway/ambo.hpp
    erhe_geometry/operation/conway/chamfer_old.cpp
    erhe_geometry/operation/conway/chamfer_old.hpp
    erhe_geometry/operation/conway/chamfer3.cpp
    erhe_geometry/operation/conway/chamfer3.hpp
    erhe_geometry/operation/conway/dual.cpp
    erhe_geometry/operation/conway/dual.hpp
    erhe_geometry/operation/conway/gyro.cpp
    erhe_geometry/operation/conway/gyro.hpp
    erhe_geometry/operation/conway/join.cpp
    erhe_geometry/operation/conway/join.hpp
    erhe_geometry/operation/conway/kis.cpp
    erhe_geometry/operation/conway/kis.hpp
    erhe_geometry/operation/conway/meta.cpp
    erhe_geometry/operation/conway/meta.hpp
    erhe_geometry/operation/conway/subdivide.cpp
    erhe_geometry/operation/conway/subdivide.hpp
    erhe_geometry/operation/conway/truncate.cpp
    erhe_geometry/operation/conway/truncate.hpp

    erhe_geometry/operation/subdivision/catmull_clark_subdivision.cpp
    erhe_geometry/operation/subdivision/catmull_clark_subdivision.hpp
    erhe_geometry/operation/subdivision/sqrt3_subdivision.cpp
    erhe_geometry/operation/subdivision/sqrt3_subdivision.hpp

    erhe_geometry/operation/bake_transform.cpp
    erhe_geometry/operation/bake_transform.hpp
    erhe_geometry/operation/bevel_edges.cpp
    erhe_geometry/operation/bevel_edges.hpp
    erhe_geometry/operation/bridge_loops.cpp
    erhe_geometry/operation/bridge_loops.hpp
    erhe_geometry/operation/clip_tile_tree.cpp
    erhe_geometry/operation/clip_tile_tree.hpp
    erhe_geometry/operation/connect_vertices.cpp
    erhe_geometry/operation/connect_vertices.hpp
    erhe_geometry/operation/dissolve.cpp
    erhe_geometry/operation/dissolve.hpp
    erhe_geometry/operation/edit_mesh_operation.cpp
    erhe_geometry/operation/edit_mesh_operation.hpp
    erhe_geometry/operation/fill.cpp
    erhe_geometry/operation/fill.hpp
    erhe_geometry/operation/flip_facets.cpp
    erhe_geometry/operation/flip_facets.hpp
    erhe_geometry/operation/generate_frame_field_tangents.cpp
    erhe_geometry/operation/generate_frame_field_tangents.hpp
    erhe_geometry/operation/generate_tangents.cpp
    erhe_geometry/operation/generate_tangents.hpp
    erhe_geometry/operation/geometry_operation.cpp
    erhe_geometry/operation/geometry_operation.hpp
    erhe_geometry/operation/inset_faces.cpp
    erhe_geometry/operation/inset_faces.hpp
    erhe_geometry/operation/knife_cut.cpp
    erhe_geometry/operation/knife_cut.hpp
    erhe_geometry/operation/lattice_deform.cpp
    erhe_geometry/operation/lattice_deform.hpp
    erhe_geometry/operation/make_atlas.cpp
    erhe_geometry/operation/make_atlas.hpp
    erhe_geometry/operation/merge_faces.cpp
    erhe_geometry/operation/merge_faces.hpp
    erhe_geometry/operation/merge_vertices.cpp
    erhe_geometry/operation/merge_vertices.hpp
    erhe_geometry/operation/subdivide_edges.cpp
    erhe_geometry/operation/subdivide_edges.hpp
    erhe_geometry/operation/smooth_vertices.cpp
    erhe_geometry/operation/smooth_vertices.hpp
    erhe_geometry/operation/split_components.cpp
    erhe_geometry/operation/split_components.hpp
    erhe_geometry/operation/normalize.cpp
    erhe_geometry/operation/normalize.hpp
    erhe_geometry/operation/smooth_normals.cpp
    erhe_geometry/operation/smooth_normals.hpp
    erhe_geometry/operation/operation_timing.cpp
    erhe_geometry/operation/operation_timing.hpp
    erhe_geometry/operation/project_texcoords.cpp
    erhe_geometry/operation/project_texcoords.hpp
    erhe_geometry/operation/remesh.cpp
    erhe_geometry/operation/remesh.hpp
    erhe_geometry/operation/repair.cpp
    erhe_geometry/operation/repair.hpp
    erhe_geometry/operation/reverse.cpp
    erhe_geometry/operation/reverse.hpp
    erhe_geometry/operation/triangulate.cpp
    erhe_geometry/operation/triangulate.hpp

    erhe_geometry/shapes/box.cpp
    erhe_geometry/shapes/box.hpp
    erhe_geometry/shapes/grid_count.cpp
    erhe_geometry/shapes/grid_count.hpp
    erhe_geometry/shapes/capsule.cpp
    erhe_geometry/shapes/capsule.hpp
    erhe_geometry/shapes/cone.cpp
    erhe_geometry/shapes/cone.hpp
    erhe_geometry/shapes/convex_hull.cpp
    erhe_geometry/shapes/convex_hull.hpp
    erhe_geometry/shapes/disc.cpp
    erhe_geometry/shapes/disc.hpp
    erhe_geometry/shapes/regular_polygon.cpp
    erhe_geometry/shapes/regular_polygon.hpp
    erhe_geometry/shapes/regular_polyhedron.cpp
    erhe_geometry/shapes/regular_polyhedron.hpp
    erhe_geometry/shapes/sphere.cpp
    erhe_geometry/shapes/sphere.hpp
    erhe_geometry/shapes/sweep.cpp
    erhe_geometry/shapes/sweep.hpp
    erhe_geometry/shapes/torus.cpp
    erhe_geometry/shapes/torus.hpp
    mikktspace/mikktspace.cpp
    mikktspace/mikktspace.hpp
)

target_include_directories(${_target} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

target_link_libraries(${_target}
    PUBLIC
        fmt::fmt
        geogram
        glm::glm-header-only
        erhe::math
    PRIVATE
        erhe::log
        erhe::profile
        erhe::verify
)

erhe_target_settings(${_target} "erhe")
erhe_optimize_target_in_debug(${_target})

if (${ERHE_BUILD_TESTS} STREQUAL "ON")
    add_subdirectory(test)
endif ()
