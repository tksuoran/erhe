# Properties window: one path for every row

Stability: stable

The Properties window (`src/editor/windows/properties.cpp`) draws every
authored row through the registered-property path, so a selection of any size
and any mix of types gets the same treatment: per-type sections, mixed-value
display, one compound undo entry per edit, Copy / Paste Properties and Add
Property. The hand-written per-class functions draw read-only diagnostics,
actions and the list editors that have no property form.

The design record is `doc/erhe/property_system.md` (D12 owns the window's generic
section, D30 the holder rule, section 6 the future work);
`doc/erhe/property_inventory.md` owns the per-field status, and its "Not yet
migrated" table lists the hand-written rows that are authored state; section
4.18 of the design record owns the recipe of a per-owner migration.

## 1. Where rows come from

1. Registered properties. `Dependency_property_rows::add_rows` draws the
   properties of an item's own chain, the attached properties of its
   holder type and the secondary properties it holds (D12), for one item
   or for a group of items of one property owner type. `Properties::imgui`
   partitions a multi-selection by owner type (a content-library entry
   standing for its item) and draws
   one such section per type; a single selection draws the section under
   the item's own group through `item_properties` and `dependency_properties`.
2. Hand-written rows. `Properties::item_properties` is the frame (the
   group header, the developer id and flag word, the Add Property and
   Remove Property buttons) around `item_diagnostics`, whose per-class functions
   (`scene_properties`, `light_properties`, `mesh_properties`,
   `node_physics_properties`, `node_joint_properties`,
   `texture_properties`, ...) add the read-only diagnostics, the actions
   and the R5 list editors per item. `material_properties` draws the
   material preview and the BRDF slice for a selected material. The
   preview sphere tiles texture coordinate 0 four times around and twice
   pole to pole, as Material Maker's preview sphere (`uv1_scale` 4 x 2).
