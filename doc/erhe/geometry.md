# erhe_geometry

Stability: mostly stable

## Purpose
Polygon mesh geometry library built on Geogram. Provides a `Geometry` class wrapping
`GEO::Mesh` with typed attribute handling, mesh processing (normals, tangents, tex coords),
Conway polyhedron operators, subdivision (Catmull-Clark, sqrt3), CSG (experimental via
Geogram), and primitive shape generators.

## Key Types
- `Geometry` -- Main class wrapping `GEO::Mesh` with named attributes, connectivity queries, processing flags, and AABB computation.
- `Index_lists` -- Compressed index lists keyed by an element index (offsets + one flat index array), built in two passes (count, then add in the same order). `Geometry` keeps its vertex-to-corners, vertex-to-edges and edge-to-facets tables in this form and `get_vertex_corners()` / `get_vertex_edges()` / `get_edge_facets()` return a `std::span<const GEO::index_t>` into them, valid until the next `update_connectivity()` / `build_edges()`. A `std::vector` per vertex made `process()` heap-bound: with many worker threads processing meshes at once (editor brush build, async mesh operations) the per-vertex allocations dominated and contended on the heap.
- `Mesh_attributes` -- Typed wrappers (`Attribute_present<T>`) for all standard vertex/corner/facet attributes (normals, tangents, tex coords, colors, joint data, IDs).
- `Attribute_present<T>` -- Binds a `GEO::Attribute<T>` with a presence flag per element.
- `Attribute_descriptor` -- Describes an attribute's name, transform mode, and interpolation mode.
- `Geometry_operation` -- Base class for operations that transform a source geometry into a destination. `post_processing()` ends with `propagate_edge_sharpness_identity()`, which carries `edge_sharpness` to each destination edge whose two vertices derive with weight 1 from the two vertices of one source edge (`doc/erhe/subdivision_crease_edges.md`, "Which operations carry creases").
- `Mesh_info` / `Mesh_serials` -- Statistics and change-tracking for mesh data.

## Public API
- `Geometry::get_byte_count()` -- Heap bytes of the mesh, its attributes (allocated capacity of every Geogram attribute store) and the connectivity lists; Geogram's index arrays are counted by element count. Not counted: allocator overhead, the name, debug texts and lines.
- `Geometry(name)` then `geometry.process(flags)` -- Create and process a mesh.
- `geometry.get_mesh()` -- Access the underlying `GEO::Mesh`.
- `geometry.get_attributes()` -- Access typed attribute wrappers.
- Shape generators: `shapes::make_box()`, `shapes::make_sphere()`, `shapes::make_capsule()`, `shapes::make_torus()`, `shapes::make_cone()`, `shapes::make_disc()`, `shapes::make_icosahedron()`, etc.
- Conway operators: `ambo`, `chamfer`, `dual`, `gyro`, `join`, `kis`, `meta`, `subdivide`, `truncate`.
- Subdivision: `catmull_clark_subdivision`, `sqrt3_subdivision`.
- CSG: `difference`, `intersection`, `union_` (experimental).
- Utilities: `compute_facet_normals()`, `compute_mesh_tangents()`, `triangulate()`, `normalize()`, `reverse()`, `bake_transform()`.
- `erhe_geometry/geogram_format.hpp` -- `fmt::formatter` specializations for the Geogram vector types (`GEO::vec2f` ... `GEO::vec4`); `erhe::log` stays free of Geogram.
- Convex hulls: `make_convex_hull(const GEO::Mesh& source, GEO::Mesh& destination)` and `shapes::make_convex_hull(GEO::Mesh& mesh, const std::vector<glm::vec3>& points)` (the latter delegates to the former). Both return `false` for a point set that spans no volume; see the convex hull note below. The hull is a closed triangle mesh wound counter-clockwise seen from outside, and equal points give an identical mesh: each triangle starts at its lowest vertex and the triangles are sorted, whatever order geogram's Delaunay inserted the points in.
- Topology walkers (`erhe_geometry/topology.hpp`): `walk_edge_loop()`, `walk_edge_ring()`, `walk_face_loop()`, `walk_boundary_loop()` and `walk_connected_region()` follow the Blender selection rules stated in `doc/plans/mesh_modeling.md` section 4.1. They require a `Geometry` processed with `process_flag_connect | process_flag_build_edges`, take a seed edge (seed vertices for the connected region), and fill a caller-owned vector (cleared, capacity kept) end to end: edge indices, facet indices for the face loop, vertex indices in flood order for the connected region. A closed loop or ring (`Walk_shape::closed`) lists each element once, starting at the seed. `Edge_loop_delimit` (`crease`, `outer_corners`) and `Region_delimit` (`crease`, `winding`) select where a walk stops; an edge is a crease when its `edge_sharpness` is above 0. An interior seed edge with an end vertex of valence 3 and three facets has a hub when its largest facet has more than four corners: the loop then follows that facet's edges through valence-3 vertices, stopping at a missing, visited or boundary edge (a cap edge of a pentagonal prism loops around the pentagon); without a hub a valence-3 vertex ends the loop. Visited sets live in per-thread scratch, so a steady-state walk allocates nothing. `get_outline_edges()` gives the edges where a set of facets ends, by the rule `is_outline_edge()` that the selection rule `select_outline()` has too.
- `Edit_mesh` (`erhe_geometry/edit_mesh.hpp`) -- A mutable polygon mesh scratch on which modeling operations compose local edits (`doc/plans/mesh_modeling.md` D2). `load()` copies a `Geometry` with edge connectivity: vertices (position, provenance as weighted source vertices), facets (corners with provenance as weighted source corners, one source facet), edges keyed by their canonical vertex pair (facet list, optional sharpness, wire edges allowed) and per-vertex facet and edge lists. Deleted elements are tombstoned, so handles stay valid until emission. The primitives, each keeping the adjacency current: `split_edge(edge, t)` (a new vertex and corners weighted `1 - t` / `t` on the edge's first / second vertex), `split_facet(facet, corner_a, corner_b)`, `split_facet_edgenet(facet, edges)` (chords and chains through interior vertices added with `add_vertex()`; dangling edges are dropped; a floating island is connected to the boundary by two non-crossing edges from its nearest vertex pairs, so no facet repeats a vertex; interior corners take mean value coordinate weights of the facet's corners), `join_facets(region)` / `join_facet_pair(edge)` (an edge-connected region with one manifold boundary loop, else a `Join_result` failure and no change), `collapse_vertex(v)` (two edges joined, sharpness the larger), `weld_vertices(merges)` (the weld core of the plan's section 4.4), `separate_vertex(v, edges)` (rip into one vertex per fan), `delete_elements(elements, Delete_context)` (the five contexts of section 4.3), `create_facet(vertices, reference_facet)`, `create_facet_from_corners(corners, source_facet)` (explicit corner provenance), `set_facet_vertices(facet, vertices)` (moves a facet's corners onto other vertices, removing the edges left without facets), `set_corner_sources(facet, corner, sources)` and `reverse_facet(facet)` (the corners in the opposite order, the first corner first, each corner keeping its vertex and provenance). The free functions `compute_mean_value_weights()` and `compute_newell_normal()` are the polygon helpers the primitives use.
- `operation::Geometry_operation::remap_component_selection(src, dst)` -- Carries a component selection through a built operation: a facet maps to the destination facets whose provenance names it, a vertex to its destination image, an edge to the destination sub-edges along it (endpoint images and inserted split vertices), each sub-edge kept only when the destination has that edge (when the destination has an edge table), so a merged or dissolved edge is not reported while its surviving endpoints are.
- `operation::Edit_mesh_operation` -- A `Geometry_operation` holding an `Edit_mesh` loaded from its source. A subclass's `build()` runs primitives on `m_edit_mesh` and calls `emit()`, which writes the live elements into the destination (one `create_vertices(n)`, one polygon per facet) and records every vertex, corner and facet provenance, so attributes interpolate from the source and `remap_component_selection()` maps a source vertex to the destination vertex whose provenance is that vertex with weight 1 and a source facet to the destination facets carrying it. The scratch positions are written after interpolation, the destination is processed with `structural_post_process_flags`, then each scratch edge's sharpness is written to its destination edge. A wire edge has no destination edge; a loose vertex is emitted.
- Delete and dissolve (`erhe_geometry/operation/dissolve.hpp`, `doc/plans/mesh_modeling.md` section 4.3), each an `Edit_mesh_operation` taking a source selection and an optional `Component_remap`: `delete_components(source, destination, selection, Delete_context)` deletes the vertices, edges or facets of the selection per `Edit_mesh::delete_elements()`; `dissolve_faces(..., selected_facets, Dissolve_faces_options{dissolve_vertices})` joins each edge-connected group of selected facets (a group whose join fails stays) and optionally collapses the vertices the joins left with two edges; `dissolve_edges(..., selected_edges, Dissolve_edges_options{dissolve_vertices, preserve_quads, angle_threshold_degrees, face_split})` joins the facet pair of each selected manifold edge, then collapses end vertices left with two edges whose edge angle is below the threshold, except a vertex with more than one selected edge that touches an unselected facet and, with `preserve_quads`, the corners of a triangle pair; `dissolve_vertices(..., selected_vertices, Dissolve_vertices_options{face_split, boundary_tear})` joins the facet pairs around each selected vertex with three or more edges, collapses it when two edges remain and deletes it when none do (`face_split` first splits off its corner in each surrounding facet, `boundary_tear` separates a boundary vertex into one vertex per facet and collapses each); `dissolve_limited(..., selection_or_nullptr, Dissolve_limited_options{angle_limit_degrees, dissolve_boundaries, delimit_winding, delimit_crease})` joins manifold edges in increasing dihedral angle below the limit, re-scoring the joined facet's edges, then collapses two-valent vertices in increasing edge angle below the limit whose collapse keeps every adjacent corner convex. The edge angle of a two-valent vertex is the plain angle between its two edges (0 when collinear).
- Merge (`erhe_geometry/operation/merge_vertices.hpp`, `doc/plans/mesh_modeling.md` section 4.4), each an `Edit_mesh_operation` that maps vertices to survivors and runs `Edit_mesh::weld_vertices()`, taking an optional `Component_remap` (the survivor is selected when any vertex of its cluster was): `merge_vertices(source, destination, selection, Merge_vertices_options{type, position, merge_uvs})` merges the selection's vertices (with the endpoints of its edges and the vertices of its facets) - `Merge_type::at_center` / `at_position` keep the lowest selected vertex, moved to the mean or to `position` (mesh-local), `at_first` / `at_last` keep the lowest / highest selected vertex index in place (a selection has no history order), `collapse` merges each connected island of the selected edges (the selection's edges, its facets' edges, the edges between its vertices) into the island's lowest vertex at the island mean; at center, at position and collapse give the survivor the whole cluster as provenance with equal weights, so vertex attributes average, the others list the other members with weight 0; `merge_uvs` writes the midpoint of the per-component extent of the merged vertices' source corner texcoords to every corner of the survivor (per channel, per island). `merge_by_distance(source, destination, selection_or_nullptr, Merge_by_distance_options{threshold, use_centroid, include_unselected})` clusters the selected vertices (every vertex for `nullptr`) with the in-tree octree radius search (`operation/octree.hpp`) into connected components of the strictly-closer-than-threshold relation; a pair keeps the lower index, a larger cluster the vertex nearest its centroid; `use_centroid` moves the survivor to the cluster mean and averages the vertex attributes; `include_unselected` lets unselected vertices join a selected vertex's cluster, and then the survivor is chosen among them and stays in place. `Edit_mesh::set_vertex_sources()` and `Edit_mesh_operation::get_emitted_vertex()` serve these operations.
- Subdivide edges (`erhe_geometry/operation/subdivide_edges.hpp`, `doc/plans/mesh_modeling.md` section 4.5), an `Edit_mesh_operation`: `subdivide_edges(source, destination, selected_edges, Subdivide_edges_options{cuts, smoothness, only_quads}, result, remap)` splits every selected edge (source vertex pairs) `cuts` times at `(k + 1) / (cuts + 1)` and fills each facet by the pattern of its split edges, recorded before the splits: a quad with two opposite split edges connects the cuts pairwise, two adjacent ones nest around the shared corner plus one corner-to-corner edge, three connect the opposite pair and join the middle edge's cuts to the nearer end of the last connecting edge (quads and triangles, no new vertex), four build a `(cuts + 2)` vertex grid (interior vertices on the Coons patch of the four runs, bilinear provenance over the corners, split with `split_facet_edgenet()`); a triangle with one split edge fans the cuts to the opposite corner, with three builds a triangular lattice; any other facet with two split edges connects the two runs pairwise; a facet whose split edges meet collinearly, or a non-quad under `only_quads`, keeps the new vertices on its boundary. `smoothness` moves each cut toward a cubic Hermite curve whose end tangents are the edge projected onto the endpoints' tangent planes (source vertex normals, else facet-averaged). The optional `Subdivide_edges_result` lists the inner elements in destination indices (cut and interior vertices, the edges the fills created, the facets a fill split); the remap maps a selected edge to its split halves (the cut vertices are registered as the edge's split midpoints). `get_selection_edges()` derives the edge set from a `Geometry_component_selection` of any mode.
- Inset faces (`erhe_geometry/operation/inset_faces.hpp`), an `Edit_mesh_operation`: `inset_faces(source, destination, selected_facets, Inset_faces_options, result, remap)` puts a rim of new facets inside the outline of the selected facets together (region) or of each flat face (individual), and moves what is inside by a depth.
  The rules are in "Inset" below, the limit of the thickness and the clamp in "Inset limit".
- Extrude faces (`erhe_geometry/operation/extrude_faces.hpp`): `extrude_faces(source, destination, selected_facets, Extrude_faces_options{mode, distance, direction, overlap}, Extrude_faces_result*)`, and its two steps for a caller that moves the vertices itself, `detach_facets_with_walls()` and `finish_detached_walls()`. The rules are in "Extruding facets" below, the steps in "Walls of detached facets", the limit of the distance, the clamp and the turned walls in "Extrude limit".
- Bevel edges (`erhe_geometry/operation/bevel_edges.hpp`, `doc/plans/mesh_modeling.md` section 4.9, M13a and the segments and profile of M13b), an `Edit_mesh_operation`: `bevel_edges(source, destination, selected_edges, Bevel_edges_options{offset_type, amount, loop_slide, segments, profile, overlap, between}, result, remap)` bevels the selected edges (source vertex pairs); a boundary or non-manifold edge, or an edge at a vertex whose facets are not one fan, is skipped with a warning. Around each bevel vertex the fan is ordered counter-clockwise; each beveled edge has an offset line in each of its two facets (offset type `offset`: at the amount; `width`: at `amount / (2 sin(phi / 2))`, phi the angle between the edge's two in-facet perpendiculars). The wedges between two consecutive beveled edges share one new vertex: the meet of the two offset lines in their shared facet, on the one unbeveled edge between them with loop slide (the mean of where the offset lines come closest to it), else the midpoint of the offset lines' closest approach; an open fan's end span slides onto the unbeveled edge next to the beveled one, and a closed fan with one beveled edge gets a new vertex on every other edge (the two neighbours where the offset lines reach them, the rest at the amount along the edge). Every facet around a bevel vertex is rebuilt with that corner replaced by its wedge's chain of new vertices, each beveled edge becomes a quad (edge facet), three or more new vertices of one bevel vertex form a vertex facet, and the bevel vertices go. Corners interpolate the facet's original corners (linearly along the edge a new vertex lies on, else mean value coordinates); edge facets copy the original corners at their ends, vertex facets average the corners at the vertex. With `segments` n > 1 each end of a beveled edge gets a profile of n + 1 samples between its two boundary vertices B_r and B_l: with V the bevel vertex and (x, y) on the unit superellipse |x|^r + |y|^r = 1 (r = 1 / (1 - profile): 0 the straight chamfer, 0.5 the quarter circle about C = B_r + B_l - V, 1 the square corner along the original facets), spaced evenly by arc length and symmetric, sample k sits at V + (1 - y)(B_r - V) + (1 - x)(B_l - V). Each beveled edge becomes a strip of n quads; a rebuilt facet holding both ends of a profile gains its samples; two beveled edges at a closed fan share one profile; a vertex facet with fewer than three beveled edges (or on an open fan) gains the samples along its sides; three or more on a closed fan get the cutoff patch (a centre facet at the middle sample of every side, both middle samples for odd n, and per boundary vertex one triangle plus n / 2 - 1 quads up to it). Blender's adjacent-pattern grid fill (ADJ), offset adjustment, vertex bevel and miters are not built; the limit of the amount and `overlap` are in "Bevel limit", `between` (more than one new vertex where unbeveled edges lie between two beveled ones, so that the faces stay planar) in "Bevel corners". Edge sharpness: the beveled edge's is dropped, the new edges carry none, and an unbeveled ring edge a boundary vertex lies on keeps its sharpness on the shortened edge. `Bevel_edges_result` lists, in destination indices, the new vertices (profile samples included) with their directions per unit amount (every rule is linear in the amount, so a caller places them for any amount at fixed topology), the edge facets (n per beveled edge), the vertex facets (the patch facets included) and the beveled edge count; the remap selects the edge facets with their edges and vertices.
- Divide concave facets (`erhe_geometry/operation/divide_concave_facets.hpp`): `divide_concave_facets(source, destination, Divide_concave_facets_options{least_turn_sine, flat_distance}, Divide_concave_facets_result*)` puts convex facets in the place of each flat facet with a corner that is straight or points inward ("Dividing concave facets").
- Split, rip and separate (`erhe_geometry/operation/split_components.hpp`, `doc/plans/mesh_modeling.md` catalog M9), each an `Edit_mesh_operation` that never moves a position; a duplicated vertex copies its vertex's provenance and a duplicated edge keeps its sharpness. `get_selection_facets()` derives the facets of a selection of any mode (the selected facets, the facets whose vertices or edges are all selected). `split_facets(source, destination, selection, remap)` disconnects those facets: each vertex shared by a region facet and an outside facet is duplicated and the region moves onto the copy; the remap selects the region in the source selection's sets. `rip_vertices(source, destination, selection, Rip_options{direction}, remap)` tears the selection's vertices (or its edges' endpoints) along the cut (its edges and the edges between two selected vertices) into one vertex per fan (the `separate_vertex()` rule); a vertex whose cut does not split its facets is cut further, one uncut manifold edge at a time, along the edge's continuation at a run end or along the edges nearest to `direction` at a vertex without cut edges. The ripped side is the facet traversing each cut edge in the walk direction of its run (walked from the lowest end vertex), or the side toward a non-zero `direction`; ripped fans get new vertices, and the remap selects the ripped vertices and the ripped copies of the cut edges. `split_edges(source, destination, selected_edges, remap)` is that tear on an edge set without a direction. `extract_facets(source, kept, extracted, selected_facets, kept_remap, extracted_remap)` writes two results: the source without the facets (`Delete_context::faces`) and the facets alone with their vertices.
- Fill (`erhe_geometry/operation/fill.hpp`, `doc/plans/mesh_modeling.md` section 4.10, catalog M15), an `Edit_mesh_operation`: `fill_selection(source, destination, selection, Fill_result*, remap)` reads a selection of any mode (its vertices, its edges plus the edges between selected vertices, the facets of `get_selection_facets()`); only edges with fewer than two facets take part. The first case that creates anything wins: two vertices joined by the shortest boundary-edge chain between them become one n-gon (a Geometry holds no wire edges, so the edge is made only when it closes a facet; without a chain there is nothing to fill); one free vertex plus one open chain become one n-gon; edge cycles become n-gons, after one open chain is closed or two are joined end to end the way with the larger area vector (no bow-tie), else a branching net is filled by the shortest directed cycle through each edge, traversing it opposite to its facet; selected facets join per edge-connected group; three or more vertices sorted by angle in their least squares plane become one n-gon. A new facet's winding follows the shared edges' facets (majority vote, a tie by the adjacent facets' mean normal), its corners copy a neighbouring facet's corner at each vertex and its facet provenance is a neighbour's. `Fill_result` lists the new destination facets and whether anything was filled; the remap selects the new facets with their vertices and edges. Grid fill is not implemented.
- Connect vertex path (`erhe_geometry/operation/connect_vertices.hpp`, `doc/plans/mesh_modeling.md` section 4.10, catalog M16), an `Edit_mesh_operation`: `connect_vertices(source, destination, selected_vertices, remap)` splits each facet (`Edit_mesh::split_facet()`) between consecutive selected corners, skipping a corner whose two neighbours are both selected and dropping a pair of adjacent corners, a chord whose midpoint lies outside the facet (Newell-plane projection) and a chord crossing an earlier one. `connect_vertex_pair(source, destination, a, b, remap)` joins two vertices without a shared facet: a best-first search by accumulated length over the vertices on, and the edges crossed by, the plane through both vertices containing their mean vertex normal (projected perpendicular to the line; another perpendicular when it vanishes), then the crossed edges are split at the plane and consecutive path vertices connected. `connect_selection()` picks the pair form for exactly two vertices sharing no facet. The remaps select the new edges, the selected vertices and the inserted ones.
- Bridge edge loops (`erhe_geometry/operation/bridge_loops.hpp`, `doc/plans/mesh_modeling.md` section 4.10, catalog M14), an `Edit_mesh_operation`: `bridge_loops(source, destination, selection, Bridge_loops_options{connection, merge, merge_factor, twist_offset, cuts}, Bridge_loops_result*, remap)`. Selected facets are deleted and the boundaries of the deleted regions are the loops; otherwise the selected edges plus the edges between selected vertices. A loop vertex with more than two loop edges, a loop edge with two facets, fewer than two loops, or merge with unequal loops leave the source unchanged (logged). Loops are ordered by proximity and paired per `Bridge_connection` (`open_loop` 1-2, 2-3, ...; `closed_loop` also the last to the first; `loop_pairs` 1-2, 3-4, ...). The second loop of a pair is flipped by the end-to-end direction (open) or by the side of the vector between the centres its normal faces (closed); when that is indecisive, so that the facets along the two loops run opposite relative to the pairing. Closed loops take the rotation minimizing the summed rung lengths, plus the twist. Unequal counts repeat entries of the shorter loop (doubled while within the longer count, the rest spread evenly), the strip of triangles is beautified by exchanging a rung between two neighbouring single-loop steps when that shortens it, and neighbouring steps of the two loops join into quads. The winding is a vote over the loop edges (opposite to the facet that had each edge), corners copy that facet's corner on the same loop edge, and a facet that would repeat a facet or give an edge a third facet is skipped (so a plain cube's opposite faces bridge nothing). Merge welds each pair at `lerp(a, b, merge_factor)` through `Edit_mesh::weld_vertices()`. Cuts run `subdivide_edges()` on the rungs of the bridged result. `Bridge_loops_result` lists the destination bridge facets; the remap selects them with their vertices and edges (merge: the welded vertices and the edges between them).
- Flip and recalculate normals (`erhe_geometry/operation/flip_facets.hpp`, `doc/plans/mesh_modeling.md` catalog M10), an `Edit_mesh_operation` that only reverses facets (`Edit_mesh::reverse_facet()`), so every vertex, edge and facet index carries over and the remap keeps the selection: `flip_facets(source, destination, selected_facets, remap)` reverses the selected facets; `recalculate_facet_normals(source, destination, selected_facets, Normal_side, remap)` (an empty set: every facet) orients each region of those facets connected through edges with two facets: the facet farthest from the region's area-weighted centre along its own normal line faces away from the centre, and the winding propagates across the shared edges (a neighbour running a shared edge in the same direction as its oriented facet is flipped); `Normal_side::inside` inverts the region. A flipped facet's corner normals are negated, a vertex whose facets are all flipped has its vertex normal negated, and smooth vertex normals are recomputed. Smooth vertices (`erhe_geometry/operation/smooth_vertices.hpp`): `smooth_vertices(geometry, selected_vertices, Smooth_vertices_options{factor, repeat}, out_positions)` computes, without changing the geometry, the positions of the selected vertices (in set order) after `repeat` iterations that each move a vertex by `factor` toward the average of its edge-connected neighbours from the start of the iteration.
- Knife (`erhe_geometry/operation/knife_cut.hpp`, `doc/plans/mesh_modeling.md` section 4.7), an `Edit_mesh_operation` the knife tool drives point by point: `Knife_cut(source, destination, Knife_view, Knife_options{cut_through, close_polyline, vertex_tolerance_px, edge_tolerance_px, facet_tolerance_px})`, `add_point(Knife_point)`, `end_polyline()`, `close_polyline()`, `undo_last_point()`, `get_preview_segments()` and `finish(result, remap)`; `knife_cut(source, destination, view, points, options, result, remap)` is the one-shot numeric path. `Knife_view` holds, in mesh-local space, `clip_from_mesh` (a column-vector clip transform), the viewport size in pixels, the eye position and the view direction and whether the view is perspective, so the operation projects to pixels itself. A `Knife_point` is a mesh-space position snapped (`Knife_snap`) to a vertex, an edge (a vertex pair) or a facet. Each segment between consecutive points finds its hits on the cut plane through both points and the eye (perspective) or the view direction (orthographic): the two points, the vertices within `vertex_tolerance_px` of the screen segment, and the crossings of the edges of the facets straddling the plane that project onto the segment away from its ends; without `cut_through` a hit other than the two points is kept only when the ray from it toward the eye crosses no facet of the mesh that does not contain it. Hits sort along the segment (then by depth) and merge per element; per facet, consecutive hits of the facet become a cut edge unless they are one cut vertex, lie on one original edge, or their midpoint is outside the facet (concave facets), and a cut edge crossing an earlier one of the same facet splits both at a new facet point. Points form polylines: `end_polyline()` makes the next point start a new polyline (the earlier cut edges stay), `close_polyline()` adds the segment from the current polyline's last point back to its first (three points or more) and ends it, `Knife_options::close_polyline` closes the current polyline at `finish()`, and `undo_last_point()` drops the last point and replays the rest (a polyline keeping points is open again; after a polyline's only point the next point starts a new one). Nothing touches the scratch before `finish()`, which splits each original edge at its cut points in parameter order, adds each facet point as a vertex (mean value coordinate provenance), splits each cut facet with `split_facet_edgenet()` (islands joined by two connecting edges, dangling edges dropped), deletes facet points left without edges, collapses edge points left without a cut edge, and emits. `Knife_result` lists the new vertices and the destination edges along the cut; the remap maps a selected facet to its pieces and a selected edge to its halves.
- `Geometry::get_corner_edge(corner)` -- The edge of the facet edge starting at `corner` (the corner's vertex to the next corner's vertex), valid until the next `build_edges()`.
- `Geometry::get_edge(v0, v1)` -- The edge of a vertex pair (either order), or `GEO::NO_EDGE`: a scan of the lower vertex's `get_vertex_edges()` list, so it needs `build_edges()` like the other edge queries and keeps no table of its own. `build_edges()` numbers the edges first by the pairs some facet traverses from the lower to the higher vertex, then by the rest, each in order of first traversal; it groups the facet edges by lower vertex with a counting sort, allocating nothing per edge.
- `get_vertex_corners(vertex)` is in fan order: consecutive corners share an edge at the vertex, stepping from a corner to the one across its incoming facet edge. A boundary vertex's corners run from the corner whose outgoing facet edge is a boundary edge to the corner whose incoming facet edge is one.

