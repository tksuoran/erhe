# windows/

Stability: stable

## Purpose

ImGui window implementations for the editor UI, including viewport display, property inspection, settings, and configuration.

## Key Types

- **`Viewport_window`** -- ImGui window that displays a `Viewport_scene_view`. Handles viewport toolbar, mouse position tracking, hover info updates, drag-and-drop for brushes, and a navigation gizmo (`ImViewGuizmo`). Delegates rendering to the render graph. Opening a scene never rebinds existing viewport windows; `Scene_open_operation` opens a new viewport for the opened scene instead.

- **`Properties`** -- Property inspector window. Displays editable properties for selected items: cameras, lights, meshes, materials, skins, animations, textures, geometry, rendertargets, node physics, and brush placements. Extends `Property_editor` for edit state tracking (clean/dirty).

- **`Property_editor`** -- Base class providing `Editor_state` (clean/dirty) tracking for property editing workflows.

- **`Licenses_window`** (`licenses_window.{hpp,cpp}`, "Open Source Licenses", Help menu; closed until opened) -- the libraries the editor contains and the asset credits (`erhe::licenses`, `doc/erhe/licenses.md`): a filter over name, licence and purpose, and for the selected row the origin URL with a copy button, the copyright line and the licence text.
- **`Settings_window`** -- Application-wide settings UI for graphics presets (shadow, light count and specular anti-aliasing fields), physics, icons, and ImGui configuration. Can trigger graphics settings changes via `App_message_bus`. UI Font Size works as a zoom of the desktop UI: the two icon font sizes, the docked panels, the floating windows and the paddings follow it at each step of a drag (`doc/erhe/imgui.md` "UI scale").

- **`Pvs_window`** (`pvs_window.{hpp,cpp}`, "PVS", developer menu, drawn in developer mode only: the PVS is mothballed) -- the potentially visible set bake of the active scene (`doc/editor/pvs.md`): the region box and cell size (the `Scene_settings` fields `pvs_region_min` / `pvs_region_max` / `pvs_cell_size`, edited in place; "Fit to content bounds" sets the region to the visible static content's world bounds) with the grid they give, the bake parameters (method combo, face resolution and field of view, and per method tile size, layer count, samples per face and the opt-in silhouette tests (rule 3, `doc/plans/pvs.md` "Open") or samples per cell and captures in flight), Bake / Cancel / Clear, the bake's progress, elapsed time, estimate, cells without a sample point and per-pass GPU times, the database's state (a stale database shows a warning line: PVS culling is off until a rebake), grid, column count, stored pages, bits size, bake method and duration, the page streaming's resident pages, capacity, uploads and evictions, the viewport camera's cell and its PVS size (while the bits are in memory; after an open they stream from the scene file), and the debug overlay toggle. The buttons queue their work (`Imgui_windows::queue`, `doc/editor/coding_rules.md` "ImGui-time work"): `Pvs_baker::start_bake()` runs at the start of the next prepare phase. The overlay is drawn by `Debug_visualizations` with the other debug visualizations: the camera's query box (`pvs_query_margin` around the camera) and the grid cells within one cell of the camera's cell (white the camera's cell, green a cell with a PVS, gray one without).

- **`Lod_window`** (`lod_window.{hpp,cpp}`, "LOD") -- mesh level of detail for the selected meshes of the active scene (`doc/editor/lod.md`): generation settings (defaults from the `lod` config section), Generate / Clear for selection (queued), a chain table per distinct primitive (triangles, ratio, object space and pixel error, the drawn level), and a forced level slider plus Release that write the `Lod` properties as one undoable compound operation per edit.

- **`Level_kit_window`** (`level/level_kit_window.{hpp,cpp}`, "Level Kit") -- kit shapes to place, the level lengths, the placement settings and the selected piece's parameters (`doc/editor/level_tools.md` "Level Kit window").

- **`Animation_window`** (`animation/animation_window.{hpp,cpp}`, "Animation") -- edits the keys and curves of one animation (`doc/editor/editor.md` "Animation window and playback").