3. Hand-written groups (`Property_group_rows`, registered in the
   `Properties` constructor) draw rows inside a named property group: the
   read-back state of a "Rigid Body", a scene's "Scene Settings" and
   "Variants", a mesh's "Skin" and "Primitives", a curve's "Curve", a kit
   piece's "Kit Piece" group, whose parameter rows stand for the
   developer-only raw record (`doc/editor/level_tools.md` "Parameter rows"),
   and a kit layout node's "Kit Layout" group, whose value rows stand for the
   developer-only raw `Kit_layout` rows (`doc/editor/level_tools.md` "Kit
   layout rows"). The editing ones are the R5 exception.
   A linked value source (`Dependency_property_rows::set_linked_value_source()`,
   set by Node Properties) gives the value a row shows read only in place of
   the item's own, whole or per component of a vector: what the links of a
   graph node give (`doc/editor/geometry_nodes.md` "Pin rows").
4. Edit hooks (`Property_edit_hook`, registered in the `Properties`
   constructor through `Dependency_property_rows::add_edit_hook()`) follow
   the live writes of a generic row's drag or typed input: `begin` at the
   edit's first write with the items and the property it records,
   `before_write` before each later write (a preview gives the items back
   the state the write goes over), `step` after each write, `end` when the
   widget deactivates, and `commit`, which
   appends the operations the edit implies after the edit's writes in its
   one undo entry; when a hook appends any, the writes record no follow-ups
   of their own (`Property_set_follow_ups::none`). A hook ignores the
   properties it does not drive; a combo, a checkbox and the context menu's
   writes commit at once and reach no hook. The one hook is the kit layout
   move preview and move hook of a transform row drag
   (`doc/editor/level_tools.md` "Live layout preview").
   A property registered with `Property_ui::Commit::on_release` is not written
   during its edit: the row shows the edited value, the write and its one undo
   entry are made when the edit ends, and no hook runs.
5. An edit that ends at the value it began with, or whose value the object
   refuses, records nothing.
   An edit the window gives up records nothing: the live-written values go
   back to the ones from before the edit and the hooks end. Every owner of
   a `Dependency_property_rows` (the Properties window, the Node Properties
   window, the Grid tool) calls `end_lost_edit()` after drawing its rows,
   which gives up a session whose row was not drawn in that frame (a
   selection change, a collapsed group, a clipped row: ImGui reports no
   deactivation for a widget that stops being drawn), and
   `release_edit_items()` on the close-scene and items-removed messages,
   which takes the gone items out of the session at once and gives the rest
   up at the next `end_lost_edit()`, outside the message's dispatch. The
   Properties window also gives an edit up when it is hidden
   (`Properties::hidden()`). An edit that ends normally is handled before a
   new one begins in the same frame, so Tab from one component of a row to
   the next records the first edit.

## 2. Requirements

- R1 Every row the window draws for an item comes from the registered
  property path or is a read-only diagnostic. The selector next to Pin
  picks how a multi-selection is drawn: Individual draws every item on
  its own (its group, diagnostics and registered rows);
  Combined draws one section per property owner type and nothing per
  item, and a selection of two types shows one section per type. A
  single item always draws the individual form.
- R1a In a combined section a value the items disagree on shows "mixed"
  in place of a value, per component for a vector (x, y, z, w or the
  color channels each on their own); editing a component sets that
  component on every item and leaves the others as they were, after
  which the shared value shows. A typed value that is the first item's
  own counts as an edit too. A quaternion, a string, an enumeration
  and an object reference are mixed as a whole. A numeric array
  (`float_array`, `int_array`) draws a summary line - the element count
  and the head of the list - and below it one drag field per element, up
  to sixteen; each element mixes on its own, and an edit of one element
  is a set of the whole list (`doc/erhe/property_system.md` D34). A
  `string_array` draws one text field per element, committed when the
  field is deactivated after an edit, plus - where the property says the
  count is the user's (`Property_ui::Array_size::editable`) - a "-"
  button per element and an "Add" button, each of which is one recorded
  set of the whole list; a selection whose lists differ shows the summary
  line alone. A longer list, a read-only one and a selection whose lists
  differ in length stay the summary line alone.
- R2 Authored state is a property, or a bridge (D18) where the storage must
  stay a member: the name (a bridged string property over
  `Item_base::get_name` / `set_name`), the authored persistent flags
  (`show_in_ui`, `lock_edit`, the viewport locks, `no_transform_update`, ...
  as bridged booleans), the tags, and the derived rows that are computed
  properties with setters (D26: `Rendertarget_mesh`, `Animation`,
  `Joint`, the Light derived rows). New authored state of a migrated
  owner is registered the same way rather than hand-written.
- R3 Diagnostics (counts, dimensions, the live rigid body's state,
  raytrace state, skin joints) are read-only rows, drawn per item; they
  are not authored state and need no mixed-value handling. One becomes a
  read-only computed property (D26) where that removes a hand-written
  function for free.
- R4 Every material row is a property row (the slot samplers are the
  seven `<slot>_texture_*` sampler properties, section 4.1 of the design
  record); `material_properties` draws only the preview render and the
  BRDF slice for a selected material. The BRDF slice's phi / incident phi
  sliders edit `Brdf_slice::phi` / `incident_phi` (main thread); the slice
  node copies them, with the material, into the frame being prepared
  (`Brdf_slice_rendergraph_node::prepare_rendergraph_node`,
  `Rendergraph::prepare_frame`, which also settles the node's own material
  set and the material's slot) and renders that copy, and the window shows
  the slice through the node itself as the texture reference. The texture
  preview of a selected texture item passes the texture directly: content
  library textures are created by the main thread, never by the render
  phase (`doc/editor/editor.md` "Frame phases and the render thread").
- R5 List-valued state with no `Property_value` form (the record list
  editors: samplers, animation channels and samplers) and the
  scene's setting groups keep their hand-written editor, drawn per
  item, and are the documented exception. So do a kit piece's parameter rows:
  the parameters are one canonical text value, and each row commits through
  `Level_kits::set_parameters()`, which swaps the piece's mesh with it. A list of scalars has a form: it
  is one array property drawn by the generic row
  (`doc/erhe/property_system.md` D34 and D35 - the layout grid track extents
  and the collision filter's three system lists). A fixed set of records has
  one too: it is the per-axis properties of the owner, grouped by axis
  (section 4.22 - a joint-settings item's six degrees of freedom, eleven
  rows each).

## 3. Item-level rows

The rows every item has are properties of `Item_base`:
`name_property` and `tags_property` are string bridges (D18), and each
authored flag bit is a boolean bridge (`lock_edit_property` and the other
flag properties in `item.cpp`; the inventory's `Item_base` table lists them).
Developer mode keeps the id and the whole flag word as read-only diagnostics
(R3).

`lock_edit` carries `Property_flags::writable_when_sealed`, so the seal is
lifted through the same row and the same MCP call that set it.
`Dependency_object::is_write_sealed` is the per-property check that the rows,
the context menu and `set_item_property` share.

While a scene plays every property row, the context menu's writing entries, the
inline remove, the row actions and Add Property are drawn disabled and the row's
tooltip ends with the gate's refusal (`Dependency_property_rows::draw_rows()` asks
`Operation_stack::get_play_hold()` once per call; doc/editor/operations.md
"While a scene plays"). The hand-written group rows are not disabled as a block:
their edits are refused at the undo stack.

Graph-node parameters (section 6 of the design record) are drawn by the Node
Properties window, not this one.

### Animation range

Select an animation and open its Animation group to edit Start Time and End
Time in seconds. The Animation window's strip edits the same bounds. First
Key Time and Last Key Time show the read-only extent of the stored keys.

- R6 The label column of a `Property_editor` table starts at 40 % of the
  table's width, in every window that has one, so it follows the window
  and the text size; a split the user drags is kept in the ImGui settings.
  A label that is wider than its cell goes on over more lines.

## 4. Verification

Headless over MCP: `get_item_properties` lists the migrated rows with the
right storage and sources; `set_item_property` and `undo` round-trip each
bridged field; a `capture_screenshot` with two nodes selected shows the
combined sections with "mixed" on the components that differ. The edits
are interactive only: select two nodes with meshes and bodies, two
physics materials, and a material plus a body, and check each type has
one section in Combined mode, that dragging one mixed component changes
only that component on every item, and that each edit is one undo entry;
the user drives that check (doc/agents/editor_runs.md "Once the user starts testing").

## 5. Keying

A row keys its property into an animation of the item's scene. The scene's
edit target supplies the key marks, autokey and removal commands.
See `doc/editor/editor.md` "Keyframing" for which properties take keys and
what the keys hold. The rows of a sub-object take no key.

- The mark is a diamond before the label: filled when the animation has a key
  of the property at the playhead, hollow when it has a channel and no key
  there, absent without a channel. The row of a selection is filled when every
  item has the key and hollow when any item has a channel. The tooltip says the
  same in words, and names the authored value while a pose covers it.
- Insert Key opens a submenu of animations in the item's scene and
  Create New. The scene's edit target is checked in the list. Choosing the
  active edit clip's animation uses its clip-local time. Other existing
  animations take keys at the scene playhead's time. Create New makes the
  animation and its first keys in one undo entry. When the sequence is the
  source, that entry also places a clip starting at the playhead.
- Remove Body and Insert Key is available when removing rigid bodies allows
  keying into the edit target. Remove Key is disabled for a channel's only
  key, and Remove Channel removes the entire curve. Show in Animation
  Window opens that window with the curves of the row's property alone.
  During physics play, the key edits are disabled with the play's refusal
  as their tooltip.
- An edit at a shown pose adopts it with its first write
  (`adopt_playback_value()`, `doc/editor/editor.md` "Adopting a pose"), for each
  selected item by itself: an item whose edit is given up or ends at the pose it
  began with gets its own pose back, and the edits of the others stay. The undo
  gives back an unset value as unset. For a transform row the other two
  components stay as they are.
- An edit while the animation plays writes the authored value under the pose:
  the row shows the authored value while its widget is held and the pose
  otherwise.
- With autokey on, a finished edit of an animatable property keys it in the
  same undo entry, for every item of the selection
  (`make_autokey_operation()`), also when the edit goes from the pose back to
  the authored value, which without autokey records nothing. The key holds the
  edited value, also while the animation plays. An edit of a property that
  takes no channel at all, a name for example, makes no key and no notice.
- Reset to default, a checkbox and a combo commit at once and follow the same
  rules. Paste Properties, Add Property and the expression entries write the
  authored state and adopt and key nothing: Add Property, Edit as expression
  and Remove expression start from the value each selected item has without a
  pose, its own or an inherited one.

## 6. Row ids

Every row and group header a `Property_editor` draws (this window, Settings,
Debug Visualizations, the tool and graph windows) has an ImGui id made of
numbers only, so the id of a row is the same whichever other rows and items
the window shows. An edit in flight depends on it: ImGui ends a drag whose
widget is not submitted under the same id in the next frame.

Each entry carries a `Property_row_key`
(`src/editor/windows/property_row_id.hpp`): a kind, an id and an instance.

| Entry | Kind | Id | Instance |
|---|---|---|---|
| Row of a registered property | `property` | `Dependency_property::get_index()` | 0 |
| Group of registered properties, hand-written group registered with `add_group_rows` | `property_group` | `Property_ui::group_id` (`Property_registry::get_group_id()`, one number per group name, given at registration) | 0 |
| Action row below a property (`Property_row_action`) | `property_action` | index of the action in registration order | 0 |
| Hand-written row or group | `row` | its `Property_row_id` enumerator, one per call site | what tells repeats of the call site apart: an index (primitive, vertex stream, LOD level, kit parameter), an item id, the address of the object shown |

`Property_editor::show_entries` combines the keys from the outside in: the
id of the table the rows are drawn in (which tells two windows showing one
item apart), then the key of each enclosing group, then the entry's own key.
The 64-bit result folds to the 32-bit ImGui id, which is pushed with
`ImGui::PushOverrideID`, so the ImGui ID stack above the row plays no part.

The item a row belongs to enters through the group that encloses its rows:

- an item's own section is the group `Property_row_id::properties_item`
  with the item's unique id as the instance;
- a combined section is the group `Property_row_id::properties_combined_items`
  whose instance is `Selection::get_selection_key()` combined with the
  section's property owner type. The selection key is the sum of the mixed
  ids of the selected items, so it does not depend on their order, and
  `Selection::end_selection_change` computes it when the selection changes;
- the rows of a property sub-object (a mesh primitive, D29) are added inside
  a group whose instance is the sub-object's index. The Timeline window draws
  the rows of a clip without the headers of their property groups
  (`Property_row_headers::hidden`): the rows are then directly in that group.

Uniqueness: a property is listed once for one object, so (item or selection
key, sub-object, property index) names one row; a hand-written row is named
by its enumerator within its group, plus the instance where one call site
adds several rows. The key is unique by construction; the 32-bit id is its
hash, as every ImGui id is. `show_entries` logs an error to
`editor.frame` naming both rows when two entries of one call get the same
id; the check runs in the frames where the set of rows changed.

A new hand-written row gets a new enumerator in `Property_row_id`; a helper
that adds rows for several objects takes the enumerator or the instance from
its caller (`Properties::buffer_mesh_properties`, `add_config_section`).

## 7. Selected elements

While a component mode has a live selection (`doc/editor/mesh_component_selection.md`),
the window shows a "Selected Elements" group above the item sections, over the
corners `get_selected_corners()` names in all selected meshes
(`windows/selected_element_rows.hpp`). The group belongs to the selection: a
pinned window leaves it out, and it is the same in the Individual and Combined
modes. It is no property row: no context menu, keying, Copy or edit hook.

| Row | Shows | Edit |
|-----|-------|------|
| Corners | "3 of 2 points": the corners and the points, edges or faces that name them; "in 2 meshes"; corners of meshes that take no frame edit as "not editable" | - |
| Normal | The corners' normals in the mesh's space | Each corner keeps its own tangent, squared to the new normal |
| Tangent | Their tangents | Squared to each corner's normal |
| Handedness | +1 or -1 | The sign of the bitangent |

A value the corners differ in by more than 1e-5 shows "mixed", per component
for the vectors. An edit is absolute: every corner gets the value. A component
edit sets that component on every corner, keeps the other two of each and
normalizes. A component every corner shares counts as not edited while it has
the value the row started with; a "mixed" one is edited by any value typed or
dragged, the shown first corner's included, and Tab or Enter without typing
leaves it.

A vector row is one edit from its first change until no widget of the row is
active: Tab moves between the components within it, so a whole vector is typed
and then normalized. Meanwhile the row holds the typed or dragged numbers and
the viewport shows the result of every step. Ending it records one undo entry,
"Set Normals" or "Set Tangents", over all meshes; a combo choice is one entry,
"Set Handedness". Escape takes the edit back. A vector that would leave some
corner zero or not finite, or a tangent along a corner's normal, changes
nothing, and a "Problem" row says so until the next edit or another selection.

The edit is `Mesh_frame_transform` ("Frame rotation" in
`doc/editor/transform.md`), so the Shared / Fork setting, locked and skinned
meshes, and what cancels it are those of the gizmo. The rows are read only
during a play. The shown values are read again on a change of the selection, the
mode, a geometry or stored corner frames (`Corner_frames_edited_message`), so
they follow a gizmo, tip or vertex drag, never per frame.

`scripts/normal_edit_verify.py --only properties` checks this section.

## Future work

- The rows of editor-global settings and tools become registered properties;
  deferred (`doc/plans/open_items/editor_ui.md`).