## Dependencies
- **erhe libraries:** `erhe::math`, `erhe::log`, `erhe::verify`, `erhe::profile`
- **External:** Geogram (core mesh library), glm

## Gyro ratio

`operation::gyro()` clamps its ratio to -0.5 .. 0.5. The two split points of an
edge are at `|ratio|` and `1 - |ratio|`, so they never pass each other, which
would fold the pentagons. The sign is the direction of the twist: the pentagon
of a corner has both split points of the edge before the corner and the nearer
one of the edge after it, and with a negative ratio the nearer one of the edge
before and both of the edge after. A negative ratio on a mirror-symmetric mesh
gives the mirror image of the positive one. At 0 split points lie on the edge's
ends, and at 0.5 and -0.5 on each other, so facets have edges of zero length.
Three corners of a pentagon are on one source edge; its corner 0 is the middle
one of them, so every triangle of the render fan has area, and the fans of the
two signs are mirror images too.

## Shape texture coordinates

Texture coordinate 0 follows erhe's image convention, row 0 of an image at
`v = 0` (`doc/editor/texture_graph.md` "Vertical orientation"), so an image
mapped on a shape reads upright and unmirrored from outside.
`shapes::make_sphere()` has `u` growing eastward (seen from above, counter
clockwise about +Y; `u = 0` at +X) and `v = 0` at the north pole (+Y), `v = 1`
at the south pole, as Godot's `SphereMesh` that Material Maker previews on.
Its tangent frame is the one `compute_mesh_tangents()` makes from these
texcoords: the tangent along `+u` (east), the bitangent along `-v` (north,
the image's top), the tangent `w` the sign of `dot(cross(N, T), B)`, so
`w = +1` on an unmirrored map. This is glTF's convention (and Godot's, which
Material Maker's normal maps target): the shader's `B = cross(N, T) * w`
carries a normal map's green channel toward the image's top.
`compute_mesh_tangents()` feeds MikkTSpace `(u, -v)` for it, matching the
tangents the glTF importer generates.
`shapes::make_capsule()` (axis +Y) maps the same way, `v` following the
profile's arc length from the top pole. `shapes::make_conical_frustum()`,
`make_cone()` and `make_cylinder()` build along +X; turned onto +Y by a +90
degree rotation about Z, as the editor stands them up, their lateral surface
has `u` growing eastward and `v = 0` at the top end (`max_x`), and each cap
carries a planar map unmirrored seen from outside that cap. Their tangent
frames follow the same rule as the sphere's. `shapes::make_torus()` and
`shapes::make_disc()` are unmirrored. The subdivided
`shapes::make_box(mesh, size, subdivisions, p)` maps each face in world
units, one tile per unit of length: (u, v) is (x, z) on top, (x, -z) on the
bottom, (x, -y) on +Z, (-x, -y) on -Z, (-z, -y) on +X and (z, -y) on -X,
unmirrored and upright on the sides, with its tangent frame following those
texcoords (`w = +1`); the other `make_box()` overloads write no texture
coordinate 0. A reflection (a transform with a negative determinant, such
as `erhe::math::mat4_swap_xy`) mirrors any of these maps, so the editor
reorients a shape with a rotation. `transform_mesh()` under a reflection
flips the facets and negates the tangent `w` (vertex, corner and facet
tangents), so `bitangent = cross(N, T) * w` still holds.
`Geometry::merge_with_transform()` appends a mesh and transforms what it
appended in the same way; the connectivity tables need `process()` afterwards.
`Geometry::copy_with_transform()` carries the tables of the source, rebuilt
for the flipped facets under a reflection, the edges keeping their numbers. `test_shape_texcoords.cpp` asserts all of this.
`scale_mesh_texture_coordinates(mesh, attributes, usage_index, scale)`
multiplies one texture coordinate set, vertex and corner values, by `scale`;
a positive scale keeps the directions the tangent frame was built for.

## Tangents

`compute_mesh_tangents(mesh, Compute_tangents_parameters)` writes corner and
facet tangents (`w` the handedness) and bitangents from one texture
coordinate set (`texcoord_usage_index`; a corner value, else the vertex
value), at right angles to the normal of each corner (the corner normal, else
the vertex normal, else the unit facet normal). It feeds `(u, -v)`, so the
frame follows the convention of "Shape texture coordinates". A facet with a
corner that has no coordinate of the set gets no tangent, and its corners
take the consumer's fallback (`erhe::primitive`'s basis made from the
normal); its neighbours' tangents are those they have without it. A mesh
where no facet has coordinates gets no tangent and the call returns `true`.
`Compute_tangents_parameters::method` (`Tangent_method`) picks the algorithm:

- `mikktspace` (the default): MikkTSpace, the tangents glTF assumes; the
  corners of one vertex with equal position, normal and coordinates share
  one averaged tangent. Triangles and quads are passed as they are; a facet
  of more than four corners as a fan of triangles around its center.
  `orthonormalize` and `make_facets_flat` apply to this method only. The
  positions, normals and coordinates are gathered into flat arrays once
  before the run.
- `accumulated`: each corner adds the dP/du and dP/dv of its corner
  triangle (previous corner, corner, next corner; the facet's fan triangle
  from corner 0 with the largest texture-space area where that triangle is
  degenerate), made unit, square to the corner normal and weighted by the
  corner angle as MikkTSpace does, to a bin of its vertex keyed by the exact
  corner normal, texture coordinate and side (the sign of the facet's
  texture-space area), so a mirrored shell keeps tangents of its own. The
  tangent is the bin's dP/du made square to the normal, `w` the sign of
  `dot(cross(N, T), -dP/dv)` as MikkTSpace's, and the bitangent
  `cross(N, T) * w`. No sorting or hashing: two passes over the corners with
  scratch buffers reused between calls. It matches MikkTSpace on
  flat faces and evenly mapped smooth surfaces; MikkTSpace's grouping of a
  vertex's corners by connectivity and its handling of degenerate triangles
  are not reproduced. The level kit uses it for the steps of a drag
  (`doc/editor/level_tools.md` "Kit brushes"). The method is adapted from
  `Mesh::computeTangents()` of MANGO (Twilight Finland 3D Oy Ltd, zlib
  license), `source/mango/import3d/mesh.cpp`, upstream commit 471f50b.

`test_shape_texcoords.cpp` compares the two methods on a box, a cylinder
and a mirrored shell.

## Corner frames

`erhe_geometry/corner_frame.hpp` holds the rules for editing normals and
tangent frames (`doc/plans/mesh_normal_editing.md`). Edits write corner
values; vertices, edges and facets are ways to name corners:
`get_corners_of_vertex()`, `get_corners_of_facet()` and
`get_corners_of_edge()` (the corners at the edge's two end vertices in its
adjacent facets) clear and fill a caller-owned vector.

- `resolve_raw_corner_frame()` is the single definition of what a corner
  shows under a `Normal_style`, and the primitive builder calls it. Normal:
  `corner_normals` corner, facet, vertex, else computed; `point_normals`
  vertex, facet, else computed; `polygon_normals` facet, else computed;
  `none` +Y. Tangent and bitangent: corner, facet, vertex, else a basis made
  from the normal. The values are returned as stored.
- `Corner_frame` is an orthonormal frame: unit normal, unit tangent square to
  it, handedness +1 or -1, bitangent `cross(N, T) * w`. `orthonormalize()`
  makes one from a raw frame, and `materialize_corner_frame()` resolves,
  orthonormalizes and writes the corner. `write_corner_frame()` always writes
  normal, tangent and bitangent.