- **`Timeline_window`** (`animation/timeline_window.{hpp,cpp}`, "Timeline") -- the sequence of a scene as clips on tracks, and its transport (`doc/editor/editor.md` "Timeline window"). Closed until it is opened; its place in the default layout is the right half of the row the Animation window is in, and either one alone takes the whole row.

- **`Viewport_config_window`** -- Configures rendering options for a viewport (grid, shadows, selection outline, etc.).

- **`Scene_view_config_window`** -- Configures scene view settings.

- **`Property_origin`** (`property_origin.{hpp,cpp}`) -- where a property value comes from, in the terms of the file the scene was opened from (`doc/erhe/usd_compatibility_design.md` X5): the layer, the prim path in it, the composition arc and its target, and the attribute the writer spells the value as. `Dependency_property_rows` appends it to a row's tooltip as `Layer:` / `Prim:` / `Arc:` / `Authored as:` lines, through `Property_editor::set_entry_tooltip_extra`, which runs the provider only while that row is hovered - the derivation walks the item's ancestors and formats strings, so no frame pays it per row. MCP `get_item_properties` reports the same values as each entry's `origin`.

- **`Viewport_context_menu`** -- The right-click menu of a viewport: the Scene Hierarchy window's context menu for the selection or the hovered item ("Viewport context menu" below).
- **`Item_tree_window`** -- Generic tree view window used for both scene hierarchy browsing and content library browsing. Supports drag-and-drop, context menus, and custom item callbacks; the tree keeps the item of an active drag payload alive until the drag ends, so the payload's pointer survives a rescan that replaces the row (`get_editor_references` reports it as `drag_payload_item`). A node row carries right-aligned feature icons, one per attached value group the node carries: rigid body, brush placement, layout, draw mode and geometry-graph mesh. `Icon_set::get_feature_icons()` is the table; each entry asks the group's own `carries_<x>()`, which reads that group's key property, so the row shows exactly the groups the Properties window lists as groups (`doc/erhe/property_system.md` section 4.23).

## Viewport input and hover

A `Viewport_window` keeps two per-frame states for its child window (the one
showing the 3D view), both computed in `Viewport_window::imgui_viewport()`:

- **Input requested** (`want_mouse_events()` / `want_keyboard_events()`, which
  pass mouse and keyboard events to `erhe::commands`, see
  `doc/erhe/imgui.md` "Input routing"): the viewport holds the mouse-drag
  pointer capture (`Scene_views::owns_pointer_capture()`, a viewport drag
  continuing over other windows), or the pointer is over the child window and
  `erhe::imgui::is_input_owned_elsewhere()` is false for it. An ImGui
  interaction started anywhere else - a Properties drag field dragged over the
  view, a text field still being edited - keeps the mouse and the keys until
  it ends; the viewport takes them from the next frame on.
- **Hovered** (`is_viewport_hovered()`, `Viewport_scene_view::set_is_scene_view_hovered()`,
  the hover stack of `Scene_views::update_pointer()`: picking, hover tools, the
  pointer capture target): input requested, or an ImGui drag and drop over the
  child window. A drag and drop owns the input (its release is the drop, which
  `drag_and_drop_target()` delivers), but the brush and glTF drop previews and
  the brush placement need the hovered surface under the pointer.
  A window that is not drawn (an unselected dock tab) is not hovered:
  `Viewport_window::hidden()` clears the state, so the last hovered viewport
  (`Scene_views::last_scene_view()`) is always a visible one.

An open popup blocks both: the click that closes it stays in ImGui.
`scripts/viewport_input_focus_verify.py` drives these cases through the MCP
input gestures.

## Help menu

`App_windows::help_menu()` (`src/editor/app_windows.cpp`) has Manual, Input Bindings ([input_bindings.md](input_bindings.md)) and Open Source Licenses.

Manual opens `doc/manual.html` of the resource root in the browser of the system (`Manual`, `manual.{hpp,cpp}`, `erhe::window::open_file_in_browser()`). The file is looked for once, at the start. Without it, as in a clone, the item is disabled and its tooltip says that a download has the manual. A headless, `ERHE_AI_DRIVER` or `ERHE_AUTOMATED_TEST` run counts the request, logs the URL and starts no browser; MCP `get_server_info` reports `manual` (`is_there`, `url`, `open_count`).

