# Selection

Stability: stable

`editor::Selection` (`src/editor/tools/selection_tool.{hpp,cpp}`) is the single
mutation API, event source and coordinator for what is selected. Several scenes
can be open at once, so the selection is **scoped by host**: selecting in one
scene leaves the other scenes' selections intact, and a command acts on exactly
one scene's items.

The one reference item inside a selection - the active item - has its own rules,
its own message and its own undo behavior; `doc/editor/active_item.md` owns them.

## Storage and host views

`Selection` keeps one authoritative union, `get_selected_items()`, which
per-item consumers (the Properties window, per-item operations) read as they
always have. Two filtered views are derived from it, each clearing and refilling
a retained-capacity scratch at call time, so a host change while an item is
selected - a cross-scene reparent - can never leave a stale view:

- `get_hosted_selection(Item_host*)` - the selected items that host hosts;
  `nullptr` is the bucket of items with no host, such as content-library
  entries.
- `get_command_target_selection()` - what commands act on: the active scene's
  items plus the non-hosted ones.

`is_hosted_or_defined_by()` is the "belongs to this host" test the scoping uses:
prim hosting, extended with the asset manager's defining-container lookup, so a
selected resource another container defines counts as held by this scene's tree
and leaves the selection when the scene closes.

`clear_selection(Item_host*)` removes one host's items and leaves the others
alone; `clear_selection()` clears everything. The host-scoped form takes an
`Active_item` argument saying what happens to the active item (see
`doc/editor/active_item.md` D2): `keep` for a plain click or an MCP `select_items`
reset, `forget_hosted` for a closing scene.

## What can be selected