- `set_normal()` keeps the tangent and makes it square to the new normal
  (Gram-Schmidt). A tangent within about 0.6 degrees of the new normal is
  first turned by the shortest arc from the old normal to the new one.
  `rotate_frame()` turns the whole frame, `flip_handedness()` negates `w`.

`Frame_carry` turns stored frames with the surface through a vertex move. It moves the stored
`facet_centroid` of the moved facets too; one that is not the center keeps its offset from it.
`capture(geometry, moved_vertices)` reads the state before the move,
`update(mesh)` computes the result from that state and the current positions,
and `write(attributes, state)` stores the `after` or the `before` values. A
drag captures once and updates each step, so nothing accumulates; the object
keeps its buffers and `update()` allocates nothing.
`get_changed_before_values()` extracts the before values that differ, a compact
`Stored_frame_values` for an undo entry. The work covers the
facets with a moved vertex, the vertices of those facets, and all corners of
those vertices. The rules:

- A set of frames turns by the shortest arc from the direction of the summed
  unit facet normals before the move to that of the sum after it. Each
  corner counts its facet once, the weighting of
  `compute_mesh_vertex_normal_smooth()`.
- To that arc it adds the twist about the direction after the move that best
  fits the edges of those facets (least squares, weighted by edge length), so
  a facet turned about its normal, or a mesh turned as a whole, takes its
  tangents, bitangents and tilted normals with it exactly. A translation or a
  uniform scale adds none (an angle under 1e-5 radians is rounding), nor do
  edges that agree on no turn. A shear in the surface adds the turn that fits
  it best.
- Corners of a vertex whose stored normals agree within 0.1 degrees form a
  fan, and the sum is over the fan's own facets. A smooth vertex gets the
  smooth normal, and each side of a hard edge follows its own facets.
- A fan is tilted when its normal is not that of its own facets. A tilted
  corner leaves the fan it was in, so a fan also takes in the facets of all
  tilted fans of the vertex, or of one of them, when the sum then gives the
  fan's normal (within 0.1 degrees). When nothing fits exactly, as with area
  weighted normals, a fan of two or more corners takes the closest sum; where
  the facet areas differ much that can be its own facets, and the tilted corner
  then follows its own facet too. A tilted fan that no sum explains turns with
  the fan that took it in (the one whose sum fits best), so it keeps its angle
  to the smooth surface; without one it keeps its angle to its own facets. When
  every corner of a vertex has a tilt of its own, nothing tells a smooth vertex
  from a hard one, and each corner follows its own facet.
- A degenerate facet adds nothing to a sum. When the sum before has no
  direction the arc starts at the stored normal; when the sum after has none
  the frames keep their values from before the move. Opposite directions turn
  by a half turn about an axis that depends only on the direction before.
- A corner without a stored normal has its tangent turned with what it
  shows: its facet, or the whole vertex when the vertex normal shows.
- `vertex_normal`, `vertex_tangent` and `vertex_bitangent` turn with the sum
  of all facets of the vertex: a smooth `vertex_normal` stays smooth, a
  hand-set or weighted one keeps its angle. `facet_normal` is recomputed, and
  `facet_tangent` and `facet_bitangent` turn with it. `vertex_normal_smooth`
  is recomputed, and created where it is absent. No other absent attribute is
  created.

The values of the editor's normal commands (`doc/editor/operations.md` "Normal
commands") come from these functions, which change nothing themselves:

- `compute_reset_normals()` gives the new normals of the given corners: `smooth`
  the sum of the unit facet normals of the point, `flat` the facet's own, and
  `by_angle` the sum over the corner's group of facets, joined across edges at
  the point where two facet normals differ by less than the angle.
- `get_area_weighted_normal()` averages the facets of the corners by area, and
  `compute_set_normals()` lists the corners that do not show a given normal.
- `compute_regenerated_tangents()` runs `compute_mesh_tangents()` on a copy of
  the mesh that stores the shown normals and returns the frames of the given
  corners that change ("Tangents").
- `is_same_frame()` tells whether two frames differ by more than rounding.

### Welded corners and hard edges

Whether the corners of a point share a normal is read from the normals a mesh
shows; no flag is stored.

- `are_normals_welded()`: the directions agree within 0.1 degrees, the test
  that makes a fan of `Frame_carry`. `is_hard_edge()`: two sides of the edge
  are not welded at one of its ends. A boundary edge has one side and is never
  hard; a non-manifold edge is hard when any two of its sides differ.
- `compute_weld_state()` fills a `Weld_state`: the groups of welded corners of
  every point, and the hard edges. Corners on two sides of a hard edge whose
  normals agree are one group all the same.
- `compute_weld_normals()` gives the new normals a weld or an unweld of some
  vertices, corners, edges or facets makes, only for corners that change (by
  more than 1e-5 radians), and changes nothing itself. The caller applies them
  with `set_normal()`, so each corner keeps its own tangent side and handedness.
  A smooth normal is the direction of the sum of unit facet normals, with the
  bits of `compute_mesh_vertex_normal_smooth()`. Facets whose sum has no
  direction change nothing.

| Elements | Weld | Unweld |
|----------|------|--------|
| Vertices | All corners of the vertex get their smooth normal | Each corner gets its facet's normal |
| Corners | The same for the given corners of each vertex; one alone does not change | Each given corner gets its facet's normal |
| Edges | The two sides join at both ends | The two sides separate at both ends |
| Facets | The sides of an edge between two given facets join | The given facets separate from all others |

For edges and facets the corners around a vertex form groups: neighbours across
an edge are in one group while they are welded there. Joining and separating
all given elements at once makes the new groups. A group whose members change
gets the smooth normal of its own facets; every other group keeps its normals,
hand edits included. So one separated edge inside a smooth surface leaves its
ends whole, since the corners are still connected around the other way, and two
in line, or one that reaches a boundary or another hard edge, split the point.

An unweld of edges continues a hard line: an unselected edge that is welded at the
vertex but hard at its far end separates too, so the next edge of a line can be
unwelded on its own. This needs exactly one selected edge and exactly one such edge
at the vertex. A far end with three or more corners, no two of them welded, is not
the end of a line: hard edges start there in every direction, as at an unwelded
point or a split cone apex. The two separate corners of a border point are a line's
end. An edge already hard at the vertex stays hard. The normals of a fully split box
corner are those of an unwelded point, so a line does not continue from one by
itself: select its last edge together with the next.

## In-place edits and builds

Several primitives can share one `Geometry`: every mesh instance, and the
primitives an undo entry retains. An edit that writes attributes or positions
of such a `Geometry` in place does it on the main thread, inside
`lock_content_for_edit()`, which waits for the readers and advances
`get_content_revision()`. A build only reads the `Geometry`, so several
primitives may build from one at the same time. A build on a worker reads inside
`lock_content_for_read()`, compares the revision with the one its primitive was
taken at, and leaves an edited `Geometry` unread: the values belong to the
primitive that replaced it (`doc/erhe/primitive_shape_locking.md` "Builds and
in-place edits"). Hold the edit lock around the writes only, and never two at a
time: the lock is not recursive. Edge sharpness feeds no build and takes no lock.

## Mean value weights

`compute_mean_value_weights()` and `compute_precise_mean_value_weights()` (`erhe_geometry/edit_mesh.hpp`) give the
weights of a point with respect to the corners of a planar polygon, by which the inset, the bevel, the knife and the edge
net sample corner attributes. Both first look at the point in plane coordinates, in double precision: the polygon and the
point are projected along the normal, so what the point is off the plane does not count.

- A point closer to a corner than a millionth of the largest coordinate of the polygon, which is about ten steps of the
  float grid that the corners lie on, gets that corner alone. A point that close to an edge, between its ends, gets the two
  ends by its place along the edge. So a vertex that an operation puts on a corner or an edge gets exactly the attributes
  there, at any size of the facet and any distance from the origin.
- A point that sees an edge under an angle within 0.045 radians of a straight one gets its weights from the plane
  coordinates in double, with tan(angle / 2) taken as (1 - cos) / sin: the float arithmetic loses them there, by up to the
  whole value. `compute_precise_mean_value_weights()` leaves this to its own double arithmetic, which holds.
- Every other point gets the weights of the arithmetic that each function had: float in the first, double in the second,
  in space. So results away from corners and edges keep their bits.

## Flat data

`geometry_to_flat_data()` and `geometry_from_flat_data()`
(`geometry_serialization.hpp`) convert a geometry to and from plain arrays,
for a file. `geometry_from_flat_data()` checks all of the data first; on
false the reason is logged and the geometry is unchanged. The data has to
have:

- arrays of the sizes that the counts state, and finite positions;
- corners and edges that name vertices of the data, and at least one facet that can be used;
- attribute records for vertices, facets, corners or edges, each name once
  per element, with an item for each element and the bytes for them;
- the type of the `Mesh_attributes` member, and dimension 1, for a record
  with the name of one (or of its presence flag). Other names may have any
  type of at most 256 dimensions; a record of an element or an element type
  that this program does not know is skipped with a warning.

A corner equal to the one before it in its facet, a facet of fewer than 3
corners after that and an edge between a vertex and itself are left out with
their attribute items, and one warning tells it. A facet that comes back to a
vertex later keeps its corners. `connect_facets()` (`geometry.hpp`) connects
the facets of such a mesh too, which Geogram's own connect refuses in a debug
build. Code that connects the facets of a mesh it is given calls it; a shape
builder whose own facets name each vertex once may call Geogram's.
`Geometry::validate()` and `Geometry::sanitize()` use the same rule: a facet
with a vertex at two corners in a row, or with fewer than 3 corners, is
degenerate, and `sanitize()` removes it from the result of an operation; a
facet that comes back to a vertex later stays.

## Mesh report

`compute_mesh_report()` (`erhe_geometry/mesh_report.hpp`) describes the topology
and size of a mesh into a `Mesh_report`, with working memory the caller keeps
(`Mesh_report_scratch`). It reads the facets alone: the source needs no
connectivity or edge tables and is not changed. Equal meshes give equal reports.

- Vertices are compared by index, not by position: coincident vertices that are
  not welded give boundary edges.
- An edge is a pair of vertices of consecutive corners (a repeated corner is no
  edge). Used by one facet it is a boundary edge, by more than two
  non-manifold, twice in the same direction inconsistently oriented. `closed`
  is true when there is a facet and all three counts are 0; an empty mesh is
  not closed.
- Components are facets joined across edges with exactly two uses. A component
  is closed when all edges of its facets are used once in each direction. Its
  vertices are vertex fans (corners joined across those edges), so a vertex
  where two fans touch counts once for each, and `genus = (2 - (V - E + F)) / 2`,
  with an n-gon as one facet. A closed mesh has `genus`, the sum over its
  components.
- `area` is the sum of the lengths of the facets' vector areas (exact for planar
  facets, convex or not). A facet without area is one whose vector area, fanned
  from its first corner in double precision, is exactly zero.
- `volume`, of a closed mesh alone, is signed (negative when the facets face
  inward): tetrahedra of the fanned facets against the middle of the bounds.

## Mesh clearance

`compute_mesh_clearance()` (`erhe_geometry/mesh_clearance.hpp`) gives the least
distance between the surfaces of two meshes into a `Mesh_clearance`: `distance`,
`overlap`, and the closest point on each. It works in double precision on its own
copies of the triangles, kept with its trees in the caller's
`Mesh_clearance_scratch`; the sources are read only and no Geogram algorithm
runs (so `geogram_lock()` is not needed).

- Facets are triangle fans from their first corner, as the renderer draws them.
- The distance of two triangles is the least of the vertex - face and edge - edge
  distances, or 0 when they share a point (`compute_triangle_clearance()`).
  Whether they share one is decided with Geogram's exact orientation predicates.
- `overlap` is true when the surfaces share a point - touching counts: faces,
  edges or vertices in contact give distance 0 and overlap - and when a connected
  part of one mesh lies inside the other, which has to be closed (`Mesh_report`
  `closed`). The distance is then 0, and for a contained part both points are one
  of its vertices. An open mesh encloses nothing: a mesh inside it is apart.
- Contact is exact for the positions as stored; positions that rounding has left
  a hair apart, for example after a rotation, give a tiny distance and no overlap.
- Inside is the signed count of the crossings of a ray, with the same exact
  predicates and a symbolic shift for rays through edges and vertices.
- A tree over each triangle set (`erhe_geometry/box_tree.hpp`) culls the pairs, so the cost is far below the
  product of the triangle counts; meshes that are equally far everywhere
  (concentric spheres) cull worst.
- The result is false when a mesh has no triangle. Equal inputs give equal
  results to the bit, and swapped arguments the same distance.

## Facet tags

A facet can carry named tags: `top`, `seam`, the name of an edge of a region.
A tag says where a facet comes from, and stays with it through the operations.

- **Storage**: one facet attribute `tags` of type `uint64_t`, and a table
  `Facet_tag_names` in the `Geometry`: name i is bit i. A mesh without tags has
  no attribute and an empty table, and its bytes, hashes and files are those of
  a mesh that never heard of tags.
- **Names**: 1 to 64 bytes, upper and lower case differ, without a space at
  either end and without control characters (`check_facet_tag_name()`).
- **Limit**: 64 names in one geometry. Names are taken in the order they come,
  and in a merge the first mesh comes first. A name that finds no room, or is
  none, is left out: no facet has it, a warning is logged, and
  `get_left_out()` lists it in the result and in all that is made from that.
  `describe_left_out_facet_tags()` is the text for a user.
- **Merge**: `merge_with_transform()` and the booleans merge the tables and move
  the bits. Of the second mesh only the names that a facet has are added.
- **Access**: `get_facet_tags()` is the bits by facet, empty without tags;
  `add_facet_tag(range, name)` and `add_facet_tag(facets, name)` add one and `clear_facet_tags()` removes all.
  `get_facet_tag_names().get_mask(name)` is the bit of a name, or 0. Reads are
  const and safe from several threads.
- **Files**: `Geometry_flat_data::facet_tag_names` beside the attribute record;
  `facet_tags` of `ERHE_geometry` (`doc/gltf_extensions/ERHE_geometry.md`). Bits
  without a name, more than 64 names, a repeated or a wrong name refuse the data.
- **Box**: `shapes::tag_box_sides()` gives each facet of a box `right` (+X),
  `left`, `top` (+Y), `bottom`, `front` (+Z) or `back`.

`Geometry_operation::carry_facet_tags()` gives each facet of a result the tags of
all facets it is made from. Two rules cover the new facets:

- A facet that lies in source facets has their tags, and the tag of the
  operation where there is one.
- A facet that takes the place of an edge, a vertex or a hole has the tag of the
  operation alone.