## Viewport context menu

A right click in a viewport opens the Scene Hierarchy window's context menu
there (`Viewport_context_menu`, `windows/viewport_context_menu.*`).

- **The click** is the command `Viewport.context_menu`, a mouse button
  binding on the right button's release. The press readies it and pointer
  motion before the release drops it, so a right drag stays with the drags
  bound to the button (the camera turn, the physics drag). A command that
  consumes the right press comes first: the Brush tool's insert, the
  material paint tool's pick, the Foliage Paint tool's remove stroke and
  the Terrain tool's right stroke while their tool is active, a modal mesh
  component gesture's cancel. A tool handle or a rendertarget's own UI under
  the pointer takes the click too. The binding is editable in the Input
  Bindings window like any other.
- **The target** is decided at the click, for the scene of the viewport:
  the hovered item when it is selected; else, when the scene has selected
  items, the active item when it is one of them, else the item selected
  last; else the hovered item; else none.
  - With a selection the entries act on the selection (Cut, Copy, Duplicate
    and Delete take every selected item), as they do on a selected row.
  - With no selection and a hovered item they act on that item alone.
  - With neither, the menu is the Hierarchy window's empty-area menu:
    Create under the scene root node, and Paste.
- **The entries** are the row menu's own (`Item_tree::item_context_menu_entries()`
  and `root_context_menu_entries()`, the same callbacks and clipboard entries
  the row popup submits), without Rename, whose edit field is a row's label.
  Paste is enabled while the clipboard holds items and inserts them as the
  target's last children.
- **Create** makes the new item a child of the target, as on a row. A Bone
  is created as from a row: its head is where its parent puts it.
- **Placement.** Create and Paste put the item at the hovered point: the
  nearest hit of scene content or the grid under the pointer, with the
  surface normal there turned to the side the pointer ray came from; over a
  mesh carrying the foliage flag, the surface behind it along the pointer
  ray, or the grid when the grid is nearer (`Level_kits::get_placement_hover()`,
  `doc/editor/level_tools.md` "Surface placement"); the target rule above
  still sees the foliage item (`Hover_placement`, `scene/hover_placement.*`;
  `Item_tree::get_context_menu_placement()` hands it to the Create
  callback, `Clipboard::try_paste()` takes it). A click that hovers nothing
  creates and pastes as from a row. `place_nodes_at()` sets the world
  transform of the nodes before their insert runs, and the first insert
  keeps it, so the placement is part of the one undo entry; pasted nodes
  move together, the first one deciding. An item without a transform (a
  Scope, a resource) is not placed. The setting **Create / Paste Placement
  > Placement Mode** (`Item_placement_config::mode`, `editor_settings.json`,
  MCP `set_item_placement_mode`) selects where:
  - **Origin**: the origin of the item on the hovered point.
  - **Avoid Intersection** (the default): then moved along the normal until
    no corner of the bounding boxes of the meshes in the item's subtree is
    behind the plane of the hovered surface, so the item rests on the
    surface along the normal. An item without mesh bounds stays at the
    point.
  Level Kit pieces and layouts take the point as their world position in
  both modes.
- The popup is submitted by the viewport's window
  (`Viewport_window::imgui()`), and the menu holds its scene and its target
  weakly: when the scene closes or the target leaves it while the menu is
  open, the menu closes.

`scripts/viewport_context_menu_verify.py` drives the menu through the MCP
input gestures.

## Scene Hierarchy drag and drop

The scene hierarchy is USD-like: every `erhe::Typed` item - `Scope`, the `Xformable`s (`Xform`, `Mesh`, `Camera`, `Light`), and every content-library resource (`Material`, `Brush`, `Style`, textures, graph assets, physics resources, ...) - is a prim, and any prim may be the child of any other prim (`doc/erhe/usd_compatibility_design.md` C5). A content library kind scope (`Materials`, `Brushes`, ...) is where a new resource is placed by default and is an ordinary, movable `Scope`. The Scene header row is not a prim. Drops follow "move wins, modifier acts" (`Item_tree::drag_and_drop_target`):

