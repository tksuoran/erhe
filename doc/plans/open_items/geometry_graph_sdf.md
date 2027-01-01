# Open items: Geometry graph, SDF, mesh editing

Status: in progress

One topic of `doc/plans/open_items.md`, which states the rules of the list.

Read first: `doc/editor/geometry_nodes.md`; mesh editing:
`doc/editor/mesh_modeling.md`.

## An agent can close

- Repair of Extrude Faces, as bevel and inset were: `doc/plans/geometry_graph/extrude_faces.md`, steps in its order, all by Fable.
- **After the repair of Extrude Faces: one implementation of each operation for the geometry graph and the editor's own tools** (the
  user, 2027-01-01). Review every operation outside the graph (Operations window, mesh component tools, transform tool, MCP tools)
  against its node. Seen so far: bevel and inset call the same library function, the tools without its limit; the extrude of the
  transform tool (`mesh_component_extrude.cpp`) shares `detach_facets_with_walls()` alone and has normals of its own (the mean of a
  subset or of a vertex, so slanted faces do not keep the distance), no flat faces, no limit, stretched textures; its edge and vertex
  modes have no node. A drag needs a fixed topology: a tool can show the limit while it drags and clamp and weld at the commit.
- **After one implementation: a "cut" option of the Extrude Faces node** (the user, 2027-01-01: "Proceed as recommended"), off by
  default. Faces that move into the solid cut their swept volume out with a Boolean (`mesh_boolean`'s code) in place of walls: a hole through the
  solid, a pocket that opens into a tunnel or an older pit, a lower box for a whole top sunk. To settle: tags (`side` for walls, the
  tags of the faces for the floor), textures and sharpness through the Boolean, its facet order that differs from run to run (below),
  coplanar leftovers, the cost, `vector` with faces moving in and out. Plan with cases first, by Fable, as the repair was.
- Bevel and inset stop where an edge is used up, so a rim cannot be wider than about the rounding of its panel. Letting
  edges vanish as the amount grows (events, for the nodes only): `inset_faces.md` and `bevel_edges.md` "Out of scope".
- `mean_value_weights()` of `mesh_component_transform.cpp` (the drag of mesh components) has thresholds of its own in float;
  those of `edit_mesh.cpp` had the same fault and are repaired (`doc/erhe/geometry.md` "Mean value weights").
- Shadow dots on normalized join and kis meshes (`creation_1`, violet ring and
  "Gyro Kis" sphere, "Warm Key" light): a point shadow lookup extends the plane
  of a sliver triangle over a texel of about 1 cm. The ring is a torus projected
  to a sphere, two layers in one place (1664 of 4096 triangles face inward); the
  sphere's gyro ratio of 0.5 gives edges of zero length.
  The red gyro sphere, whose fans have no slivers, has 8 dark pixels left of 705.
  The green sphere of the same picture has dotted lines along the triangles of its polygons; its cause is not looked at.
- A lightmap set on disk is taken for a mesh whose chart layout has changed since: the unwrap starts at corner 0 of a facet
  (`make_atlas.cpp`), and the manifest (`lightmap_tile_io.hpp`) checks the region table only. From reading the code; seen when
  the corner order of gyro meshes changed. Until then such a scene needs a new bake.
- Faster tests, evaluation and loading of the geometry graph, less memory:
  `doc/plans/geometry_graph/evaluation_speed.md`, step by step in its order.
- `Imgui_renderer::render_draw_data()` replaces its retained texture references
  only in a frame that draws an image: when a hidden graph window was the only
  one with images, its last preview textures stay in use until an image is drawn.
  Seen after the scene closed too (the group menu steps of `group_convert`).
- One test run that closed the scene after each section logged 17 "scene-close
  leak: Graph_mesh" warnings after `group_edit`; not reproduced in a second try.
- A Boolean gives its facets, edges and corners in another order from run to
  run (same shape). Likely cause, from reading Geogram's
  `mesh_surface_intersection.cpp`: threads append under a spinlock in the order
  they finish: the facet intersections (`:402`, then sorted by `f1` only), the
  new triangles and vertices (`MIT.commit()`, `:553`) and the coplanar groups
  (`:2155`). A fix in the fork gathers per item and appends in item order.
  Upstream (2026-12-22) made only the random shuffle and CVT remeshing
  deterministic (issue 282, closed); its main still has these three places.
- `make_atlas()` keeps facets without area from Geogram: https://github.com/BrunoLevy/geogram/issues/423 asks whether the caller
  or Geogram handles them. When Geogram does, remove `Atlas_input` (`make_atlas.cpp`). Not covered: a polygon with area whose
  first corners are on a line, if Geogram splits its chart into single triangles.
- Material Maker import of geometry-only inline graphs as geometry groups:
  step S7 of `doc/plans/geometry_graph/groups.md`, deferred for its small use (12 library files).
- Mesh editing: no weld after an in-place edit; per-facet texcoords with
  seams keep no LOD chain; a reparent that changes only the carrier is not
  re-resolved.
- A USD save keeps only the first link of a multi-link input pin (Join), so the
  others are lost on reload: `Usd_node_graph_pin` holds one source; the fix
  changes the `erhe::usd` API (smoke section `group_usd` avoids such pins).
- A geometry graph run that throws loses the dirty state of the top-level nodes
  it did not reach, so they stay stale until edited; re-marking them must not
  start the failing run again every frame (`adopt_evaluation_state()`).

- A Graph Mesh made under an Xform (`create_graph_mesh` with `parent_id`) comes back from a save to .glb and a load as a `Typed`
  prim and a second asset `<name>_1`. One in the scene's Scope loads right.
- `set_node_graph_mesh` takes a node by name alone, the first of that name: give it `node_id`, as the other node tools have.
  `delete_nodes` lists the id of a deleted Graph Mesh twice in `deleted`.
- Flat shaded and twisted faces show faint dark stripes of shadow map self shadowing (demonstration `modifiers.json`, the twisted
  bar); they go with `cast_shadow` off.

## Needs another platform or hardware

- The headset pick path of the raymarched SDF (`Headset_view::update_id_render()`
  and `update_hover_with_id_render()`, commits 19935954a and feb1c50e7) is
  not compiled on macOS (no OpenXR): build an OpenXR tree (Windows, Linux or
  the Quest) and hover an SDF with the controller ray.

## Needs the user

- Edge lines of node previews with the viewport's wide lines
  (`Content_wide_line_renderer`) in place of the solid wireframe variant: full
  width at outlines, no notches at triangle diagonals. Offered on 2026-12-22, not
  answered; each preview then needs the wide line preparation before its render.
- Mesh report, 2D regions, tags, selections, modifiers, the repaired bevel and inset: the decisions for review in
  `doc/plans/geometry_graph/regions_tags_selections.md`, `bevel_edges.md` and `inset_faces.md`, and a look at the demonstration
  scene (`creation_28_region_workshop.py --windowed`).
- Reusable and nested groups: the hands-on test,
  `doc/plans/geometry_graph/groups.md` step S8.
- Mesh modeling user-interactive checks (`doc/plans/mesh_modeling.md`).
- Geometry Spreadsheet: the hovered row's highlight in the viewport
  (`doc/editor/geometry_spreadsheet.md` section 5); the headless camera could
  not show it.

## On hold

- **35.** Analytic 3D SDF nodes in the geometry graph, with the raymarched
  preview: phases 1 - 8 built (8b is `doc/plans/geometry_graph/nanovdb_preview.md`);
  phase 9 (material ids) is future work (`doc/plans/geometry_graph/sdf3d.md` "Execution").