An operation adds its own tag only to a mesh that carries tags; a mesh without
any stays so, with the bytes and hashes it has always had (the mesh tools, the
level kit's own builders). While a `Tag_new_facets_scope`
(`erhe_geometry/operation/geometry_operation.hpp`) lives on the thread, the
operations add their tag to a mesh without tags too, and its old facets have
none: the geometry graph evaluates inside one, so a node that follows can select
the new facets of any mesh by their tag. The booleans are the exception: a pair
of meshes without tags takes Geogram's own boolean, which the tags would replace
by the slower one that carries them. Give a mesh a tag first to have the seam of
its cut tagged.

| Operation | Facets of the source | New facets |
|---|---|---|
| `bake_transform`, `copy_with_transform`, `normalize`, `reverse`, `flip_facets`, `recalculate_facet_normals`, `smooth`, `lattice_deform`, `smooth_normals`, `generate_tangents`, `generate_frame_field_tangents`, `make_atlas`, `project_texcoords` | keep | none |
| `merge_with_transform` | keep, bits moved | none |
| `triangulate`, `subdivide`, `catmull_clark_subdivision`, `sqrt3_subdivision`, `gyro`, `meta`, `kis`, `clip_by_tile_tree` | each piece has the tags of its facet | none |
| `dual` | replaced | the tags of all facets around the vertex |
| `join` | replaced | the tags of both facets at the edge |
| `ambo`, `truncate` | keep | `cap` in place of a vertex |
| `chamfer3` | keep | `bevel` in place of an edge |
| `bevel_edges` | keep | `bevel` for edge and vertex facets |
| `inset_faces` | keep | `rim` and the tags of the inset facet, in which the rim lies |
| `bridge_loops` | keep; the two ends are removed | `side` |
| `shell` | keep; the opened ones are removed; those of the inner surface also `inner` | `rim` alone |
| `mirror` | keep; those in the plane are removed; the reflections also `mirrored` | none |
| `slice`, `deform_simple` | each piece has the tags of its facet | none |
| `decimate_by_simplification` | each triangle has the tags of the facets of its group | none |
| `extrude_faces` | keep | `side` |
| `fill_selection` | keep | `cap`; facets joined into one have the tags of all |
| `merge_faces`, `dissolve_faces`, `dissolve_edges`, `dissolve_vertices`, `dissolve_limited` | keep | a joined facet has the tags of all it joins |
| `subdivide_edges`, `connect_vertices`, `knife_cut` | each piece has the tags of its facet | none |
| `merge_vertices`, `merge_by_distance`, `split_facets`, `rip_vertices`, `split_edges`, `extract_facets`, `delete_components` | those that remain keep | none |
| `union_` | keep | none |
| `difference`, `intersection` | keep, of both meshes | `seam` and their own tags for the facets of the second mesh, which close the first one |
| `repair` | keep | `cap` in a filled hole |
| `weld` | keep; of facets that fall together one stays with its tags | none |
| `remesh` | replaced | the tags of the nearest facet |
| `chamfer_old` (no caller but a test) | dropped | dropped; `chamfer3` is used in its place |
| `make_convex_hull`, and a mesh made from a signed distance | dropped: the faces are of a new surface | none |

**Booleans**: Geogram's `mesh_boolean_operation()` keeps no facet attribute of
its operands. With a tag in either mesh `run_mesh_boolean_operation()` makes the
same calls on a mesh that has one, so the vertices and facets are the same. The
last call joins flat groups of triangles and triangulates them anew without
attributes; `Coplanar_tag_carry` gives each new triangle the tags of every old
one that it covers a part of. So at a flat joint of two meshes a triangle may
have tags of both. A facet that is in both meshes has the tags of both and is no
seam.

## Extruding facets

`operation::extrude_faces()` (`erhe_geometry/operation/extrude_faces.hpp`) moves facets and joins them to what stays with
walls, one quad on each edge where the facets end. The facets and vertices of the source keep their indices; walls and
copies of vertices follow them.

- **Modes**: `region` along the normals, `vector` along one direction, both with the facets joined where they share an
  edge; `individual` moves each face by itself. A face is the facets taken that are joined across edges inside a face:
  flat ("Flat faces") and without a sharpness. A sharpness with one face on both its sides divides none (an edge that
  ends inside the face, whose facets are joined around its end): it is inside that face, gets no wall and moves with
  it. A face ends where the facets taken end, it has its walls at its outline and at
  its holes alone, and it moves along the normal of its summed vector areas. A facet without area is a face of its own
  that stays, and an edge of more than two facets is inside no face.
- **Distance**: in `region` and `individual` the plane of each face moves by the distance: a vertex goes to where the
  moved planes meet, however the surface is triangulated. Where more planes meet than can, it is the best fit, near the mean
  direction. A vertex moves at most 1000 times the distance (an edge of 0.12 degrees); the result counts the vertices that
  this holds short of their planes (`limited_vertex_count`). Where the normals cancel each other a vertex stays and is
  counted (`unmoved_vertex_count`).
- **Facets along the direction**: in `vector` a facet whose normal is square to the direction, within the slack of the
  selection rules (0.1 degrees), would slide in its own plane. It stays and is not part of what moves: the facets beside it
  get a wall at the common edge. The result counts these facets (`along_facet_count`); with every facet taken among them
  the destination is the source.
- **Closed and open**: a closed mesh stays closed. Two facets that touch in a point alone have a copy of it each, so that
  no edge has four facets. A vertex that facets not taken use too stays with them, and the facets taken get a copy, also
  where no wall stands at it: two parts that touch in a point, with every facet of one of them at that point taken. An edge at the boundary of the mesh gets a wall and stays a boundary. All facets of a
  closed mesh have no walls.
- **Attributes**: the facets keep theirs, and a wall has those of its facet and of the two corners it
  stands at, also ones the library does not know, but for the normal, which is its own, the tangent, which it has none of,
  and the tags. The sharpness of an edge stays and goes along with the facet; the uprights of a wall have none.
  `Extrude_faces_result::facet_sources` names for every facet of the destination the facet of the source that it is, or
  that its wall stands at, and `corner_sources` the corner of the source that a corner has its values of, none for the
  corners of a wall; both also after a weld of the clamp, which renumbers facets and corners.
- **Textures keep their size**: a facet of a region over a fold grows or shrinks in its plane. A corner that moves in
  the plane of its facet takes the value of its new place: its own value plus the gradient of the facet times the move.
  The gradient is the least squares fit of a linear function to the corners of the source facet, so a linear texture is
  exact at any distance outside the facet, and one that is not linear changes by the mean gradient of the facet and no
  more. Texture coordinates 0 to 2 take the value as it is; colours and the anisotropy control are held within the values
  of the corners of their facet. Normals and tangents stay, since the plane and the directions of the texture do. Corners
  that do not move in their plane keep their values bit for bit, which is every corner in `individual` and `vector`.
  Texture coordinate 0 of a wall goes on from the moved corners over the edge, as if the facet were folded there,
  measured against the edge of the source: its length and its texture vector.

`Extrude_faces_result::moved_vertices` names the vertices that move, and `move_directions` their move per unit of distance
(double): the place of a vertex at any distance is its place at distance 0 plus the distance times its direction, rounded
to float. A caller that drags at a fixed topology builds once at distance 0 and writes these places. Both are empty after
a clamp that welded, which renumbers the vertices.

The room of a distance, the clamp and the walls that no distance makes right are in "Extrude limit". Faces that move into the
solid can take their swept volume out of it in place of walls: "Extrude cut".

## Walls of detached facets

`operation::detach_facets_with_walls()` is the step of an extrusion that changes the topology alone, and
`operation::finish_detached_walls()` the step after the move. A caller that moves the vertices itself calls the first,
writes the places of `Detached_facets::moved_vertices`, and calls the second; `extrude_faces()` does so, and the free and
the vertex normal extrude modes of the transform tool (`src/editor/transform/mesh_component_extrude.hpp`) do for faces,
with the moves of the gizmo. Its mode along the group normals drags the result of `extrude_faces()` itself
(`doc/editor/transform.md` "Extrude along normals").

- **Detach**: the facets and vertices of the source keep their indices, walls and copies of vertices follow them. A copy
  lies on its vertex and has its attributes, also ones the library does not know (colour, joints and weights, a stored
  normal). Which facets share a copy is the `Extrude_sharing`: `fan` of `region` and `vector`, `face` of `individual`
  (the facets of one face share a copy, and walls stand at the outline of each face; `surface::Flat_faces` of
  `erhe_geometry/operation/surface_tools.hpp` finds the faces of a facet set), `vertex` of the transform tool (facets that
  touch in a point share its copy, and the edge from the point to the copy has four walls), `none`. In every sharing a
  vertex that facets outside the set use too gets a copy.
- **Finish**: a wall gets the attributes of its facet and of the two corners it stands at, texture coordinate 0, its
  normal, and in a mesh that carries tags the tag `side` alone. The geometry gets connectivity, edges and centroids
  (`Geometry_operation::structural_post_process_flags`), and each edge of a moved facet the sharpness of its edge of the
  source; the edge that stays keeps it. A second call after another move gives the result of one call, so a tool calls
  it when its drag starts, for the attributes, and again at the commit, for normal and texture.
- **Normal**: that of the places of the wall, on its four corners. A wall has none where its vector area is no more than
  the rounding of float places can make (4 times the float epsilon, the distance of the wall from the origin and its
  perimeter): a wall of a facet that has not moved, one whose vertices moved along its edge, and one that crosses itself
  with two halves that face opposite ways (a facet tilted about a line through the middle of the edge).
- **Texture**: the moved edge of a wall has the coordinates of the facet there. From each of its ends the upright goes
  on in the texture by its length along the source edge and its length square to it, at the scale of the source edge,
  away from the facet. So a wall of any move has coordinates: one that lies in the plane of its facet goes on over the
  edge, and a wall without area has those of the edge. The upright has the scale of the edge in both directions, which
  is that of the facet where its texture is a similarity; a texture that is stretched along one axis or sheared is off
  square to the edge (10 to 30 %).

`scripts/mesh_modeling_verify.py --only extrude` checks the walls of the transform tool, `UnifyCases.W1` to `W8` of
`erhe_geometry_tests` those of moves that `extrude_faces()` never makes.

## Extrude limit

Every moved vertex of `extrude_faces()` sits at its place plus distance times its direction.
`Extrude_faces_result::distance_limit` is the lesser of two distances of the sign asked for: the room of the moved
facets, at which one of them degenerates, and the reach of the faces that move into the solid, at which one of them
leaves it on its far side. It is a size, 0 or more, found from places and directions alone: the same for every distance
of one sign, and a distance of 0 gets that of the sign above 0. Without a limit it is infinity.

The room: a moved facet whose corners have different directions (a facet of a region at a fold) is a polygon whose
corners move on straight lines, and degenerates by the measure of "Bevel limit"
(`erhe_geometry/operation/polygon_limit.hpp` holds the code of the three limits): two corners meet, or a corner reaches
an edge that it is no end of. Below it every moved facet is sound and the topology is that of distance 0. A wall shares
its moved edge with a moved facet and is not looked at.

- **Which facets have a room.** A facet taken is looked at along its own normal: the places of its corners and the parts of their
  directions in its plane. A facet without area has no plane and sets no limit. A facet whose corners move alike keeps
  its shape and sets none: every facet in `individual` and `vector`, and the facets of a region away from its folds.
  So the room is a matter of `region` alone: inward for a fold that turns out (all faces of a box of 2: 1), outward
  for one that turns in (the inner sides of an L).
- **Rounding.** The directions come from float places, and are off by the share of a millionth
  (`c_limit_rounding`) that the place of the facet is of its least edge. Corners whose directions differ by less move
  alike, so a flat region far from the origin has no limit; and an amount at which that share has moved a corner by a
  tenth of the least edge is no limit, since the directions tell nothing there (a hundred thousand times the least
  edge of a facet that is as far from the origin as that edge is long).
- **The cause**, named as for bevel and inset (`Limit_cause`): `edge`, an edge of the source that is not inside a face
  ("Flat faces") is used up by the vertices at its ends (`limit_edge`, source vertices, and `limit_edge_length`);
  `facet`, anything else of the room. `limit_facet` is the source facet, set for an edge too. Of two causes at one
  distance the edge is named. `reach`, which `extrude_faces()` alone gives: the reach is the lesser, and `limit_facet`
  is the source facet that is reached, or the facet taken whose wall is. A reach within 1e-5 (`c_limit_snap`) of the
  room is the room: where moved facets are used up they also meet (all faces of a box at half its size).
- **What the room does not see.** One facet at a time, as the inset: a face of thin facets has the room of its facets,
  and where an edge of a face is the edges of two facets, with a vertex of the division inside it, its two ends meet
  across that vertex before the room (a ring whose top is quads: at 0.138, for a room of 0.225).
  Nothing outside the moved facets, which is the matter of the reach. A facet that
  is no plane is looked at along its mean normal. Where a corner goes closely past another one, the edge between them
  turns around while the corner goes over an edge of the facet: that is the limit, though each facet can be a sound
  polygon again a little above it. Of 164 thousand random regions over the folds of frusta with a limit, none had a
  moved facet that was turned over or crossed itself at 0.98 of it, and one was sound at 1.02 of it (a corner that
  touches an edge and leaves on the side it came from).
- **The reach** (`erhe_geometry/operation/extrude_reach.hpp`). A facet taken moves into the solid where its vertices
  move against its normal: in `region` and `individual` every one below 0 and none above, in `vector` each by the side
  of its plane that the direction points to, whatever the sign (a region over a fold can move one face in and one
  out). Four things are looked for, up to the room and no further, and the least distance of them is the reach.
  (1) Rays: every corner of such a facet at an outline, and every vertex inside the facets taken once, along the
  direction of its vertex, against every facet of the source that does not hold the vertex and against the walls of the
  facets that move in. A facet taken is where the distance puts it (its plane moves along its normal, its corners along
  their directions), and a wall is the quad that has grown from its edge by then. The ray starts inside its own facet
  beside the corner, 4 slacks of the rounding from the two edges and at 0.382 of the angle of the corner
  (`get_corner_inside()`), which is on no line of symmetry: it goes through the edges and vertices of a box-aligned
  solid nowhere. Where it goes through a facet from behind, inside the outline by more than the rounding, it leaves the
  solid, at the distance at which the corner itself gets to that plane. A ray that passes an edge of a facet within the
  rounding touches it and meets nothing: the corner of the floor of an older pit that a panel beside it slides past, a
  pocket that shares one upright line with the pit. A ray that goes through something from the front first started
  outside the solid and reaches nothing. (2) Every vertex of a facet that stays, against the facets taken that move
  in: the distance at which the facet gets to it, inside the outline of the face by more than the rounding (a pit 0.4
  wide from the other side under a panel 1 wide: the corners of its floor). An edge inside a face is no outline. (3)
  Every edge of a facet that stays, against every wall that is a plane: where the edge goes through the plane of the
  wall, the distance at which the wall has grown to that point, between its uprights (a hole behind a panel that is
  wider: the edges of the hole). An edge that ends in the plane of a wall or lies in it touches the wall and is none.
  (4) Walls in one plane: two points of every edge that a plane wall of a facet that moves in stands on, 4 slacks from
  its ends, move in the plane of that wall. Where one gets inside a facet that stays, or inside another wall as it has
  grown by then, and the two planes are within 0.1 degrees (the slack of a flat edge), the wall lies on it from there
  on, with nothing between them: a pit whose side gets flush with a face of a notch beside it, two pits of one extrude
  whose sides get flush, and a wall that gets onto the wall of a facet that moves out. A wall that is on such a facet
  from the start is a turned wall and sets no reach; a wall that goes on from the face beside it in one plane (the
  floor of a pit sunk again) is not on it. Examples of (1): a panel of a box of 2 sunk: 2, the bottom; along a
  direction that leans 37 degrees: 5 / 6, a side; a panel from each side, one over the other: 1, where they meet; a
  panel of the top and one of a side: where a corner of one floor reaches a wall of the other pit; the whole top of a
  box sunk: the bottom.
  - **Rounding.** A ray whose corner is within a millionth of the largest coordinate of the mesh (`c_limit_rounding`)
    of a plane, or that leaves the plane by less than 1e-6 of its length (`c_in_plane_slack`), does not meet that
    plane: round-off alone would say where. That leaves out the facets beside a vertex that do not hold it (the other
    facets of a side that a corner slides down, of any size and turned any way), and no solid is that thin. The same
    millionth narrows the outline of a facet for a ray. A point of (4) that goes along an edge within the rounding of
    the directions (the slack over the length of the edge of the wall) does not cross it.
  - **Cost.** Nothing where no facet moves in. Else trees of boxes (`erhe_geometry/box_tree.hpp`, as "Mesh clearance"
    builds), over the facets that stay, the facets taken, the walls of facets that move in and, for (4) alone, the
    walls of facets that move out. A box holds its target at every distance: without a room it has the least and the
    most rate of its corners, with a room it runs from its bounds at 0 to its bounds at the room, which is tight where
    facets shrink as they move (all faces of a sphere sunk: every facet, and so every box, closes in on the centre).
    The boxes lie along the axes that the edges of the mesh lie along most (the eigenvectors of the summed squares of
    its edges), so long thin facets have thin boxes however the mesh is turned, and `build_box_tree()` parts a node
    along the axis that the centres of its boxes are spread most. Facets that move as every ray does are left out (a
    flat sheet sunk as a whole has walls alone). Debug build, with a result asked for, against without: a sheet of
    160 x 160 sunk 126 ms for 108; a sphere of 51200 facets, all of them sunk, 430 ms for 260; the top of a box as
    160 x 160 quads, every other one sunk (51200 walls), 650 ms for 400; 4000 strips of 0.025 x 100 on a box turned
    off the axes, every other one sunk, 210 ms for 80, and twice that for twice as many.
  - **What it does not see.** The reach is exact against everything that stays. Not looked for: an edge of one pit
    against an edge of another pit of the same extrude, both moving (pits of a box-aligned solid meet at a corner of
    one of them or with flush sides, which are seen; two pits at a skew angle meet edge against edge, and the result
    goes through itself below the reach; the smallest example: panels in two sides of a prism that are no right angle
    apart). A wall that is no plane (the two walls where an outline crosses a fold whose other face is not square to
    it) is left out of (3) and (4): what it meets is met late. (4) looks at the ends of an edge: a facet in the plane
    of a wall whose corner points at the moving edge between its ends is met late. Two facets taken that touch in one
    point of a curved surface have a copy of it each and cross each other at once when sunk, with no count and no
    reach. A rest thinner than the rounding (a floor that an earlier clamp stopped a thousandth short of a bottom, and
    that is sunk again by 0.999 of what is left) is not seen. The whole top of a solid that is wider above than below
    leaves the solid at once (its walls are counted as turned) and has the reach at which it is over the corners of
    the bottom. Where a vertex or an edge that stays is what is met, `limit_facet` is the facet taken that gets to
    it; where a wall is met, the facet it stands at. Outward nothing is looked for: parts that meet there look united,
    which is Boolean's work. A sheet and a solid whose facets face inwards have no inside and get the reach that their
    normals tell: mostly none. With turned walls no distance is right and the limit tells nothing: it differs with the
    division of the faces.
- `Extrude_overlap::allow` (the default) takes the distance as it is. `Extrude_overlap::clamp` at a reach stops at
  0.999 of it (`c_limit_stop`) and welds nothing: a wall of a thousandth of the reach is left between the floor and
  the far side, so the solid stays closed and sound, and no two surfaces lie on each other. At the room of the moved
  facets it gives the result of the limit for every distance from 0.99999 of it up, welded as bevel and inset weld
  (`weld_at_limit()`): moved vertices of one facet at one place become one vertex, an edge with a moved vertex inside
  it gets a vertex there, and the facets left with fewer than three corners go. That holds where the welded mesh is
  sound (`is_sound_weld()` in `polygon_limit.cpp`, a pass over what moved, which the bevel and the inset ask too): it has facets, every facet that moved has
  area, it is closed where the source is, it has no edge of more than two facets unless the source has one, no two
  facets back to back at an edge (normals within 0.1 degrees of opposite), and no two vertices at one place, which
  are surfaces that met and were not joined. Else the clamp stops at 0.999 of the room as at a reach, and welds
  nothing: all faces of a box or a slab sunk leave a box of a thousandth of the room, and a groove whose sides move
  towards each other stays a thousandth open. So the destination of a clamp always has facets. `distance_used` is the
  distance asked up to 0.999 of the limit; beyond that 0.999 of it, or with a sound weld the distance asked up to
  0.99999 of the room and the room from there on. It never steps back as the distance grows, and below 0.999 of the
  limit the result is that of `allow`, bit for bit; a clamp that stops short is the result of `allow` at the distance
  used, bit for bit. The weld runs on an `Edit_mesh` of the unwelded result of the limit (`Extrude_weld` in
  `extrude_faces.cpp`), so what is left keeps its order, tags, attributes and the sharpness of its edges; attributes
  that the library does not know are carried over from the facet, corner and vertex each element comes from. The
  facets of the source then keep their order but not their indices (`facet_sources` names them), `wall_facets` leaves
  out the walls that are gone and holds the pieces that the weld cut off a wall. A closed mesh stays closed.
  A corner that reaches an edge close to its end leaves a short edge there (under 1e-4 of the size in 0.5 % of random
  regions), since the two ends have not met, and facets that are nearly used up at the room stay as small facets.
- **Turned walls.** `turned_wall_count` counts the walls that no distance of the sign makes right, from the
  directions alone. Seen around the edge of a wall, with the face beside it at angle 0 and the moved face at its inner
  angle `a` through the solid: a wall of a face that moves out must lie beyond `a` and short of 360, one of a face
  that moves in between 0 and `a`. Whether a face moves out or in is the side of its plane that the direction points
  to, so `vector` is judged by its direction and not by the sign. A wall within 0.1 degrees of the face beside it (the
  slack of a flat edge, `selection_angle_slack_degrees`) lies on it and is counted: the whole top of a box sunk (4),
  a face out of a fold that turns in, beside the other face of the fold (1). A wall on the other side goes through the
  face beside it: a face sunk under a neighbour at less than 90 degrees, a direction that leans into a neighbour. No
  slack is taken at `a`, since a wall leaves the plane of its own face by the distance. Where the face beside moves
  too (`individual`), its own wall takes its place as the bound: two faces of a ridge moved out part, two of a valley
  cross, and two pieces of a plane divided by a sharpness lie back to back (2). Each end of a wall is judged with the
  direction of its vertex, and a wall is counted once. An edge at the boundary of the mesh or with more than two
  facets has no face beside it. A wall that goes through another facet that stays, at one of its ends, is counted too:
  seen from the vertex at that end, the wall (between its edge and the direction of the vertex) and the corner of the
  facet are two flat corners with one tip, and they cross where the line of their planes is inside the wall by more
  than 0.1 degrees and in the corner of the facet or on its edges. That is a facet sunk beside a sharp upright, whose
  vertex leaves the solid through the other face of the upright (the wall to that vertex goes through it), and the
  two upright walls of a side of a frustum sunk under its bottom (3 walls with the one at the bottom edge). Facets
  that move too are not looked at here. One face out of a convex solid, a sunk panel, a sunk top of a frustum whose sides lean
  back, a region out over a fold and a sheet count nothing.

## Extrude cut

`Extrude_faces_options::inward` = `Extrude_inward::cut` makes the facets of `extrude_faces()` that move into the solid
take what they sweep out of it: a panel sunk past the far side is a hole through, a pocket that meets a tunnel opens
into it, the whole top sunk is a lower solid without walls. The facets that move out keep their walls, and with no facet
that moves in the result is that of `Extrude_inward::walls` (the default), which the option leaves bit for bit. The code
is `erhe_geometry/operation/extrude_cut.hpp`, `extrude_cut.cpp` (the operands) and `extrude_cut_rebuild.cpp` (the facets
of the result); the cases are `CutCases.*` of `erhe_geometry_tests`, each as built and turned off the axes.

- **The solid** is the source, plus what the facets that move out sweep, less what the facets that move in sweep. A
  facet moves in where its vertices move against its normal, as for the reach ("Extrude limit").
- **The result.** Every facet lies in a facet of the source (a piece of it, with all it holds), in a moved facet (the
  floor of a pit, with what the facet taken holds) or in a wall (with the tag `side` alone). A facet that the cut does
  not touch is the facet of the walls, to the bit, and a flat face keeps its division into facets. A pit that reaches
  nothing and has no wall on a neighbour is the result without the cut, to the bit. Equal inputs give equal meshes to
  the bit, though Geogram works on all its threads.
- **Operands.** `extrude_faces()` first builds the walls as without the cut, at the distance of the cut. The triangles
  of that mesh go to Geogram's `MeshSurfaceIntersection` as one mesh (`Cut_operands`): operand 0 is the solid (the
  facets that stay, the facets that move out and their walls, and the facets that move in where the source has them;
  of a source of several parts only the parts that a swept volume can meet, see "Parts"),
  and each set of facets that move in joined is one swept volume (in `individual` each face, but for faces beside each
  other that move to one place: their two walls at the edge lie on each other, so they are one volume without the two,
  `Cut_operands::join_volumes()`): the facets where the source
  has them (the cap), their walls, and the facets where the distance puts them (the floor), all facing out of it. The
  expression is `x0 - (x1 + x2 + ..)`. Each volume is an operand of its own, since within one operand Geogram counts the
  inside by parity and two sweeps that overlap would keep their common part; volumes whose boxes are apart share an
  operand, so 36 pits that do not meet are one. The boxes lie along the axes of `get_edge_frame()`, as those of the
  reach, so that the pits of a turned solid stay apart. More than 31 operands of volumes give the walls
  (`Extrude_cut_state::too_many_volumes`). A facet is given as the triangles of `surface::triangulate_facet()` with a
  least turn of 0.001: vertices along one edge of a facet give no triangle without area, which Geogram would cut
  against its neighbours. A facet that is not planar (a vertex farther than the weld distance from the plane of its
  normal) is those triangles for the cut too: a second facet attribute numbers them, and the pieces of each stay
  apart, so that the result has the surface that the source is drawn with.