- **Move.** A prim row dragged from any scene's hierarchy and dropped on a prim row moves: the top third of the target row places it as the sibling before the row, the middle third as the row's last child, the bottom third as the sibling after the row, each zone with its own preview. When the dragged row is selected, the whole selection moves (selected prims whose ancestor is selected move with that ancestor). A move is `Item_parent_change_operation` or `Item_reposition_in_parent_operation`, one compound per drop; `erhe::Typed::handle_item_host_update` carries a prim moved to another scene over to that scene's content library.
- **Action (Alt held).** While Alt is held, the action the dragged prim has on the hovered row is offered in place of the move. The actions, in the order they are considered:
  - a `Graph_mesh` of the node's own scene onto a node: bind it by writing the node's `Geometry_graph_mesh.graph_mesh` value (whole row);
  - a `Material` onto a node holding a mesh with primitives: assign it to every primitive (whole row);
  - a `Material` onto a brush of this scene: fork the brush with that material (whole row);
  - a `Brush` onto any prim: place a brush instance before / under / after the prim (three zones);
  - a `Material` another scene's library holds onto any prim of this scene: copy it into this scene's library as the prim's last child (whole row).
  Where none applies to the pair, the move zones stay offered, so Alt never takes a drop away.

  A placed brush instance or prefab instance gets the identity local transform under the prim it joins: its world transform is that of the nearest `Xformable` at or above that parent, identity when there is none.
- **Payloads that are not prim rows** act regardless of modifier: an inventory slot onto any prim places its brush (with the slot material, three zones) or, for a material-only slot, assigns the material to the mesh of the node it is dropped on; an Asset Browser glTF file onto the Scene header row instantiates its prefab as the scene root's last child, and onto any prim before / under / after it; an Asset Browser texture file onto any row of the scene imports it (`import_texture_into_scene`) as the hovered prim's last child, or into the Textures scope when the row is not a prim.

The row context menu follows the same model. "Create" is offered on every prim row and on the Scene header row, where it creates under the scene root node (`Scene_root::make_browser_window`). It lists every creatable kind - Xform, Scope, Mesh, Camera, Light, Rendertarget, Material, Physics Material, Collision Filter, Physics Joint Settings, Style, Animation, Sequence, Graph Texture, Graph Mesh - and each entry inserts the new item, undoably, as the last child of the clicked prim (`Scene_commands::create_new_*`), and a Level Kit submenu of kit pieces and layouts (`doc/editor/level_tools.md` "Create menu"); the kind scopes are only where a resource created without a parent lands. The whole menu is disabled, with the refusal as its tooltip, under a reference instance. On any prim row - node, scope, kind scope or resource - Copy, Cut and Duplicate are offered when the item is clonable, and Paste inserts the clipboard contents as the row's last children. A copy is a clone, so the `erhe::Item_kind::not_clonable` kinds (`erhe::graphics::Texture`, `Brush`, the graph assets `Graph_texture` / `Graph_mesh`) offer Delete and Copy Path but not Copy, Cut or Duplicate, and a clone of a subtree leaves such descendants out. Rows that are not prims (Asset Browser file rows) offer Delete and Copy Path only. Cut, Copy, Duplicate and Delete name what they act on - the row's item (`Cut "Box"`), or the selection on a selected row (the one selected item, or `3 items`) - and Paste names the clipboard contents the same way; the ImGui id of each entry stays the bare verb (`Cut "Box"###Cut`). Cut, Duplicate and Paste respect instance structure protection like the drops below. While a scene plays the edit entries (Rename, Cut, Paste, Duplicate, Delete and every callback registered as `Context_menu_effect::edits`) are drawn disabled with the gate's refusal as their tooltip, no Hierarchy drag starts and a payload released over a row is refused with a status bar notice (doc/editor/operations.md "Where the user meets the refusal").

