# Graph editor: remaining shared-layer work

Status: proposed

Extends `doc/editor/graph_editor.md`, which describes the graph editor as built. This
plan holds what is not shared yet and the open questions around it.

## Window code still per editor

`collect_selected_nodes()`, `find_graph_editor_node()` and the target selector
row are alike in the geometry and texture graph windows.

## C8 - dedup the MCP / create-UI / scene save-load boilerplate

The ~9 twin MCP tool bodies (`mcp_server_graphs.cpp`), the two `scene_root`
"Create Graph *" context-menu branches and the parallel scene save / load
blocks are payload-blind over `<Asset, Window, folder member, write / read
fn>`. Short bodies, more surface; it builds on the
shared asset-lookup helpers that already exist.

## Relocate the gradient / curve editors

`texture_gradient_editor` / `texture_curve_editor` live in
`texture_graph_widgets.*`. They are general node-content widgets like the
combos and steppers and belong in `graph_editor_widgets` once a second
consumer appears; they carry an `erhe_texgen` dependency, which is why the
otherwise dependency-free shared widgets header does not hold them yet.

## Modernize or retire the legacy shader graph

`src/editor/graph/` is the prototype the two current graphs were forked from,
and `doc/editor/graph_editor.md` lists what it lacks. Either retrofit it onto the
shared layer - it needs the dirty flag, parameter (de)serialization, undo, a
factory type name and an owning asset - or remove it once nothing needs it.

## A fifth graph feature

Whatever it is, build it directly on the shared layer: a payload type, a node
set, a factory, an evaluation strategy and an asset with its consumption
model.