- **Parts.** The facets that are joined by edges are a part. A part is met when it has a facet that moves in, or when
  its box meets the box of a swept volume, each volume in a frame of its own (its normal and its longest cap edge).
  The facets of a part that is not met do not go to the intersection: they are facets of the result as they are, also
  where another part touches them along an edge.
- **Grid.** Geogram works with expansions of doubles, whose products leave the range of a double where one mesh has
  coordinates of very different size (15 and 1e-15, the sine of a half turn) or is very large or small: its signs are
  then wrong, and it throws or does not end. The vertices are therefore put on a grid of 30 bits over the largest
  coordinate, a step of 2^-13 of the weld distance at most, scaled to the middle of the range by a power of two
  (`put_on_grid()`), and scaled back after.
- **What lies on the solid by construction** is what would leave skins, since a turned solid has no plane that is exact
  in float:
  - The cap is given once, as a triangle of the solid and of its volume both: the mouth of a pit is exact anywhere.
  - A wall that lies on the face beside it (within 0.1 degrees, and over that face: the whole top of a box sunk, a side
    of an L sunk beside an arm end) leans out of the solid through that face: its two moved corners go out by the margin,
    0.1 of the weld distance, each by the least move that keeps the planes of its floors and of the walls that stay as
    they are (`Cut_operands::lean_walls()`). It goes out by all of the margin in a strip along its top and is parallel to
    the face from there. The face beside is then cut by the floor alone, in general position, and the wall is outside the
    solid and goes. The margin is above the rounding of a float, and no more: a wall that goes on past
    a corner crosses the flat edges that end there at the margin over the sine between them, which the weld has to join.
  - An edge between two floors of one volume ends where the corner was, and not at the corner that leaned, with a strip
    of floor around it (`add_floor_polygon()`). Led on to the leaned corner, the flat edges of a cap of triangles on a
    round solid, which are at a low angle to its sides, would meet the sides far from the corners.
  - A floor that lands on a far side of the solid goes through it by the margin, and one that is level with a face, as the
    floor of an older pit beside it, stops short of it by the margin (`place_floors()`).
  - A wall that lies on a face elsewhere (found by `Facet_grid`, a hash of the boxes of the facets; a facet that is not
    planar counts by its triangles) leans the same way along the normal of that face: a face of the solid (a side of a
    pocket in the plane of a side of the tunnel it opens into), a cap or a floor of another swept volume, and of two walls of
    two volumes the one of the higher facet. Where it lies on a face with air behind the wall (the side of a pit on the
    other side of it) it leans through that face alone, since there the volume has to come out. Without the lean the
    line of the cut wanders over the common plane by the rounding, and the face is divided anew at each placement.
  - In `vector` a facet that moves in can be joined to one that moves out: at their edge the solid has the wall of the
    facet that moves out, which is in no mesh, and the volume has the same wall, leaning out through it.
  - A distance within the margin of the reach is the reach plus the margin: a floor that lands on the far side goes
    through it, and is a hole and no skin.
- **Origins.** A facet attribute names for each triangle the facet of the walls it comes from, and Geogram copies it to
  the pieces. A triangle of several operands has the origin of any one of them, which differs from run to run: it is the
  solid's where the solid is among them, and else of the lowest facet of the volumes that holds its middle
  (`Origin_finder`, a search in a `Facet_grid` of the walls).
- **Rebuild** (`rebuild_cut()`). The places of Geogram's vertices are read as floats, since its double of one point
  differs in the last bits from run to run, and a zero has no sign, which differs too. Vertices within the weld distance, 1e-5 of the largest coordinate of the
  mesh (`c_cut_weld`), are one vertex: the vertex of the walls nearest to them within that distance, else a new one at
  the least of their places. The triangles of one origin that are joined by edges are one piece, and their outline is
  the facet where it is one loop, concave or not. A vertex that the cut put within the weld distance of an edge of an
  outline, between its ends, is a vertex of that edge (`Cut_pieces::split_edges()`): two planes that agree within the
  rounding meet in a line that runs along an edge of the solid, and what the two outlines then run along both ways
  encloses nothing and goes. A new vertex that every outline passes straight goes (`remove_needless()`). A triangle that has two of its
  edges on one other piece is a fin and goes with them (`remove_fins()`). A facet that is not planar and has all its
  triangles as they were given is the facet again, corner for corner. A piece with a
  hole, or whose outline meets itself in a vertex, becomes convex pieces over its own vertices (`triangulate_planar()`
  and `Planar_half_edges::join_convex()`, as "Dividing concave facets"). Facets are in the order of the walls: the
  facets of the source, a floor in the place of its facet, then the walls; the pieces of one facet by their vertices,
  each from its least vertex. The vertices of the walls keep their order, less those that the cut leaves without a
  facet, and the new ones follow, sorted by place.
- **Attributes.** The rebuild is a `Geometry_operation` from the walls: a facet has its origin as its source, so its
  facet attributes and tags; a corner at a vertex of its facet is that corner, and a corner at a new place has the mean
  value weights of that place in its facet ("Mean value weights"), which are exact for a linear texture and stay
  within the values of the corners of a convex facet; a new vertex has those of its first facet.
  `interpolate_mesh_attributes()` blends what it knows, and `surface::carry_attributes()` copies every attribute of an
  element that has one source, also those the library does not know (`kit_slot`), and gives a blended element the
  unknown attributes of its heaviest source. An edge of a piece of the solid that lies on an edge of its facet has the
  sharpness of that edge; the edges that the cut makes, and those of floors and walls, have none.
- **When there is no cut.** The destination and the result are those of `Extrude_inward::walls`, with the cause in
  `Extrude_faces_result::cut_state` and, where the cause has a place, the facet of the source at it in `cut_facet`
  (for the text of a node: "near face 12"). The reason goes to the log of the operations at the level debug
  ("extrude cut: ..."). A position that is not finite throws `Geogram_input_error`, as the Booleans do.
  - `open_source`: the source has no inside. Closed is: every edge has two facets, or it is an edge that parts touch
    along (an even number of facets that run along it one way and the other in turn around it, no two on each other;
    two boxes with one edge in common, a pit whose edge lies on an edge of a tunnel). `cut_facet` is a facet at the edge.
  - `inside_out_source`: a part has its facets the other way round, so a facet that moves in has no solid behind it
    (the winding number of the part and the parts around it, a weld distance behind its largest facet that moves in,
    is not 1). A cavity is a part inside out within its solid and is cut as any face.
  - `crossing_source`: among the parts that are met, two facets of the solid go through each other or lie on each
    other (parts that overlap, a solid that an earlier extrude led through itself, parts that touch with a face), or a
    part is in the solid of another one and faces out as that does (a box within a box, `find_nested()`; a cavity
    faces in). Such a part is solid in the place of a solid, and the parity would make it a hole.
    The intersection would take both sides of such a place for the solid. A pit in a part that is clear of the others
    is cut.
  - `crossing_sweep`: two facets of one swept volume go through each other: the facets fold past their room, or the
    walls of a region on a curved solid meet.
  - `too_many_volumes`: more than 31 operands of volumes.
  - `nothing_left`: the intersection gives no triangle, or none that is wider than the weld distance: the swept volumes
    take the whole solid, as the whole top of a box sunk past its bottom.
  - `unsound`: the result is not closed, fails `is_sound_weld()` for the facets that the cut moved, made or cut, has a
    piece that faces the other way than its facet, keeps a piece of a cap, has a changed facet that lies on another
    facet (a sheet without thickness: the middle of a triangle of one in a triangle of the other), or has a leftover
    of the weld: a vertex of a corner that the cut made within 10 weld distances of another vertex, or a facet with
    such a corner that is narrower than that; where the lowest wall is under 20 weld distances high, half of that height
    and no less than one. `is_sound_weld()` alone looks within a tenth of the weld distance. The
    check does not tell a leftover from a shape that is that thin: what a distance at the clamp of the room leaves
    of a tip (a side of a prism of 64, 0.001 of the room short of the other side) is refused too. Walls that are
    no higher than the weld distance are `unsound` before anything is cut.
- **Far from the origin.** The weld distance follows the largest coordinate, as the step of a float does: a solid of size 2
  at 10,000 has floats 0.001 apart and a weld distance of 0.1. Cuts of 0.3 are given there, one of 0.05 is refused since
  it is under the weld distance, and at 100,000 the weld distance is 1 and no cut of that solid is given. Geometry far
  from its origin belongs under a node that is moved.
- **Limits.** The reach is no limit: `Extrude_faces_result::reach` names it, with `reach_facet`, and `distance_limit`
  is the room alone. With `Extrude_overlap::clamp` a distance over 0.999 of the room stops there and nothing is
  welded. Turned walls are what the cut is for; `turned_wall_count` counts them as without it.
- **Result.** `cut_state` is `cut`; `facet_sources` names the source facet of every piece, `corner_sources` the source
  corner of a corner that is one and none at a corner that the cut made, `wall_facets` the pieces of walls that are
  left. `moved_vertices` and `move_directions` are empty, as the topology follows the distance.
- **What it does not do.** Parts that meet outside the solid still overlap, which is the work of the Booleans, and a
  source that crosses itself or has parts on each other is refused where a volume meets it. A result can have an edge
  of four facets where an edge of a pit is an edge of the solid from end to end, as of two pits of one depth that meet at
  a corner; the next cut takes it, other operations may take it for open. A pit whose edge lies in a face of the solid or
  on a part of an edge touches it along a line and leaves it whole. A wall
  in the plane of one triangle of a facet that is not planar leans through that triangle and meets the other one near
  the diagonal: with a bend of less than some 20 degrees the vertex there is a leftover, and the walls are given. One
  triangle sunk of a box of triangles (44, a panel on each side) gives the walls at a few turns (4 of 2112 runs).
  Results at the clamp of the room have the slivers of the walls there.
- **The sweep.** `CutSweep.turned_placements` runs every case at 32 random turns with moves of up to 20 and fails on
  any wrong result and on more than 1 % of runs that give the walls (1 of 1824). Prisms of 8 to 64 sides and an L with
  caps of triangles are among the cases.
- **Cost.** The intersection runs on the whole mesh. Debug build, a box of 10,086 quads with a block of 441 sunk:
  490 to 570 ms, for 28 to 30 ms of the walls; of it the intersection 370 to 420 ms, the rebuild 60 ms, the search
  for crossings 13 ms, all else under 15 ms. Geogram is what grows faster than the mesh, where many triangles meet in one
  facet: 10,000 holes through a plate of 40,005 facets take 43 s, 36 s of it in Geogram, and the caps of 2,000 thin
  triangles around one corner 23 s, 20 s of it in Geogram. 10,000 pits in 40,011 facets take 9 s. 200 faces sunk through an older pit in 9,600 quads, where 1,198 of
  20,642 triangles are shared: 510 to 530 ms.

## Shell

`operation::shell()` (`erhe_geometry/operation/shell.hpp`) gives a surface a thickness: an outer surface, an inner one with
its facets reversed, and rim quads along the boundary of the surface. The facets of `open_facets` are left out of both
surfaces, and their outline gets a rim. Destination facets are the outer surface, the inner one, then the rim.