Every row's context menu, the Scene header row included, offers Rename, and F2 in a focused tree does the same. The row's label becomes an edit field: Enter or clicking elsewhere commits, Escape cancels. On a selected row, and for F2, the item renamed is the one added to the selection last among the rows this tree shows. The commit is one undoable `Property_set_operation` of `erhe::Item_base::name_property`, so the property's validator applies: a name a sibling already holds is refused, and Enter then keeps the field open with the reason as a tooltip, while clicking away drops the refused name. An empty name is refused the same way.

An item tree has two filters above its rows. The type combo lists, as checkboxes, every item type (the concrete class, `Item_base::get_type_name()`) present in the tree - `Asset_file_gltf`, `Asset_folder`, ... in the Asset Browser; `Light`, `Mesh`, `Xform`, `Material`, ... in a scene hierarchy - with "All" first, which shows every type, or, cleared, hides them all. The text field matches names. A row shows when its type is shown and its name matches. Every ancestor of such a row, at any depth, is shown too, whether or not it passes the filters itself, so "only Light" shows each light under the whole path of nodes from the root to it. The filters never open or close a row: an ancestor keeps its own open state, so a match inside a closed row shows once that row is opened. The present types are collected when the rows rebuild; a hidden type stays hidden while it is absent. The filters are per tree and not saved.

Framing the selection in a viewport (`Fly_camera.frame`, F) also reveals it in that scene's hierarchy window (`Item_tree::request_reveal`): on the next drawn frame every collapsed row on the path to a selected item is opened, and the framed node selected last is scrolled into view. An item the tree does not show (type or text filter, inside a sealed instance root) gets no row and is not revealed.

Reference instance structure protection applies to every drop (`prefabs/instance_structure.hpp`, `doc/erhe/usd_compatibility_design.md` X2): a move of a protected prim or under a refusing parent is refused and logged at drop, and the brush, glTF, texture and material-copy drops are not offered where the parent refuses children.

## Row open state

Whether a row is open lives in ImGui's per-window storage, under the ID `TreeNodeEx` uses for the row, so drawing a row costs nothing extra. The storage is seeded once per row ID when the rows rebuild and the ID is new (`Item_tree::import_open_state()`), and a click on a row's arrow, or a reveal, copies the new state out (`export_open_state()`). The copied state outlives the items: `Item_tree_state_store` keeps it in `state/item_trees.json` (gitignored; `state/` holds per-user data the editor writes that is neither configuration nor cache), written when a row is opened or closed and read at startup, so a rescan of the Asset Browser, which builds a new tree of new items, and an editor restart both keep it. The file maps a tree scope to row keys:

- the scope is `asset_browser` for the Asset Browser, `scene:<source file>` (or `scene:<scene name>` for a scene with no source file) for a scene hierarchy window, else the window title (`Item_tree::set_open_state_scope()`);
- a row key is the path of names from the row's top ancestor, the top one prefixed by its type (`Asset_folder:editor/assets/sponza`, `Xform:root/Materials`); a name repeated among siblings gets `#<n>` from its second occurrence.

A row with no stored state opens when its item carries `Editor_item_flags::expand`. An AI-driven run neither reads nor writes the file; its open states last for the session. A file with another `_version` number is that of another build of the editor: the rows start folded, the log says so, and the next click replaces it. A file without a version number or a table of trees is damaged: it is reported once, with a copy (`doc/erhe/file.md` "Damaged files"), and written anew.

## Geometry Spreadsheet

`Geometry_spreadsheet_window` shows one mesh primitive's geometry as a table per element domain; see `doc/editor/geometry_spreadsheet.md`.

## Public API / Integration Points

- `Viewport_window::viewport_scene_view()` -- access the associated scene view
- `Viewport_window::on_mouse_move()` -- called to update pointer position
- `Properties::imgui()` -- draws property editors for current selection
- `Settings_window` communicates changes via `App_message_bus`

## Dependencies

- erhe::imgui, erhe::rendergraph, erhe::scene, erhe::primitive
- editor: App_context, App_message_bus, Scene_view, Viewport_scene_view, Content_library
