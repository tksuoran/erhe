# Graph editor

Stability: mostly stable

erhe's **graph editor** is a node-based editing surface built on the
`erhe::graph` DAG framework and the `erhe::imgui` node-editor canvas (an
`ax::NodeEditor` fork). Two feature graphs use it today, sharing one editor-level
layer:

- **Geometry graph** (`src/editor/geometry_graph/`) - authors procedural mesh
  geometry (primitives, Catmull-Clark / Conway operators, CSG, point
  distribution / instancing). Its output is a **`Graph_mesh`** content-library
  asset; a scene `Node` consumes it through its own
  **`Geometry_graph_mesh.graph_mesh`** value. See [`geometry-nodes-plan.md`](geometry_nodes.md) and
  [`geometry-graph-mesh-plan.md`](geometry_graph_mesh.md).
- **Texture graph** (`src/editor/texture_graph/`) - authors procedural textures
  by Material-Maker-style GLSL composition. Its output is a **`Graph_texture`**
  content-library asset; a `Material` texture slot sources from it. See
  [`texture-graph-plan.md`](texture_graph.md) and
  [`graph-texture-plan.md`](graph_texture.md).

A third, older **shader graph** (`src/editor/graph/`, `Graph_window`) is the
prototype the other two were forked from. It predates the current
asset/undo/serialization model and is intentionally *not* built on the shared
layer (see [Legacy shader graph](#legacy-shader-graph)).

The editor-level machinery common to the geometry and texture graphs lives in a
shared **`src/editor/graph_editor/`** layer (namespace `editor`). This document
describes the graph editor and its features as built; the numbered `C` labels
name the shared-layer pieces that source comments cite.

## Table of Contents

1. [User-facing features](#user-facing-features)
2. [Architecture](#architecture)
3. [Canvas rendering (native resolution)](#canvas-rendering-native-resolution)
4. [The shared layer (`src/editor/graph_editor/`)](#the-shared-layer-srceditorgraph_editor)
5. [Per-editor code](#per-editor-code)
6. [Assets, bindings and the consumption model](#assets-bindings-and-the-consumption-model)
7. [Evaluation](#evaluation)
8. [Serialization and persistence](#serialization-and-persistence)
9. [MCP surface](#mcp-surface)
10. [Legacy shader graph](#legacy-shader-graph)
11. [Verification](#verification)
12. [Key files](#key-files)
13. [Future work](#future-work)

---

## User-facing features

Common to both the geometry and texture graph windows:

- **Node canvas.** A pannable / zoomable `ax::NodeEditor` canvas. Each node draws
  a header row, input pins on the left edge, output pins on the right edge, and
  its parameter widgets in the center ([Node layout](#node-layout)). A zoom overlay shows the current zoom in
  the corner. Zoom is authored in screen space so frames, pins, text and widgets
  scale together - see [Canvas rendering](#canvas-rendering-native-resolution).
- **Title colors.** The header row is filled with the color of the node's
  palette category, grouped as in Material Maker's library: simple sources
  (Generators, Gradients, Fill, Primitives, Sources), SDF, patterns, filters
  (also Channels, Operations, Conway), color, transform (also Points),
  workflow (Groups, Output, Combine, Library) and misc (Utility, Values).
  `Graph_editor_window_base::get_node_header_color()` maps a node's factory
  type through the palette; a type outside the palette (an embedded
  Material Maker node) gets no fill. The title text carries a drop shadow,
  and the node border is drawn over the fill (`c_NodeBorderChannel` of the
  node editor sits above the user background channel the fill goes to).
- **Pin labels on hover.** Pin labels are hidden by default; while a pin is
  hovered, the labels of every pin on that node edge show outside the node,
  beside their sockets. A node's Node Properties "Pin labels" width above 0
  (at least 20) shows the labels in columns instead (the rendergraph viewer
  uses 150).
- **Node palette** (companion window). A searchable, categorized list - a filter
  box plus one collapsing header per category whose entries spawn a node. Lives
  in a separate `Graph_editor_palette_window` so the palette and the canvas can
  be docked / sized independently.
- **Canvas "Add node" context menu.** Right-click the canvas background for a
  submenu-per-category menu that spawns a node at the cursor. Shared by both
  windows. Both list "Values", the constant of each value type. Labels are
  unique within a category; an item's ImGui ID is its type name.
- **Node "Copy Path".** The node context menu's "Copy Path" copies one line
  naming the right-clicked node: the window, the scene, the Graph Texture or
  Graph Mesh (its content-library path and id) or the open group asset, then
  the node's id (the id the MCP graph tools take), name and type, and for a
  node imported from Material Maker its source node
  (`doc/editor/texture_graph.md` "Parity export"), e.g.
  `texture graph: scene 'Default Scene' / Graph Texture 'Textures/Graph Textures/clay' (id 3198) / node 3199 'FBM Noise' (fbm)`.
- **Type-safe, color-coded pins.** Every pin has a *key*; the graph's
  `are_keys_compatible()` decides which keys link, and each key has a fill color so legal connections are
  visible before a drag is even attempted. A pin shows as a filled disc of
  its key color straddling the node border; its hit rect is the larger square
  around the disc. A link that would create a cycle is
  refused.
- **Delete and clipboard keys.** Delete and Ctrl+X / C / V / D (and the Edit
  menu items), while the window holds the edit focus, act on its canvas - the
  selected nodes and links - and never touch the scene selection
  (`doc/editor/selection.md` "Edit focus"). Ctrl+G groups the selected nodes of
  a geometry graph (`doc/editor/geometry_nodes.md` "Groups").
- **Undo / redo.** Node add / delete (with its links and canvas position),
  link connect / disconnect, and parameter edits are each undoable operations on
  the shared `Operation_stack`. A parameter edit commits **one** operation per
  completed widget gesture (on widget deactivation).
- **Parameter rows.** A parameter is one row: its label on the left, its
  value editor on the right, the editors of one node aligned at the node's
  widest label (measured the frame before, in font-size units). A label wider
  than half the row ends in an ellipsis. Node `imgui()` code calls
  `graph_parameter_row(label)` before each value widget; editors that need the
  full width (gradient, curve, polygon, previews) keep their label on a line
  of its own.
- **Parameter widgets.** Node content uses ordinary ImGui widgets: drag
  floats / ints, `imgui_enum_combo` dropdowns, `imgui_color_edit` swatches with
  the real color picker, and (texture only) gradient and curve editors. A
  reference to a scene item (material, brush, scene mesh, scene) is an
  `imgui_item_combo` dropdown over the candidates; with a drop resolver it is
  also a drop target for an item drag (item tree, content library, an item
  reference field) whose item resolves to one of the candidates - a dragged
  node resolves to its mesh for the Scene Mesh node. Every one of them takes a
  `scale` that the nodes fill with `content_scale()`.
- **Explicit per-window target asset (Issue #252).** Each window edits one
  explicit target asset (a `Graph_mesh` / `Graph_texture`), chosen with a target
  selector row at the top of the window (drag-drop, pick, or clear) - decoupled
  from the global selection. Node selection lives purely in the canvas, so
  selecting a graph asset never puts its nodes in the global selection and a
  Delete cannot take the whole asset with them.
- **Multiple window instances.** "Open Editor" (content-library context menu /
  double-click) opens additional graph windows on other assets via the
  `Editor_windows` manager (Issue #252). The primary window persists its layout;
  extra instances get a unique title and no ini label.
- **Content-library assets.** A graph lives only as a selectable, serializable
  content-library asset. Create one with the Scene Hierarchy's right-click
  "Create" > Graph Mesh / Graph Texture on any prim (which also targets the
  graph window at it), or over MCP.

Geometry-graph-specific:

- Node categories: **Primitives** (box, sphere, torus, cone, disc),
  **Operations** (subdivide, conway, transform, lattice, triangulate, normalize,
  reverse, repair), **Points** (distribute, instance, realize), **Combine** (join,
  boolean), **Values** (float, integer, vector, math), **Groups** (group_input,
  group_output, group), **Output**.
- The output node can attach the baked mesh to a scene `Node` and optionally give
  it physics (static / kinematic / dynamic from a generated convex hull).
- **Group nodes** load a sub-graph from a file and evaluate it inline.

Texture-graph-specific:

- Nodes are data-driven from a descriptor registry (generators, filters, SDF,
  color, etc.), plus explicit sink nodes (output, material output, buffer).
- Gradient and curve parameter editors (custom widgets).
- Node preview thumbnails render each node's composed subtree.
- A "Reseed all" control re-randomizes seeded nodes.

---

## Architecture

### `erhe::graph` foundation

The low-level DAG lives in `src/erhe/graph/` (`erhe::graph`): `Graph` (owns
`Node*` + `Link`, provides `connect` / `disconnect` / `sort` /
`would_create_cycle` / `register_node`), `Node` (typed input/output `Pin`s, a
unique graph id), `Pin` (a connection point with a *key* and a slot index), and
`Link` (a directed source-pin -> sink-pin connection). It is payload-agnostic and
also underpins the render graph. See `doc/erhe/graph.md`.

The editor undo system (`src/editor/operations/`) - `Operation` and
`Operation_stack` - is likewise payload-agnostic and used unchanged.

### Layering

```
erhe::graph  (Graph / Node / Pin / Link)         <- shared low-level DAG
   |
src/editor/graph_editor/  (shared editor layer)   <- this document
   |                    \
geometry_graph/          texture_graph/            <- per-feature code
   |                          |
Graph_mesh asset          Graph_texture asset       <- content-library assets
   |                          |
Node graph_mesh value     Material texture slot      <- scene consumers
  (an attached value)        (texture_source)
```

The split follows one rule: **payload-blind machinery is shared; the payload and
its genuine per-editor seams stay per-editor** (behind a template parameter or a
virtual hook). "Payload" means the value that flows along a link - a
`Geometry_payload` (a value `std::variant` of geometry / scalar / vector /
material / point-cloud / instances) versus a `Texture_payload` (a lazy reference
to a producing node's output, composed to GLSL at sinks). These are different in
*kind*, so payload storage, fan-in accumulation, the node factory and the
evaluation strategy are never unified - only the machinery around them is.

---

## Canvas rendering (native resolution)

The vendored `ax::NodeEditor` canvas (`src/erhe/imgui/erhe_imgui/
imgui_canvas.*`, `imgui_node_editor*.{h,cpp,inl}`) renders at native
resolution: everything is laid out and drawn directly in SCREEN space at the
zoomed size. `ImGuiEx::Canvas` keeps pan / zoom state and the mapping
`screen = canvas_pos * scale + origin` and nothing else - it post-transforms
no vertices or clip rects, fakes no `io.MousePos` / viewport / `window->Pos`,
and applies no AA fringe compensation. Glyphs are baked at the zoomed size
through ImGui 1.92's dynamic fonts, so text stays crisp at any zoom, and pins,
frames and links are vector shapes that scale by construction.

Coordinate model:

- Node, pin and group bounds are STORED in canvas units. `EndNode` measures
  the group in screen space and stores `ceil(size / zoom)`; the ceil is what
  keeps a node's stored size stable across zoom levels, since font metrics are
  not linear in size.
- The editor's own drawing goes through one helper set on
  `Detail::EditorContext`: `DrawPos` (point to screen), `DrawVec` (vector, no
  translation), `DrawLen` (thickness / rounding / radius, times the view
  scale), `DrawRect`, and `HitMouse()` = `ToCanvas(real mouse)` for hit tests.
  `ToCanvasVec` is the inverse of `DrawVec` and is what every
  `GetMouseDragDelta` applied to canvas-space bounds needs - a drag or resize
  delta is real screen pixels now. Missing that conversion is the easiest way
  to break dragging.
- Two sites are already true screen space and stay raw: the canvas outer
  border, drawn after `Canvas::End()`, and `NavigateAction::MoveOverEdge`,
  which runs before `Canvas::Begin()`.
- `Object::IsVisible()` maps bounds through `ToScreen` before
  `ImGui::IsRectVisible`, because that test is against the screen-space clip
  rect: a canvas coordinate outside the widget's screen numeric range would
  otherwise cull a node's background and border while its content, submitted
  through a separate path, kept drawing.
- The view zoom is restricted to whole-pixel node font sizes, zoom =
  n / font px (`NavigateAction::SnapZoomToFontPixels`, applied in
  `EditorContext::Begin` before the view reaches the canvas). ImGui rounds
  font sizes to whole pixels, so at any other zoom the rows inside a node
  would stay put for a few frames of a zoom animation and then jump while the
  frames and links scale smoothly. The snap keeps the mouse-wheel anchor (or,
  otherwise, the view center) fixed on screen, and a wheel step moves at least
  one font pixel.
- `NodeBuilder::Begin` places the cursor at `ToScreen(node_pos)`, pushes the
  font at `FontSizeBase * zoom` and pushes the layout-relevant style metrics
  (frame padding, item spacing, item inner spacing, indent spacing, frame
  rounding, grab min size) and the node padding scaled by zoom, all balanced
  in `End()`. The scaled spacing and padding metrics are rounded to whole
  pixels, since ImGui truncates the cursor to a pixel after every line.
- Node CONTENT is authored in screen space at the zoomed size, so every
  hardcoded pixel constant a node uses - table column widths,
  `SetNextItemWidth`, pin half-extents, preview sizes - is multiplied by
  `Graph_editor_node::content_scale()`, which is the view zoom
  (`EditorContext::GetCurrentZoom()`, the view scale, not its reciprocal).

### Parameter gestures

A drag of a widget of a node is a gesture on its parameters, and Escape
cancels it. A tool or another window makes one with
`Graph_editor_node::begin_parameter_gesture()` before its first change, step
after each, then commit, release (the caller records the change) or cancel.
The owner of a geometry graph may show each step beyond the graph
(`IParameter_preview`).

A node takes no NaN and no infinity, as an undo entry and a file are JSON text, which
has no such number. `Graph_editor_node::check_property_value()` refuses one from a
property row, `set_item_property`, an expression or an animation, with a message; a
number typed into a widget that is out of the range of a float cancels the gesture and
is logged. A computed value on a link may be either.

### Nodes outside the view

`EditorContext::KeepNode()` keeps a node that is out of view, with its pins and
links as they were drawn last, in place of drawing it. It holds while the
node's content version, given with `NodeContentVersion()` at its last draw, is
unchanged. A node canvas without a settings file or save callback serializes
no settings.

### Pin kinds

Pins... above the canvas of every graph editor chooses the kinds of pins it
shows (`Graph_pin_filter`, one per window, not saved). A pin of a hidden kind is
not drawn, nor its links. A node goes with them when it has links and leads to
nothing that is shown: each of its outputs is of a hidden kind or linked to
hidden links and nodes alone, or it has no output and all its links are hidden
(`find_hidden_nodes()`). A node without links stays, as do the kit pieces of the
schematic, whose joins and "rests on" links are kinds of their own. Hidden nodes
and links lose their canvas selection, so Delete and Copy do not reach them.
While an automatic layout waits, every node is shown. The hidden nodes are found
again when the graph (`erhe::graph::Graph::get_change_count()`) or the choice
has changed (`Hidden_nodes`). The popup writes the name of a kind with spaces,
MCP as it is (`detail_count`). The seed links of a kit shape are a kind of their
own, `seed`. MCP: `hidden_pin_kinds` of
`geometry_graph_set_view`, `texture_graph_set_view` and `schematic_set_view`.
`scripts/schematic_verify.py --only-pin-kinds` drives the popup by mouse in the
schematic, geometry, texture and render graph windows.

## Node layout

`Graph_editor_node::node_editor()` lays out the node frame itself, in canvas
units relative to the node position (`Graph_editor_node::Node_layout`), and
maps every point to screen with the view transform, so the frame scales
exactly with the zoom:

- Width: node padding, two pin label columns (the "Pin labels" width, else a
  4-unit gutter) and the center column (180, or what the Node Properties
  "Size" width leaves).
- Header: the title at the top padding, one base font size tall; the title
  fill ends half an item spacing below it.
- Body: starts one item spacing below the title. Pin rows sit on each edge
  from the body top, one per pin (inputs then outputs when both sets are on
  one edge), pitch = pin label font size (0.85 of the base) + item spacing.
  A pin the content states with `graph_line_pin()` sits at the center of its
  line instead; the other pins of that edge take the rows below the lowest
  such pin. With both pin sets on one edge, a line holds its input and the
  output takes a row below.
- Height: the taller of the pin rows and the content, plus the bottom
  padding, at least the requested "Size" height, ceiled to whole canvas
  units; handed to the node editor with `EditorContext::NodeLayoutSize`, which
  replaces the measured size of the node's ImGui content.

Pin rects go to `PinRect` in canvas units directly. Text (title with its
drop shadow, pin labels) is drawn with `ImDrawList::AddText` at the font size
times zoom, at the layout position snapped to a whole pixel.

The parameter widgets are placed by the graph content layout
(`graph_content_begin` / `graph_content_end` in `graph_editor_widgets`): a
float cursor in canvas units that every line of node content advances. Node
`imgui()` code starts each line with one call:

- `graph_parameter_row(label)` - a label | value row of frame height;
- `graph_line()` - a full-width line of frame height (a button, checkbox,
  input), or of a given canvas height;
- `graph_text_line()` - a line of text height;
- `graph_wrapped_text(color, text)` - text wrapped to the content width,
  measured in canvas units, placed and drawn;
- `graph_box(size)` - a box of a canvas-unit size (previews, the gradient /
  curve / point editors), returned as its snapped screen rect;
- `graph_line_pin(pin)` - puts a pin beside the line placed last, once per pin
  and frame. Pins are placed after the content in the same frame, so they
  follow rows that appear, disappear or move; a pin whose line is not drawn
  takes a row below.
- `graph_input_row(pin, label, constant, used)` - the row of an input pin,
  beside it: the constant to edit, or, while the pin is linked, the used value,
  read only. `graph_input_combo_row()` is that of a named int; a widget of
  another form is drawn within a `Graph_input_scope`.
- `graph_line_canvas_pin()` - a pin beside the line that the graph does not
  have.

A window with links of its own on the canvas overrides `draw_links()`,
`create_link()`, `collect_selected_canvas_links()`, `remove_from_canvas()`,
`get_new_link_style()` and `extra_context_menus()`; the defaults handle the
links of the graph. What one frame deletes on a canvas is one undo entry.
An edit in the Extra rows of Node Properties is one too.

Each call sets the ImGui cursor to the line's position, snapped to a pixel,
and ImGui places the items within the line only (`SameLine` continues it).
The content height is the cursor's final position, so the node height does
not depend on ImGui's measured layout. `graph_fit_square()` gives the edge
of the largest square preview that fits the rest of the content area. The
widgets run in a one-column table that bounds their width. Outside the
canvas (the Node Properties panel runs the same `imgui()`) the calls leave
the ImGui flow alone.

### Zoom

Zoom is snapped to the discrete `NavigateAction::s_DefaultZoomLevels` set,
which bounds how many distinct font sizes the atlas bakes. Zoom-under-cursor
anchors the screen point under the mouse across the change. Zoom changes log
under `erhe.imgui.node_editor` (a programmatic `SetZoom` at info, the mouse
wheel at trace), and each graph window shows the current zoom in a corner
overlay. `Suspend()` / `Resume()` remain as balanced clip push / pop: vendored
code and the background context menu still bracket with them, and the popup
needs the node channel splitter swapped out.

Because there is no fake coordinate space, ordinary ImGui popups work inside
node content: combos, color pickers and context menus are real popups with
real screen coordinates and real mouse input. A combo preview must
bounds-check its index, though - a combo indexes its name table directly,
and the graph-file and MCP `set_parameter` paths can drive an enum out of
range.

### View

`EditorContext::GetViewScroll()` and `GetCurrentZoom()` read the view,
`SetView()` returns to it at once. The geometry graph window keeps one view
per level of entered groups. A window that turns to another graph calls
`Graph_editor_window_base::on_shown_graph_changed()`, which clears what the
canvas remembers of the old one and either keeps the view or frames the
content once the nodes are measured.

## Undo of the canvas layout

Node positions, requested sizes, pin label widths, pin edges and the routing of
links are saved with the graph, so each edit of them is undoable. They live on
the graph (`Graph_editor_node`, `erhe::graph::Link`), and
`Graph_editor_window_base::sync_canvas_with_model()` makes every window's canvas
agree with it, so an operation writes the graph alone.

- Canvas edits (a node move or resize, the wire tools, the link rows of Node
  Properties) reach the graph through the sync, which notes what each touched
  node and link was before; once no mouse button is down and no widget is
  active, the gesture is one `Graph_layout_operation`.
- The "Node Layout" rows of Node Properties are registered properties of
  `Graph_editor_node` and record as every property row does.
- The MCP `*_graph_set_node_layout` and `geometry_graph_set_link_*` tools
  record one `Graph_layout_operation` per call.
- The Automatic Layout commands are edits (`Layout_origin::user_edit`). A layout
  that follows from building or opening a graph is not
  (`Layout_origin::graph_build`): it writes the graph along with the canvas, so
  the sync finds nothing to record.
- A `Graph_link_record` carries the link's routing and its place among the links
  of the sink pin, so undoing a disconnection or a node removal restores the
  wire's shape and the order in which a pin that takes several links reads them.
- A paste gives its nodes their positions and its links their routing before the
  step runs, so they are part of it.
- `is_layout_pending()`, `layout_pending` in `get_geometry_graph` and
  `get_texture_graph`, tells a script when an automatic layout is applied.
- A layout change calls `Graph_editor_node::note_layout_changed()` on the node,
  or on the sink node of a link; a position the canvas chose itself calls
  `note_layout_built()`. The geometry graph uses the pair to tell the edits of an
  entered group from the layout of a group that never had one
  ([geometry_nodes.md](geometry_nodes.md) "Entered groups").

The rendergraph viewer's layout is not saved and records nothing.

---

## Recording a step as another

`Operation_stack::set_record_hook()` sets a function that gets each operation
after its first execute and returns the entry to record; null records nothing
and keeps the redo history. The geometry graph uses it to record an edit in an
entered group as a change of the group's definition. `Operation::drop_edits()`
takes the changes to the items a filter accepts out of an operation: the graph
operations and the property operations answer for their items, a compound for
its children. The result (`Dropped_edits`) says whether the operation changed
any of the items and whether anything is left. An operation that adds or removes
nodes or links of an entered group and answers `none` fails a verify.
`Operation::get_undo_refusal()` and `get_redo_refusal()` let an operation name
why it cannot be undone now, such as a file that changed; the entry then stays
where it is.

## The shared layer (`src/editor/graph_editor/`)

| File | Role |
|------|------|
| `graph_editor_widgets.{hpp,cpp}` | The parameter rows (`graph_parameter_row`) and the dropdown / color widgets `imgui_enum_combo`, `imgui_item_combo`, `imgui_color_edit`, shared by every node's parameter UI. |
| `graph_asset.hpp` | `Graph_asset<Self, GraphT, NodeT>` - CRTP base for the content-library graph assets. Holds the graph + node vector + accessors + constructors + Item identity. |
| `graph_serialization.hpp` (**C4**) | `write_graph_asset_json` / `read_graph_asset_json` function templates - the v1 node/link JSON format with graceful degradation, shared by both assets' serializers. |
| `graph_operations.hpp` (**C5**) | Templated undo operations (`Graph_node_insert_remove_operation`, `Graph_parameter_operation`, `Graph_link_insert_remove_operation`) + link record, parameterized on a per-editor `Traits`. |
| `embedded_group.{hpp,cpp}` | `Embedded_group_table` - the entries (name and asset) a graph owns, their nesting guard and limits; a graph kind passes an `Embedded_group_lookup` (`doc/editor/geometry_nodes.md` "Groups: reference", `doc/editor/texture_graph.md` "Embedded groups"). |
| `group_boundary.{hpp,cpp}` | `find_group_boundary()` - the interface pins a selection would get as a group, as plain data (`doc/editor/geometry_nodes.md` "Group Selected and Ungroup"). |
| `graph_editor_node.{hpp,cpp}` | `Graph_editor_node : erhe::graph::Node` - the payload-agnostic node base: canvas rendering (`node_editor` / `show_pins`), dirty flag, factory type name, parameter (de)serialization + undo-commit plumbing. |
| `graph_editor_window_base.{hpp,cpp}` (**C7**) | `Graph_editor_window_base : erhe::imgui::Imgui_window` - the window base: the node editor context, the [canvas loop](#the-canvas-loop), link create and delete, the hover highlight of a node's scene node, the palette, the menus, the clipboard and the layout. The target model and the evaluation stay in the concrete windows. |
| `graph_editor_palette_window.{hpp,cpp}` | `Graph_editor_palette_window` - one companion palette window that forwards `imgui()` to a `Graph_editor_window_base&`'s `controls_imgui()`. |

Design notes:

- **Templates vs hooks.** Type-parameterized pieces (asset base, serializer, undo
  operations) are **templates** - zero runtime cost, and distinct `Traits` give
  the two editors' identically shaped operations distinct types, which is what
  keeps them clear of an ODR clash. The **node base and window base are
  non-template** classes with a few
  **virtual hooks**, so their large bodies compile once and the derived classes
  stay small.
- **`Graph_editor_node` hooks (3).** `pin_key_color(key)` (the per-editor pin-key
  -> color table), `commit_parameter_operation(...)` (build + push the concrete
  parameter undo op), and `after_node_content(...)` (optional extra content after
  the node's widgets - the texture graph draws its preview thumbnail here).
  `mark_dirty()` marks the node dirty after a write of its storage outside a
  property write (a canvas widget, `read_parameters()`) and re-evaluates every
  expression reading any property of the node, since no single property is
  named; a property bridge or `after_set` (`mark_node_dirty`) calls
  `mark_dirty_by_property_write()` instead, only when the stored value changed,
  since the property system re-evaluates that property's readers itself. Both
  end in the virtual `on_dirty()`, where the texture node also invalidates its
  preview cache. The concrete `Geometry_graph_node` / `Texture_graph_node` add
  payload storage, input pulling, `evaluate()`, the owning-asset back-link, and
  these hooks - so the ~34 concrete node classes derive from them unchanged.
- **`Graph_editor_window_base` hooks (palette).** `build_palette()` fills the
  categories (geometry's static list vs texture's descriptor-registry scan) and
  `add_node_from_palette(type_name)` spawns the chosen type via the concrete
  factory + an undoable insert. The palette render loop and the background
  context menu are shared and payload-blind.
- **`Graph_asset<Self, GraphT, NodeT>`.** Derives
  `erhe::Item<Item_base, Item_base, Self, not_clonable>`, threading `Self` so
  `get_type()` / `get_type_name()` resolve to each asset's static type. Holds
  `m_graph` + `m_nodes` + `graph()` / `nodes()`; the *consumption model* stays in
  the derived asset (see below).
- **Undo op traits (C5).** Each editor's `*_graph_operations.hpp` is a `Traits`
  class (`Window` / `Asset` / `Node` types + a `label` string) plus `using`
  aliases naming the concrete operations. The `Window` type supplies
  `insert_node` / `erase_node` / `connect_pins` / `disconnect_pins` /
  `get_node_position` / `set_node_position`, each taking `(Asset&, ...)`.
  `connect_graph_pins<Traits>()` (`graph_clipboard.hpp`) is the undoable connect
  of both windows: it refuses types and cycles and replaces the link of a
  single-link input in one undo step.

### The canvas loop

`Graph_editor_window_base::draw_canvas()` draws the nodes (`draw_node()`) and
the links (`draw_links()`), applies a deferred selection, handles link create
and delete and the two context menus, and ends the canvas. After it, in order:
double click (`on_node_double_clicked()`), hover record, node resize, model
sync, automatic layout, paste, drop target (`canvas_drop_target()`), zoom
overlay.

- The link hooks `is_link_allowed()`, `create_link()` and `delete_link()` take
  canvas ids. The base takes these for pins and links of the graph and asks the
  graph's `are_keys_compatible()` and `would_create_cycle()`; a window that
  draws links of its own in `draw_links()` handles their ids first.
- `update_graph_hover_flags()` runs once per frame for every window whose nodes
  reference scene nodes (`get_referenced_scene_node()`), also when the window
  is not drawn, so a closed window leaves no highlight.
- Delete collects the graph's links only (`collect_selected_links()`).
- `Rendergraph_window` has its own loop: it draws proxies and edits nothing.

---

## Per-editor code

What stays specific to each editor:

- **Payload type** and **fan-in.** `Geometry_payload` (value variant, `operator+=`
  merges multi-link inputs) vs `Texture_payload` (reference handle, single-link
  last-wins). The node base stores `std::vector<Payload>` per pin slot; the
  concrete node supplies the accumulation.
- **Node factory.** `make_geometry_graph_node` (a ~25-way `if/else` over concrete
  node classes) vs `make_texture_graph_node` (a descriptor-registry lookup
  building a generic `Texture_descriptor_node`, plus a few bespoke sink nodes).
- **Pin keys / colors.** `Geometry_pin_key` (10 keys) vs `Texture_pin_key` (3,
  mirroring `erhe::texgen::Value_type`).
- **The `*_graph` dirty-eval wrapper.** `Geometry_graph` / `Texture_graph` (both
  `: erhe::graph::Graph`) add the dirty-flag propagation used by evaluation.
- **The output / sink node** and the **evaluation strategy** (below).
- **The window's target model** and **per-frame evaluation driver.**

---

## Assets, bindings and the consumption model

Both graphs produce a content-library asset, but they are consumed differently -
deliberately.

**Texture graph -> pull.** `Graph_texture` also implements
`erhe::graphics::Texture_reference`; its `get_referenced_texture()` returns the
graph output node's most recently baked texture. A `Material` slot holds a
`texture_source` beside its raw `texture`, and the renderer resolves the
reference every frame. Editing the graph updates every material that sources it
with no push logic - a texture reference is cheap to resolve per frame.

**Geometry graph -> push.** Producing a mesh (geometry copy + process + GPU
primitive build + optional collision shape) is expensive and runs through an
explicit push pipeline. `Graph_mesh` stores the **baked products**
(`geometry`, `primitive`, `material`, `collision_shape`, physics settings) plus a
**revision** counter. A scene `Node` names the `Graph_mesh` in its own
**`Geometry_graph_mesh.graph_mesh`** value, and the scene's
`Geometry_graph_mesh_system` swaps the node's controlled `Mesh`'s primitives
(and keeps the node's rigid-body values in sync) whenever the revision advances. N scene
nodes can share one graph asset (the products are shared `shared_ptr`s).
`erhe::scene` is untouched - the value group and its system live entirely in
`src/editor/`.

`Item_type` indices: `graph_texture` = 42, `graph_mesh` = 43,
`geometry_graph_mesh` = 44 (`src/erhe/item/erhe_item/item.hpp`).

---

## Evaluation

Nodes are born dirty; a parameter edit calls `mark_dirty()`. Evaluation walks the
graph in topological order, re-running dirty nodes and everything downstream,
while clean nodes keep their cached output payloads. The two editors differ in
*how* they run this:

- **Geometry graph - asynchronous, shadow-clone.** `Geometry_graph_window` owns a
  background engine: once per frame it snapshots the live graph into a shadow
  clone and evaluates it on a `tf::Executor` worker (at most one run in flight).
  The worker never touches live nodes, so the canvas, undo/redo and MCP stay
  interactive during evaluation; on completion the payloads (and the output
  node's evaluated scene products) are copied back on the main thread. The output
  node is two-phase: the worker builds the geometry / primitive / hull, the main
  thread applies them to the asset and pushes to bound nodes. MCP queries
  that need settled state (`get_geometry_graph`) defer frame by frame
  through `advance_evaluation()` until no run is in flight -
  eventual-consistency is the MCP contract.
- **Texture graph - synchronous.** Composition is cheap (string GLSL assembly);
  `Texture_graph_baker::update()` evaluates dirty nodes and renders their
  previews / bakes inline each frame via a `Texture_renderer`. No async barrier is
  needed.

The evaluation strategy is the single biggest divergence between the two and
stays per-editor.

---

## Serialization and persistence

A graph is serialized as a JSON string blob (C4): nodes carry their factory type,
their parameters and their canvas layout (position, size, pin edges); links
reference node indices plus pin slots and carry their wire routing (mid points,
curve params). Everything that affects how a graph LOOKS is stored with the
graph, and the editor windows sync their canvases against it. The shared
`write_graph_asset_json` / `read_graph_asset_json` templates implement the format
once; `read` validates version, node types, pin slots and keys before mutating
the live graph, and degrades gracefully - an unknown node type or a cyclic link
is refused, malformed routing is dropped with a warning, and the rest of the
graph still loads.

The assets and their bindings persist in the **scene file** (erhe-authored
`.glb`, `doc/editor/scene_serialization.md`): the root-level `ERHE_node_graphs`
extension carries `graph_textures` / `graph_meshes` (the embedded node-graph
JSON) plus `material_bindings` (glTF material index + slot -> texture asset)
and `node_bindings` (glTF node index -> mesh asset); spec in
`doc/gltf_extensions/ERHE_node_graphs.md`, writer/reader in
`src/editor/parsers/gltf_extensions_export.cpp` /
`gltf_extensions_import.cpp`. Load reconstructs the assets, re-resolves the
bindings (warn + skip on a mismatch; bindings on materials no mesh references
are dropped at save with a warning), and lets the first evaluation re-bake.

---

## MCP surface

The in-editor MCP server exposes the graph editors for scripted setup and
headless verification. Per editor: `get_*_graph`, `set_*_graph_target`,
`*_graph_add_node` / `remove_node` / `set_parameter` / `connect` / `disconnect`,
`create_graph_*` (creates + selects + targets), `get_graph_*` (list), the binding
tool (`set_material_texture_source` / `set_node_graph_mesh`), and
`open_*_graph_window`. Geometry adds `geometry_graph_set_view` (canvas zoom);
texture adds `texture_graph_export_png` / `export_material`, `reseed_all` and
`texture_graph_list_node_types` (every factory type with its descriptor's pins,
input default expressions and parameters, stem and palette visibility, and the
descriptor self-check's failures).
Graph-mutation tools target the window's current target asset; asset-scoped tools
resolve by `scene_name` + `name` via the shared `find_library_item` /
`find_content_library_asset` helpers. Implementations are in
`src/editor/mcp/mcp_server_graphs.cpp`.

---

## Legacy shader graph

`src/editor/graph/` (`Graph_window`, `Shader_graph`, `Shader_graph_node`) is the
original prototype. It predates the current model and shares almost nothing
extractable: its nodes have no dirty flag, no parameter (de)serialization, no
factory type name, no owning asset and no preview; its payload is a fixed
4-int/4-float register (not a variant); `get_input` / `get_output` return by
value; `show_pins` bundles its arguments in a `Node_context`; it still syncs the
global selection (the behavior the geometry/texture graphs removed in Issue #252);
and it supports 4-edge pin placement. It
is intentionally **not** built on the shared layer. If it is ever modernized into
an asset-homed graph it can adopt the shared pieces then; nothing depends on it
doing so.

---

## Verification

The two graph editors are covered by headless MCP smoke sweeps driven through the
in-editor MCP server (headless Vulkan build):

- `scripts/geometry_nodes_smoke_test.py` (every node type,
  parameter sweeps with undo/redo, incremental-evaluation proof, multi-link join,
  structural churn with deep undo/redo, invalid-connect rejection, the Graph Mesh
  asset + binding create/bind/re-bake/physics/unbind + scene save/load
  round-trip, stress chains).
- `scripts/texture_graph_smoke_test.py` - **266 checks** (every node's pins +
  defaults, parameter round-trips, connect/disconnect rules, undo/redo, and the
  "it actually renders" `export_png` pixel checks + the Graph_texture asset +
  material-source save/load round-trip).
- `scripts/texture_graph_node_verify.py` - five checks per descriptor node
  against recorded reference statistics (`doc/editor/texture_graph.md`
  "Verification Strategy").

Gotchas worth knowing:

- **Run each sweep in a fresh editor process.** Running the texture sweep in the
  same process right after the geometry sweep hits a known texture-bake pollution
  (~11 `has_output:false` failures from the geometry sweep's heavy GPU work).
- The geometry sweep's two "incremental" checks need
  `editor.graph_editor=trace` in `config/editor/logging.json` (set, run, revert).
- `get_server_info`'s `build` timestamp lags (it is the `__DATE__` TU compile
  time, not the link time) - assert the reported `pid` instead.
- See the `erhe-headless-verify` skill for the full build -> launch -> drive ->
  screenshot -> clean-up loop, and always
  `git checkout -- config/editor/*.{ini,json}` after an editor run.

---

## Key files

Shared low layer (unchanged): `src/erhe/graph/`,
`src/editor/operations/operation.hpp` + `operation_stack.cpp`.

Shared editor layer: `src/editor/graph_editor/*` (see the table above).

Geometry graph: `src/editor/geometry_graph/` - `geometry_graph`,
`geometry_graph_node`, `geometry_graph_node_factory`, `geometry_graph_operations`
(traits), `geometry_graph_window`, `geometry_payload`, `graph_mesh`,
`graph_mesh_serialization`, `geometry_graph_mesh` (the binding), `nodes/*`.

Texture graph: `src/editor/texture_graph/` - `texture_graph`,
`texture_graph_node`, `texture_graph_node_factory`, `texture_graph_operations`
(traits), `texture_graph_window`, `texture_graph_widgets`, `texture_payload`,
`graph_texture`, `graph_texture_serialization`, `texture_renderer`,
`texture_graph_compose`, `nodes/*`. Pure codegen core: `src/erhe/texgen/`.

Legacy shader graph: `src/editor/graph/*`.

Wiring: `src/editor/editor.cpp` (window construction),
`src/editor/windows/editor_windows.cpp` (multi-instance windows, #252),
`src/editor/scene/scene_root.cpp` (content-library Create menu),
`src/editor/content_library/content_library.{hpp,cpp}` (asset folders),
`src/editor/parsers/gltf_extensions_export.cpp` / `gltf_extensions_import.cpp`
(persistence, `ERHE_node_graphs` extension - see `doc/editor/scene_serialization.md`),
`src/editor/mcp/mcp_server_graphs.cpp` (MCP tools),
`src/erhe/item/erhe_item/item.hpp` (`Item_type` indices 42/43/44).

---

## Future work

- [plans/graph_editor.md](../plans/graph_editor.md) - the shared-layer pieces that
  are still per-window (C8) and the legacy shader graph.
- [plans/node_editor_native_rendering.md](../plans/node_editor_native_rendering.md) -
  the live mouse-interaction verification of the canvas.
- [plans/schematic_view_and_graph_shapes.md](../plans/schematic_view_and_graph_shapes.md) -
  pins beside parameter rows, and geometry nodes in a second asset, for the schematic view and graph-defined kit shapes.