- **Result**: a closed mesh of a closed surface, in two components (a hollow); of an open one, or one with opened faces, a
  closed mesh of one component. The thickness of a box is exact: its volume is the difference of the two boxes.
- **Move**: a vertex goes to where the planes of its faces meet after they move by the thickness (the direction of
  `extrude_faces`, `surface_tools.hpp`), at most `miter_limit` (default 4, 1 or more) thicknesses far; the result counts the
  vertices that the limit holds short.
- **Side**: `inward` keeps the source as the outer surface, `outward` as the inner one, `both` moves each by half. The facets
  of the inner surface have the tag `inner` in every case, so the outer sides are "tag `side` without tag `inner`".
- **Touching faces**: facets that share a vertex but no edge there get a vertex each, so that no edge has four facets.
- **Attributes**: both surfaces keep the attributes of their facets, corner normals negated on the inner one. A rim facet
  has the attributes of the facet at its edge, a flat corner normal, texture coordinate 0 unfolded over the edge, and the tag
  `rim` alone. An edge sharpness is on both surfaces.
- **Refused**: a thickness of 0 or less, a miter limit below 1, a point that is not finite, an edge of more than two facets
  and two facets that disagree about the side. `destination` stays empty and the result says why.
- **Crossing surfaces**: a thickness above what the mesh has makes edges of a moved surface point against the edges they
  come from; the result counts them (`turned_edge_count`), and nothing is repaired. This local test costs one pass over the
  edges. `has_self_intersections()` compares all pairs of triangles and sees nothing in a box shelled over half its size,
  whose inner box comes out inverted without crossing, so shell does not call it. A surface that meets a distant part of
  itself, such as two walls of separate parts of a mesh, is not detected.

## Mirror

`operation::mirror()` (`erhe_geometry/operation/mirror.hpp`) reflects a mesh over the plane of a point and a normal, with the
facets turned so that they look outward. Destination facets are those of the source that stay, then their reflections.

- **Kept original**: vertices within `weld_distance` (default 0.0001) of the plane are moved onto it and shared by both halves,
  so a mesh cut at the plane comes out closed. Facets that lie in the plane are removed, as they would be walls inside.
  Vertices off the plane are never merged.
- **Removed original**: the reflection alone; nothing moves onto the plane.
- **Crossing the plane**: the mesh is not cut. A source on both sides overlaps its reflection, and the result says so
  (`halves_overlap`). An edge at which the mesh only touches the plane has four facets after the weld; the result counts them.
- **Attributes**: kept, corner and vertex normals reflected; the reflections have the tag `mirrored` beside their tags.

## Slice

`operation::slice()` (`erhe_geometry/operation/slice.hpp`) cuts a mesh at planes across one axis, on `Edit_mesh`. Every edge
that crosses a plane gets a vertex on it, and every facet that spans a plane is split along it; a facet that is not convex
gets one cut for each part of the plane's line inside of it. A vertex within 0.00001 of the mesh's extent of a plane is on
it, so no edge of no length is made. Positions of the old vertices, attributes, tags and edge sharpness stay, and a closed
mesh stays closed. The result gives the source facet of each facet.

## Bend, twist and taper

`operation::deform_simple()` (`erhe_geometry/operation/deform_simple.hpp`) moves the points of a mesh by their coordinate
along an axis (x, y or z). The range runs from `low` to `high` on that axis, by default the bounds of the mesh. Beyond the
range the mesh moves rigidly with the end of the range, so it stays continuous. The line along the axis through `center`
stays in place.

- **Bend**: the line becomes an arc of the same length that turns by `angle` degrees toward the axis `toward`. Each cross
  section turns with it. A bend about the middle line of a mesh keeps its volume nearly; points farther from the line
  toward the center of the arc than its radius are folded over, and the result counts them.
- **Twist**: the cross sections turn about the line, from 0 at `low` to `angle` degrees at `high` (right handed about the
  axis).
- **Taper**: the cross sections scale about the line, from 1 at `low` to `end_scale` (over 0) at `high`; the two scales
  are of the two other axes in the order x, y, z.
- **Cuts**: with `cuts` over 0 the facets are first cut (`slice`) at `low`, `high` and `cuts` planes between them. Flat
  faces then follow the curve; without cuts only the existing vertices move. The volume of a twisted mesh approaches that of
  the source as the cuts go up.
- **Normals**: corner normals turn by the cofactor matrix of the derivative, taken inside or beyond the range as the facet
  is; vertex normals are unset. An angle of 0 and scales of 1 change nothing (`is_identity()`).
- **Repeatability**: sines and cosines are `region_direction()` (`doc/erhe/region_2d.md`), so equal inputs give equal
  bits on every platform.

## Decimate

`operation::decimate_by_simplification()` (`erhe_geometry/operation/decimate.hpp`) makes a mesh of fewer triangles with
`meshopt_simplifyWithAttributes()` of meshoptimizer. The facets are triangulated by ear clipping (no point is added). The
target is either a share of the triangles (`ratio`) or a distance (`error`, in the units of the mesh); the borders can be
locked. A vertex of the simplifier is one point as seen by one tag set, one facet group (the material slots in the
editor), one texture coordinate (-0 is 0) and one side of a crease, so the boundaries between them stay as seams; texture
coordinates also weigh in the error. Edge sharpness stays on the edges that survive. A result is repeatable for one build
of the editor; across compilers and processors the bits may differ.

**Closed meshes.** The collapses of meshoptimizer do not check the link condition, so at small counts they can pinch a
closed surface: an edge gets four triangles, or two triangles lie on each other. Locking vertices does not prevent it, as
other vertices still collapse into them. The operation therefore compares the triangles of each result with those of the
source: closed, no two triangles on the same vertices, as many components and the same Euler characteristic. When the
first result fails, counts are asked from the requested one upwards, in steps of a sixteenth (at least 2), and the
smallest passing result is kept; `Decimate_result::triangle_count` is then over `target_triangle_count`. Vertices where
many texture coordinates meet, such as the poles of a sphere, are locked by the simplifier and limit how far the count
goes. A closed source whose triangulation is not closed (two quads back to back) cannot be checked this way and is
refused when its result is open.

**Normals.** A source with corner normals gives a result with corner normals, decided edge by edge. A facet is flat when
all its corners show its own normal. A crease is a hard edge ("Welded corners and hard edges") beside a facet that is not
flat; it is a seam, and the corner groups of its vertices are the sides. A result corner shows the mean normal of the
not flat source corners of its point and side, and the normal of its own triangle where there are none, so a flat shaded
mesh needs no seams. A source without corner normals gives a result without normals.

## Bevel edges

`bevel_edges()` (`erhe_geometry/operation/bevel_edges.hpp`) is composed on an `Edit_mesh` scratch: edges only, offset types
`offset` and `width`, loop slide, segments and profile. Blender's bevel is the behaviour reference. "Flat faces", "Bevel corners"
and "Bevel limit" below continue this section.

- **Which edges.** `selected_edges` are vertex pairs of the source in either order. An edge is beveled when it has exactly two
  facets that run along it in opposite directions, and each of its two vertices (a bevel vertex) has its facets in one fan
  (closed, or open at the boundary of the mesh; a closed fan of at least two facets) with the vertex once in each facet. The
  others stay, with a logged warning, and `Bevel_edges_result` counts them by reason: `skipped_boundary_edges` (one facet),
  `skipped_crowded_edges` (more than two), `skipped_opposed_edges` (two facets that run along it the same way) and
  `skipped_fan_edges` (a vertex that is not one fan). A pair that is no edge of the source is ignored and in no count. A
  selection without a beveled edge leaves the mesh unchanged.
- **The ring.** Around a bevel vertex v the fan is ordered counter-clockwise about the outward normal: ring edges e_0, e_1, ...
  and wedges W_j, the facet between e_j and e_j+1.
- **Offset lines.** A beveled edge has an offset line in each of its two facets: the line of the edge moved into the facet,
  perpendicular to the edge in the plane of the facet, by the offset. Offset type `offset`: the amount. `width`:
  amount / (2 sin(phi / 2)), phi the angle between the two in-facet perpendiculars of the edge, so that the bevel facet is
  `amount` wide at a right angle; a sine below 0.1 (two facets folded almost onto each other) counts as 0.1.
- **Boundary vertices.** The wedges between two consecutive beveled edges (a span) share one boundary vertex, which replaces v
  in each of them:
  - no unbeveled edge between: the meet of the two offset lines in their shared facet;
  - one unbeveled edge between, loop slide on: on that edge, at the mean of the places where the two offset lines come closest
    to it;
  - otherwise: the midpoint of the closest approach of the two offset lines (their meet when they intersect);
  - an end span of an open fan (a boundary edge of the mesh at its end): where the offset line comes closest to the unbeveled
    edge next to the beveled one.

  A closed fan with a single beveled edge e_i gets a boundary vertex on each of its other edges: on e_i+1 and e_i-1 where the
  offset lines come closest to them, on every edge further around at the amount along the edge. The wedges W_i and W_i-1 take
  one of them, every other wedge the two on its edges. `Bevel_between::planar` changes what a span with unbeveled edges between
  and that single beveled edge get ("Bevel corners").
- **The result.** Every facet with a corner at a bevel vertex is rebuilt with that corner replaced by the chain of its wedge's
  boundary vertices. Each beveled edge becomes one quad (an edge facet) between the boundary vertices at its two ends in its
  two facets. The boundary vertices of a bevel vertex in ring order make one vertex facet when there are three or more (with
  two the edge facets meet directly). The bevel vertices and the beveled edges are deleted. Edge and vertex facets have the tag
  `bevel` ("Facet tags").
- **Provenance.** A boundary vertex copies its bevel vertex. Its corner in a rebuilt facet interpolates the original corners of
  that facet: linearly between the corner at the bevel vertex and the corner at the far end of the edge it lies on, by the
  signed share of that edge's length (a vertex behind the corner, at a face corner above 180 degrees, extrapolates), or by
  mean value coordinates in the original plane of the facet when it lies on no edge of the facet. The corners of an edge facet
  copy the original corners of its two facets at the matching ends, and its source facet is the facet on its right. The
  corners of a vertex facet average every original corner at the bevel vertex; its source facet is the first facet of the fan.
- **Segments and profile.** With segments n > 1 each end of a beveled edge gets a profile: n + 1 samples from the corner of the
  edge facet in its right facet (B_r) to the one in its left facet (B_l), the n - 1 inner ones new vertices. With V the bevel
  vertex, C = B_r + B_l - V and (x, y) a point of the unit superellipse |x|^r + |y|^r = 1 from (1, 0) to (0, 1), sample k is
  C + x (B_r - C) + y (B_l - C) = V + (1 - y)(B_r - V) + (1 - x)(B_l - V). The exponent is r = 1 / (1 - profile): profile 0 is
  the straight chamfer, 0.5 the quarter circle (a true circle when B_r - V and B_l - V are perpendicular and equally long), 1
  the square corner (the samples lie on the two legs B_r - V - B_l, on the original facets; an even count puts the middle one
  at V). The samples are spaced evenly by arc length on the unit curve and symmetric, so the profile from B_l to B_r is the
  same vertices in reverse. Blender's concave profiles (below its 0.25) are not offered.
  - Each beveled edge becomes a strip of n quads between the matching samples of its two end profiles (the edge facets).
  - A rebuilt facet whose chain holds both ends of a profile (a single beveled edge at a vertex of three edges: the facet
    across the vertex) gets the samples between them.
  - At a vertex with exactly two beveled edges on a closed fan the two edges share one profile: the strips run through, and
    there is no vertex facet. They meet in a crease along that profile; "Round corners" joins them without one.
  - A vertex facet of a vertex with fewer than three beveled edges, or of an open fan, gets the samples of the profiles along
    its sides.
  - At a vertex with three or more beveled edges on a closed fan the vertex facet is the cutoff patch. Side i of the one
    segment vertex facet is now the profile Q_i[0 .. n], with Q_i[n] = Q_i+1[0] the shared boundary vertex. With h = n / 2
    rounded down, the centre facet takes Q_i[h] and, for odd n, Q_i[n - h] of every side in ring order; each boundary vertex
    Q_i[n] is filled up to the centre facet by a triangle (Q_i[n - 1], Q_i[n], Q_i+1[1]) and h - 1 quads
    (Q_i[n - j - 1], Q_i[n - j], Q_i+1[j], Q_i+1[j + 1]), j = 1 .. h - 1. "Round corners" puts a smooth grid in its place.

  Profile vertices copy the provenance of their bevel vertex. Their corners in a rebuilt facet interpolate like a boundary
  vertex off the edges of the facet; in a strip quad they blend the corners of the right and the left facet at that end by the
  index of the sample; in the vertex patch they average every original corner at the vertex. The patch facets count as vertex
  facets.
- **Edge sharpness.** The sharpness of a beveled edge goes with the edge. The new edges carry none, except that an unbeveled
  edge which a boundary vertex lies on (a ring edge, shortened by the bevel) keeps its sharpness on the shortened edge. Edges
  away from the bevel keep theirs.
- **Normals.** "Bevel shading" below.
- **The report.** `Bevel_edges_result` holds destination indices, ascending: `boundary_vertices` (the new vertices: boundary
  vertices, profile samples and the middle of a divided vertex facet), `edge_facets` (segments per beveled edge) and
  `vertex_facets` (with the patch facets), and `beveled_edges`, the count of beveled edges. `boundary_directions[i]` is the
  direction of `boundary_vertices[i]` per unit amount: the vertex is at the original position of its bevel vertex plus amount
  times the direction. Every placement rule is linear in the amount, so the directions are exact for both offset types, any
  segments and profile, at fixed topology: a caller drives the amount by moving the vertices along them without running the
  operation again. With a `Component_remap` the destination selection is the edge and vertex facets with their edges and vertices; the
  source selection is not carried.

### Bevel shading

`Bevel_edges_options::shading` says which corner normals the new facets (edge facets and vertex facets) get.
The facets beside them keep the normals that interpolation gives them under every shading.

- **`carried`** (the default, and the Bevel Edges node): what interpolation gives the corners. A strip blends from one face
  to the other by the index of the sample; a vertex facet has one normal.
- **`smooth`**: the two rims of a strip have the normals of the faces there. Sample (x, y) between them has the direction of
  x^(r - 1) times the right face's normal plus y^(r - 1) times the left one's, r the exponent of the profile: for a right
  angle the normal of the curve, for profile 0 one normal between the rims, for profile 1 those of the two faces. A corner of
  a vertex facet has the mean of the strips' normals at its vertex, and where no strip ends that of the faces. So no crease is
  inside the bevel or beside it, and the end of a strip in a face stays one. It reads `corner_normal`: without one
  on the source corners nothing changes. `store_shown_frames()` stores on every corner the normal (tangent, bitangent) that a
  mesh shows under another `Normal_style`.
- **`flat`**: each new facet has its own normal, as `facet_normal` and on the corners that have one. At amount 0 the new
  facets have no area: they store a zero `facet_normal`, which follows a live move (`Frame_carry`), and no corner normals.

Stored tangents are made square to a normal that is replaced (`replace_corner_normal()`). Inside the operation a normal
is part of its scratch corner (`Edit_corner::normal`), so it stays with the corner through the weld at the limit.

### Round corners

`Bevel_edges_options::corner` = `Bevel_corner::round` joins two beveled edges that share a corner of a face without a crease,
and three in a part of a sphere. `sharp` (the default) leaves every rule of "Bevel edges" as it is. `spread` is the width of
the join in amounts (1; 0 is sharp).

- **Two beveled edges.** V is the bevel vertex, M the meet of their offset lines in the face that they share, T the new vertex
  on the other side, u_a and u_b the unit directions of the edges, d the angle by which they turn, (x, y) the samples of the
  profile. The crease of a sharp corner is C_k = V + (1 - y_k)(M - V) + (1 - x_k)(T - V). The join is a fillet of it that
  narrows from `spread` times the amount at M to nothing at T: row k, column j (0 .. n) is
  C_k + (1 - y_k) spread amount (sin^2((d - p) / 2) u_a + sin^2(p / 2) u_b) / sin^2(d / 2), p = j d / n.
  - Row 0 is an arc of a circle in the shared face that touches both offset lines; that face takes it in the place of M.
    Columns 0 and n are the ends of the two strips, on the same lines as without the join. The patch is tangent to the
    strips and to the face, at a convex corner and at a concave one.
  - The patch has n x n facets, which are vertex facets: flat quads, as the rows are parallel, and triangles at T. T is one
    vertex, where the edge between the two bevels, which stays sharp, begins. A row narrower than 0.0001 of the first is one
    vertex on that edge (a profile near 1, many segments), and the patch ends there.
  - With one segment the corner is the triangle of the two ends of the arc and T.
  - `Bevel_between::planar` can give the other side two vertices ("Bevel corners"). The crease then runs from that of the one
    to that of the other with a step that has no slope at either strip, the patch ends at the edge between them, and its
    facets are triangles.
