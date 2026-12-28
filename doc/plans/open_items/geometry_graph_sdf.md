# Open items: Geometry graph, SDF, mesh editing

Status: in progress

One topic of `doc/plans/open_items.md`, which states the rules of the list.

Read first: `doc/editor/geometry_nodes.md`; mesh editing:
`doc/editor/mesh_modeling.md`.

## An agent can close

- Gyro with a ratio above 0.5 folds the mesh: the split points at `ratio` and
  `1 - ratio` change their order on the edge (`gyro.cpp`), so one of five
  triangles of a sphere faces inward and shadows its neighbours. 0 to 1 is the
  range of the node and of `scripts/geometry_nodes_smoke_test.py` (0.9).
  Decide between a range up to 0.5 and the mirrored twist above it.
- Shadow dots on normalized gyro and join meshes (`creation_1`, red sphere,
  violet ring, "Warm Key" light): the split points of a gyro pentagon are almost
  on one line, so its triangles are slivers down to 0.06 mm high, and a point
  shadow lookup extends the sliver's plane over a texel of about 1 cm. The
  ring is a torus projected to a sphere, two layers in one place (1664 of 4096
  triangles face inward). Try a triangulation that avoids slivers first.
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