Every way into the selection - `add_to_selection()`, `set_selection()`,
`set_active_item()` and a viewport click (`toggle_node_selection()`) - takes
`get_selectable()` of each item: a scene node in no scene (one an undo entry
holds for redo) is dropped, and a child of a locked kit layout node stands for
the outermost locked layout node above it (`doc/editor/level_tools.md` "Kit
layout nodes"). A set that drops the active item clears it. A selection an
operation puts back on undo or redo passes the same rule, so it never brings a
removed node back into the selection.

## Scoped selection semantics

- A plain click in a viewport or a hierarchy window clears only that scene's
  items before selecting; other scenes keep their selections.
- Ctrl-click toggles within that scene, so a deliberate multi-scene selection
  is still possible - inspecting items of two scenes side by side is a
  supported use case.
- Ctrl-A in a hierarchy window selects everything in that window's scene only.
  A content-library tree scopes to its own root the same way. The chord is
  routed by `ImGui::Shortcut()` once per frame to the focused tree window, and
  the whole subtree enters the selection in one `set_selection()` call, so a
  tree of thousands of items costs one selection change and one
  `Selection_message`.
- `Range_selection` (shift-range) is host-scoped: `reset(Item_host*)` collapses
  a range only when a terminator belongs to that host, and
  `reset_terminators_for_host()` drops the terminators without the
  selection-clearing side effect, which is what `clear_selection(host)` uses.
  A range running in another scene's tree is never cancelled by work in this
  one.
- A plain click on empty space in a viewport deselects in Bone mode, within the
  hovered scene only; other scenes and the non-hosted items keep their
  selection. With no hovered scene it clears everything. In Object mode it
  leaves the selection (`on_viewport_select_try_ready()` takes a click on
  content only).

## The active scene

Commands use the scene returned by `get_active_scene_root()`.
`set_active_scene_root()` records a deliberate activation, and
`Active_scene_changed_message` tells tools when their target scene changes:

- a selection change in a scene makes that scene active;
- focusing a scene's viewport or hierarchy window makes that scene active;
- with nothing explicitly active the getter falls back to the last hovered
  scene view's scene, then to the single open scene. A hover that changes this
  fallback notifies tools and leaves keyboard focus where it was;
- closing the active scene, or any scene while nothing is explicitly
  active, makes the fallback's pick among the scenes that stay open the
  active scene (none when it picks none) and announces it
  (`Selection::on_scene_closed()`, called by `Editor::on_close_scene()`
  after the scene has left the open scenes and its views). Without the
  announcement the fallback would switch scenes silently as the open scenes
  change, and the gizmo would keep the targets of the previous scene.

Commands that target scene-hosted items - delete, cut, duplicate, merge,
booleans, mesh operations, deselect-all - take
`get_command_target_selection()`. That gives the single-lock property for free:
one scene's items means one `item_host_mutex` to hold, instead of locking the
first selected node's host and then mutating nodes of other scenes without
theirs. Read-only UI keeps showing the union.

`push_active_scene_window_tint()` (`windows/active_scene_highlight.{hpp,cpp}`)
is the UI half: a window showing the active scene draws its title bar and its
dock tab tinted toward the accent color, so which scene a command will hit is
visible in either layout.

## Edit focus

Delete and the clipboard keys act on the editor the user worked in last: the
scenes, or one graph editor window (`Graph_editor_window_base`: the geometry
graph, texture graph and render graph windows). `Selection` holds it as
`get_edit_focus_graph_editor()`, null while the scenes have it. While the
Timeline window has the ImGui focus the Delete key is for its clips
(`doc/editor/editor.md` "Timeline window"). The Animation window takes priority
for Delete while focused or while the pointer is over its curve canvas. It
removes selected keyframes as one undo entry. The rest is decided by the
window focused last:

- a focused viewport window or item tree window (scene hierarchy, content
  library) gives it to the scenes (`set_edit_focus_scene()`);
- a focused graph editor window gives it to that window
  (`Graph_editor_window_base::update_edit_focus()`, called at the top of the
  window's `imgui()`);
- each of these windows checks while it is drawn whether it has the ImGui
  focus and does not hold the edit focus yet. A focus gain edge would be
  missed: a docked window is not drawn while its tab is behind another, so it
  would still remember being focused when its tab comes back to the front;
- any other window (Properties, the menu bar) leaves it as it is; a destroyed
  graph editor window clears it (`on_graph_editor_destroyed()`).

The keys and the Edit menu items route by the edit focus:

| Command | Keys | Graph editor | Scenes |
|---|---|---|---|
| `Selection.delete` | Delete | `delete_selected_items()`: the selected nodes and links | `delete_selection()` |
| `Selection.cut` | Ctrl+X | `cut_selected_items()` | `cut_selection()` |
| `Selection.copy` | Ctrl+C, Ctrl+Insert | `copy_selected_items()` | `copy_selection()` |
| `Clipboard.paste` | Ctrl+V, Shift+Insert | `request_paste()` | `Clipboard::try_paste()` |
| `Selection.duplicate` | Ctrl+D | `duplicate_selected_items()` | `duplicate_selection()` |
| `Selection.group` | Ctrl+G | `group_selected_items()`, the geometry graph only | - |

A graph editor acts on its canvas, in the graph it shows, each action one undo
step: cut, copy, duplicate and group take the selected nodes, or the hovered node when
none is selected; paste runs in the window's next frame, at the pointer when it
is over the canvas, else at the canvas center. The scene side acts on the
active scene (the scene of the focused viewport or hierarchy window). Neither
side touches the other's selection. Scene Cut captures the same authored
subtree snapshot as Copy while the source still has its parent.

`Geometry.Delete.Selected` (Delete) and `Geometry.Dissolve.Selected` (Ctrl+X)
for mesh components, and `Curve.remove_points` (Delete) for curve points, take
their key only while the scenes have the edit focus; their menu items run
regardless. The graph editors turn off the node editor's own Delete and
Ctrl+X / C / V / D (`EnableEditKeys(false)`), so one key press acts once.

## Transform gizmo

The gizmo binds to the active scene rather than to a view. Its
`shared.entries` and `world_from_anchor` are read outside rendering too -
numeric edits, MCP `transform_selection`, undo recording - so making them
view-dependent within a frame would make those consumers depend on render
order.

`Transform_tool::update_target_nodes()` builds the entries and the anchor from
the active scene's items and rebinds on `Active_scene_changed_message` as well
as on selection changes. Its targets and `shared.entries` are index-aligned:
the `Node_touched_message` refresh walks the targets of the current active
scene against the entries of the last rebuild, so every change of the active
scene - including one made by a scene close - must be announced. `update_for_view()` runs once per rendered view and
tells `Handle_visualizations` whether that view shows the active scene, so the
handle meshes - which live in the shared Tools scene root and would otherwise
appear in every viewport at the same world position - are shown only there.
`update_hover` reports no handle hover and the drag command refuses in views of
other scenes, and `tool_render` draws nothing into them. A drag therefore moves
one scene's nodes under one lock, by construction.

## MCP

MCP mirrors the user experience exactly: `get_active_scene` / `set_active_scene`
are explicit tools, `select_items` follows the same activation and scoped-clear
rules as a UI selection, `get_selection` reports each item's scene and the
active scene, and the command-like tools (`transform_selection`, the mesh
operations) target the active scene. A script that wants another scene calls
`set_active_scene` first, just as a user would click that scene's window, so
headless verification exercises the same code paths as an interactive user.

The Delete key has two MCP counterparts that name their target instead of
reading the edit focus: `delete_selected_scene_items` (`scene_name`, required)
deletes the selected items that scene hosts (`delete_scene_selection()`), and
`delete_selected_graph_items` (`graph_mesh` or `graph_texture`, optional
`scene_name`) runs `delete_selected_items()` on every graph editor window
showing that graph.

## Headset selection

The headset controller selects with the right A button
(`Selection.viewport_select_xr`, `Selection::on_viewport_select_xr()`):
`Selection_config::openxr_selection_mode` (`editor_settings.json`
`selection`, Settings window "Selection") picks the behavior. `single`
(the default) clears the pointed object's scene selection and selects the
object, or leaves nothing selected when it was the selected one, so 0 or 1
objects stay selected; `toggle` adds or removes the pointed object (the
selection accumulates). Pointing at no content does nothing. The right
trigger keeps the plain viewport select.

## Deselecting everything

`Selection.clear` (Escape, Edit > Clear Selection) runs `Selection::deselect_all()`: the items of
every scene, the mesh components (the component mode stays) and the points of a curve or lattice.
The command is a key fallback (`doc/erhe/commands.md` "Binding model"), so every command that cancels with
Escape gets the key first: it cancels a held edit, a modal edit or a brush stroke, and deselects at the next
press. Those commands take Escape with any modifiers, this one without modifiers only. An Escape that closes
an open combo, menu or context menu does not reach it (`doc/erhe/imgui.md` "Input routing"). It does nothing
while a mouse button is held in a viewport, a press on a gizmo that has not moved yet included, and while an
Animation, Timeline or graph editor window has the edit focus. The Selection
window's "Clear Selection" button clears the items of every scene.

## Restoring the last selection

`Selection.restore` (Shift+Escape, Edit > Restore Last Selection) runs
`Selection::restore_last_selection()`: it selects what the user last deselected again. A deselect is
no undo entry, and neither is a restore. The command is a key fallback refused in the same cases as
`Selection.clear` (`is_selection_key_refused()`), so a running edit keeps its selection.

- What counts as a deselect: Escape and Edit > Clear Selection (`deselect_all()`), the Selection window's
  button (`deselect_items()`), a plain click on a selected object, bone or tree row, Alt+A and the toolbar's
  None, a click on empty space in Bone mode, a plain box or brush stroke of the component gestures that
  selects nothing, and a click off the points of a curve. Each takes `make_snapshot()` before it and hands it
  to `remember_deselected()` after it, which keeps it when items, components or points were lost: a deselect
  of nothing keeps what is remembered. A click that selects another object in place of the selection is no
  deselect. `clear_selection()`, `Mesh_component_selection::clear_all()` and the MCP selection tools remember
  nothing.
- A snapshot (`Selection_snapshot`, `src/editor/tools/selection_snapshot.hpp`) is the whole selection: the items of
  every scene, the active item, the mesh components with their component mode, and the points or the segment of
  the curve being edited. One is remembered, the last. A lattice keeps its selected point through a deselect, so it
  shows again with the lattice.
- A restore replaces the present selection, with one `Selection_message`, and sets the component mode when it
  brings components back. What is remembered stays, so a second restore changes nothing.
- Left out are items that are deleted or whose scene is closed, components that are not live
  (`Mesh_component_selection::is_live()`), and points the curve no longer has. When no item and no component is
  left, the present selection stays. An undone deletion makes the item restorable again.
- A snapshot holds weak references only. The undo history can keep a removed item alive, so a restore takes an
  item that was in a scene only while an open scene hosts it. A closing scene also takes the items it defines
  out of the snapshot.