- **Three beveled edges, no other edge at the vertex, more than one segment, profile below 1.** With B_i the three new
  vertices, E_i = (B_0 + B_1 + B_2) / 2 - B_i is the image of an axis of a unit cube corner, and the corner is the image of
  the octant of |X|^r + |Y|^r + |Z|^r = 1 in it: a sphere at a right corner. The profile at the end of a strip has its
  corner at the part of E_i along the edge, in place of V, so that the strip ends where the octant begins. Where E_i is not
  along its edge, a term that is nothing at the two other sides turns the patch to the strip there. Where an E_i is more than
  45 degrees off its edge (the edges do not all turn one way) the corner is the cutoff patch. The grid has h x h quads
  at each corner (h = n / 2 rounded down), and for odd n a strip between each two of them and a triangle in the middle.
- **Sharp all the same.** Two edges that turn by less than 30 degrees (a rim of many sides: the crease there is the one
  between the sides); two that share no face; an open fan; two or more edges on the other side with `Bevel_between::planar`;
  more than three beveled edges; profile 1, which is the shape of the source.
- **Amount.** Every new vertex is V plus the amount times a direction, so the limit, the clamp and a live move work as without
  ("Bevel limit"). The arc takes room along its edges: a right corner at both ends of an edge needs 2 (1 + `spread`) amounts
  of it, where a sharp one needs 2.
- **Normals.** With `Bevel_shading::smooth` row k, column j has x^(r - 1) times the normal of the shared face plus y^(r - 1)
  times a normal that turns from the one face beside to the other. At T, where the surface has none, each facet takes that of
  its column. The octant weighs the normals of its three faces by X^(r - 1), Y^(r - 1), Z^(r - 1).
- `Bevel_edges_result::round_corners` counts the vertices with a join.

## Flat faces

A flat edge is an edge that no selection holds ("Selection rules": two facets of one plane that run along it in opposite
directions); `is_flat_edge_angle()` of `erhe_geometry/selection_rule.hpp` is the one test. For `bevel_edges()` the facets
joined by flat edges are one face, so a triangulated solid gets the bevel of the same solid with n-gon faces:

- Around a bevel vertex a flat edge is left out of the ring of edges unless it is beveled or has a sharpness. The wedges
  between two remaining edges are one sector, and the placement rules run on sectors: an offset line lies in the plane of
  the sector (the normal of the summed vector areas of its facets), nothing slides along a flat edge, and no vertex facet
  lies in a face. A sector of one wedge uses that facet's own normal, so a mesh without flat edges keeps its result bit
  for bit. At a vertex with flat edges only (inside one face) every edge stays in the ring.
- A closed ring of two sectors is a vertex in a crease between two faces, with its two edges only or with flat edges
  besides. With both edges beveled the bevel runs through: each face gets one new vertex, where its two offset lines meet
  (on a straight crease, their common point). With one beveled edge the bevel ends there: it keeps its full width at the
  vertex, and a triangle runs from there to a point at the amount along the crease (with segments, a triangle from that
  point to each segment of the profile, which is not in one plane with it).
- A sector's chain of new vertices goes to its wedges. With one new vertex every wedge takes it. With two (A at the
  sector's last edge, B at its first) each flat edge inside is joined to one of them: the wedges before it take B, those
  after it A, and one wedge takes both. That wedge lies between two edges on the inner side of the line from A to B, so
  that its corners at A and B turn outward; among those the flat edges go to the end that is closer to their line, unless
  another of those wedges leaves a larger limit ("Bevel limit"). Where
  one flat edge alone is on the inner side (a face corner above 180 degrees, whose chamfer adds to the face) no wedge takes
  both: the flat edge is joined to A and to B, and triangles of the face fill the gap between its far vertex and each two
  chain vertices in a row (the profile samples included). All of this is decided from directions, so the topology is the
  same for every amount.
- A corner of a rebuilt facet of such a sector takes its attributes from the facet of the sector that the new vertex lies
  in, by mean value coordinates in double precision (`compute_precise_mean_value_weights()`).

## Bevel corners

A span of a bevel vertex is the sectors ("Flat faces") from one beveled edge to the next, with the unbeveled edges between them.
`Bevel_edges_options::between` says how many new vertices a span gets. `Bevel_between::one_vertex` (the default) gives it one
("Bevel edges"); the faces of the span bend where that vertex is in no line that they share. `Bevel_between::planar`
keeps every face of the source in its plane and every edge facet between its two offset lines:

- No edge between: the meet of the two offset lines in their face, as with `one_vertex`.
- One edge between. Its line is all that its two faces share, and the two offset lines reach it at a and b amounts from the
  vertex (below zero: behind the vertex, at a face corner above 180 degrees).
  - a and b one place: one vertex on the edge at their mean, whose corners take the attributes of the edge and which keeps its
    sharpness. They are one place within a ten-thousandth of each other (a prism), and further apart where both are within a
    hundredth of the mean and the end of neither edge facet turns about its beveled edge by more than a flat edge folds
    (`selection_angle_slack_degrees`, 0.1 degrees). The turn is (mean / place - 1) cot(phi / 2) / 2, phi the angle of the
    faces of the beveled edge, so at a right angle places within 0.35 % of their mean are one. An edge facet is then up to
    a hundredth of its offset off its width at that end, and its corner there up to tan(0.1 degrees) = 0.17 % of its width
    out of its plane.
  - Loop slide, a and b on one side of the vertex and neither more than twice the other: one vertex on the edge at their
    mean. The faces are planar; the two edge facets reach 0.75 to 1.5 times as far into that face as asked at that end, and their ends turn by
    up to atan(0.2 cot(phi / 2)), 11 degrees at a right angle. (The turn of the end of the nearer bevel is
    atan((q - 1) / (q + 3) cot(phi / 2)) for places in the ratio q: 6 degrees at 1.5, 18 at 3, 32 at 8, where an edge facet
    with segments crosses itself at any amount.)
  - Else (no loop slide, a and b further apart than that, or on two sides of the vertex, whose mean says nothing): two vertices, P on the edge and X
    on one of the two offset lines, where the plane of the other bevel (the plane of its two offset lines) cuts it. P is
    where the line of the cutting bevel reaches the edge. The face of the cutting bevel takes P, the other face X and P, and
    P, X and the new vertex of the face across make a vertex facet, a triangle in the plane of the cutting bevel. X has to lie
    inside its face: past the place where its own line reaches the edge. The bevel that reaches further along the edge (the
    larger of a and b) cuts where that holds: at a convex vertex of three faces the result is the solid behind the two bevel
    planes. Otherwise the other bevel cuts, when its P is on the edge itself (above zero): the two rim edges of a hole whose
    walls slope, where the wall of the deeper bevel keeps the piece above the shallower one. Where neither holds, both lines
    get their own vertex on the edge: the face of the nearer one keeps a straight corner at the other, and the triangle is a
    ridge.
- Two or more edges between: a vertex on each, on the first and the last where the offset lines reach them. An edge further
  in is cut by the planes of the two bevels (a plane that meets its line behind the vertex, or runs along it, does not cut
  it): its vertex is at the deeper cut, from where on the edge is as it was. At a vertex of convex edges that is the solid
  behind both planes, at one of concave edges the solid with both fills, and where the edges are of both kinds the place up
  to which a bevel has taken or covered the edge. Where neither plane cuts the edge the vertex is at the amount along it.
  Each face between two of these vertices takes both, and the vertex facet takes them all.
- A single beveled edge that ends at a vertex of four or more edges: the edges that its offset lines do not reach get their
  vertex where the plane of the bevel cuts them, so at a vertex of convex edges the vertex facet lies in that plane and the
  bevel is the solid behind it. An edge that the plane does not cut has its vertex at the amount along it.
- A vertex facet of more than three corners is divided into triangles where its corners are in no plane: where one is
  further from their mean plane than 0.000218 of the size of the facet, a fold of 0.1 degrees along the diagonal of a
  square. The triangles are those of the hull of the corners that the bevel vertex sees, which at a vertex of convex edges
  (and of concave ones) makes every diagonal turn as the edges do. Where not all corners are on that hull (a vertex of
  convex and concave edges) a new vertex at the mean of the corners is joined to each side. The centre facet and the quads of
  the cutoff patch are divided alike.
- With segments, a vertex facet of three corners that has a profile on two of its sides, both from one corner (the triangle
  above; two edges between two beveled edges that share a face), is made of triangles between the samples of the two profiles,
  which lie in two planes.

Every choice reads directions, so the topology is the same for every amount, and the new vertices on edges and in faces are
corners of rebuilt facets, which the limit looks at ("Bevel limit"). What `planar` leaves:

- With `one_vertex` a vertex facet of more than three corners is in one plane only by symmetry, and loop slide takes the mean
  of any two places on one side of the vertex: at the 7 degree corner of a blade (1 and 8) an edge facet with segments
  crosses itself at any amount.
- Where a and b are further apart than one place, up to a hundredth of their mean, the triangle of the corner is that much of
  the amount wide, and a bevel of its edges is limited to about that width.
- On the first and the last edge between, the vertex is where its own offset line reaches the edge also when the plane of the
  other bevel cuts deeper there.

## Bevel limit

Every new vertex of `bevel_edges()` sits at its bevel vertex plus amount times its direction, so a rebuilt facet (a facet
with a corner at a bevel vertex, and each triangle that joins a flat edge to a chamfer) is a polygon whose corners move on
straight lines in its plane. `Bevel_edges_result::amount_limit` is the least amount above zero at which one of them
degenerates: two of its corners meet, or a corner reaches an edge that it is no end of. Each is a root of a linear or
quadratic function of the amount, found in double precision from positions and directions alone, so the limit is the same
for every amount asked for, also for 0. Three corners that stay on one line count only when two of them meet. The places
and directions are float values, each off by up to a millionth of the largest one of its facet, and each coefficient of
the function is judged against what that leaves open in it: a coefficient below its rounding is zero, so a corner that
starts on the line of an edge and leaves along it gives no root on a turned solid, and a coefficient above it is kept as
it is. An edge facet,
and each quad of its strip with segments, is looked at too: it is in no plane where loop slide or a vertex shared by two
places twists it, and its limit is the least amount at which it stops being convex seen along its own normal (the product of
its vector area and the vector area of a corner triangle, a quadratic function of the amount once the square of the amount
is divided out). A corner of an edge facet that is straight or turned over from the start is no matter of the amount and sets
no limit. Below the limit the facets are sound and the topology is that of amount 0; the vertex facets follow from these and
are not looked at. The limit sees one facet at a time: bevels that meet across the solid, and a width that a face has
room for once an edge or a piece of it is gone, are outside of it.

- `limit_cause` says what sets the limit. `edge`: an edge of the source between two faces is used up by the new vertices
  at its ends (`limit_edge`, source vertices, and `limit_edge_length`). `facet`: anything else, a flat edge included;
  `limit_facet` is the source facet, which is set for an edge too, and for an edge facet is the facet on its right. Of two
  causes at one amount the edge is named.
- Where a flat edge can be joined to either end of a chamfer ("Flat faces"), the wedge that takes both ends is the first
  choice unless another leaves a larger limit for the facets of its sector, with the chains of the other vertices as they
  are then. The choice reads no amount.
- `Bevel_overlap::allow` (the default) takes the amount as it is. `Bevel_overlap::clamp` gives the bevel of the limit for
  every amount from 0.99999 of it up (the limit is a `float`), in `amount_used`, and welds there: new vertices of one facet
  at one place become one vertex, an edge with a new vertex inside it gets a vertex there that is welded to it (the facet
  across that edge keeps a straight corner), and the facets left with fewer than three corners go. Two vertices are at one
  place by the measure of the limit: closer than a hundred-thousandth of the way the two have come toward each other (their
  distance at amount 0 plus the amount times the difference of their directions), and in any case closer than a millionth
  of the size of the mesh, below which float positions tell nothing. Where an edge facet sets the limit nothing meets, and
  nothing is welded. The result is closed as the source is, has no facet without area, and does not depend on the amount
  asked for. A piece that the weld cuts off an edge facet or a vertex facet is in the list of that facet
  (`follow_weld()`, `erhe_geometry/operation/polygon_limit.hpp`).
- The weld stays where it leaves a sound mesh, by `is_sound_weld()` of "Extrude limit" over the facets that the bevel
  made or changed (`Edit_mesh_operation::get_changed_facets()`): all twelve edges of a box meet in an octahedron. Else
  the clamp gives the bevel of 0.999 of the limit (`c_limit_stop`), in `amount_used`, and welds nothing, which is the
  result of that amount asked for, bit for bit: two opposite parallel edges of a box, whose weld would leave one quad,
  and a tetrahedron with a path of three beveled edges, which would be left as one facet, keep a solid a thousandth
  of the limit thick. So of a closed source the result of a clamp is closed and has facets. The remap and the lists of
  the result are those of the mesh returned.

## Inset

`inset_faces()` (`erhe_geometry/operation/inset_faces.hpp`) is composed on an `Edit_mesh` scratch. Blender's inset is the
behaviour reference. A face is the facets joined across the edges inside a face: flat ("Flat faces") and without a sharpness.
"Inset limit" below continues this section.

- **Region** (`individual` off). The region is the selected facets; with `outset` every other facet. An outline edge is an
  edge of a region facet that also has a facet outside the region, or that has no other facet (a mesh boundary edge) while
  `boundary` is on. Around each vertex of an outline edge the region facets split into fans: two region facets are in one
  fan when they share an edge at the vertex whose facets all lie in the region. Every fan with an outline edge at the vertex
  gets its own inset vertex, a copy of the vertex, and the fan's facets move onto it; a vertex where the region touches
  itself (a pinch) so gets one inset vertex per fan. The facets outside the region keep the original vertex, however many
  fans they form (Blender glues those back together). A rim facet fills between each outline edge, which stays in place,
  and its copy on the inset vertices: one quad per outline edge (outer corners a, b, inner corners b', a'). A mesh boundary
  edge of a region facet that is no outline edge (`boundary` off) moves with the region and gets no rim facet. A region
  without outline edges (every facet of a closed mesh) leaves the mesh unchanged.
- **Tangents.** Each outline edge holds the unit tangent in the plane of its face, perpendicular to the edge and pointing
  into the face ("Inset limit" says which normal the plane has).
- **Thickness direction, two outline edges** at the vertex in its fan: the normalized sum of their tangents. `even_offset`
  scales it by 1 / cos(half angle), the reciprocal of its dot product with either tangent, so the inset edges lie at the
  thickness from the outline edges at a corner of any angle.
- **Edge rail.** With `edge_rail` a fan that holds exactly one rail at the vertex moves along it instead, toward the
  original position of the neighbour vertex; even offset scales it by the reciprocal of its mean dot product with the
  tangents. A rail is an edge between facets of the fan that is not inside a face. The dot product of a rail with the
  tangent of an outline edge is the sine of the angle between the two, and the share of the thickness that the rim of that
  edge keeps at the vertex. A rail is taken where it is at least 0.1 (about 6 degrees) for every outline edge of the fan,
  in one plane or two. A rail that runs along an outline edge (the fold between a top and a front goes on past the face
  taken) or outside its face is not taken: the vertex then moves as it does without edge rail.
- **The outline turns back.** Where the two outline edges lie in different planes and their tangents t1, t2 have a negative
  dot product c (a reflex corner of a prism top taken with one side there), no point is at the thickness from both edges.
  The vertex moves by (t1 + t2) / (1 - c): the exact miter at c = 0 and nothing for opposite tangents, so the rim narrows to
  (1 + c) / (1 - c) of the thickness at the vertex. Uneven offset takes that vector / sqrt(2), its ratio to even offset at
  c = 0.
- **One outline edge** (the fan ends at a mesh boundary edge that is no outline edge, `boundary` off): along that unsplit
  mesh boundary edge, so the inset stays flush with the mesh boundary; even offset scales it by the reciprocal of its dot
  product c with the tangent. That holds for c of 0.1 and more. Where the mesh boundary edge runs nearer along the outline,
  flush would take the vertex far along it, and the vertex moves by the tangent plus c / 0.01 times the part of the unit
  vector of the mesh boundary edge that is at a right angle to the tangent: the same place at c = 0.1, less of the slide
  below it, and the tangent alone for c of 0 and less (a mesh boundary edge that continues the outline, or turns out of the
  face). The vertex is at the thickness from the outline edge for every c and at most ten thicknesses from its place; uneven
  offset takes the unit vector of that sum. The mesh boundary edge can lie in another plane than the outline edge.
- **Three or more outline edges** in one fan (only at a non-manifold vertex): the normalized sum of all their tangents, even
  offset scaling it by the reciprocal of the mean dot product with them.
- **Relative offset** further scales the direction by the mean length of the fan's outline edges at the vertex. Every
  scaling reciprocal is taken of a cosine of at least 0.001.
- **Bent vertices.** `Inset_faces_result::bent_vertices` counts the inset vertices that take no rail and bend a face or
  narrow a rim: the thickness direction leaves the plane of a facet of the fan (a sine over 0.001), or the outline turns
  back. A vertex over a fold whose direction lies in every plane of its fan is not counted: the four sides of a box as a
  region move each corner along its upright, and the top and one side of a box move the ends of their edge along it.
  Edge rail takes a bent vertex where one rail lies between its outline edges; with two or more rails between (three sides
  at the apex of a pyramid) no vertex keeps every face flat. `bent_rail_vertices` counts, with edge rail off, the bent
  vertices that edge rail would take.
