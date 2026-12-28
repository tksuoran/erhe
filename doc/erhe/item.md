# erhe::item

Stability: stable

## Purpose

Foundational entity system for erhe. Provides identity, flags, naming, tags, parent/child hierarchy, polymorphic cloning, and type-safe filtering for all items in the scene graph and editor.

## Key Types

- **`Unique_id<T>`** - Thread-safe atomic ID generator. Non-copyable, movable. Each template instantiation has an independent counter.
- **`Item_base`** - Base class for all items. Provides ID, name, flags, tags, source path, debug label. Inherits `enable_shared_from_this` - all instances must be created via `std::make_shared`. Also derives from `erhe::property::Dependency_object` (see `doc/erhe/property.md`): every item carries a property store, and `get_property_owner_type()` returns the class's property registry `Owner_type` (allocated per class under its base class's owner type, `erhe_property/owner_type.hpp`; a different id space from `get_type()`), so property metadata resolves along the class chain.
- **`Item_flags`** - Bitmask constants for item state (visible, selected, hovered, opaque, etc.) with `to_string()`. `visible`, `active`, `shadow_cast` and `lightmapped` (`Item_flags::derived`) are mirrors of the `Item_base::visible_property` / `active_property` / `shadow_cast_property` / `lightmapped_property` effective values (`doc/erhe/property_system.md` D23): `set_flag_bits` rejects them (logged, dropped); write the property (`set_visible`, `show`, `hide`, `set_value`). The bit is written by the property changed callback, so an inherited change and a tree move keep it current and every `Item_filter` / `is_visible()` reader stays a bit test.
- `active` is the odd one out: its property is NOT inherits-flagged, because USD's prim `active` metadatum is the prim's own opinion, while the pruning it causes covers the whole subtree whatever a descendant says of itself (`doc/erhe/usd_compatibility_design.md` X2). So `Item_flags::active` is the item's own value AND its inheritance parent's bit, recomputed for the item and - only when the bit moved - for the subtree by `rederive_active_flag_bits()`. That runs from the property changed callback and from the structural moves that change the parent (`Hierarchy::set_parent`, `set_inheritance_container`); never per frame. `defined_property` (the prim's composed USD specifier, `def` or `over`) is the item's own opinion in exactly the same way and feeds the same bit, so an undefined prim and its subtree are out the way USD's default traversal predicate leaves them out. A third opinion feeds the same bit from the parent's side: `prunes_children()` / `set_prunes_children()`, the `UsdGeomModelAPI` draw mode of a model prim (`doc/erhe/usd_compatibility.md`, "Draw modes"). A prim whose draw mode asks for a proxy keeps its own bit - it carries the proxy - and every child prim's subtree leaves through `Hierarchy::is_pruned_by_parent()`, which the derivation ANDs in. One child prim is exempt: the generated geometry a `cards` draw mode supplies stands in for the subtree that left, so `Item_flags::draw_mode_proxy` on it makes `is_pruned_by_parent()` answer false. It is derived state of the item, never written into `active`, so a save persists the draw mode and not its consequence; the one change site is the scene's draw-mode system reacting to the prim's own value, and `set_prunes_children()` rederives the children alone. `is_active()` reads it, and every consumer that requires `visible` requires `active` too - rendering, ID picking, raytracing, shadow casting, lightmap baking, DDGI and the physics world (`Node_physics` enters and leaves the Jolt world on the flip).
- **`Purpose`** - USD purpose token (`default_` / `render` / `proxy` / `guide`, see "Purpose") with `c_purpose_enum_info`, the enumerator table `Item_base::purpose_property` is registered with.
- **`Item_type`** - Bitmask constants for item types (mesh, camera, light, node, etc.) used by the `is<T>()` template, plus two capability bits that are not classes: `texture_reference` (the item implements `erhe::graphics::Texture_reference`, what a material texture slot accepts) and `style_source` (the item can be another object's style, what `Item_base::style_property` accepts). Both tables have an application range, see "Application bits".
- **`Item_filter`** - Four-criteria bitmask filter (all-set, any-set, all-clear, any-clear) with AND semantics.
- **`Item<Base, Intermediate, Self, Kind>`** - CRTP template providing `clone()`, `get_type()`, `get_type_name()`. Three clone modes: copy constructor, custom clone constructor, not clonable.
- **`Hierarchy`** - Parent/child tree built on `Item_base`. Supports reparenting, depth tracking, recursive traversal (`for_each`), removal (splice or recursive), and cloning with `adopt_orphan_children()`. Implements the `Dependency_object` inheritance virtuals (`get_inheritance_parent`, `for_each_inheritance_child`) so `inherits`-flagged properties flow down the tree; `set_parent` captures an inheritance snapshot before the move and applies it after, so the subtree's property-changed notifications carry the old values. `child_count_property` is a computed property (D26, owner types `node | content_library_node`) reading `get_child_count()`; `handle_add_child` / `handle_remove_child` push it to expressions.
- **`Typed`** - A typed prim (`doc/erhe/usd_compatibility_design.md` C5): the level of the prim class hierarchy that carries the USD `typeName` token, see "Prim classes".
- **`Scope`** - A `Scope` prim: children only, no transform, and every class's value properties as its secondary properties, see "Prim classes".
- **`Item_host`** - Abstract host for items, provides a mutex for synchronized access. `Item_host_lock_guard` falls back to a static orphan mutex when no host is available. `register_prim()` / `unregister_prim()` are the hooks a host keeps its prim index with, see "Prim classes".

## Public API

### Item_base
- `get_id()`, `get_name()`, `set_name()`, `describe(level)`
- `handle_name_change(new_name)` - virtual, called by `set_name()` before the name changes (not for an unchanged name); `Hierarchy` overrides it, see "Sibling-unique names"
- `get_flag_bits()`, `set_flag_bits()`, `enable_flag_bits()`, `disable_flag_bits()`
- `is_visible()`, `is_selected()`, `show()`, `hide()`, `set_visible()`, `set_selected()` - `show` / `hide` / `set_visible` write a local `visible_property` value; `clear_value(visible_property)` returns to the inherited / default value
- `register_flag_bit_property(name, owner_type, bit, ui)` (static) - a persistent flag bit as a bridged boolean property (D18) of `owner_type`; the library's own persistent bits are registered this way (`lock_edit_property`, `show_in_ui_property`, `exclude_from_prefab_property`, `ik_lock_property`, the channel locks), and the application registers its bits' properties the same way (the editor's `Editor_item_properties`)
- `visible_property`, `shadow_cast_property`, `lightmapped_property` - owner type 0 (listed for every item type), default true / false / false, `inherits`
- `active_property`, `is_active()`, `rederive_active_flag_bits()`, `prunes_children()` / `set_prunes_children()` - owner type 0, default true, NOT `inherits`; the subtree effect is the derived bit, see "Item_flags" above
- `defined_property` - owner type 0, default true, NOT `inherits`; the USD specifier of the prim the item is, ANDed into the same derived bit
- `purpose_property`, `get_purpose()`, `derive_purpose_from_flags(flag_bits)` (static, `constexpr`) - owner type 0, `inherits`, per-object default derived from the flag bits, see "Purpose"
- `get_reference_path()` / `get_shared_reference()` - the text and `shared_from_this` an object reference (`doc/erhe/property_system.md` D28) uses to name and hold this item. `Item_base` names an item by its name; `Hierarchy` overrides it with the item's path (see "Item paths")
- `get_property_sub_object_count()` / `get_property_sub_object(index)` / `get_property_sub_object_label(index)` - property sub-objects (D29): Dependency_objects the item owns by value that the editor addresses as (item, index); the defaults report none (`Mesh` overrides them with its primitives)
- `is_lock_edit()` / `set_lock_edit()` - the `lock_edit` flag is the property-store seal (`Dependency_object::seal`, D24): while set, every local property write is refused (`set_value` returns false, logged); `is_sealed()` agrees with the flag, including after a copy
- `add_tag()`, `remove_tag()`, `has_tag()`, `get_tags()`, `clear_tags()`
- `set_source_path()`, `get_source_path()`
- `set_gltf_uid()`, `get_gltf_uid()` - glTF 2.1 unique ID (persistent file-scoped identity). Every item has one from its creation: `make_random_gltf_uid()` (16 characters of `[0-9A-Za-z]`) in the constructors, a copy / clone included (a clone is a new object); an import or a prefab instantiation replaces it (`doc/editor/scene_serialization.md` "Unique IDs").
- `clone()` - polymorphic deep copy via CRTP
- `get_type()`, `get_type_name()` - virtual, overridden by CRTP `Item<>`

### Hierarchy
- `set_parent(shared_ptr)`, `set_parent(shared_ptr, position)` - reparent with depth update
- `get_parent()`, `get_children()`, `get_depth()`, `get_root()`
- `get_path()`, `get_reference_path()` - the item's path, see "Item paths"
- `make_sibling_unique_name(parent, wanted_name, exclude)` (static), `is_name_available(name)`, `handle_sibling_unique_rename(unique_name)`, `handle_name_change(new_name)` - see "Sibling-unique names"
- `get_child_count()`, `get_child_count(filter)`, `get_index_in_parent()`, `get_index_of_child()`
- `is_ancestor()`
- `remove()` - splice out node, reparent children to parent
- `recursive_remove()` - remove node and all descendants
- `for_each<T>(callback)`, `for_each_child<T>(callback)` - type-filtered subtree traversal with early termination
- `adopt_orphan_children()` - fix parent back-pointers after copy construction
- `hierarchy_sanity_check()` - validates parent/child consistency and detects cycles; logs each error and returns their count

### Typed / Scope
- `get_prim_type_name()`, `set_prim_type_name(token)`, `get_class_type_name()` (virtual), `type_name_property` - the prim's USD `typeName` token, see "Prim classes"
- `handle_parent_update()`, `handle_item_host_update()` (virtual) - the item-host hook of the prim class hierarchy, see "Prim classes"
- `has_composition_arcs()`, `get_composition_arcs()`, `set_composition_arcs(arcs)`, `composition_arcs_property` - the arcs applied to the prim, see "Composition arcs"
- `Scope::get_secondary_property_owner_type()` - the root owner type, see "Prim classes"

### Free functions
- `erhe::find_by_path(root, path)` - the item a path names below `root`, see "Item paths"
- `erhe::is<T>(item)` - bitmask-based type check (raw pointer and shared_ptr overloads)
- `resolve_item_host()`, `resolve_item_host_mutex()` - find the first non-null host among items

## Application bits

`Item_flags` and `Item_type` each hold only the bits the `erhe::*` libraries
read, and reserve a range for the application (`src/erhe/item/erhe_item/
item_flags.hpp`, `item_type.hpp`; `item.hpp` includes both, and a consumer
that needs only bit positions - an `Item_filter`, a draw list - includes
them alone):

- `Item_flags`: library bits 0 to `count - 1`; bits
  `application_first_bit` (32) to 63 are `application_bit(i)`. The
  application names them in a class of its own (the editor:
  `Editor_item_flags`, `src/editor/editor_item_bits.hpp`) and calls
  `register_application_flags(flags, transient_bits, purpose_guide_when_set_bits)`
  once at startup, before any item exists, with one `Item_flag_info` per
  bit: its UI label and the name the glTF `ERHE_*` extensions serialize it
  by (`nullptr` for transient state, which is never serialized). The library
  reads the registration back through `label(bit_position)` (`to_string`),
  `get_application_flags()` (`erhe::gltf`'s persistent flag names, listed
  after the library's own), `get_transient_bits()` (the item mutation serial:
  `transient` is the library part, `selected` and `negative_determinant`)
  and `get_purpose_guide_when_set_bits()` / `get_purpose_inputs()` (the
  purpose derivation below). Persistent names are stable identifiers, bit
  positions are not: a saved scene loads unchanged whichever range a flag
  moved to.
- `Item_type`: indices 1 to `application_index_count` (31) are
  `application_index(i)` / `application_bit(i)`, the library types follow
  from `library_first_index` (32) to `library_end_index`. The application
  range is the LOW one because a more specific class takes the lower index
  (the editor's icon set draws the icon of the lowest set type bit that has
  one) and an application class derives from the library levels, never the
  reverse. `register_application_types()` takes the class names (the
  editor's `Editor_item_types`); `label(index)` answers for both ranges and
  `nullptr` elsewhere, so a loop over `index_count` (64) bit positions needs
  no table size.
- A library facility that accepts an application class does so through a
  capability bit the class ORs into its static type (`Item_type::
  texture_reference`, `style_source`) or a mask the application passes in
  (`erhe::gltf::Gltf_export_arguments` / `erhe::usd::Usd_save_arguments`
  `excluded_item_flag_bits` / `excluded_item_type_bits`,
  `erhe::scene_renderer::Primitive_interface_settings::hovered_flag_bits` /
  `active_item_flag_bits`), never through a name of the class or the bit.

## Purpose

`Purpose` is the USD purpose vocabulary (`doc/erhe/usd_compatibility_design.md`
M3): `default_` for ordinary content, `render` for the high-quality member
of a pair, `proxy` reserved for the low-cost stand-in a future proxy mesh
provides, and `guide` for editor-only content the user works WITH rather
than ON - a tool, a brush preview, a controller, a rendertarget panel.

`Item_base::purpose_property` is an `inherits`-flagged enumeration whose
DEFAULT layer is per-object (`doc/erhe/property_system.md` D31): it is
`derive_purpose_from_flags(get_flag_bits())`, which answers `guide` when any
of the registered `Item_flags::get_purpose_guide_when_set_bits()` (the
editor registers `tool`, `brush`, `controller`, `rendertarget`) is set or
`show_in_ui` is clear, and `default_` otherwise.
So an item reports the purpose its flags already imply without authoring
anything, a local value (or one from a style, or one inherited from an
ancestor) overrides it, and clearing that value returns to the derived
value. `set_flag_bits` reads the effective value before it moves one of
`Item_flags::get_purpose_inputs()` and refreshes the property's default layer
after, so observers, expressions and the Properties window row see the
change.

Only an authored value is a local value, so glTF writes `purpose` for an
item that authored one and nothing for every other item (the generic local
property list of `erhe::gltf::item_local_properties_to_json`).

`get_purpose()` reads the effective value; it allocates nothing and is a
pure function of the item's own flag bits whenever nothing is authored.
The editor's draw-list filters still test the individual flag bits: each of
them separates one KIND of editor-only content (the tool pass, the brush
pass, the rendertarget overlay pass), which `purpose` cannot express.

## Locks of a loaded tree

A file can hold `lock_edit`, which is against edits and not against the rest of
the load. The item is sealed as soon as the flag is set, and code that finishes
it holds an `erhe::property::Sealed_write_scope`: while one lives, the writes of
its thread reach sealed objects. No code takes a seal off for a while, so none
can be left off. A copy of a locked item is sealed, so the making of an instance
from a template holds a scope too. `scripts/lock_edit_verify.py` locks an item of
every kind, saves, opens and imports it in both formats and tries an edit.

## Prim classes

Every scene is one tree of prims and the erhe class of a prim sits in a
class hierarchy that mirrors the USD schema hierarchy
(`doc/erhe/usd_compatibility_design.md` C5). A level's class has its own
`Item_type` bit and a concrete class's static type is the OR of its chain
(`Scope::get_static_type()` is `typed | scope`), so `is<Typed>(scope)`
holds by the ordinary subset test and the property owner-type chain
(`doc/erhe/property_system.md` D27) follows the same levels. `erhe::item` holds
the two levels that need no transform and no scene:

- **`Typed`** (USD `UsdTyped`, base `Hierarchy`) carries the prim's
  `typeName` token. It is instantiated as itself for a prim whose type has
  no erhe class - `Cube`, `PointInstancer`, `SkelRoot`, a typeless `def` -
  so that prim's name, place in the tree and children survive a round trip.
- **`Scope`** (USD `Scope`, base `Typed`) holds children and nothing else:
  no transform exists on it, so a transform composes through it to the
  nearest transformable ancestor. Resources are conventionally gathered
  under one.

The token is `Typed::type_name_property`, a bridged string property
(`doc/erhe/property_system.md` D18) over `get_prim_type_name()` /
`set_prim_type_name()`, so it is always the prim's own local value and
never inherits. A class that fixes its token overrides
`Typed::get_class_type_name()` with it - `Scope` returns `"Scope"` - and
then reports that constant and refuses every write, through the bridge's
object-level `validate` for the property path and a logged error for a
direct `set_prim_type_name()`. A class that fixes none, a plain `Typed`,
returns an empty `get_class_type_name()` and carries the token an importer
authors.

Every content-library kind is a typed prim of this hierarchy directly -
`erhe::primitive::Material` (token `Material`, USD's `UsdShadeMaterial`),
`erhe::graphics::Texture`, `erhe::scene::Animation`, `erhe::scene::Skin`,
`erhe::physics::Physics_material`, `Collision_filter`,
`Physics_joint_settings`, and the editor's `Brush`, `Style`, `Graph_mesh` and
`Graph_texture`. Each fixes its own token; the kinds USD has no prim type for
carry the erhe class name as a custom `typeName`, the form a USD file writes
them in. A `Texture` is a prim of a scene only when a loader registers it as
content - a render target, shadow map or other device-internal texture is the
same class and is never placed in a tree.

A prim with no parent of its own is not yet placed in a tree, so
`Hierarchy::get_inheritance_parent()` and `Hierarchy::is_name_available()`
answer with what `Item_base` answers for it: the inheritance container that
holds it. A content-library resource inherits its folder's values and shares
its entry node's namespace through that container
(`doc/editor/content_library_folders.md` D1).

A prim's item host is the host of the prim it is parented to. `Typed` owns
that rule: `Typed::handle_parent_update()` takes the new parent's
`get_item_host()` and `Typed::handle_item_host_update()` adopts it and carries
it to every `Typed` child, so attaching a prim anywhere in a hosted tree gives
the whole subtree below it the host, and detaching it takes the host away
again. A `Scope` between two transformable prims therefore passes the scene
host through to the prims below it, and answers `get_item_host()` with the
scene itself. `erhe::scene::Xformable` overrides the second hook with the
scene registration a transformable prim needs (see
`doc/erhe/scene.md`).

`Typed::handle_item_host_update()` is also where a prim reports itself to its
host: it calls `Item_host::unregister_prim()` on the host it leaves and
`Item_host::register_prim()` on the host it enters, so a host keeps its own
index of the prims it holds without ever walking the tree, and a prim added
anywhere below a hosted prim reaches the host with no integration of its own.
A prim that is not yet owned by a `shared_ptr` has nothing to hand the host
and registers when it is next re-parented. The two hooks default to doing
nothing, so a host takes only the prims it cares about; the editor's
`Scene_root` implements them by keeping the scene's content-library index up
to date. `erhe::scene::Xformable` does not reach them - its own override
registers a transformable prim with the scene instead.

A prim that gets another parent in the same host registers nothing:
`Typed::handle_parent_update()` calls `Item_host::on_prim_moved()` with the moved
prim alone, a transformable prim included.

The levels that need a transform or a scene - `Imageable`, `Xformable`
(spelled `Node` through most of erhe), `Xform`, `Boundable` and `Gprim` - live
in `erhe::scene`, see `doc/erhe/scene.md` "Prim levels".

`Scope::get_secondary_property_owner_type()` is the root owner type, as an
editor `Style` item's is (`doc/erhe/property_system.md` D30), so a scope holds
any class's value properties by qualified name (`Material.roughness` on a
materials scope) and its descendants inherit them - the content-library
folder rule.

## Composition arcs

A prim whose subtree was instantiated from another file carries the arcs that
brought the content in, in authored order, as a record of its own
(`erhe_item/composition_arc.hpp`,
`doc/erhe/usd_compatibility_design.md` X1). One `Composition_arc` is plain
data: the source file, the prim of it the content was taken from (empty for a
glTF file and for an arc naming the target layer's default prim), the display
name the file authors, the arc form (`reference` or `payload`) and the
`variants` selection the arc carries into the target
(`Composition_variant_selection`, one entry per variant set).

`Typed` holds the list, so an arc applies to a prim of any type - a `Scope`, a
`Material`, a typeless `def` - as a USD arc does. The storage is a
`std::unique_ptr`, null on every prim that carries no arc: `has_composition_arcs()`
is that null check, `get_composition_arcs()` answers an empty
`std::span<const Composition_arc>` when the list is absent,
`set_composition_arcs()` with an empty list releases the storage, and a prim
without arcs costs one pointer. A copy - and so every clone, which reaches the
copy constructor through `Typed(src, for_clone)` - deep-copies the list, so a
pasted instance is an instance of the same source. The prim holds the record
itself rather than a table on the scene or on the item host keying it,
because a prefab template tree has no host, a clipboard clone has none until
it is pasted, and an entry keyed by the item would have to outlive the item's
scene membership for a redo to find it.

The list is what makes a prim a carrier: `erhe::scene::instance_override`
resolves an override path through the arcs' target clones at every prim that
answers `has_composition_arcs()`. `Typed::composition_arcs_property` renders
it as read-only computed text for the Properties window and MCP, one line per
arc, shown only while the prim carries one
(`doc/erhe/property_system.md` section 4.27).

A USD save writes the record as `references` and `payload`, a glTF save as the
`externalAsset` and `ERHE_node` `arcs` of the node
(`doc/gltf_extensions/ERHE_node.md`). An arc of a glTF file whose target does
not load is in the record too, so a save writes it again.

## Item paths

An item in a hierarchy has a namespace path (`doc/erhe/usd_compatibility_design.md`
M1): the names of the item and of its ancestors below the root, outermost
first, separated by `/`. The root's own name is not part of the path, so a
child of the root is named by its name alone, a deeper item by
`Parent/Child`, and the root itself has an empty path. This is the form the
`ERHE_scene` `library_folders` entries store for content-library folders, so
one form addresses scene nodes and library folders alike, and a path is the
unambiguous identifier a name is not.

- `Hierarchy::get_path()` builds it on demand and `erhe::find_by_path(root,
  path)` inverts it: an empty path is the root, and every other path is a
  sequence of child names, each naming a child of the item the previous name
  reached. Both are cold-path (references, lookups, diagnostics) - never per
  frame.
- `Hierarchy::get_reference_path()` returns the path, falling back to the
  name when the path is empty (a root, an item outside a hierarchy), which is
  what `Item_base::get_reference_path()` returns for every non-hierarchy item.
- A stored reference text holding `/` is a path and every other text is a
  name, so a file written before paths existed keeps resolving:
  `Item_host::find_hosted_item` takes either form
  (`erhe::scene::Scene_host` walks the node tree, then names; the editor's
  `Scene_root` adds the content library through
  `find_item_in_scene_by_reference`).

## Sibling-unique names

The children of one parent hold distinct names
(`doc/erhe/usd_compatibility_design.md` M2), so an item path names exactly one item
and is the identifier a USD prim path is.

- `Hierarchy::make_sibling_unique_name(parent, wanted_name, exclude)` is the
  rule: `wanted_name` when no child of `parent` other than `exclude` holds it,
  otherwise the first free `<base>_<number>` counting from 1, where the base is
  `wanted_name` without a trailing `_<digits>`. So a colliding `Cube` becomes
  `Cube_1`, a colliding `Cube_1` becomes `Cube_2` (not `Cube_1_1`), a gap in
  the series is filled, and a name that is nothing but `_<digits>` is its own
  base. A null `parent` imposes no namespace.
- `Hierarchy::handle_add_child` applies it, which is the one place a child
  reaches a parent: node creation, paste, duplicate, glTF import and prefab
  instantiation all attach through it, so none of them carries naming code. A
  site that names an item it has already attached calls
  `make_sibling_unique_name` itself. A site that needs the name an item was
  created with looks the item up by path or id, not by name. The rename
  logs at trace: a bulk insert (a foliage stroke, a kit layout's children, a
  flat glTF scene) renames every item it adds.
- The child name index: a parent with more than
  `c_child_name_index_build_count` (16) children keeps their names in a hash
  map of name to holder count and, per base of a held `<base>_<n>` (n
  written as `std::to_string` writes it), the series' first free suffix:
  every `<base>_<n>` below it is held and `<base>_<first free>` is not. It
  drops the index below `c_child_name_index_drop_count` (8) children; with
  fewer children `make_sibling_unique_name` and `is_name_available` scan the
  children, which gives the same names. Attaching a child adds its name and,
  when the name is the series' first free suffix, moves the first free
  suffix past the held ones after it; removing the last holder of a
  `<base>_<n>` lowers the first free suffix to n, and a series without a
  held name has no entry. `make_sibling_unique_name` and `is_name_available`
  only read the index. An attach and a rename cost O(1) amortized; a
  removal from a series can cost one scan of the series' held suffixes
  above it, at the next attach of the freed suffix.
- Each child records the parent whose index holds its name;
  `set_parent()` leaves that index first, whatever the child's parent
  pointer says, `handle_remove_child` and `handle_add_child` keep it with
  `m_children`, `Item_base::set_name` reaches `Hierarchy::handle_name_change`
  (protected), the copy constructor and copy assignment build the index of
  the cloned children, and a parent's destructor releases its children
  from it. `is_child_name_index_consistent()` compares the index with the
  children, and `hierarchy_sanity_check()` counts a mismatch in a Debug build.
  The index shares the protection of `m_children`: one writer per parent at
  a time, the main thread or a worker holding the scene's `item_host_mutex`.
  It costs 16 bytes per item (the index pointer and the owner pointer) and,
  on a parent that has one, about 80 bytes per child (a hash node with the
  name copied) and per suffixed series.
- `handle_sibling_unique_rename(unique_name)` is the rename the attach
  performs. The base renames the item; the editor's `Content_library_node`
  also renames the item an owning entry wraps, because the item's name is the
  one the user sees and the entry node's name is the one the path is built
  from. `Item_base::set_name` mirrors the other way, renaming the entry node
  that wraps the item, so the two never drift apart. A reference entry lists
  an item owned by another scene and never renames it.
- Owning entries win the name over reference entries: when an owning
  content-library entry attaches to a folder where a reference entry holds the
  wanted name, `Content_library_node::handle_add_child` gives the suffix to the
  reference ENTRY NODE instead, so a scene's authored names survive a reload
  whatever order the entries attach in; between two owning entries, or two
  reference entries, the first-come rule above decides.
- `Item_base::is_name_available(name)` is the refusal side: a rename to a name
  a sibling holds is refused rather than suffixed, because the name is the
  one the user typed. `Hierarchy` answers from its siblings; an item wrapped
  by a content-library entry node answers from the entry node's siblings; every
  other item has no namespace and accepts every name. The `name` property's
  bridge validation calls it, so the Properties window row and the MCP
  `set_item_property` inherit the refusal, and the MCP `new_name` arguments
  check it directly.

## Dependencies

- `erhe::property` - `Dependency_object` base of `Item_base`
- `erhe::profile` - `ERHE_PROFILE_MUTEX` for Tracy-aware mutexes
- `erhe::utility` - `Debug_label`, `test_bit_set()`, `test_any_rhs_bits_set()`
- `erhe::log` (private) - spdlog-based logging
- `erhe::verify` (private) - `ERHE_VERIFY()` assertion macro
- `fmt` (private) - string formatting

## Implementation Notes

- All `Item_base`/`Hierarchy` instances must be `std::make_shared` due to `enable_shared_from_this`. Stack allocation will throw `bad_weak_ptr` on `set_parent()` etc.
- `Hierarchy` copy constructor cannot call `shared_from_this()` (object not yet managed by shared_ptr). Children's `m_parent` weak_ptrs are left empty and must be fixed by calling `adopt_orphan_children()` after construction, or by calling `set_parent()` which does both the fix-up and depth correction automatically.
- A clone constructor wires its own members directly and calls no API that ends in `hierarchy_sanity_check()`: the parent/child invariant the check tests does not hold until the fix-up above has run, so a check from a constructor reports every cloned child as `parent == (none)`. `erhe::scene::Xformable(src, for_clone)` wires its cloned state directly for this reason.
- Copy constructor uses `set_depth_recursive()` to ensure correct depths for the entire cloned subtree.
- Tags (`m_tags`) are intentionally not copied during cloning - cloned items start with an empty tag set.
- `Item_flags::count` and `Item_type::library_count` are the number of library bits, not bitmasks; the `c_bit_labels` arrays have exactly that many entries, and `label()` covers the application range as well ("Application bits").

## Testing

195 unit tests in `test/` using Google Test (CPM-fetched). Run with `ERHE_BUILD_TESTS=ON`.

| File | Tests | Coverage |
|------|-------|----------|
| `test_unique_id.cpp` | 8 | ID generation, move semantics, no-copy, reset, independent counters |
| `test_item_flags.cpp` | 6 | Bit distinctness, label count, `to_string()` |
| `test_item_filter.cpp` | 14 | All four filter criteria, combined conditions, describe |
| `test_item_base.cpp` | 25 | Construction, flags, copy, source path, describe, tags |
| `test_item_crtp.cpp` | 8 | Type/name, clone modes, `is<T>()` |
| `test_hierarchy.cpp` | 35 | Construction, reparent, traversal, removal, copy/assign depth + parent correctness |
| `test_hierarchy_path.cpp` | 14 | Path build (root, child, deep, orphan), rename and reparent, `find_by_path` lookup and misses, bare-name fallback |
| `test_hierarchy_smoke.cpp` | 1 | Randomized stress test (create/reparent/remove/clone/iterate) with deterministic seed |
| `test_item_host.cpp` | 6 | Host resolution, lock guard with/without host |
| `test_properties.cpp` | 4 | Metadata by item type, inheritance through `Hierarchy`, reparent / remove re-reads, clone keeps local values |
| `test_item_active.cpp` | 10 | Derived `active` bit follows the local value, an ancestor's value over the whole subtree, an item's own false value under an active ancestor and a tree move; `set_flag_bits` drops the bit; a copy re-derives from its own value; a pruning parent clears its children's subtrees while keeping its own bit, both opinions are required, and the pruning follows a tree move |
| `test_item_visibility.cpp` | 6 | Derived flag bits follow local, inherited and tree-change values of the visible / shadow_cast / lightmapped properties; `set_flag_bits` drops derived bits; copy re-derives |
| `test_typed_scope.cpp` | 6 | Composed type bits of `Typed` / `Scope`, class type names, authored and class-fixed `type_name`, path through a `Scope`, category values a `Scope` holds for its descendants |
| `test_item_sealing.cpp` | 3 | `lock_edit` seals / unseals through every flag writer; inherited values still reach a sealed child; copies follow the copied flag |
| `test_composition_arcs.cpp` | 7 | A prim carries no arc until one is authored, authored arcs are reported in order, an empty list releases the storage, a clone carries its own deep copy that outlives the source list, a clone of a prim without arcs carries none, the computed row is shown only while an arc stands and spells one line per arc |

Test harness (`main.cpp`) bootstraps `erhe::file::log_file` before `erhe::item::initialize_logging()` to break a circular dependency.
