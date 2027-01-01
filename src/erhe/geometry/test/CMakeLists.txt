set(_target "erhe_geometry_tests")
add_executable(${_target}
    main.cpp
    test_bevel_edges.cpp
    test_bridge_loops.cpp
    test_capsule.cpp
    test_catmull_clark_crease.cpp
    test_catmull_clark_texcoord_seam.cpp
    test_chamfer_diagnostics.cpp
    test_chamfer_self_intersection.cpp
    test_clip_tile_tree.cpp
    test_connect_vertices.cpp
    test_component_selection_remap.cpp
    test_convex_hull.cpp
    test_conway_texcoord_seam.cpp
    test_corner_frame.cpp
    test_csg.cpp
    test_dissolve.cpp
    test_edge_sharpness.cpp
    test_edit_mesh.cpp
    test_facet_tags.cpp
    test_extrude_faces.cpp
    test_fill.cpp
    test_flip_facets.cpp
    test_geogram_input.cpp
    test_geometry_operation.cpp
    test_geometry_serialization.cpp
    test_geometry_transform.cpp
    test_inset_faces.cpp
    test_knife_cut.cpp
    test_lattice_deform.cpp
    test_merge_vertices.cpp
    test_mirror.cpp
    test_shell.cpp
    test_mesh_clearance.cpp
    test_mesh_report.cpp
    test_plane_intersection.cpp
    test_region_2d.cpp
    test_region_triangulate.cpp
    test_selective_operation_normals.cpp
    test_remesh.cpp
    test_repair.cpp
    test_selection_rule.cpp
    test_smooth_vertices.cpp
    test_shape_texcoords.cpp
    test_sphere.cpp
    test_split_components.cpp
    test_subdivide_edges.cpp
    test_subdivision_chain.cpp
    test_sweep.cpp
    test_timing_harness.cpp
    test_topology_walkers.cpp
    test_transform_mesh.cpp
)

target_link_libraries(${_target}
    PRIVATE
        erhe::geometry
        erhe::log
        erhe::math
        erhe::profile
        GTest::gtest
)

erhe_target_settings(${_target} "erhe/tests")

erhe_add_test(${_target})
add_dependencies(erhe_tests ${_target})