- **Depth** moves every vertex of the region facets (the inset vertices and the unsplit vertices inside the region) to the
  point at the depth in front of the planes of its faces: one plane moves along its normal, two along the sum of their
  normals, three to the meet of the three moved planes. The normalized sum of the normals of the facets at the vertex,
  scaled by the shell factor (the reciprocal of the mean dot product of that direction with those normals), is taken where
  it is that point, and where no such point exists (four or more planes without a common point; a face of several facets
  then counts once). With `outset`, depth moves the facets taken in place of the region: their vertices get the depth
  directions by the same rule and no thickness direction, and the region stays.
- **Individual** (`individual` on; `boundary`, `outset` and `edge_rail` do not apply). The faces are the selected facets
  joined across the edges inside a face whose two facets are both selected, and each face gets its own rim. A face of one
  facet gets its own copy of each of its vertices and a rim quad per edge; a copy moves along the normalized sum of the
  tangents of the facet's two edges at the corner, with the same even and relative scaling (relative: the mean length of
  those two edges), and depth moves it along the facet normal. A face of several facets is inset as a region of its own by
  the rules above, with every mesh boundary edge an outline edge; depth moves it along the normal of its summed vector
  areas.
- **Attributes and tags.** An inset vertex copies its vertex. A moved facet keeps its source facet and corners; with
  `interpolate` the corners at moved vertices sample their provenance, and so every corner attribute, from the facet's
  corners before the move, by mean value coordinates of the moved position in the plane that the facet had ("Mean value
  weights"). A rim facet
  takes the source facet of its region facet: its outer corners copy that facet's corners before the move, its inner
  corners the facet's moved ones. The sharpness of each edge of a region facet goes to its moved copy, and an outline edge
  keeps its own. A rim facet has the tag `rim` beside the tags of its face ("Facet tags").
- **The result.** `Inset_faces_result` lists, in destination indices and ascending, the inset vertices (the copies and, in
  region mode, the unsplit vertices inside the region; with outset also the vertices of the facets taken), the moved
  facets and the rim facets. `inset_directions[i]` is the thickness direction of `inset_vertices[i]` with its scaling (zero
  for an unsplit vertex) and `depth_directions[i]` its depth direction, so the vertex is at its place of thickness and
  depth 0 plus thickness times the one plus depth times the other. The topology does not depend on the amounts, so a caller
  drives both by moving the vertices without running the operation again. With a `Component_remap` the source selection
  goes to the result without the rim facets: a selected facet maps to its moved facet, with outset to itself.

## Inset limit

Every inset vertex of `inset_faces()` sits at its place plus thickness times its thickness direction plus depth times
its depth direction, so at one depth the corners of a moved facet and of a rim facet move on straight lines as the
thickness grows. `Inset_faces_result::thickness_limit` is the least thickness above zero at which one of these facets
degenerates, by the measure of "Bevel limit" (`erhe_geometry/operation/polygon_limit.hpp` holds the code of both): two
corners meet, or a corner reaches an edge that it is no end of. It is found from places and directions alone, for the
depth asked for and for any thickness asked for, also 0. Below it the facets are sound and the topology is that of
thickness 0. A region without an outline has no limit.

- **Which facets.** A moved facet is looked at in its own plane, at the depth. A rim facet is looked at in the plane of
  its face and without the depth. With even offset on a flat face a rim follows its moved facet, and the two give one
  limit; with uneven or relative offset the two ends of an outline edge are not at one distance from it, and the rim
  crosses itself first.
- **The cause**, named as for the bevel (`Limit_cause`, `erhe_geometry/operation/limit_cause.hpp`). `edge`: the copy of
  an edge of the source is used up by the vertices at its ends, an edge of the outline or an edge between two faces
  (`limit_edge`, source vertices, and `limit_edge_length`). `facet`: anything else, a flat edge inside a face included.
  `limit_facet` is the source facet of the moved facet or of the rim, and is set for an edge too. Of two causes at one
  thickness the edge is named.
- **Faces divided into facets.** The limit sees one facet at a time, so it is the room of the facets: a face whose
  facets are thin has less room than the face as one facet, and a vertex inside a face ends the room where the outline
  reaches it.
- **Bent vertices.** Where `bent_vertices` counts a vertex, its facets leave their planes, and a facet is looked at
  along the normal that it had before the inset. The limit is then the least thickness at which a facet degenerates
  seen along that normal: vertices that meet there are apart in space, the facet still has area, and it can fold in
  its own mean plane a little earlier or later. Of 14.5 thousand random insets with bent vertices, or with a depth over
  a fold, 585 were still sound at 1.02 of the limit, and of 39 thousand results at 0.3 to 0.98 of it about 140 were not
  sound.
- **Depth over a fold.** A rim that ends at a vertex whose depth direction is not the normal of its face (a region over
  a fold, with a depth) stands askew on its face. It is still looked at without the depth, which is an estimate: of
  2240 random regions of a top and one side with a depth, 20 had a rim that crossed itself within 2 % below the limit,
  or a sound result within 2 % above it. Depth has no limit of its own.
- **The outline turns back** ("Inset"): the copy that lies on its
  vertex sets no limit, since the two are together at every thickness.
- `Inset_overlap::allow` (the default) takes the thickness as it is, and the topology never depends on the amounts.
  `Inset_overlap::clamp` gives the inset of the limit for every thickness from 0.99999 of it up, in `thickness_used`,
  and welds as the bevel does, at any thickness: inset vertices of one facet at one place become one vertex, an inset
  vertex on an old vertex becomes that vertex, an edge with an inset vertex inside it gets a vertex there, and the
  facets left with fewer than three corners go. So the copies that lie on their vertices where the outline turns back
  are welded below the limit too, and at thickness and depth 0 the result is the source. Of an input without coincident
  vertices the result is closed as the source is and has no facet without area. Where the weld at the limit leaves
  no sound mesh (`is_sound_weld()`, "Extrude limit", over the moved facets and the rims: each facet of a curved
  quadrant inset by itself, whose rims meet four at an edge) the clamp gives the inset of 0.999 of the limit
  (`c_limit_stop`) in `thickness_used`, which is the result of that thickness asked for, bit for bit. `inset_vertices`, `inset_facets` and
  `rim_facets` leave out what the weld removed, and a piece that the weld cut off a facet is in the list of that facet:
  a piece of a rim is a rim, which the remap leaves out. Where vertices are bent nothing meets in space, and nothing is
  welded there. Where two pairs of vertices meet at thicknesses within a ten-thousandth of each other (a rail between
  unequal slopes is that far off the exact offset), the second pair is still apart at the limit by more than the measure
  of the weld, and an edge of about 1e-5 of the size of the mesh stays.
- **Turned rims.** With `outset` and a depth the outline edges move with the faces taken while the copies stay on the
  region, and a depth that moves the faces past the copies turns the rims over: the top of a box with outset, thickness
  0.05 and depth -0.2 sinks below the copies on the sides. A region over a fold with a depth can do the same at its
  ends. `turned_rims` counts the rim facets of the result whose normal has a cosine below -0.0001 with the normal of
  their face (a wall, from depth alone, is not turned). `thickness_least` is the thickness above which every rim has a
  width at both ends, seen in its face: the largest ratio of what the depth takes from the width at an end to what a
  unit of thickness adds there, 0 where the depth takes nothing, and infinity where no thickness serves. The thickness
  is not raised to it: the caller says it.
- **Tangents.** The tangent of an outline edge lies in the plane of its face: the normal of the summed vector areas of
  the facets of the face where there are several, in double precision, and the normal of the facet where the face is
  that facet alone. The float normal of a thin facet of a face is off by up to 1e-4 and is not used for it: vertices
  stay in the plane of the face, and two that meet at the limit meet in space.

## Dividing concave facets

`divide_concave_facets(source, destination, options, result)` (`erhe_geometry/operation/divide_concave_facets.hpp`) puts
strictly convex facets in the place of each flat facet that has a corner that is straight or points inward: what a bevel of
a reflex edge, a weld at the bevel limit or a Conway operator leaves. A consumer that takes convex facets alone calls it;
`bevel_edges()` does not, as its topology may not depend on the amount ("Bevel limit").

- **Which facets**: those with a corner whose turn has a sine of `least_turn_sine` (0.00001) or less, and those whose
  outline goes around more than once. Every other facet is copied: its corners in their order, with its attributes.
- **The pieces** are over the vertices of the facet: no vertex is added or moved, and every vertex of the outline is a
  corner of a piece, also one inside a straight edge, so the facet across that edge still meets it there and the mesh is
  closed as it was. They are the triangles of the constrained Delaunay triangulation of the outline, joined over the longest
  inner edges first where both ends stay convex corners (`planar_mesh.hpp`, as `region_convex_pieces()` does,
  `doc/erhe/region_2d.md` "Convex pieces"): an L gives two quads.
- **The plane** is that of the Newell normal through the mean of the vertices. The positions go to a grid of 2^30 steps
  across the facet for the exact predicates; only the choice of the inner edges reads them.
- **What a piece keeps**: the tags of its facet, the attributes of the corners at its vertices, and its place in the order
  of the facets (the pieces of a facet stand where it stood, in the order of their lowest corner).
  `Divide_concave_facets_result::source_facets` names the facet of each destination facet, for the facet attributes that
  the caller owns. Edges of the source keep their sharpness; the new inner edges have none.
- **Facets that stay as they are**, counted in the result (`get_left_count()`):
  - `not_flat_count`: a vertex is farther than `flat_distance` from the plane (unless set: 0.00001 of the largest side of
    the bounds of the mesh). Its pieces would not be in one plane, and which triangles it is made of is for the author to
    say.
  - `crossed_count`: the outline crosses or touches itself, two vertices are at one place, or it has no area.
  - `thin_count`: a piece would have a corner of almost no angle, as the facet has one: a triangle, or a spike. No division
    cures it.

## Selection rules

A `Selection_rule` (`erhe_geometry/selection_rule.hpp`) describes which facets or
edges of a mesh an operation takes: "the top", "the sharp edges", "where the sides
meet". It names no index, so one rule serves every mesh. The `select_` functions
make the rules; a rule never changes and is shared by pointer.

`evaluate_facets()` and `evaluate_edges()` apply a rule to a `Geometry`. Each rule
has both forms, and the caller asks for the one its operation takes:

| Rule | As facets | As edges |
|---|---|---|
| `select_all()` | all | all |
| `select_tag(name)` | those with the facet tag | the edges of these facets |
| `select_normal(direction, tolerance)` | those whose normal is within `tolerance` of the direction | likewise |
| `select_slope(up, least, most)` | those whose normal is `least` to `most` from `up`: 0 a floor, 90 a wall, 180 a ceiling | likewise |
| `select_sharp(limit, bend)` | those with such an edge | those where the normals of the two facets are more than `limit` apart; `convex` or `concave` ones alone if asked |
| `select_boundary()` | those with such an edge | those with one facet |
| `select_between(a, b)` | those with such an edge | those with one facet of `a` and another one of `b` |
| `select_outline(a)` | those with such an edge | those with a facet of `a` and one that is not, or with one facet alone, which is of `a` |
| `select_both(a, b)`, `select_either(a, b)`, `select_without(a, b)` | what `a` and `b` take as facets, combined | what they take as edges, combined |
| `select_none_of(a)` | the facets that `a` does not take | the edges that it does not take |

- **No flat edges**: an edge between two facets with the same normal, within
  `selection_angle_slack_degrees`, is no edge for any rule. It is inside a flat face,
  where triangulation or a boolean left it, and a user does not see it. An edge at which
  three facets meet, or a facet without area, is not flat. Tags do not count: where
  two tags meet inside a flat face there is no edge, also for `select_between()` and
  `select_outline()`, so that tagging a face never changes what `select_all()` takes. A term that
  takes such borders can be added later.
- **Combinations** ask both sides for the form they are asked for, down to the
  terms. So they keep the rules of logic in both forms: grouping does not matter, `not (a or b)` is
  `not a and not b`, `not not a` and `a and all` are `a`. `a` and `b` inside
  `select_between()` and `select_outline()` are always facets.
- **Both of two facet terms, as edges**, takes the edges that a facet of each has,
  which can be two facets: `tag top and tag front` is the edge where they meet,
  and takes no facet.
- **Angles** are in degrees, between 0 and 180, from the vector area of a facet in double
  precision, so an n-gon has one normal and the attribute `normal` is not read.
  `selection_angle_slack_degrees` (0.1) is added to every stated limit: a tolerance
  and the ends of a slope count themselves, and an edge that turns by the limit of
  `select_sharp()` itself is not sharp.
- **A facet without area** has no normal: no direction takes it, and its edges
  are not sharp. That is one whose vector area (twice the area long) is at most
  `selection_area_slack` (0.000001) times the sum of its squared edge lengths, as three
  points of a line are after rounding to `float`. A triangle is over it when its height is
  more than about 0.000002 of its length.
- **Sharp** needs exactly two facets with area, whatever the limit, as the other rules of
  sharpness do (Limited Dissolve, the hard edges of the level kit). Two facets that face opposite ways
  have normals far apart, and their edge is sharp but neither convex nor concave.
- **Edges** are pairs of vertex indices, as in the mesh report: vertices at one
  place that are not welded make boundary edges.
- **Result**: ascending indices; edges as pairs with the lower vertex first, which go
  into the sets of `bevel_edges()`, `dissolve_edges()` and the others as they are.
  The names of tags that no facet has are listed apart, each once. Equal inputs
  give equal results. Angles use the `atan2` of the platform, whose last bit can only
  matter 0.1 degrees past a stated limit, where the slack ends.
- **Source**: it is read only and needs no connectivity. A part that several rules share is
  evaluated once. `Selection_scratch` keeps the working memory.
- `describe_selection_rule()` writes a rule as text: `tag top and not sharp 30`.

A new term is a `Kind` with its two forms: one case in `fill_facets()` or
`fill_edges()`, and one in the text.

## 2D regions

`Region_2d` (`erhe_geometry/region_2d.hpp`) holds outlines with holes in a
plane, with booleans, offsets, fillets and a triangulation
([region_2d.md](region_2d.md)).

## Notes
- Operations that run a Geogram algorithm refuse a mesh it cannot take with `Geogram_input_error` (`doc/erhe/geogram.md` "Input check").
- All mesh data lives in Geogram's `GEO::Mesh`; erhe wraps it with typed accessors.
- Conversion helpers exist between `glm` and `GEO` vector/matrix types.
- Attribute interpolation during operations uses weighted source tracking per destination element
  (`interpolate_attribute()`, `geometry.hpp`). A destination element has a value of an attribute when every source
  element it takes of with a weight other than 0 has one; when one of them has none, it has none, and shows what an
  element without the value shows (a corner without a corner normal: the normal of its facet or vertex, by the normal
  style of its build). So a corner inset into a facet of which only some corners carry a normal, as the triangles at
  the poles of a UV sphere, keeps the shading of the facet, and a corner that stands for one source corner keeps what
  that corner has. An attribute that every source element has is blended as before, to the bit. This holds for every
  operation on a `Geometry_operation`: subdivision, the Conway operators, and the `Edit_mesh_operation`s (inset,
  bevel, dissolve, merge, knife and the others). `extrude_faces()` moves the corner values of a reshaped facet by the
  same rule (`move_corner_values()`: all corners of the facet, or none).
- Wind attributes: `Mesh_attributes::vertex_wind_branch_origin` (xyz the level 1 root in node space, w w1 from 0 at the root to 1 at the tip), `vertex_wind_branch_axis` (xyz the tip minus the root, a zero vector for a vertex of level 0 only; w the phase in turns) and `vertex_wind_leaf` (x leaf x, y leaf side in [-1, 1], z the level 1 flexibility factor, w reserved 0), per-vertex `vec4f`, unencoded (`doc/plans/foliage_wind.md` D5; the encoded stream is `doc/erhe/scene_renderer.md` "Wind vertex stream"). A transform moves the origin as a point and the axis as a vector and keeps their w (`Transform_mode::mat_mul_vec3_one_keep_float`, `mat_mul_vec3_zero_keep_float`); the leaf attribute is not transformed. Geometry operations interpolate them linearly and copy them like the other vertex attributes; the interpolated values mean something only between vertices of one branch, and the results of geometry operations are built with the unskinned vertex format, which has no wind stream.
- **Hand-building a `GEO::Mesh`** (rather than producing one through the geometry operations) has two requirements that are easy to miss, both of which fail far from the cause:
  - End with `mesh.vertices.set_single_precision()`. The primitive builder reads points through `get_pointf()`, and leaving the mesh in double precision trips a geogram assertion.
  - A hand-built mesh carries NO normal attribute, and the primitive builder writes vertex normals from `facet_normal`. Call `compute_facet_normals()`, or anything shading with `dot(V, N)` renders flat black.
- **Convex hulls need four affinely independent points.** `make_convex_hull()` classifies its input with `erhe::math::classify_affine_span()` before reaching Geogram and returns `false` with a `log_geometry` warning naming the reason (fewer than 4 points / all points coincide / collinear / coplanar). Callers treat `false` as "this geometry has no hull": the collision shape is simply left absent. The guard is what keeps degenerate input out of Geogram's Delaunay, where a volume-less point set is a warning plus a garbage triangulation on the sequential path and an unbounded hang on the parallel one.
- Facet winding is counter-clockwise seen from outside. Check a facet with the cross product rather than trusting a comment: for facet `{a, b, c}`, `(v_b - v_a) x (v_c - v_a)` must point away from the interior. Reversed winding normals a closed shape inward -- it renders inside out *and* the raytrace hit normal comes back negated.
