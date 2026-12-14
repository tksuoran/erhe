# Open items: Geometry graph, SDF, mesh editing

Status: in progress

One topic of `doc/plans/open_items.md`, which states the rules of the list.

Read first: `doc/editor/geometry_nodes.md`; mesh editing:
`doc/editor/mesh_modeling.md`.

## An agent can close

- **45.** Geometry graph caching: output meshes stored like the texture graph
  bakes (`doc/plans/texture_graph_memory.md`); a plan to write first ("Editor
  features" below). The release of hidden graphs is built.
- Geometry graph caching: the residency is built
  (`doc/editor/geometry_nodes.md` "Residency"). Left is storing the output
  meshes in the editor asset and the cache database, as the texture graph
  bakes are (`doc/plans/texture_graph_memory.md` "Later"), so a load evaluates
  no unchanged graph. Needs a plan: an input key over the graph, its group
  files and the brushes, scene meshes, curves and transform drivers its source
  nodes read; and a graph whose mesh came from the store starts released.
- Mesh editing: no weld after an in-place edit; per-facet texcoords with
  seams keep no LOD chain; a reparent that changes only the carrier is not
  re-resolved.

## Needs another platform or hardware

- The headset pick path of the raymarched SDF (`Headset_view::update_id_render()`
  and `update_hover_with_id_render()`, commits 19935954a and feb1c50e7) is
  not compiled on macOS (no OpenXR): build an OpenXR tree (Windows, Linux or
  the Quest) and hover an SDF with the controller ray.

## Needs the user

- Mesh modeling user-interactive checks (`doc/plans/mesh_modeling.md`).
- Geometry Spreadsheet: the hovered row's highlight in the viewport
  (`doc/editor/geometry_spreadsheet.md` section 5); the headless camera could
  not show it.

## On hold

- **35.** Analytic 3D SDF nodes in the geometry graph, with the raymarched
  preview: phases 1 - 8 built (8b is `doc/plans/geometry_graph/nanovdb_preview.md`);
  phase 9 (material ids) is future work (`doc/plans/geometry_graph/sdf3d.md` "Execution").
