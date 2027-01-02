# Changelog

All notable changes to the public API of the erhe libraries (`erhe::*`,
`src/erhe/`) are recorded here, and for each released version, in its
"Programs" group, what a user of the editor, power_deluxe and bfxr notices. The
format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/); the
rule for adding entries is in `doc/README.md` ("Changelog").

## [Unreleased]

### Programs

#### erhe editor

- A geometry graph can require a closed mesh: turn on **Require closed** on the Output node or on Shape Output, and an open or non-manifold mesh is
  reported with its edge counts and not published.
- Geometry graph nodes **Mesh Measure** (volume, area, size and closed) and **Mesh Clearance** (least distance of two meshes and whether they
  overlap).
- Geometry graph **Regions**: outlines with holes in a plane, from rectangles, circles, ellipses, slots, polygons, profiles and closed scene curves,
  with Boolean, Offset, Fillet, Transform and Simplify nodes and names for edges. **Extrude Region** makes a closed solid of one, with its holes and
  a taper; **Extrusion**, **Lathe** and **Sweep** take a region too, and **Region to SDF Function (2D)** gives its outline to the SDF nodes.
- Faces in a geometry graph have **tags**: a box its sides, a solid of a region its ends, its sides, its holes and the names of the edges, a cut its
  seam. **Tag Faces** adds your own, and the Geometry Spreadsheet lists them.
- Geometry graph **Selections** say which faces or edges a node takes: **Select Tag**, **Normal**, **Slope**, **Sharp**, **Boundary**, **Between**,
  **Outline** and **All**, put together with **Select Combine**. **Tag Faces** takes one, and tags those faces alone.
- Geometry graph nodes **Bevel Edges**, **Inset Faces**, **Delete Faces** and **Extrude Faces** work on the edges or faces of a selection. **Set
  Material** gives faces a material slot of a level kit shape, and **Set Crease** keeps edges sharp in a Catmull-Clark subdivision. The preview
  of each shows what its selection takes. **Bevel Edges** gives a triangulated solid the bevel of one with whole faces, keeps every face flat, and
  limits a width that has no room, with a warning that names the largest that has. The **Bevel** tool takes triangulated meshes in the same way.
- **Extrude Faces** takes a flat face as one face however it is divided: in the mode individual its side faces stand at the outline of the face
  alone. A region keeps the distance around an edge of any angle, textures keep their size, and in the mode vector a face that lies along the
  direction stays. A distance that has no room is limited, with a warning that names the largest that has: faces that move together stop where
  they use each other up, and a face sunk into a solid stops just short of its far side. The node warns of side faces that lie on the faces
  beside them or go through them, and says what helps. New demonstration graph `res/editor/graphs/demo/selection_extrude.json`: a sunk panel and
  a raised top.
- **Extrude Faces**: a face sunk past the corner of an older pit, or beside a pocket that it only touches, keeps its full way, and one
  between older pits no longer goes through the far side. A pit whose side gets flush with another face stops there. Where the faces
  taken use each other up and joining them leaves no sound mesh, they stop just short of it: every face of a box sunk leaves a small box
  and no longer "nothing". Side faces that go through another face at one of their ends are counted in the warning. **Inset Faces**
  highlights the faces inside the rims where a limit renumbered them.
- **Extrude Faces** has **Cut**: faces that move into the solid take what they pass through out of it. A panel sunk past the far side is a
  hole, a pocket that meets a tunnel or an older pit opens into it, and a whole top sunk leaves a lower solid without side faces. The pieces
  keep their tags, material slots, textures and normals, so the nodes that follow take them by tag. The node says where the faces leave the
  solid, and where no cut can be made (an open mesh, a solid that goes through itself) it gives the side faces and the reason. The warning
  of a face that stops short of the far side names Cut in place of a Boolean. The demonstration graph `selection_extrude.json` has a fourth
  solid: a block with a tunnel, a pocket that opens into it and a lowered top.
- **Inset Faces** and the **Inset** tool take a flat face as one face however it is divided: the rim follows its outline, and a triangulated
  side no longer gets a rim in every triangle. The rim has the thickness at corners of any angle, a depth moves every face by the depth
  where two or three faces meet, and outset with a depth moves the faces taken. The node limits a thickness that has no room, with a
  warning that names the largest that has, and warns where faces bend because the faces taken go around a sharp edge. **Edge rail**,
  which keeps them flat there, is on in a new node; stored graphs keep their setting.
- **Geometry Part** divides a flat face with a corner that is straight or points inward into convex faces, so a bevelled mesh is a part of a
  level kit shape without a Triangulate node.
- Geometry graph nodes **Shell** (a thickness for a surface, with the faces of a selection left open) and **Mirror** (a mesh reflected over a
  plane and welded there).
- Geometry graph nodes **Bend**, **Twist**, **Taper** (along an axis, within limits, with cuts so that flat faces follow the curve) and
  **Decimate** (fewer triangles, to a share or a distance).
- Level kit shape **Wall with a row of windows** (`architecture.window_row`): as many windows as you ask for and the wall has room for, with flat
  heads, rounded corners or round arches by one radius, and sill boards if you give them a depth.
- Three more demonstration graphs to load in a Group node and change: `res/editor/graphs/demo/region_booleans.json`, `region_offset_fillet.json`
  and `region_extrude_holes.json`.
- Level kit shapes **Cog wheel** (`prop.cog_wheel`), a cast wheel with round roots between its teeth, windows between its spokes and bevelled
  rims, and **Angle bracket** (`prop.bracket`), with slots in its foot, bolt holes in its leg and bevelled edges. Both are made of 2D regions, and a
  selection says which edges are bevelled.
- Two more demonstration graphs: `res/editor/graphs/demo/tags_and_selection.json` shows the faces of each tag of a solid in a colour of their own, and
  `selection_bevel_inset.json` what selections are for: bevelled rims and corners, inset sides and a deleted top that follow the count of sides.
- Level kit shapes **Gutter** (`architecture.gutter`), a half round roof gutter on brackets whose pieces join end to end, with a stop end where you
  ask for one, and **Open crate** (`prop.crate_open`), a box of boards between corner posts with a sunk panel on each side, which stacks.
- One more demonstration graph: `res/editor/graphs/demo/modifiers.json` shows shell, mirror, bend, twist, taper and decimate, each beside the mesh
  it takes.
- Read the manual, with a first session to follow step by step: **Help > Manual**.
- Close and Exit ask before you lose something that a USD file cannot hold, for example a curve.
- A scene file, glTF or USD, keeps the locks of all your items, also of materials, brushes and animations, and which plants move in the wind.
- A glTF scene keeps the folders you make in the scene, with all that is in them, and every instance of a USD file: before, a folder was gone, and an
  instance of a part of a file or of several files came back as the whole of the first file.

- The **Extrude** modes of the transform tool give the side faces of extruded faces texture coordinates that go on from the extruded edge, the
  colours of that edge, and the tag `side` in a mesh with tags; a crease on an extruded edge goes along with it and stays on the edge left
  behind, and the new vertices keep the colours and bone weights of the ones they come from. An extrude dragged back to its start and released
  leaves the mesh as it was, with no undo entry.
- **Bevel** (Ctrl+B, and the **Bevel** button) works on selected faces: it bevels the edges around them and leaves those between them. **Outline**
  in the **Select** menu of the viewport toolbar selects these edges, in edge mode, for a bevel, a slide or a crease.
- **Bevel** is smooth: the new faces look round, without hard edges between them, in the corners or to the faces beside them, which stay as
  they are, also on a flat shaded mesh. **H** during Ctrl+B, or **Smooth** under the **Bevel** button, makes each new face flat.
- **Bevel**, **Inset**, slides and **Loop cut** have one window in the viewport with every setting and its keys, and **Commit** and **Cancel**.
  The amount is a slider in it: only a drag on it changes the amount, so the camera can be moved meanwhile. The inset has a second one for the
  depth, in place of holding Ctrl. The window can be moved, and **Hide Overlays** (not for a loop cut) shows the mesh without selection, edges, handles and grid.
- **Bevel** selects all its new faces, those at the corners too.
- **Bevel** has round corners: two bevelled edges that meet at a corner join round in place of in a crease, and three in a part of a sphere.
  **R** during Ctrl+B changes between sharp and round and Ctrl+wheel how wide the join is; **Round Corners** and **Spread** are under the
  **Bevel** button, and **Corner** and **Spread** in the **Bevel Edges** node. Sharp stays the default.
- **Inset** (I) and **Bevel** (Ctrl+B) stop where the faces have no room left and say why beside the pointer and in the status line
  (`Inset 0.5`, `limit 0.5: an edge 1 long is used up`). The release gives what the drag showed, with the vertices that met joined and the
  faces without area gone, and selects what is left of the inset faces or of the bevel. The normals no longer change at the release.
  Enter without a move changes nothing. The **Inset** and **Bevel** buttons stop at the same limit and tell it in the status line.
- **Extrude (Group Normal)** on faces is the **Extrude Faces** node in its mode region: every face keeps the distance, also over an edge
  (top and one side of a box both move by the distance; before, each by 0.71 of it). The drag stops where the faces have no room left or
  a face sunk into the solid gets to its far side, and the gizmo stops with it; the readout under the travel and the status line say why
  (`limit 1: an edge 1 long is used up`) and tell of side faces that lie on the faces beside them. The release gives what the drag showed,
  with the faces that met joined. Under a node scale that is not uniform the faces move along their own normals.
- **Decimate** of the Operations window is the **Decimate** node: it keeps a share of the triangles (the slider, 0.5 at first), with the
  material slots, tags, texture coordinates and hard edges of the mesh, and a closed mesh stays closed. A mesh that cannot go down to the
  share keeps more triangles, and the status line tells how many. The MCP tool `decimate` takes `ratio` in place of `bins` and
  `regenerate_attributes`. A hotbar slot that held Decimate runs with 0.5.
- **Bevel**, **Inset** and their nodes stop just short of a limit where joining what met there would leave no closed mesh: two opposite
  edges of a box bevelled all the way leave a thin solid and not one face, and the nodes give that mesh with a warning (`... the faces
  stop just short of it`) in place of a refusal. A bevel of every edge of a box to its limit gives the octahedron from the **Bevel** button
  too. **Extrude (Group Normal)** shows while dragging the normals of the released mesh, at the stop as well, and is refused on an item
  scaled to 0 along an axis. An extrude released where it started leaves no undo entry on a turned item far from the origin. A value at
  its stop is written as its limit is (`-0.1232, limit -0.1232`). An inset or bevel of a face of which only some corners carry a normal
  or a colour, as at the poles of a sphere, no longer spreads that value over the new corners.

#### power_deluxe

- Touch: a drag on the map always scrolls the map. A drag on the buttons of a unit, also one that starts on a button, moves the unit;
  **Settings > Move Gestures** turns that off. The product of a city is chosen with its button only.
- The products of a city keep their places; one that can not be made now is grey.
- Continue Game and Replays can archive, email and delete a saved game (touch interface).
- There are no messages between players any more. Saved games that have some open and continue without them.
- In a new game the cities that a player starts with make T.Boat on the coast and Mech Inf inland.
- A generated map is 50x50 unless another size is chosen, with 11 coastal and 22 land cities and 4 to start with for each player.
- **Open Source Licenses** in the menu lists the software and files of others in the game, with their licenses.
- The windows and their spacing follow the scale of the display and UI Font Size, also at the first start.
- **Options > Sound Effects** takes the place of Mute Sound.
- The pictures of the manual are sharp on every display.
- Android: the sound no longer stays silent on some phones, for example a Samsung S23.

#### All programs

- Each archive has a `README.txt` that says how to start the program, where your files are, and where to report a problem.

### Added

- `erhe::geometry`: the destination selection of `operation::bevel_edges()` holds the vertex facets beside the edge facets.
- `erhe::geometry`: `Bevel_edges_options::corner` = `Bevel_corner::round` of `operation::bevel_edges()` joins two beveled edges
  that share a corner of a face without a crease, `spread` amounts wide, and three in a part of a sphere
  (`doc/erhe/geometry.md` "Round corners"); `Bevel_edges_result::round_corners` counts the joins. The default `sharp` is the
  result as it was.
- `erhe::geometry`: `Bevel_edges_options::shading` of `operation::bevel_edges()` gives the new facets the normals of the profile
  (`Bevel_shading::smooth`) or each its own (`flat`); the default `carried` is the result as it was (`doc/erhe/geometry.md` "Bevel
  shading"). `store_shown_frames()` and `replace_corner_normal()` (`corner_frame.hpp`) store the frames a mesh shows on its
  corners and give a corner a normal; `Edit_corner::normal` is a normal of a scratch corner that emission keeps.
- `erhe::geometry`: `get_outline_edges(geometry, facets, out_edges)` and `is_outline_edge()` (`erhe_geometry/topology.hpp`) give the
  edges where a set of facets ends.
- `erhe::geometry`: `operation::extrude_faces()` takes `Extrude_faces_options::inward` = `Extrude_inward::cut`: the facets that
  move into the solid take their swept volume out of it, by Geogram's intersection, and the result keeps the facets, attributes,
  tags and order of the source (`doc/erhe/geometry.md` "Extrude cut"). `Extrude_faces_result::cut_state`
  (`Extrude_cut_state`) says whether the cut was made, and why the walls are given in its place (an open source, a source
  that is inside out or crosses itself, a swept volume that crosses itself, more than 31 swept volumes that overlap, a result
  that is not sound, a cut that would leave nothing of the solid), and `cut_facet` the facet of the source at the cause; `is_sound_weld()` names the facet at a fault and
  takes `Weld_fins`; `reach` and `reach_facet` name the distance at which a face leaves the
  solid, which is no limit of a cut. `surface::carry_attributes()` and `surface::triangulate_facet()`
  (`operation/surface_tools.hpp`) are shared by the operations.

- `erhe::geometry`: `operation::finish_detached_walls(source, io_geometry, facets, detached)` gives the walls of
  `detach_facets_with_walls()` what `extrude_faces()` gives its walls, after a caller has moved the vertices itself: the attributes
  of the edge, texture coordinates, the normal, the tag `side`, and the sharpness of the moved edges (`doc/erhe/geometry.md`
  "Walls of detached facets"). `Extrude_faces_result::moved_vertices` and `move_directions` name the vertices that move and
  their move per unit of distance, for a caller that drags at a fixed topology.
- `erhe::geometry`: `operation::inset_faces()` with edge rail takes a rail only where the rim of every outline edge at its
  vertex keeps a width on it (its dot product with each of their tangents is at least 0.1), in one plane or two; otherwise
  the vertex moves as without edge rail. `Inset_faces_result::bent_vertices` counts the vertices that take no rail and bend
  a face or narrow a rim, and `bent_rail_vertices` those of them that edge rail, when off, would take.
- `erhe::geometry`: `Inset_faces_result::turned_rims` counts the rims that a depth turned over, and `thickness_least` is the
  thickness above which none is (`doc/erhe/geometry.md` "Inset limit"). With `boundary` off, a vertex whose mesh boundary
  edge runs along the outline no longer moves far along it ("Inset", one outline edge).
- `erhe::geometry`: `compute_mean_value_weights()` and `compute_precise_mean_value_weights()` give a point on a corner or
  an edge of the polygon exactly the weights of that corner or edge, by a measure that follows the size of the coordinates,
  and the first is right close to an edge (`doc/erhe/geometry.md` "Mean value weights"). Corner attributes of
  `inset_faces()`, `bevel_edges()`, the knife and the edge net change where a vertex lies there.
- `erhe::geometry`: `Edit_mesh::weld_vertices()` takes an optional list for the facets it cuts in two; `weld_at_limit()`
  passes it on as `Limit_piece`s, and `follow_weld()` adds the pieces to a list of facets. `Inset_faces_result::rim_facets`
  and `inset_facets`, and `Bevel_edges_result::edge_facets` and `vertex_facets`, hold the pieces of their facets after a
  clamp. `get_polygon_limit()` takes a coefficient below its float rounding as zero (`c_limit_rounding`).
- `erhe::geometry`: `operation::extrude_faces()`: `Extrude_faces_result::facet_sources` and `corner_sources` name the facet
  and the corner of the source that each of the destination comes from, also after a weld. `Extrude_overlap::clamp` welds
  at the room of the moved facets only where the welded mesh is sound, and else stops at 0.999 of it, so its destination
  always has facets. The reach casts its rays from inside the facets and takes a touch for none, sees walls that get
  onto a facet or another wall in one plane, leaves walls that are no plane out of the edges it meets, and looks no
  further than the room (`get_extrude_reach()` takes it as `most`; new `get_corner_inside()`). `turned_wall_count`
  counts walls that go through another facet at one of their ends. A sharpness that divides no face is inside it
  (`surface::Flat_faces`), and `detach_facets_with_walls()` gives the facets a copy of a vertex that facets outside the
  set use too, also without a wall there. New `surface::is_directed_in_facet()`. `build_box_tree()` parts a node along the
  axis that the centres of its boxes are spread most. `doc/erhe/geometry.md` "Extruding facets", "Extrude limit".
- `erhe::geometry`: `Extrude_faces_result::distance_limit` of `operation::extrude_faces()` is also held by the reach of
  the faces that move into the solid: the least distance at which a vertex of one leaves the solid through another
  facet, a facet taken where the distance puts it, or a wall, and at which a facet taken or a wall gets to a vertex
  or an edge that stays. The cause is the new `Limit_cause::reach`, with the facet
  reached in `limit_facet`, and `Extrude_overlap::clamp` stops at 0.999 of a reach without a weld. New
  `erhe_geometry/box_tree.hpp` (`build_box_tree()`), which `compute_mesh_clearance()` builds its trees with.
  `doc/erhe/geometry.md` "Extrude limit".
- `erhe::geometry`: `operation::extrude_faces()` reports the least distance of the sign asked for at which a moved facet
  degenerates, and the edge or facet of the source that sets it (`Extrude_faces_result::distance_limit`, `limit_cause`,
  `limit_edge`, `limit_edge_length`, `limit_facet`, `distance_used`), and counts the walls that lie on the face beside them
  or go through it at any distance (`turned_wall_count`). `Extrude_faces_options::overlap` = `Extrude_overlap::clamp` gives
  the result of the limit for a distance beyond it, welded with `weld_at_limit()`: the facets of the source then keep their
  order and not their indices, and a destination without facets says that nothing is left. `doc/erhe/geometry.md`
  "Extrude limit".
- `erhe::geometry`: `operation::inset_faces()` reports the least thickness at which a moved facet or a rim facet degenerates,
  and the edge or facet of the source that sets it (`Inset_faces_result::thickness_limit`, `limit_cause`, `limit_edge`,
  `limit_edge_length`, `limit_facet`, `thickness_used`). `Inset_faces_options::overlap` = `Inset_overlap::clamp` gives the result
  of the limit for a thickness above it and welds the inset vertices that lie on another vertex or an edge of their facet.
  `Limit_cause` (`erhe_geometry/operation/limit_cause.hpp`) is the cause of both limits; `Bevel_limit_cause` is its other name.
  The tangent of an outline edge is taken in the plane of its face where the face has several facets, so a thin facet no
  longer moves its vertices out of the plane. `doc/erhe/geometry.md` "Inset limit".
- `erhe::geometry`: `Bevel_edges_result` counts the selected edges that are not beveled by reason (`skipped_boundary_edges`,
  `skipped_crowded_edges`, `skipped_opposed_edges`, `skipped_fan_edges`), and `amount_limit` looks at the edge facets too, so it
  is smaller where loop slide twists one. With `Bevel_between::planar`: two bevels that end almost at one place of an edge share a
  vertex on it; an edge that no offset line reaches gets its vertex where a bevel plane cuts it; a vertex facet that is in no
  plane is divided into triangles; loop slide takes the mean of two places only when neither is more than twice the other.
  `Bevel_overlap::clamp` welds by the measure of the limit. The rules of `bevel_edges()` are in `doc/erhe/geometry.md`
  "Bevel edges".
- `erhe::geometry`: `operation::Tag_new_facets_scope`: while one lives on a thread, operations give their new facets the tag of
  the operation also when the source has no facet tags (`tags_new_facets()`); the booleans are not among them.
- `erhe::geometry`: `operation::divide_concave_facets()` (`divide_concave_facets.hpp`) puts strictly convex facets in the place
  of each flat facet with a corner that is straight or points inward, over the same vertices, with the tags, corner attributes
  and place in the order of its facet; `Divide_concave_facets_result` counts the facets divided and those left (not flat, crossed,
  thin) and names the source facet of each destination facet (`doc/erhe/geometry.md` "Dividing concave facets").
- `erhe::geometry`: `Bevel_edges_options::between` = `Bevel_between::planar` keeps every face in its plane where unbeveled edges
  lie between two beveled ones at a vertex (a pyramid apex, a frustum corner whose sides slope differently): new vertices on
  those edges, and where one edge lies between and the bevels reach it at two places, the deeper bevel cuts the end of the other
  one. The default `Bevel_between::one_vertex` is the result as it was (`doc/erhe/geometry.md` "Bevel corners").
- `erhe::geometry`: `operation::bevel_edges()` reports the least amount at which a facet degenerates, and the edge or facet of the
  source that sets it (`Bevel_edges_result::amount_limit`, `limit_cause`, `limit_edge`, `limit_edge_length`, `limit_facet`,
  `amount_used`). `Bevel_edges_options::overlap` = `Bevel_overlap::clamp` bevels at the limit when more is asked for, with the
  vertices that meet there welded; the default `allow` keeps the amount (`doc/erhe/geometry.md` "Bevel limit"). At a flat edge
  the chamfer's end with the larger limit is taken, which changes some results on divided faces.
- `erhe::geometry`: `compute_mesh_report()` (`mesh_report.hpp`) gives closedness, boundary and non-manifold edge counts, components with genus,
  signed volume, area and bounds of a mesh (`doc/erhe/geometry.md` "Mesh report").
- `erhe::geometry`: `Region_2d` (`region_2d.hpp`), outlines with holes on a fixed-point grid, with named edges: `region_from_polylines()`,
  `region_boolean()`, `region_offset()`, `region_fillet()`, `region_chamfer()`, `region_simplify()`, `region_transform()`, area and bounds,
  `region_shared_points()`, `region_triangulate()` and `region_convex_pieces()` (`region_triangulate.hpp`), with equal results on every platform but for offsets, which use
  Clipper2's `ClipperOffset` (`doc/erhe/region_2d.md`).
- `erhe::geometry`: facet tags, up to 64 names per mesh that operations, merges and files keep: `Geometry::get_facet_tags()`, `get_facet_tag_names()`,
  `add_facet_tag()`, `clear_facet_tags()`, `Facet_tag_names` (`facet_tags.hpp`), `shapes::tag_box_sides()` and `Geometry_flat_data::facet_tag_names`
  (`doc/erhe/geometry.md` "Facet tags"). `erhe::gltf` writes them as `facet_tags` of `ERHE_geometry`; without tags the file is as before.
- `erhe::geometry`: `Selection_rule` (`selection_rule.hpp`) describes facets or edges of a mesh by tag, normal, slope, sharpness, boundary, or where two
  selections meet, with and / or / without / not; `evaluate_facets()` and `evaluate_edges()` apply it (`doc/erhe/geometry.md` "Selection rules").
  `Geometry::add_facet_tag()` also takes a list of facets.
- `erhe::geometry`: `operation::shell()` (`operation/shell.hpp`) gives a surface a thickness, and `operation::mirror()`
  (`operation/mirror.hpp`) reflects a mesh over a plane and welds it there; facet tags `inner` and `mirrored`.
- `erhe::geometry`: `operation::slice()` cuts a mesh at planes, `operation::deform_simple()` bends, twists and tapers it, and
  `operation::decimate_by_simplification()` simplifies it with meshoptimizer, keeps a closed mesh closed and gives corner normals where
  the source has them; `Edit_mesh_operation::write_emitted_facets()` is a hook of `emit()`.
- `erhe::geometry`: `operation::extrude_faces()` (`operation/extrude_faces.hpp`) moves facets along their normals, together or each flat face by
  itself, or along a direction, and adds side walls; `operation::detach_facets_with_walls()` is its change of the topology alone, with
  `Extrude_sharing::face` for flat faces. A region over a fold keeps the size of its textures, a vertex moves up to 1000 distances
  (`Extrude_faces_result::limited_vertex_count`), and facets along the direction stay (`along_facet_count`); `doc/erhe/geometry.md`
  "Extruding facets".
- `erhe::geometry`: `compute_mesh_clearance()` and `compute_triangle_clearance()` (`mesh_clearance.hpp`) give the least distance between two
  meshes, whether they overlap, and the closest points (`doc/erhe/geometry.md` "Mesh clearance").
- `erhe::property`: `Sealed_write_scope`, for a reader that finishes items which the file locks (`doc/erhe/item.md` "Locks of a loaded tree").
- `erhe::usd`: a save writes the locks and the other flags of the user, and `load_usd()` reads them (`doc/erhe/usd.md` "Item flags").
  Version 0.1.0 opens such a file and takes the flags too, but an item with `lock_edit` misses the `erhe:` values that it
  reads after the lock, for example `erhe:Mesh:shadow_cast`; a save with that version then drops them.
- `erhe::imgui`: the layout file of a `Window_imgui_host` with UI scaling has the font size of its layout, which is scaled when it is read with another one (`doc/erhe/imgui.md` "UI scale").
- `erhe::gltf`: `Gltf_export_arguments::user_flags` with `User_flag_export`, `items_with_written_flags` and
  `Gltf_export_instance::flag_overrides`: a scene file holds the locks and the other flags of the user of every item, in the
  new `ERHE_item_flags` and in `user_flags` members of the other extensions, and `lost_content` names an item whose flags have no
  place. `get_item_user_flags()` and `apply_item_user_flags()` (`doc/erhe/gltf.md` "Item flags"). Version 0.1.0 opens such a file
  without these flags.
- `erhe::gltf`: an instance has all its arcs: `Gltf_export_instance`, with the prim path, kind and variants of each in
  `Gltf_export_external_asset`, and `Gltf_data::node_instance_arcs`, in the new `arcs` of `ERHE_node`. `Gltf_export_arguments::folders`
  and `lost_content` (`doc/erhe/gltf.md` "Public API"). Version 0.1.0 opens such a file and takes the file of the first arc, as it did before.
- `erhe::scene`: `Instance_override::clone_index` and `Instance_override_item::clone_index` tell which arc target of the instance the override is in, and
  `Instance_override::material` holds a bound material that no arc supplies; `ERHE_node` names it by its index in the file.
- `erhe::imgui`: `Imgui_settings::strong_font` and `Imgui_renderer::strong_font()`, a heavier weight of the primary font for a program that names one.
- `erhe::window`: `Window_configuration::screen_orientation`, `landscape` as before or `any` (`doc/erhe/window.md` "Orientation of the screen"), and `turn_emulated_screen()` for tests.
- `erhe::window`: `Context_window::has_native_window()` (`doc/erhe/window.md` "Background").
- `erhe::time`: `Clock` is the time that a class with a time limit reads and waits for, `get_steady_clock()` the real one, and `Manual_clock`
  the one that a test moves (`doc/erhe/time.md` "Clock").
- `erhe::net`: `Client::set_clock()` and `Server::set_clock()`, and a `Clock` for the constructors of `Port_mapping` and `Request_limit`;
  the steady clock by default (`doc/erhe/net.md` "Tests").
- `erhe::file`: `rename_file_with_wait()`, `rename_file()` with the wait for a file that is held open as an argument, for a test.
- `erhe::graphics`: `IPresent_calibration_presenter::now()`, the clock of `run_present_calibration()`, `Frame_time_recorder::now()` by default.
- `erhe::net`: `Datagram_socket` and `get_broadcast_addresses()` (`doc/erhe/net.md` "Datagrams").
- `erhe::net`: `get_network_state()` tells whether this computer has a network and is in that of a host (`doc/erhe/net.md`).
- `erhe::log`: `initialize_log_sinks()` takes a `Log_file`; `always` writes `logs/log.txt` on Android too (`doc/erhe/log.md`).
- `erhe::file`: on Android `enter_program_directories()` copies the program files of the package to the internal storage, when it has them (`doc/android.md` "Program files").
- `erhe::renderer`: the target `erhe::text_renderer` has `Text_renderer` without `erhe::scene`; `erhe::renderer` links it (`doc/erhe/renderer.md` "Dependencies").
- `erhe::net`: `Port_mapping` is there on Android too, where it fails with the new `Port_mapping_failure::not_available` (`doc/erhe/net.md` "Port mapping").
- `erhe::graphics`: `Device_refused`, with `get_reasons()`: the constructor of `Device` throws it when the Vulkan device can not be used.
- `erhe::graphics`: the setting `Vulkan_config::max_api_version` (`1.1`, `1.2`, `1.3`) and the environment variables
  `ERHE_VULKAN_MAX_API_VERSION` and `ERHE_VULKAN_DISABLE`.
- `erhe::graphics`: the setting `Vulkan_config::memory_block_size_mib`, for a program that needs little graphics memory
  (`doc/erhe/vulkan_backend.md` "Memory blocks").
- `erhe::graphics`: a Vulkan device without `synchronization2` works: barriers and submits use the commands of Vulkan 1.0
  (`doc/erhe/vulkan_backend.md` "Without synchronization2").
- `erhe::graphics`: a Vulkan device without `VK_KHR_push_descriptor` works, with every kind of binding: the encoders make a descriptor
  set for a draw or dispatch. One that uses a binding without a resource is then skipped with an error
  (`doc/erhe/vulkan_backend.md` "Without push descriptors").
- `erhe::graphics`: `Texture_heap_path::vulkan_sampler_array`, the texture heap of a Vulkan device without descriptor indexing
  (`doc/erhe/vulkan_backend.md` "Texture heap").
- `erhe::window`: finger events of a touch screen (`Finger_event`, `on_finger_event()`), which a program chooses with
  `Window_configuration::touch_input` in place of mouse events (`doc/erhe/window.md` "Fingers"), and `get_text_event_length()`.
- `erhe::imgui`: `Finger_mouse` and `Window_imgui_host` make the ImGui mouse from a finger; `Imgui_window::want_finger_events()`
  leaves the fingers on a window to the application (`doc/erhe/imgui.md` "Fingers").
- `erhe::window`: `has_system_clipboard()`, `set_clipboard_text()` and `get_clipboard_text()` use the system clipboard on Android too.
- `erhe::window`: `Gesture_recognizer` makes taps, long presses, drags and pinches of finger events
  (`doc/erhe/window.md` "Gestures").
- `erhe::window`: `Touch_input::mouse_as_finger`, with which the mouse sends finger events (`doc/erhe/window.md` "Mouse as a
  finger"), and `Window_configuration::emulated_screen`, the size and the scale of another device ("Screen of another device").
- `erhe::imgui`: the steps `tap`, `long_press`, `drag_finger` and `pinch` of `Input_script`, `Input_script::find_place()`, and the
  gestures of `Script_input` that they play (`doc/erhe/imgui.md` "Input script").
- `erhe::imgui`: a finger scrolls a window by dragging its content (`doc/erhe/imgui.md` "Scrolling by drag"), with
  `Imgui_item_recorder::watch_hovered_item()` and
  `set_item_takes_drag()` for a widget of its own that drags up and down.
- `erhe::imgui`: `Imgui_renderer::image_polygon()` draws the part of an image that a convex polygon covers.
- `erhe::imgui`: `Imgui_window::has_close_button()`, and `Input_script::list_item_rects()`.
- `erhe::imgui`: a device without `shaderClipDistance` works: `Imgui_renderer` clips with scissors there, also on a turned surface
  (`doc/erhe/imgui.md` "Clipping"). The Vulkan device no longer needs the feature.
- `erhe::graphics`: a Vulkan device without `vertexPipelineStoresAndAtomics` works. A vertex shader sees only the storage blocks that
  are created with `Block_create_info::readonly`, so one that uses another no longer compiles; `Interface_block_selection`,
  `Shader_resource::is_writable_storage_block()` (`doc/erhe/graphics.md` "Storage blocks in vertex shaders").
- `erhe::window`: `Key_back`, the back button of Android, and `Context_window::get_safe_area()` with
  `register_safe_area_changed_callback()` (`doc/erhe/window.md` "Back button", "Safe area").
- `erhe::imgui`: `Window_state_source::none`, `Window_imgui_host::set_root_window()`, `Imgui_window::clear_initial_placement()` and
  `Imgui_window::on_visibility_change()`, for a program that places its windows itself (`doc/erhe/imgui.md` "Windows with fixed places").

- `erhe::window`: `Window_configuration::background_polling`, with which `poll_events()` does not block while an application of Android is
  in the background, `Context_window::inject_application_place()`, and `is_paused()` and `consume_swapchain_dirty()` in every window library
  (`doc/erhe/window.md` "Background"). `Gesture_recognizer::has_finger()` and `forget_tap()`.
- `erhe::window`: `show_start_failure()` shows its message on Android too.
- `erhe::imgui`: `Window_imgui_host::get_time_to_next_frame()` for a program that draws on demand, `Finger_mouse::is_busy()`, `set_pending_time()`
  and `on_frame_missed()`, `get_time_to_cursor_blink()`, `Imgui_host::is_item_recording_requested()` (`doc/erhe/imgui.md` "Drawing on demand").
- `erhe::graphics`: `Device_info::workaround_no_varying_component_aliasing` (NVIDIA OpenGL) emits `WORKAROUND_NO_VARYING_COMPONENT_ALIASING`; the generic standard shaders then pass the material index and the primitive axes in one varying.
- `erhe::renderer`: `Program_build_loop`, an optional constructor argument of `Debug_renderer` and `Debug_renderer_program_interface`: the caller's loop builds their shader programs, in parallel if it wants; without it they build one by one.
- `erhe::window`: `open_file_in_browser()` opens a file in the browser of the system (SDL; other window libraries report that
  they can not) and `make_file_url()` makes its `file:` address (`erhe_window/browser.hpp`).
- `erhe::imgui`: `Window_imgui_host::enable_ui_scaling()` lets the style and the layout follow the UI font size;
  `Imgui_renderer::on_font_config_changed()` takes a `Layout_scaling` (default `keep`), and `begin_layout_scaling()` /
  `end_layout_scaling()` enclose an edit of several steps. New: `Imgui_renderer::get_ui_font_size()`, `Imgui_host::get_ui_scale()`.
- `erhe::window`: `Window_close_event::source` (`Close_source` `window` or `quit`) says whether the window or the program is to
  end; `Context_window::bring_to_front()` restores a minimized window and raises it.
- `erhe::gltf`: `Gltf_export_document::lost_content` lists the skins that the written file does not have (`doc/erhe/gltf.md` "Skins on export").
- `erhe::usd`: `Usd_save_result::lost_content` lists what a reload of the written file does not give back (`doc/erhe/usd.md`
  "Lost content"); `warning` has it too. `Usd_save_prim_references::is_sealed` marks an instance whose content the caller locks.
- `erhe::property`: `Property_flags::item_flag` and `set_by_program` mark the properties that are bits of the item flags, and those
  that the program sets on the items it makes.

### Changed

- `erhe::geometry`: `interpolate_attribute()`, which every `Geometry_operation` blends attributes with, gives a destination element a
  value only where every source element it takes of has one; before, it blended the ones that had it. Attributes that all source
  elements have are blended as before, to the bit (`doc/erhe/geometry.md` "Notes").
- `erhe::geometry`: `operation::inset_faces()` and `operation::bevel_edges()` with their clamp weld at the limit only where that
  leaves a sound mesh, and else give the result of 0.999 of the limit, as `extrude_faces()` does. `operation::is_sound_weld()` and
  `c_limit_stop` are in `polygon_limit.hpp` (`c_reach_stop` of `extrude_reach.hpp` is that constant now), and
  `Edit_mesh_operation::get_changed_facets()` names the facets an operation made or changed.
- `erhe::geometry`: the vertex copies of `operation::detach_facets_with_walls()` have the attributes of their vertices, not the
  position alone. A wall of `extrude_faces()` whose area is within the rounding of its float places has no normal.
- `erhe::gltf`: `Gltf_export_arguments::external_assets` maps a node to a `Gltf_export_instance`.
- `erhe::gltf`: `instance_overrides_to_json()` takes the overrides that `erhe::scene::collect_instance_overrides()` gives.
- `erhe::scene`: `collect_instance_override_items()` and `collect_instance_overrides()` take an `Instance_flag_overrides` (`doc/erhe/scene.md`).
- `erhe::window`: `Context_window::handle_window_close_event()` takes a `Close_source`; closing the last SDL window makes one
  close event, not two.
- `erhe::scene_renderer`: `Forward_renderer::prewarm_material_variants()` (`Material_prewarm_parameters`, `Shader_bool_force_masks`) requests the library keys of materials under several environments and force mask pairs, each distinct key once; `prewarm_standard_variants()` takes its `extra_materials` through it.
- `erhe::graphics`: `IShader_reload_observer`, `Shader_monitor::add_reload_observer()` / `remove_reload_observer()`: told around each in-place reload of a monitored `Shader_stages`, so a thread reading the stages can finish first.
- `erhe::scene_renderer`: `Pipeline_request_pass` and `Render_pipeline_batch::get_request_pass()` tell a requester whether the frame's collect pass or its walk calls it.
- `erhe::scene_renderer`: `Shader_variant_cache::queue_scene_walk_generics()` builds the generic shaders of a scene walk's keys, with the pipelines of the scene's first frame and their light shading twins, in the background.
- `erhe::scene_renderer`: `Shader_variant_cache::queue_background_generics()` and `start_background_generics()` build the generic shaders of a frame's specialized keys and their pipelines in the background; `Shader_variant_counts::background_generic_queued` and `background_generic_building`.
- `erhe::graphics`: `Base_render_pipeline::get_variant_key()`, equal for the variant arguments of one variant.
- `erhe::scene_renderer`: `Render_pipeline_batch` (`erhe_scene_renderer/render_pipeline_batch.hpp`) creates missing render pipeline variants in one parallel batch, and `IRender_pipeline_requester` hands a node's draws of a frame to it; `Draw_list_scene::request_color_pipelines()`, `request_shadow_pipelines()`, `request_occlusion_pipeline()` and `get_pipeline_request_walk_count()`, `Draw_list_renderer::request_pipelines()` and `make_color_pass_environment()`, `Shadow_renderer::request_pipelines()` and `Forward_renderer::get_primitive_pipeline_arguments()` add what a draw binds to a batch before the frame draws.
- `erhe::scene_renderer`: `Render_pipeline_batch::set_shader_variant_cache()`: `create_frame_pipelines()` collects the frame's missing shader variants and builds them in parallel first; `Shader_variant_cache::try_begin_collect()` and `is_collecting()`.
- `erhe::task`: `Parallel_batch::start()` starts the builds of a batch on an executor and returns; `join()` (any thread) takes the builds not begun, waits for the others and runs the finishes on the joining thread; `stop()` drops the builds not begun; the destructor stops.
- `erhe::graphics`: `Render_pipeline_variant_arguments` and `Face_culling`; `Base_render_pipeline::find_pipeline_for()` and `get_pipeline_for()` take the arguments of a variant lookup by render pass as one value.
- `erhe::scene_renderer`: `Draw_list_scene_create_info::content_pipelines_callback` is called on the render thread when a color walk or draw of the scene's lists adds or finds their pipelines.
- `erhe::scene_renderer`: `Draw_list_failed_pipeline` and `Draw_list_resolutions::failed_pipelines`: a pipeline variant a draw of a list could not create, tried again after a reload of its stages.
- `erhe::scene_renderer`: `Draw_list_scene_create_info::pipeline_executor` (`Pipeline_build_executor`): a draw's missing render pipelines are created together on that executor at its first missing one.
- `erhe::graphics`: `IRender_pipeline_observer`, `Device::add_render_pipeline_observer()` / `remove_render_pipeline_observer()` report the creation of `Base_render_pipeline` variants and the destruction of pipelines; `Base_render_pipeline::create_pipeline_like()` creates the variant of a create info with other shader stages.
- `erhe::graphics`: `Shader_monitor::add_watch()` / `remove_watch()` call back on a change of source files; a default-constructed `Shader_monitor` takes watches without a device.
- `erhe::graphics`: `Shader_dependency` (`erhe_graphics/shader_dependency.hpp`), a source file of a shader build with the write time it was read at: `Shader_stages_prototype::get_dependencies()` and `Shader_stages::get_dependencies()` report them, `Shader_monitor::add()` and `add_watch()` take them as the baseline of a change, and `Shader_monitor::note_reads()` reports files written since a build read them.
- `erhe::scene_renderer`: observation of the shader variant cache: `Shader_variant_cache::for_each_variant()` (`Shader_variant_info`, `Shader_variant_need_report`), `for_each_generic()` (`Shader_variant_generic_info`), `get_status()` (`Shader_variant_status`, `Shader_variant_draw`) and `get_variant_defines()`; `c_str(Shader_variant_need)`. `Shader_variant_counts::stand_in` is 0 on `specialized_only`.
- `erhe::scene_renderer`: `Shader_variant_queue`, `Shader_variant_queue_entry` and `Shader_variant_need` order the pending specialized shader variant builds by need and choose the builds to start at each frame boundary (`erhe_scene_renderer/shader_variant_queue.hpp`).
- `erhe::graphics`: `Device::get_build_statistics()` reports the count and summed time of SPIR-V compiles, SPIR-V cache hits, shader objects, render pipelines and compute pipelines since device creation (`Build_statistics`, `erhe_graphics/build_statistics.hpp`).
- `erhe::scene_renderer`: `Shader_variant_cache::begin_collect()` / `end_collect()` record the distinct keys (`Shader_variant_request`) that the calling thread's `get()` would build, so a caller can build them in parallel and then find them built.
- `erhe::task`: `Parallel_batch` gathers work from several owners and runs it in one parallel pass (`run()` on an executor, `run_on_calling_thread()`), then each entry's finish on the calling thread in add order (`erhe_task/parallel_batch.hpp`).
- `erhe::scene_renderer`: `add_shader_stages_build()` / `add_compute_pipeline_build()` add the build of one program (and its compute pipeline) to a `Parallel_batch` (`erhe_scene_renderer/startup_builds.hpp`).
- `erhe::graphics`: `Shader_reload_errors` and its parameter of `Shader_monitor::add()` (default `callback`): with `log` a failed reload captures its shader errors into the reload failure warning instead of the device's shader error callback.

- `erhe::scene_renderer`: the shader axis table (`Shader_axis_class`, `Shader_axis_table`, `c_shader_axis_table`, `make_shader_axis_table()`), `make_generic_key()`, `pack_primitive_axes()` / `pack_environment_axes()` and their `unpack_*` inverses (`erhe_scene_renderer/shader_key.hpp`); the bool axis `Shader_bool::GENERIC`.
- `erhe::scene_renderer`: `Shader_variant_cache` resolves on three paths (`Shader_variant_path`, `set_path()`, `get_path()`): `specialized_only` (the default), `generic_then_specialized` and `generic_only`; `acquire()` / `release()`, `request()` and `note_drawn()` beside `get()`; `frame_boundary()` publishes built variants and starts background builds on the executor of `set_build_executor()` (`set_switch_limit()`, `set_pace_rule()`, `Shader_variant_pace`); `stop_builds()`, `wait_for_builds()`; `IShader_variant_listener` with `add_listener()` / `remove_listener()`; `get_counts()` (`Shader_variant_counts`) and `get_state()` (`Shader_variant_state`).
- `erhe::scene_renderer`: `Shader_variant_change::kind` (`Shader_variant_change_kind`: `switched`, or `dropped` when going to `specialized_only` leaves an entry without a draw shader); `Shader_variant_resolution`, `Shader_variant_change` and `IShader_variant_listener` are declared in `erhe_scene_renderer/shader_variant_resolution.hpp`.
- `erhe::scene_renderer`: `Draw_list_scene::get_resolution_counts()` (`Draw_list_resolution_counts`) and `on_variants_changed()`: the scene is an `IShader_variant_listener` of its `Shader_variant_cache`.
- `erhe::scene_renderer`: `Environment_axis_words` and `make_environment_axis_words()` (`erhe_scene_renderer/shader_key.hpp`): the run-time axis words of a pass, written to the light block's new members `variant_axes_0` and `variant_axes_1`, followed by the padding `variant_padding` (`Light_block`); `Render_bucket_snapshot::force_enable_mask`.
- `erhe::scene_renderer`: the bool axis `Shader_bool::USE_WIREFRAME_STREAM`, set by `Shader_key::derive()` for a vertex format with the solid wireframe attribute (`a_custom_4`).
- `erhe::scene_renderer`: `Shader_variant_cache::build_request()` builds a collected `Shader_variant_request`, whose `kind` (`Shader_variant_request_kind`) is `generic` where the key resolves on a generic path: the collect pass then records each generic key once and the build makes the generic shader alone; `Shader_variant_cache::reset_walk_needs()`; `Forward_renderer::Prewarm_parameters::need`.
- `erhe::scene_renderer`: `Forward_renderer::Prewarm_parameters::filter` selects the meshes `prewarm_standard_variants()` buckets (default: every mesh, as before).
- `erhe::scene_renderer`: the primitive record's `variant_axes_0` and `variant_axes_1` (`Primitive_struct`), `pack_primitive_axes()` of the draw's key, written by `Primitive_buffer` and `Draw_list_scene`.
- `erhe::scene_renderer`: `Shader_variant_use_blend` (`any`, `unblended`, `blended`; `c_str()`) and `Shader_variant_pipeline_use::applies_to()`.
- `erhe::scene_renderer`: `Shader_variant_info::used_frame` and `Shader_variant_queue_entry::get_used_frame()`: the latest frame a draw or a per-frame resolution stamped an entry.

### Changed

- `erhe::scene_renderer`: `SPECULAR_ANTI_ALIASING` is a run-time axis of class `environment`; at the end of a drain `Shader_variant_cache` creates the pipelines of the drawn generic shaders and builds their `LIGHT_SHADING_CLUSTERED` twins in the background (counted in `Shader_variant_counts::background_generic_queued` / `background_generic_building`).
- `erhe::scene_renderer`: `USE_BASE_COLOR_TEXTURE`, `USE_METALLIC_ROUGHNESS_TEXTURE`, `USE_NORMAL_TEXTURE`, `USE_OCCLUSION_TEXTURE` and `USE_EMISSION_TEXTURE` are run-time axes of class `primitive`: a generic shader reads them from the primitive record, so a generic key no longer differs by the bound texture slots.
- `erhe::scene_renderer`: `Draw_color_parameters` and `Draw_shadow_parameters` carry what selects their lists and pipelines as one `Color_pipeline_selection` / `Shadow_pipeline_selection` (`selection`; the render pass, base render pipeline, layers, sub-variant and the rest move there); `Draw_list_renderer::Render_parameters` carries a `Pass_selection` (`selection`) in place of its base render pipelines, layers, blending, filter, preset axes, overdraw, shader debug and sub-variant members. `Pipeline_build_executor` is declared in `erhe_scene_renderer/render_pipeline_batch.hpp`.
- `erhe::scene_renderer`: `Shader_variant_cache::frame_boundary()` takes the frame index alone; `Shader_variant_pace`, `Shader_variant_pace_rule` and `set_pace_rule()` are removed (no frame holds a background build back). `Shader_variant_cache::default_switch_limit` is 64.
- `erhe::scene_renderer`: `Shadow_renderer::prewarm_pipelines()` takes `Shadow_occluder_keys` (no default for `shadow_tint` either): `every_format` requests the draw-list occluder keys of every caster vertex format, `given_meshes` those of the given meshes alone; `make_shadow_occluder_key()` (`erhe_scene_renderer/shader_key.hpp`) is the occluder key both the draw lists and the prewarm derive.
- `erhe::scene_renderer`: `BXDF_MODEL` and `MATERIAL_BLENDING_MODE` are run-time axes of class `primitive`: a generic shader reads them from the primitive record. `make_generic_key()` keeps the alpha-tested class of the blending mode on every key, and `get_defines()` of a generic key emits `ERHE_MATERIAL_ALPHA_TESTED_CLASS` and admits the modes of that class alone in `ERHE_HAS_MATERIAL_BLENDING_MODE()`. `Shader_variant_pipeline_use::blending_class` is `blend`, the class of the state the pipeline was created on.
- `erhe::scene_renderer`: `Shader_variant_cache::build_request()` of a `specialized` request makes the key's entry without a generic shader on every path.
- `erhe::scene_renderer`: a failed synchronous specialized build resolves to its entry with null stages (`Shader_variant_resolution::variant` set), so `acquire()` counts a holder; the frame boundary that applies a source change to a failed entry without a generic shader (or on `specialized_only`) sends a `dropped` change.
- `erhe::scene_renderer`: between `Shader_variant_cache::begin_collect()` and `end_collect()`, a key whose generic shader is already built is not recorded: it resolves on that shader as outside a collect. `begin_collect()` takes a `Shader_variant_collect_mode` (default `generic_keys`); with `specialized_keys` every recorded key is requested `specialized` on `generic_then_specialized`.
- `erhe::graphics`: `Shader_stages_prototype::get_dependency_paths()` is `get_dependencies()`, `Shader_stages_create_info::final_source()` collects `Shader_dependency`s, `Glsl_file_loader::get_file_paths()` is `get_dependencies()`, `Shader_source_cache::find_or_read()` returns a `Shader_source` (text and write time), and the `Shader_monitor::add()` overload taking dependency paths is removed (`add()` takes them from the stages).
- `erhe::graphics`: `Shader_source_cache` reads a file again when its write time differs from that of the cached text; `erase()` is removed.
- `erhe::scene_renderer`: `Forward_renderer::prewarm_standard_variants()` and `Shadow_renderer::prewarm_pipelines()` resolve with `Shader_variant_cache::request()` and tag their keys `scene` or `library`, instead of `get()`.
- `erhe::scene_renderer`: the six light counts, `SHADOW_DEPTH_BITS`, `USE_SHADOW_TINT`, `USE_DDGI` and `USE_LIGHTMAP` are of class `environment`: a generic key clears them and its shader reads them from the light block. `Scene_pass_resources::begin_pass()` and `update_and_bind_lights()` take the pass's `Environment_axis_words`, and `Light_buffer::update()` takes them as its last parameter (default zero).
- `erhe::scene_renderer`: the `ERHE_SHADER_BOOL` / `ERHE_SHADER_INT` entries are `X(NAME, CLASS)` / `X(NAME, CLASS, VALUE_COUNT)`, and `Shader_key::get_defines()` also emits the `ERHE_HAS_` / `ERHE_IS_` / `ERHE_VALUE_` forms of every axis.
- `erhe::scene_renderer`: the constructors of `Gpu_cull_classifier`, `Overdraw_counter` and `Light_cluster_gpu_binner` take an `erhe::task::Parallel_batch&`; their programs and compute pipelines build in it, and the object is usable after the batch's run. `erhe_scene_renderer` links `erhe::task` publicly.
- `erhe::scene_renderer`: `Draw_list_color_resolution::resolution` and the `shadow` / `pvs` slots of `Draw_list_resolutions` hold a `Shader_variant_resolution` acquired from the cache in place of a stages pointer.
- `erhe::scene_renderer`: `Shader_variant_cache` watches the sources of its generic shaders and background-built specialized variants (`Shader_variant_watch`, a `Shader_monitor` watch per dependency path set): a saved edit turns their entries back to their stand-ins and queues them again, discards builds in flight, and retires the replaced specialized objects.
- `erhe::scene_renderer`: `Shader_variant_cache` is an `erhe::graphics::IRender_pipeline_observer`, and its miss line reads `Shader_variant_cache miss: compiling new specialized variant` or `... new generic variant`.
- `erhe::scene_renderer`: `Shader_variant_queue_entry::stamp_resolved()` is the resolution stamp, separate from the render thread's `stamp_drawn()`; `Shader_variant_cache::set_build_executor()` requires a concurrency of at least 1 and queues the needed entries resolved before it; a failed generic shader is built again when its sources change.
- `erhe::scene_renderer`: `Shader_variant_cache` builds every entry under a `Shader_error_capture`, so a failed build does not reach the device's shader error callback; the captured log goes into the entry's error or warning line. A failed synchronous specialized build leaves the entry `failed`, and it is not built again until its sources change.

### Changed

- `erhe::window`: fingers that are down are canceled when the window loses the focus or the application goes to the background, and a second
  down event of a finger cancels the first one in place of ending the program.
- `erhe::imgui`: a tap in an update without a frame is dropped; it acted in a later frame before.
- `erhe::graphics`: a Vulkan surface that is lost while its swapchain is made skips the frame; it ended the program before.
- `erhe::imgui`: a finger that rests on an item clicks it when it is lifted, however long it rested, unless the item said
  `set_item_takes_long_press()`. `Finger_mouse` takes an `Imgui_item_recorder` of its context, and `Finger_mouse::update()` the
  pixels for each dp (`doc/erhe/imgui.md` "Fingers").
- `erhe::window`: text of 32 bytes or more in one system event arrives as several `Text_event`s; it ended the program before.
- `erhe::imgui`: a click or a key press that begins and ends within one frame is no longer lost (`doc/erhe/imgui.md` "Presses
  within one frame"). A host of your own calls `update_input_trickling()` right before `ImGui::NewFrame()`.
- `erhe::graphics`: `Device_info::vulkan_api_version` is the version in use, the lower of the setting and the device's,
  and shaders are compiled to the SPIR-V version that belongs to it. A Vulkan device that can not be used ends the
  constructor of `Device` with an exception and every reason in the log, in place of `abort()` at the first one.
- `erhe::graphics`: on both Vulkan heap paths shaders get the define `ERHE_TEXTURE_HEAP_VULKAN` in place of
  `ERHE_TEXTURE_HEAP_VULKAN_DESCRIPTOR_INDEXING`.
- `erhe::window`: `show_start_failure(configuration, reason, advice)` takes a `Start_failure_advice`, whether the box says what
  the build needs of the graphics driver.
- `erhe::geometry`: `operation::gyro()` clamps its ratio to -0.5 .. 0.5, and a negative ratio twists the other way
  (`doc/erhe/geometry.md` "Gyro ratio"). A ratio above 0.5 folded the mesh before; it now gives the result of 0.5.
  A pentagon starts at the split point nearest to its source corner on the edge that gives two, so its render fan has no
  triangle without area. Corner indices, the direction of the generated facet texture coordinates (set 1) and the points of
  a Distribute node on a gyro mesh change with it.

### Removed

- `erhe::geometry`: `operation::decimate()` (`remesh.hpp`), the vertex clustering of Geogram by a grid. `operation::decimate_by_simplification()`
  (`decimate.hpp`) is the one decimation.
- `erhe::graphics`: `Device_info::use_constant_alpha_color_blend_factors`, which was false on MoltenVK alone. MoltenVK is not supported on macOS; the Vulkan driver there is KosmicKrisp.

### Fixed

- `erhe::geometry`: `operation::bevel_edges()` treats the facets joined by flat edges as one face, so a triangulated or divided
  solid gets the bevel of the same solid with n-gon faces: even widths, planar bevel facets, and no piece of a face with the tag
  `bevel` (`doc/erhe/geometry.md` "Flat faces"). A mesh without flat edges keeps its result. New with it:
  `is_flat_edge_angle()`, `get_angle_degrees()` and `get_facet_normal_or_zero()` (`selection_rule.hpp`) and
  `compute_precise_mean_value_weights()` (`edit_mesh.hpp`).
- `erhe::geometry`: `operation::bevel_edges()` gives a new vertex that lies on the line of an edge behind its vertex (a bevel that
  ends at a face corner above 180 degrees) the attributes of that point; it had those of the mirrored point on the edge.
- `erhe::geometry`: `operation::bevel_edges()` bevels the edges at a vertex with two edges only (a vertex in the middle of a crease
  between two n-gons); they were skipped. A bevel that ends at such a vertex, or at a vertex with flat edges in a crease, closes
  with planar triangles for every segment count (`doc/erhe/geometry.md` "Flat faces").
- `erhe::gltf`: a `.glb` export of an invalid document fails with the reason in `Gltf_export_document::error`, as a `.gltf` export does; the invalid file was written.
- `erhe::asset_store`: `Asset_store::roll_back_hot_journal()` (`Journal_rollback`) brings a container back to its last commit after a
  writer that died inside its transaction, and the reasons of a failed open carry SQLite's extended result code
  (`doc/erhe/asset_store.md`).
- erhe editor, Windows: a scene whose save was cut off while it wrote the terrains (a crash, a power cut) opens with the terrains
  of its last finished save. Version 0.1.0 opens it without its terrains at every start. They are not lost: keep
  `<scene>.erhe_terrain` and `<scene>.erhe_terrain-journal` together and open the scene with a newer version, or repair them for
  0.1.0: end the editor, copy both files, and open the container once for writing with an SQLite tool and read from it, such as
  `sqlite3 <scene>.erhe_terrain "SELECT count(*) FROM item;"`. The journal file is gone afterwards.
- erhe editor: the level kit pieces of a USD scene are pieces of their kit again after you open it, as in a glTF scene: they
  follow a change of the kit, and a plant can move in the wind.
- erhe editor: Close and Exit with Save keep a scene open, with the reason in the status bar, when its terrains or the files of its
  kit shapes and groups could not be saved. The scene closed before, and those edits were lost.
- `erhe::geometry`: repair, booleans, remesh, decimate, frame field tangents and the atlas throw `Geogram_input_error`, with a
  reason for the user, for a mesh with a position that is not finite or a facet that names no vertex; such a mesh could end the
  program. `make_convex_hull()` returns false for such positions. The checks are `check_geogram_input()`,
  `check_no_repeated_vertices()` and `find_non_finite_vertex()` (`doc/erhe/geogram.md` "Input check").
- erhe editor: a node graph that makes a mesh with a point that is not a number, such as a sphere whose radius is (-1) to the
  power of 0.5, shows the reason on the nodes: Repair and Mesh Boolean do not take it, and the previews and the Output node do not
  draw it. Version 0.1.0 ends there, and what was not saved is lost.
- `erhe::geometry`: `weld()` throws `Geogram_input_error` for a mesh with a position that is not finite. An infinite one ended
  the program before, and a NaN became 0.
- `erhe::geometry`: `lattice_deform()` puts a point that is not finite at the origin, as the other operations do; it read outside
  of an array before, which ended the program.

## [0.1.0] - 2026-12-26

### Programs

The first release: three programs, each complete in its own archive for Windows, macOS 26 and newer (Apple silicon) and
Linux (x86-64). All three are experimental.

They run from the directory you unpack them to and write nothing there: settings, saves and logs go to a directory of your
own. `--version` tells the version, and `--help` the other options. A save replaces a file in one step, so a crash or a power
cut leaves the old file or the new one, and a damaged settings file is kept as a copy and reported.

#### erhe editor

A sandbox for making 3D scenes. What it does and how it looks still changes, so keep copies of what you make.

- The editor starts with a light and the grid. **Add Default Scene** in the Operations window adds lights, a floor and solids to it.
- Make scenes from shapes, brushes and level kit pieces, move and edit them in several viewports, and try them with physics.
- Shape meshes with subdivision, Conway operators and Booleans, and with node graphs.
- Edit normals: turn, weld and unweld them for vertices, edges, faces or single corners.
- Make textures and materials with node graphs, also from imported Material Maker files.
- Open and save scenes as glTF or USD. USD support is partial.
- Other programs can control the editor over MCP when you start it with `--mcp`. It is off otherwise.

#### power_deluxe

A turn-based strategy game on a map of hexes, for two to four players, after PowerBattle for the Amiga.

- Play against bots, or with friends in the same network or over the internet. For the internet you send them an invitation.
- Continue a game later, come back into one after a lost connection, watch bots play, and replay finished games.
- Read the manual, with a first game to follow step by step: **Manual** in the menu. F1 shows the keys at any time.
- The Battle Oracle tells how a fight between two types of units goes.
- Editors for the map, the units and the terrain are included.

#### bfxr

Makes sound effects for games. It is a version of bfxr2 by Stephen Lavelle.

- Start from a preset, a random sound or a mutation, lock the values you want to keep, and adjust the rest.
- Reads and writes the `.bfxr` and `.bcol` files of bfxr2.
- There is no WAV export yet.
- Footsteppr, the synthesizer of footsteps, is not included.

### Added

- `erhe::renderer`: `Debug_renderer_config::clip_by_quads` and `View::world_from_clip_quads` keep lines and triangles from showing behind a quad that a compositor draws (`doc/erhe/renderer.md` "Compositor quads").
- `erhe::xr`: `Quad_layer::get_pose_in_stage()`, `get_size()` and `is_quad_in_front()`; depth-tested quad layers of one composition order are submitted far to near.
- `erhe::renderer`: `Debug_renderer::set_slot_views()` replaces the views of a recorded frame slot before `compute()`.
- `erhe::graphics`: `Device_info` has a `workaround_*` flag for each driver workaround (`doc/erhe/shader_workarounds.md` "Current workarounds").
- `erhe::property`: `Property_registry::get_properties_of_object()`, `get_attached_properties_of()` and `get_secondary_properties()` return the lists of the `for_each` functions as a kept `Property_list` (`doc/erhe/property.md`).
- `erhe::graphics`: `Shader_stages::get_reload_serial()` moves with each `reload()`; `Base_render_pipeline` makes a new pipeline for reloaded stages (`doc/erhe/shader_variants.md` "Hot reload + invalidation").
- `erhe::math`: `grid_step.hpp`: `get_nice_step()` and `get_grid_step()` choose the distance of the lines of a time axis or plot, for any range (`doc/erhe/math.md`).
- `erhe::scene`: `capture_override_base_value()` reads the value that a prefab override of a property replaces.
- `erhe::log`: `set_default_log_level()` sets the level of loggers that the configuration does not name; `erhe::file::initialize_logging()` sets it to `info` when the configuration file is missing or damaged (`doc/erhe/log.md`).
- `erhe::geometry`: `connect_facets()` connects the facets of a mesh, also when a facet comes back to a vertex (`doc/erhe/geometry.md` "Flat data").
- `erhe::file`: `report_newer_file()` tells the user that a file is of a newer version of the program; `erhe::codegen`: `load_config()` reads such a file and `save_config()` leaves it as it is (`doc/erhe/codegen.md` "Damaged configuration files").
- `erhe::geometry`: `shapes/grid_count.hpp`: `get_grid_count()` is the size of a grid of vertices or quads; Torus, Sphere and Cone throw `std::length_error` for more parts than a mesh can have.
- `erhe::scene`: `Pvs_header::get_cell_count()` and `get_page_dims()` are the sizes of the grid that a header states.
- `erhe::task`: `run_caught()` ends an exception of a task's work in a logged error and returns its message, and `run_and_wait()` runs a `tf::Taskflow` and rethrows the first exception of a task (`doc/erhe/task.md` "Exceptions").
- `erhe::codegen`: `load_and_repair_config()` loads a configuration file that the program also writes and saves it once when it was damaged or of an older version (`doc/erhe/codegen.md` "Damaged configuration files").
- `erhe::primitive`: `c_max_joint_count` is the number of joints a mesh can name; joint boxes leave out an index above it.
- `erhe::scene_renderer`: `Indirect_light_binding` holds the lightmap and probe field textures of a render, and `Base_render_parameters::indirect_light` points at it; `has_lightmap()` and `has_ddgi()` read it.
- `erhe::graphics`: `image_file_limits.hpp`: `Image_file_layout`, `get_image_file_layout_error()` with `max_texture_file_extent` (KTX2, DDS) or `max_pixel_file_extent` (PNG, JPEG), and `get_image_byte_count()` are what an image file may state and the size of its pixels; `get_texture_extent_error()` tells why an image is too large for a device (`doc/erhe/graphics.md` "Key Types").
- `erhe::dataformat`: `convert_clamped()` limits a value to the range of the destination format (`doc/erhe/dataformat.md`).
- `erhe::file`: `write_file_via_temp()` gives the reason of a failure in `out_error`, keeps the permissions of the target and follows a symbolic link; `replace_file_with_temp()` is its last step for a writer that makes its own temporary file (`doc/erhe/file.md` "Writing a file").
- `erhe::file`: `write_private_file()` writes a file that only the user can read (`doc/erhe/file.md` "Writing a file").
- `erhe::net`: `Server::set_connection_limits()` takes `Connection_limits`: unfinished handshakes and connections, of all and of one address (`doc/erhe/net.md` "Limits of a server").
- `erhe::file`: `damaged_file.hpp`: `report_damaged_file()` keeps a copy of a damaged file, tells it and returns whether the file can be written anew without a loss; `add_file_notice()`, `get_file_notice()` and `dismiss_file_notice()` are the texts that a program shows (`doc/erhe/file.md` "Damaged files").
- `erhe::file`: `list_directory()` lists a directory without an exception; `initialize_logging(configuration_path)` also reads the log levels of the program.
- `erhe::gltf`: `Gltf_export` reads the scene when it is made and writes the document from what it read, on any thread, while the scene changes; `Gltf_export_document::error` tells why an export gave no document (`doc/erhe/gltf.md` "Exporting on a worker thread").
- `erhe::usd`: `Usd_save` does the same for `save_usda()` (`doc/erhe/usd.md` "Saving on a worker thread").
- `erhe::gltf`, `erhe::usd`: `Gltf_export::write_document()` and `Usd_save::write()` refuse a second call with an error; `Gltf_export_arguments::image_source_provider` is asked once per texture on the thread that makes the `Gltf_export`.
- `erhe::commands`: `Commands::is_drag_open()` tells whether a drag is pressed or running (`doc/erhe/commands.md`).
- `erhe::commands`: `Command::is_key_fallback()` makes the key bindings of a command dispatch after those of all others (`doc/erhe/commands.md` "Binding model").
- `erhe::imgui`: `Flow_toolbar` and `Flow_item` draw a toolbar whose items go to more lines in a narrow window (`doc/erhe/imgui.md` "Flow toolbar").
- `erhe::imgui`: `Imgui_host::is_popup_escape()` tells whether an Escape press closes an open combo or menu; the host marks such a press handled (`doc/erhe/imgui.md` "Input routing").
- `erhe::imgui`: `make_line_width_edit()` edits a line width of `Primitive_renderer::set_thickness()` as a size and a choice of pixels or a size in the scene.
- `erhe::usd`: tangents and their handedness are written to and read from `primvars:tangents` and `primvars:bitangents`; a mesh whose normals or tangents are stored on some corners only is written as it is shown (`doc/erhe/usd.md` "Tangents").
- `erhe::geometry`: `compute_reset_normals()`, `get_area_weighted_normal()`, `compute_set_normals()`, `compute_regenerated_tangents()` and `is_same_frame()` compute corner normals and frames for edits (`doc/erhe/geometry.md` "Corner frames").
- `erhe::geometry`: `Geometry::lock_content_for_edit()`, `lock_content_for_read()` and `get_content_revision()` keep in-place edits and builds on workers apart; `erhe::primitive`: `prepare_geometry_buffer_mesh()` and `prepare_real_raytrace()` take the content revision, `build_buffer_mesh()` a read lock it releases once the mesh is read, and the commits drop a build whose geometry was edited since (`doc/erhe/primitive_shape_locking.md` "Builds and in-place edits").
- `erhe::renderer`: `Primitive_renderer::add_dots()` draws filled circles (`Dot`) that face the viewer, each with a diameter of its own (`doc/erhe/renderer.md` "Line widths").
- `erhe::renderer`: `Primitive_renderer::add_lines()` with the widths of both ends of the lines draws tapered lines, down to nothing at an end of width 0 (`doc/erhe/renderer.md` "Line widths").
- `erhe::graphics`: `Command_buffer::upload_regions_to_buffer()` and `Buffer_transfer_queue::enqueue_regions()` upload
  scattered pieces of a buffer (`Buffer_upload_region`) as one transfer; `erhe::scene_renderer`:
  `Mesh_memory::enqueue_vertex_data_regions()` does so for a vertex pool.
- `erhe::primitive`: `Primitive_render_shape::set_normal_style()` sets the normal style of a built mesh for an edit that
  writes its vertices in place.
- `erhe::primitive`: `write_mesh_edge_line_endpoints()` and `Edge_line_facet` (`edge_line_vertex.hpp`), the edge line
  vertices a primitive build writes for one mesh edge.
- `erhe::geometry`: `Frame_carry` turns frames about the surface direction too, by the turn that fits the facet edges;
  `Frame_carry::get_changed_before_values()` and `Stored_frame_values` hold what an undo of the move writes back.
- `erhe::scene_renderer`: `Shader_debug::normal_curvature` (44, "Normal Curvature"), the signed mean curvature of the
  interpolated vertex normals (`doc/erhe/shader_variants.md` "Normal curvature"), and the range it is shown at:
  `Base_render_parameters::shader_debug_range`, a parameter of `Light_buffer::update()` and
  `light_block.shader_debug_range`, with `c_shader_debug_range_default` / `_min` / `_max`,
  `is_valid_shader_debug_range()` and `uses_shader_debug_range()`.
- `erhe::geometry`: `c_min_tangent_sine` in `corner_frame.hpp`, the sine below which a tangent counts as parallel to the
  normal.
- `erhe::geometry`: `corner_frame.hpp`: `compute_weld_normals()` gives the normals that weld or unweld the corners of vertices, corners, edges or facets, and `compute_weld_state()` finds the welded corners and the hard edges, with `are_normals_welded()`, `is_hard_edge()` and `get_shown_normals()` (`doc/erhe/geometry.md` "Welded corners and hard edges").
- `erhe::geometry`: `corner_frame.hpp`: `Corner_frame` with corner sets of vertices, facets and edges, `resolve_raw_corner_frame()` (the frame a primitive build uses for a corner), `materialize_corner_frame()`, `set_normal()`, `rotate_frame()` and `flip_handedness()`; `Frame_carry` turns stored normals and tangents with the surface through a vertex move (`doc/erhe/geometry.md` "Corner frames").
- `erhe::property`: `Dependency_object::check_property_value()` is a virtual function by which a class refuses a value for any property of its objects (`doc/erhe/property.md` "Value precedence and callbacks").
- `erhe::property`: the functions `single_sin(x)`, `single_cos(x)` and `single_tan(x)` of the formula language are those of a float (`doc/erhe/property.md`).
- `erhe::property`: the functions `stream_draw('name', seed, number)` and `stream_draw_int('name', seed, number, count)` of the formula language give the draws of a named stream of a seed (`doc/erhe/property.md`).
- `erhe::utility`: `Seeded_random::get_stream()` gives the stream of a name (`doc/erhe/utility.md`).
- `erhe::property`: the function `draw_int(seed, number, count)` of the formula language gives a draw of a seed as a whole number below a count (`doc/erhe/property.md`).
- `erhe::property`: the function `draw(seed, number)` of the formula language gives a draw of a seed by its number; `Formula::get_problem()` tells a wrong use of it and `Formula::has_draw()` whether a formula makes one (`doc/erhe/property.md`).
- `erhe::utility`: `Seeded_random` (`seeded_random.hpp`) gives the random numbers of a seed, the same bits on every platform, and skips draws in constant time (`doc/erhe/utility.md`).
- `erhe::physics`: `ICollision_shape::get_hull_reach()` tells how far a convex hull reaches along a direction, and `get_hull_point_count()` how many points it has (`doc/erhe/physics.md`).
- `erhe::xr`: `Quad_layer::set_pose_in_view()` locks a quad layer to the head, and `is_head_locked()` tells it; `build_layer()` and `build_back_layer()` take the space that fits.
- `erhe::window`: `request_x11_alpha_visual()` (`sdl_window_x11.hpp`) asks for a window visual with an alpha channel, for a transparent window with Vulkan on X11.
- `erhe::net`: `Socket_io_result` is the type that `send()` and `recv()` return on the platform.
- `erhe::window`: `show_start_failure(configuration, reason)` (`start_failure.hpp`) shows a person in a message box why the program cannot start (SDL).
- `erhe::file`: `get_enter_failure()` gives the reason when `enter_program_directories()` fails.
- `erhe::window`: `Window_configuration::display_fraction` opens a window at a part of the display without its panels, in place of `size` (SDL).
- `erhe::imgui`: `Imgui_window::is_visible_at_start()` tells whether a window opens at the start, by the saved window state or its default visibility.
- `erhe::bfxr`: `is_left_out()` and `make_left_out_message()` (`synth_registry.hpp`) tell a synth that the build leaves out, which is Footsteppr with `ERHE_BFXR_FOOTSTEPPR=OFF`; `IMix_synth::find_left_out_source()` finds one in a mix (`doc/erhe/bfxr.md` "A build without Footsteppr").
- `erhe::file`: `get_command_line_path(text, use)` gives the file or directory that a path of the command line names, an input or an output, for a program that has entered its program directories (`doc/erhe/file.md` "Program directories").
- `erhe::asset_store`: `Open_mode::immutable_read_only` reads a container of a package: also in a directory that cannot be written, and without a file beside it (`doc/erhe/asset_store.md`).
- `erhe::version`: `get_version_line(program)` gives the line that `--version` of a program writes and its log starts with (`doc/erhe/version.md` "Version line"). The project version is 0.1.0.
- `erhe::file`: `get_user_path()` gives the path below the user root for a file of the resource root, for writing it and for storing references, `get_configuration_path()` takes absolute paths below either root, and `get_resource_root_kind()` tells a package from a clone (`doc/erhe/file.md` "Program directories"). `erhe::usd` stores and resolves asset paths through them.
- `erhe::licenses`: new header-only library, `get_entries()` (`licenses.hpp`) gives the third-party libraries and assets a program contains, with their licence texts; configure generates the data (`doc/erhe/licenses.md`).
- `erhe::file`: `program_directories.hpp`: `enter_program_directories()` finds the resource root and the user root of a program and makes the user root its working directory; `get_resource_path()` and `get_configuration_path()` give the path to read, and `log_program_directories(version_line)` writes the first line of the log (`doc/erhe/file.md` "Program directories"). `erhe::codegen::load_config()`, the fonts of `erhe::imgui`, the layout `.ini` of `Imgui_host` and the shaders and font of `erhe::renderer` are read through them.
- `erhe::bfxr`: new library that plays bfxr sound effects without WAV files: `parse_sound()`, `serialize_sound()`, `parse_collection()` and `render_sound()` (`decoder.hpp`), `Collection` for an editor (`file_formats.hpp`), and the synths behind them (`Synth`, `make_synth()`) (`doc/erhe/bfxr.md`).
- `erhe::property`: `Formula::has_name()` tells whether the formula language has a function or constant of a name, and the function `single()` rounds to a float (`doc/erhe/property.md`).
- `erhe::property`: `Formula` (`formula.hpp`) is one tinyexpr formula over named variables, in the language of `Expression`, which is made of them (`doc/erhe/property.md`).
- `erhe::property`: `Property_ui::object_ui` gives the range, step, unit, value labels and description of one object's value, and `Property_ui::get_object_ui()` resolves them (`doc/erhe/property_system.md`).
- `erhe::property`: `Dependency_object::refresh_computed_default()` is public, so the owner of an attached property can report a change of its computed default (`doc/erhe/property_system.md` D31).
- `erhe::geometry`: `Geometry::get_byte_count()` gives the heap bytes of a geometry's mesh, attributes and connectivity lists (`doc/erhe/geometry.md`).
- `erhe::primitive`: `Buffer_mesh::get_allocated_byte_count()` gives the bytes of the pool allocations of a mesh.
- `erhe::graph`: `Graph::get_graph_id()` identifies a graph beyond its lifetime, for state kept per graph.
- `erhe::graph`: `Graph::get_change_count()` advances with each change of the nodes, links and pins, and `Node::get_graph_change_count()` gives that of the node's graph; `Node::base_clear_input_pins()` and `base_clear_output_pins()` remove pins (`doc/erhe/graph.md`).
- `erhe::graph`: `Graph::set_sink_index()` gives a link its place among the links of its sink pin, for an undo that brings it back (`doc/erhe/graph.md`).
- `erhe::graph`: `Link::set_source()` and `Link::set_sink()` move a link to a rebuilt pin of the same node; it keeps its id, routing and place in the graph.
- `erhe::imgui`: `Imgui_windows::is_iterating()` tells whether the windows are being drawn, in which what changes their state has to wait.
- `erhe::imgui`: `EditorContext::KeepNode()` and `NodeContentVersion()` of the node editor keep a node outside the view without drawing it; a frame without changes saves no settings (`doc/editor/graph_editor.md`).
- `erhe::imgui`: `EditorContext::GetViewScroll()` and `SetView()` of the node editor read the scroll of a canvas and return to a view (`doc/editor/graph_editor.md`).
- `erhe::imgui`: `Input_script` plays a JSON list of steps through the windows, and a program derives from it to add steps and wait conditions; `Script_input` injects the window events of one gesture (`doc/erhe/imgui.md` "Input script"). New public dependency nlohmann_json.
- `erhe::imgui`: the step `key` of `Input_script` takes modifiers, as in `ctrl+s` (`doc/erhe/imgui.md` "Input script").
- `erhe::imgui`: `EditorContext::Link()` of the node editor takes `LinkFlags`: a dashed link, and one whose route a double-click does not edit; `GetPinCenter()` gives the place of a pin, `GetDraggedPin()` the pin a new link is dragged from, and `EnableMixedSelection()` lets nodes and links be selected together (`doc/editor/graph_editor.md`).
- `erhe::imgui`: `set_recorded_item_value()` and `Imgui_item_recorder::get_value()` keep the value a widget shows with its recorded items (`doc/erhe/imgui.md` "Item recorder").
- `erhe::imgui`: `recorded_text()` takes a `Recorded_text_name`; `widget_and_text` keeps the line's text in the item's recorded name inside a widget that names its items (`doc/erhe/imgui.md` "Item recorder").
- `erhe::net`: `get_ipv4_scope()` (`local_address.hpp`) tells whether an IPv4 address is private or one of the Internet (`doc/erhe/net.md` "Addresses").
- `erhe::net`: `Port_mapping` (`port_mapping.hpp`) opens a port in the router by NAT-PMP or UPnP, renews it and closes it; not on Android (`doc/erhe/net.md` "Port mapping"). New dependencies miniupnpc and libnatpmp, from vcpkg.
- `erhe::net`: encrypted connections with a key that both ends have and without certificates: `Shared_key` (`shared_key.hpp`), `Server::listen()` and `Client::connect()` with one; a server keeps at most `Server::max_handshake_count` connections without a finished TLS handshake and drops the oldest for one more (`doc/erhe/net.md` "Shared key", "Encryption").
- `erhe::net`: `get_local_addresses()` (`local_address.hpp`) lists the addresses of this computer that others can connect to (`doc/erhe/net.md` "Addresses").
- `erhe::net`: IPv6, and TLS 1.3 connections: `Server::listen()` with a `Tls_certificate`, `Client::connect()` with a `Tls_client_config`, and `make_self_signed_certificate()` (`tls.hpp`); `set_connect_timeout()` of `Client` and `Server` (`doc/erhe/net.md` "Addresses", "Encryption").
- `erhe::net`: `Server::send()` and `disconnect()` for one client, named by its `Connection_id`; connected and disconnected handlers of `Client` and `Server`, with a `Disconnect_reason` (`doc/erhe/net.md`).
- `erhe::net`: `prepare_socket()` sets up a created or accepted socket, and `ERHE_NET_SEND_FLAGS` holds the flags for `send()` (`doc/erhe/net.md` "Socket setup").
- `erhe::rendergraph`: `Rendergraph::remove_node()` takes a node out of all later frames while others still hold it (`doc/erhe/rendergraph.md` "Node lifetime").
- `erhe::usd`: `c_schematic_format` marks the `NodeGraph` prim of a scene's schematic, and `save_usda()` writes a `Usd_save_node_graph` whose item has no parent as a top-level prim (`doc/editor/schematic_view.md`).
- `erhe::usd`: `Usd_node_graph_node::display_name`, the `erhe:ui:name` attribute: a graph node's own name when the prim name spells another (`doc/erhe/usd_node_graphs.md`); `save_usda()` writes through a temporary file.
- `erhe::asset_store`: `Item_kind::graph_mesh_bake` identifies geometry graph output meshes.
- `erhe::geometry`: `Geometry::restore_edge_connectivity()` rebuilds edge lookups from the existing edges and preserves their indices and attributes.
- `erhe::gltf`: `Gltf_export_arguments::excluded_mesh_data` keeps a mesh node and its children in the export while omitting its mesh data.
- `erhe::gltf`: `ERHE_node.prim_class` supports a Mesh prim whose graph supplies its geometry on load.

- `erhe::scene`: `Animation::start_time_property` and `Animation::end_time_property` define editable preview bounds in seconds, separately from the keyed range. Authored bounds round-trip through the glTF `ERHE_animation` extension.

- `erhe::scene`: `erhe_scene/animation_clip_edit.hpp`: `move_clips()`, `trim_clip()`, `retime_clip()` and `get_free_time_range()`, the clip edits that stop at the nearest place a sequence accepts (`doc/erhe/scene.md` "Clip edits"). `erhe_scene/animation_sequence.hpp`: `Clip_conflict`, `find_exclusion()`, `get_conflict_text()`, `overlap_in_time()` and `have_same_values()`.
- `erhe::scene`: `get_clip_sequence_time()`, the inverse of `get_clip_local_time()`; an expression on a clip property follows its sources through every replacement of the arrangement (`doc/erhe/scene.md` "Animation sequence"). `erhe_scene/animation_edit.hpp`: `ensure_channel()` takes the value of the first key, and `set_key()` with `get_key_value()` replaces `set_key_from_target()` (`doc/erhe/scene.md` "Animation playback").
- `erhe::scene`: `Animation_sequence::set_accepted_arrangement()`, `Loaded_animation_sequence`, `for_each_clip_file_value()` and `set_clip_file_value()`; `Scene::sequence_property` has the serialize flag (`doc/erhe/scene.md` "Animation sequence"). `erhe::gltf`: `Gltf_export_arguments::sequences` and `Gltf_data::sequences` carry animation sequences in `ERHE_sequences` (`doc/gltf_extensions/ERHE_sequences.md`). `erhe::usd`: a tree with a sequence or several animations is written with `Animation` and `Animation_sequence` prims, read back through `Usd_data::animation_stage_paths` and `Usd_data::sequences`; a save names every animation channel the stage holds no keys of (`doc/erhe/usd.md` "Animation and sequence prims").
- `erhe::scene`: `Scene::sequence_property` (`Scene.sequence`) names the `Animation_sequence` a scene plays. `erhe_scene/animation_sequence.hpp`: `find_clip_local_time()`, `find_extended_source_out()`, `split_clip()`, `get_channel_placement_refusal()` and `Animation_sequence::set_arrangement_changed_callback()` (`doc/erhe/scene.md` "Animation sequence").
- `erhe::scene`: `erhe_scene/animation_evaluator.hpp`: `Animation_evaluator` shows an `Animation_arrangement` at a time, and `make_preview_arrangement()` plays one animation through it; `Animated_layer_batch` with `Descendant_update` is the shared write, release and node update, over the new `Xformable::drop_animated_transform_component()` (`doc/erhe/scene.md` "Animation evaluator").
- `erhe::scene`: `erhe_scene/animation_sequence.hpp`: `Animation_sequence` with its tracks and `Animation_clip` sub-objects, `get_clip_local_time()`, `get_placement_refusal()` and `build_animation_lanes()` (`doc/erhe/scene.md` "Animation sequence"). `erhe::item`: `Item_type::animation_sequence`; the indices of the library types behind `animation` move by one. `erhe::property`: `Property<T>::register_member()` keeps an object-level `metadata.bridge.validate`, and an expression result that such a validate refuses is not written and becomes the expression's error (`doc/erhe/property_system.md` D18).
- `erhe::usd`: time samples of the light temperature, spot cone, camera lens, clipping range and exposure, and the material emissive color and ior carry as animation channels both ways, through the new `erhe_usd/usd_conversions.hpp` (`doc/erhe/usd.md` "Beyond the transform").
- `erhe::scene`: `find_key_at_time()`: the key of a channel at a time, the one `delete_key_at_time()` takes (`doc/editor/editor.md` "Keyframing").
- `erhe::property`: `get_animation_base_value()` leaves out the animated layer of the ancestor or the reference the value comes from as well (`doc/erhe/property_system.md` D5). `erhe::scene`: `Camera::get_authored_projection()` and the static `Light::get_effective_color(color, temperature)`; an instance override is told by the authored transforms. `erhe::primitive`: `Material::get_authored_values()`. `erhe::gltf` and `erhe::usd` write the authored value of every property while an animation shows its pose (`doc/erhe/scene.md` "Animation playback").
- `erhe::property`: `set_animated_value()` validates the value after the property's coerce callback, so a curve that overshoots a validated range is clamped where the property also coerces (`doc/erhe/property_system.md` D7). `erhe::primitive`: the material values `emissive`, `reflectance`, `ior`, `transmission`, `thickness`, `diffuse_transmission`, `diffuse_transmission_color`, the `back_*` values, `normal_texture_scale`, the two occlusion strengths and `alpha_cutoff` are animatable; colors and roughnesses are coerced to 0 and up, `reflectance` to 0 - 2.5 (`doc/erhe/property_inventory.md`).
- `erhe::property`: `Property_flags::animatable`: an animation channel may drive the property. `erhe::scene`: `get_animation_refusal(item, property)`, `is_step_valued()`, `get_default_interpolation_mode()` and `Animation::report_refused_channels()`; `is_animatable()` takes the item too and asks for the flag; `Animation_sampler::apply()` returns `Channel_apply_result`. A loaded channel on a property without the flag is kept and saved and does not play (`doc/erhe/scene.md` "Animation playback").
- `erhe::scene`: `erhe_scene/animation_edit.hpp`, the keyframe edit helpers moved from the editor: insert, delete, retime and value edits of a sampler, `Animation_sampler_state` and `Animation_state` snapshots, and `find_channel()`, `ensure_channel()` and `set_key_from_target()` keyed on (item, property); `pack_property_value()` (`doc/erhe/scene.md` "Animation playback").
- `erhe::item`: `Item_host::on_prim_moved()`, a virtual that does nothing by default: a prim got another parent in the same host (`doc/erhe/item.md` "Prim classes").
- `erhe::physics`: `IRigid_body::clear_forces()`, a new pure virtual: drops the forces and torques applied since the last step (`doc/erhe/physics.md` "Public API").
- `erhe::imgui`: `Imgui_renderer::is_value_edit_open()`: whether a held or focused widget of any host has changed its value (`doc/erhe/imgui.md`).
- `erhe::window`: `Input_event_type::file_drop_event`, `File_drop_event` and `Input_event_handler::on_file_drop_event()`: the files of one drop on the window, in one event; `Input_event` is no longer trivially copyable (`doc/erhe/window.md` "File drop"). `erhe::imgui`: the step `drop_files` of `Input_script` and `Script_input::drop_files()`.
- `erhe::window`: `Context_window::register_redraw_callback()` of the GLFW window, as the SDL and null windows have it; the GLFW window compiles again with OpenGL (`doc/erhe/window.md` "Public API").
- `erhe::window`: `Input_event::is_press()`: a key, mouse button, controller button or XR boolean action going down.
- `erhe::gltf`: animation channels on any property with a keyframe form are written to and read from `ERHE_animation`; `Gltf_data::unresolved_animation_channels` with `Unresolved_animation_channel` and `append_property_channel()` (`gltf_animation.hpp`) are the channels the caller gives their target; a parsed animation holds only the channels that load, and a prim without a transform is written with its uid (`doc/gltf_extensions/ERHE_animation.md`).
- `erhe::scene`: `Curve::closed_property`, and `Scene_host::get_curve_write_refusal()`, a virtual that is empty by default: why a property write may not change a curve's path (`doc/editor/curves.md` "Properties").
- `erhe::property`: `Property_ui::commit` (`Commit::every_step` by default, `Commit::on_release`): when an edit of the property's row writes the value (`doc/editor/properties_window.md` "Where rows come from").
- `erhe::window`: `Device_input`, `Window_configuration::device_input`, `Context_window::set_device_input()` and `get_device_input()`: a window that ignores the input of its user and reports injected events only (`doc/erhe/window.md` "Device input").
- `erhe::raytrace`: with the `bvh` backend a ray tests the bounding box of a recently modified instance before it enters it; `commit()` reads the boxes (`doc/erhe/raytrace.md` "Backends").
- `erhe::scene_renderer`: `Material_set::get_tint_caster_serial()`, for `Shadow_renderer::Render_parameters::tint_material_serial`: it moves only with a change of a material a tint caster may read (`doc/erhe/shadows.md` "Transparent shadows").
- `erhe::scene_renderer`: `Forward_renderer::Prewarm_parameters::ddgi`, `lightmap` and `flat_draw_color`: the prewarmed values of those axes (`doc/erhe/shader_variants.md` "Environment key").
- `erhe::log`: `release_own_console()` closes the console window that a double click opened on Windows (`doc/erhe/log.md`).
- `erhe::log`: the environment variable `ERHE_LOG_FILE` names the main log file in place of `logs/log.txt` (`doc/erhe/log.md`).
- `erhe::raytrace`: with the `bvh` backend a ray through an edge two triangles share hits one of them at any distance (`doc/erhe/raytrace.md` "Shared edges").
- `erhe::scene`: `Physics_node_geometry::node` is removed; no importer filled it.
- `erhe::scene`: a layout solves only after a change of what it reads: `Scene::on_node_content_changed()` and `on_node_children_changed()`, `Layout_system::on_content_changed()`, `on_children_changed()` and `get_solve_count()` (`doc/erhe/layout.md` "When a layout solves").
- `erhe::commands`: `Command_host::set_enabled(false)` and `disable_command_host()` end the gestures of the host's commands, and `Commands::end_gesture()` ends one command's (`doc/erhe/commands.md`).
- `erhe::message_bus`: `Message_bus::discard_messages()` drops the queued messages without delivering them (`doc/erhe/message_bus.md`).
- `erhe::imgui`: `Imgui_window::is_available()`, a virtual that is true by default: a window that returns false is not drawn whatever its stored visibility (`doc/erhe/imgui.md`).
- `erhe::task`: `for_each_index()`, a loop over independent indices on the calling thread and an executor's workers (`doc/erhe/task.md` "Spawn wrappers").
- `erhe::terrain`: `simplex_noise()`, `glm::simplex` in scalar code with the same bits on every compiler; noise fills use it, so their heights may differ from earlier ones in the last bits (`doc/erhe/terrain.md`).
- `erhe::graphics`: `make_portable_program_source()`, `Portable_program_source::get_hash()`, `compile_portable_program()`, `Shader_stage_module`, `Shader_stages_create_info::stage_modules` and `uses_stage_modules()`: a program built from SPIR-V compiled on another machine (`doc/erhe/graphics.md` "Portable programs"); `erhe::asset_store`: `Item_kind::graph_program` (17), the SPIR-V of a texture graph program (`doc/erhe/asset_store.md`).
- `erhe::imgui`: `Window_state_source`, a defaulted last constructor parameter of `Imgui_windows`: the windows' open state from `windows.json` or from the never written `default_windows.json` (`doc/erhe/imgui.md`).
- `erhe::renderer`: `Text_renderer::set_font_size()` changes the font size at run time, and a defaulted last constructor parameter `outline_ratio` draws a black outline (`doc/erhe/renderer.md`).
- `erhe::ui`: `Font::get_glyph_count()` is now `get_quad_count()`: an outlined glyph is two quads; `measure()` and the bounds of `print()` leave the outline out (`doc/erhe/ui.md`).
- `erhe::graphics`: `Block_encoder` with `c_str()`, and a defaulted last parameter `out_encoder` of `reduce_rgba8_image()`: which encoder (CPU, GPU, or the GPU until it failed) wrote the levels (`doc/erhe/graphics.md` "Encoding").
- `erhe::graphics`: `Block_compressor` encodes BC7, BC5, BC4 and ASTC 4x4 on Metal and Metal 4 with compute shaders: `is_available()` is true there and `can_encode()` true for `format_bc7_unorm`, `format_bc7_srgb`, `format_bc5_unorm`, `format_bc4_unorm`, `format_astc_4x4_unorm` and `format_astc_4x4_srgb`; ASTC `Block_compression_effort::high` writes dual plane blocks, `fast` single plane ones, as on Vulkan (`doc/erhe/graphics.md` "Compute block encoder").
- `erhe::graphics`: `Submit_status`, returned by `Device::submit_command_buffer_and_wait()` (was `void`, now `[[nodiscard]]`): `failed` when the GPU did not complete the command buffer (`doc/erhe/graphics.md` "Frame lifecycle").
- `erhe::graphics`: `Texture::get_usage_mask()`, the `Texture_create_info::usage_mask` the texture was created with.
- `erhe::graphics`: `reduce_rgba8_image()` encodes `Block_encode_format::bc5` and `bc4` on the CPU (basis_universal's scalar BC4 / BC5 encoder), and `Cpu_astc_effort` with `Image_reduction::cpu_astc_effort` (default `fast`, the previous encoder) chooses the astc-encoder config of the CPU ASTC levels: `fast`, `medium`, `medium_dual_plane` (`doc/plans/metal_block_compression.md`).
- `erhe::graphics`: `Mip_filter::kaiser` and `Mip_filter::mitchell`, and `Mip_filtering::lobes` (2 to 4, also the Lanczos `a`) and `kaiser_alpha` (0 to 16): a separable scalar kernel path beside LANCIR (`doc/erhe/graphics.md` "Filters").
- `erhe::graphics`: `Mip_content` and `Mip_filtering::content`: unit vector levels (normal maps) are normalized at every level and may be written as X and Y alone (`doc/erhe/graphics.md` "Image content").
- `erhe::graphics`: `Mip_roughness_widening`, `Image_reduction::roughness_widening` and a defaulted last parameter of `make_rgba8_mip_chain()`: a channel of the levels below 0 is widened by the spread of the level 0 unit vectors under each texel (`doc/erhe/graphics.md` "Normal variance into roughness").
- `erhe::verify`: `erhe_disable_core_dumps()`, for test binaries with death tests (`doc/erhe/verify.md`).
- `erhe::window`: `Window_mode`, `Window_configuration::mode` and `Context_window::is_headless()`: the SDL window library runs without a window, and `has_system_clipboard()` is false then (`doc/agents/editor_runs.md` "Headless runs").
- `erhe::asset_store`: `Asset_store::is_intact()` checks the structure of the whole file (`doc/erhe/asset_store.md`).
- `erhe::graphics`: `zstd_compress()` and `zstd_decompress()`, one Zstandard frame in memory (`doc/erhe/graphics.md` "Zstandard"); `erhe::asset_store`: `Item_kind::graph_bake` (16), a texture graph bake (`doc/erhe/asset_store.md`).
- `erhe::texgen`: `Node_descriptor::node_global`, GLSL definitions emitted once per node with `$name` substituted, and `$name` in the name of `Compose_node::set_vec4_array_uniform()`; `erhe::sdf`: `Sdf_glsl_emit_options::name_suffix` may hold a `$` variable (`doc/erhe/texgen.md`).
- `erhe::graphics`: `Mip_filter`, `Mip_edge`, `Mip_filtering` and `Image_reduction::mip_filtering` choose the resampling filter (box or kaiser) and the per-axis edge mode (clamp, wrap, mirror) of `reduce_rgba8_image()`'s levels; `make_rgba8_mip_chain()` returns the RGBA8 levels themselves. The levels are resampled with basis_universal's resampler, which is now built on every platform (`doc/erhe/graphics.md` "Image reduction").
- `erhe::geometry`: `Tangent_method` and `Compute_tangents_parameters::method`; `Tangent_method::accumulated` sums the corner texture gradients per vertex, normal, texture coordinate and handedness without sorting (adapted from MANGO), a faster near-MikkTSpace alternative (`doc/erhe/geometry.md` "Tangents").
- `erhe::renderer`: `Primitive_renderer::add_uv_sphere()` draws the edges of `erhe::geometry::shapes::make_sphere()`'s polyhedron, an edge with a camera-facing facet in major style (`doc/erhe/renderer.md`).
- `erhe::geometry`: `shapes::sphere_min_slice_count` (3) and `shapes::sphere_min_stack_count` (2), the fewest slices and stacks `shapes::make_sphere()` accepts.
- `erhe::geometry`: `scale_mesh_texture_coordinates()` multiplies one texture coordinate set (vertex and corner values) by a `glm::vec2` (`doc/erhe/geometry.md` "Shape texture coordinates").
- `erhe::texgen`: `Compose_node`'s sampler-source constructor takes the stored type (`rgba` or `grayscale`, read from `.r`) and `get_sampler_stored_type()` (`doc/erhe/texgen.md`).
- `erhe::imgui`: `Texel_channels` and `Draw_texture_parameters::texel_channels`; `red` draws a one-channel texture as grey. `Erhe_ImTextureID::texel_channels` carries it (`doc/editor/texture_graph.md` "Buffer node").
- `erhe::primitive`: `Material::occlusion_direct_strength_property` (`Material_values::occlusion_direct_strength`, `get_` / `set_occlusion_direct_strength()`): how much the occlusion texture also darkens direct light, Godot's AO light affect; `erhe::scene_renderer`'s material record carries it as `occlusion_direct_strength` (`doc/erhe/primitive.md`).
- `erhe::imgui`: `ax::NodeEditor::EditorContext::EnableEditKeys()`; with it off Delete and Ctrl+X / C / V / D no longer act on the canvas, for an application that routes those keys itself (`doc/editor/selection.md` "Edit focus").
- `erhe::imgui`: `ax::NodeEditor::EditorContext::NodeLayoutSize()`, between `BeginNode` and `EndNode`, sets the node's canvas-unit size in place of the measured size of its ImGui content (`doc/editor/graph_editor.md` "Node layout").
- `erhe::imgui`: `Texel_transfer` and `Draw_texture_parameters::texel_transfer`: an image whose stored values are sRGB-encoded in a format without sRGB decode is decoded in the ImGui shader (`doc/erhe/imgui.md` "Public API"); `Erhe_ImTextureID::texel_transfer` carries it.
- `erhe::frame_pacing`: `Frame_pacing_observer::request_frame_rate_cap()`, `get_frame_rate_cap()` and `get_frame_rate_cap_vsyncs()` (`doc/erhe/frame_pacing.md` "Key types").
- `erhe::frame_pacing`: `Frame_pacer::set_frame_rate_cap()` and `get_frame_rate_cap_vsyncs()`, an application frame rate cap whose release returns to the cadence held before it (`doc/frame_pacing/behavior.md` scenario 9b).
- `erhe::frame_pacing`: `Frame_time_record::event_wait_begin` / `event_wait_end`, the application's timed wait for window events, subtracted in `cpu_service_time()` and counted in `release_wait_time()` (`doc/frame_pacing/inputs.md` section 3.2).
- `erhe::property`: the expression functions `rnd(a, b, s)` and `rndi(a, b, s)`, Material Maker's `param_rnd` / `param_rndi` in 32-bit float (`doc/erhe/property.md` "Expression").
- `erhe::property`: `Expression_source`, `Dependency_object::resolve_expression_source()` (the property a reference names on the
  resolved object) and `Dependency_object::resolve_expressions()`; `Expression::is_evaluating()` (`doc/erhe/property.md` "Expression").
- `erhe::imgui`: `recorded_text()` draws a text line and records it as an item labelled by its text for `get_imgui_items` (`doc/erhe/imgui.md` "Item recorder"); `Imgui_item_recorder::on_text_add()` and `Item_record::has_clip_test` carry the line's clip test result.
- `erhe::usd`: `Usd_node_graph::descriptors` and `Usd_save_node_graph::descriptors`, written as `erhe:graph:descriptors` on the NodeGraph prim (`doc/editor/texture_graph.md` "Embedded descriptors").
- `erhe::usd`: `Usd_node_graph::groups` and `Usd_save_node_graph::groups`, written as `erhe:graph:groups` on the NodeGraph prim (`doc/editor/texture_graph.md` "Embedded groups").
- `erhe::usd`: `Usd_node_graph::time` and `Usd_save_node_graph::time`, written as `erhe:graph:time` on the NodeGraph prim when not 0 (`doc/editor/texture_graph.md` "Graph time").
- `erhe::texgen`: `Compose_options::time`, `c_time_uniform_name` and `Shader_code::reads_time()`: `$time` reads the float uniform `elapsed_time`, which a composition reading it registers (`doc/erhe/texgen.md`).
- `erhe::sdf`: `Sdf_glsl_emit_options` (name suffix, slot array) for `Sdf_glsl_emitter::emit()`; `Sdf_glsl_program::library_functions` and `function_source`;
  `Sdf_glsl_array_parameter::slot_array`. The library functions `rotate`, `sd_box`, `circle_repeat_transform_2d` and `sdNgon` are renamed with the prefix `sdf3d_` (`doc/erhe/sdf.md`).
- `erhe::texgen`: ports that grow: `Node_descriptor::is_generic()`, `max_generic_arity`, `Generic_range` (`map_slot()`), `Generic_layout`, `get_generic_layout()`, `expand_generic()` and `expand_generic_code()` (`doc/erhe/texgen.md` "Ports that grow").
- `erhe::texgen`: `Uniform_kind::vec4_array_uniform`, `Uniform::array_value`, `Vec4_array_uniform`, `Compose_node::set_vec4_array_uniform()` / `get_vec4_array_uniforms()` (`doc/erhe/texgen.md`).
- `erhe::texgen`: `Node_descriptor::input_needs_sampler_source()` and `references_input_member()` (`doc/erhe/texgen.md`).
- `erhe::texgen`: `$in.texture` and `$in.size` for an input linked to a sampler source (`doc/erhe/texgen.md`).
- `erhe::texgen`: the controlled variation: helpers and instance functions take `vec4 _controlled_variation_`; `$?1` - `$?4`; `$in.variation(coord, seed, controlled)`.
  The sampler-source `Compose_node` constructor refuses an `sdf2d` or `fill` type.
- `erhe::texgen`: `Parameter_kind::polygon_parameter`, `splines_parameter` and `lattice_parameter`; `Point_2d`, `Spline_point`;
  `Compose_node::set_polygon()`, `set_splines()` and `set_lattice()`; the point lists on `Parameter_descriptor` and `Parameter_value`.
- `erhe::texgen`: `Value_type::sdf2d` and `Value_type::fill`; `value_type_slot()`, `is_link_compatible()`,
  `preview_function_glsl()` and `to_preview()`; `assemble_fragment()` writes an `sdf2d` / `fill` sink through its preview.
- `erhe::texgen`: `Node_descriptor::instance` (per-node GLSL definitions emitted once per composition after the input helpers).
- `erhe::texgen`: `Global_chunk` and `Node_descriptor::includes` (shared GLSL chunks emitted before the node's `global`).
- `erhe::graphics`: `Shader_error_capture`: while one is alive, the shader errors its thread reports to the device are
  collected in it instead of reaching the shader error callback (`doc/erhe/graphics.md` "Shader errors").
- `erhe::graphics`: `Render_pass_format` and `make_render_pass_format()`; `Front_face_flip`;
  `Render_pipeline_create_info::set_format()` (`doc/erhe/graphics.md`).
- `erhe::graphics`: `Base_render_pipeline::find_pipeline_for()` (no creation) and the `Render_pass_format` overload of
  `get_pipeline_for()`, callable from any thread (`doc/erhe/graphics.md`).
- `erhe::graphics`: `resolve_glsl_include()`; `Glsl_file_loader` resolves includes exactly as `Glsl_includer` does
  (`doc/erhe/graphics.md` "Shader includes").
- `erhe::sdf`: `Sdf_glsl_emitter::find_library_function()`.
- `erhe::scene_renderer`: `Shader_bool::VARIANT_SDF_RAYMARCH`; `Color_pass_environment`, `make_environment_key()`,
  `make_sdf_raymarch_key()`; `Sdf_raymarch_interface` and `Program_interface::sdf_raymarch_interface`;
  `sdf_draw_buffer_binding_point` (3), `sdf_parameters_buffer_binding_point` (8), `sdf_buffer_binding_point` (5);
  `Program_interface::make_prototype()` uses the caller's `create_info.shaders` when not empty
  (`doc/erhe/shader_variants.md` "SDF raymarch").
- `erhe::scene_renderer`: `IShadow_extra_casters`, `Shadow_extra_caster_pass`, `Shadow_extra_caster_map`,
  `Shadow_extra_caster_result` and `Shadow_renderer::Render_parameters::extra_casters`: shadow casters outside the
  shadow draw lists, fitted to and drawn into the depth technique's 2D layers and point cube faces
  (`doc/erhe/shadows.md` "Extra shadow casters").
- `erhe::scene_renderer`: `make_sdf_raymarch_caster_key()`; `Sdf_draw_offsets::caster_mode`
  (`sdf_draw.caster_mode`); `Shadow_extra_caster_pass::clip_from_world` is set for cube faces
  (`doc/erhe/shader_variants.md` "SDF raymarch").
- `erhe::scene_renderer`: `Sdf_draw_values` and `write_sdf_draw()` fill one `sdf_draw` record
  (`doc/erhe/shader_variants.md` "SDF raymarch").
- `erhe::scene_renderer`: `Sdf_draw_values::caster_depth_clamp`; `write_sdf_draw()` writes the `caster_mode` member
  of `sdf_draw`.
- `erhe::scene_renderer`: `make_sdf_raymarch_id_key()`; `Sdf_draw_offsets::id` and `Sdf_draw_values::id`
  (`sdf_draw.id`); `Primitive_buffer::Id_range::Kind`, `Id_range::kind` and `Id_range::lock_item()`: a range of
  `Kind::item` names an application's item, and `lock_mesh()` returns null for it
  (`doc/erhe/shader_variants.md` "SDF raymarch").
- `erhe::sdf`: descriptor `sdf3d_color` (group "Material id", int parameter `id` 0..7) sets the material id of its
  input and passes distance and bounds through (`doc/erhe/sdf.md`).
- `erhe::voxel`: `Grid_function` has a GLSL form (a NanoVDB grid leaf through `erhe_pnanovdb.glsl`), a
  `(grid, Nanovdb_value_type)` constructor and `get_value_type()` (`doc/erhe/voxel.md` "Grid function").
- `erhe::graphics`: `Glsl_file_loader::process_string_includes()`; `Shader_stages_create_info::final_source()`
  resolves the `#include "..."` lines of a string source (`doc/erhe/graphics.md` "Shader includes").
- `res/shaders/erhe_pnanovdb.glsl`: `erhe_pnanovdb_sample()`, a NanoVDB grid sampler equal to
  `erhe::voxel::Grid::sample` (`doc/erhe/voxel.md` "NanoVDB").
- `erhe::sdf`: `Sdf_glsl_buffer_data`, `make_sdf_glsl_buffer_data()`, `Sdf_glsl_emitter::add_buffer_data()`, and
  `buffer_entries`, `buffer_word_count`, `buffer_key`, `over_buffer_capacity` on `Sdf_glsl_program` (`doc/erhe/sdf.md`
  "GLSL emitter").
- `erhe::voxel`: `Grid::to_nanovdb(Nanovdb_value_type)` returns the grid as a NanoVDB buffer in whole 32-bit words;
  enum `Nanovdb_value_type` (`float32`, `half16`, `fp8`, `fp16`) (`doc/erhe/voxel.md` "NanoVDB").
- `erhe::voxel`: `initialize_logging()` and `log_openvdb` (category `erhe.voxel.openvdb`); OpenVDB log output goes
  to erhe logging instead of `std::cerr` (`doc/erhe/voxel.md` "Logging").
- `erhe::sdf`: `clamp_distance_min()` and `clamp_distance_shrunk()` (the trusted band of a tree node from its
  children, `doc/erhe/sdf.md` "Trusted band").
- `erhe::sdf`: `sdf_hash.hpp` - `sdf_hash()` and `sdf_hash_float()` (pcg4d lattice hash shared by the C++ and GLSL
  forms) and its GLSL form `c_sdf_hash_glsl` (`c_sdf_hash_glsl_name`).
- `erhe::sdf`: the 22 phase 5 descriptors of `sdf_primitives.cpp` (14), `sdf_operations.cpp` (5) and
  `sdf_repeat.cpp` (3), listed with what each computes in `doc/erhe/sdf.md` "Descriptors".
- `erhe::sdf`: descriptor `sdf2d_from_curve` (the exact signed distance to a closed polyline, `sdf_from_curve.cpp`) and
  `sdf_polyline_max_points` (64) (`doc/erhe/sdf.md` "2D profiles").
- `erhe::sdf`: `Sdf_sample_set::input_dimension` and `make_sdf_test_inputs()` (test children of the any-dimension
  inputs); descriptors `sdf2d_circle`, `sdf2d_box`, `sdf2d_ngon`, `sdf3d_revolution`, `sdf3d_extrusion`;
  `sdf3d_boolean`, `sdf3d_smoothboolean`, `sdf3d_translate` and `sdf3d_rounded` accept 2D or 3D inputs (`doc/erhe/sdf.md` "2D
  profiles").
- `erhe::voxel`: `Grid_function` (`grid_function.hpp`) wraps a `std::shared_ptr<const Grid>` as an
  `erhe::sdf::Sdf_function`; the batch `Grid::sample()` uses an unregistered accessor and is safe from several threads
  (`doc/erhe/voxel.md` "Grid function").
- `erhe::sdf`: `Sdf_function::get_clamp_distance()` (infinity unless `evaluate()` clamps);
  `Sdf_glsl_emitter::set_unsupported()` and `Sdf_glsl_program::unsupported` for a tree with no GLSL form
  (`doc/erhe/sdf.md` "GLSL emitter").
- `erhe::sdf`: `Sdf_function::get_lipschitz()` takes one radius per center (`std::span<const float> radii`);
  `Sdf_parameter_type::polyline_type` (`polyline_value`, `get_polyline()`), `make_bool_parameter()`,
  `make_polyline_parameter()`; `Sdf_glsl_emitter::add_vec4_array_parameter()` and `Sdf_glsl_array_parameter`
  (`doc/erhe/sdf.md`).
- `erhe::sdf`: `Sdf_glsl_emitter` composes the GLSL form of a function tree into an `Sdf_glsl_program` (source with
  `vec2 sdf_map(vec3 p)`, `source_hash`, the `parameter_slots` of the 256-`vec4` parameter block, `over_capacity`);
  `sdf_glsl_hash()`; `emit_glsl` of the nine exemplars (`doc/erhe/sdf.md` "GLSL emitter").
- `erhe::sdf` (new library): `Sdf_function` (batch `evaluate`, regional `get_lipschitz`, `get_bounds`, `is_exact`,
  `get_dimension`, `emit_glsl`), `Sdf_scratch`, the bounds helpers, the descriptor table `Sdf_function_descriptor`
  (`get_sdf_function_descriptors()`, `find_sdf_function_descriptor()`, `Sdf_parameter_values`, `make_sdf_test_input()`)
  with `sdf3d_sphere`, `sdf3d_box`, `sdf3d_torus`, `sdf3d_boolean`, `sdf3d_smoothboolean`, `sdf3d_translate`,
  `sdf3d_rotate`, `sdf3d_scale` and `twist` (`doc/erhe/sdf.md`).
- `erhe::voxel`: `Grid::from_function()` rasterizes an `erhe::sdf::Sdf_function` over a box into a level set and
  returns `Function_rasterize_result` (grid, `clipped`, `Function_rasterize_statistics`);
  batch `Grid::sample(positions, distances)` (`doc/erhe/voxel.md` "Rasterizing a function").
- `erhe::renderer`: `Debug_renderer_config::write_depth` - the bucket's visible pass writes depth
  (`doc/erhe/renderer.md` "Notes").
- `erhe::window`: `Window_configuration::prefer_high_dynamic_range` - the OpenGL SDL window requests a float (scRGB)
  framebuffer when it is set and the primary display has HDR on, else 8-bit sRGB capable.
- `erhe::window`: `Window_configuration::hdr_reference_white_nits` and `Context_window::set_hdr_reference_white_nits()`
  set the SDR white level reported while HDR is enabled (0 follows the OS); `Window_hdr_state::os_sdr_white_level`
  keeps the OS value (`doc/erhe/window.md` "HDR state").
- `erhe::window`: `Window_hdr_state::hdr_potential_headroom` (the largest headroom the display reaches; on macOS the
  screen's potential EDR headroom, which also decides `hdr_enabled`) and `white_level_is_absolute` (false on macOS,
  where the reference white does not apply).
- `erhe::renderer`: `Text_renderer::render()` takes a `color_scale` that multiplies the 8-bit text colors, so text
  reaches SDR white on an scRGB swapchain (`doc/erhe/renderer.md`).
- `erhe::window`: `Context_window::get_hdr_state()` returns `Window_hdr_state` (HDR enabled, SDR white level, HDR
  headroom of the window's display); `register_hdr_state_changed_callback()` is called from `poll_events()` when it
  changes. `Display_info::hdr_enabled`. After window creation `Window_configuration::color_bit_depth` is the
  effective depth on OpenGL (8 with GLFW) and the requested depth on the other backends (`doc/erhe/window.md` "HDR
  state").
- `erhe::graphics`: `Surface_color_space`, `Surface::get_color_space()`, `Output_transfer` (with `pq` for HDR10),
  `Device::get_surface_output_transfer()` and `Device::get_surface_color_format()`;
  `Surface_create_info::shader_output_transfer` makes `_UNORM` sRGB, scRGB and HDR10 swapchain pairs candidates. The
  Vulkan surface selects an HDR pair when `prefer_high_dynamic_range` is set, `Surface::request_dynamic_range()` with
  `Dynamic_range` switches it at run time, and HDR swapchains get `VK_EXT_hdr_metadata`. The Metal layer uses EDR
  (`RGBA16Float`, extended linear sRGB) when HDR is preferred. The OpenGL swapchain reports the default
  framebuffer the driver created (a float one as `format_16_vec4_float` / scRGB, a 10-bit one as
  `format_packed1010102_vec4_unorm`); Vulkan and OpenGL screenshot readback converts 10-bit, scRGB and HDR10 swapchains
  to sRGB, Metal readback the EDR layer; the shared pixel conversions are in `erhe_graphics/readback_conversion.hpp`
  (`doc/erhe/graphics.md` "Surface output transfer").
- `erhe::dataformat`: `Format::format_packed1010102_vec4_bgra_unorm` (blue in the low bits;
  `VK_FORMAT_A2R10G10B10_UNORM_PACK32`, `MTLPixelFormatBGR10A2Unorm`), appended after the depth formats.
- `erhe::imgui`: `Imgui_output_transfer` (`scale`, `transfer`) and `make_imgui_output_transfer()`, the new last
  parameter of `Imgui_renderer::render_draw_data()`; `Window_imgui_host` passes the swapchain's transfer and
  recreates its render pass when the swapchain format changes (`doc/erhe/imgui.md` "Output transfer").
- `erhe::graphics`: `Device_info::workaround_no_swapchain_present_scaling` - set for the NVIDIA Vulkan driver on Linux,
  where a present on a scaled swapchain after a window resize fails; swapchains are then created without present
  scaling (`doc/erhe/shader_workarounds.md`).
- `erhe::commands`: `Commands::set_input_focus_host()` / `get_input_focus_host()` - while a host is set, input
  events reach only the commands of that host; at each change the commands that lose the input get the releases of
  held keys on their both-edge key bindings and their Ready or running mouse gesture ends. `Command::is_focus_only()`
  - a command that takes input only while its host holds the focus; its bindings do not conflict with other hosts'
  (`doc/erhe/commands.md`).
- `erhe::physics`: a character's bodies (`doc/erhe/physics.md` "Characters") - `ICharacter::get_body()`, the
  kinematic capsule that follows the character and that sensors and scene queries see, and `get_touch_sensor()`, the
  sensor of `Character_create_info::touch_sensor_margin`; `Character_bodies`, `Character_body_role`,
  `Character_pair_side` and `do_character_bodies_interact()` (`character_bodies.hpp`);
  `IRigid_body_create_info::character` and `character_role`; `Trigger_event::sensor_character` and
  `other_character`; `Scene_query_filter::characters` with `Query_characters`. The Jolt backend's object layers
  `CHARACTER` and `CHARACTER_MOVER` and `Jolt_world::OnContactValidate()`; `Box3d_world::get_query_body()` takes a
  `Query_characters`.
- `erhe::physics`: `ICharacter::find_walkable_floor()`, the normal of the walkable floor under a character, also over a
  stair nosing (`doc/erhe/physics.md` "Characters").
- `erhe::physics`: characters (`doc/erhe/physics.md` "Characters") - `ICharacter` (with
  `get_achieved_velocity()` and `set_collision_filter()`), `Character_create_info`, `Character_ground_state` with
  `c_str()`, `IWorld::create_character()`; the Jolt backend's `Jolt_character` on `JPH::CharacterVirtual`, the
  Box3D backend's `Box3d_character` on Box3D's mover queries, and `Non_colliding_character` for the null backend.
  Both simulating backends push dynamic bodies with at most `max_push_force * dt` per body and update
  (`get_character_push_impulse()`, `Character_push_contact`, `Character_push_budget`).
- `erhe::physics`: scene queries (`doc/erhe/physics.md` "Scene queries") - `IWorld::cast_ray()`,
  `IWorld::cast_shape()`, `Scene_query_filter`, `Scene_query_hit`; the Jolt backend's `Jolt_query_body_filter`,
  `Jolt_world::make_query_collision_group()` and `get_temp_allocator()`; the Box3D backend's casts on
  `b3World_CastRay()` / `b3World_CastShape()`, with `Box3d_world::get_query_body()`, `get_query_filter()`,
  `Box3d_cast_proxy` and `Box3d_collision_shape::append_cast_proxies()`.

- `erhe::window`: `Context_window::set_mouse_wheel_direction()` with `Mouse_wheel_direction` (`normal`, `inverted`)
  negates device wheel steps; on macOS a Shift + vertical wheel step, which the system delivers as a horizontal
  scroll, is an input event with the step in `y`.

- `erhe::scene_renderer`: the depth pull (`doc/erhe/scene_renderer.md` "Depth pull") - `Base_render_parameters::depth_pull`,
  the camera block field `depth_pull` (`Camera_struct::depth_pull`) and the trailing `depth_pull` argument of
  `Camera_buffer::update()` and `update_views()`; `Content_wide_line_record::depth_pull`, the `depth_pull` argument of
  `Content_wide_line_renderer::prepare_mesh()` and `add_mesh()` (after `line_width`), the content wide-line view
  block's `depth_pull` and camera entry's `view_depth_near` (`Content_wide_line_view_offsets`); `erhe_depth_pull.glsl`.

- `erhe::primitive`: a material's macro variation (`doc/erhe/primitive.md` "Layer materials") - `Macro_variation_mode`
  (`off`, `on`), `Macro_variation` with `operator==`, `Material::set_macro_variation()` and `get_macro_variation()`.
- `erhe::scene_renderer`: `Shader_bool::USE_MACRO_VARIATION`; the material record fields `macro_strength`,
  `macro_color_scale_0` and `macro_color_scale_1` (`doc/erhe/scene_renderer.md` "Macro variation of a material
  record"); a 32-bit record is 496 bytes, a half record 304.

- `erhe::primitive`: a layered material's wetness (`doc/erhe/primitive.md` "Layer materials") - `Layer_wetness_source`
  (`none`, `vertex_alpha`), `Layer_wetness` with `operator==`, `Material::set_layer_wetness()` and
  `get_layer_wetness()`.
- `erhe::scene_renderer`: `Shader_bool::USE_LAYER_WETNESS`; the material record fields `wet_roughness` and
  `wet_darkening` (`Material_struct`, `Material_record_inputs`; `doc/erhe/scene_renderer.md` "Wetness of a material
  record").
- `erhe::terrain`: under surface weights `build_chunk_mesh()` writes each sample's wetness / 255 as the vertex color
  alpha (`doc/erhe/terrain.md` "Chunk meshes").

- `erhe::terrain`: the height before a stroke (`doc/erhe/terrain.md` "Brush dabs") - `Tile_record::find_before()` and
  `get_before_height()`.
- `erhe::asset_store`: `Item_kind::terrain_color` (15), the color layer of one terrain region
  (`doc/erhe/asset_store.md`).
- `erhe::terrain`: `build_chunk_mesh()` multiplies each vertex color by its sample's tint, with and without
  surface weights (`doc/erhe/terrain.md` "Chunk meshes"); `Chunk_mesh_buffers::color_samples` (scratch).
- `erhe::terrain`: the color layer, a tint and a wetness per sample (`doc/erhe/terrain.md` "Color layer", "Color
  byte form") - `Color_sample`; `Region::get_color()`, `get_color_sample()`, `set_color_sample()` and
  `is_color_neutral()`; `Terrain_data::find_color_sample()`, `set_color_sample()`, `gather_color()`, `read_color()`,
  `write_color()` and `hash_color()`; `Color_layer` and `Color_stroke_record`; `Color_operation` (`tint`, `wet`, `dry`)
  with `is_valid_color_operation()` and `c_str()`, `Color_dab`, `Color_dab_scratch`, `is_valid_color_dab()`,
  `move_tint()` and `apply_color_dab()` (`terrain_color.hpp`); `color_bytes_magic`, `color_bytes_version`,
  `color_bytes_header_size`, `Color_read_result` with `c_str()`, `get_color_byte_size()`, `write_color_bytes()` and
  `read_color_bytes()`. `make_resampled_terrain()` carries the layer.
- `erhe::terrain`: the walkability class of the chunk vertices (`doc/erhe/terrain.md` "Chunk meshes", "Navigation
  triangles") - `Chunk_walkability` (`none`, `emit`), `Chunk_build_settings::walkability` and
  `walkability_parameters`, `Chunk_mesh_buffers::walkability` and `walkability_scratch`; `get_walkability_reach()`,
  `get_walkability_overlay()` and a `compute_walkability_field()` overload over a sample rectangle.
- `erhe::dataformat`: `custom_attribute_terrain_walkability` (11).
- `erhe::scene_renderer`: `Shader_debug::terrain_walkability` (43, "Terrain Walkability"); the layer weight vertex
  formats hold `custom_attribute_terrain_walkability` after the two weight attributes, 12 bytes per vertex
  (`doc/erhe/shader_variants.md` "Terrain walkability", `doc/erhe/mesh_memory.md` "Layer weight vertex format").
- `erhe::asset_store`: `Item_kind::terrain_walkability` (14), the walkability layer of one terrain region
  (`doc/erhe/asset_store.md`).
- `erhe::terrain`: the walkability layer and navigation triangles (`doc/erhe/terrain.md` "Walkability layer",
  "Navigation triangles", "Walkability byte form") - `Walkability` with `is_valid_walkability()` and `c_str()`;
  `Region::get_walkability()`, `get_walkability_sample()`, `set_walkability_sample()` and
  `is_walkability_automatic()`; `Terrain_data::find_walkability_sample()`, `set_walkability_sample()`,
  `gather_walkability()`, `read_walkability()`, `write_walkability()` and `hash_walkability()`; `Walkability_layer`
  and `Walkability_stroke_record`; `Walkability_dab`, `Walkability_dab_scratch`, `is_valid_walkability_dab()` and
  `apply_walkability_dab()`; `Walkability_parameters`, `max_walkability_smoothing_samples`,
  `is_valid_walkability_parameters()`, `get_walkability_score()`, `Walkability_field`, `Walkability_scratch` and
  `compute_walkability_field()`; `Walkability_area` with `c_str()`, `Navigation_triangles` and
  `make_navigation_triangles()` (`terrain_walkability.hpp`); `write_walkability_bytes()`,
  `read_walkability_bytes()`, `get_walkability_byte_size()` and `Walkability_read_result` (`region_bytes.hpp`). A
  resample carries the layer.
- `erhe::scene_renderer`: `Shader_bool::USE_LAYER_WEIGHT_STREAM` - the layer weight vertex format is a shader key
  axis, kept by the shadow key (`doc/erhe/shader_variants.md`).
- `erhe::terrain`: smudge carries a patch of samples (`doc/erhe/terrain.md` "Smudge") - `Smudge_patch<Value>`,
  `Height_smudge_patch`, `Surface_smudge_patch`, `Smudge_patch_anchor` (`sample_grid`, `brush_center`) with
  `is_valid_smudge_patch_anchor()`, `Smudge_patch_frame` and `get_smudge_patch_frame()`, `Smudge_taps`,
  `get_pickup_taps()` and `get_push_taps()`, `apply_smudge_dab()` and `apply_surface_smudge_dab()`,
  `Brush_dab::patch_anchor` and `Surface_dab::patch_anchor`.
- `erhe::terrain`: brush shapes (`doc/erhe/terrain.md` "Brush dabs") - `Brush_shape` (`sphere`, the default, and
  `circle`, the former horizontal weight), `Brush_dab::shape` and `center_height`, `Surface_dab::shape` and
  `center_height`, `get_shape_weight()` and `is_valid_brush_shape()`; `is_valid_brush_dab()` and
  `is_valid_surface_dab()` also require a valid shape and a finite centre height.
- `erhe::terrain`: smudge brushes (`doc/erhe/terrain.md` "Brush dabs", "Surface map") - `Brush_operation::smudge`
  (pushes toward `Brush_dab::reference_height`, the carried height), `Surface_operation::smooth` and `smudge`,
  `Surface_dab::set_entries` and `smudge_weights`, `Surface_dab_scratch::weights`, `smudge_push_rate`,
  `get_smudge_pickup_share()`, `update_smudge_height()`, `update_smudge_weights()` and `encode_surface_weights()`.
- `erhe::terrain`: the method and the figures of generated texture coordinates (`doc/erhe/terrain.md` "Texture
  displacements") - `Texture_map_method` with `c_str()` and `parse_texture_map_method()`, `Texture_map_anisotropy`,
  `Texture_map_figures`, the `Texture_map_record` fields `method`, `anisotropy` and `planar`
  (`terrain_data.hpp`); `make_texture_map_record()` (`terrain_texture_map.hpp`); `make_terrain_density()` of a
  `Height_grid` (`terrain_density.hpp`).
- `erhe::scene_renderer`: `Shader_debug::terrain_height_map` (40), `terrain_layer_weights` (41) and
  `terrain_layer_blend_weights` (42): the shared height map of a layered material, and one color per layer mixed
  by the interpolated and by the height blended weights (`doc/erhe/shader_variants.md` "Terrain layer debug modes").
- `erhe::terrain`: the isotropic texture map (`doc/erhe/terrain.md` "Isotropic map") - `Height_grid`,
  `is_valid_height_grid()` and `make_height_grid()` (`height_grid.hpp`); `Curvature_parameters`,
  `is_valid_curvature_parameters()`, `Curvature_field`, `compute_curvature()` and `get_flatness()`
  (`terrain_curvature.hpp`); `Isotropic_map_parameters`, `is_valid_isotropic_map_parameters()`, `Texture_map_quality`,
  `Isotropic_level_report`, `Isotropic_map_result`, `solve_isotropic_map()` and `measure_texture_map()`
  (`isotropic_map.hpp`).
- `erhe::primitive`: the texgen mode `Texgen_mode::terrain_uv` (`ERHE_TEXGEN_MODE_TERRAIN_UV`, "Terrain UV"),
  texcoord 0 times `Material::set_terrain_uv_scale()` / `get_terrain_uv_scale()`; `get_identifier(Texgen_mode)` and
  `parse_texgen_mode()`, the snake_case names of the modes (`doc/erhe/primitive.md` "Texgen modes").
- `erhe::scene_renderer`: the material record field `terrain_uv_scale` (`Material_struct::terrain_uv_scale`,
  `Material_record_inputs::terrain_uv_scale`, `doc/erhe/scene_renderer.md` "Terrain UV scale of a material record").
- `erhe::terrain`: `Transport_result::relaxed_cells` and `last_resort_used`, `Transport_level_report::relaxed_cells`
  and `relaxation_scale`: a solve keeps every triangle over a floor, so `Area_error::folded_triangle_count` of a
  `solve_area_transport()` result is always 0 (`doc/erhe/terrain.md` "Relaxation").
- `erhe::primitive`: indexed edge lines (`doc/erhe/primitive.md` "Indexed edge lines") - `Indexed_edge`,
  `indexed_edge_no_vertex`, `indexed_edge_byte_size`, `Indexed_edge_range`, `Indexed_edge_lines`,
  `make_indexed_edge_lines()`, `Buffer_info::indexed_edge_line_stream`, `Buffer_mesh::indexed_edge_lines` and
  `Primitive_render_shape::set_indexed_edge_lines()`.
- `erhe::scene_renderer`: indexed edge lines in `Content_wide_line_renderer` (`doc/erhe/scene_renderer.md` "Indexed
  edge lines") - `Content_wide_line_level_edges` / `Content_wide_line_record::position_buffer`, `position_byte_offset`,
  `position_stride`, `Content_wide_line_shader_set::single_view_indexed` / `multiview_indexed`,
  `Content_wide_line_interface::indexed_edge_buffer_block`, `edge_line_position_buffer_block`,
  `indexed_bind_group_layout`, the view block fields `first_edge`, `position_base_word`, `position_stride_words`
  (`Content_wide_line_view_indexed`, a new parameter of `write_view_block()`), `Content_wide_line_level_edges::
  is_indexed()` and `Mesh_memory::vertex_format_indexed_edge_line`.
- `erhe::dataformat`: `custom_attribute_edge_vertices` (10), the attribute of an indexed edge list element.
- `erhe::math`: `layer_coverages()`, `layer_upper_height()`, `layer_height_score_difference()`,
  `layer_height_mask()`, `layer_height_blend()` and `max_layer_height_blend_count`, the blend weights of up to 8
  ordered layers meeting by one shared height (`doc/erhe/math.md` "Layer height blend").
- `erhe::primitive`: the layer height blend switch of a layered material - `Material::layer_height_blend_property`,
  `get_layer_height_blend()`, `set_layer_height_blend()`, `Material_values::layer_height_blend`; the layers meet by
  the layered material's own detail blend slot (`doc/erhe/primitive.md` "Layer materials").
- `erhe::scene_renderer`: `Shader_bool::USE_LAYER_HEIGHT_BLEND`, set for a layered material with the switch on and
  its detail blend slot bound (`doc/erhe/shader_variants.md` "Layer materials").
- `erhe::gltf`: `Gltf_export_arguments::extra_textures`, textures written although no exported material references
  them (one a written material uses is not written again); a parse prepares every image of the file, also one no
  material uses (`doc/erhe/gltf.md` "Texture properties").
- `erhe::terrain`: texture displacements (`doc/erhe/terrain.md` "Texture displacements", "Displacement byte form") -
  `Region_displacements`, `Region::has_texture_displacements()`, `get_texture_displacements()`,
  `get_texture_displacement()`, `set_texture_displacement()`, `Texture_map_freshness`, `Texture_map_record`,
  `Texture_displacement_map`, `Texture_displacements`, `Terrain_data::has_texture_displacements()`,
  `get_texture_map_record()`, `set_texture_map_freshness()`, `swap_texture_displacements()`,
  `find_texture_displacement()`, `gather_texture_displacements()`, `hash_texture_displacements()`,
  `make_texture_displacements()`, `Chunk_mesh_buffers::texture_displacements`, `displacement_bytes_magic`,
  `displacement_bytes_version`, `displacement_bytes_header_size`, `Displacement_read_result`,
  `c_str(Displacement_read_result)`, `get_displacement_byte_size()`, `write_displacement_bytes()` and
  `read_displacement_bytes()`.
- `erhe::asset_store`: `Item_kind::terrain_texcoord` (13), the texture displacements of one terrain region.
- `erhe::terrain`: area transport (`doc/erhe/terrain.md` "Area transport") - `Terrain_density`,
  `make_terrain_density()`, `Transport_iteration`, `c_str(Transport_iteration)`, `Transport_progress`,
  `Transport_parameters`, `Area_error`, `Transport_level_report`, `Transport_result`, `is_valid_density_grid()`,
  `solve_area_transport()`, `measure_area_error()`, `Fourier_transform` and `Cosine_transform`.
- `erhe::terrain`: resampling (`doc/erhe/terrain.md` "Resampling") - `Resample_direction`, `c_str(Resample_direction)`,
  `Resample_problem`, `get_resampled_sample_spacing()`, `get_resampled_region_size()`, `get_resampled_sample_count()`,
  `get_resample_problem()` and `make_resampled_terrain()`.
- `erhe::terrain`: `Chunk_shape`, `is_valid_chunk_shape()`, `Chunk_mesh_buffers::shape`, and the edge lists of a chunk
  shape - `make_chunk_edge_list()`, `Chunk_edge_list`, `Chunk_edge`, `Chunk_edge_range`, `chunk_edge_no_vertex`
  (`doc/erhe/terrain.md` "Chunk meshes").
- `erhe::terrain`: `Surface_entry_mask`, `all_surface_entries` and `Chunk_build_settings::set_entries`: a painted share
  whose base or overlay entry holds no material takes the rule's weights (`doc/erhe/terrain.md` "Surface map").
- `erhe::asset_store`: the item kind `Item_kind::terrain_surface` (12), a terrain region's surface map
  (`doc/erhe/asset_store.md`).
- `erhe::primitive`: layer materials (`doc/erhe/primitive.md` "Layer materials") - `max_layer_material_count`,
  `Layer_materials`, `Material::set_layer_materials()`, `get_layer_materials()`, `has_layer_materials()`; a layer
  list takes part in `operator==` of two materials.
- `erhe::dataformat`: `custom_attribute_layer_weights_low` (8) and `custom_attribute_layer_weights_high` (9).
- `erhe::scene_renderer`: `Shader_bool::USE_LAYER_MATERIALS` (`doc/erhe/shader_variants.md` "Layer materials");
  `Mesh_memory::vertex_format_layer_weights`, `_wireframe`, `_optimized` and
  `make_layer_weights_primitive_buffer_info()`; `Material_set::sync_layer_materials()` and `get_layer_slots()`,
  `Material_slot::layer_use_count` / `layer_slots` / `layer_serial`, `c_no_layer_slots`; the material record fields
  `layer_materials_low` / `layer_materials_high` (`Material_struct`, `Material_record_inputs`)
  (`doc/erhe/scene_renderer.md` "Layer materials in a material set").
- `erhe::asset_store`: `Open_mode::authoring_read_write` (rollback journal, creates an absent file, refuses and keeps
  a file of another format version or one that is not a container, switches a WAL-mode file to the rollback journal
  at open, rolls back a hot journal that `prepared_read_only` fails on) and the item kinds `Item_kind::terrain` (10)
  and `Item_kind::terrain_region` (11) (`doc/erhe/asset_store.md`).
- `erhe::primitive`: `Primitive_shape::make_soup_raytrace()` and `Primitive::make_soup_raytrace()` build the real
  raytrace straight from the triangle soup, whatever the full build policy, without making a Geometry; called before
  the shape is in a mesh, they install nothing on a shape that has a raytrace or a pending one
  (`doc/erhe/primitive.md` "Triangle soup to mesh").
- `erhe::scene_renderer`: `Shader_debug::terrain_checker` (39), a checker of texcoord 0 (one cell per unit after the
  base color texture transform) shaded by V.N without scene lights (`doc/erhe/shader_variants.md` "Terrain checker").
- `erhe::physics`: `IRigid_body::get_world_bounds()` and `IWorld::activate_bodies_in_box()`, which wakes the sleeping
  dynamic bodies overlapping a world box (Jolt, Box3D, null) (`doc/erhe/physics.md` "Public API").
- `erhe::terrain`: the surface map (`doc/erhe/terrain.md` "Surface map") - `Surface_sample`, `surface_entry_count`,
  `surface_flag_painted`, `Region::get_surface()` / `get_surface_sample()` / `set_surface_sample()` /
  `is_surface_unpainted()`, `Terrain_data::find_surface_sample()` (const), `gather_surface()`, `read_surface()`,
  `write_surface()`, `hash_surface()`, `locate_quad()` / `Quad_location`; `Surface_dab` / `Surface_operation`,
  `Surface_dab_scratch`, `is_valid_surface_dab()`, `apply_surface_dab()`, `spray_surface_sample()`,
  `get_spray_start_sample()`, `get_spray_dither()`, `get_spray_units()`, `is_canonical_surface_sample()`,
  `Terrain_data::set_surface_sample()`,
  `get_dab_sample_rectangle()`, `is_valid_dab_shape()`; `Tile_record<Layer>` with `Height_layer` and `Surface_layer`,
  `Stroke_record` now its height alias and `Surface_stroke_record`; `Surface_rule`, `is_valid_surface_rule()`,
  `Ramp_factors`, `get_ramp_factors()`, `get_rule_weights()`, `get_surface_weights()`, `get_surface_weights_at()`,
  `quantize_surface_weights()`, `Surface_weights`, `Surface_weight_bytes`, `get_surface_dirty_chunk_rectangle()`;
  `Chunk_surface_weights`, `Chunk_build_settings::surface_weights` / `surface_rule`,
  `Chunk_mesh_buffers::surface_weights_low` / `surface_weights_high`; `write_surface_bytes()`,
  `read_surface_bytes()`, `Surface_read_result`, `get_surface_byte_size()`.
- `erhe::terrain`: `intersect_ray()`, `Ray_hit`, `Ray_face` and `c_str(Ray_face)`, the nearest hit of a ray on the
  level 0 surface by a grid walk over the allocated regions (`doc/erhe/terrain.md` "Public API").
- `erhe::terrain`: `Chunk_mesh_buffers::texcoords`, the region UV of each chunk vertex (`doc/erhe/terrain.md` "Chunk
  meshes").
- `erhe::terrain`: new library (`doc/erhe/terrain.md`) - `Terrain_data`, `Region`, `Region_map`, `Sample_rectangle`,
  `floor_div()`, `make_sample_normal()`, `Terrain_data::get_overlapping_regions()`, `Region_fill` / `Fill_kind` /
  `Noise_parameters`, `is_valid_noise_parameters()`, `fill_region()`, `sample_noise()`, `Brush_dab` / `Brush_operation`,
  `get_brush_weight()`, `max_dab_radius_samples`, `get_max_dab_radius()`, `is_valid_brush_dab()`, `Dab_scratch`, `apply_dab()`, `Stroke_record`,
  `Chunk_mesh_buffers` / `Chunk_level` / `Chunk_build_settings`, `build_chunk_mesh()`, `chunk_has_quads()`,
  `get_dirty_chunk_rectangle()`, `get_terrain_color()`, `write_region_bytes()`, `read_region_bytes()` /
  `Region_read_result`, `initialize_logging()`.
- `erhe::scene_renderer`: edge lines and the selection outline of a swaying mesh draw swayed (`doc/erhe/scene_renderer.md`
  "Wind edge lines") - `Content_wide_line_renderer::set_wind_parameters()`, `Content_wide_line_shader_set::single_view_wind`,
  `single_view_wind_stream`, `multiview_wind`, `multiview_wind_stream`, `Content_wide_line_interface::wind_block`,
  `edge_line_wind_buffer_block`, `wind_bind_group_layout`, `wind_stream_bind_group_layout`, `wind_offsets`
  (`Content_wide_line_wind_offsets`), the view block's `wind_base_word`, `wind_stride_words`, `wind_response`,
  `wind_branch`; `Content_wide_line_record` and `Content_wide_line_level_edges` wind fields; `Mesh_memory::
  vertex_format_edge_line_wind`.
- `erhe::primitive`: `Buffer_info::edge_line_wind_stream`, `Buffer_mesh::edge_line_wind_buffer_range` /
  `edge_line_wind_allocation`, `edge_line_wind_byte_size`: the per-endpoint wind data of edge lines.
- `erhe::scene_renderer`: the gust and leaf pattern advection (`doc/erhe/scene_renderer.md` "Advection") -
  `Wind_advection`, `advance_wind_advection()`, `set_wind_advection_phases()`, `get_leaf_wave_weight()`,
  `c_wind_leaf_wave_vectors`.
- `erhe::scene`: render bounds that follow the configured wind (`doc/erhe/scene_renderer.md` "Wind response") -
  `Wind_bound`, `get_wind_bound_limit()`, `Scene::set_wind_bound()` / `get_wind_bound()`, `Wind_response::level1_offset`
  and `leaf_offset`; `Wind_response::get_max_tip_share()`, `get_max_level1_tip_share()`, `get_max_leaf_deflection()`,
  `get_max_leaf_angle()` and `get_node_padding()` take a `Wind_bound` (`get_node_padding()` also the node's
  `get_wind_axis_factor()`, for sheared node axes), and the padding is the length corrected bend of
  each level with the turn chord of its offset; `Mesh::get_wind_node_padding()` and `get_render_aabb_world()` use the
  scene's bound (no padding outside a scene).
- `erhe::scene_renderer`: `get_wind_bound()` derives the render bounds' `Wind_bound` from `Wind_parameters`.
- `erhe::primitive`: `Wind_branch_offsets` and `compute_wind_branch_offsets()` (the longest branch and the largest
  offsets from the branch axes, as the shader decodes them) in place of `compute_wind_max_branch_length()`.
- `erhe::scene_renderer`: the leaf flutter (`doc/erhe/scene_renderer.md` "Leaf flutter") - `Wind_parameters::wind_leaf_waves`,
  `wind_leaf_amplitudes` (camera block `wind_leaf_waves[4]`, `wind_leaf_amplitudes`), `c_wind_leaf_wave_count`,
  `set_wind_leaf_waves()`, `get_wind_leaf_signals()`, `c_wind_leaf_min_wavelength`, `c_wind_leaf_cross_cycles`,
  `c_wind_leaf_vertical_cycles`, `c_wind_leaf_signal_phases`; the shader defines `ERHE_WIND_LEAF_WAVE_COUNT`,
  `ERHE_WIND_LEAF_MAX_DEFLECTION`, `ERHE_WIND_LEAF_MAX_ANGLE`, `ERHE_WIND_LEAF_TORSION_GAIN`, `ERHE_WIND_LEAF_PHASE_0` - `_2`.
- `erhe::scene`: the leaf flutter bound - `c_wind_leaf_max_deflection`, `c_wind_leaf_max_angle`,
  `c_wind_leaf_torsion_gain`, `Wind_response::get_max_leaf_deflection()`, `get_max_leaf_angle()`; `get_node_padding()`
  adds the flutter before the level 1 motion.
- `erhe::scene_renderer`: the gust field (`doc/erhe/scene_renderer.md` "Gusts") - `Wind_parameters::wind_gust_waves`
  (camera block `wind_gust_waves[3]`), `c_wind_gust_wave_count`, `set_wind_gusts()`, `get_wind_gust_factor()`,
  `c_wind_gust_wavelength_ratios`, `c_wind_gust_angles_deg`, `c_wind_gust_shares`, `c_wind_gust_min_size`,
  `c_wind_gust_max_size`; the shader defines `ERHE_WIND_GUST_WAVE_COUNT`, `ERHE_WIND_LEAN_SHARE`, `ERHE_WIND_SWAY_SHARE`.
- `erhe::scene`: the lean and gust bound (`doc/erhe/scene_renderer.md` "Wind response") - `c_wind_bound_gust_strength`,
  `c_wind_lean_share`, `c_wind_sway_share`; `get_max_tip_share()` and `get_max_level1_tip_share()` are the separately
  saturated lean and sway at the largest gust factor, at both levels.
- `erhe::primitive`: the level 1 resonance in the wind leaf w byte (`doc/erhe/primitive.md` "Wind vertex stream") -
  `c_wind_max_branch_resonance`, `get_wind_branch_resonance()`; `encode_wind_vertex()`
  writes the byte and `decode_wind_leaf()` returns the resonance in Hz as w.
- `erhe::scene`: the level 1 branch bound (`doc/erhe/scene_renderer.md` "Wind response") - `Wind_response::level1_length`,
  `get_max_level1_tip_share()`, `c_wind_level1_max_tip_share`; `get_node_padding()` adds the level 1 motion.
- `erhe::scene_renderer`: the `Shader_bool::USE_WIND_VERTEX_STREAM` key axis and the level 1 branch bend
  (`doc/erhe/scene_renderer.md` "Branch level"); `apply_shader_bool_force_masks()` (a cleared `USE_WIND` clears the
  stream axis); the forward and shadow prewarm lists warm the wind formats; `c_wind_level0_max_resonance_hz` is
  `erhe::primitive::c_wind_max_branch_resonance` (4 Hz, both levels).
- `erhe::primitive`: wind vertex stream encoding (`doc/erhe/primitive.md` "Wind vertex stream"). `wind_vertex_encoding.hpp` -
  `Wind_vertex_bytes`, `compute_wind_extent()` (spans and mesh), `has_wind_attributes()`, `encode_wind_vertex()`,
  `decode_wind_branch_origin()`, `decode_wind_branch_axis()`, `decode_wind_leaf()`; `Buffer_mesh::wind_extent`;
  the primitive builder writes the `custom_attribute_wind_*` attributes, encoded against the mesh's own extent.
- `erhe::geometry`: wind vertex attributes `Mesh_attributes::vertex_wind_branch_origin`, `vertex_wind_branch_axis`,
  `vertex_wind_leaf` (`c_wind_*`, `Attribute_descriptors::s_wind_*`) and the transform modes
  `Transform_mode::mat_mul_vec3_one_keep_float`, `mat_mul_vec3_zero_keep_float`.
- `erhe::dataformat`: `custom_attribute_wind_branch_origin`, `custom_attribute_wind_branch_axis`,
  `custom_attribute_wind_leaf`.
- `erhe::scene`: `Wind_response::level1_c4_share`.
- `erhe::scene_renderer`: the wind vertex format (`doc/erhe/mesh_memory.md` "Wind vertex format") -
  `Mesh_memory::vertex_format_wind`, `vertex_format_wind_wireframe`, `vertex_format_wind_optimized`,
  `make_wind_primitive_buffer_info()`; the primitive record's `wind_branch` (`Primitive_struct::wind_branch`,
  `get_wind_branch_record(mesh, wind_extent)`).
- `erhe::scene_renderer`: spectral wind motion (`doc/erhe/scene_renderer.md` "Wind spectrum").
  `wind_spectrum.hpp` - `Wind_spectrum_samples`, `sample_branch_spectrum()`, `sample_leaf_spectrum()`,
  `get_branch_resonance_hz()`, `get_wind_power()`, `set_wind_spectra()`, `make_wind_time()`, `c_wind_*`
  constants; `camera_buffer.hpp` - `c_wind_level_count`, `Wind_parameters::wind_frequency_ratios`,
  `wind_amplitudes`, `operator==`, `Camera_struct::wind_frequency_ratios`, `wind_amplitudes` (camera block
  fields of the same names).
- `erhe::scene`: `mesh.hpp` - `is_static_shape()`, the static content predicate of the PVS and lightmap
  bakes; `wind_response.hpp` - `c_wind_spectrum_sample_count`.
- `erhe::scene`: wind response of a swaying mesh (`doc/erhe/scene_renderer.md` "Wind response").
  `wind_response.hpp` - `Wind_response`, `c_wind_*` constants; `mesh.hpp` - `Mesh::set_wind_response()`,
  `get_wind_response()`, `get_wind_node_padding()`, `get_primitive_node_aabb()`, `get_render_aabb_world()`.
- `erhe::scene_renderer`: whole-plant sway (`doc/erhe/scene_renderer.md` "Wind response").
  `shader_key.hpp` - `Shader_bool::USE_WIND`, `Vertex_motion`, `get_vertex_motion()`, the `vertex_motion`
  parameter of `Shader_key::derive()`; `primitive_buffer.hpp` - `Primitive_struct::wind_response`,
  `get_wind_record()`; `draw_list.hpp` - `Draw_statistics::wind_casters`.
- `erhe::scene_renderer`: wind of the foliage animation (`doc/erhe/scene_renderer.md` "Wind").
  `camera_buffer.hpp` - `Wind_parameters`, `Camera_struct::wind`, `wind_time` (camera block fields `wind`,
  `wind_time`); `scene_pass_resources.hpp` - `Base_render_parameters::wind_parameters`; `shadow_renderer.hpp` -
  `Shadow_renderer::Render_parameters::wind_parameters`.
- `erhe::scene_renderer`: transparent shadows (`doc/erhe/shadows.md` "Transparent shadows").
  `shadow_caster_class.hpp` - `Shadow_tint`, `Shadow_caster_class`, `get_shadow_caster_class()`;
  `shadow_renderer.hpp` - `Shadow_renderer::Render_parameters::tint_texture`, `tint_depth_texture`,
  `tint_material_serial`, `point_cube_tint_texture`, `point_cube_tint_depth_texture` and
  `Prepare_parameters::shadow_tint`; `light_buffer.hpp` - `Light_projections::shadow_tint_texture`,
  `shadow_tint_depth_texture`, `shadow_cube_tint_texture`, `shadow_cube_tint_depth_texture`,
  `has_shadow_tint()`, `Light_interface::shadow_sampler_tint` and the `c_texture_heap_slot_shadow_tint*`
  bindings; `shader_key.hpp` - `Shader_bool::VARIANT_SHADOW_TINT`, `USE_SHADOW_TINT`; `draw_list.hpp` -
  `Shadow_sub_variant::tint_depth`, `tint_distance`, `tint_cube`, `get_shadow_caster_class(Shadow_sub_variant)`,
  `Shadow_pass_winding`;
  `draw_list_key.hpp` - `Draw_list_key::caster_class`; `draw_list_scene.hpp` -
  `Draw_list_scene::set_shadow_tint()`, `get_shadow_tint()`, `has_shadow_tint_casters()`,
  `Draw_list_scene_create_info::shadow_tint`, `Draw_shadow_parameters::color_blend_attachments` and `winding`,
  `Color_environment::shadow_tint_enabled`; `mesh_memory.hpp` -
  `Blending_mode_policy::shadow_occluder_primitives_only`, `shadow_tint_primitives_only`;
  `render_bucket_snapshot.hpp` - `Prepared_bucket::shadow_caster_class`; `program_interface.hpp` -
  `Program_interface::shadow_tint_fragment_outputs`, `shadow_tint_after_map_fragment_outputs`;
  `forward_renderer.hpp` - `Forward_renderer::Prewarm_parameters::shadow_tint`; the `shadow_tint` argument of
  `Shadow_renderer::prewarm_pipelines()`.
- `erhe::graphics`: `render_pipeline.hpp` - `Color_blend_attachments`,
  `Base_render_pipeline_create_info::color_blend_attachments` (a blend state per color attachment),
  `get_color_blend()`, `has_color_blend_attachments()` and the `color_blend_attachments` argument of
  `Base_render_pipeline::get_pipeline_for()`; `device.hpp` - `Device_info::independent_blend`
  (`doc/erhe/graphics.md`).
- `erhe::graphics`: `reduce_rgba8_image()` takes an optional `Block_compressor*` and encodes the mip
  levels on the GPU with it (`doc/erhe/graphics.md` "Image reduction"); `erhe::gltf`:
  `Gltf_device_options::block_compressor` and `Gltf_image_residency::block_compressor` pass it to the
  decode workers.
- `erhe::gltf`: `Gltf_export_arguments::material_override` with `Gltf_material_override` and
  `Gltf_slot_texture_item` (with a `mipmap_mode` for its sampler) - per material, the channel layout and slot Texture items an export writes in
  place of the material's own (`doc/erhe/gltf.md` "Material overrides"); `ERHE_material` carries
  `metallic_channel`, `roughness_channel` and `occlusion_channel`.
- `erhe::graphics`: `ktx2_container.hpp` - `ktx2_vk_format_bc4_unorm`; `write_ktx2_raw_blocks()` and
  `get_ktx2_raw_block_format()` handle BC4.
- `erhe::graphics`: `Block_encode_format::bc5` and `bc4` - `reduce_rgba8_image()` encodes them with the GPU
  compressor only; `Image_reduction::max_level_count` limits the encoded chain (`doc/erhe/graphics.md`
  "Image reduction").
- `erhe::graphics`: `Texture_normal_encoding::two_component_rg` - a two component normal map with X in R and Y
  in G, whatever the format's channel count.
- `erhe::primitive`: `enums.hpp` - `Bxdf_model::leaf`; `material.hpp` - the leaf BxDF values of
  `Material` and `Material_values` (`back_base_color`, `back_roughness`, `back_reflectance`,
  `diffuse_transmission`, `diffuse_transmission_color`, `thickness`, each with its `*_property`, getter and
  setter) (`doc/erhe/leaf_material.md`).
- `erhe::scene_renderer`: `material_buffer.hpp` - `Material_struct::back_reflectance`,
  `back_base_color_roughness`, `diffuse_transmission`, `thickness` and the matching `Material_record_inputs`
  fields.
- `erhe::codegen`: `serialize_helpers.hpp` - `find_field()` (the key lookup of the generated
  `deserialize()`) and `ERHE_CODEGEN_NOINLINE`, which now marks `find_field()` and every
  `deserialize_field()` overload (`doc/erhe/codegen.md` "Generated deserialize code size").
- `erhe::codegen`: the generator writes `codegen_unity.cpp` into each output directory, and the CMake
  function `erhe_codegen_unity()` compiles a directory's generated units as that one translation unit
  (`doc/erhe/codegen.md` "Unity translation unit").
- `erhe::graph`: `Graph::are_keys_compatible()` - virtual pin-key compatibility test used by
  `connect()`; equal keys by default (`doc/erhe/graph.md`).
- `erhe::primitive`: `material.hpp` - the detail blend values of `Material` and `Material_values`
  (`detail_blend`, `detail_blend_weight_channel`, `detail_blend_height_channel`,
  `detail_blend_height_influence`, `detail_blend_transition_width`, `detail_blend_noise_amount`,
  `detail_blend_noise_scale`, `detail_blend_noise_space`, each with its `*_property`, getter and setter)
  and the sixth texture slot `Material_texture_samplers::detail_blend` with `detail_blend_texture_property`,
  its texgen, UV transform and sampler properties and `get_detail_blend_texture()` /
  `set_detail_blend_texture()`; `enums.hpp` - `Detail_blend_noise_space` (`world`, `node`) with
  `c_detail_blend_noise_space_enum_info`, `c_str()` and `to_uint32()` (`doc/erhe/primitive.md`).
- `erhe::scene_renderer`: `material_buffer.hpp` - `Material_struct::detail_blend_channels`,
  `detail_blend_rotation_scale`, `detail_blend_parameters`, `detail_blend_texture`, `detail_blend_offset`
  and `Material_record_inputs::detail_blend_channels`, `detail_blend_parameters`, `detail_blend_texture`;
  a record is 368 bytes, or 224 in the 16-bit layout (`doc/erhe/scene_renderer.md` "Material records").
- `erhe::scene_renderer`: `shader_key.hpp` - the bool axes `USE_DETAIL_BLEND`, `USE_DETAIL_BLEND_TEXTURE`,
  `USE_DETAIL_BLEND_NOISE`, the int axes `DETAIL_BLEND_TEXGEN_MODE`, `DETAIL_BLEND_NOISE_SPACE` and
  `Shader_debug::detail_blend_weight` (38, "Detail Blend Weight"); `res/shaders/erhe_detail_blend.glsl`
  (`doc/erhe/shader_variants.md` "Detail blend").
- `erhe::math`: `detail_blend.hpp` - `detail_blend()`, the CPU twin of the shader's height blend
  (`doc/erhe/math.md` "Detail blend").
- `erhe::gltf`: `gltf_fastgltf.hpp` - `Gltf_material_texture_slot::detail_blend`; the `ERHE_material`
  extension carries the detail blend values and `detail_blend_texture` (`doc/erhe/primitive.md`).

- `erhe::item`: `item.hpp` - `Item_base::handle_name_change()`, the protected virtual hook `set_name()` calls
  before the name changes; `hierarchy.hpp` - `Hierarchy::is_child_name_index_consistent()` and the counts
  `c_child_name_index_build_count` / `c_child_name_index_drop_count` (`doc/erhe/item.md` "Sibling-unique names").
- `erhe::commands`: `binding_desc.hpp` - `Drag_modifier_match` (`subset`, `exact`) and
  `Binding_desc::drag_modifier_match`, the last argument of `Commands::bind_command_to_mouse_drag()`
  and of the `Mouse_drag_binding` constructor (`mouse_drag_binding.hpp`, default `subset`)
  (`doc/erhe/commands.md` "Binding model").
- `erhe::rendergraph`: `render_target.hpp` - `Render_target::set_clear_color()`: the color attachment's
  clear value; a change rebuilds the target on the next `update()`.
- `erhe::window`: `glfw_window.hpp` - `Context_window::get_window_configuration()` (the SDL and null
  windows already had it).
- `erhe::graphics`: `color_blend_state.hpp` - `Color_blend_state::color_blend_alpha_over`: straight-alpha
  color, destination alpha accumulates coverage (the Dear ImGui backends' blend; `doc/erhe/imgui.md` "Blending").
- `erhe::graphics`: `device.hpp` - `Device_info::workaround_unrolled_runtime_array_index_out_of_bounds`
  (NVIDIA OpenGL; shaders get `#pragma optionNV(unroll none)`; `doc/erhe/shader_workarounds.md`).
- `erhe::graphics`: `glsl_format_source.hpp` - `format_info_log_locations()`: the source lines around
  each location a shader info log reports.
- `erhe::graphics`: `block_compressor.hpp` - `Block_compressor` (`Block_compressor_create_info`,
  `Block_compression_request`, `Block_compression_result`, `Block_compression_effort`,
  `Block_compression_status`, `c_str()`): GPU block compression of a texture level or RGBA8 pixels to
  BC / ASTC block bytes through mango on Vulkan; `is_available()` is false on the other backends
  (`doc/erhe/graphics.md` "GPU block compressor").
- `erhe::scene_renderer`: `pvs_page_streamer.hpp` - `Pvs_page_streamer::get_counts()`
  (`Pvs_page_streamer_counts`: requests queued, the read running, finished reads not taken)
  and `Draw_list_scene::get_pvs_page_streamer_counts()` (`doc/erhe/draw_list_renderer.md` Q6).
- `erhe::raytrace`: `raytrace_executor.hpp` - `start_thread_pool()`: the backend's build
  thread pool is constructed on the calling thread (`doc/erhe/raytrace.md` "Build thread pool").

- `erhe::task`: `executor.hpp` - `Executors` (a foreground and a background executor;
  `get_inherited()` returns the executor of the calling worker's work); `task.hpp` -
  `verify_executor_may_spawn()`: the spawn wrappers abort when a worker of a
  `Worker_priority::lowered` executor spawns onto another executor (`doc/erhe/task.md` "Two executors").
- `erhe::task`: `executor.hpp` - `make_executor()` with `Executor_create_info` and
  `Worker_priority` (`normal`, `lowered`): an executor whose workers are named and run at
  the requested priority; `get_worker_priority_report()` reads back each worker's priority;
  `task_log.hpp` - `initialize_logging()` (`doc/erhe/task.md` "Executors").
- `erhe::codegen`: the enum `value()` option `former_names` - earlier names of a
  value that the generated `from_string()` reads as it; `to_string()` writes the
  current name (`doc/erhe/codegen.md` "Enum Value Options").
- `erhe::scene_renderer`: `mesh_memory.hpp` - `Mesh_memory::begin_draw_prepare()`,
  `end_draw_prepare()` and `get_late_upload_count()`: an interactive upload the
  main thread enqueues between the frame's `flush()` and the end of its draw
  prepare is counted, the first of a frame logged as an error
  (`doc/erhe/mesh_memory.md` "Upload order").
- `erhe::physics`: `irigid_body.hpp` - `IRigid_body::set_collision_shape()`, a body's shape
  replaced in place (broadphase bounds follow; an explicit mass stays, an implicit one is
  re-derived) (`doc/erhe/physics.md`).
- `erhe::physics`: `icollision_shape.hpp` - `ICollision_shape::is_valid_scale()` and
  `make_scale_valid()`, whether the backend represents the shape under a scale exactly
  (`doc/erhe/physics.md`).
- `erhe::commands`: `command.hpp` - `Command::accepts_binding()`, a command's
  refusal of user bindings it cannot serve; `Commands::set_binding_override()`
  fails with its reason (`doc/erhe/commands.md`).
- `erhe::property`: `dependency_property.hpp` - `Property_registry::add_former_name()`
  and `Property<T>::with_former_name()`: a former property name resolves to
  the renamed property (`doc/erhe/property_system.md` D27).
- `erhe::codegen`: the `field()` option `renamed_from` - earlier key names a
  document older than the rename is read with (`doc/erhe/codegen.md` "Field
  Options").
- `erhe::raytrace`: `ray.hpp` - `Hit::t`, the hit's distance along the ray, set
  on every backend for the returned hit and for each candidate a hit filter
  sees (`doc/erhe/raytrace.md` "Hit filters").
- `erhe::raytrace`: `ray.hpp` - `IHit_filter` and `Ray::filter`; `intersect()`
  returns the nearest candidate hit the filter accepts, on every backend
  (`doc/erhe/raytrace.md` "Hit filters").
- `erhe::math`: `curve_path.hpp` - `insert_curve_point()` (splits a span by
  de Casteljau keeping the shape), `make_curve_end_point()` /
  `add_curve_point()` with `Curve_end`, and
  `Curve_path_table::get_nearest_location()` (`doc/erhe/math.md` "Curve
  path").
- `erhe::scene`: `curve.hpp` - the `Curve` prim class (a `Gprim` holding one
  `erhe::math::Curve_path` with its baked table and draw points; `set_path()`,
  `get_path()`, `get_table()`, `get_draw_points()`, `get_revision()`),
  `Curve_change`, `make_default_curve_path()`, `c_str(Curve_point_kind)` and
  `curve_point_kind_from_string()`; `Scene_host::on_curve_changed()` (empty
  default) (`doc/editor/curves.md`).
- `erhe::item`: `Item_type::curve` / `index_curve`, the `Curve` type bit;
  `library_end_index` moves up by one.
- `erhe::gltf`: `gltf_curve.hpp` - `curve_path_to_json()` and
  `curve_path_from_json()`; the exporter writes and the parser reads the
  `ERHE_curve` node extension (`doc/gltf_extensions/ERHE_curve.md`).
- `erhe::math`: `curve_path.hpp` - `Curve_point`, `Curve_point_kind`,
  `Curve_path`, `Curve_closure`, `Curve_handle`, `Curve_span`,
  `Curve_span_shape`, `Curve_path_table`, `Curve_location`, `Curve_sample`,
  `Curve_frame`, the handle and kind helpers, `make_curve_span()`,
  `make_up_frame()`, and the general-degree `bezier_point()`,
  `bezier_unit_tangent()`, `initial_transport_up()` and `transport_up()`:
  3D curves stepped by distance (`doc/erhe/math.md` "Curve path").
- `erhe::physics`: `ICollision_shape::get_penetration_depth()`: the greatest
  penetration depth of two shapes at node-space transforms, nothing when the
  backend cannot collide the pair (`doc/erhe/physics.md` "Key Types");
  `Jolt_collision_shape::get_jolt_shape()` is const.
- `erhe::property`: `Property_ui::group_id` and
  `Property_registry::get_group_id()`: one number per property group name,
  given at registration, for user interface ids that do not hash the name
  (`doc/editor/properties_window.md` "Row ids").
- `erhe::imgui`: `Window_visibility`, `Imgui_window::set_default_visibility()`
  and `Imgui_windows::has_persistent_window_state()`: a window the persisted
  window-state config has no entry for can start hidden.
- `erhe::asset_store`: `Item_kind::navigation_mesh` (10): a scene's navigation
  mesh in the editor asset, kept while the record `navigation.key` names it
  (`doc/editor/navigation.md` "Saving").
- `erhe::primitive`: `mesh_pieces.hpp` - `Mesh_pieces`, `Piece_span`,
  `Piece_partition`, `partition_triangles()`, `order_level_by_pieces()`,
  `validate_mesh_pieces()`; `split_prepared_primitive_pieces()`,
  `Prepared_primitive_export::pieces`, `Prepared_primitive_data::pieces`,
  the `partition` argument of `make_export_lod_chain()`, the `partition` and
  `pieces` arguments of `generate_lod_chain()` and `generate_soup_lod_chain()`,
  `Buffer_mesh_piece`, `Buffer_mesh::pieces` and `apply_mesh_pieces()`: the
  world-space bake splits a primitive's triangles into spatial pieces
  (export setting `world_piece_extent`; the `pieces` member of
  `ERHE_mesh_optimized`), the LOD chain locks the piece borders, and a
  draw-list entry per piece (`Draw_list_entry::piece_index`) culls and
  selects its level by the piece's box (`doc/erhe/primitive.md`
  "Pieces").
- `erhe::scene_renderer`: `Sky_parameters::ortho_sky_color` and
  `Sky_parameters::ortho_ground_color`, written to the camera UBO
  (`Camera_struct`): the colors and checker intensities of the editor's
  orthographic checkerboard canvas
  (`doc/editor/grid.md` "Orthographic canvas").
- `erhe::graphics`: `Mip_filter::lanczos` resamples the levels with LANCIR (avaneev/avir), a Lanczos a = 3 resizer, from a padded copy of the level that carries the per-axis `Mip_edge` (`doc/erhe/graphics.md` "Image reduction").

### Fixed

- `erhe::gltf`: a scene with a skinned Geometry exports, with `JOINTS_n` and `WEIGHTS_n` (`doc/erhe/gltf.md` "Skins on export"); the `.gltf` export failed and the `.glb` had a skin without them. `Gltf_export_document::error` has the reason when the document is not valid.
- `erhe::usd`: the joint indices of a triangle soup are 16 bits wide, as those of a glTF import; a scene with such a mesh did not export as `.gltf` (`doc/erhe/usd.md`).
- `erhe::gltf`: a file whose `ERHE_pvs` or optimized mesh data lacks a member loads without that data; the whole file was refused.
- `erhe::codegen`: a number in a configuration file that is beyond the range of `float` is reported as a wrong value and the field keeps its default; it became infinity, which the next save wrote as null.
- `erhe::geometry`: `Frame_carry` moves the stored `facet_centroid` of the facets a vertex move changes; `get_facets()` gives `Facet_element` (`doc/erhe/geometry.md` "Corner frames").
- `erhe::usd`: `normals` whose count does not fit their interpolation, in one time sample too, are ignored with a warning; they failed the whole stage or left corners without a normal (`doc/erhe/usd.md` "Tangents").
- `erhe::scene`: `Animation_sampler::evaluate()` takes key times that are close to each other for their size, or not finite.
- `erhe::usd`: a mesh with repeated corners in a face, or with points that are not finite, loads without the faces that cannot be shown (`doc/erhe/usd.md`).
- `erhe::scene_renderer`: `Shader_variant_cache` may be used by several threads.
- `erhe::circular_ring_buffer`: `frame_completed()` also takes the entries of earlier frames, and `erhe::graphics` runs a completion handler whose frame completed before it was added; both were kept forever.
- `erhe::graphics`: the image views of a Vulkan texture may be asked for by several threads.
- `erhe::scene`: a node system may lock the scene's host in a callback; `Scene` holds no lock while it calls its systems.
- `erhe::imgui`: a texture reference that changes its answer while a frame is drawn no longer ends the program.
- `erhe::dataformat`: `convert()` reads signed bytes of one and two components, reads one component of scalar formats, and reads sRGB components as unsigned with a linear alpha; a value above 255 for a `uint8` destination is an error.
- `erhe::graphics`: a DDS file shorter than its levels is refused.
- `erhe::primitive`: `mesh_from_triangle_soup()` takes attributes of every component type, and leaves out an attribute that a mesh has no place for.
- `erhe::gltf`, `erhe::usd`: an export fails, and names the mesh, when the released triangle data of a mesh cannot be read back; the mesh was left out of the file.
- `erhe::gltf`: spot light angles are halved on export and doubled on import, as `KHR_lights_punctual` states them from the axis of the cone and `Light` across it; a spot light wider than 90 degrees exports. Spot lights of files written before come in twice as wide.
- `erhe::geometry`: `Geometry::copy_with_transform()`, `transform()` and `bake_transform()` with a reflection give connectivity tables that fit the flipped facets; the tables of the source were kept. `transform()` copies the name and the tables too.

- `erhe::geometry`: `Geometry::merge_with_transform()` transforms the attributes of the merged elements by their `Transform_mode`, and a reflection flips the merged facets and negates the tangent `w`, as `transform_mesh()` does; it transformed the positions alone, so turned parts kept unturned normals and tangents (`doc/erhe/geometry.md`).

- `erhe::geometry`: `Geometry::merge_with_transform()` of a source with an attribute the destination does not have, a custom one, appends it; it aborted.

- `erhe::net`: an invalid packet closes its connection instead of aborting the process, empty messages arrive, receive handlers may disconnect, and failed or replaced sockets are released (`doc/erhe/net.md` "Connection rules").

- `erhe::net`: on Unix, `Socket_option::NonBlocking` makes a socket non-blocking, `ReceiveTimeout` and `SendTimeout` set the timeouts in milliseconds, and `is_socket_good()` accepts every valid descriptor. `Ring_buffer` keeps its state when zero bytes are produced or consumed, and `rotate()` moves the offsets with the content.

- `erhe::raytrace`: Embree intersections include triangle hits at `Ray::t_near`, including hits at the ray origin.

- `erhe::scene`: `Xformable::restore_local_transform()` restores skew while a pose supplies the animated transform components.
- `erhe::property`: a copy or an assignment of a `Dependency_object` takes the authored state: the animated layer stays with the source. An owner that stores an animatable property behind a bridge copies `get_animation_base_value()` of the source into its storage, as `erhe::scene::Xformable` does (`doc/erhe/property_system.md` D10).
- `erhe::geometry`: `compute_mesh_tangents()` gave corner 0 of every triangle and quad the facet center, facet normal and mean texture coordinate instead of its own, and used a facet normal that was not unit length; a facet without texture coordinates of the set now gets no tangent instead of an arbitrary one (`doc/erhe/geometry.md` "Tangents").
- `erhe::geometry`: the subdivided `shapes::make_box(mesh, size, subdivisions, p)` maps every face unmirrored (several faces were mirrored) and upright on the sides, and its tangent frame follows the texcoords (it was an orthonormal basis unrelated to them) (`doc/erhe/geometry.md` "Shape texture coordinates").
- `erhe::geometry`: `compute_mesh_tangents()` (and `process_flag_generate_tangents`, `generate_tangents`) makes the bitangent point at the image's top (`w = +1` on an unmirrored map), glTF's convention and the glTF importer's; it pointed at the image's bottom, inverting a normal map's green channel. The analytic tangent frames of `shapes::make_sphere()`, `make_capsule()` and the cone family follow the same convention (`doc/erhe/geometry.md` "Shape texture coordinates").
- `erhe::geometry`: `transform_mesh()` (and `transform()`, `bake_transform()`, `Geometry::copy_with_transform()`) with a reflection negates the tangent `w` of vertex, corner and facet tangents; it kept `w`, so `cross(N, T) * w` pointed against the bitangent and normal maps bent the wrong way on a mirrored mesh.
- `erhe::geometry`: `shapes::make_capsule()` texture coordinates put an image upright and unmirrored seen from outside (it showed rotated 180 degrees); `shapes::make_conical_frustum()` / `make_cone()` / `make_cylinder()` lateral texture coordinates run so that, stood on +Y by a rotation, the image is upright, and each cap's planar map is unmirrored (one cap was mirrored). Their tangent frames follow the new texcoords (`doc/erhe/geometry.md` "Shape texture coordinates").
- `erhe::geometry`: `shapes::make_sphere()` verifies its slice and stack minimums; one stack made a negative band quad count that wrapped to billions of quads and exhausted memory.
- `erhe::geometry`: `shapes::make_sphere()` texture coordinates put an image upright and unmirrored seen from outside (`v = 0` at the north pole, `u` growing eastward); they showed it rotated 180 degrees. Its tangent frame follows the new texcoords as `compute_mesh_tangents()` makes it (`doc/erhe/geometry.md` "Shape texture coordinates").
- `erhe::property`: an expression reading another property of its own object reports no cycle when its own write reaches
  `Dependency_object::invalidate_dependents()`, and an expression whose references are unresolved reports the unresolved
  reference, not a cycle, after `set_expression()` (`doc/erhe/property.md` "Expression").
- `erhe::graphics`: each `Device` holds a `glslang::InitializeProcess()` reference for its lifetime, so glslang's
  built-in symbol tables live in its process pool instead of the first compiling thread's (`doc/erhe/vulkan_backend.md`).
- `erhe::graphics`: `Base_render_pipeline::get_pipeline_for()` and `find_pipeline_for()` hash the variant key in place;
  a hit copies no create info and allocates nothing (`doc/erhe/graphics.md`).
- `erhe::graphics`: the `Spirv_cache` temporary file name carries the thread as well as the process, so two threads
  storing one key do not collide.
- `erhe::physics`: a character's floor sticking follows the set velocity - it sticks unless the velocity, relative to
  the ground's, has a part out of the floor's normal (a jump), so a character walking along the ground stays on it
  over crests - and no longer lands it on ground too steep to walk with no walkable ground within `max_climb` below,
  so walking off an edge above a steep face falls at g instead of following the face down (both backends; the Jolt
  backend runs the steps of `JPH::CharacterVirtual::ExtendedUpdate()` itself for it; `doc/erhe/physics.md`
  "Characters").
- `erhe::physics`: the Box3D character drops the internal edge contacts of triangle meshes and of the seams where two
  shapes meet, judges slopes by the face normals, removes the move toward steep contacts first, and counts steep
  contacts it cannot slide off as support, as the Jolt character does: it no longer rides over triangle edges, climbs
  a steep mesh ramp or leaves the ground on mesh slopes.
- `erhe::physics`: a character climbs no ledge higher than `max_climb`: a stair walk is undone when the point the
  character then stands on lies more than `max_climb` above its feet at the step's start (both backends; before, the
  round bottom rode edges up to about 0.1 m higher, and Jolt's forward test let it onto 0.5 - 0.6 m ledges).
- `erhe::physics`: the Jolt backend's box shapes have no convex radius, so boxes that meet leave no groove along the
  seam and a box's collision edges are where it is drawn.
- `erhe::physics`: `IWorld::get_gravity()` of a fresh Jolt or null world reports (0, -9.81, 0), the gravity the Jolt
  steps use (it reported 0); every backend's fresh world now reports the same gravity.
  A USD file the editor saved from a Jolt world that never set its gravity carries a `PhysicsScene` gravity
  magnitude of 0 and opens with zero gravity; save it again to write 9.81.
- `erhe::physics`: the Jolt backend's compiled collision filter cache is validated against a weak reference, so a
  filter created at the address of a destroyed one gets its own compiled masks (the Box3D backend already did).

### Removed

- Functions that no program calls:
  - `erhe::buffer`, `erhe::file`, `erhe::log`, `erhe::item`: `Buffer_allocation::get_byte_offset()`, `get_current_breadcrumb()`, `Item_base::is_transform_world_normative()`, `Item_type::get_application_types()`.
  - `erhe::commands`: `Command_binding::get_command_host_description()`, `Menu_binding::get_enabled()`, and of `Commands` `bind_command_to_controller_button()`, `get_controller_axis_bindings()`, `get_controller_button_bindings()` and `last_mouse_position_delta()`.
  - `erhe::dataformat`: `Vertex_stream::is_buffer_compatible()` and `get_unsigned_integer_format()`.
  - `erhe::geometry`: `property_map_collection.hpp`, `types.hpp`, `Geometry_operation::add_edge_source()`, `build_edge_to_facets_map()` and `is_boundary_vertex()`.
  - `erhe::gl`: `gl.hpp` and seven functions of `gl_helpers.hpp`.
  - `erhe::graph`: `Link::has_routing()`; `erhe::physics`: `Box3d_collision_filter_table::get_compiled_filter()`; `erhe::terrain`: `get_chunk_quad_rectangle()`; `erhe::window`: `Context_window::get_pixel_density()`.
  - `erhe::graphics`: `graphics_buffer_sink.hpp`, `Buffer_transfer_queue::get_queued_byte_count()`, `Rasterization_state::with_face_culling_disabled_if()`, `Ring_buffer_pool::get_buffer_count()` and `get_total_byte_count()`, `get_depth_clear_value_pointer()`, two states of `Depth_stencil_state`, and of `Shader_resource` `add_uint64()`, `get_member()`, `get_sampler_aspect()` and the getters and setters of `readonly` and `writeonly`.
  - `erhe::imgui`: `file_dialog.hpp`, `make_check_box()`, `make_drag_vec4()`, `make_text_with_background()`, `Imgui_renderer::vr_mono_font()`, `Imgui_host::is_item_recording_requested()`, `Graph_plotter::sample_y_line()` and `widget_to_sample()`.
  - `erhe::math`: `Curve_path_table::get_derivative()`, `cartesian_to_spherical_iso()`, `spherical_to_cartesian_iso()`, `create_projection()` and `create_orthographic_centered()`.
  - `erhe::primitive`: `Index_range::get_primitive_count()`, `reset_lod_totals()` and `reset_mesh_optimize_totals()`; `erhe::raytrace`: the buffer classes of the bvh and null backends.
  - `erhe::renderer`: `Debug_renderer::get_frame_slot()`, `get_multiview_views()` and `is_multiview_active()`, `Primitive_renderer::reserve_lines()`; `erhe::scene_renderer`: `Content_wide_line_renderer::get_interface()`, `Pvs_residency::is_stored()`.
  - `erhe::scene`: `Scene::get_camera_by_id()`, `Node_transforms::get_current_serial()`, `Xformable::clear_xform_op_stack()`, `draw_mode_card_face_from_string()`, the projection setters of `Transform`, and `translate_by()`, `rotate_by()` and `scale_by()` of `Trs_transform`.
  - `erhe::ui`: `dump()` of `Glyph` and `Bitmap`; `erhe::xr`: `Quad_layer::set_eye_visibility()`, `Swapchain_image::get_image_index()`, `Xr_instance::get_pose_actions()`, and three getters of `Xr_session`.
- `erhe::scene_renderer`: the lightmap and DDGI setters and getters of `Scene_pass_resources` and `Forward_renderer`; use `Base_render_parameters::indirect_light`.
- `erhe::graphics`: `Ring_buffer_range::flush()` and `Ring_buffer::flush()`, which had no user and flushed the wrong bytes; `Ring_buffer_range::close()` flushes what was written.
- `erhe::net`: `Server::max_handshake_count`; use `Server::set_connection_limits()`.
- `erhe::file`: `write_file()`, which truncated the target before it wrote; use `write_file_via_temp()`.
- `erhe::xr`: `check_gl_context_in_current_in_this_thread()`, which nothing called.
- `erhe::hash`: `compiletime_strlen()` and the namespace `compiletime_xxhash::detail` of `xxhash.hpp`, which nothing calls; `ERHE_HASH()` and `compiletime_xxhash::xxh32()` give the same values (`doc/erhe/hash.md` "XXH32").
- `erhe::file`: `ensure_working_directory_contains()`; a program calls `enter_program_directories()` (`doc/erhe/file.md` "Program directories").
- `erhe::scene`: `clear_animated_values_of_dropped_channels()`; `Animation_evaluator::set_arrangement()` drops the pose of a removed channel (`doc/erhe/scene.md` "Animation evaluator").
- `erhe::graphics`: `Mip_filter::kaiser`; `Mip_filter::lanczos` replaces it for the levels of the texture graph bakes, the one caller it had (`doc/erhe/graphics.md` "Image reduction").
- `erhe::scene_renderer`: `Color_environment`; `Draw_color_parameters::environment` and
  `Draw_list_scene::set_color_environment()` take `Color_pass_environment`.
- `erhe::voxel`: `get_function_auto_box()`; the editor's `make_sdf_box_plan()` is the one auto box.
- `erhe::terrain`: the single carried value of smudge - `update_smudge_height()`, `update_smudge_weights()`,
  `Surface_dab::smudge_weights` and the smudge role of `Brush_dab::reference_height` (replaced by the carried
  patch, `doc/erhe/terrain.md` "Smudge").
- `erhe::scene_renderer`: `c_wind_leaf_cross_cycles` and `c_wind_leaf_vertical_cycles` (replaced by the fixed
  `c_wind_leaf_wave_vectors`).
- `erhe::scene_renderer`: `c_wind_level_count` and the leaf level of `Wind_parameters::wind_frequency_ratios` /
  `wind_amplitudes`; the leaf waves take its place (`c_wind_branch_level_count`, two branch levels).
- `erhe::scene_renderer`: `material_buffer.hpp` - `Material_struct::input_sources_padding`; the
  detail blend channels take its place in the record (`doc/erhe/scene_renderer.md` "Material records").
- `erhe::raytrace`: the `tinybvh` backend's `cache/tinybvh` disk cache (and
  the `ERHE_TINYBVH_GIT_COMMIT` definition it was keyed by). Its BVHs are
  exported and imported like the `bvh` backend's (`doc/erhe/raytrace.md`
  "BVH sources").
- `erhe::scene`: `Pvs_bits_source`, the `bits_source` argument of the
  `Pvs_database` constructor, `Pvs_database::get_bits_source()`,
  `release_bits()`, `make_bits_resident()`, `bits_source_references()`,
  `has_resident_bits()` and `read_bits()`: a database holds its bits for its
  life (`get_bits()`); `read_page_words()` and `read_cell_words()` copy from
  them (`doc/erhe/scene.md` "Potentially visible sets").
- `erhe::scene_renderer`: `Pvs_streaming_status::bits_in_memory`.

- `erhe::raytrace`: the `cache/bvh` disk cache of the `bvh` backend and
  `Bvh_source::cache` (`Bvh_source::prebuilt` is now 2). `commit()` uses a
  supplied prebuilt BVH (`IGeometry::set_prebuilt_bvh()`) or builds one
  (`doc/erhe/raytrace.md` "BVH sources").
- `erhe::primitive`: the mesh optimizer's filesystem cache
  (`cache/mesh_optimizer`): `optimize_indexed_mesh_cached()`,
  `optimize_triangle_soup_cached()`, `Mesh_optimize_cache_access`,
  `Buffer_info::mesh_optimize_cache_directory`,
  `Buffer_info::mesh_optimize_cache_access`, the `cache_directory` parameter
  of `make_optimized_render_shape()`, `Mesh_optimize_statistics::measured`,
  `Mesh_optimize_totals::measured_count` and `replayed_count`.
- `erhe::scene_renderer`: `Mesh_memory_config::mesh_optimize_cache` (mesh
  memory config version 4; the key of an older file is ignored).
- `erhe::gltf`: `Gltf_export_arguments::pvs_database` (`ERHE_pvs` with its
  bytes in the document). `ERHE_pvs` is written against a PVS item alone
  (`Gltf_export_arguments::pvs_item`).
- `erhe::gltf`: `Gltf_content_hash_export`,
  `Gltf_export_arguments::content_hash_export`,
  `Gltf_export_prepared_statistics::source_content_hash_count` and the
  `ERHE_mesh_optimized` `source_content_hash` field (neither written nor
  read).
- `erhe::gltf`: `Prepared_mesh_data_use` and
  `Gltf_parse_arguments::prepared_mesh_data_use`, replaced by
  `Gltf_document` and `Gltf_parse_arguments::document` (see "Changed").
- `erhe::primitive`: `Prepared_primitive_data::source_content_hash` and
  `Prepared_primitive_export::source_content_hash`.
- `erhe::gltf`: `Gltf_texture_export::ktx2_bc` and `ktx2_bc_uncompressed`,
  `is_astc_texture_export()`, `is_bc_texture_export()` and
  `get_ktx2_block_target()`; `ktx2_astc_4x4` (the quest Scene item) is the
  raw block export left.

- `erhe::asset_store`: `Open_mode::prepared_read_write`. A prepared asset is
  written once, as a new container (`Open_mode::prepared_create`, which
  fails when the path exists), and read with `prepared_read_only`
  (`doc/erhe/asset_store.md` "Public API").
- `erhe::gltf`: `generate_gltf_uid()` (`gltf_uid.hpp`). The export assigns
  no uids: every item has one from its creation (`erhe::make_random_gltf_uid()`),
  and the parse derives one for an object the file gives none
  (`erhe::gltf::make_derived_gltf_uid()`).
- `erhe::scene_renderer`: `Forward_renderer::Render_parameters::color_blend_override`,
  `Forward_renderer::Draw_parameters::color_blend_override`,
  `Draw_list_renderer::Render_parameters::color_blend_override` and
  `Draw_color_parameters::color_blend_override`. A pass that writes no color
  supplies a base pipeline with its own color blend state
  (`Base_render_pipeline_create_info::color_blend`), which takes precedence.
- `erhe::scene`: `Pvs_bake_parameters::min_entry_pixels`; `ERHE_pvs` no
  longer writes `bake.min_entry_pixels` (readers ignore it).

- `erhe::scene_renderer`: `get_position_quantization()` (read
  `erhe::primitive::Buffer_mesh::position_quantization`, or call
  `erhe::primitive::get_position_quantization()`);
  `erhe::scene_renderer::Position_quantization` is now an alias of
  `erhe::primitive::Position_quantization`.
- `erhe::scene_renderer`: `Draw_list_scene::Shadow_record_scope` and
  `Draw_list_scene::begin_shadow_record_scope()`. The shared draw records
  are frame-wide: the first shared record a `Draw_list_scene` acquires in a
  frame registers it with its `Cull_frame_registry`, and
  `Cull_frame_registry::release_frame_records()` releases them.
- `erhe::graphics`: `Render_pipeline_create_info::color_usage_before`,
  `color_usage_after`, `depth_usage_before` and `depth_usage_after` (no
  backend read them; render pass barriers come from the
  `Render_pass_descriptor` attachments).
- `erhe::scene_renderer`: `Forward_renderer::Warmup_target::color_usage_before`,
  `color_usage_after`, `depth_usage_before` and `depth_usage_after`.
- `erhe::graphics`: the Metal GLSL preamble no longer defines `ERHE_DRAW_ID`
  and no longer maps a `push_constant` block to buffer index 15; a shader
  with a `push_constant` block fails to compile on Metal. Both Metal devices
  name draw records by `first_instance`, so shaders use
  `ERHE_PRIMITIVE_INDEX` (doc/erhe/graphics.md "Draw records").

### Changed

- Type names follow the naming rule: `erhe::utility::pimpl_ptr` is `Pimpl_ptr`, `erhe::math::vector_types` is `Vector_types`, and of `erhe::geometry` `attribute_transform_traits` is `Attribute_transform_traits` and `pair_hash` is `Pair_hash`.
- `erhe::ui`: `Font::ft_char` is `Font_char` and `Glyph::BitmapLayout` is `Bitmap_layout`.
- `erhe::graphics`: the generated shader prelude of the Metal backends has no `ERHE_BACKEND_METAL`; shaders branch on a capability or a workaround (`doc/erhe/shader_workarounds.md`).
- `erhe::item`: `Hierarchy::hierarchy_sanity_check()`, `item_sanity_check()` and `sanity_check_root_path()` return the number of errors they log.
- `erhe::gltf`: `parse_gltf()` reports what the parse or one of its tasks throws in `Gltf_data::errors` (`doc/erhe/gltf.md`).
- `erhe::scene_renderer`: `Content_wide_line_renderer::render()` takes the render pass after the encoder.
- `erhe::property`: `Property_registry::invalidate_bridged_inheriting_properties()` is `invalidate_property_lists()`.
- `erhe::rendergraph`: `Rendergraph_node::get_debug_label()` returns a reference.
- `erhe::file`: `migrate_android_assets_to_writable()` takes the directories that it copies to the writable storage from the program.
- `erhe::commands`: `Commands::bind_command_to_menu()` has no enabled callback; `Command::is_enabled()` answers it.
- `erhe::defer`: `Defer` is a callback that runs at the end of a scope, without release, move or a second constructor.
- The CMake targets state the libraries of their public headers as `PUBLIC` and link no library that they do not use; a program links by name what it includes.
- `erhe::usd`: `load_usd()` and `convert_stage()` report what the reading of a file throws as `Usd_load_result::error`; sizes, sample times and stage units that are not usable are left out with a warning (`doc/erhe/usd.md` "Import").
- `erhe::texgen`: `Composer::compose()` ends for parameter values and default expressions that name themselves, with an error marker (`doc/erhe/texgen.md`).
- `erhe::task`: `spawn()` and `spawn_dependent()` log an exception that leaves the task, and `for_each_index()` rethrows the first exception of its function instead of forbidding one.
- `erhe::primitive`: a buffer mesh build only reads its `Geometry` (it no longer writes the `facet_id` attribute), and `Primitive::make_raytrace()` and `make_renderable_mesh()` hold the content read lock of the `Geometry` while they read it (`doc/erhe/primitive_shape_locking.md` "Builds and in-place edits").
- `erhe::graphics`: `Image_loader` and `parse_ktx2()` refuse a KTX2 or DDS image wider or higher than 16384 texels and a PNG or JPEG image above 65535, one with more levels than its full mip chain, and a KTX2 file with layers, faces or depth; `write_ktx2_raw_blocks()` refuses the same.
- `erhe::dataformat`: `convert()` reads scaled, 16 bit float, packed 1010102 and packed 111110 sources, and takes the nearest end of a 32 bit integer range for a float outside it.
- `erhe::file`: `write_file_via_temp()`, `write_files_via_temp()` and `replace_file_with_temp()` put the new file on the disk before the rename, so a power cut leaves the old or the new one. On Windows a rename onto a file that another program holds open is tried again for up to 310 ms.
- `erhe::geometry`: `geometry_from_flat_data()` checks all of its input first and leaves the geometry unchanged when it returns false (`doc/erhe/geometry.md` "Flat data").
- `erhe::gltf`: `parse_gltf()` and `scan_gltf()` check every reference, range and type of a file before they read it. What cannot be used is left out with a warning that names it, and nodes nested more than 256 deep refuse the file; an entry of `Gltf_data::skins` is null for a skin that is left out (`doc/erhe/gltf.md` "Checking a file").
- `erhe::log`: `Store_log_sink::get_serial()` locks the mutex of the sink and is no longer `const`.
- `erhe::net`: `Server::disconnect()` and `Client::disconnect()` have one deadline, counted from the first call, also for a peer that keeps sending; a request of `Port_mapping` has 3 seconds from the connect to the last byte, and ends when the object is destroyed.
- `erhe::codegen`: `load_config()` reports a damaged file and keeps a copy of it, and reads nothing from text that is not well formed; `save_config()` is `[[nodiscard]]` (`doc/erhe/codegen.md` "Damaged configuration files"). Its second argument, `out_needs_save`, is also set for a damaged file whose text is kept.
- `erhe::net`: `Server::listen()` lets the system queue as many new connections as it allows, instead of 8 (`doc/erhe/net.md` "Limits of a server").
- `erhe::imgui`: `Imgui_host` writes the layout file itself, through a temporary file; `io.IniFilename` is always null.
- `erhe::log`: `load_log_configuration()` returns whether the whole text could be read.
- `erhe::geometry`: `Normal_style` moves here from `erhe::primitive` (`erhe_geometry/normal_style.hpp`); `erhe::primitive::Normal_style` is an alias of it.
- `erhe::graphics`: `Shader_resource::add_sampler()` and the sampler constructor of `Shader_resource` take no `Sampler_aspect`; the aspect of a sampler is that of its `Bind_group_layout_binding`.
- `erhe::geometry`: `Geometry::validate()` and `Geometry::sanitize()` accept a facet that comes back to a vertex later, such as a polygon with a hole; operations removed it (`doc/erhe/geometry.md` "Flat data").
- `erhe::net`: after `disconnect()` a `Client` or `Server` connection stays `closing` until the peer has closed too or the connect timeout has passed, so the peer gets the last messages also when it still sends (`doc/erhe/net.md` "Connection rules").
- `erhe::graph`: `max_pin_count`, the most input pins and output pins of a node, is 32 instead of 16 (`doc/erhe/graph.md`).
- `erhe::geometry`: `operation::union_()`, `intersection()` and `difference()` take a `Boolean_mode`: `fast` is the way they ran before, `repeatable` gives equal meshes for equal inputs, to the bit, on the calling thread.
- `erhe::geometry`: `transform_attribute()` transforms the elements of an `Element_range` in place; the form with a source and a destination is gone.

- `erhe::geometry`: `transform_mesh()` (and `transform()`, `bake_transform()`, `Geometry::copy_with_transform()`) with a transform that is not the identity carries every attribute, custom and integer ones too; it carried the attributes of a fixed list. The form that takes `Mesh_attributes` has lost its `source_attributes` parameter, and `copy_attributes()` is gone (`doc/erhe/geometry.md`).
- `erhe::net`: messages are `std::span<const std::byte>`, and the receive handler of `Server` gets the `Connection_id`; `send()` returns `Send_result` and `broadcast()` the number of clients; `Connection_state` replaces `Socket::State`; `client.hpp` and `server.hpp` include no platform header (`doc/erhe/net.md`).

- `erhe::net`: `disconnect()` of `Client` and `Server` sends the queued messages first, in the new `Socket::State::CLOSING`; `Client::send()` without a connection returns false; `Ring_buffer` takes an initial and a maximum capacity, `reserve()` grows it and `make_contiguous()` replaces `rotate()`; `Socket::get_receive_buffer()` is gone (`doc/erhe/net.md` "Connection rules").

- `erhe::net`: `Poll_sockets` (`poll()`, `WSAPoll()` on Windows) replaces `Select_sockets`, and the `pre_poll()` and `post_poll_*()` functions of `Socket` replace `pre_select()` and `post_select_*()`; there is no `FD_SETSIZE` limit (`doc/erhe/net.md`).

- `erhe::sdf`: the twist descriptor is registered as `sdf3d_twist`.

- `erhe::primitive`: the mesh optimizer measures ACMR, overdraw and fetch bytes only while `erhe.primitive.primitive` logs at debug; `Mesh_optimize_statistics::analyzed` and `Mesh_optimize_totals::analyzed_triangle_count` say what was measured (`doc/erhe/meshoptimizer_integration.md` "Statistics").
- `erhe::texgen`: `convert()` turns rgb and rgba into grayscale as the channel average `dot(rgb, vec3(1.0)) / 3.0`, Material Maker's conversion, in place of the red channel; the hashes of `common_library_glsl()` are Material Maker's text again (`doc/erhe/texgen.md`).
- `erhe::texgen`: `Composer` writes an unresolved `$name` (an unknown variable, an input without coordinates or without a sampler source) inside a `//` or `/* */` comment as its plain name, not as an `(error: ...)` marker (`doc/erhe/texgen.md`).
- `erhe::texgen`: composed shaders carry Material Maker's seed variation: input helpers and `instance` functions
  take `float _seed_variation_`, `$seed` is `(p_o<id>_seed + fract(_seed_variation_))`, the entry point declares
  `_seed_variation_ = 0.0`, and `$input.variation(coord, seed)` calls the input's helper with that seed
  (`doc/erhe/texgen.md` "Variations").
- `erhe::graphics`: `Glsl_file_loader` no longer expands `#include <...>`; such lines are left to the compiler.
- `erhe::graphics`: Vulkan reports a failed `vkCreateGraphicsPipelines()` of a `Render_pipeline` and a failed
  `vkCreateShaderModule()` through `Device::shader_error()` (was: the device message callback, or a log line only);
  a `Shader_stages` with a failed module is invalid (`doc/erhe/graphics.md` "Shader errors").
- OpenVDB pin `tksuoran/openvdb` tag `erhe-2026-12-04`: upstream master plus a `PNanoVDB.h` fix that lets it compile
  as GLSL.
- `erhe::sdf`: `Sdf_function::get_clamp_distance()` is the trusted band, which every tree node forwards from its
  children (`doc/erhe/sdf.md` "Trusted band"); 0 or less means a node's parameters use the band up.
- `erhe::voxel`: `Grid_function::get_lipschitz()` reports sqrt(3), the bound of trilinear sampling; `from_function()`
  leaves the voxels beyond the function's trusted band out of the band and requires a trusted band above 0
  (`doc/erhe/voxel.md` "Rasterizing a function").
- `erhe::graphics`: on Vulkan `format_packed1010102_vec4_{unorm,snorm,uint,sint}` map to the `A2B10G10R10` formats
  (red in the low bits, as on OpenGL and Metal and as `erhe::dataformat` packs them) instead of `A2R10G10B10`.
- `erhe::physics`: `IWorld::would_body_intersect_world()` counts no sensor and no character's body as an obstacle;
  the Jolt backend's `Jolt_obstacle_body_filter`. The Jolt character no longer sets `mEnhancedInternalEdgeRemoval`
  (it stopped the character dead at a convex edge between steep triangles); its body layer `CHARACTER` pairs with
  `NON_MOVING` too, so a static sensor reports a character on both backends (`doc/erhe/physics.md` "Characters").

- `erhe::terrain`: `Transport_parameters::cancel_requested` is also called at the start of each level, not only
  before each iteration (`doc/erhe/terrain.md` "Area transport").
- `erhe::terrain`: `Brush_dab::strength` of a smudge dab and `Surface_dab::strength` of a material smudge dab are the
  pickup rate of the carried patch; `apply_dab()` and `apply_surface_dab()` refuse a smudge dab (`ERHE_VERIFY`):
  `apply_smudge_dab()` and `apply_surface_smudge_dab()` apply it.
- `erhe::scene_renderer`: a layered material's base color texgen mode is the layers' texture coordinate under
  `USE_LAYER_MATERIALS` (an axis of the key whether its base color slot is bound or not; World XZ draws as the fixed
  world (x, z) did), `doc/erhe/shader_variants.md` "Layer materials".
- `erhe::terrain`: `build_chunk_mesh()` texcoords are the terrain UV, the local (x, z) in region sizes, continuous over
  region borders, in place of the region UV restarting at 0 in each region (`doc/erhe/terrain.md` "Chunk meshes").
- `erhe::scene_renderer`: `Content_wide_line_renderer::set_view_params()` takes the line bias margin
  (`line_bias_margin`, before `conventions`), which the view block carries with `window_to_ndc_scale`
  (`Content_wide_line_view_offsets`, `Dispatch_per_frame_params`); edge lines take the depth bias of
  `erhe_line_surface_bias.glsl` and a per-corner ribbon depth (`doc/erhe/scene_renderer.md` "Edge line depth").

- `erhe::terrain`: `get_surface_weights()` and `get_surface_weights_at()` take the `Surface_entry_mask` of the set
  palette entries.
- `erhe::terrain`: `Region` takes an optional `Region_displacements`; `build_chunk_mesh()` adds a terrain's texture
  displacements to texcoord 0 and `make_resampled_terrain()` resamples them (`doc/erhe/terrain.md` "Chunk meshes",
  "Resampling").

- `erhe::scene_renderer`: `Material_buffer::write_records()` takes the layer slots of each record (`slot_layers`).

- `erhe::scene_renderer`: the gust and leaf waves are fixed in the world and carried by the accumulated wind -
  `set_wind_gusts(parameters, strength, size)` drops the heading and speed, `c_wind_gust_angles_deg` are world
  directions (0, 60, 120) and `c_wind_gust_shares` a third each; `get_wind_gust_factor()` and `get_wind_leaf_signals()`
  drop the wind time; the z of `wind_gust_waves` and the w of `wind_leaf_waves` are the advected phase in turns.
- `erhe::scene_renderer`: `set_wind_spectra()` writes the two branch levels; the camera block's
  `wind_frequency_ratios` and `wind_amplitudes` are `vec4[2]`.
- `erhe::primitive`: the wind leaf y byte is reserved and encoded 0 (it was the leaf side); `decode_wind_leaf()` returns
  it as stored.
- `erhe::graphics` (Vulkan): `Command_buffer::clear_texture()` leaves a colour texture whose image has neither sampled nor
  input attachment usage (a storage-only image) in `GENERAL` instead of `SHADER_READ_ONLY_OPTIMAL`, which such an image
  cannot take; `Texture_impl::get_vk_image_usage()` (`doc/erhe/vulkan_backend.md`).
- `erhe::scene_renderer`: `get_wind_record()` takes the node's `world_from_node`; the record's w is the
  level 0 resonance in Hz in place of the level 1 flexibility. `Wind_parameters::wind_time` holds the time
  wrapped to `c_wind_time_period` in x and the period in y.
- `erhe::scene`: `c_wind_sway_gain` is the gain on the unit-RMS sinusoid sum (0.015).
- `erhe::scene_renderer`: `Camera_buffer::update()` (both overloads) and `update_views()` take a
  `const Wind_parameters&` after the `Sky_parameters` argument.
- `erhe::codegen`: `erhe_codegen_source_settings()` compiles generated units unoptimized and without the
  shared precompiled header on every compiler, not only MSVC (`doc/erhe/codegen.md` "Build settings").
- `erhe::texgen`: `convert()` / `conversion_template()` from `rgb` or `rgba` to `grayscale` take the red
  channel instead of the channel average (`doc/erhe/texgen.md`).
- `erhe::scene_renderer`: `shader_key.hpp` - `Shader_key::bool_mask` and `make_shader_bool_mask()` are
  `Shader_bool_mask` (`uint64_t`, was `uint32_t`), as are the force enable / disable masks of
  `Forward_renderer::Prepare_parameters`, `Forward_renderer::Prewarm_parameters`,
  `Base_render_parameters`, `Shadow_renderer::draw_shadow_casters()`, `Render_bucket_snapshot` and
  `bucket_primitives()`; a material with detail blend on no longer multiplies its base color and alpha
  by the vertex color in `standard.frag` (`doc/erhe/shader_variants.md` "Detail blend").
- `erhe::item`: `hierarchy.hpp` - a parent of more than 16 children keeps a child name index, so attaching,
  renaming and detaching a child and `Hierarchy::make_sibling_unique_name()` no longer scan the siblings
  (O(1) amortized per attach; a removal from a suffix series can cost one scan of that series at the next
  attach of the freed suffix); the sibling-unique rename logs at trace instead of info (`doc/erhe/item.md`
  "Sibling-unique names").

- `erhe::imgui`: `Window_imgui_host` with a transparent window (`framebuffer_transparency`) draws no
  root window background and no dockspace `WindowBg` fill (`doc/erhe/window.md` "Window transparency").
- `erhe::imgui`: `Imgui_renderer` blends with `color_blend_alpha_over` (was `color_blend_alpha`), so
  translucent items no longer lower the destination alpha of an opaque window.
- `erhe::xr`: `Quad_layer` content is composited as premultiplied color (dropped
  `XR_COMPOSITION_LAYER_UNPREMULTIPLIED_ALPHA_BIT`).
- `erhe::scene_renderer`: `Pvs_page_streamer` takes a `Pvs_page_read_executor`
  (`std::function<tf::Executor*()>`, called at each spawn of its read task; empty or a null
  result reads inline) in place of a `tf::Executor*`, and
  `Draw_list_scene_create_info::executor` is replaced by `pvs_read_executor`
  (`doc/erhe/draw_list_renderer.md` Q6).
- `erhe::physics` (Jolt): a compound shape's `describe()` names its children
  (`Jolt_compound_shape(Jolt_box_shape)`).
- `erhe::physics` (Jolt): mass convention - a body without an explicit mass weighs its shape
  volume times the material density, as `IRigid_body_create_info` documents and Box3D does; it
  was 1000 times that through Jolt's default convex density. This changes the mass of imported
  bodies without a mass, of editor bodies made by the key property alone and of
  `create_physics_body` without a mass; brush bodies keep their mass value.
- `erhe::physics` (Jolt): `set_motion_mode()` moves the body to the object layer of the new mode;
  mass properties (`set_mass_properties()`, `set_collision_shape()`, a material's density) are
  written to a static body's motion properties too, so a body made dynamic later simulates the
  mass `get_mass()` reports. Box3D: `set_motion_mode()` applies the explicit mass and inertia
  override again after the type change.
- `erhe::geometry`: `shapes/sweep.hpp` - `make_sweep()` creates on the given mesh only the attribute
  store it writes (corner texture coordinates 0), no longer every `Mesh_attributes` store.
- `erhe::math`: `math_util.hpp` - `angle_of_rotation()` is the atan2 of the
  sine along the axis and the cosine: exactly 0 for equal directions, never
  NaN, in [-pi, pi] (was acos with a NaN path at zero angle; `test/test_angle_of_rotation.cpp`).
- `erhe::commands`: key dispatch - while a mouse command is active, the key
  bindings of commands with the same host dispatch before all others
  (`doc/erhe/commands.md` "Binding model").
- `erhe::gltf`: `gltf_item_flags.hpp` - `clear_local_properties_not_listed()`
  takes an `is_listed` predicate on the `Dependency_property` instead of its
  name, so a key resolved through the registry (a former property name)
  lists its property.
- `erhe::raytrace`: `Hit::normal` points out of the solid also for a mirrored
  instance (negative determinant), and the embree backend reports it in the
  instance's parent space as the other backends do (`normal_transform.hpp`).
- `erhe::geometry`: `make_convex_hull()` winds every hull triangle
  counter-clockwise seen from outside and returns an identical mesh for
  equal points (each triangle from its lowest vertex, triangles sorted).
- `erhe::scene_renderer`: content wide lines expand each edge in the vertex
  shader (`content_line_ribbon.vert`) from the edge-line vertex buffer instead
  of a compute pre-pass into a per-frame triangle buffer:
  `make_content_wide_line_renderer(device, interface, Content_wide_line_shader_set)`
  replaces `make_content_wide_line_compute_renderer()`,
  `Content_wide_line_renderer::compute()` is removed,
  `Content_wide_line_interface` drops `triangle_vertex_format`, the triangle
  vertex blocks and `graphics_bind_group_layout` (`bind_group_layout` and
  `skinned_bind_group_layout` are the vertex-stage layouts), and
  `write_view_block()` and `Content_wide_line_view_offsets` drop
  `stride_per_view`.
- `erhe::physics`: `ICollision_shape::create_convex_hull_shape()` and
  `create_convex_hull_shape_shared()` return null (logged) for a point set the
  Jolt backend refuses, such as a hull thinner than Jolt's tolerance; they
  aborted before.

- `erhe::gltf`: `export_gltf()` of a text export holding buffer data fails
  (logged, empty string) instead of returning JSON that names a buffer file
  nothing writes; `rebind_sources_to_written_file()` also rebinds soups that
  read from the written document's buffer files; a buffer `uri` is
  percent-decoded after its components are split (`%23` in a file name is no
  fragment).

- `erhe::gltf`: `parse_gltf()` resolves an image `uri` (`Gltf_image_source::file_path`)
  and a glTF 2.1 `files` entry (`Gltf_file_reference::resolved_path`) the way
  it resolves a buffer `uri`: split first, the path percent-decoded after, so
  an image or file named with `#` or `?` is found.

- `erhe::gltf`: `Gltf_export_external_asset::uri` and
  `Gltf_export_asset_reference::uri` (written as-is) are replaced by `path`
  (`std::filesystem::path`, relative to the exported file or absolute), which
  the export writes percent-encoded with `make_gltf_file_uri()`.

- `erhe::primitive`: `build_buffer_mesh_from_triangle_soup()` and the build
  from stored GPU vertex streams (`Primitive::make_stored_meshes()`) fill
  `Buffer_mesh::joint_bounding_boxes` from the joint attributes, with the
  rule of `include_vertex_in_joint_bounding_boxes()`; before, only the
  geometry build did. `include_joint_influences_in_bounding_boxes()`
  (`primitive_builder.hpp`) is that rule, shared by all three builds.
- `erhe::usd`: `load_usd()` resolves image asset paths with the resolver the
  sublayer walk uses (`..` segments included), so `Usd_image::path` of a
  resolved image is absolute and names the file also for a stage opened by
  a relative path.
- `erhe::scene_renderer`: shadow passes take their casters per caller:
  `Shadow_renderer::Render_parameters::caster_filter` and
  `Prepare_parameters::caster_filter` (default `shadow_caster_filter`), the
  trailing `caster_filter` argument of `Draw_list_scene::add_cull_view()` and
  `add_point_light_cull_views()` (part of a view's identity),
  `Cull_view_tests::caster_filter`; `Shadow_command_selection::filter` is
  removed (the GPU jobs test each shadow view's filter), and
  `shadow_caster_filter` moved to `draw_list.hpp`.
  `Draw_list_scene::get_shadow_bounds()` takes the caster filter: each filter
  prepared by `prepare_shadow_bounds()` has bounds of its own.
  `make_shadow_lod_key()` takes a spot or point pass's caster key
  (`make_shadow_caster_key()`) as its `view_key`.
- `erhe::scene_renderer`: `Draw_list_scene::request_lod_level_capture()` takes
  the objects as a span and an optional frame index: with one, only that
  frame's classification fills the capture and a later frame drops it.
  `Lod_level_capture_entry` carries `object_index`.

- `erhe::raytrace`: the `tinybvh` backend follows tinybvh 1.9.1
  (`ERHE_TINYBVH_GIT_TAG` c9be3103): `tinybvh_traversal_stack_size` is 128
  (`TINYBVH_STACK_SIZE`), and TLAS hits report `Ray::t_far` in the units of
  the given direction, as BLAS hits do. Axis-aligned rays no longer miss
  inner BVH nodes under FMA contraction (`doc/erhe/raytrace.md` "tinybvh").
- `erhe::gltf`: `parse_gltf()` reads the derived-data extensions
  (`ERHE_mesh_optimized`, `ERHE_mesh_topology`, `ERHE_raytrace_bvh`,
  `ERHE_gpu_vertex_streams`, the chain of `ERHE_mesh_lod`,
  `ERHE_texture_ktx2`, `ERHE_pvs`) only with
  `Gltf_parse_arguments::document = Gltf_document::item` (a Scene item, a
  mesh item document; `load_mesh_item_primitive()` passes it). The default
  `Gltf_document::file` reads none of them - the primitives are plain soups
  - and logs once the ones a file carries; the `ERHE_mesh_lod` request is
  read in both (`doc/erhe/gltf.md` "Notes").
- `erhe::gltf`: a file parse (`Gltf_document::file`) refuses a raw block KTX2
  image as a texture source (logged; the image has no source and its texture
  no image); an item parse accepts it. An export with
  `Prepared_mesh_data::none` asserts (`ERHE_VERIFY`) that no source image is
  a raw block KTX2 and that `texture_export` is not a raw block form
  (`doc/erhe/gltf.md` "Authoring data").
- `erhe::raytrace`: the `bvh` backend's `commit()` writes no `cache/bvh`
  entry; it still reads entries written before (`doc/erhe/raytrace.md` "BVH
  cache").
- `erhe::gltf`: a raw export (`Prepared_mesh_data::none`) writes a shape's
  authoring soup in place of its soup when it has one, the LOD request of a
  soup primitive as `ERHE_mesh_lod` with `settings` alone, and records every
  raw soup in `Gltf_export_written_layout::retained_primitives`;
  `ERHE_mesh_optimized` / `ERHE_mesh_topology` are declared only when a
  primitive carries them. `parse_gltf()` reads the `settings` of every
  `ERHE_mesh_lod` into `Primitive::lod_settings`, with or without a chain
  (`doc/erhe/gltf.md` "Authoring data").

- `erhe::primitive`: `Primitive_shape::mark_prepared_data_stale()` also drops
  the content hash of a shape without a soup; `prepare_primitive_for_export()`
  sets the content hash of a soup shape that has none, from the soup it read.

- `erhe::gltf`: `parse_gltf()` parents a node without the world-preserving
  re-parent, so a node under a transformed parent no longer keeps a skew of
  inverse(parent world) and its local matrix is the one its TRS composes.
- `erhe::scene`: `Xformable::update_transform()` (the propagation pass) copies
  the parent-from-node TRS under a parent whose world matrix is exactly the
  identity, as `update_world_from_node()` does, so both give the same bits.
- `erhe::item`: `Item_base` has a glTF uid from its creation, a copy / clone
  included (a random one, `make_random_gltf_uid()`); `get_gltf_uid()` is
  no longer empty until an import or export.
- `erhe::gltf`: `export_gltf()` writes every node's local transform and
  composes no import-root transform into its children: an `import_root` node
  is written as no node only while it carries `Item_flags::world_space`, and
  as a node with its transform otherwise. `parse_gltf()` gives an object
  without a `uid` in the file one derived from the file name, the kind and
  the index; `export_gltf()` writes the items' uids and stores none back.
- `erhe::asset_store`: format version 2 (`Asset_store::format_version`):
  payloads in a table of their own (`item_payload`), so a metadata read reads
  no payload page; a container of format version 1 is recreated empty in the
  writing modes and refused by `prepared_read_only`
  (`doc/erhe/asset_store.md` "Container").
- `erhe::asset_store`: read connections have a page cache of at most 1 MiB,
  and a `prepared_read_only` store frees a read connection's page cache after
  each read once `close_payload_handles()` was called (`doc/erhe/asset_store.md`
  "Reading payloads").
- `erhe::asset_store`: new containers have 64 KiB pages (existing ones
  keep theirs; the format version is unchanged), and
  `Asset_store::read_connection_count` is 8 (was 4).
- `erhe::gltf`: an image in a named buffer (an item) is no longer read whole
  at the parse: its `Gltf_image_source` reads the range through the
  buffer's reader when it is decoded or exported. The raw block transcode of
  a prepared save takes the color space and the two component layout from
  the texture's properties, not from its pixel format.
- `erhe::gltf`: a texture whose `generate_mipmaps` property is off is created
  with the levels its image carries.
- `erhe::gltf`: `write_mesh_item()` writes no BVH: the mesh item's payload
  and meta carry no `ERHE_raytrace_bvh` (the BVH is a Raytrace BVH item of
  its own, `write_raytrace_bvh_item()`). The prepared file export is
  unchanged.

### Added

- `erhe::gltf`: `gltf_uri.hpp` with `gltf_uri_to_file_path()` (split a uri,
  then percent-decode its path), `make_gltf_file_uri()` and
  `percent_encode_uri_segment()`, in both glTF backends.

- `erhe::gltf`: `Gltf_export_document`, `Gltf_export_file`,
  `export_gltf_document()`, `write_gltf_document()` and
  `get_gltf_buffer_file_path()`: a text (.gltf) export writes its buffer as
  `<stem>.bin` next to the .gltf (`doc/erhe/gltf.md` "Text glTF files").
- `erhe::file`: `File_write`, `write_files_via_temp()` (several files
  replaced all or none: old files moved aside, restored when a rename fails),
  `Rename_function` and `rename_file()` (`doc/erhe/file.md` "Writing several
  files").

- `erhe::math`: `hermite()` (cubic Hermite segment with per-x-unit end
  slopes, the glTF 2.0 cubic spline form) and `catmull_rom_slope()`
  (central finite difference slope, one-sided at the ends) in
  `erhe_math/hermite.hpp`; shared by the animation curve editor and the
  texture graph curve widget.
- `erhe::graphics`: `Glsl_type::float16_`, `float16_vec2`, `float16_vec4`
  with `Shader_resource::add_float16()`, `add_f16vec2()`, `add_f16vec4()`
  (std430 alignment 2, 4, 8); `Graphics_config::material_record_half`
  (`auto` / `on` / `off`, config version 7).
- `erhe::scene_renderer`: `use_half_material_records()` and
  `Material_interface::half_records`: the material record's float fields
  as 16-bit floats (`doc/erhe/scene_renderer.md` "Material records").
- `erhe::scene_renderer`: `Shader_bool::IDENTITY_TEXTURE_TRANSFORM`, set by
  `Shader_key::derive` when every bound material sampler has the identity
  UV transform; `Shadow_bias_mode` value `normal_offset` (`ERHE_SHADOW_BIAS`
  2) with the `Light_shadowed` record field `mobile_bias`, the light block
  field `shadow_normal_offset`, `Light_interface::shadow_sampler_compare_linear`
  (binding `s_shadow_compare_linear`) and the `Shadow_renderer::Render_parameters`
  fields `shadow_normal_offset_texels` / `shadow_constant_bias_texels`
  (`doc/erhe/shadows.md` "Normal offset bias").
- `erhe::graphics`: `Image_loader::probe_prefix()` and `Image_prefix_result`:
  reads an image's `Image_info` from the first bytes of a file and reports,
  without logging, when the header ends past them (`needs_more`);
  `malformed` is logged once. `erhe::gltf`: `Gltf_decoded_image::header_malformed`
  (set by the texture plan's probe; the decode skips such an image).
  Malformed PNG / JPEG input now fails `Image_loader::open()` with a warning
  instead of aborting (`doc/erhe/graphics.md` "Key Types").

- `erhe::rendergraph`: `Rendergraph_node::post_execute_rendergraph_node()`,
  a render phase hook `Rendergraph::execute()` calls for every node active
  in the frame after the frame's last execute (`doc/erhe/rendergraph.md`
  "Post-execute hook").

- `erhe::graphics`: `parse_ktx2_prefix()` and `Ktx2_prefix_result`: parses
  the first bytes of a KTX2 file and reports, without logging, when the
  header, indices or level data end past them (`complete`, `index_beyond`,
  `levels_beyond`; `malformed` is logged). `parse_ktx2()` is built on it.

- `erhe::raytrace`: Prebuilt BVH export and import for the `tinybvh` backend
  (backend `tinybvh`, library tag `ERHE_TINYBVH_LIBRARY_TAG`):
  `Tinybvh_node_record`, `Prebuilt_bvh::tinybvh_nodes`,
  `get_prebuilt_bvh_node_record_size()`, `get_prebuilt_bvh_node_bytes()`,
  `set_prebuilt_bvh_node_bytes()`, `tinybvh_traversal_stack_size` and
  `get_prebuilt_bvh_max_depth()`; `validate_prebuilt_bvh()` checks the
  `tinybvh` layout (unused pool nodes allowed).
- `erhe::graphics`: `is_ktx2_raw_blocks_file(path)` (`ktx2_container.hpp`):
  `is_ktx2_raw_blocks()` of a file's header.
- `erhe::primitive`: `Primitive_shape::set_authoring_soup()`,
  `has_authoring_soup()`, `get_authoring_triangle_soup()`,
  `get_authoring_soup_source()` and `rebind_authoring_soup_source()`
  (`doc/erhe/primitive.md` "Authoring soup"); `Mesh_optimize_cache_access`,
  `Buffer_info::mesh_optimize_cache_access` and the `cache_access` argument
  (default `read_write`) of `optimize_indexed_mesh_cached()` and
  `optimize_triangle_soup_cached()`.
- `erhe::gltf`: `load_mesh_item_primitive()` and
  `Gltf_mesh_item_load_arguments` (one mesh item as a primitive);
  `Gltf_written_soup` and `Gltf_export_written_primitive::soup`.
- `erhe::asset_store`: `Open_mode::prepared_create`: a new rollback-journal
  container; the open fails when anything is at the path.
- `erhe::hash`: `content_hash.hpp` - `Content_hash` (a 128-bit XXH3-128 digest
  with hex text) and `Xxh3_128_hasher` (streaming XXH3-128). `erhe::hash`
  compiles xxHash in (namespaced `erhe_hash_`).
- `erhe::primitive`: `compute_triangle_soup_content_hash()`,
  `compute_derived_content_hash()` and `Derived_content_hash`;
  `Primitive_shape::get_content_hash()` / `set_content_hash()`;
  `Prepared_primitive_data::source_content_hash` and
  `Prepared_primitive_export::source_content_hash`;
  `Triangle_soup_source::load_content_hash()` (virtual, default none).
  `erhe::hash` is now a public dependency of `erhe::primitive`.
- `erhe::gltf`: `Gltf_content_hash_load` and `Gltf_parse_arguments::content_hashes`
  (the parse hashes the soups and images it reads); `Gltf_content_hash_export`
  and `Gltf_export_arguments::content_hash_export` (`ERHE_mesh_optimized`
  `source_content_hash`); `Gltf_image_source::get_content_hash()` /
  `set_content_hash()`; `Gltf_image_residency::content_hashes`;
  `Gltf_export_prepared_statistics::source_content_hash_count`. `erhe::hash`
  is now a public dependency of `erhe::gltf`.

- `erhe::graphics`: `basis_encoder.hpp` - `encode_image_to_basis_ktx2()`,
  `Basis_encode_settings`, `is_basis_encoder_available()` and
  `get_basis_encoder_version()`: PNG / JPEG to UASTC Basis Universal KTX2,
  built with the new CMake option `ERHE_BASIS_ENCODER` (forced off on Android).
- `erhe::gltf`: `make_source_image_item_meta()`; a Texture item
  (`Gltf_export_arguments::texture_item_provider`) may hold a PNG / JPEG image,
  which the exporter writes as the texture's plain source image.

- `erhe::gltf`: `write_pvs_item(database)` and `Gltf_pvs_item` (a PVS
  database as one payload and a meta naming its columns by node uid), and
  `Gltf_export_arguments::pvs_item`, which writes `ERHE_pvs` against such an
  item's buffer in place of `pvs_database` (doc/erhe/gltf.md "PVS items").
- `erhe::scene_renderer`: `Draw_list_scene::set_pvs_identity_function()`:
  the uid the PVS columns name a mesh's entries by (empty: untracked);
  without it the mesh's own glTF uid.

- `erhe::gltf`: `Gltf_export_arguments::world_mesh_item_provider`: per
  primitive of a `world_bake` mesh, the World-space mesh item it is written
  against; a baked mesh with an item for every primitive prepares nothing
  (`doc/erhe/gltf.md` "Mesh items").
- `erhe::gltf`: `Gltf_export_arguments::mesh_item_document`: a document of one
  node and mesh per mesh item reference in place of the node tree
  (`doc/erhe/gltf.md` "Mesh item documents");
  `Gltf_export_prepared_statistics::world_mesh_item_count`.
- `erhe::gltf`: `Gltf_parse_arguments::glb_reader` and `glb_size`: a GLB
  read through a `Gltf_buffer_reader` in place of the file at `path`, parsed
  as a file is (the JSON chunk, the BIN chunk by range; `doc/erhe/gltf.md`
  "Reading buffers by range").
- `erhe::asset_store`: `Asset_store::get_item_headers()` (key, kind, target,
  stamp and payload size of every item in one read of the item table) and
  `Asset_store::open(path, mode, out_error)`, which hands the reason of a
  failed open to the caller.
- `erhe::asset_store`: `Write_transaction::set_info()` replaces the info of a
  held item (`doc/erhe/asset_store.md`).
- `erhe::item`: `make_random_gltf_uid()`.
- `erhe::gltf`: `make_derived_gltf_uid(std::string_view seed)` (`gltf_uid.hpp`)
  and `is_transparent_import_root(uint64_t flag_bits)` (`gltf_item_flags.hpp`).
- `erhe::asset_store`: `Asset_store::close_payload_handles()`: a
  `prepared_read_only` store keeps the payload each read connection read
  last open between reads until this call (`doc/erhe/asset_store.md`
  "Reading payloads").
- `erhe::gltf`: `Gltf_buffer_reader::close()` (default: nothing), called
  for each named buffer by `close_source_files()`.
- `erhe::graphics`: texture properties (`doc/erhe/graphics.md` "Texture
  properties"): `Texture_properties`, `Texture_transfer_function`,
  `Texture_normal_encoding`, `Texture_use`, `Texture_use_slot`,
  `derive_texture_properties()` and their text forms in
  `texture_properties.hpp`; `Texture::transfer_function_property`,
  `normal_encoding_property`, `generate_mipmaps_property`,
  `wrap_u_property`, `wrap_v_property`, `get_texture_properties()` and
  `set_texture_properties()`; `Ktx2_normal_layout` with
  `Image_loader_ktx2::set_normal_layout()` and the `normal_layout` argument of
  `transcode_ktx2_basis_to_raw_blocks()` (default `detect`, the behaviour
  before).
- `erhe::gltf`: `ERHE_texture_properties` read and written
  (`Gltf_decoded_image::texture_properties`, `texture_properties_stored`);
  Texture items (`doc/erhe/gltf.md` "Texture items"):
  `Gltf_export_arguments::texture_item_provider`, `make_texture_item_meta()`,
  `parse_texture_item_meta()`, `Gltf_texture_item_meta` and
  `Gltf_export_texture_statistics::texture_item_count`; a reader-backed
  `Gltf_image_source` (`reader`, `reader_offset`, `is_reader_backed()`).
- `erhe::gltf`: Raytrace BVH items (`doc/erhe/gltf.md` "Raytrace BVH
  items"): `write_raytrace_bvh_item()` and `Gltf_raytrace_bvh_item`,
  `Gltf_item_reference` and `Gltf_mesh_item_reference::raytrace_bvh` (an
  export writes a primitive's `ERHE_raytrace_bvh` against the BVH item's
  buffer), and `Stored_bvh_use` / `Gltf_parse_arguments::stored_bvh_use`
  (a parse that reads no `ERHE_raytrace_bvh`).
- `erhe::primitive`: `derive_triangle_soup()` / `Derived_triangle_soup` (the
  triangles a geometry-normative shape's content build derives with its
  normal style) and `prepare_derived_primitive_for_export()` (the prepared
  core of them; `doc/erhe/primitive.md` "Derived triangles").
- `erhe::primitive`: a prepared core carries the anisotropy control stream
  (`custom_attribute_aniso_control`) when its source does; derived
  triangles always carry it and COLOR_0. `mesh_from_triangle_soup()` reads
  the stream into `corner_aniso_control`.
- `erhe::gltf`: the vertex attribute `_ANISO_CONTROL` is written and read as
  `custom_attribute_aniso_control`.
- `erhe::gltf`: `Gltf_export_arguments::mesh_item_provider` is asked for
  geometry-normative primitives too; one written against an item carries no
  `ERHE_geometry`.
- `erhe::gltf`: mesh items (`doc/erhe/gltf.md` "Mesh items"):
  `write_mesh_item()` and `Gltf_mesh_item` (one prepared primitive as a
  payload plus a self-contained JSON meta), `Gltf_mesh_item_reference` and
  `Gltf_export_arguments::mesh_item_provider` (an export writes a primitive
  against an item buffer uri, with no bytes and no preparation;
  `Gltf_export_prepared_statistics::mesh_item_count`), and
  `Gltf_buffer_reader`, `Gltf_buffer_resolver` and
  `Gltf_parse_arguments::buffer_resolver` (a parse, from a file or from
  memory, reads named external buffers by range like buffer files). A GLB
  without a BIN chunk now resolves its external buffers.
- `erhe::asset_store`: new library (`doc/erhe/asset_store.md`): `Key`,
  `Key_hash`, `Content_hasher` (XXH3-128), `Key_builder`, `Item_kind`,
  `Item_data`, `Item_info`, `Source_record`, `Prepared_scene_record`,
  `Asset_store` (`open()` with `Open_mode`, reads, `put()`, `remove()`,
  `copy_item_to()`, `vacuum()`, records) and `Write_transaction`; SQLite and
  xxHash become dependencies.
- `erhe::item`: `Item_flags::world_space`, a derived and transient bit
  (not serialized; `set_flag_bits()` refuses it): every node from the scene
  root to the item has the identity transform. `erhe::scene::Xformable`
  writes it on each transform update; `Xformable::world_space_property` is
  its read-only computed property. `Item_base::set_derived_flag_bit()` no
  longer bumps the item mutation serial for a transient bit.
- `erhe::scene_renderer`: `Shader_bool::WORLD_SPACE_VERTICES`
  (`ERHE_WORLD_SPACE_VERTICES`), `Vertex_space`, `get_vertex_space(const
  erhe::scene::Mesh&)`, `get_vertex_space(Draw_mobility)`,
  `get_draw_mobility()` and `Draw_mobility::world_space`: world-space
  meshes draw in lists of their own with variants that skip
  `world_from_node`.

- `erhe::scene_renderer`: `Light_filter` (`muted_flag_bits`,
  `solo_flag_bits`), `Light_count_limits::filter`, `has_solo_light()` and
  `is_light_shaded()`; `Light_set::resolve()` and
  `compute_light_layer_partition()` leave muted lights out, and while a light
  is solo, every light that is not (doc/erhe/scene_renderer.md "Muted and solo
  lights").
- `erhe::renderer`: `Primitive_renderer::Cone_lines` (`all`, `edges`) and the
  `add_cone()` parameter `lines` (default `all`); `edges` draws only the rim
  circles and the silhouette generatrices.
- `erhe::renderer`: `Primitive_renderer::Sphere_lines` (`all`, `silhouette`)
  and the `add_sphere()` parameter `lines` (default `all`); `silhouette`
  draws only the view silhouette circle.
- `erhe::graphics`: SPIR-V cache records: `Spirv_cache_record`,
  `Spirv_cache::get_key()`, `get_module()`, `has_record()`, `get_record()`,
  `put_record()`, `Spirv_cache_module_stats`, `get_module_stats()`,
  `put_module_stats()`; `get_spirv_tools_version()`;
  `Graphics_config::spirv_cache_records` (`auto`, `on`,
  `off`); `Shader_program_module::cache_key`; `optimize_spirv()` and
  `make_report_stage()` (a recorded stage from a cache entry and its record)
  in `shader_variant_report.hpp`. A shader variant browser recording takes cached
  stages that carry a record instead of compiling them.
- `erhe::scene_renderer`: `Overdraw_view_state::collect()`: the statistics of
  one completed frame, for a view that counts a single frame.
- `erhe::primitive`: `transform_triangle_soup()`: move a soup's vertices into
  the space a transform maps them to.
- `erhe::primitive`: `bake_prepared_primitive_transform()` and
  `Bake_transform_result`: move a prepared export core into the space a
  transform maps it to (positions, normals, tangents, winding), recomputing
  its hash, bounds and BVH.
- `erhe::gltf`: `Gltf_export_world_bake` and `Gltf_export_arguments::world_bake`
  (the world-space bake of static meshes under one node);
  `Gltf_export_prepared_statistics::world_bake_mesh_count`,
  `world_bake_placeholder_count`, `world_bake_primitive_count`,
  `world_bake_failed_count`.

- `erhe::gltf`: `Gltf_export_progress` (`gltf_export_progress.hpp`) and
  `Gltf_export_arguments::progress`: `export_gltf()` reports its stage
  (`Gltf_export_stage`) and per-stage counts, readable from any thread.
- `erhe::imgui`: `Imgui_windows::set_window_contents_disabled()` draws every
  window's contents disabled while set. `Imgui_renderer` installs the
  platform clipboard callbacks where `erhe::window::has_system_clipboard()`.
- `erhe::gltf`: `Gltf_export_arguments::default_lod_settings`, the LOD request
  of prepared soups whose primitives carry none.
- `erhe::window`: `has_system_clipboard()`, `set_clipboard_text()`,
  `get_clipboard_text()` (SDL desktop builds).
- `erhe::graphics`: raw BC KTX2 images: `ktx2_vk_format_bc5_unorm`,
  `ktx2_vk_format_bc7_unorm`, `ktx2_vk_format_bc7_srgb`;
  `write_ktx2_raw_blocks()` and `get_ktx2_raw_block_format()` take BC7 /
  BC5; `Image_loader_ktx2` passes raw BC blocks through when the transcode
  preference is `bc7` and refuses them otherwise; `Ktx2_block_target`.
- `erhe::gltf`: `Gltf_texture_export::ktx2_bc` / `ktx2_bc_uncompressed`,
  `is_bc_texture_export()`, `is_raw_block_texture_export()`,
  `is_uncompressed_texture_export()`, `get_ktx2_block_target()`.
- `erhe::graphics`: `Device::set_shader_program_observer()` /
  `notify_shader_program()`, `Shader_program_module`,
  `Shader_program_observer`: every program built from SPIR-V (compiled or
  from the `Spirv_cache`) is reported with the modules the device uses.
- `erhe::graphics`: `disassemble_spirv()`, `count_spirv_instructions()` and
  `get_shader_variant_stage_short_name()` (`shader_variant_report.hpp`);
  `Shader_variant_report::set_add_callback()` and `get_directory()`. The
  shader variant browser also writes each stage's source and preamble
  (`variants/<n>_<stage>.glsl`, `<n>_<stage>_preamble.glsl`) and lists them,
  the stage's `main_name` and the program's `includes` in
  `variants/manifest.json`.
- `erhe::graphics`: `Device::request_fragment_invocation_capture()` /
  `take_fragment_invocation_capture()` (`Fragment_invocation_capture`,
  `Fragment_invocation_range`; `fragment_invocation_capture.hpp`):
  fragment shader invocations per pipeline bind range of one frame, with
  pipeline statistics queries (Vulkan); `Device_info::pipeline_statistics_query`;
  `Shader_stages::get_variant_defines()`, `Shader_stages_create_info::get_variant_defines()` / `get_vertex_format_defines()`; `Shader_variant_report::find_program_id()`.
- `erhe::graphics`: `Shader_stages_create_info::define_constants`
  (`Shader_define_constants`, `Define_constants_kind`),
  `Shader_stages_create_info::find_define_constants()` and
  `get_define_value_expression()`: `final_source()` emits an enum-valued
  define as the constant naming its value, after the constants.
- `erhe::scene_renderer`: `Shader_key::get_define_constants()`, the named
  constants of the enum-valued int axes.
- `erhe::scene_renderer`: `Overdraw_count::cost` and the `Shader_int::OVERDRAW_WEIGHT`
  axis (emitted only for cost keys); `Shader_variant_cache::set_overdraw_weight_provider()`
  (`Overdraw_weight_provider`) and `get_overdraw_weight_serial()`;
  `Draw_list_color_resolution::weight_serial`; `Program_interface::add_program_defines()`.

- `erhe::primitive`: `Full_build_policy`; `Primitive_shape::set_full_build_policy()` /
  `get_full_build_policy()` (an `on_demand` shape's `prepare_real_raytrace()`
  builds from its soup when it has no Geometry); `Primitive::has_on_demand_full_build()`.
- `erhe::utility`: `Memory_budget_kind::finalize` (deferred mesh finalize
  working set); `Memory_budget_kind::count` is now 3.
- `erhe::gltf`: `image_reduction_cache.hpp` (`make_image_reduction_cache_key()`,
  `load_reduced_image()`, `store_reduced_image()`);
  `Gltf_device_options::texture_cache_directory`,
  `Gltf_image_residency::reduction_cache_directory`.
- `erhe::graphics`: `image_encoder.hpp` - `Block_encode_format`,
  `Image_reduction`, `get_reduced_byte_count()`, `reduce_rgba8_image()`
  (CPU mip chain, BC7 and ASTC 4x4 encoding, box-filter downscaling).
- `erhe::graphics`: `Texture_memory_class` / `Texture_create_info::memory_class`
  and `Texture::Memory_statistics::content_texture_count` /
  `content_byte_count`.
- `erhe::gltf`: `Gltf_texture_plan`; `Gltf_image_residency::plan_textures()`,
  `get_texture_plan()`, `texture_byte_budget`, `block_encode_format`;
  `Gltf_device_options::block_encode_format` and `texture_byte_budget`;
  `Gltf_decoded_image::reduction`; `Gltf_image_source::read_prefix()`.
- `erhe::graphics`: `estimate_texture_byte_count(const Texture_create_info&)`,
  the image byte estimate the process-wide texture memory statistics use.
  On Vulkan an image of 64 MiB or more now gets a dedicated allocation.
- `erhe::rendergraph`: `Rendergraph::execute()` runs only active nodes: a
  node is active when enabled and either without connected consumers or with
  an active consumer, evaluated by `Rendergraph::prepare_frame()` after the
  prepare hooks. `Rendergraph_node::is_active()` (main thread) reports the
  last evaluation and `Rendergraph_node::is_active_in_frame()` (render phase)
  the frame's copy; it replaces `Rendergraph_node::is_enabled_in_frame()`.
- `erhe::imgui`: `Performance_window::sample_gpu_timers()` reconciles and
  samples the GPU timer plots; the owner calls it where no thread creates,
  destroys or records `Gpu_timer`s (the editor: between render phases).
  `Performance_window::imgui()` no longer touches `Gpu_timer`s, and
  `Gpu_timer_plot` copies its timer's label (`refresh_label()`).

- `erhe::gltf`: `Gltf_data::errors`: why `parse_gltf()` produced nothing
  (the file could not be opened or read, or fastgltf rejected it).

- `erhe::scene`: `Light_layer::move_to_front()` moves a light of the layer
  to the front of `lights`, so it gets its type's first light set slot.

- `erhe::primitive`, `erhe::gltf`: stored LOD chains in the prepared glTF
  (`ERHE_mesh_lod`, doc/gltf_extensions/ERHE_mesh_lod.md; doc/plans/lod.md
  step 6). `erhe::primitive`: `Stored_lod_chain`,
  `validate_stored_lod_chain()`, `Prepared_primitive_data::lod` (settings
  and level table), `Triangle_soup::lod_index_data` (the level indices, read
  and released with the soup), `Stored_vertex_streams::lod_indices`,
  `Primitive_shape::load_stored_lod_chain()`, the
  `build_buffer_mesh_from_triangle_soup()` and
  `Primitive_render_shape::make_buffer_mesh()` overloads taking stored levels,
  `extract_soup_lod_vertex_data()`, `generate_soup_lod_chain()`,
  `Prepared_primitive_export::lod`, `Export_lod_source` and
  `make_export_lod_chain()`, `Shape_memory_statistics::triangle_soup_lod_index_bytes`.
  `make_prepared_meshes()` / `make_stored_meshes()` build the optimized
  variant with a stored chain and set `Primitive::lod_settings` from it;
  `make_prepared_optimized_render_shape()` uses a stored chain made with the
  requested settings instead of generating. `erhe::gltf`:
  `Gltf_export_prepared_statistics::lod_stored_count`, `lod_generated_count`,
  `lod_none_count`, `lod_ms`; `Gltf_prepared_mesh_statistics::lod_used_count`.
- `erhe::scene_renderer`: `Lod_cpu_selection` (`every_frame`, `on_demand`)
  with its `c_str()` and `Lod_frame_settings::cpu_selection`
  (doc/plans/lod_gpu_selection.md section 9, decisions 5 and 6): under the
  GPU classification, `on_demand` runs the CPU selection lanes only for a
  classification check's frame; `get_lod_level()`, the CPU command writer,
  `get_published_entry_lod_level()` and `get_lod_column_change()` then read
  the newest completed frame's GPU levels and per-column level changes.
  `Drawn_lod_level_source::retired`; `Lod_level_capture::levels_from_gpu`,
  `has_retired_frame` and `retired_frame_index`;
  `Lod_level_capture_entry::global_entry_index`.
- `erhe::scene_renderer`: `Cull_classification_check::lod_hysteresis_reset`:
  the frame a classification check records is a level of detail hysteresis
  restart point on both paths, in both `Lod_cpu_selection` modes.
- `erhe::scene_renderer`: level of detail selection for the shadow passes
  (doc/plans/lod_gpu_selection.md step 5): `Lod_view::sampling_view_key`
  (not part of `Lod_view::is_same()`), `Lod_shadow_kind` with
  `make_shadow_lod_key()`, `Lod_shadow_mode` and `Lod_column_change` with
  their `c_str()`, `Draw_list_scene::get_cull_view_lod_shadow_mode()` and
  `get_lod_column_change()`, the optional `lod_view` argument of
  `Draw_list_scene::add_point_light_cull_views()`,
  `Draw_list_renderer::get_projection_lod_view()`,
  `Shadow_renderer::Render_parameters::lod_sampling_view_key`,
  `cull_lanes::frustum_inside_lanes()`, `cull_lanes::shadow_lod_lanes()`
  and `cull_lanes::count_lod_level_changes()`,
  `Gpu_cull_classifier::get_view_lod_column_views_offset()` (the view
  block's column table), `Lod_level_capture_column::purpose`,
  `color_column_mask`, `changed_entries` and `change`, and
  `Lod_level_capture::template_views` with
  `Lod_level_capture_template_view`.
- `erhe::scene_renderer`: level of detail hysteresis
  (doc/plans/lod_gpu_selection.md step 4): `Lod_frame_settings::hysteresis_band`
  and `max_lod_hysteresis_band`; `cull_lanes::Lod_lane_view::coarsen_threshold2`,
  `cull_lanes::get_lod_coarsen_threshold2()`, `cull_lanes::Lod_history_frame`,
  `cull_lanes::match_lod_previous_columns()` and
  `cull_lanes::lod_previous_level_none`; the optional `previous_level`
  argument of `cull_lanes::select_lod_level()` and `previous_words` /
  `previous_nibble_shift` of `cull_lanes::lod_lanes()`;
  `Gpu_cull_classifier::lod_previous_levels_binding_point` (the
  classification's thirteenth storage block);
  `Lod_level_capture_column::previous_column` and
  `Lod_level_capture::history_restart_count` / `history_shift_count`.
- `erhe::scene_renderer`: CPU consumers of the selected level of detail
  (doc/plans/lod_gpu_selection.md step 3): `Draw_list_published_entry`,
  `Draw_list_scene::find_published_color_entry()`,
  `Draw_list_scene::get_published_entry_lod_level()` with `Drawn_lod_level`,
  `Drawn_lod_level_source` and `c_str(Drawn_lod_level_source)`;
  `Lod_level_counts` with `Draw_statistics::lod_counts`,
  `Retired_gpu_color_counts::lod_counts` and the optional `level_counts`
  argument of `Draw_indirect_buffer::update(const Draw_list&, ...)`;
  `Gpu_cull_classifier::lod_count_levels` and `lod_count_bytes_per_job`
  (the per-job level counts after the count slots);
  `Content_wide_line_level_edges`, `Content_wide_line_draw_lists`,
  `Content_wide_line_lod_view`, `Content_wide_line_feed::level_edges` and
  the `Content_wide_line_record` fields `first_level_edges`,
  `level_edge_count` and `color_entry`.
- `erhe::scene_renderer`: level of detail selection on the GPU
  (doc/plans/lod_gpu_selection.md step 2b): `Gpu_cull_classifier`
  `lod_templates_binding_point`, `lod_table_binding_point`,
  `lod_levels_binding_point`, `compact_lod_levels_binding_point`,
  `compact_lod_table_binding_point`, `lod_level_bytes_per_entry_group`,
  `lod_columns_per_word`, `job_filter_shift`, `job_lod_column_shift`,
  `job_lod_column_none`, `classify_storage_binding_points`,
  `compact_storage_binding_points`, `classify_storage_block_count`,
  `compact_storage_block_count`, `required_compute_storage_blocks`,
  `is_dense_binding_list()`, `get_view_lod_columns_offset()` and
  `get_job_lod_header_offset()`; `Cull_lod_level_mismatch` and the
  `Cull_classification_check` fields `lod_column_count`,
  `lod_level_count`, `lod_coarse_count`, `lod_mismatch_count`,
  `lod_mismatches` and `lod_region_bytes`.
- `erhe::scene_renderer`: automatic level of detail selection on the CPU
  (doc/plans/lod_gpu_selection.md step 2a): `cull_lanes::Lod_lane_view`,
  `cull_lanes::lod_lanes()`, `cull_lanes::select_lod_level()` and
  `cull_lanes::get_lod_template_level()`; `lod_column_none`,
  `max_lod_columns`, `max_lod_color_columns`;
  `Draw_list_scene::get_cull_view_lod_column()`,
  `Draw_list_scene::get_lod_level()` and the diagnostic
  `Draw_list_scene::request_lod_level_capture()` /
  `poll_lod_level_capture()` with `Lod_level_capture`,
  `Lod_level_capture_column` and `Lod_level_capture_entry`;
  `Draw_list_lod_levels` and the optional `lod_levels` argument of
  `Draw_indirect_buffer::update(const Draw_list&, ...)`.
- `erhe::scene_renderer`: level of detail selection data
  (doc/plans/lod_gpu_selection.md step 1): `Draw_list_entry::lod_table_index`
  and `lod_word` with `lod_table_index_none`, `make_lod_word()`,
  `decode_lod_word()` and `Lod_word_fields`; `Draw_list_bounds::max_axis_scale`
  and `set_max_axis_scale()`; `Lod_projection`, `Lod_view` and
  `Cull_view_tests::lod_view`; `Lod_selection` and `Lod_frame_settings`;
  `Draw_list_scene::get_lod_table()`, `get_lod_table_serial()`,
  `get_lod_chain_entry_count()`, `get_lod_frame_settings()`,
  `is_lod_active()`, `get_gpu_lod_table_write_count()` and
  `get_draw_list_serial()`; `Draw_list_renderer::get_color_lod_view()` and
  `Color_cull_view_parameters::lod_key`;
  `Gpu_cull_classifier::lod_table_bytes_per_row` and
  `get_view_lod_header_offset()`.
- `erhe::xr`: `Xr_session::locate_views()` fills each view's `width` and
  `height` (the view's swapchain extent).
- `erhe::scene_renderer`: the depth-only color sub-variant:
  `Color_sub_variant` (`standard`, `depth_only`), `Draw_color_parameters::sub_variant`,
  `Draw_list_renderer::Render_parameters::sub_variant` and
  `Draw_list_color_resolution::sub_variant`; the standard shader's
  `ERHE_VARIANT_DEPTH_ONLY_ALPHA_TEST` gate keeps an alpha-tested material's
  discard in its depth-only variant.
- `erhe::scene_renderer`: `Primitive_interface_settings::get_pass_color()`,
  the record color rule of the primitive record writers.
- `erhe::scene_renderer`: shader debug modes on the draw-list path:
  `Draw_color_parameters::shader_debug` and `shader_debug_layers` (the
  lists of those layers draw with that `SHADER_DEBUG` variant; empty: every
  layer), the same pair on `Draw_list_renderer::Render_parameters`,
  `Draw_list_color_resolution::shader_debug` (a resolution axis beside
  multiview and overdraw), and `apply_shader_debug_varyings()` (the debug
  varyings of a vertex format, which `Shader_key::derive()` applies when the
  key carries a debug mode). `SHADER_DEBUG != 0` no longer counts as reading
  the per-pass record fields: `standard.vert` / `standard.frag` drop the
  unread `v_line_width` varying.
- `erhe::primitive`: `Lod_chain::get_clamped_level()`.
- `erhe::primitive`: per-level LOD edge lines. `Lod_level::edge_line_vertex_range`
  and `edge_line_joint_range`; `Lod_chain_indices::edge_line_vertex_data`,
  `edge_line_joint_data`, `Level::first_edge_line_vertex`,
  `Level::edge_line_vertex_count` and `get_edge_line_vertex_count()`;
  `build_lod_edge_lines()`, `allocate_lod_edge_lines()`,
  `enqueue_lod_edge_lines()`; `edge_line_vertex.hpp`
  (`write_edge_line_endpoints()`, `Edge_line_face`, the edge-line endpoint
  and joint layout sizes). `make_lod_chain()` takes the edge-line
  allocations' ranges.
- `erhe::scene`: mesh level of detail control (`lod.hpp`): the attached value
  group `Lod` (`Lod.apply_lod` key; `mode`, `forced_level`, `bias`,
  `min_level`, `max_level`), `Lod_mode`, `c_lod_mode_enum_info`, `Lod_data`,
  `carries_lod()`, `read_lod()`, `resolve_lod()`, `get_forced_lod_level()`;
  `Lod_system` (`lod_system.hpp`), owned by each `Scene` and returned by
  `Scene::get_lod_system()`.
- `erhe::scene`: `Scene_host::on_mesh_lod_changed(mesh, Lod_data)`, a new pure
  virtual every `Scene_host` implements: the mesh's effective `Lod` record
  changed.
- `erhe::scene_renderer`: `Draw_list_scene::enqueue_set_lod()` and
  `get_mesh_lod()`: a mesh's `Lod` record, whose forced level selects the
  `Lod_chain` range its entries copy at registration.
- `erhe::primitive`: `Primitive::make_prepared_optimized_render_shape()`: a
  new optimized variant of a prepared primitive with an optional LOD chain,
  repacked from the core soup, returned for the caller to publish.
- `erhe::primitive`: mesh level of detail (`lod.hpp`): `Lod_settings` with
  `Lod_attributes`, `Lod_border`, `Lod_seams`, `Lod_fallback`; `Lod_level`,
  `Lod_chain` and `max_lod_levels`; `Lod_vertex_input`, `Lod_vertex_data`,
  `extract_lod_vertex_data()`, `remap_lod_vertex_data()`,
  `generate_lod_chain()`, `Lod_chain_indices`, `make_lod_chain()`;
  `Lod_totals`, `get_lod_totals()`, `reset_lod_totals()`, `log_lod_chain()`.
  `Buffer_mesh::lod_chain`, `Build_info::lod_settings` and
  `Primitive::lod_settings`. `build_buffer_mesh_from_triangle_soup()`,
  `Primitive_render_shape::make_buffer_mesh(const Buffer_info&)`,
  `make_optimized_render_shape()` and
  `make_optimized_render_shape_from_staged_build()` take an optional
  `const Lod_settings*` (null: no chain, unchanged behavior).
- `erhe::scene_renderer`: `Shader_bool::FLAT_DRAW_COLOR` (the
  `ERHE_FLAT_DRAW_COLOR` variant axis: an unlit palette color per draw),
  `Color_environment::flat_draw_color`,
  `Draw_list_renderer::Render_parameters::flat_draw_color` and
  `Forward_renderer::Draw_parameters::flat_draw_color`.

- `erhe::scene_renderer`: the PVS page streaming (doc/plans/pvs.md
  "Residency and streaming"): `pvs_residency.hpp` with
  `Pvs_streaming_settings` (`resident_pages`, `stream_radius_pages`),
  `Pvs_page_box`, `Pvs_placement`, `Pvs_residency_view` and `Pvs_residency`
  (the residency policy: `set_view()`, `take_request()`, `place()` and
  `commit(page, frame_index)`, an evicted slot usable only after the frames
  in flight); `Pvs_streaming_settings::clamped()` and its range constants;
  `pvs_page_streamer.hpp` with `Pvs_page_read`, `Pvs_page_streamer` (page
  reads on a task executor, one task at a time), `Pvs_page_upload`
  and `Pvs_page_upload_queue`; `Draw_list_scene::set_pvs_streaming_settings()`,
  `get_pvs_streaming_settings()`, `register_pvs_view()` and
  `get_pvs_streaming_status()` with `Pvs_streaming_status` and
  `Pvs_streaming_view_status`; `cull_lanes::Pvs_resident_pages`;
  `Pvs_query_cells::pages` and `slots`;
  `Gpu_cull_classifier::pvs_pages_binding_point` (8, the frame's page
  table, `cull_pvs_pages` in `cull_classify.comp`);
  `Draw_list_scene_create_info::executor` (`erhe::scene_renderer` links
  `erhe::task`).
- `erhe::scene`: `Pvs_database::is_page_stored()`, `has_resident_bits()`,
  `release_bits()`, `make_bits_resident()`, `bits_source_references()`,
  `read_page_words()`, `read_cell_words()`, `read_bits()`,
  `get_bits_hash()` (computed once by the constructor) and
  `count_pvs_words()` (the bits in memory or read by range from the bits
  source; `erhe::scene` links `erhe::file`).

- `erhe::scene`: `Pvs_bake_parameters::silhouette_tests` (rule 3 of the
  disocclusion bake, opt-in); `ERHE_pvs` writes it as
  `bake.silhouette_tests` (optional on read). `erhe::scene_renderer`:
  `Pvs_silhouette_tests` and `Pvs_face_geometry::silhouette_tests`,
  `Pvs_gap_pair`, `Pvs_side_gap_details` and `pvs_side_gap_details()`
  (trace diagnostics).

- `erhe::scene_renderer`: the potentially visible set bake's disocclusion
  passes (doc/plans/pvs.md "Bake" 5): `pvs_disocclusion.hpp` with
  `Pvs_face_geometry`, `Pvs_disocclusion_parameters` (the std430 parameter
  block), `make_pvs_disocclusion_parameters()`, `pvs_cone_rectangle()`,
  `pvs_map_level_size()`, `pvs_map_level_offset()`, `pvs_map_word_count()`,
  `pvs_bounds_vote()`, `Pvs_disocclusion_result`,
  `run_pvs_disocclusion_reference()` (the CPU reference of the pass chain),
  `build_pvs_disoccluded_map()`, `pvs_side_has_gap()`,
  `pvs_gap_slope_tolerance`, `pvs_gap_depth_epsilon` and
  `is_pvs_tile_disoccluded()`;
  `pvs_disocclusion_pipelines.hpp` with `Pvs_disocclusion_buffers`,
  `Pvs_disocclusion_timers` and `Pvs_disocclusion_pipelines`
  (`res/shaders/pvs_tiles.comp`, `pvs_stencil.comp`, `pvs_cones.comp`,
  `pvs_map.comp`, `pvs_vote.comp`, `pvs_trace.comp`,
  `erhe_pvs_disocclusion.glsl`); and
  `Draw_list_scene::get_published_pvs_entry_columns()`.
- `erhe::scene_renderer`: the potentially visible set bake's layered buffer
  (doc/plans/pvs.md "Bake" 4): `Shader_bool::VARIANT_PVS_DEPTH` and
  `VARIANT_PVS_ID` (appended after `USE_LIGHTMAP`); `Pvs_sub_variant`
  (`depth`, `id`) with `c_str()`; `Draw_list_resolutions::pvs` and
  `pvs_failed`; `Draw_pvs_face_parameters`, `Draw_list_scene::draw_pvs_face()`
  and `Draw_list_scene::supports_pvs_faces()`; `pvs_layers.hpp` with
  `pvs_layer_of_depth()`, `pvs_layer_front_depth()` and
  `Pvs_layered_interface`; `Program_interface::pvs_layered_interface` and
  the `pvs_layered` storage block at the new
  `pvs_layered_buffer_binding_point` (13) of the scene layout, declared by
  the PVS variants only (binding 13 is shared with `overdraw_count`).
- `erhe::scene_renderer`: the potentially visible set consumer
  (doc/plans/pvs.md "Runtime consumption"): `Pvs_culling` (`off`, `on`) with
  `c_str()`; `Draw_list_scene::set_pvs_database()`,
  `enqueue_set_pvs_database()`, `get_pvs_database()`,
  `set_pvs_stale_callback()`, `detach_pvs_database()`, `get_pvs_culling()` and
  `get_cull_view_pvs_counts()` with `Pvs_view_counts`;
  `Draw_list::pvs_columns`; `Cull_view_tests::pvs_query_min`,
  `pvs_query_max` and `has_pvs_query()`;
  `Draw_list_renderer::Color_cull_view_parameters::pvs_query_min` and
  `pvs_query_max`; `Pvs_gpu_database`; `cull_lanes::get_pvs_inverse_cell_size()`,
  `pvs_point_cell()`, `Pvs_query_cells`, `make_pvs_query_cells()` and
  `pvs_lanes()`; `Cull_classification_check::pvs_culled_cpu_count`,
  `pvs_culled_gpu_count` and `pvs_mismatch_count`;
  `Gpu_cull_classifier::pvs_database_binding_point`,
  `pvs_culled_binding_point`, `pvs_columns_binding_point`,
  `column_bytes_per_entry` and the `get_view_pvs_*_offset()` accessors.
- `erhe::scene`: `make_pvs_world_transform()`, `make_pvs_world_bounds()`
  and `compute_pvs_transform_hash(world_from_node, world_aabb)`.
- `erhe::scene`: `Pvs_bake_method` (`sampled`, `disocclusion`) with
  `c_str()` and `parse_pvs_bake_method()`, and
  `Pvs_bake_parameters::method`; `ERHE_pvs` carries it as `bake.method`.
- `erhe::gltf`: `generate_gltf_uid()` (`gltf_uid.hpp`), the generator the
  exporter assigns uids with, for callers that assign uids ahead of an
  export.
- `erhe::scene`: `Pvs_database` (`pvs_database.hpp`), the plain-data
  potentially visible set database: `Pvs_header`, `Pvs_bake_parameters`,
  `Pvs_column`, `Pvs_page_entry`, `Pvs_bits_source`, `Pvs_state`,
  `compute_pvs_transform_hash()`; cell and page indexing, the
  identity-to-column lookup, `validate()` and `mark_stale()`
  (doc/erhe/scene.md "Potentially visible sets").
- `erhe::gltf`: `Gltf_export_arguments::pvs_database` and
  `Gltf_data::pvs_database`: the exporter writes a ready database as the
  asset-root extension `ERHE_pvs` and the parser reads it back
  (doc/erhe/gltf.md "PVS items").
- `erhe::dataformat`: `convert()` writes `format_packed111110_vec3_unorm`
  (R in the low 11 bits) and `format_packed1010102_vec4_unorm`; converting to
  `format_8_vec4_srgb` writes the source alpha (it wrote blue).
- `erhe::scene_renderer`: the `FP16_PATHS` shader key axis
  (`Shader_int::FP16_PATHS`), `Fp16_path`, `fp16_paths_low_end_set`,
  `fp16_paths_all`, `set_fp16_paths_axis()`, `get_fp16_paths()`, and the
  `fp16_paths` field of `Forward_renderer::Render_parameters`,
  `Draw_parameters`, `Prewarm_parameters`, `Draw_list_renderer::Render_parameters`
  and `Color_environment` (doc/erhe/shader_variants.md "fp16 paths").
- `erhe::graphics`: `Device_info::shader_denorm_flush_to_zero_float16`,
  `shader_denorm_preserve_float16`, `shader_rounding_mode_rte_float16`,
  `shader_rounding_mode_rtz_float16` (Vulkan float controls properties).
- `erhe::graphics`: `Shader_variant_report_tools` and a `tools` parameter of
  `Shader_variant_report::add()`; the shader variant browser writes
  `variants/manifest.json` for `scripts/shader_analytics.py` and its pages
  render the `analytics.js` sidecar that script writes.

- `erhe::scene_renderer`: overdraw counting
  (doc/plans/overdraw_visualization.md): the `Shader_int::OVERDRAW` axis with
  `Overdraw_count` (off, shaded, rasterized; `res/shaders/erhe_overdraw.glsl`),
  `Program_interface::overdraw_count_block`
  at `overdraw_count_buffer_binding_point` (13),
  `Base_render_parameters::overdraw_count_buffer`,
  `Forward_renderer::Prepare_parameters::overdraw` /
  `Render_parameters::overdraw`, `Draw_color_parameters::overdraw` and
  `Draw_list_renderer::Render_parameters::overdraw`
  (`Draw_list_color_resolution::overdraw`), and `Overdraw_counter`,
  `Overdraw_view_state` and `Overdraw_statistics` (`overdraw_counter.hpp`;
  the statistics carry the mode they were counted with).

- `erhe::graphics`: `Graphics_config::spirv_optimization` (config version 4):
  every compiled shader stage runs through the SPIRV-Tools optimizer's
  performance passes (interface and debug info preserved; an optimized module
  that fails validation is not used), cached under its own `Spirv_cache` key.
  SPIRV-Tools and SPIRV-Headers are new dependencies with `ERHE_SPIRV`.
- `erhe::graphics`: `Graphics_config::shader_variant_browser_directory`
  (config version 5), `Shader_variant_report`, `Shader_variant_report_stage`
  and `Device::get_shader_variant_report()`: an HTML report of every program
  compiled from GLSL, with its sources and SPIR-V before and after
  optimization.
- `erhe::scene_renderer`: `Light_shading::automatic` (a `Light_count_limits`
  value: `compute_light_layer_partition()` resolves it to `clustered` when
  more than `automatic_clustered_light_count` (16) lights are active, else to
  `loops`) and `c_str(Light_shading)`. A partition that is `clustered` now
  ignores the limits' unshadowed counts itself, so a caller no longer sets
  them to `max_light_count` for clustered shading.
- `erhe::scene_renderer`: `Cull_frame_registry::has_frame_end_scenes()`.
- `erhe::primitive`: `Base_mesh_build` (`enums.hpp`);
  `Primitive_render_shape::install_deferred_base_mesh()`,
  `is_base_deferred()`, `claim_base_build_request()`,
  `prepare_deferred_base_mesh()`, `commit_deferred_base_mesh()`;
  `Primitive::make_prepared_meshes()` and `make_stored_meshes()` take a
  `Base_mesh_build`, `install_stored_build()` too.
- `erhe::primitive`: `Stored_vertex_stream_request`, `Stored_vertex_variant`,
  `Stored_vertex_streams` (`stored_vertex_streams.hpp`),
  `Triangle_soup_source::load_stored_vertex_streams()`,
  `Primitive::make_stored_meshes()` / `Primitive::Stored_build_result`,
  `Primitive_render_shape::install_stored_build()`, the `Primitive_raytrace`
  constructor from float positions and indices; `make_raytrace_geometry()`
  takes an optional prebuilt BVH.
- `erhe::gltf`: `Gltf_texture_export::ktx2_astc_4x4_uncompressed`,
  `is_astc_texture_export()`.
- `erhe::gltf`: `Gltf_gpu_vertex_formats`,
  `Gltf_export_arguments::gpu_vertex_formats` (export writes
  `ERHE_gpu_vertex_streams`), `Gltf_export_prepared_statistics::gpu_vertex_stream_count`
  / `gpu_vertex_stream_skipped` / `gpu_vertex_stream_ms`.
- `erhe::primitive`: `Packed_vertex_streams`, `pack_triangle_soup_streams()`.
- `erhe::dataformat`: `get_vertex_format_signature()`.
- `erhe::primitive`: `vertex_encoding_version` (`mesh_optimizer.hpp`).

- `erhe::primitive`: `Position_quantization` and `get_position_quantization()`
  (moved from `erhe::scene_renderer`); `Buffer_mesh::position_quantization`
  and `Buffer_mesh::texcoord_quantization`, the affines a build encoded the
  mesh with, which the decoders read.

- `erhe::primitive`: `Triangle_soup_source::references_file()` (virtual,
  false by default), `Primitive::rebind_triangle_soup_source()`,
  `Primitive::detach_triangle_soup_source()`,
  `Primitive_shape::detach_triangle_soup_source()`.
- `erhe::gltf`: `Gltf_export_arguments::written_layout`
  (`Gltf_export_written_layout`, `Gltf_export_written_primitive`,
  `Gltf_export_written_image`), `rebind_sources_to_written_file()`
  (`Gltf_rebind_result`), `is_same_file()`.

- `erhe::file`: `Positional_file_reader` (lock-free parallel positional reads through one handle).
- `erhe::primitive`: `Primitive(source, counts)` / `Primitive_shape(source, counts)`
  / `Primitive_render_shape(source, counts)` make a shape whose payload is
  read later; `Primitive::load_payload()`, `Primitive_shape::load_payload()`,
  `Primitive_shape::is_payload_pending()`; `Triangle_soup_source::load_prepared_data()`
  (virtual, null by default).
- `erhe::gltf`: `Gltf_parse_arguments::mesh_payload` (`Mesh_payload_load`:
  `in_parse` default, `deferred`), `Gltf_data::prepared_statistics`,
  `Gltf_data::source_files`, `finish_prepared_mesh_statistics()`,
  `close_source_files()`.

- `erhe::gltf`: `Gltf_image_source` can be file-backed (`file_path`,
  `file_offset`, `byte_length`, `file_size`, `file_write_time`) with
  `is_file_backed()`, `get_byte_count()` and `read()`; `parse_gltf` gives
  every image loaded from a file such a source and keeps no image bytes.
  `export_gltf()` returns an empty string when a source cannot be read.

- `erhe::utility`: `Memory_budget`, `Memory_budget_lease` and
  `Memory_budget_kind` - a thread-safe byte budget handing out move-only
  leases (one request larger than the capacity is granted while nothing else
  is leased), with per-kind statistics.
- `erhe::graphics`: `Buffer_transfer_queue::hold_until_drained(Memory_budget_lease&&)`
  keeps a lease until the watermark has passed every upload enqueued before
  the call.
- `erhe::gltf`: `Gltf_image_residency::set_memory_budget()` shares a
  `Memory_budget` for the decoded image bytes; `schedule_decodes()` takes a
  default argument.

- `erhe::file`: `write_file_via_temp(path, text)` and
  `write_file_via_temp(path, write)`: write through a temporary file in the
  target directory and replace the target with one rename only when the
  write completed; a failed write leaves the old file unchanged.
- `erhe::primitive`: `Triangle_soup_source`, `Triangle_soup_counts`,
  `Triangle_soup_reload_statistics` / `get_triangle_soup_reload_statistics()`;
  `Primitive_shape::set_triangle_soup_source()`, `get_triangle_soup_source()`,
  `release_triangle_soup()`, `is_triangle_soup_released()`,
  `has_triangle_soup()`, `get_triangle_soup_counts()`,
  `shares_resident_triangle_soup()`; `Primitive::release_triangle_soup()`;
  `Shape_memory_statistics::triangle_soup_released_count`;
  `Buffer_mesh::release_buffer_allocations()`.
- `erhe::raytrace`: `IGeometry::release_buffers()`.
- `erhe::gltf`: `Triangle_soup_reload` and
  `Gltf_parse_arguments::triangle_soup_reload` (record per-primitive reload
  sources).

- `erhe::graphics`: capped upload staging (doc/erhe/ring_buffer_memory.md
  "Upload staging cap"): `Device::allocate_upload_staging(target,
  byte_count, capacity_byte_count)` (an empty range when there is no room;
  a request larger than the cap gets a one-shot buffer while nothing else
  is staged), `Device::get_upload_staging_usage()` and
  `Upload_staging_usage`, `Ring_buffer_pool::allocate_upload_staging()` /
  `get_upload_staging_usage()`, and `Command_buffer::try_upload_to_buffer()`
  (`upload_to_buffer` staged through the cap; false when it must wait).
- `erhe::graphics`: raw block KTX2 support (`ktx2_container.hpp`:
  `Ktx2_container`, `parse_ktx2()`, `write_ktx2_raw_blocks()` with
  `Ktx2_raw_blocks_image` and `Ktx2_supercompression` (none / zstd),
  `transcode_ktx2_basis_to_astc_4x4()` with `Ktx2_color_space`,
  `is_ktx2_basis()`, `is_ktx2_raw_blocks()`); `Image_loader_ktx2` opens raw
  ASTC 4x4 KTX2 files (passed through, or decoded to RGBA8 with the ARM
  astc-encoder decoder) selected by the new `Astc_support` argument of
  `Image_loader::open()` / `Image_loader_ktx2::open()`;
  `Image_info::decode_path` (`Image_decode_path`).
- `erhe::dataformat`: `is_srgb()`.
- `erhe::gltf`: "Save for Quest" textures: `Gltf_texture_export`,
  `Gltf_export_arguments::texture_export` / `texture_statistics`,
  `Gltf_export_texture_statistics`; the `ERHE_texture_ktx2` asset-root
  extension (written and parsed); `Gltf_device_options::astc_support`,
  `Gltf_image_residency::astc_support`,
  `Gltf_image_residency::get_decode_path_counts()` and
  `Gltf_image_decode_path_counts`.
- `erhe::gltf`: `Gltf_image_residency::schedule_decodes()`,
  `is_decode_idle()`, `get_pending_byte_high_water()`,
  `default_max_decoded_bytes_in_flight` and the decode settings
  `transcode_format_preference`, `decode_executor`, `parallel_decode`;
  `Gltf_decoded_image::linear` and `decoded`;
  `Image_transfer::default_staging_capacity_byte_count` and
  `get_staging_capacity_byte_count()`.
- `erhe::graphics`: `Buffer_memory_statistics` and
  `Buffer::get_memory_statistics()` (process-wide live buffer capacity by
  creation usage: acceleration structure storage, acceleration structure
  build input, vertex / index, other); `Texture::get_estimated_byte_count()`;
  `Memory_budget::device_local_block_bytes` and
  `device_local_allocation_bytes` (Vulkan: VMA blocks and allocations in
  device-local heaps over every allocator);
  `Device_debug_state::ring_buffer_capacity_bytes` and
  `Ring_buffer_pool_usage::capacity_bytes`.
- `erhe::raytrace`: `Geometry_memory_statistics` and
  `IGeometry::get_memory_statistics()` (BVH nodes, primitive ids,
  precomputed triangles, a supplied BVH not yet consumed; the bvh backend
  reports them, the others zeros).
- `erhe::primitive`: `Shape_memory_statistics`,
  `Primitive_shape::add_memory_statistics()` and
  `Primitive_raytrace::add_memory_statistics()` (CPU bytes of a shape's
  soup, element mappings, prepared data, stored BVH and raytraces; shared
  objects counted once through a caller-owned set).

- `erhe::primitive`: `Primitive_shape::has_stored_bvh()`,
  `mark_prepared_data_stale()`, `is_prepared_data_current()`,
  `Prepared_primitive_export::retained_core`, `get_export_core()` and
  `Prepared_bvh_source::stored`. The prepared-data constructors of
  `Primitive`, `Primitive_render_shape` and `Primitive_shape` now take
  `std::shared_ptr<Prepared_primitive_data>` (was a pointer to const) and move
  its `bvh` into the shape; `Primitive_raytrace`'s soup constructor takes
  `std::unique_ptr<erhe::raytrace::Prebuilt_bvh>`. `get_geometry()` of a
  prepared shape uses the stored colocation, and
  `prepare_primitive_for_export()` retains a shape whose prepared data is
  current.
- `erhe::scene`: `Mesh::begin_optimized_variant_edit()` marks the
  primitive's prepared data stale; the `Mesh_primitive` count properties fall
  back to the soup counts while there is no `Geometry`.
- `erhe::gltf`: `Gltf_export_prepared_statistics::bvh_stored_count` and
  `retained_count`.

- `erhe::primitive`: `Primitive::make_prepared_meshes()` and
  `Primitive::is_prepared()` (the load build of a primitive with prepared
  mesh data), `Primitive_shape::make_prepared_raytrace()` and
  `Primitive_raytrace::get_bvh_source()`. The soup constructor of
  `Primitive_raytrace` is now
  `Primitive_raytrace(const Triangle_soup&, const erhe::raytrace::Prebuilt_bvh*)`
  (was `Primitive_raytrace(Triangle_soup&)`): it takes an optional stored
  BVH and maps triangle t to facet t.
- `erhe::primitive`: `Prepared_primitive_data`, `validate_prepared_core()`
  and `validate_vertex_points()` (`prepared_primitive.hpp`); the
  constructors `Primitive(soup, prepared_data)`,
  `Primitive_render_shape(soup, prepared_data)`,
  `Primitive_shape(soup, prepared_data)` and
  `Primitive_shape::get_prepared_data()`.
- `erhe::gltf`: `Gltf_parse_arguments::prepared_mesh_data_use`
  (`Prepared_mesh_data_use::use` by default) and
  `Gltf_data::prepared_mesh_statistics` (`Gltf_prepared_mesh_statistics`):
  the parse validates and attaches `ERHE_mesh_optimized` /
  `ERHE_mesh_topology` / `ERHE_raytrace_bvh` payloads.

- `erhe::primitive`: `prepare_primitive_for_export()`,
  `Prepared_primitive_export`, `Prepare_primitive_result`,
  `Prepared_bvh_source`, `compute_mesh_content_hash()` and
  `get_float_positions()` (`erhe_primitive/prepared_primitive.hpp`): the
  glTF prepared core and its `ERHE_mesh_optimized` / `ERHE_mesh_topology` /
  `ERHE_raytrace_bvh` payloads.
- `erhe::raytrace`: `hash_triangle_positions()`, `compute_triangle_hash()`
  and `bvh_v2_traversal_stack_size` (`prebuilt_bvh.hpp`).
- `erhe::gltf`: `Gltf_export_arguments::prepared_mesh_data`
  (`Prepared_mesh_data::none` by default), `executor` and
  `prepared_statistics` (`Gltf_export_prepared_statistics`).

- `erhe::raytrace`: BVH export and import (`erhe_raytrace/prebuilt_bvh.hpp`):
  `Prebuilt_bvh`, `Bvh_node_record`, `Bvh_build_quality`, `Bvh_source`,
  `get_prebuilt_bvh_backend()`, `get_prebuilt_bvh_library()`,
  `validate_prebuilt_bvh()`, and the `IGeometry` virtuals
  `get_triangle_hash()`, `get_triangle_count()`, `export_bvh()`,
  `set_prebuilt_bvh()`, `get_bvh_source()` and
  `get_prebuilt_bvh_rejection()` (implemented by the `bvh` backend; the other
  backends report them not available). The `bvh` backend's `cache/bvh`
  directory key is now the pinned `GIT_TAG` (`ERHE_BVH_LIBRARY_TAG`) instead
  of `git rev-parse` of the checkout.

- `erhe::primitive`: `Vertex_colocation`, the overload
  `mesh_from_triangle_soup(const Triangle_soup&, GEO::Mesh&, Element_mappings&, Vertex_colocation&)`
  that also returns the colocation the colocate path used, and
  `mesh_from_triangle_soup(const Triangle_soup&, std::span<const uint32_t> vertex_points, uint32_t point_count, GEO::Mesh&, Element_mappings&) -> bool`,
  which builds the mesh from a supplied colocation without `colocate()` or
  the geogram lock and returns false on invalid input.

- `erhe::graphics`: `Gpu_timer_result` (nanoseconds + recording frame id),
  `Gpu_timer::last_result_with_frame_id()` and the allocation-free
  `Gpu_timer::for_each_gpu_timer(const std::function<void(Gpu_timer&)>&)`
  (walks the live timers under the registry lock).
- `erhe::graphics`: `Device_info::workaround_view_mipmap_generation_ignores_view_min_level`,
  set by the OpenGL backend for the AMD driver on Windows: there
  `Blit_command_encoder::generate_mipmaps()` builds a texture view's mipmaps
  with one blit per level and layer; every other driver keeps
  `glGenerateTextureMipmap()`.
- `erhe::xr`: head pose override for scripted runs:
  `Headset::set_head_pose_override(const std::optional<Pose>&)` and
  `Xr_session::set_head_pose_override()` / `get_head_pose_override()`.
  While set, the head is posed from the given stage-space pose and the
  views keep the runtime's eye offsets and fovs (located in the view
  space and composed with the override) in `get_headset_pose()`,
  `locate_views()`, `render()` / `render_multiview()` and the submitted
  projection layer; `Frame_timing::head_pose_override` carries the value
  of each waited frame to its render side.
- `erhe::xr`: `Xr_session::request_display_refresh_rate(float)`,
  `get_display_refresh_rate()` and `get_display_refresh_rates()` (the
  offered rates, enumerated and logged with the current rate when the
  session begins) (XR_FB_display_refresh_rate);
  `Xr_instance::xrEnumerateDisplayRefreshRatesFB`,
  `xrGetDisplayRefreshRateFB` and `xrRequestDisplayRefreshRateFB`.
- `erhe::xr`: `Pose` moved to its own header `erhe_xr/pose.hpp` (included
  by `xr.hpp` and `frame_timing.hpp`), available in every
  `ERHE_XR_LIBRARY` configuration.
- `erhe::scene_renderer`: occlusion culling (doc/plans/occlusion_culling.md
  3b): `Retired_occlusion_counts::culled`, `Occlusion_view_check::culled`,
  `Cull_classification_check::occlusion_culled_count`,
  `Draw_occlusion_parameters::eye`, `Draw_list_renderer::get_color_view_eye()`,
  `Gpu_cull_classifier::get_view_occlusion_header_offset()`,
  `get_occlusion_eye_offset()`, `occlusion_indices_per_entry`.
- `erhe::scene_renderer`: the raster occlusion test (doc/plans/occlusion_culling.md,
  doc/erhe/draw_list_renderer.md Q6 "Occlusion test"): `Occlusion_culling`,
  `Draw_list_scene::add_occlusion_view()`, `draw_occlusion()`
  (`Draw_occlusion_parameters`), `get_retired_occlusion_counts()`
  (`Retired_occlusion_counts`), `record_frame_end()`,
  `request_occlusion_check()` / `poll_occlusion_check()` (`Occlusion_check`,
  `Occlusion_view_check`, `Occlusion_check_entry`),
  `get_occlusion_culling()`; `Cull_frame_registry::add_frame_end_scene()` and
  `record_frame_end()`; `Draw_list_renderer::get_color_clip_from_world()` and
  `add_color_occlusion_view()`; `Gpu_cull_classifier::is_occlusion_supported()`,
  the occlusion pipeline accessors and binding point constants.
- `erhe::graphics`: `Device_info::fragment_stores_and_atomics` (Vulkan
  enables `fragmentStoresAndAtomics` when the device has it).
- `erhe::scene_renderer`: GPU-generated commands for the draw-list color
  passes (doc/erhe/draw_list_renderer.md Q6 "GPU command generation"):
  `Color_command_selection`, `Command_selection_id`, `Gpu_command_key`,
  `Draw_list_scene::add_color_command_selection()` and
  `get_retired_gpu_color_counts()` (`Retired_gpu_color_counts`),
  `Draw_color_parameters::command_selection`,
  `Draw_list_renderer::add_color_command_selection()` and
  `Draw_list_renderer::Render_parameters::command_selection`,
  `Draw_statistics::gpu_generated`, `Cull_classification_check::
  color_job_count`, `Gpu_cull_classifier::max_job_filters` (the job table
  carries a filter index per job and a filter table instead of one filter).
- `erhe::graphics`: `Base_render_pipeline::get_pipeline_for()` takes an
  optional `Indirect_count_draw_support` that requests a variant able to
  draw prepared indirect count draws whatever the base pipeline declares;
  `erhe::scene_renderer::Draw_list_scene::draw_color()` requests it for the
  draw-list color pipelines.
- `erhe::scene_renderer`: `Cull_frame_registry::add_record_scene()` and
  `Cull_frame_registry::release_frame_records()` (render phase, once per
  frame after the frame's last draw-list pass; an application drawing
  draw lists calls it), and `Draw_list_scene::release_frame_records()`.
  The color passes of the draw lists (`Draw_list_scene::draw_color()`) bind
  the frame's shared records like the shadow passes under
  `Record_indexing::first_instance` (doc/erhe/draw_list_renderer.md "Record
  upload").
- `erhe::graphics`: explicit per-resource barriers (doc/erhe/graphics.md
  "Resource barriers"): `Command_buffer::texture_barrier(texture, [range,]
  usage_before, usage_after[, scope])` and
  `Command_buffer::buffer_barrier(buffer, usage_before, usage_after[, scope])`;
  `Buffer_usage_flag_bit` / `Buffer_usage_flag_bit_mask` (the accesses of a
  buffer barrier side); the stage qualifier bits `vertex_shader`,
  `fragment_shader`, `compute_shader` (and the `shader_stages` mask) in
  `Image_usage_flag_bit(_mask)` and `Buffer_usage_flag_bit(_mask)`; the
  `discard` modifier in `Image_usage_flag_bit(_mask)` (usage_before only:
  drop the contents, still order the named earlier accesses);
  `Barrier_scope` (`command_buffer`, `earlier_submissions`) with `c_str()`;
  `Texture_subresource_range`.
- `erhe::graphics`: present calibration cache (`present_calibration_cache.hpp`,
  doc/erhe/graphics.md "Present calibration cache"): `Present_calibration_key`
  and `query_present_calibration_key()` (Apple: CGDisplay identity and mode,
  NSScreen refresh range, window mode, OS build, GPU name, `Present_path`,
  `c_present_calibration_version`), `get_present_calibration_key_hash()`,
  `make_present_calibration_cache_path()`,
  `read_present_calibration_cache_file()` /
  `write_present_calibration_cache_file()` (`Present_calibration_cache_entry`),
  `Present_calibration_store` (with this session's calibrations per key),
  `Present_calibration_key_query`, `Present_calibration_state`,
  `Present_calibration_summary` and `Present_calibration_source`;
  `Device::get_present_calibration_state()`,
  `get_present_calibration_summary()`,
  `get_present_request_offset()`, `begin_present_calibration()`,
  `finish_present_calibration()`, `refresh_present_calibration_for_display()`
  and `remove_present_calibration_cache_entry()`; `Graphics_config` version 3
  field `present_calibration_cache` (environment override
  `ERHE_PRESENT_CALIBRATION_CACHE=0`);
  `Display_refresh_resolver::notify_presentation()`.
- `erhe::frame_pacing`: `Frame_pacer_tunables::deadline_ceiling_sustain_samples`,
  `Frame_pacer_tunables::deadline_ceiling_tolerance`,
  `Frame_pacer::is_deadline_offset_ceiling_sustained()`,
  `Frame_pacer::get_tunables()` and
  `Frame_pacing_observer::set_deadline_ceiling_callback()`.

- `erhe::graphics`: `Device::get_debug_state()` returns a
  `Device_debug_state` (open and unretired frames, uncompleted command
  buffers, queued completion handlers, ring buffer count, busy ring buffers
  and their bytes in use) for test isolation checks;
  `Ring_buffer_pool::get_usage()` (`Ring_buffer_pool_usage`) and
  `Ring_buffer::get_bytes_in_use()` feed it.
- `erhe::graphics`: `ERHE_GRAPHICS_API=metal4` selects the Metal 4 backend
  (`doc/erhe/metal4_backend.md`), which defines `ERHE_GRAPHICS_API_METAL4` in
  addition to the Metal family define `ERHE_GRAPHICS_API_METAL`.
- `erhe::graphics`: GPU-counted multi-draws prepared in a compute pass:
  `Indirect_count_draws` (`indirect_count_draws.hpp`, with
  `Indirect_count_draws_prepare_info`, `Indirect_count_draw_job`,
  `Indirect_count_index_buffer`, `Indirect_count_draw_set`),
  `Compute_command_encoder::prepare_indexed_indirect_count_draws()`,
  `Render_command_encoder::multi_draw_indexed_primitives_indirect_count(set,
  job_index)`, `Indirect_count_draw_support` and
  `Base_render_pipeline_create_info::indirect_count_draws`. Metal now reports
  `Device_info::use_draw_indirect_count` (an indirect command buffer encoded
  by a kernel); its older `multi_draw_indexed_primitives_indirect_count()`
  overload stays fatal (doc/erhe/graphics.md "Draw count from the GPU"). A
  frame may prepare any number of sets; `Indirect_count_draw_set::sequence`
  names the prepare and a set is drawn before the next prepare. The
  `erhe::scene_renderer` GPU culling prepares one set per shadow pass
  (`Draw_list_scene::prepare_gpu_shadow_pass()`).

- `erhe::scene_renderer`: `Shadow_fit_cache`, `Caster_extents_identity`
  (`caster_extents_identity.hpp`), `Shadow_bounds::extents_identity`,
  `Shadow_renderer::Render_parameters::fit_cache`, the trailing
  `fit_cache` / `caster_extents_identity` parameters of
  `Light_projections::apply()` (defaulted) and
  `Light_projections::light_fit_reused`, `light_fit_serials`,
  `fit_reused_count`: the per-light caster vertex rounding is reused while
  the light's view origin and the prepared caster extents are unchanged
  (doc/erhe/shadows.md "Shadow fit cache").

- `erhe::primitive`: `normalize_joint_weights()`,
  `quantize_joint_weights_unorm8()` and
  `include_vertex_in_joint_bounding_boxes()`: the builder writes `WEIGHTS_0`
  normalized (unorm8 summing to exactly 255) and builds the joint boxes from
  the same weights, so they bound every built skinned vertex
  (doc/erhe/primitive.md "Skinning weights").

- `erhe::scene_renderer`: `Draw_list_content_changes::skinned_changed_bounds`
  (old and new posed bounds of skinned shadow casters whose captured joint
  poses changed) and `Draw_list_object::published_pose`,
  `published_pose_aabb`, `has_published_pose`; the shadow map cache keeps
  passes in scenes with skinned objects (doc/erhe/shadows.md "Shadow map
  cache").

- `erhe::scene_renderer`: `Draw_list_content_changes` and
  `Draw_list_scene::get_published_content_changes()`: per publish, the old
  and new bounds of the shadow-list entries changed since the publish
  before it (or `unbounded`), the flags changes with their old and new bits,
  its base serial and the scene's process-unique
  instance; `Draw_list_scene::get_cull_view_tests()`; `Cull_view_kind` and
  `Cull_view_tests` (namespace scope, were private to `Draw_list_scene`)
  with `Cull_view_tests::is_same()`; `cull_lanes::reaches_view()` and
  `cull_lanes::View_reach_scratch`; `Draw_list_object::world_aabb` and
  `has_world_aabb`; `Shadow_draw_statistics::shadow_map_2d_draw_counts` and
  `point_cube_face_draw_counts` (cumulative draws per pass).

- `erhe::graphics`: `present_calibration_runner.hpp`
  (`IPresent_calibration_presenter`, `Present_calibration_probe_feedback`,
  `run_present_calibration`, `present_calibration_wait_until`): the
  backend-neutral present calibration (grid fit, request window search,
  deadline split) over clear-only probes a backend presents; Metal tier M
  and Vulkan tier W through `VK_GOOGLE_display_timing` (MoltenVK) run it at
  device init (doc/erhe/vulkan_backend.md "Surface and swapchain").
- `erhe::graphics`: `Display_presentation::update_granularity` (Metal: the
  window screen's NSScreen `displayUpdateGranularity`; 4.167 ms on a
  ProMotion panel, which refreshes only at its own ticks of that spacing) and
  `erhe::frame_pacing`: `Frame_pacer_tunables::refresh_granularity`: on a
  variable refresh display with a granularity the pacer locks its slots
  onto the display's ticks (doc/frame_pacing/algorithm.md deviation 26,
  claim C32).
- `erhe::graphics`: `Display_presentation` (`kind`, `minimum_refresh_interval`,
  `maximum_refresh_interval`, `fullscreen`),
  `Display_refresh_resolver::set_window_presentation`,
  `get_presentation`, `set_presentation_callback` and
  `Display_refresh_report::presentation`: how the window's display presents
  (fixed grid, or a variable refresh rate display driven fullscreen; Metal
  reads the NSScreen refresh-interval range, doc/erhe/metal_backend.md
  "Frame pacing").
- `erhe::frame_pacing`: `Present_display_kind` (`fixed_grid`,
  `variable_refresh`), `Frame_pacer_tunables::display` and
  `max_refresh_interval`, and
  `Frame_pacing_observer::set_display(Present_display_kind, double)`: the
  host declares an Adaptive-Sync display driven directly, which has no grid
  to track (doc/frame_pacing/algorithm.md deviation 24, claim C30).
- `erhe::primitive`: `Blending_class` (`opaque`, `alpha_tested`,
  `translucent`), `get_blending_class(Material_blending_mode)`,
  `get_blending_class(const Material*)` (no material classifies as opaque),
  `blending_class_draw_order` and `c_str(Blending_class)`: the draw order
  class of a blending mode (doc/erhe/primitive.md "Blending classes").
- `erhe::scene_renderer`: `Blending_mode_policy::alpha_tested_primitives_only`,
  `Draw_blending_selection::alpha_tested_only`,
  `is_blending_class_selected(Draw_blending_selection, Blending_class)` and
  `Shader_key::get_blending_class()` (doc/erhe/scene_renderer.md "Draw order
  of the blending classes").

- `erhe::scene_renderer`: `Light_cluster_binner` input layout adds per-slot
  spot cones (axis * sin, cot) after the light spheres; the lists cone-cull
  closed clusters (doc/erhe/scene_renderer.md `Light_cluster_binner`).
- `erhe::scene_renderer`: selectable specular anti-aliasing of the
  anisotropic BRDF (doc/erhe/scene_renderer.md "Specular anti-aliasing").
  `Specular_anti_aliasing` (`off`, `normal_kernel`, `finite_difference`)
  and the `Shader_int::SPECULAR_ANTI_ALIASING` variant axis;
  `set_specular_anti_aliasing_axis(Shader_key&, Specular_anti_aliasing)`
  sets it on the keys whose shader calls `anisotropic_brdf()` only (after
  the force masks, in the draw, prewarm and draw-list paths alike), and
  `get_specular_anti_aliasing(const Shader_key&)` reads it. New `specular_anti_aliasing` members (default
  `normal_kernel`) in `Forward_renderer::Render_parameters`,
  `Draw_parameters` and `Prewarm_parameters`,
  `Draw_list_renderer::Render_parameters` and `Color_environment`. Shader
  side: `anisotropic_brdf()` (`erhe_bxdf.glsl`) takes the kernel roughness
  as a new last argument and no longer takes a derivative;
  `specular_anti_aliasing()` is replaced by
  `specular_aa_kernel_from_normal_derivatives()`,
  `specular_aa_begin_fragment()` and `specular_aa_light_kernel()`. The
  default changes the look: `finite_difference` reproduces the previous
  kernel (8-bit identical with one directional light on the default scene;
  with a spot or point light it differs along silhouettes and the `N_dot_L`
  terminator, where the previous derivative was undefined), while
  `normal_kernel` adds no kernel on flat-shaded faces.

- `erhe::scene_renderer`: GPU light binning (doc/plans/clustered_lights.md
  phase 3). `light_cluster_gpu_binner.hpp`: `Light_cluster_gpu_binner`
  (the compute pipeline of `res/shaders/light_cluster_bin.comp`;
  `dispatch()`, `is_supported()`, `request_check()` / `poll_check()`),
  `Light_cluster_binning` (`cpu`, `gpu`) and `c_str()`,
  `Light_cluster_stats`, `Light_cluster_view_state` (`retire()`,
  `set_cpu_stats()`, `get_stats()`, `get_gpu_time_ns()`),
  `Light_view_binning`, `Light_cluster_check`, `Light_cluster_view_check`,
  `Light_cluster_mismatch`, `Light_cluster_check_state`.
  `Light_cluster_binner::prepare()` / `bin_prepared()` (the grid and fp32
  inputs, then the CPU tests; `bin()` does both), `get_capacity()`,
  `get_binned_light_count()`, `get_input_byte_count()` / `write_inputs()`,
  `get_fixed_list_stride()` / `get_fixed_byte_count()`,
  `get_cluster_category_counts()`; `c_light_cluster_bin_header_uvec4_count`.

- `erhe::scene_renderer`: clustered light shading (doc/plans/clustered_lights.md
  phase 2). `Light_shading` (`loops`, `clustered`);
  `Light_count_limits::max_light_count` (bound on the shaded total) and
  `Light_count_limits::light_shading`, carried by
  `Light_layer_partition::light_shading` (which gains a defaulted
  `operator==`); `set_light_partition_axes(Shader_key&, partition)` sets
  the six `LIGHT_COUNT_*` axes (loops) or the new `Shader_bool::
  LIGHT_SHADING_CLUSTERED` axis (clustered). `light_cluster.hpp`:
  `Light_cluster_config` (tile size, slice count, capacity),
  `Light_cluster_grid`, `Light_cluster_view`, `Light_cluster_binner`,
  `c_light_cluster_header_uint_count`, `get_single_cluster_byte_count()`,
  `write_single_cluster()`. `Light_view_buffers` and
  `Light_projections::view_buffers`; `Light_buffer::write_view()` writes a
  view's light array and cluster lists once per frame, which `update()`
  then binds. `Light_interface::light_cluster_block` (`light_cluster.data[]`,
  binding `light_cluster_buffer_binding_point` = 10) and
  `Light_interface::cluster_config`; the `cluster_*` grid fields of the
  `light_block` header. `Program_interface_config::light_cluster`.
  `Shadow_renderer::get_light_buffer()`. `get_cluster_slot_end()`; shader
  prototypes get the define `ERHE_LIGHT_CLUSTER_HEADER_UINT_COUNT`.

- `erhe::scene_renderer`: `Shadow_map_cache` and
  `Shadow_renderer::Render_parameters::map_cache`: `draw()` keeps the
  shadow passes (2D layers, cube faces) whose light, matrix and frame
  configuration are unchanged (doc/erhe/shadows.md "Shadow map cache");
  `Shadow_draw_statistics::shadow_map_2d_cached`, `point_cube_cached_faces`
  and `cached_pass_count` report them. `Draw_list_scene::
  get_published_content_serial()` and `has_published_skinned_objects()`.

- `erhe::math`: `Viewport::operator==` (defaulted).

- `erhe::frame_pacing`: `Clock_record` (claim C29): a cadence's clock
  samples with each frame's work; `Frame_pacer_tunables::clock_record_work_band`
  (1.5) - the upshift test judges N-1 at the clocks of a similar workload
  only. `Frame_pacer::get_upshift_state()` / `Upshift_state`: the upshift
  path's dwell, last stage time and the clocks N-1 is judged at
  (telemetry).

- `erhe::frame_pacing`: `Frame_time_record::gpu_idle_time` and
  `gpu_service_time()`: the GPU idle gap inside a frame's span (Vulkan: the
  frame bracket's gap between the upload submit and the presenting submit)
  and the span without it. `Frame_pacing_observer` passes `on_gpu_done` the
  service time as the GPU duration.

- `erhe::frame_pacing`: `Frame_time_record::release_wait_time(release)`
  (claim C28): the involuntary waits between a frame's release and its
  submit (FR5 clamp, join, acquire, fence). `Frame_pacing_observer` passes
  `on_gpu_done` the chain latency without them, and `Frame_pacer` keeps a
  cadence's latency window for the current visit only (a cadence change
  clears it and seeds a floor until the visit has `cold_start_seed_frames`
  samples).
- `erhe::frame_pacing`: `Frame_pacer_tunables::clock_settle_time` (claim
  C27): the clock records hold each cadence's steady clock - samples start
  that long after the cadence's first GPU end; frames delivered after their
  cadence was left and frames that ran a pre-warm are not recorded.
  `Deadline_offset_setup::upshift_prewarm` now applies without a calibrated
  deadline, and `Present_calibration::prewarm_seconds_per_iteration` is
  measured even when the calibration is not valid.
- `erhe::frame_pacing`: GPU pre-warm before an upshift (claim C26):
  `Schedule_decision::prewarm_seconds`, `Frame_pacer_tunables::upshift_prewarm_seconds`
  / `upshift_prewarm_frames` / `upshift_prewarm_clock` /
  `upshift_prewarm_max_frac`, `Deadline_offset_setup::upshift_prewarm`.
  `erhe::graphics`: `Device::set_present_prewarm()` /
  `get_present_prewarm()`, `Present_calibration::prewarm_seconds_per_iteration`
  (the Metal backend runs the pre-warm in tier M).
- `erhe::frame_pacing`: `Frame_time_record::gpu_clock_ratio` /
  `cpu_clock_ratio` and the matching arguments of `Frame_pacer::on_gpu_done`
  (0.0: not measured): the GPU's and the CPU's average active clock over a
  frame as a ratio of its maximum. The upshift test predicts the stage
  times at the next shorter cadence from the work at the clocks measured
  there (claim C25). The Metal backend measures them in tier M (IOReport).
- `erhe::graphics`: `Thermal_state`, `get_thermal_state()` and
  `start_thermal_state_logging()` (`thermal_state.hpp`): the machine's
  thermal state (Apple: `NSProcessInfo.thermalState`, unknown elsewhere),
  logged at device init and on every change.
- `erhe::graphics`: `Present_calibration` / `Present_calibration_sample`
  (`present_calibration.hpp`) and `Device::get_present_calibration()` /
  `set_present_calibration()`: the request window and deadline of a
  presentation path that honors target present times, measured at device
  init. The Metal backend measures them in tier M and requests its presents
  at the calibrated offset.
- `erhe::frame_pacing`: `Deadline_offset_setup` and
  `Frame_pacing_observer::set_deadline_offset()` (replacing
  `set_deadline_offset_source()`): the source plus a host-measured initial
  deadline offset and estimate ceiling for a given refresh period;
  `Frame_pacer_tunables::deadline_offset_max` (absolute ceiling, 0.0: the
  fraction of T).
- `erhe::frame_pacing`: `Present_queue_kind` (`dropping`, `fifo`) and
  `Frame_pacer_tunables::present_queue` / `Deadline_offset_setup::present_queue`:
  on a FIFO queue the in-flight anchor follows every in-flight target.
  `Frame_pacer_tunables::cadence_min_samples` (30): the predictive downshift
  now judges the current cadence by the stage times and pressure of the
  frames scheduled at it (cleared on each cadence change).
- `erhe::graphics`: `Device::is_present_target_time_honored()`: true when the
  presentation path displays an image at the first refresh at or after its
  target present time and takes it at its GPU end. The Metal backend
  resolves frame pacing tier M (`Frame_pacing_tier::full`: presented-handler
  feedback and present wait, `presentDrawable:atTime:` targets, the GPU frame
  bracket) for `frame_pacing_tier` "w", and returns true there; elsewhere
  false.
- `erhe::frame_pacing`: `Frame_pacer_tunables::upshift_quantile` (0.9): the
  upshift dwell allows that share's complement of its frames inside the
  hysteresis band below the next cadence's period. The in-flight anchor now
  follows the in-flight frames' target slots (bounded by their cadence),
  removing a slot-collision limit cycle after a cold-start miss.
- `erhe::frame_pacing`: `Deadline_offset_source` (`fixed`, `estimated`) and
  the `Frame_pacer_tunables` that drive the estimated presentation deadline
  offset (`deadline_offset_source`, `deadline_offset_max_frac`,
  `deadline_evidence_band`, `deadline_evidence_min_late`,
  `deadline_offset_decay`); `Frame_pacer::get_deadline_offset()`,
  `Frame_stats::deadline_offset`,
  `Frame_pacing_observer::set_deadline_offset_source()`. The FR5 wait id
  now also counts the images a deadline offset of one or more cadence
  periods holds in the queue (unchanged with the fixed 2.5 ms offset).
- `erhe::graphics`: `Blit_framebuffer_region` and
  `clip_blit_framebuffer_region()`. `Blit_command_encoder::blit_framebuffer`
  now has one contract on every backend: an unscaled copy of `source_size`
  texels at `source_origin` to `destination_origin`, clipped to both
  attachments, converting between their formats. Implemented on Metal (copy,
  or a draw between formats) and on Vulkan for offscreen render passes
  (`vkCmdBlitImage`); OpenGL passed `source_size` as the end coordinates and
  now uses the clipped rectangle.
- `erhe::graphics`: `Display_refresh_resolver::skip_calibration()`: ends the
  init calibration before it starts for a backend without one (logged at
  info level; `abort_calibration()` stays the failure path). The Metal
  backend now resolves frame pacing tier S (display-synced layer, three
  drawables) and stamps the acquire, fence wait and present records.
- `erhe::graphics`: `Device_info::texture_heap_size`, the descriptor count of
  the texture heap array: `max_texture_heap_size` bounded by the device's
  descriptor limits (Vulkan: `maxPerSetDescriptors`). `Texture_heap` caps its
  `max_textures` to it (it was required to be `<= max_texture_heap_size`).
- `erhe::graphics`: `Device_info::use_constant_alpha_color_blend_factors`:
  `Blending_factor::constant_alpha` / `one_minus_constant_alpha` are valid as
  rgb blend factors (Vulkan portability subset `constantAlphaColorBlendFactors`).

- `erhe::scene_renderer`: `Shader_debug::base_color` (37, "Base Color
  (resolved)"): the resolved base color the BxDF receives (material input
  source, factor, vertex color and base color texture multiplied), unlit.
- `erhe::graphics`: `Display_refresh_resolver` (`display_refresh_resolver.hpp`)
  with `Display_refresh_report`, `Display_refresh_source`,
  `Display_refresh_mode` and `Display_time_sample_source`, owned by `Device`
  (`Device::get_display_refresh_resolver()`,
  `Device::get_display_refresh_report()`): resolves the display refresh
  period the frame pacer runs on from the window's display mode, the
  swapchain timing query (`refreshDuration` / `refreshInterval`, re-read on
  a timing properties counter change) and an init calibration that measures
  the display with a dedicated clear-only swapchain at device init (free
  run, then plain FIFO; GPU frame end deltas), logging every source
  (`erhe.graphics.display_refresh`). `Device::set_display_refresh_duration_seconds`
  is the resolver's output, no longer set by the swapchain directly;
  `Device::is_display_refresh_calibrating()` reports a running calibration.
  `Display_refresh_policy` with `Display_refresh_resolver::set_policy()` and
  `parse_display_refresh_policy()`: the graphics config keys
  `display_refresh_source` (auto, window, vulkan, calibration, override) and
  `display_refresh_override_hz` choose the deciding source or an explicit
  rate (`Graphics_config` version 2). One warning whenever two known sources
  disagree beyond tolerance.
- `erhe::window`: `Context_window::get_display_refresh_period_seconds()`,
  `get_display_name()`, `register_display_changed_callback()` (SDL:
  called on `SDL_EVENT_WINDOW_DISPLAY_CHANGED` and the display mode change
  events) and `enumerate_displays()` with `Display_info`
  (`display_info.hpp`: every display, its current mode, the primary flag and
  which one hosts the window; logged when the SDL window opens). GLFW and
  the null window report nothing.

- `erhe::frame_pacing`: `Slop_servo_pacer::get_cadence()` and
  `get_cadence_period()` (the loop period the servo paces against: the
  tracked plant loop period, at least one refresh period) and
  `Slop_servo_tunables::cadence_smoothing`. The overshoot reference and the
  sleep clamp are the cadence period instead of one refresh period, so the
  servo also paces loads heavier than a refresh period;
  `set_refresh_period()` restarts the cadence estimate.

- `erhe::primitive`: `optimize_indexed_mesh_cached(streams, indices,
  vertex_format, options, cache_directory, result)`, the filesystem-cached
  form of `optimize_indexed_mesh()` (a hit replays the stored remaps into the
  same streams, indices and remaps without running meshoptimizer), and
  `Buffer_info::mesh_optimize_cache_directory` (empty by default), through
  which the geometry-path optimized variant of
  `make_optimized_render_shape_from_staged_build()` is cached.
  `optimize_triangle_soup_cached()` now uses the same cache; its entries
  are format version 3, so older entries miss once and are rewritten.

- `erhe::graphics`: `Render_command_encoder::multi_draw_indexed_primitives_indirect_count(
  primitive_type, index_type, indirect_offset, count_buffer, count_offset,
  max_draw_count, stride)` (the multi-draw with a GPU-read draw count: Vulkan
  `vkCmdDrawIndexedIndirectCount`, GL `glMultiDrawElementsIndirectCount`;
  fatal on Metal and the null device) and `Device_info::use_draw_indirect_count`
  (Vulkan: `VK_KHR_draw_indirect_count` enabled on a device with native
  multi-draw indirect; GL 4.6; false on Metal and the null device).

- `erhe::scene_renderer`: GPU command generation of the shadow passes
  (`doc/plans/culling.md` phase 6). `Shadow_command_selection` and
  `Draw_list_scene::set_shadow_command_selection(frame_index, selection)`
  (`Shadow_renderer::fit()` calls it), with which a frame whose slot records
  `Cull_classification::gpu` generates the shadow passes' commands on the GPU
  (`res/shaders/cull_compact.comp`) and `draw_shadow()` draws them with the
  count draw; `Gpu_cull_classifier` constants and accessors of the compaction
  (`compact_*_binding_point`, `compact_workgroup_size`,
  `template_bytes_per_entry`, `job_bytes`, `job_command_alignment`,
  `count_bytes_per_job`, `get_compact_bind_group_layout()`,
  `get_compact_bits_pipeline()`, `get_compact_pipeline()`,
  `get_job_buffer()`, `get_bits_buffer()`, `get_command_buffer()`,
  `get_count_buffer()`, `get_job_*_offset()`);
  `Shadow_command_selection` carries the drawing `Primitive_buffer`, whose
  record capacity (`Draw_list_scene::get_records_per_chunk()`) both the job
  table and the draws cut chunks with; a GPU-command pass counts no entries
  on the CPU: `Draw_list_scene::has_gpu_shadow_commands(frame_index)`,
  `get_retired_gpu_shadow_counts()` (`Retired_gpu_shadow_counts`,
  `Gpu_shadow_view_counts`: per view drawn / filtered of the newest retired
  frame) and `Shadow_draw_statistics::gpu_counts_frame_index` (the entry and
  culled counts are that retired frame's, frames in flight late);
  `Draw_indirect_buffer::is_index_count_clamped()` (Shadow_renderer keeps the
  CPU commands while the debug clamp is on); `Gpu_cull_classifier::split_uint64()`;
  `Cull_classification_check` reports the command generation (`job_count`,
  `command_count`, `command_mismatch_count`, `command_mismatches`
  (`Cull_command_job_mismatch`), `command_views` (`Cull_command_view_check`),
  `command_gpu_time_ns`).

- `erhe::rendergraph`: `Rendergraph_node::pre_execute_rendergraph_node(command_buffer)`
  (virtual, default nothing) and `Rendergraph::set_pre_execute_callback(callback)`:
  `Rendergraph::execute()` runs every enabled node's hook in execution order,
  then the callback, before the first `execute_rendergraph_node()`
  (`doc/erhe/rendergraph.md` "Pre-execute hook").

- `erhe::scene_renderer`: `Draw_list_scene::classify_frame_cull_views(frame_index,
  command_buffer)` (the frame's one classification of every view, CPU and GPU;
  `doc/plans/culling.md` phase 6a), `Cull_frame_registry`
  (`cull_frame_registry.hpp`: `add_frame_scene()`, `classify_frame(command_buffer)`,
  which classifies every scene that added views this frame) and the required
  `Draw_list_scene_create_info::cull_frame_registry`,
  `Shadow_renderer::fit(parameters, cull_views)` /
  `draw(parameters, cull_views)` with `Shadow_renderer::Cull_views`,
  `Draw_list_renderer::add_color_cull_view(draw_list_scene, frame_index,
  Color_cull_view_parameters)` and `Draw_list_renderer::Render_parameters::cull_view`.

- `erhe::scene_renderer`: the GPU culling classification
  (`doc/plans/culling.md` phase 5). `Cull_classification` (`cpu`, `gpu`,
  `count`) and `c_str(Cull_classification)` (`cull_classification.hpp`);
  `Gpu_cull_classifier` (`gpu_cull_classifier.hpp`:
  the device-wide compute pipeline of `res/shaders/cull_classify.comp`,
  `is_device_capable()`, `is_supported()`, `record_pending(command_buffer)`,
  which the application calls in the render phase after its last pass that
  draws draw lists); `Draw_list_scene_create_info::gpu_cull_classifier`;
  `Draw_list_scene::record_cull_classification(frame_index, command_buffer)`
  (classifies the frame's views added so far and records their GPU dispatch,
  outside any render pass; `Shadow_renderer::render()` calls it before its
  first pass), `get_cull_classification()`, `get_gpu_bounds_write_count()`,
  `request_cull_classification_check()` /
  `poll_cull_classification_check(out)` with `Cull_classification_check`,
  `Cull_classification_list_check`, `Cull_classification_mismatch` and
  `Cull_classification_check_state`.

- `erhe::graphics`: `Record_indexing` (`draw_position`, `first_instance`),
  `Device_info::record_indexing` and `c_str(Record_indexing)`: how a draw
  names its record. The GLSL preamble defines `ERHE_PRIMITIVE_INDEX`, the
  record index (`gl_InstanceIndex` on Vulkan, `gl_BaseInstance` /
  `gl_BaseInstanceARB` + `gl_InstanceID` on GL, with `first_instance`;
  `ERHE_DRAW_ID` otherwise and on Metal).
  `erhe::scene_renderer`: `Primitive_interface::record_indexing`;
  `Primitive_buffer::update_records(draw_list, begin, end, settings)` (the
  records of every entry of a chunk); `Draw_record_layout` (`packed`,
  `chunk_entries`); `Draw_list_scene::begin_shadow_record_scope()` and the
  move-only `Draw_list_scene::Shadow_record_scope`, whose destructor releases
  the shared shadow records (`Shadow_renderer::render()` holds one across its
  passes).

- `erhe::math`: `calculate_bounding_convex_hull_of_boxes()` and
  `Box_hull_scratch` (`box_hull.hpp`): the 2D convex hull of many projected
  `Aabb`s, identical to hulling every corner, with interior boxes pruned
  before the sort. `erhe::scene`: `Shadow_fit_scratch` gains
  `interior_caster_aabbs`, `boundary_points`, `box_hull` and the `Abs_plane`
  vectors `filter_abs_planes`, `receiver_abs_planes` and `volume_abs_planes`
  (planes with their absolute normals, for the center + extents caster
  tests); `surviving_caster_aabbs` is removed (the caster cull and the per-box
  clip are one pass) and `caster_points` is filled only when `collect_debug`
  is on.

- `erhe::graphics`: `Command_buffer::get_active_render_pass()` /
  `set_active_render_pass()` (set by `Render_pass::start_render_pass()` /
  `end_render_pass()`); `Ring_buffer::try_acquire()` and `Ring_buffer_wrap`
  (check the space and acquire under one lock).

- `erhe::rendergraph`: virtual `Rendergraph_node::on_released()`, called by
  `Rendergraph_node_deleter` when the last owner releases the node, before
  the rendergraph unregisters and retires it. `erhe::imgui`: `Imgui_host`
  overrides it and leaves the `Imgui_renderer`'s host list at the release
  instead of at its destruction.

- `erhe::rendergraph`: `make_rendergraph_node<T>(args...)` and
  `Rendergraph_node_deleter`: every node is created as a `std::shared_ptr`
  whose deleter hands it back to the rendergraph, which unregisters it at
  once and destroys it once no frame still to be rendered names it;
  `Rendergraph::end_rendering()` (shutdown, after the last render phase)
  destroys the retired nodes.

- `erhe::rendergraph`: `Rendergraph::prepare_frame()` (main thread, prepare
  phase) calls each enabled node's new virtual
  `Rendergraph_node::prepare_rendergraph_node(frame_index)` hook, then copies
  every node's enabled flag into the frame (one copy per frame in flight);
  `Rendergraph_node::is_enabled_in_frame(frame_index)`. Programs without a
  separate prepare phase call `prepare_frame()` before `execute()`.

- `erhe::scene_renderer`: `Content_wide_line_tent_settings` (`use_tent`,
  `line_bias_margin`, `line_bias_clamp`), passed per frame to
  `Content_wide_line_renderer::set_view_params()`.

- `erhe::imgui`: per-frame draw data copies. `Imgui_draw_data_copy` /
  `Imgui_draw_list_range` (one context's `ImDrawData` deep-copied into owned
  vectors), `Imgui_host::copy_draw_data()` (ImGui phase, called by
  `Imgui_windows::end_frame()`) and `Imgui_host::get_draw_data()` (render
  thread, the slot of its device frame), `Imgui_renderer::copy_draw_data()`,
  `get_imgui_frame_index()`, `get_render_frame_index()`,
  `get_number_of_frames_in_flight()`; `Imgui_texture` and
  `Imgui_texture_request` (ImGui texture requests queued by the ImGui phase,
  run by `update_draw_data_textures()` on the render thread).

- `erhe::graphics`: `Multi_copy_buffer::publish()` names the current copy as
  the copy the caller's device frame (the role-keyed
  `Device::get_frame_index()`) binds and stamps it as used by that frame;
  `commit()` publishes the copy it commits.

- `erhe::rendergraph`: `Texture_rendergraph_node::request_size(width,
  height)` (main thread, prepare phase; one request per frame in flight) and
  `apply_requested_size()` (render phase, at the start of the node's
  execute), so the render target is resized by the render phase only;
  `Render_target::get_sample_count()`.

- `erhe::scene_renderer`: `Content_wide_line_record` and
  `Content_wide_line_feed` (`content_wide_line_feed.hpp`), one view's
  prepared edge lines; `Content_wide_line_renderer::prepare_mesh(...,
  Content_wide_line_feed&)` (static, reads the mesh) and `add_feed(feed)`
  (queues the dispatches, reads no mesh). `add_mesh()` does both.

- `erhe::scene_renderer`: `Shadow_renderer::prepare(Prepare_parameters,
  Render_bucket_snapshot&)`, the bucket path's casters prepared without the
  pass variant bits; `Shadow_renderer::Render_parameters::casters` (draw a
  prepared snapshot, ORing the depth-only / distance / cube bits per pass)
  and `shadow_bounds` (the frustum fit bounds, e.g. a
  `Draw_list_scene::get_shadow_bounds` slot, on either path).

- `erhe::scene_renderer`: `Primitive_buffer::append_records(bucket,
  material_source, mode, settings, io_id_offset, id_ranges, out)`, the id
  pass's prepared records with their `Id_range` table;
  `Primitive_buffer::first_id_offset` and `get_record_size()`.

- `erhe::scene_renderer`: `Render_bucket_snapshot` and `Prepared_bucket`
  (`render_bucket_snapshot.hpp`), one pass's prepared bucket-path draws
  (buckets, complete primitive records, draw commands).
  `Forward_renderer::prepare(Prepare_parameters, Render_bucket_snapshot&)`
  buckets and writes them; `Forward_renderer::render(Draw_parameters, const
  Render_bucket_snapshot&)` draws them without reading any mesh, applying
  only the render-phase environment shader-key axes.
  `Primitive_buffer::append_records(...)` / `update(std::span<const
  std::byte>)` and `Draw_indirect_buffer::append_commands(...)` /
  `update(std::span<const Draw_indexed_primitives_indirect_command>)`, the
  prepare and draw halves of the record and command writes.

- `erhe::scene_renderer`: `Draw_list_scene::publish(frame_index,
  frames_in_flight)` (main thread, prepare phase, after `flush_pending()` and
  after the frame's `Joint_poses::capture`) rewrites the joint slot fields of
  the skinned objects whose skin moved to another slot and copies every draw
  list that changed since the frame-in-flight slot's last publish into that
  slot; `get_published_list_copy_count()` counts the copies.
  `Draw_list::identity` and `Draw_list::serial`; `Draw_list_resolutions`, the
  render phase's resolved-stages cache of one list.
- `erhe::scene_renderer`: `Draw_list_scene::prepare_shadow_bounds(
  Shadow_bounds_selection, frame_index, frames_in_flight)` (main thread,
  prepare phase) gathers the shadow frustum fit's caster and receiver bounds
  and caster vertex extents into one `Shadow_bounds` slot per frame in
  flight, again only when the records changed (the skinned objects' posed
  bounds are rewritten every call); `get_shadow_bounds(frame_index)`
  (render phase) returns the frame's slot; `get_shadow_bounds_gather_count()`
  counts the full gathers. `shadow_caster_filter`, the shadow pass filter.
- `erhe::graphics`: `Device::end_frame(uint64_t frame_id)` ends the oldest
  open device frame and verifies `frame_id` is that frame (`end_frame()`
  ends the oldest open frame); `Command_buffer::get_frame_id()`, the device
  frame a command buffer was obtained for.
- `erhe::utility`: `Thread_roles::is_render_role()`, true on a dedicated
  render thread.
- `erhe::utility`: `Frame_phase::m3_imgui` (the main thread's ImGui phase,
  which may run while the render thread renders the same frame) and
  `Thread_roles::assert_main_thread_in_phase(Frame_phase, Frame_phase)`,
  the either-of-two-phases assert; `assert_command_recording_allowed` now
  refuses the main thread in `m3_imgui` too.
- `erhe::imgui`: `Imgui_renderer::set_draw_data_wait(std::function<void()>)`
  and `wait_for_draw_data()`: the ImGui host rendergraph nodes call the
  latter before they read the frame's draw data, so an application whose
  ImGui phase runs concurrently with its render phase can block them until
  the draw data is published. `Window_imgui_host::update_render_pass(int,
  int)` is public: the application (re)creates the host's swapchain render
  pass on the thread that owns the swapchain.
- `erhe::scene`: `Light_snapshot` (`erhe_scene/light_snapshot.hpp`), the
  shading parameters of a `Light` copied for a render phase: the effective
  property values, the light frame, id and name, with `is_active()`,
  `casts_shadow()`, `projection()` and `projection_transforms()` (the
  projection fits now compute on the copy). `Light_projection_transforms::light`
  points at the snapshot.
- `erhe::scene_renderer`: `Joint_pose` and `Joint_poses`
  (`erhe_scene_renderer/joint_poses.hpp`): the posed joints of a scene's skins
  copied for a render phase (`capture(skins)` on the owning thread writes
  `Skin_data::joint_buffer_index` and computes `world_from_bind` and the
  normal transform per joint slot).
- `erhe::scene_renderer`: `Light_set::find_slot(std::size_t light_id)` and
  `Light_projections::get_light_projection_transforms_for_light_id(std::size_t)`,
  the lookups by light id.
- `erhe::scene`: `Camera_snapshot` (`erhe_scene/camera_snapshot.hpp`), the view
  parameters of a `Camera` copied for a render phase: projection, world
  transform, exposure, shadow range, with `projection_transforms()` and the
  transform accessors of the node. The renderers read the copy, so the camera
  may be edited on another thread while a frame renders.
- `erhe::graphics`: `Ring_buffer_range::is_released()`.
- `erhe::graphics`: `Device::wait_for_frame_start() -> uint64_t` and
  `Device::acquire_frame_slot(uint64_t frame_id) -> bool`, the two halves of
  `Device::wait_frame()` (which now calls both). `wait_for_frame_start` opens
  the frame time record and refreshes the GPU calibration and frame bracket
  results without reading the frame index, so it may run while another
  thread ends the previous frame; `acquire_frame_slot` verifies the started
  id is the current frame index and does the timeline wait and pool resets.
- `erhe::frame_pacing`: `Frame_time_record::present_wait_begin` /
  `present_wait_end` (the FR5 present-wait clamp span) and
  `join_wait_begin` / `join_wait_end` (an application's wait for its
  previous frame's render phase inside the CPU slot), both subtracted from
  `cpu_service_time()` like the pacer wait.
- `erhe::xr`: `Xr_session::set_command_buffer_thread_slot(unsigned int)`, the
  device thread slot `render_frame()` / `render_frame_multiview()` take their
  view command buffers from (default 0, the previous fixed slot).
- `erhe::scene_renderer`: `Draw_list_scene_create_info::exclude_unlit_from_shadows`,
  the initial value of `Draw_list_scene::set_exclude_unlit_from_shadows()`.
- `erhe::profile`: `ERHE_PROFILE_THREAD_NAME(name)` names the calling thread
  in the profiler (Tracy `tracy::SetThreadName`; no-op for the other back
  ends).
- `erhe::utility`: `Thread_roles` (`erhe_utility/thread_roles.hpp`) and
  `Frame_phase`: process-wide main / render thread ids and the current frame
  phase, with `assert_main_thread()`, `assert_render_thread()`,
  `assert_frame_phase()`, `assert_main_thread_in_phase()` and
  `assert_command_recording_allowed()`; every assert is a no-op until the
  application sets the roles. `Rendergraph::execute`,
  `Draw_list_scene::draw_color` / `draw_shadow` / `gather_shadow_bounds`
  (previously main-thread asserts), `Imgui_renderer::render_draw_data` and
  `Xr_session::render_frame*` / `end_frame` assert the render role and phase;
  `Draw_list_scene::flush_pending`, `Imgui_windows::begin_frame` and
  `Xr_session::begin_frame` / `wait_frame` assert the main role;
  `Device::get_command_buffer` refuses the main thread during `m1_overlap`.
  `erhe_utility` now links `erhe::verify`.
- `erhe::graphics`: `Device::capture_last_frame()` / `request_frame_capture()`
  on the OpenGL backend: an armed capture reads the default framebuffer's back
  buffer just before the buffer swap.
- `erhe::graphics`: `Graphics_config::vulkan.vulkan_gpu_assisted_validation`
  (config version 2), GPU-assisted validation in place of synchronization
  validation; debug-level resource and address traces (`erhe.graphics.texture`,
  `erhe.graphics.buffer`, `erhe.graphics.render_pass`, `erhe.graphics.debug`
  `[VA]` through `VK_EXT_device_address_binding_report`), see
  `doc/erhe/vulkan_backend.md` "Logging and debugging".

- `erhe::version` (`erhe_version/version.hpp`): `get_project_version()`,
  `get_git_describe()`, `get_description()`, the build identity stamped
  into one translation unit at every build (`erhe_version_stamp`).
- CMake: `ERHE_USE_UBSAN` (UndefinedBehaviorSanitizer on Clang, GCC and
  AppleClang) beside `ERHE_USE_ASAN`, and `ERHE_WARNINGS_AS_ERRORS` (default
  on): every toolchain file applies erhe's warning set per erhe target, and
  MSVC adds `/WX` under the option; Clang, GCC and AppleClang do not use
  `-Werror`. CI runs a Clang ASan+UBSan matrix entry.
- `erhe::scene_renderer`: `Draw_list_scene::gather_shadow_bounds()` with
  `Shadow_bounds_gather_parameters`: the shadow frustum fit's caster /
  receiver bounds and caster vertex extents from the registered objects
  (`Draw_list_object::node_abs_extent`). `Draw_shadow_parameters::
  light_frustum_planes`: shadow passes cull entries against the light
  frustum. `Shadow_draw_statistics` and `Shadow_renderer::Render_parameters::
  draw_statistics`: per shadow pass draw-list counts.
  `Draw_list_scene::enqueue_bounds_update()`: rewrite an object's entry
  AABBs and node extent at the next flush.
- `erhe::scene`: `Mesh::notify_primitive_bounds_changed()` and the new
  `Scene_host::on_mesh_bounds_changed()` virtual: a primitive's bounds grew
  in place (the mesh-component drag); the host refreshes the bounds of
  every mesh naming the primitive.

- `erhe::item`: `erhe_item/item_flags.hpp` (`Item_flags`, `Item_filter`,
  `Item_flag_info`) and `erhe_item/item_type.hpp` (`Item_type`,
  `Item_type_info`), split out of `item.hpp`, which includes both. The
  application ranges: `Item_flags::application_bit(i)` (bits 32 to 63) with
  `register_application_flags()`, `get_application_flags()`, `label()`,
  `get_transient_bits()`, `get_purpose_guide_when_set_bits()`,
  `get_purpose_inputs()`; `Item_type::application_index(i)` /
  `application_bit(i)` (indices 1 to 31, the library types from
  `library_first_index` 32) with `register_application_types()`,
  `get_application_types()`, `label()`, `index_count`. The capability
  types `Item_type::texture_reference` and `style_source`.
  `Item_base::register_flag_bit_property()` is public.
- `erhe::profile`: `erhe_profile/profile_mutex.hpp`, the profiler-aware
  mutex macros alone (`profile.hpp` includes it).
- `erhe::gltf`: `Gltf_export_arguments::excluded_item_flag_bits` /
  `excluded_item_type_bits`; `erhe::usd`: the same on `Usd_save_arguments`.
- `erhe::scene_renderer`: `Primitive_interface_settings::hovered_flag_bits` /
  `active_item_flag_bits`.
- `erhe::scene_renderer`: `Cull_sphere` (`draw_list.hpp`) and
  `Draw_list_scene::add_point_light_cull_views(frame_index, purpose,
  range_sphere)`: the six cube face views of a point light (range sphere,
  then the face's octant). `Draw_list_scene::has_cull_view_survivors()`
  (does a view keep any entry) and `get_filtered_entry_count()`.
  `Shadow_draw_statistics` gains `point_cube_faces` (per face counts) and
  `point_cube_skipped_faces` (per cube, the faces that drew nothing).
  `Draw_list_bounds::is_bounded()` is replaced by the static
  `get_unbounded_flag(extent_x)`.

### Changed

- `erhe::primitive`: `Primitive_render_shape::get_normal_style()` returns the
  normal style of the shape's last Geometry build (it returned
  `corner_normals` whatever the build used).

- `erhe::graphics` (Vulkan): a `Buffer` whose required or preferred memory
  properties include `host_read` prefers host-cached memory, so CPU readbacks
  no longer land in uncached write-combined memory.

- `erhe::scene_renderer`: `Shader_key::derive()` takes a `Vertex_space` in
  place of `bool mesh_has_skin`.

- `erhe::graphics`: `transcode_ktx2_basis_to_astc_4x4()` is
  `transcode_ktx2_basis_to_raw_blocks()`, which takes a `Ktx2_block_target`
  (ASTC 4x4, or BC7 with BC5 for a two component normal map).
- `erhe::graphics`: `Shader_variant_report::find_program_id()` returns the
  program's stable id (`std::optional<std::string>`, 16 hex digits of the
  hash of its name and variant defines) instead of the recording index. The
  browser's file names use that id, `variants/manifest.json` is schema 2
  (string `id` plus `index`), and a new `Shader_variant_report` clears the
  directory's earlier recording (`variants/`, `index.html`, `analytics.js`,
  `fragments.js`).

- `erhe::scene_renderer`: `Draw_list_scene::get_lod_level()` returns
  `std::optional<Drawn_lod_level>` (the level and its source) instead of
  `std::optional<uint32_t>`.
- `erhe::scene_renderer`: a shadow LOD column selects the light's own level
  only for the entries its view keeps; every other entry holds level 0 in
  that column (doc/plans/lod_gpu_selection.md section 9, decision 4).
  `cull_lanes::shadow_lod_lanes()` takes the shadow view's `Lod_lane_view`,
  the bounds, entries and level table, the per-entry `kept` flags and the
  previous frame's words, and writes the column's whole level (it no longer
  overwrites levels `lod_lanes()` wrote). `cull_lanes::lod_lanes()` skips
  the distances for an orthographic view.
- `erhe::scene_renderer`: draw-list shadow passes draw the selected level
  of detail when `Shadow_renderer::Render_parameters::lod_sampling_view_key`
  is set (doc/plans/lod_gpu_selection.md step 5): the shadow views get LOD
  columns after the color columns, the level words cover every list (a
  shadow list's entries in every column), `Draw_list_scene::get_lod_level()`
  answers for shadow views, and the shadow map cache redraws a pass whose
  casters' levels changed.
- `erhe::scene_renderer`: `Lod_view::lod_key` and
  `Draw_list_renderer::Color_cull_view_parameters::lod_key` are `uint64_t`
  (was `const void*`): an identity never reused for another view (the
  editor passes the scene view's serial id), so a view destroyed and another
  created at the same address do not share selection history; 0 is none.
  `lod_column_none`, `max_lod_columns` and `max_lod_color_columns` moved
  from `draw_list_scene.hpp` to `draw_list.hpp` (same namespace).
- `erhe::scene_renderer`: `Content_wide_line_renderer::prepare_mesh()` takes a
  `const Content_wide_line_draw_lists&` before the feed (the draw lists the
  records name their color entries in; `{}` for none) and also writes the
  edge lines of every level of a primitive's chain; `add_feed()` takes a
  `const Content_wide_line_lod_view&` (`{}`: every record draws the level it
  was prepared with) and draws the level the view's LOD column selected.
- `erhe::scene_renderer`: `Draw_list_scene::publish()` takes the frame's
  `Lod_frame_settings` (after `pvs`), and `add_cull_view()` an optional
  `Lod_view` (after the PVS query box), which joins the view's identity.
  `Gpu_cull_classifier::vec4s_per_view` is 14 (was 12).
- `erhe::scene_renderer`: the GPU command generation's job word packs the
  filter index in bits 16..20 (was 16..31) and the LOD column in bits
  21..31; `Gpu_cull_classifier::is_device_capable()` requires
  `required_compute_storage_blocks` (12) compute storage blocks (was six).
- `erhe::scene_renderer`: `Content_wide_line_renderer::prepare_mesh()` and
  `add_mesh()` take the pass's `Primitive_interface_settings` in place of a
  color and resolve each mesh's edge-line color with it (the color source,
  the hovered color).

- `erhe::scene_renderer`: `Content_wide_line_renderer::prepare_mesh()` and
  `add_mesh()` take the `lod_level` the mesh's fill draws (after `mesh`);
  `add_mesh()`'s `group` has no default. A level above 0 feeds that LOD
  level's edge lines.
- `erhe::graphics`: `Device_info::shader_float16`, `shader_int8`, the fp16
  float controls (`shader_denorm_flush_to_zero_float16`,
  `shader_denorm_preserve_float16`, `shader_rounding_mode_rte_float16`,
  `shader_rounding_mode_rtz_float16`) and the 16-bit storage flags
  (`storage_buffer_16bit_access`, `uniform_and_storage_buffer_16bit_access`,
  `storage_push_constant_16`, `storage_input_output_16`) moved out of the
  Vulkan-only block and exist on every backend; the Metal backends set
  them (fp16 and int8 arithmetic, 16-bit buffer and stage I/O storage, fixed
  denormal-preserve and round-to-nearest-even behavior) and the Metal
  shader preamble emits the same extension directives and `ERHE_HAS_*`
  defines as the Vulkan one.

- `erhe::scene_renderer`: `cull_lanes::make_pvs_query_cells()` takes the
  frame's `Pvs_resident_pages` (a cell in a page without a slot keeps every
  entry) instead of reading the database's bits. `Pvs_gpu_database` is the
  resident page slots of one residency generation: constructed from a
  `Device*` (null: the CPU copy only), the database, the generation and the
  capacity, written by `write_page()`, with `get_generation()`,
  `get_capacity()`, `get_words_per_page()`, `get_slot_words()`,
  `get_slot_page()` and `get_write_count()`; `get_slot_base_word()` and
  `get_resident_page_count()` are gone. `cull_classify.comp` reads the page
  table from `cull_pvs_pages` and the slots from `cull_pvs` (the
  `pvs_header.w` slot base word is 0).
- `erhe::scene`: `Pvs_database::get_page_words()`, `get_cell_words()`,
  `is_column_visible()` and `get_cell_pvs_size()` read the in-memory copy of
  the bits (empty after `release_bits()`; main thread).

- `erhe::scene_renderer`: id pass ids are 32 bits: `Primitive_buffer`
  writes an id-offset record's color as `erhe::math::vec4_from_uint()` (r
  the top byte; alpha was 0) and VERIFYs that no id range wraps 32 bits.
  Readers of an id image decode `(r << 24) | (g << 16) | (b << 8) | a`
  (they decoded 24 bits from RGB, which Bistro's 19.7 M ids overflowed).

- `erhe::scene_renderer`: `Pvs_layered_interface`'s header is `info` and
  `trace` (`get_trace_offset()`); `depth_range` and
  `get_depth_range_offset()` are gone: `VARIANT_PVS_DEPTH` reads the face's
  depth range from the camera block (`view_depth_near` / `view_depth_far`).

- `erhe::scene_renderer`: `Draw_list_scene::publish()` takes the frame's
  `Pvs_culling` after the `Occlusion_culling`; `Draw_list_scene::add_cull_view()`
  takes an optional PVS query box (`pvs_query_min`, `pvs_query_max`; the
  default is no box), part of the view's identity;
  `Gpu_cull_classifier::vec4s_per_view` is 12 (the view records carry the
  query box) and the classification pipeline binds three more storage
  buffers (the PVS database, the PVS culled words, the entries' columns).
- `erhe::scene_renderer`: lightmapping is the scene-level shader variant axis
  `Shader_bool::USE_LIGHTMAP`, set by `Forward_renderer` and
  `Draw_list_renderer` while `Scene_pass_resources` has a lightmap texture
  (`Color_environment::lightmap_enabled`). `Shader_key::derive()` no longer
  sets `USE_VERTEX_VARYING_TEXCOORD2` because the vertex format carries
  `tex_coord,2`; the shaders derive the lightmap varyings from the axis and
  the attribute.
- `erhe::scene_renderer`: `Draw_occlusion_parameters::clip_from_world` and
  `eye` are arrays of `Gpu_cull_classifier::occlusion_max_view_count` (2)
  with `view_count`: one occlusion draw serves the views of a multiview
  render pass. `Draw_list_scene::add_occlusion_view()` takes the view count
  and returns `Cull_view::none` when the occlusion test has no stages for
  it. `Gpu_cull_classifier::get_occlusion_shader_stages()` takes the view
  count and returns a pointer (null: no multiview stages). A frame's
  occlusion words are consumed by the next frame only when its occlusion
  pass drew them.
- `erhe::primitive`: `Primitive_shape::get_triangle_soup()` returns the soup
  by value (`std::shared_ptr<Triangle_soup>`) and reads a released soup back
  from its source.
- `erhe::primitive`: `Primitive_raytrace` frees its vertex / index copies
  after the commit when the backend does not read them, and maps a soup
  raytrace's facets by identity without a table.
- `erhe::gltf`: `parse_gltf()` no longer decodes images; it records each
  image's encoded stream and `Gltf_image_residency` decodes / transcodes on
  executor workers ahead of the upload under a decoded-bytes budget.
  `process_next_image()` and `drain()` take an optional
  `max_decoded_bytes_in_flight`; `get_pending_byte_count()` reports the
  decoded bytes in flight. `parse_gltf()` and `scan_gltf()` stream the file
  instead of reading it whole.
- `erhe::gltf`: `Image_transfer` takes an optional staging capacity
  (`Image_transfer(device, mode, staging_capacity_byte_count)`):
  `blocking_drain` sizes its private ring by it, and `frame_recording`
  stages through `Device::allocate_upload_staging` with it instead of the
  spilling device ring, so `upload_into_frame()` also returns
  `budget_exhausted` when the staging has no room.
- `erhe::graphics`: `Buffer_transfer_queue::flush_budgeted()` takes a
  `staging_capacity_byte_count` and stages through
  `Command_buffer::try_upload_to_buffer()`; entries that find no staging room
  stay queued in order for the next drain.
- `erhe::scene_renderer`: `Mesh_memory::flush_budgeted()` takes a
  `staging_capacity_byte_count`, passed to the loader queue's drain.
- `erhe::graphics`: Vulkan `Device::get_memory_budget()` no longer adds the
  device-address allocator's usage when VK_EXT_memory_budget is enabled:
  each allocator then reports the driver's usage of the whole process, so
  the sum counted it twice whenever ray tracing created the second
  allocator.

- `erhe::scene_renderer`: `Draw_list_scene` reads a retired frame's
  occlusion words back on the CPU only when an occlusion check
  (`request_occlusion_check()`) recorded that frame, so
  `get_retired_occlusion_counts()` updates only for checked frames (empty
  before the first). The per-frame readback cost ~4.5 ms of render thread
  time on Bistro.
- `erhe::scene_renderer`: the GPU classification consumes the previous
  frame's occlusion result (doc/plans/occlusion_culling.md 3b): an occlusion
  view's mask bit is cleared for an entry the same view found occluded in
  the frame before, so the GPU-generated color commands and the passes'
  counts include the occlusion term. `cull_classify.comp` binds the
  occlusion words as `cull_occlusion` / `cull_occlusion_previous`
  (`Gpu_cull_classifier::occlusion_words_binding_point`,
  `occlusion_previous_words_binding_point`, replacing
  `occlusion_test_binding_point` / `occlusion_result_binding_point`); the
  occlusion test draws the three camera-facing faces of each box, indexed
  (`occlusion_vertices_per_entry` is 7).
- `erhe::scene_renderer`: `Draw_list_scene::publish()` takes the frame's
  `Occlusion_culling` after the `Cull_classification`;
  `Gpu_cull_classifier::vec4s_per_view` is 10 (the near plane and flag of an
  occlusion view), and `cull_classify.comp` binds two more storage blocks
  (the occlusion test and result words).
- `erhe::graphics` (Metal and Metal 4): fragment functions read every
  dedicated (non-heap) sampler of their bind group layout from one argument
  buffer at `[[buffer(15)]]` (descriptor set 6) instead of
  `[[texture(N)]]` / `[[sampler(M)]]`; vertex and compute functions keep the
  direct bindings. `Render_command_encoder::set_sampled_image()` is
  unchanged for callers. A layout with fragment-stage dedicated samplers may
  not declare a buffer at binding 15 (verified). Every render pipeline can
  therefore be created with `Indirect_count_draw_support::enabled` on Metal
  (doc/erhe/metal_backend.md "Two Sampler Binding Paths").
- `erhe::graphics`: on Vulkan the render pass begin and end barriers honour
  the stage qualifiers of an attachment's `usage_before` / `usage_after` as
  `Command_buffer::texture_barrier` does (`sampled | compute_shader` orders
  compute readers; an unqualified `sampled` covers every shader stage, was
  the fragment stage only); `Command_buffer::cmd_texture_barrier` maps its
  usages the same way.
- `erhe::graphics`: `Device::get_present_calibration()` returns a copy (the
  calibration changes at run time on a display change);
  `Device::set_present_calibration()` is replaced by
  `begin_present_calibration()` / `finish_present_calibration()`;
  `Display_refresh_resolver::set_window_presentation()` returns whether the
  presentation changed.
- `erhe::primitive`: the primitive builder normalizes `WEIGHTS_0` (skinned
  meshes whose authored weights did not sum to one, or whose unorm8
  rounding did not, render slightly differently); the joint boxes include a
  vertex without joint values in joint 0's box;
  `encode_implicit_sum_joint_weights()` reconstructs a fourth weight of
  exactly zero for vertices with fewer than four influences.

- `erhe::scene_renderer`: `Draw_list_scene::publish()` takes the frame's
  captured joint poses (`std::span<const Joint_pose>`).

- `erhe::scene_renderer`: `Shadow_map_cache` keeps a pass through draw-list
  changes whose old and new bounds miss the pass's culling view (the
  content serial left its configuration; doc/erhe/shadows.md "Shadow map
  cache").

- `erhe::frame_pacing`: `Frame_pacing_observer::set_display(Present_display_kind,
  double max_refresh_interval, double refresh_granularity)` takes the
  display's update granularity (0 = continuous; claim C32).

- `erhe::scene_renderer`: the 416-byte light record is split into three
  std430 arrays (doc/erhe/scene_renderer.md "Light records"):
  - `Light_struct` / GLSL `Light` (`light_array.lights[slot]`, binding 9,
    48 bytes): keeps `position_and_inner_spot_cos`,
    `direction_and_outer_spot_cos`, `radiance_and_range`.
  - New `Light_shadowed_struct` / GLSL `Light_shadowed`
    (`Light_interface::light_shadowed_struct`, block
    `light_shadowed_array_block`, `light_shadowed_array.lights[record]`,
    binding 11, `light_shadowed_array_buffer_binding_point`, 208 bytes):
    the three shading vec4s plus `view_origin`, `texture_from_view_relative`
    and `view_relative_from_texture` (moved from `Light_struct`) and
    `shadow_params`, which replaces `shadow_limits` (x: caster vertex
    rounding, was `shadow_limits.x`) and `shadow_index_packed` (y: 2D layer,
    was `.x`; z: cube index, was `.y`; w: distance rays valid as 1.0 / 0.0,
    was `.z`), all as floats.
  - New `Light_shadow_world_struct` / GLSL `Light_shadow_world`
    (`light_shadow_world_array_block`,
    `light_shadow_world_array.transforms[record]`, binding 12,
    `light_shadow_world_array_buffer_binding_point`, 128 bytes):
    `texture_from_world` and `world_from_texture` (moved from
    `Light_struct`).
  - `Light_struct::clip_from_world` is removed (no reader).
  The record index of a shadow-mapped slot is its 2D layer, or the 2D layer
  count plus its cube; GLSL `erhe_light_shadow_record(slot)`
  (`erhe_light_record.glsl`) computes it from the `light_block` counts.
  `sample_light_visibility()` takes the record index after the light
  index. `Light_block` gains `shadowed`, `shadow_world`, `shadowed_struct`
  and `shadow_world_struct`; `Light_view_buffers` gains `shadowed` and
  `shadow_worlds`; `Light_buffer_ranges` gains `shadowed` and
  `shadow_worlds`, and its `view_lights` / `view_clusters` pointers are
  replaced by `view_buffers`. `Light_projections::apply()` composes the
  view-relative matrices and the bias limits for shadow-mapped slots only.

- `erhe::scene_renderer`: `alpha_test` and `screen_door` primitives moved
  out of the translucent class into their own: they used to be taken by
  `Blending_mode_policy::translucent_primitives_only` /
  `Draw_blending_selection::translucent_only` and drawn with
  `color_blend_premultiplied`, and are now taken only by
  `alpha_tested_primitives_only` / `alpha_tested_only` and drawn with
  blending off. `allow_all` / `Draw_blending_selection::all` (was `both`)
  draw opaque, alpha-tested and translucent primitives in that order in
  `Forward_renderer::render()` and `Draw_list_scene::draw_color()`.
  `Draw_list_key::blending` is an `erhe::primitive::Blending_class`. A
  draw-list primitive without a material now classifies as opaque (it was
  translucent), as the bucket path already did, so it enters the opaque
  color lists and the shadow lists. `standard.frag` runs the alpha-test /
  screen-door discard before the ambient term and the light loops, and the
  lightmap, DDGI and shadow-compare reads after it select level 0
  explicitly (`textureLod`, `textureGrad` with zero gradients).

- `erhe::scene_renderer`: `Light_buffer::write_view()` takes a
  `Light_view_binning` (default: CPU binning, no stats): with
  `Light_cluster_binning::gpu`, a supported `Light_cluster_gpu_binner`, the
  frame's command buffer and a `Light_cluster_view_state`, the view's lists
  are binned by a compute dispatch into a `GPU_access` range at fixed
  per-cluster offsets. `Light_cluster_binner`'s tests are fp32 (the GPU
  binner's operations), over inputs composed in double and rounded once.

- `erhe::scene_renderer`: `Light_interface`'s constructor takes a
  `Light_cluster_config`. `Light_buffer_ranges` gains `clusters` (the
  single-cluster grid `update()` wrote) and `view_lights` /
  `view_clusters` (the view's buffers when `write_view()` wrote them);
  `bind_light_buffer()` also binds the cluster lists, so a bind group
  layout or shader prototype that names `light_array_block` also names
  `light_cluster_block`. `Light_set::resolve()` and
  `compute_light_layer_partition()` take the light array capacity
  (`Light_interface::max_light_count`) and stop handing out slots at the
  smaller of it and `Light_count_limits::max_light_count`;
  `Light_set::get_light_count_limits()` reports that bound.
  `Color_environment::operator==` compares the environment keys
  (`make_environment_key()`).

- `erhe::scene_renderer`: the lights moved out of `light_block` into
  `Light_interface::light_array_block`, a readonly storage block
  `light_array` (`light_array.lights[]`, binding
  `light_array_buffer_binding_point` = 9) holding the shaded lights only;
  `light_block` keeps the header (counts, ambient, shadow map sentinels,
  DDGI volume). `Light_buffer::update()` returns `Light_buffer_ranges`
  (`header`, `lights`, `release()`), and `bind_light_buffer()` takes it.
  A bind group layout or shader prototype that names `light_block` also
  names `light_array_block`.

- `erhe::scene_renderer`: `Gpu_cull_classifier::is_device_capable()` also
  needs `erhe::graphics::Device_info::use_draw_indirect_count` (and six
  compute storage blocks), and `is_supported()` the two compaction
  pipelines; under `Cull_classification::gpu` the shadow passes of a frame
  with a `Shadow_command_selection` draw GPU-generated commands
  (`doc/plans/culling.md` phase 6; the color passes keep the CPU-written
  commands).

- `erhe::scene_renderer`: every culling view of a frame is added before the
  frame's classification (`Draw_list_scene::classify_frame_cull_views()`);
  `add_cull_view()` after it, and `draw_color()` / `draw_shadow()` /
  `has_cull_view_survivors()` naming a view not classified, are verified
  defects. `Draw_list_renderer::render()` no longer adds the color view (the
  caller passes `Render_parameters::cull_view`); `Shadow_renderer::render()`
  takes the bucket path only (`draw_list_scene` null, verified; the
  draw-list path is `fit()`, the frame's classification, `draw()`). The GPU
  classification is one dispatch per scene per frame with one mask region
  (`group * entry_count + entry`); `Cull_classification_check::gpu_time_ns`
  is one value and `dispatch_count` is 1 (0 without entries).

- `erhe::scene_renderer`: `Draw_list_scene::publish(frame_index,
  frames_in_flight, classification)` takes the frame's
  `Cull_classification`; with `gpu` (on a supported device) it also writes
  the bounds of the lists whose slot copy changed into the slot's GPU bounds
  buffer.

- `erhe::scene_renderer`: the shaders index `primitive.primitives[]` with
  `ERHE_PRIMITIVE_INDEX` instead of `ERHE_DRAW_ID`, and every
  `Draw_indirect_buffer` writer sets a command's `base_instance` to its record
  index (the command's position in its multi-draw) under
  `Record_indexing::first_instance`, 0 otherwise.
  `Draw_indirect_buffer::update(draw_list, begin, end, entry_passes)` takes a
  `Draw_record_layout`. With `first_instance`, `Draw_list_scene::draw_shadow()`
  uploads each shadow list chunk's records once per `Shadow_record_scope`
  and the passes write only their commands.
  `Draw_indirect_buffer::update(span<commands>)` writes each command's
  `first_instance` and verifies the commands carry 0.

- `erhe::scene_renderer`: draw-list culling runs through a per-frame view
  set: `Draw_list_scene::add_cull_view(frame_index, purpose, planes)` returns
  a `Cull_view` (`draw_list.hpp`; `Cull_view::none` draws unculled), and
  `Draw_color_parameters::cull_view` / `Draw_shadow_parameters::cull_view`
  replace `view_frustum_planes` / `light_frustum_planes`. `Draw_list` gains
  `bounds` (`Draw_list_bounds`: the entries' world AABB centers and half
  extents as six float arrays, parallel to `entries`).

- `erhe::graphics`: `max_texture_heap_size` moved from the Vulkan backend
  header to `texture_heap.hpp` (public, 4096; 1024 on Android) and is the
  default `Texture_heap` `max_textures`.

- `erhe::graphics`: the Vulkan device is safe for the main role preparing
  frame N+1 while the render role renders frame N (`doc/erhe/graphics.md`
  "Thread safety"): `Device::get_frame_index()`, `is_frame_completed()`,
  `add_completion_handler()`, `allocate_ring_buffer_entry()`,
  `get_command_buffer()` and `submit_command_buffers()` may be called from
  either role; `acquire_frame_slot()` asserts the main thread and
  `begin_frame()` / `end_frame()` / `set_present_target_time()` the render
  thread (`erhe::utility::Thread_roles`, no-ops while the roles are unset).
  `Device::wait_idle()` completes the frames that ended before its device
  wait and keeps the completion handlers of a frame that is still open
  (they ran at once before); with no frame open it still drains every
  handler. The fallback descriptor pool (no push descriptors) is one pool
  per frame in flight, reset by `acquire_frame_slot()`.

- `erhe::graphics`: `Ring_buffer_pool` and `Ring_buffer` are thread-safe
  (a mutex in each), and `Ring_buffer_pool` keeps its ring buffers per
  thread role, so the main role's and the render role's ranges never
  interleave in one buffer (`doc/erhe/ring_buffer_memory.md` "Roles and
  threads").

- `erhe::graphics`: destroying a Vulkan `Gpu_timer` releases its query slot
  only when the frame current at the destruction completes; no result is
  stored into the timer after its destructor started.

- `erhe::rendergraph`: `Rendergraph::prepare_frame()` sorts the graph and
  copies the node list into the frame's slot and each node's connections
  into its record of the frame; `execute()` runs the frame's slot without
  the graph mutex (and verifies the slot's frame). In the render phase
  `Rendergraph_node::get_consumer_input_node()` /
  `get_producer_output_node()` answer from the frame's record. `connect()` /
  `disconnect()` / `register_node()` are main thread only and take the graph
  mutex. `~Rendergraph_node()` verifies the node is unregistered.

- `erhe::rendergraph`: `Rendergraph::execute()` runs the nodes enabled in
  the copy `prepare_frame()` made for the frame it renders
  (`is_enabled_in_frame`), no longer the live `is_enabled()` flag; a node
  registered after that copy takes part from the next frame.

- `erhe::scene_renderer`: `Content_wide_line_renderer::set_view_params()`
  takes the frame's `Content_wide_line_tent_settings` as its second
  argument.

- `erhe::renderer`: `Debug_renderer::get_line_bias_margin()` /
  `get_anti_aliasing()` return the calling role's device frame copy, taken
  from the live values (`set_line_bias_margin` / `set_anti_aliasing`) at the
  frame's first `begin_frame()`; a setting change applies from the next
  device frame recorded after it.

- `erhe::imgui`: `Imgui_renderer::render_draw_data(encoder, render_pass,
  draw_data, transform)` takes the host's `Imgui_draw_data_copy`
  (`Imgui_host::get_draw_data()`) instead of reading the current context's
  `ImGui::GetDrawData()`; `update_draw_data_textures()` runs the queued
  texture requests and needs no current ImGui context; `image()` /
  `image_button()` keep their texture references per frame in flight;
  `Imgui_renderer::begin_frame()` asserts the ImGui phase.

- `erhe::graphics`: `Multi_copy_buffer::bind()` binds the copy published for
  the caller's device frame and writes nothing (it verifies the frame was
  published); copies are stamped as used at `publish()` / `commit()` instead
  of at `bind()`. An owner calls `publish()` (or `commit()`) once per frame
  before the frame's first `bind()`, so the thread recording frame F may
  bind while the thread preparing frame F + 1 writes.

- `erhe::scene_renderer`: `Material_set::update()` runs once per frame before
  the frame's first `bind()`: every call, written or clean, publishes the
  buffer copy and texture heap that frame binds, and each write goes to a
  texture heap no unretired frame was published with (the set keeps a pool
  of heaps). `bind()` / `unbind()` read only what was published for the
  caller's frame.

- `erhe::rendergraph`: `Rendergraph::defer_resource()` is render phase only
  (verified with `erhe::utility::Thread_roles`).

- `erhe::renderer`: `Debug_renderer` and `Text_renderer` keep their
  recording state (frame slots, view stack, bucket draws, prints) once per
  device frame in flight and key every entry point by the role-keyed
  `Device::get_frame_index()`; slot ids count from 0 within each device
  frame, and `compute()`, `render()` and `release_frames()` touch only the
  calling role's frame (they assert the render role and phase).
  `push_view`, `pop_view`, `get_view`, `get_frame_slot`,
  `is_multiview_active` and `get_multiview_views` are no longer inline.
  `Primitive_renderer`'s constructor takes the device frame index
  (`Debug_renderer::get()` passes it); `Debug_renderer_bucket::start_view`,
  `make_draw`, `dispatch_compute`, `render` and `release_buffers` take it,
  the single-`View` `start_view` overload and `clear()` are removed.

- `erhe::scene_renderer`: the debug joint colors are read-only views:
  `Joint_buffer::update`, `Scene_pass_resources::begin_pass`,
  `Forward_renderer::Render_parameters` / `Draw_parameters` and
  `Draw_list_renderer::Render_parameters` take `debug_joint_colors` as
  `std::span<const glm::vec4>` (was `std::span<glm::vec4>`).

- `erhe::scene_renderer`: `Content_wide_line_renderer`'s subclass hook is
  `add_record(const Content_wide_line_record&)` instead of
  `add_primitive(mesh_memory, buffer_mesh, ...)`; the base resolves the
  edge-line and joint buffers when it prepares the record.

- `erhe::scene_renderer`: `Draw_list_scene::draw_color()`, `draw_shadow()` and
  `has_drawable_entries()` read the lists `publish()` published for the frame
  (`Draw_color_parameters::frame_index`, `Draw_shadow_parameters::frame_index`,
  `has_drawable_entries(frame_index, ...)`) and verify the slot was published
  for it, so an application calls `publish()` in its prepare phase for every
  frame it draws. `has_drawable_entries()` asserts the render phase. Shader
  stages resolve at a list's first draw (all `multiview_view_counts` at
  once) instead of at registration; the frustum cull reads the list key's
  mobility. `Draw_list_renderer::render()` and the `Draw_list` overload of
  `Primitive_buffer::update()` verify that the settings need no per-mesh
  evaluation (no `id_offset` color source, constant size); that overload no
  longer takes a `Draw_list_scene`.
- `erhe::scene_renderer`: `Shadow_renderer::render()` on the draw-list path
  reads the bounds of `Draw_list_scene::get_shadow_bounds()` for the
  device's frame index, so the application calls `prepare_shadow_bounds()`
  for that frame in its prepare phase; it no longer reads `mesh_spans` on
  that path.
- `erhe::graphics`: up to `Device::get_number_of_frames_in_flight()` device
  frames may be open at once. `Device::acquire_frame_slot(frame_id)` no
  longer requires the previous frame to have ended; it verifies frames are
  acquired in id order with at most N open, and each frame-in-flight slot
  has its own state. `Device::get_frame_index()` returns the frame of the
  calling role: the oldest open frame on a dedicated render thread, the
  newest acquired frame (or the next one while none is open) on every other
  thread. Vulkan `Device::get_command_buffer()` is fatal when the calling
  role's frame is not open.
- `erhe::scene`: `Node_transforms::get_next_serial()` / `get_current_serial()`
  are thread-safe (a mutex-protected counter); the geometry workers that
  build brush previews write node transforms beside the main thread.
- `erhe::imgui`: `Imgui_renderer::begin_frame` and `Imgui_windows::begin_frame`
  take the device frame index (`uint64_t`) instead of reading
  `Device::get_frame_index()`; `Window_imgui_host::begin_imgui_frame` no
  longer sizes the host's swapchain render pass (`update_render_pass`,
  above); `Imgui_windows::begin_frame` accepts the main thread in
  `m2_prepare` or `m3_imgui`.
- `erhe::imgui`: `Imgui_windows::draw_imgui_windows()` no longer runs the
  operations handed to `Imgui_windows::queue()`; the application calls
  `Imgui_windows::flush_queue()` where the deferred work is safe (the editor
  runs it at the start of its prepare phase).
- `erhe::scene_renderer`: `Light_set` holds `erhe::scene::Light_snapshot`
  copies: `get_lights()` returns `const std::vector<Light_snapshot>&` (was the
  `shared_ptr<Light>` vector), and `resolve()` refreshes every slot's copy on
  each call (the slot layout still recomputes only when invalidated or the
  limits changed), so the owner calls it once per frame on the thread that
  owns the lights. `Light_projections::apply`, `Light_buffer::update` and
  `Shadow_renderer::render` read the copies; `Shadow_renderer` indexes the
  projections by slot.
- `erhe::scene`: `Light::projection()` and `Light::projection_transforms()`
  are cold wrappers that capture a `Light_snapshot` and compute on it; the
  returned `Light_projection_transforms::light` is null.
- `erhe::scene_renderer`: `Joint_buffer::update` takes
  `std::span<const Joint_pose>` (was the skins span) and reads no joint node;
  `Base_render_parameters::joint_poses` and
  `Shadow_renderer::Render_parameters::joint_poses` replace the `skins`
  fields; `Forward_renderer::draw_primitives` takes
  `const erhe::scene::Light_snapshot*`.
- `erhe::scene`: `Light_projection_parameters::view_camera` is a
  `const Camera_snapshot*` (was `const Camera*`); the directional fits read
  the copy.
- `erhe::scene_renderer`: `Camera_view_input` holds `const Camera_snapshot*
  camera` (was `projection` + `node` pointers); `Camera_buffer::update` takes
  a `Camera_snapshot` (the `Projection` + `Node` overload is gone; the
  `Trs_transform` overload stays); `Light_projections::apply`,
  `Shadow_renderer::Render_parameters::view_camera`,
  `Texel_renderer::Render_parameters::camera`,
  `Cube_renderer::Render_parameters::camera` and `build_per_view_camera` take
  the snapshot.
- `erhe::renderer`: frame slots. `Debug_renderer::begin_frame()` returns the
  slot id it opened (`[[nodiscard]]`), `render()` takes `multiview` and the
  slot (no defaults), `end_frame()` is replaced by `release_frames()` (once
  per device frame, after the last `render()`, releases every slot).
  `Text_renderer::set_frame_slot()` tags prints, `render()` takes `multiview`
  and the slot and releases that slot's prints, `release_frames()` drops the
  rest. `Debug_renderer_bucket::start_view()` and `render()` take the slot.
  Several views may be recorded before any is drawn, on a thread other than
  the one that draws them.
- `erhe::frame_pacing`: `Frame_time_recorder` is thread-safe (one mutex).
  `find()` is removed: writers use `set(frame_id, &Frame_time_record::field,
  value)` (and a two-field overload), `set_once()` and `add()`, readers copy
  a record with `get(frame_id, out_record)` and test with `contains()`.
  `begin_frame(frame_id, cpu_slot_begin)` returns nothing. The display
  refresh duration is kept in the recorder
  (`set_display_refresh_duration()` / `get_display_refresh_duration()`),
  which `Device::set_display_refresh_duration_seconds()` /
  `get_display_refresh_duration_seconds()` forward to.
- `erhe::xr`: `Xr_session::begin_frame()` takes the `Frame_timing` of the
  frame it begins (`begin_frame(const Frame_timing&)`) and keeps its
  predicted display time for `render_frame()`, `render_frame_multiview()`
  and `end_frame()`, so a `wait_frame()` of the next frame on another thread
  does not change the display time of the frame being rendered.
  `Headset::begin_frame(timing)` passes its timing through.
- `erhe::utility`: `Thread_roles` keeps one frame phase per role.
  `set_frame_phase()` / `get_frame_phase()` / `assert_frame_phase()` act on
  the calling role's phase (the render phase on a dedicated render thread,
  the main phase otherwise; in inline mode the main thread writes both);
  `assert_main_thread_in_phase()` and `assert_command_recording_allowed()`
  check the main phase.
- `erhe::xr`: `Headset::begin_frame_()` is replaced by `Headset::wait_frame()
  -> Frame_timing` (`xrWaitFrame`, sets the new `Frame_timing::wait_ok`) and
  `Headset::begin_frame(const Frame_timing&) -> bool` (`xrBeginFrame` and the
  performance metrics refresh); the caller stores the result in
  `Frame_timing::begin_ok`. `Frame_timing` moved to its own header
  `erhe_xr/frame_timing.hpp` (included by `headset.hpp`), available in every
  `ERHE_XR_LIBRARY` configuration. `Xr_session::begin_frame` asserts the
  render role and `r_render` instead of the main thread in `m2_prepare`,
  and treats `XR_FRAME_DISCARDED` as a begun frame.

- `erhe::graphics`: `Command_buffer` synchronization methods renamed to
  state the edge direction and drop the self-argument: `signal_gpu(c)` is
  `signal_gpu_completion_to(c)`, `wait_for_gpu(self)` is
  `wait_for_gpu_completion_signal()`, `signal_cpu(self)` is
  `signal_cpu_completion()`, `wait_for_cpu(p)` is
  `wait_for_cpu_completion_of(p)`. The implicit primitives and the
  consumer-owned semaphore model are unchanged.
- `erhe::graphics`: the OpenGL backend supports `format_8_vec4_bgra_unorm`
  and `format_8_vec4_bgra_srgb` textures (stored as `GL_RGBA8` /
  `GL_SRGB8_ALPHA8`, uploaded and read back with the `GL_BGRA` client
  format); `erhe::gl::convert_to_gl()` maps them to those internal formats.
  `Device::get_format_properties()` on OpenGL reports a format without an
  OpenGL internal format (`format_8_scalar_srgb`, `format_8_vec2_srgb`) as not
  supported; it aborted.
- `erhe::graphics`: `Blit_command_encoder::blit_framebuffer()` on OpenGL is no
  longer clipped by a scissor rectangle left by an earlier pass.
- `erhe::graphics`: `Gpu_timer` ranges may nest on every backend: explicit
  ranges may enclose each other and timed render passes. The OpenGL backend
  records a `GL_TIMESTAMP` query pair per range instead of one
  `GL_TIME_ELAPSED` query, which allowed one active timer at a time.
- `erhe::item`: the editor-only `Item_flags` bits (`tool`, `brush`,
  `controller`, `rendertarget`, `expand`, the hover bits,
  `show_in_developer_ui`, `show_debug_visualizations`, `affects_shadow`,
  `bone_proxy`, `active_item`, `view_anchored`, the viewport locks,
  `invisible_parent`, `render_wireframe`, `render_bounding_volume`) and the
  editor-only `Item_type` indices (`brush`, `composer`, `grid`,
  `composition_pass`, `rendertarget`, the asset and content-library
  entries, `joint`, `raytrace`, `render_style`, the graph types, `style`)
  are the editor's (`src/editor/editor_item_bits.hpp`), as are their
  flag-bridged properties; the library bits were renumbered (glTF
  serializes flags by name). `Item_flags::purpose_guide_when_set` /
  `purpose_inputs` / `transient` as constants are replaced by the
  registered masks; `derive_purpose_from_flags()` is no longer
  `constexpr`. `Item_type::count` is gone (`index_count`, `library_count`).
  `Item_type::bone`, `light_layer`, `mesh_layer`, `animation_channel` and
  `animation_sampler` (no class carried them) are removed.
- `erhe::primitive`: `Build_info::constant_color` is a `glm::vec4`;
  `build_info.hpp` no longer includes geogram.
- `erhe::scene_renderer`: `Draw_color_parameters::view_frustum_planes` is a
  `std::span<const glm::vec4>` (empty: no culling) instead of a pointer to a
  six-plane array.

### Removed

- `erhe::scene_renderer`: `Draw_list_scene::has_published_skinned_objects()`
  (skinned objects no longer disable the shadow map cache).
- `erhe::scene_renderer`: `Draw_list_scene::get_published_content_serial()`
  (replaced by `get_published_content_changes()`).
- `erhe::primitive`: `needs_translucent_pass()` (replaced by
  `get_blending_class()`).
- `erhe::scene_renderer`: `Draw_blending` and `c_str(Draw_blending)`
  (replaced by `erhe::primitive::Blending_class`).

- `erhe::scene_renderer`: `Light_view_buffers::overflow_cluster_count` and
  `max_list_length` (the binning stats are `Light_cluster_view_state::
  get_stats()`).

- `erhe::scene_renderer`: `Draw_list_scene::record_cull_classification()`,
  `Gpu_cull_classifier::record_pending()` and `add_pending_scene()` (the
  frame's classification is `classify_frame_cull_views()` /
  `Cull_frame_registry::classify_frame()`, before the first draw).

- `erhe::graphics`: `Device::get_active_render_pass()` /
  `set_active_render_pass()`; the active render pass is per command buffer
  (`Command_buffer::get_active_render_pass()`).

- `erhe::rendergraph`: `Rendergraph::unregister_node()` and the public
  `Rendergraph::sort()` (releasing the node's last `shared_ptr` unregisters
  it; `prepare_frame()` sorts).

- `erhe::scene_renderer`: `Content_wide_line_renderer::set_use_tent()`,
  `get_use_tent()`, `set_line_bias_margin()`, `get_line_bias_margin()`,
  `set_line_bias_clamp()`, `get_line_bias_clamp()` (the settings are a
  `set_view_params()` argument).

- `erhe::imgui`: `Imgui_renderer::at_end_of_frame()` (unused).

- `erhe::scene_renderer`: `Primitive_buffer::reset_id_ranges()`,
  `id_offset()`, `id_ranges()` and the `use_id_ranges` argument of
  `Primitive_buffer::update(const Render_bucket&, ...)`: the buffer keeps no
  id state; an id pass prepares its id ranges with `append_records(...,
  io_id_offset, id_ranges, out)`.

- `erhe::scene_renderer`: `Draw_list_scene::get_object_mesh()`,
  `Draw_list::color_resolutions` / `shadow_resolutions` /
  `color_resolution_failed` / `shadow_resolution_failed` (now
  `Draw_list_resolutions`), and the draw-time joint slot sync (done by
  `publish()`).
- `erhe::scene_renderer`: `Draw_list_scene::gather_shadow_bounds()` and
  `Shadow_bounds_gather_parameters` (the render-phase gather; replaced by
  `prepare_shadow_bounds()` / `get_shadow_bounds()`).
- `erhe::scene_renderer`: `Light_set::find_slot(const Light*)` and
  `Light_projections::get_light_projection_transforms_for_light(const Light*)`
  (the lookups by live light pointer; use the `_id` forms).
- `erhe::imgui`: `Frame_log_window::on_frame_begin()` (it was empty).
- `erhe::item`: `Item_host::hosted_selection` (the editor's `Selection`
  keeps its per-host buckets), `Item_base::is_hovered()`,
  `is_lock_viewport_selection()`, `is_lock_viewport_transform()` and the
  `lock_viewport_transform_property`, `lock_viewport_selection_property`,
  `show_debug_visualizations_property`, `show_in_developer_ui_property`
  statics (the editor's `Editor_item_properties`).

- `erhe::graphics`: `erhe_graphics/vulkan/vulkan_pipeline_cache_file.hpp`:
  `Pipeline_cache_identity`, `make_pipeline_cache_path()`,
  `read_pipeline_cache_file()` and `write_pipeline_cache_file()`, the
  per-device-identity file behind the Vulkan `Device`'s persisted
  `VkPipelineCache` (loaded at device creation, written at destruction).
- `erhe::imgui`: `Imgui_item_recorder::request_scroll_to_item()` /
  `take_scroll_to_item_result()`: in the next recorded frame, Dear ImGui's
  `ScrollToItem()` runs right after the item with the given id is submitted.
  A recorded frame now submits clipped items in full
  (`ImGuiContext::ItemUnclipByLog`), so they are recorded with their labels.
- `erhe::graphics`: `Ring_buffer_pool` (`erhe_graphics/ring_buffer_pool.hpp`),
  the ring-buffer allocator behind `Device::allocate_ring_buffer_entry()` for
  the Vulkan, OpenGL and Metal backends: spill sizing and idle reclaim (one
  warm buffer per usage class), which only the Vulkan backend had.
- `erhe::geometry`: `erhe_geometry/operation/flip_facets.hpp`:
  `flip_facets()` and `recalculate_facet_normals()` with `Normal_side`
  (outside / inside): flip and recalculate normals of
  `doc/plans/mesh_modeling.md` catalog M10, composed on `Edit_mesh`, keeping
  every index and carrying the selection through `Component_remap`;
  `Edit_mesh::reverse_facet()`.
- `erhe::geometry`: `erhe_geometry/operation/smooth_vertices.hpp`:
  `smooth_vertices()` with `Smooth_vertices_options` (factor, repeat): the
  new positions of the selected vertices moved toward their neighbours'
  average (catalog M10), without changing the geometry.
- `erhe::geometry`: `erhe_geometry/operation/bridge_loops.hpp`:
  `bridge_loops()` with `Bridge_loops_options` (`Bridge_connection`
  open loop / closed loop / loop pairs, merge, merge factor, twist offset,
  cuts) and `Bridge_loops_result`: bridge edge loops of
  `doc/plans/mesh_modeling.md` section 4.10 (facet selections deleted and
  their region boundaries bridged, unequal loops with beautified triangles,
  merge through the weld core, cuts through `subdivide_edges()`), composed on
  `Edit_mesh`, selecting the bridge facets through `Component_remap`.
- `erhe::geometry`: `erhe_geometry/operation/fill.hpp`: `fill_selection()`
  with `Fill_result`: fill (F) of `doc/plans/mesh_modeling.md` section 4.10
  (two vertices closing a boundary chain, a free vertex plus a chain, edge
  cycles / chains / nets, selected facets joined, vertices sorted radially),
  composed on `Edit_mesh`, selecting the new facets through `Component_remap`.
- `erhe::geometry`: `erhe_geometry/operation/connect_vertices.hpp`:
  `connect_vertices()`, `connect_vertex_pair()` and `connect_selection()`:
  connect vertex path (J) of `doc/plans/mesh_modeling.md` section 4.10
  (facet splits between selected corners; a cutting-plane best-first path
  between two vertices sharing no facet), selecting the new edges through
  `Component_remap`.
- `erhe::geometry`: `erhe_geometry/operation/bevel_edges.hpp`: `bevel_edges()`
  with `Bevel_edges_options` (`Bevel_offset_type` offset / width, amount,
  loop slide) and `Bevel_edges_result`: the first version of the edge bevel of
  `doc/plans/mesh_modeling.md` section 4.9 (M13a: edges only, one segment),
  composed on `Edit_mesh`, reporting the new vertices with their directions
  per unit amount, the edge facets and the vertex facets, and selecting the
  edge facets through `Component_remap`.
- `erhe::geometry`: `Knife_cut::end_polyline()`, `Knife_cut::close_polyline()`
  and `Knife_cut::get_polyline_count()`: several polylines per knife cut, each
  ended or closed on its own; `undo_last_point()` reopens the polyline of the
  removed point, and `Knife_options::close_polyline` closes the current
  polyline.
- `erhe::geometry`: `erhe_geometry/operation/knife_cut.hpp`: `Knife_cut` (an
  `Edit_mesh_operation` driven point by point: `add_point()`,
  `undo_last_point()`, `get_preview_segments()`, `finish()`) and the one-shot
  `knife_cut()`, with `Knife_view`, `Knife_point` / `Knife_snap`,
  `Knife_options` and `Knife_result`: the geometric core of the knife of
  `doc/plans/mesh_modeling.md` section 4.7 (segment-to-cuts through the
  view's cut plane with pixel tolerances, occlusion unless cut through,
  per-facet pairing with the concave midpoint rule, apply through
  `split_facet_edgenet()`), carrying a component selection through
  `Component_remap`.
- `erhe::geometry`: `erhe_geometry/operation/split_components.hpp`:
  `split_facets()`, `split_edges()`, `rip_vertices()` with `Rip_options`,
  `extract_facets()` and `get_selection_facets()`: split, rip and separate of
  `doc/plans/mesh_modeling.md` catalog M9, composed on `Edit_mesh`, carrying a
  component selection through `Component_remap` (split and rip select the
  duplicated side).
- `erhe::geometry`: `erhe_geometry/operation/inset_faces.hpp`: `inset_faces()`
  with `Inset_faces_options` and `Inset_faces_result`: inset faces of
  `doc/plans/mesh_modeling.md` section 4.8 (region and individual, boundary,
  even and relative offset, edge rail, thickness, depth, outset,
  interpolate), composed on `Edit_mesh`, reporting the inset vertices with
  their thickness and depth directions, the inset facets and the rim facets,
  and carrying a component selection through `Component_remap`.
  `Edit_mesh::create_facet_from_corners()`, `set_facet_vertices()` and
  `set_corner_sources()`, and the free functions
  `compute_mean_value_weights()` and `compute_newell_normal()`
  (`erhe_geometry/edit_mesh.hpp`).
- `erhe::geometry`: `erhe_geometry/operation/subdivide_edges.hpp`:
  `subdivide_edges()` with `Subdivide_edges_options` and
  `Subdivide_edges_result`, and `get_selection_edges()`: subdivide edges of
  `doc/plans/mesh_modeling.md` section 4.5 (cuts, smoothness, only quads, the
  per-facet fill patterns including grid fill), composed on `Edit_mesh`,
  reporting the inner vertices, edges and facets and carrying a component
  selection through `Component_remap`.
- `erhe::geometry`: `erhe_geometry/operation/merge_vertices.hpp`: `merge_vertices()`
  with `Merge_type` (`at_center`, `at_position`, `at_first`, `at_last`,
  `collapse`) and `Merge_vertices_options`, and `merge_by_distance()` with
  `Merge_by_distance_options`: the merge operations of
  `doc/plans/mesh_modeling.md` section 4.4, composed on `Edit_mesh`, carrying a
  component selection through `Component_remap`. `Edit_mesh::set_vertex_sources()`
  replaces a scratch vertex's provenance; `Edit_mesh_operation::get_emitted_vertex()`
  returns the destination vertex of a scratch vertex after `emit()`.
- `erhe::geometry`: `erhe_geometry/operation/dissolve.hpp`: `delete_components()`,
  `dissolve_faces()`, `dissolve_edges()`, `dissolve_vertices()` and
  `dissolve_limited()` with the option classes `Dissolve_faces_options`,
  `Dissolve_edges_options`, `Dissolve_vertices_options` and
  `Dissolve_limited_options`: the delete and dissolve operations of
  `doc/plans/mesh_modeling.md` section 4.3, composed on `Edit_mesh`, carrying a
  component selection through `Component_remap`.
- `erhe::geometry`: `Geometry_operation::remap_component_selection()` keeps a
  remapped edge (or sub-edge) only when the destination has that edge, when
  the destination has an edge table: a merged or dissolved edge is no longer
  reported as selected while its surviving endpoints still are.
- `erhe::geometry`: `Geometry_operation::propagate_edge_sharpness_identity()`,
  called at the end of `post_processing()`: a source edge's `edge_sharpness`
  is set on the destination edge whose two vertices each derive with weight 1
  from that edge's two vertices, so creases survive every operation that keeps
  the edge (triangulate, kis), not only Catmull-Clark.
- `erhe::graphics`: `Alpha_mode` (`premultiplied` | `straight`) and a trailing
  `alpha_mode` parameter on both `Image_loader::open()` overloads (default
  `premultiplied`, the previous behavior): `straight` makes PNG / JPEG decode
  return the stored RGBA bytes without multiplying RGB by alpha.
- `erhe::graphics`: `Device_info::use_depth_clamp`: whether
  `Rasterization_state::depth_clamp_enable` is honoured (Vulkan: the
  `depthClamp` device feature; always true on OpenGL and Metal).
- `erhe::renderer`: `Minor_lines` and `Primitive_renderer::set_minor_lines()`
  (default `draw`): `skip` makes `add_sphere`, `add_cone`, `add_capsule` and
  `add_torus` emit only their self-visible major-style lines.
- `erhe::renderer`: `Primitive_renderer::set_minor_line_renderer(other)`:
  the shape helpers emit their minor-style lines through `other`'s bucket,
  so a bucket one stencil reference below lets the major-style lines win
  every shared pixel regardless of emission order.
- `erhe::renderer`: `Anti_aliasing` and
  `Debug_renderer::set_anti_aliasing()` / `get_anti_aliasing()` (default
  `on`): wide debug lines are drawn with analytic, energy-conserving
  coverage over a one-pixel fringe and fade below one pixel wide; `off`
  keeps the rasterized binary edge. The hidden pass dims in a fragment
  shader variant instead of a constant blend factor. Each pass is a core
  draw (fully covered fragments, stencil `greater_or_equal`: last fragment
  wins, so translucent lines of one bucket blend where they overlap) and a
  fringe draw (partial fragments, stencil `greater`: first fringe wins and
  never over a core), so overlapping fringes at polyline joints do not blend
  twice (`doc/erhe/renderer.md` "Line anti-aliasing").
- `erhe::graphics`: `Device_info::sub_pixel_precision_bits` (Vulkan
  `subPixelPrecisionBits`, `GL_SUBPIXEL_BITS`; 0 = not reported, Metal).
  `Shadow_renderer` logs an error below the 8 bits its caster vertex snap
  bound assumes, and a warning when the value is not reported.
- `erhe::scene_renderer`: `Light_shadow_limits::caster_vertex_rounding`,
  `Caster_vertex_extent` and a trailing `Light_projections::apply()`
  parameter `in_caster_vertex_extents` (one per caster mesh: the upper 3x3
  and translation of its `world_from_node`, the largest `|coordinate|` per
  axis of its node-space bounds): the per-light bound on the fp32 rounding
  of any caster vertex position, from the vertices' distance from their node
  origin, written to the light block's new `shadow_limits.x` and read by the
  minimum bias's position term. `Shadow_renderer::render()` gathers the
  extents with the caster bounds (every caster, whatever the fit settings).
- `erhe::scene_renderer`: `Light_shadow_limits` and
  `Light_projections::light_shadow_limits` (parallel to the slots, derived
  once per `apply()`): `raster_vertex_depth`, the vertex depth bound of the
  minimum bias's raster term (the largest caster-bounds depth for a
  depth-clamped directional pass, else 1; written to the light block's
  `view_origin.w`).
- `erhe::scene_renderer`: `Light_shadow_limits::distance_rays_valid`,
  `get_spot_distance_min_resolution(outer_spot_angle, Shadow_map_footprint)`
  and `Light_projections::report_distance_fallbacks()` /
  `reset_distance_fallbacks()`: the distance technique's minimum spot map
  resolution per cone angle and filter; a spot light below it is sampled with
  the depth technique (light block `shadow_index_packed.z` = 0).
- `erhe::scene`: `Shadow_map_footprint` (`erhe_scene/light.hpp`, the receiver
  filter's tap reach with its border width and coverage margin) and
  `Light_projection_parameters::shadow_map_footprint`;
  `erhe::scene_renderer`: `Shadow_renderer::Render_parameters::shadow_map_footprint`
  and a trailing `Light_projections::apply()` parameter of the same name. The
  2D shadow pass border is the footprint's border width, and the directional
  fit and spot projection keep covered receivers the coverage margin inside
  the map, so the spot frustum is wider than the outer cone and the stable
  directional projection wider than `2 * shadow_range`.
- `erhe::scene_renderer`: `get_shadow_depth_bits_axis(erhe::dataformat::Format)`
  (`erhe_scene_renderer/shader_key.hpp`): the `ERHE_SHADOW_DEPTH_BITS` variant
  axis value of a shadow map depth format (16 / 24 UNORM, 32 float, 0 none).
  `Forward_renderer::Render_parameters::shadow_depth_bits`,
  `Prewarm_parameters::shadow_depth_bits` and
  `Draw_list_renderer::Render_parameters::shadow_depth_bits` take this value
  for the shadow map actually sampled, not a requested bit count.
- `erhe::scene_renderer`: `Shader_debug::world_position` (36): the fragment
  world position as the color. `Base_render_parameters::shadow_debug_light_index`,
  the `Light_buffer::update()` parameter of the same name and
  `Light_block::shadow_debug_light_index` (`light_block.shadow_debug_light_index`
  in GLSL): the light slot `Shader_debug::shadow_visibility` shows, which now
  covers any shadow-mapped light including point lights.
- `erhe::graphics`: `Gpu_timer(Device&, const char* label)`,
  `Gpu_timer::begin()` / `end()` and `Scoped_gpu_timer`
  (`erhe_graphics/gpu_timer.hpp`): a GPU timer for an explicit range of one
  command buffer, such as a range of compute dispatches, next to the
  `Render_pass`-bound form. `Gpu_timer_impl` backends take a `Device&` instead
  of a `Render_pass&`.
- `erhe::geometry`: `Geometry::has_connectivity()` and
  `Geometry::has_edge_connectivity()` (`erhe_geometry/geometry.hpp`): whether
  the corner / edge connectivity tables are built for the current element
  counts.
- `erhe::geometry`: `Mesh_attributes::for_each_facet_attribute()`,
  `for_each_vertex_attribute()`, `for_each_corner_attribute()` and
  `for_each_edge_attribute()` (`erhe_geometry/geometry.hpp`): enumerate one
  element domain's attributes as (member name, `Attribute_present<T>&`); the
  const overloads pass `const Attribute_present<T>&`.
- `erhe::physics`: `Drive_force_mode` and `Constraint_axis_drive::mode`
  (`erhe_physics/iconstraint.hpp`): the KHR_physics_rigid_bodies drive
  `force` / `acceleration` mode, honored by both backends.
- `erhe::physics`: `fold_fixed_axis_values()`, `Fixed_axis_fold` and
  `restore_folded_fixed_values()` (`erhe_physics/joint_limits.hpp`): a fixed
  axis authored at a non-zero value folds into frame A, so both backends hold
  it at that value.
- `erhe::physics`: `Translation_limit_model`, `Joint_limit_shape::translation_model`
  / `distance` and `Joint_coordinates::distance` (`erhe_physics/joint_limits.hpp`):
  the sphere the Box3D distance joint enforces.
- `erhe::physics`: `Six_dof_joint_kind::distance`, `Six_dof_classification::min_distance`
  / `max_distance`, `damping_to_ratio()`, `Box3d_spring` and
  `drive_to_box3d_spring()` (`erhe_physics/box3d_six_dof_classifier.hpp`);
  `Six_dof_classification::axis` is the twist axis of a spherical joint.
- `erhe::physics`: `velocity_drive_gain()` (`erhe_physics/joint_limits.hpp`),
  and `Box3d_constraint::prepare_step()` / `Jolt_constraint::prepare_step()`,
  called by the world's `update_fixed_step()` before the engine step: a
  velocity drive's motor force bound follows the current velocity error.
- `erhe::scene_renderer`: view-relative positions (`doc/erhe/shadows.md`
  "View-relative positions"). `get_view_origin()` and
  `get_clip_from_view_relative()` (`erhe_scene_renderer/camera_buffer.hpp`);
  `Camera_struct::view_origin` / `clip_from_view_relative` (camera block);
  `Light_struct::view_origin` / `texture_from_view_relative` /
  `view_relative_from_texture` (light block), composed once per
  `Light_projections::apply()` into `Light_view_relative_transforms`
  (`Light_projections::light_view_relative_transforms`).

- `erhe::geometry`: `erhe_geometry/topology.hpp` topology walkers
  `walk_edge_loop()`, `walk_edge_ring()`, `walk_face_loop()`,
  `walk_boundary_loop()` and `walk_connected_region()`, with the delimit
  flag types `Edge_loop_delimit` / `Region_delimit` and the `Walk_shape`
  result (`open` | `closed`); and `Geometry::get_corner_edge(corner)`, the
  edge of the facet edge starting at a corner, valid until the next
  `build_edges()`.
- `erhe::geometry`: `erhe_geometry/edit_mesh.hpp` `Edit_mesh`, a mutable
  polygon mesh scratch with provenance, loaded from a `Geometry`, with the
  primitives `split_edge()`, `split_facet()`, `split_facet_edgenet()`,
  `join_facets()`, `join_facet_pair()`, `collapse_vertex()`,
  `weld_vertices()`, `separate_vertex()`, `delete_elements()` (with
  `Delete_context`) and `create_facet()`, their result enums
  `Join_result`, `Collapse_result` and `Edgenet_result`, and adjacency
  queries; and `operation::Edit_mesh_operation`, a `Geometry_operation`
  whose `emit()` writes the scratch into the destination through the
  provenance tables.

### Changed

- `erhe::graphics`: `Texture_create_info::make_view()` takes the view's base
  level and base array layer (default 0) and sets the view's extents to the
  source's at that level and its level and layer counts to what remains past
  the bases; a view whose extents do not match its image level is rejected.
- `erhe::graphics`: `device.hpp` forward-declares `Graphics_config`,
  `Surface_create_info`, `Shader_monitor`, `Shader_source_cache`, `Spirv_cache`
  and `erhe::frame_pacing::Frame_time_recorder` instead of including their
  headers (and no longer includes `buffer.hpp`, `surface.hpp`,
  `swapchain.hpp` or `erhe_math/math_util.hpp`); a translation unit using
  one of them includes its header. `Present_wait_result` moved from
  `swapchain.hpp` to `enums.hpp`. `Texture_reference` and
  `Texture_reference_user` moved to `erhe_graphics/texture_reference.hpp`,
  which `texture.hpp` includes.
- `erhe::math`: `Coordinate_conventions`, `Depth_range`, `Framebuffer_origin`,
  `Texture_origin` and `Clip_space_y_flip` moved from `math_util.hpp` to
  `erhe_math/coordinate_conventions.hpp`, which `math_util.hpp` includes.
- `erhe::graphics`: `Spirv_cache::get()` and `Spirv_cache::put()` take a
  `uint64_t compile_settings_hash` that is part of the entry key (the hash
  of every glslang setting affecting the output, computed by
  `glsl_to_spirv.cpp`); `put()` writes entries atomically.
- `erhe::graphics`: the three nine-parameter `Blit_command_encoder` copies
  take region value types: `copy_from_texture(Texture_location source,
  glm::ivec3 size, Texture_location destination)`,
  `copy_from_buffer(Buffer_texel_location, size, Texture_location)` and
  `copy_from_texture(Texture_location, size, Buffer_texel_location)`.
  `Texture_location` names a texture, slice, level and origin;
  `Buffer_texel_location` a buffer, offset, bytes per row and bytes per image.
- `erhe::math`: `Aabb::is_valid()` is replaced by `Aabb::is_valid_3d()`, which
  requires `min <= max` on all three axes (the old check accepted a box valid
  on any one axis, and a box with a NaN bound).
- `erhe::scene_renderer`: `Mesh_memory` rejects a temporary config at compile
  time (deleted rvalue constructor); it keeps a reference to the config.
- `erhe::scene_renderer`: draw-list color passes cull entries against the
  view frustum: `Draw_color_parameters::view_frustum_planes` (set by
  `Draw_list_renderer` for single-view passes), `Draw_statistics::culled_count`,
  and `Draw_list_entry::world_aabb` kept current by the transform hook. The
  draw-list overloads of `Primitive_buffer::update()` and
  `Draw_indirect_buffer::update()` take a per-entry pass mask
  (`std::span<const std::uint8_t>`) instead of the `Item_filter`.
- `erhe::graphics`: `Scoped_debug_group` / `Scoped_queue_debug_group` take
  the label as `std::string_view` (or `const Debug_label&`) and keep no copy;
  the backends copy it onto the stack (`erhe_graphics/debug_label_buffer.hpp`).
- `erhe::scene_renderer`: `bucket_primitives()` fills a `Render_bucket_list`
  (reused bucket storage, `clear()` keeps capacity) instead of a
  `std::vector<Render_bucket>`; `Render_bucket::reset()` added.
- `erhe::scene`: `Light`'s getters read a mirror of the effective property
  values, refreshed by the shared changed callback.
- `erhe::scene`: the copy constructors and copy assignments of `Xformable`,
  `Xform`, `Boundable`, `Gprim`, `Point_instancer`, `Light`, `Camera` and
  `Scene` are deleted (they aborted at run time); cloning goes through the
  `for_clone` constructors; `Scene` is `Item_kind::not_clonable` (`clone()`
  returns null). `Node_data::diff_mask()` and
  `Node_data::bit_transform` removed.
- `erhe::graphics`: `Scoped_buffer_mapping` (`erhe_graphics/scoped_buffer_mapping.hpp`)
  removed; it had no users.
- `erhe::physics`: `IWorld::debug_draw()` takes `(IDebug_draw&, glm::vec3
  camera_position)` instead of `erhe::renderer::Jolt_debug_renderer&`;
  `IDebug_draw` is reduced to `draw_line(from, to, color)` (RGBA), which the
  application implements over its line renderer. The Jolt backend adapts
  `JPH::DebugRenderer` itself (`erhe_physics/jolt/jolt_debug_renderer.hpp`,
  `get_jolt_debug_renderer()`), so `erhe_physics` no longer links
  `erhe::renderer`.
- `erhe::renderer`: `Jolt_debug_renderer` (`erhe_renderer/jolt_debug_renderer.hpp`)
  removed; `erhe_renderer` no longer links Jolt.
- `erhe::window`: `copy_to_clipboard()` moved from `erhe::utility`
  (`erhe_utility/clipboard.hpp`) to `erhe_window/clipboard.hpp`, namespace
  `erhe::window`; `erhe_utility` no longer links SDL.
- `erhe::geometry`: the Geogram `fmt::formatter` specializations moved from
  `erhe_log/log_geogram.hpp` to `erhe_geometry/geogram_format.hpp`;
  `erhe_log` no longer links geogram.
- `erhe::commands`: the XR bindings (`Xr_boolean_binding`, `Xr_float_binding`,
  `Xr_vector2f_binding`, `bind_command_to_xr_*_action()`,
  `get_xr_*_bindings()`) exist only with `ERHE_XR_LIBRARY_OPENXR`; without
  OpenXR `erhe_commands` does not link `erhe::xr`.
- `erhe::verify`: `ERHE_FATAL` / `ERHE_VERIFY` report through
  `erhe_report_fatal()`, which also passes the message and callstack to a
  handler set with `erhe_set_fatal_handler()`; `erhe::log::initialize_log_sinks()`
  installs one that writes them to `logs/log.txt`.
- `erhe::graph` links `erhe::item` PUBLIC; `erhe::item` no longer links
  `erhe::message_bus`, `erhe::rendergraph` no longer links `erhe::ui`, and
  `erhe::ui` no longer links `erhe::primitive`.
- `erhe::geometry`: `bevel_edges()` (`erhe_geometry/operation/bevel_edges.hpp`)
  gains segments and profile (`doc/plans/mesh_modeling.md` section 4.9, M13b):
  `Bevel_edges_options::segments` (default 1, the unchanged one segment
  bevel) and `Bevel_edges_options::profile` (default 0.5; a superellipse with
  exponent `1 / (1 - profile)`, 0 chamfer, 0.5 quarter circle, 1 square
  corner); each beveled edge becomes a strip of `segments` quads, a vertex
  with three or more beveled edges on a closed fan is filled by the cutoff
  patch, and an unbeveled edge shortened by the bevel keeps its sharpness.
  `Bevel_edges_result::boundary_vertices` / `boundary_directions` include the
  profile samples (directions exact for any amount), `edge_facets` lists every
  strip quad, `vertex_facets` includes the patch facets, and
  `Bevel_edges_result::beveled_edges` counts the beveled edges.
- `erhe::primitive`: a `GEO::Mesh` / `Geometry` with no facets builds to a
  valid empty primitive instead of failing or aborting: `build_buffer_mesh()`
  and `Primitive::make_renderable_mesh()` succeed with an empty `Buffer_mesh`
  (no ranges, no allocations), and `Primitive_raytrace(const GEO::Mesh&)` /
  `Primitive::make_raytrace()` succeed with no `IGeometry` (previously a
  zero-size `Cpu_buffer` aborted). `Build_context::is_empty()` added.
- `erhe::gltf`: `export_gltf()` skips a mesh primitive whose geometry has no
  facets, and writes a node whose mesh has no exportable primitive without a
  `mesh` (previously an empty glTF mesh, which fails to re-import).
- `erhe::commands`: key bindings with a modifier mask dispatch before key
  bindings without one (declaration order within each group), so a chord
  such as Ctrl+A reaches its binding even when a mask-less A binding, which
  matches any modifiers, was declared first.
- `erhe::renderer`: `Primitive_renderer::add_cone` and `add_capsule` classify
  their structural surface lines exactly instead of drawing them all in
  minor style: cone cap cross lines follow their cap's visibility and
  lateral generatrices the lateral facing test at their azimuth; capsule
  junction rings are split at the silhouette azimuths, cap profile arcs at
  the cap sphere's horizon, and generatrices follow the tangent-plane test.
  Only the axis stays minor.
- `erhe::renderer`: `Debug_renderer_config::primitive_type` defaults to
  `Primitive_type::line` (was `Primitive_type{0}`, i.e. `point`) and must be
  `line` or `triangle`; any other type fails an `ERHE_VERIFY` when its bucket
  is created. The point path, which never set a point size, is removed.
- `erhe::scene_renderer`: `Shadow_frustum_fit_settings::depth_clamp` selects
  the depth-clamp pipelines for the directional light passes only; spot
  passes always clip. `Shadow_renderer::render()` gathers the caster bounds
  when `depth_clamp` is on as well as with `fit_to_casters`.
- `erhe::scene_renderer`: `standard.vert` computes positions relative to the
  pass's view origin (relative to eye: the fp32 node translation minus the
  fp32 view origin, `precise`) and `gl_Position` from
  `clip_from_view_relative`, and the shadow
  casters and receivers (`sample_light_visibility()`,
  `sample_point_light_visibility()`, which now take the view-relative receiver
  position) work relative to the camera and to the light camera, so the
  shadow bias bounds no longer grow with the distance from the world origin.
  `Light_buffer::update_control()` drops `point_light_position`: the cube
  caster reads its face resolution from `shadow_map_resolution`.
- `erhe::scene`: `Light::get_texture_from_clip()` and
  `Light::get_clip_from_texture()` are public.

- `erhe::scene_renderer`: the `distance` shadow technique covers spot lights
  and stores, per texel of the R32F distance map, the caster plane's light
  distance on the texel's centre ray (radial for spot, linear light-space depth
  in world units for directional; `res/shaders/erhe_shadow_distance.glsl`),
  compared by `sample_light_visibility()` against the receiver plane on the
  same rays with derived bounds (`doc/erhe/shadows.md` "The distance
  technique"). `Shadow_renderer::Render_parameters::distance_bias_coeff` is
  removed; the second parameter of `Light_buffer::update_control()` and the
  `light_control_block` field are now `shadow_map_resolution` (was
  `shadow_distance_bias_coeff`), and the distance map and its fallback are
  cleared to `1e30`. The `VARIANT_SHADOW_CUBE` caster stores the farther of
  its plane's radial distance on the centre ray and its interpolated point's
  own distance (`doc/erhe/point_light_shadows.md` "Stored distance").
- `erhe::scene_renderer`: point-light cube shadows. The `VARIANT_SHADOW_CUBE`
  caster stores its primitive plane's radial distance on each texel's centre
  ray, and `sample_point_light_visibility()` (`res/shaders/erhe_light.glsl`)
  takes the receiver plane `vec4` of `get_receiver_geometric_normal()` as a
  fourth argument and replaces the fixed `max(0.05, 0.02 * distance)` bias
  with the derived one (`doc/erhe/point_light_shadows.md` "Receiver bias").
  The w component of `Light_buffer::update_control()`'s
  `point_light_position` is the cube face resolution in texels (was the far
  distance). New `c_min_point_shadow_resolution` (64,
  `erhe_scene_renderer/light_buffer.hpp`): the smallest face resolution the
  derivation holds for. New shader include `res/shaders/erhe_point_shadow.glsl`.
- `erhe::scene_renderer`: `Shadow_renderer::Render_parameters::cull_mode`
  defaults to `Shadow_cull_mode::cull_back` (was `cull_front`, which leaks
  light where a caster touches a receiver; `doc/erhe/shadows.md` "Shadow pass
  mechanics").
- `erhe::scene_renderer`: the receiver's minimum shadow bias
  (`doc/erhe/shadows.md` "Minimum bias"). `Shadow_renderer::Render_parameters`
  gains `shadow_bias_texel_scale` / `shadow_bias_origin_scale` (default 1),
  which `Shadow_renderer::render()` stores into the same-named
  `Light_projections` fields; `Light_buffer::update()` writes them to
  `Light_block::shadow_bias_scales` (`light_block.shadow_bias_scales` in
  GLSL). In `res/shaders/erhe_light.glsl`, `get_receiver_geometric_normal()`
  returns `vec4` (unit normal, error bound in radians; 0 when the plane is
  undetermined) and `sample_light_visibility()` takes that `vec4` in place of
  the `vec3` normal.
- `erhe::scene_renderer`: `Shadow_renderer::Render_parameters::depth_bias_constant`
  / `depth_bias_slope` are signed toward the light under either depth
  convention (negative moves the stored caster depth away from the light);
  `Shadow_renderer::render()` negates them for forward-Z. They were passed to
  the device unconverted, which flipped their meaning under forward-Z.
- `erhe::scene_renderer`: `Ddgi_parameters::tiles_per_row`
  (`erhe_scene_renderer/light_buffer.hpp`), written to
  `light_block.ddgi_texels.z`: the probe field atlases place probe
  (x, y, z) at tile index `x + counts.x * (z + counts.z * y)` wrapped into
  rows of `tiles_per_row` tiles (`res/shaders/erhe_ddgi_tiles.glsl`), so a
  large grid stays within the texture size limit. `Ddgi_parameters::is_valid()`
  requires `tiles_per_row > 0`.
- `erhe::physics`: `Physics_joint_settings` no longer warns about acceleration
  mode drives; the mirror carries the mode.

- `erhe::commands`: `Binding_desc` (`erhe_commands/binding_desc.hpp`), a value
  description of one binding with a compact text form (`to_string()`,
  `parse()`) and a display label (`to_display_string()`), plus
  `Binding_kind`, `Input_kind` and `get_input_kind()`.
- `erhe::commands`: user-editable bindings on `Commands`:
  `get_input_kind()`, `has_binding_override()`, `get_default_bindings()`,
  `get_effective_bindings()`, `set_binding_override()`,
  `clear_binding_override()`, `clear_all_binding_overrides()`,
  `get_binding_overrides()`, `apply_binding_overrides()` and
  `get_binding_conflicts()`, with the `Binding_override` and
  `Binding_conflict` types; `Binding_desc::overlaps()`;
  `Menu_binding::get_shortcut_label()` / `set_shortcut_label()`;
  `Commands::add_bindings_changed_callback()`, called after every dispatch
  table rebuild.
- `erhe::imgui`: `to_erhe_keycode(ImGuiKey)` and `to_erhe_mouse_button(int)`
  (`erhe_imgui/imgui_host.hpp`), the inverse of the input mapping
  `Imgui_host` feeds ImGui with.
- `erhe::window`: `keycode_from_string()` and `mouse_button_from_string()`,
  the inverses of `c_str(Keycode)` / `c_str(Mouse_button)`.

- `erhe::codegen`: `Config_persistence` (`read_write`, `read_only`) with
  `set_config_persistence()` / `get_config_persistence()`
  (`erhe_codegen/config_persistence.hpp`), a process-wide policy for
  configuration files.
- `erhe::imgui`: `Imgui_host::load_pending_imgui_ini()` (protected); a derived
  host calls it right before `ImGui::NewFrame()`.
- `erhe::imgui`: `is_input_owned_elsewhere(ImGuiWindow*)`
  (`erhe_imgui/imgui_helpers.hpp`) and
  `Imgui_window::is_input_owned_elsewhere()`: whether Dear ImGui is in the
  middle of an interaction (an active item, a held mouse button) that the
  window does not own.
- `erhe::physics`: `get_contract_joint_limits()` - the joint contract (the
  six per-axis limits in the D6 convention: twist about X, independent swing
  about Y and Z) as a `Joint_limit_shape`, independent of the backend; and
  `describe_box3d_incompatibility()` (`erhe_physics/box3d_six_dof_classifier.hpp`),
  why Box3D would not simulate given limits exactly.
- `erhe::physics`: `get_enforced_joint_limits()`, `Joint_limit_shape`,
  `Swing_limit_model`, `Joint_coordinates`, `measure_joint_coordinates()`,
  `Joint_range_check`, `check_joint_range()`, `is_within()`,
  `get_swing_axes()`, `pyramid_swing_rotation()` and `pyramid_swing_direction()`
  (`erhe_physics/joint_limits.hpp`): the six-DOF limits the built backend
  enforces, and the current joint coordinates measured in its convention.
- `erhe::renderer`: `View::pixel_scale`, physical pixels per logical pixel of
  the view's render target (default 1.0).
- `erhe::scene_renderer`: `Camera_view_input::pixel_scale` (default 1.0);
  `Content_wide_line_renderer` multiplies a negative (screen-space) line width
  by it.

### Changed

- `erhe::physics`: the Box3D six-DOF classifier header moved from
  `erhe_physics/box3d/box3d_six_dof_classifier.hpp` to
  `erhe_physics/box3d_six_dof_classifier.hpp` and is compiled into every build,
  not only the Box3D backend.

- `erhe::renderer`: `Debug_renderer::view_from_camera()` takes a
  `pixel_scale` parameter after `viewport` (stored in `View::pixel_scale`).
- `erhe::codegen`: `save_config()` writes nothing and returns false while the
  config persistence policy is `read_only`.
- `erhe::imgui`: under a `read_only` config persistence policy an
  `Imgui_host` reads its layout ini before its first frame and never writes
  it (`io.IniFilename` stays null).
- `erhe::commands`: `Commands::bind_command_to_key()` and
  `bind_command_to_mouse_button()` take a `Button_trigger` in place of the
  `bool pressed` / `bool trigger_on_pressed` argument; a key binding can
  trigger on `Button_trigger::Any` and the command reads the pressed state
  from `Input_arguments::variant::button_pressed` (key events now fill it and
  the modifier mask). `Key_binding::get_pressed()` is replaced by
  `get_trigger()`; `Key_binding::get_modifier_mask()` and
  `Mouse_button_binding::get_trigger()` are added. `test_button_trigger()` is
  added next to `Button_trigger`.
- `erhe::commands`: `Commands::register_command()` requires a unique,
  non-empty command name and aborts on a duplicate.
- `erhe::commands`: the key, mouse and controller `bind_command_to_*()` calls
  declare default bindings; the dispatch tables (`get_key_bindings()`,
  `get_mouse_bindings()`, ...) are rebuilt from defaults and overrides at the
  start of the next `tick()` or by `sort_bindings()`, so they are empty until
  then. Binding one command to inputs of two kinds (e.g. a key and a mouse
  drag) aborts.

### Fixed

- `erhe::graphics`: on OpenGL a `Texture_create_info::sample_count` of 1
  creates a single-sample texture, as on Vulkan and Metal (it selected the
  multisample target, so a 1-sample depth attachment paired with a 0-sample
  color attachment made an incomplete framebuffer); the OpenGL
  `Render_pass::get_sample_count()` treats attachment counts 0 and 1 as the
  same single-sample count and returns 1 for a pass without attachments.
- `erhe::primitive`: building a Geometry from a `Triangle_soup` whose
  indices do not start at 0 (or skip vertices) no longer indexes outside its
  tables: positions are colocated over the used vertices only, and only the
  used vertices' attributes are read.
- `erhe::gltf`: `parse_gltf` skips a primitive with an index at or past its
  vertex count (logged) instead of reading outside the vertex data.
- `erhe::geometry`: `Geometry::build_edges()` creates one edge per vertex
  pair when two facets traverse the pair in the same direction (a winding
  flip between them); it created a second, facet-less edge for the pair.

- `erhe::geometry`: `Geometry::update_connectivity()` orders the corners
  of every vertex into a fan (`get_vertex_corners()`); it stopped at the
  first vertex with fewer than three corners, leaving the corners of every
  later vertex of an open mesh unordered. An open fan (boundary vertex)
  runs from one boundary edge to the other.

- `erhe::commands`: `Command_binding::c_type_strings` misses no `Type` any
  more (it lacked `Controller_axis` / `Controller_button`), and
  `Controller_button_binding::get_type()` returns `Type::Controller_button`
  instead of `Type::Xr_boolean`.

- `erhe::renderer`: a negative `Primitive_renderer::set_thickness()` (constant
  screen-space width) scaled with the viewport width and the camera field of
  view; it is now `-thickness` logical pixels times `View::pixel_scale`.
