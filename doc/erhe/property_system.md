# Property system (WPF dependency-property port)

Stability: stable

Document roles. This document is the design record: goal, requirements,
the design decisions with their WPF mapping and rationale, the item
migrations, the editor / MCP / glTF integration, future work and the
verification workflow. `doc/erhe/property.md` is the library
reference: the current types and semantics of `erhe::property` as one
type-by-type summary, kept in sync with the code and free of rationale.
`doc/erhe/property_inventory.md` is the status table: every registered
property by owner with its storage kind, and the hand-written Properties
rows left to migrate. Look a mechanism up in the notes; read here for why
it is shaped that way and how the rest of the codebase uses it; check the
inventory for what is and is not a property yet.

Updating together. A change to a registration touches all three: the
code, the inventory's row for it, and this document's section for the
owner (4.1 to 4.14) when the design changes; a new mechanism in
`erhe::property` touches the notes and the design decision here. A
migration of a hand-written row moves it from the inventory's "Not yet
migrated" table to the owner's table in the same commit.

Reference: the WPF property system, `https://github.com/dotnet/wpf` at the
commit named in `doc/reference/property_system_wpf_comparison.md`, files under
`src/Microsoft.DotNet.Wpf/src/WindowsBase/System/Windows/`:
`DependencyProperty.cs` (registration, global index, owner metadata),
`PropertyMetadata.cs` (default value, changed / coerce callbacks),
`DependencyObject.cs` (`GetValue` / `SetValue` / `ClearValue` / `CoerceValue` /
`InvalidateProperty` / `ReadLocalValue` / `OnPropertyChanged`),
`EffectiveValueEntry.cs` (sparse per-object value store, base source, animated
and coerced modifiers), `DependencyPropertyKey.cs` (read-only properties), and
in `PresentationFramework/System/Windows/`: `FrameworkPropertyMetadata.cs`
(`Inherits`) and `TreeWalkHelper.cs` (inherited-value invalidation on tree
change and on inheritable property change).

## 1. Goal

A C++ library `erhe::property` that gives every erhe item (`Item_base` and
everything derived from it: `Node`, `Material`, `Light`, `Mesh`, ...) a WPF-style
property store, and the migration of items onto it so the
editor can edit, undo and inspect item state through one generic
mechanism instead of one hand-written path per field.

Value types in scope: `bool`, `int`, `float`, `double`, `glm::vec2`, `glm::vec3`,
`glm::vec4`, `glm::ivec2`, `glm::ivec3`, `glm::ivec4`, `glm::quat`,
`glm::mat4`, `std::string`, an asset path, homogeneous `float` and `int`
arrays, C++ enumerations (any `enum class` with an enumerator
table, see D2a), and references to other objects (D28).

## 2. Requirements

- R1 Registration. A property is registered once, statically, with a name, a
  value type, the owner type id of the registering class (D27) and default
  metadata, and gets a stable global index. Registration and lookup by
  (owner type, name), by (object, name) through the owner type chain, and
  by index are available at runtime for the editor and MCP.
- R2 Typed access. Callers read and write through a typed handle
  (`Property<T>`), so a `glm::vec3` property cannot be written with a `float`.
  An untyped path (`Property_value` variant) exists for generic code: the
  Properties window, undo, serialization, MCP.
- R3 Precedence. The effective value of a property on an object is, in
  decreasing precedence: coerced, animated (D5), local, style (D25),
  reference (D33), inherited, default. Each layer can be present or absent
  independently; clearing a layer exposes the next one. Coerce applies to
  whichever base layer wins, the animated one included. The animated layer
  is the only layer that is not authored: it is a playback pose, so it is
  not a local value, it is never serialized, and a write made while it is
  present goes to the layer under it.
- R4 Callbacks. A property has an optional validate callback (value only, no
  object), and its metadata has an optional coerce callback and an optional
  property-changed callback, both receiving the object. The object also gets a
  virtual `on_property_changed`. Changed notification fires only when the
  effective value actually changes.
- R5 Per-owner metadata. A derived item type can override the metadata
  (default value, callbacks, inherits flag) of a property registered by a base
  type, as WPF `OverrideMetadata` / `AddOwner` do.
- R6 Read-only. A property can be registered read-only: writes go through a
  key object the owner holds privately; the public handle reads only.
- R7 Attached. A property can be registered by a type other than the type of
  the objects it is set on (WPF attached properties), so the editor and tools
  can store per-item state without the item class knowing. The registration
  names the holder type: the class (and its descendants) whose objects may
  hold the value, the only ones it is listed and offered on.
- R8 Inheritance. A property flagged `inherits` reads the closest ancestor's
  value through `erhe::Hierarchy` when the object has no local value;
  descendants get changed callbacks when the ancestor's value or the tree
  structure changes.
- R9 Enumerations. An enumeration property carries its enumerator table
  (label and integer value per enumerator) in the registry, so generic code
  (Properties window combo, MCP, serialization) can present and parse it by
  name, and typed code reads and writes the C++ enum directly.
- R10 Enumeration. The local values of an object can be enumerated (WPF
  `LocalValueEnumerator`), and the properties registered for an item type can
  be enumerated in registration order.
- R11 Copy semantics. Copying or cloning an object copies its local values
  (with their coerced values, which derive from them). Inherited state,
  observers and pending batches are not copied.
- R12 Threading. Property values are item state and are guarded by the same
  item-host mutex as the rest of the item (`Item_host_lock_guard`). The
  registry's writes end with single-threaded early startup - C++ static
  initialization plus descriptor-driven registrations run from
  `run_editor()` before the first thread other than main exists (section
  4.5) - and reads after that are lock-free.
- R13 Undo. Every property write made from the editor UI is an `Operation` on
  the operation stack and restores the exact previous state on undo,
  including "no local value" (a clear), not just the previous effective value.
- R14 Performance gate for `Node`. After the `Node` transform migration, the
  per-frame physics transform writeback, animation playback and
  `Scene::update_node_transforms` on Sponza and VirtualCity stay within 10%
  of the pre-migration frame time.
  This held by construction: the transform properties are bridged (D18), no
  per-frame path changed, and `get_transform_update_stats` matched the
  pre-migration run on the default scene.
- R15 Consequence flags. Property metadata states what a change affects
  (transform, draw-list partitioning, shader variant, serialization), so
  generic code decides what to rebuild from the flags instead of from a
  per-field check (WPF `FrameworkPropertyMetadataOptions`, `AffectsRender`
  and friends).
- R16 Observers. Code outside the object can subscribe to changes of one
  property on one object and unsubscribe with a token (WPF
  `DependencyPropertyDescriptor.AddValueChanged`), so a consumer reacts to
  exactly the property it reads.
- R17 UI metadata. Property metadata carries what the Properties window
  needs to draw the row as well as the hand-written rows do today: range,
  step, presentation (color, angle in degrees, slider), group, tooltip and
  developer-only visibility.
- R18 String conversion. Every `Property_type` converts to and from a string
  through one function pair (WPF `TypeConverter`), shared by MCP, command
  scripts and serialization.
- R19 Value bags. A set of (property, value) pairs is a first-class value
  (`Property_set`) that can be read from an object, applied to an object,
  compared, and carried by the clipboard and by multi-selection editing.

## 3. Design decisions

- D1 Library placement. Library `src/erhe/property` (target
  `erhe_property`, alias `erhe::property`, namespace `erhe::property`),
  header prefix `erhe_property/`. Dependencies: `glm::glm-header-only`,
  `erhe::utility`, `erhe::profile` (public); `erhe::log`, `erhe::verify`,
  `fmt`, `tinyexpr` (private). `erhe::item` links it publicly and `Item_base`
  derives from `Dependency_object`. The library holds no scene, item or
  hierarchy knowledge; tree walking reaches it through one virtual on the
  object (D8).
- D2 Value representation.
  `Property_value = std::variant<bool, int, float, glm::vec2, glm::vec3,
  glm::vec4, glm::quat, std::string, Enum_value, glm::ivec2, glm::ivec3,
  glm::ivec4, Object_reference, double, glm::mat4, Asset_path,
  std::vector<float>, std::vector<int>, Weak_object_reference>` (each addition appended
  so the variant indices of the earlier types are stable;
  `Object_reference` and `Weak_object_reference` are D28, the five between them are the USD value
  types of `doc/erhe/usd_compatibility_design.md` M6 - `Property_type::double_floating`,
  `mat4`, `asset_path`, `float_array` and `int_array`, spelled `double`,
  `mat4`, `asset`, `float[]` and `int[]` in text. A `double`
  is a one-component numeric value wherever a `float` is one; a `glm::mat4`
  is a whole value: it is neither an expression target nor an expression
  source, and its row is four drag rows, one per column, in glm's column
  order; `Asset_path` is a class wrapping one `std::string path`, kept
  distinct from `std::string` so a path is never taken for free text, not
  expressible, and its row is the path as text; an array is not
  expressible either and its row is read-only, showing how many values it
  holds and the first few of them. The array alternatives allocate when a
  `Property_value` is copied, as `std::string` already does; a
  `Property_value` is built at an edit, an import or an export, never per
  frame) with a matching
  `enum class Property_type : uint8_t` whose enumerators are the variant
  indices. `Property<T>` is valid for `T` in that list or for any C++
  enumeration type (constrained with a concept); an enumeration `T` maps to
  `Enum_value` per D2a.
- D2a Enumerations. `Enum_value` is `struct { int32_t value; }`, kept
  distinct from `int` so generic code can tell a combo from a drag-int.
  `Enum_info` is an immutable table `{ std::string_view type_name;
  std::span<const Enum_entry> entries; }` with `Enum_entry { std::string_view
  label; int32_t value; }`, plus `label_for(value)` and `value_for(label)`.
  A `Dependency_property` of type `Enum_value` holds a `const Enum_info*`;
  registration through `Property<E>::register_property` for an enumeration
  `E` requires the caller to pass the `Enum_info` (one `static const`
  table per enumeration, next to the enumeration's existing `c_str`
  function so the labels have one source). Validate for an enumeration
  property rejects any integer that is not in its table. `Property<E>::
  get_value` returns `E` by `static_cast` from the stored integer; `set_value`
  stores `static_cast<int32_t>(value)`.
- D3 Registry. `Dependency_property` is an immutable registration record:
  global index (`uint16_t`, assigned sequentially as WPF `GlobalIndex`),
  name, `Property_type`, owner type (the `Owner_type` id of the registering
  class, D27), flags (read-only, attached), validate callback, default
  `Property_metadata`, and a small vector of (owner type,
  `Property_metadata`) overrides. `Property_registry` is a function-local
  static (safe against static-initialization order) holding records by
  index, an index by (owner type, name), a per-owner-type list in
  registration order, and the owner type id table. Registration happens
  from static members of the owning class:

  ```cpp
  // material.hpp
  static const erhe::property::Property<glm::vec3> base_color_property;
  // material.cpp
  const erhe::property::Property<glm::vec3> Material::base_color_property =
      erhe::property::Property<glm::vec3>::register_property(
          "base_color", Material::property_owner_type(),
          erhe::property::Property_metadata{ .default_value = glm::vec3{1.0f} }
      );
  ```

  `Property<T>` is a copyable handle wrapping `const Dependency_property*`.
  `Property_key<T>` (R6) is the same handle plus write permission; the owner
  keeps it private and exposes a `Property<T>` obtained from it.

  An attached property (R7) is registered by `register_attached` under
  the registering type's owner type with a plain name (`align_x`); its
  qualified name `<owner>.<name>` (`Layout.align_x`, WPF `Grid.Row`) is
  the form serialization (D14), MCP (D13), the operation descriptions and
  the row labels (D12) use, produced by `Property_registry::qualified_name`.
  `find_for_object` resolves a qualified name to that owner's attached
  registration for any object (`find_owner_type` is the reverse of
  `get_owner_name`); its owner-chain walk never returns an attached
  property and a qualified name never resolves a non-attached one.
  `for_each_attached_property` lists every attached registration; the
  per-object listing is `for_each_property_of_object` plus the D12 rule.
  The value lives in the target object's entry store like any local
  value, so undo, copy / paste, styles, expressions, observers and the
  glTF properties map need nothing attached-specific.
- D4 Metadata. `Property_metadata` holds `default_value` (a
  `Property_value`), `property_changed` (`void(Dependency_object&, const
  Property_changed_args&)`), `coerce` (`Property_value(const
  Dependency_object&, const Property_value&)`), `bool inherits`, a
  `Property_flags` bitmask (R15: `affects_transform`,
  `affects_draw_list_partition`, `affects_shader_variant`, `serialize`;
  `serialize` is set by default; `animatable`, below) and a `Property_ui` block (R17:
  `std::optional<float> min, max, step`, `enum class Presentation { plain,
  color, angle_degrees, slider }`, `std::string_view group, tooltip, label`,
  `bool developer_only`, `Visible_when visible_when` - a predicate on the
  inspected object; `Object_ui object_ui` - min, max, step, unit, value
  labels and description of one object's value, where objects of one type
  differ, read through `get_object_ui()`, as views of what the object holds).
  The flags and the UI block are data only; the editor
  reads them (D11, D12) and the library never acts on them. Metadata
  resolution for (property, object) walks the object's owner type chain
  (D27) from its own id to the root and returns the first override
  registered for an id on it, else the default metadata, so an override on
  a base class applies to every derived class and a derived-class override
  wins. Override lists are short (usually empty), so each level is a
  linear scan with no cache.
  `Property_flags::animatable` declares that an animation channel may drive
  the property: a write of the animated layer (D5), on any frame, is complete
  without an operation and costs what a uniform or a transform costs. The
  declaration is per owner, as all metadata is: an override replaces the whole
  metadata, so an override of an animatable property repeats the flag to keep
  it, and one of an undeclared property can add it for its owner type. An
  attached property and a secondary one (D30) are read the same way, through
  the owner type of the object that holds the value, and so take the
  registration's flag unless the holder's type has an override. The library
  does not read the flag: `set_animated_value` accepts any writable property,
  and `erhe::scene::get_animation_refusal()` asks for the flag
  (`doc/erhe/scene.md` "Animation playback").
- D5 Effective value store. `Dependency_object` owns
  `std::vector<Effective_value_entry>` sorted by property index and searched
  by binary search (WPF `EffectiveValueEntry` array). An entry holds: index,
  `std::optional<Property_value> local`, `std::optional<Property_value>
  coerced` set only when the coerce callback changed the local value, and
  the animated layer as a second pair, `animated` and `animated_coerced`.
  An entry exists for a property with a local value, an expression or an
  animated value; reading a property with no entry returns the inherited or
  default value without allocating. `local` carries the authored layer -
  the stored value, the last evaluated expression result, or, on a bridged
  property (D18) whose storage an animation occupies, the base kept out of
  the bridge - and an entry that carries only an animated value has none,
  which is what makes `has_local_value`, `has_own_value`,
  `read_local_value`, `for_each_local_value`, `read_local_state`,
  `is_coerced` and everything built on them (serialization, default
  elision, instance overrides) ignore a playback pose. What a descendant
  inherits and what an inheritance snapshot treats as independent of the
  tree is the effective value, so both see the animated layer.
- D6 Public object API (mirrors WPF names in erhe casing):
  - `get_value(property) -> T` / `get_value(const Dependency_property&) ->
    Property_value` (effective value, R3).
  - `set_value(property, value)` (local layer; validate, then coerce, then
    store, then notify), `clear_value(property)` (drops the local layer).
  - `set_animated_value(property, value)` / `clear_animated_value(property)`
    (the animated layer of R3; WPF `SetAnimatedValue`): coerce, validate (D7),
    store, notify and propagate the way a local write does, writing no
    authored state. Clearing a property that is not animated is a no-op.
    The write is accepted on a sealed object (D24) - playback of a sealed
    prefab instance runs - and refused on a computed (D26) or read-only
    (R6) property. `has_animated_value(property)` reports the layer, and
    `get_animation_base_value(property)` (WPF `GetAnimationBaseValue`) is
    the effective value with the layer ignored, on an ancestor and a reference
    the value comes from as well: what a keyed edit changes, what a save
    writes and what the object shows once playback stops. On a bridged property
    (D18) the bridge storage carries the animated value, so the owner's own
    engineered representation animates, and the entry keeps the base until
    `clear_animated_value` writes it back through the bridge.
  - `read_local_value(property) -> std::optional<T>` (R10, R13).
  - `coerce_value(property)` re-runs the coerce callback against the current
    local value and notifies if the effective value changed (WPF
    `CoerceValue`); a property without a local value is coerced on every
    read and has nothing to re-run.
  - `get_value_source(property) -> Value_source`, `is_coerced(property)` for
    UI indicators; `has_local_value(property)`.
  - `for_each_local_value(callback)` (R10).
  - `add_observer(property, callback) -> Observer_token` (D15).
  - `capture_inheritance_snapshot(new_inheritance_parent)` / `apply_inheritance_snapshot()` (D8).
  - `virtual void on_property_changed(const Property_changed_args&)`.
  `Property_changed_args` carries the property, old and new effective
  values, and old and new `Value_source`.
- D7 Validate and coerce semantics. Validate (type check, enumeration
  table, callback) runs on the incoming value before any store; a failing
  validate logs an error and drops the write, so a bad value from a file,
  MCP or a script never reaches the store and never aborts the editor.
  Coerce runs on the local value at write time and its result is stored as
  the coerced value; a coerce that returns its input stores none. A property
  without a local value is coerced on every read. An animated value is
  validated after it is coerced: a curve may overshoot a range between two
  valid keys on every frame, so a property with both callbacks clamps the sample
  silently and still refuses the same number as an authored value. A bridged
  property's animated value is validated as it is, since the bridge storage
  receives it uncoerced.
- D8 Inheritance mechanics. `Dependency_object` has
  `virtual auto get_inheritance_parent() const -> const Dependency_object*`
  returning `nullptr` and `virtual void for_each_inheritance_child(const
  std::function<void(Dependency_object&)>&)` doing nothing. `Hierarchy`
  overrides both with its parent and children; `Item_base` returns as
  parent the container set on it (`set_inheritance_container`), which the
  editor's content-library node maintains so a library folder's values
  reach the materials and brushes below it
  (`doc/editor/content_library_folders.md` D1). An inherits-flagged property
  with no local value on an object reads the effective value from the
  closest ancestor that has one on every read (no cached copy: the walk is
  as deep as the tree and a cache would need tree-change invalidation).
  `set_value` / `clear_value` on an inherits-flagged property notifies every
  descendant that has no local value for it, stopping the walk at a
  descendant that has one (WPF
  `TreeWalkHelper.InvalidateOnInheritablePropertyChange`). A tree change
  captures the subtree's inherited values before the move
  (`capture_inheritance_snapshot`) and notifies the differences after it
  (`apply_inheritance_snapshot`; WPF `InvalidateOnTreeChange`);
  `Hierarchy::set_parent` does both.
- D9 Change batching. `Dependency_object::Change_batch` is an RAII guard:
  while one is alive on an object, changed notifications are queued and
  delivered once when the outermost guard ends, deduplicated per property
  with the value before the batch and the value after. `Material::
  set_values` and `Property_set::apply` use it.
- D10 Copy. `Dependency_object`'s copy constructor and assignment copy the
  authored state (R11): the local values and expressions of the entries, the
  style and the reference. The animated layer (D5) stays with the source, which
  keeps its pose, because no channel names the copy and nothing would ever take
  the layer off it; an assignment also drops the layer of the object it writes.
  `copy_authored_entries` is the one place of the rule, and every copy
  constructor and clone path of an item reaches it through `Item_base`. What an
  owner stores beside the entries it fills from the copied properties (the
  mirrors of `Light` and `Camera`), and the storage behind an animatable
  bridged property (D18), which holds the pose, it fills from
  `get_animation_base_value` of the source: `Xformable`, the one owner with
  such a property, copies `authored_parent_from_node_transform()`, and its
  world transform follows from that below the parent the source has.
- D11 Editor undo. `Property_set_operation` in `src/editor/operations/`
  records the item (`std::shared_ptr<Item_base>`), the property, `before`
  as `std::optional<Local_state>` (the local value or expression text, or
  nullopt for "no local value") and `after` likewise. `execute` applies
  `after` (set or clear), `undo` applies `before`. It calls one editor hook,
  `App_context::on_item_property_changed(item, property)`, after each apply,
  which reads the property's `Property_flags` (D4) and runs the matching
  editor consequence: `affects_draw_list_partition` rebuilds the draw lists,
  `affects_shader_variant` re-derives the material's shader variant. The
  hook is the only place that maps flags to editor actions. The operation
  carries an optional sub-object index (D29): the target is then
  `item->get_property_sub_object(index)`, the item stays the one the
  operation names and seals against, and a sub-object that no longer
  exists at apply time is a logged no-op.
  `Material_change_operation` applies a whole `Material_data` snapshot
  through `Material::set_data` (the MCP `edit_material` tool). A
  `Property_set_apply_operation`
  applies a `Property_set` (D17) to a list of items and records one before
  bag per item, for paste and multi-selection edits.
- D12 Editor UI. `Property_editor` has a generic
  `dependency_properties(item)` section that lists the registered properties
  of the item's type in registration order and draws one widget per
  `Property_type`: checkbox, drag int, drag float, drag float2/3/4, quaternion
  as Euler-degree drag with a raw x/y/z/w readout, input text, a combo
  filled from the property's `Enum_info` labels, and for an object
  property the `item_reference_imgui` field (D28). Every such row's
  label is tinted by its value source - gray for the default, green for a
  local value, blue for a member-backed property (D18), cyan for an
  expression (D22), orange for a style (D25), pink for a reference (D33),
  purple for an inherited value, dim gray for a computed one (D26) - so a hand-written row of the
  same window (state not yet a registered property) and the layer a
  value comes from are both told at a glance; the tooltip names the
  source in words. The `Property_ui` block
  (D4) selects the widget variant and its limits: `color` draws a color
  edit for vec3 / vec4, `angle_degrees` converts radians to degrees for
  display, `slider` draws a slider within `min` / `max`, `group` collapses
  rows under a header (one fold state and one position per group name,
  shared by every window that draws property rows and kept in
  `user_state.json`: `editor::Property_group_states`, owned by
  `App_settings`; a group starts closed, the order is the order the
  groups were first drawn in, and dragging a group header onto another
  moves it before or after that group - a yellow line on the target's
  edge shows the slot), `tooltip` is the hover text, `label` replaces the
  property name as the row label, `developer_only` rows show only in the
  editor's developer mode, and a row with `visible_when` is listed only
  while the predicate holds for every selected item (Material hides its
  PBR rows for unlit materials, its anisotropy rows for BxDF models
  without anisotropy, and alpha cutoff outside the alpha-test blending
  mode). Each row's tooltip shows
  the property's qualified name, its `Value_source` (local, inherited,
  default), its default value and a quaternion's raw x y z w, and in
  developer mode every registration fact and metadata field after them
  (type, owner and holder type, index, enum, flags, callbacks, the
  `Property_ui` fields); the label carries a `*` prefix when a local
  value differs from the default; the context menu offers "Reset to default"
  (a clear). Drag edits follow the existing
  begin-edit-snapshot / commit-on-release pattern, producing exactly one `Property_set_operation` per
  completed drag. With several items selected the window draws one
  section per selected property owner type (a physics material and a
  body selected together keep their full row sets), in the order the
  types first appear; within a section the items of that type share the
  rows, a row whose values differ across them is marked mixed, and a
  commit writes the edited property to every item of the section through
  one `Compound_operation` of per-item `Property_set_operation`s (D11).
  The
  section's context menu offers Copy Properties (reads a `Property_set` of
  the item's local values into an editor clipboard) and Paste Properties
  (applies it to the selection through `Property_set_apply_operation`,
  skipping properties the target type does not have).

  Attached properties (R7) follow the section's listing rule: an attached
  property is listed on an object of its holder type
  (`Dependency_property::applies_to`) when the registering type's
  `visible_when` holds for it, or when the object holds a local value for
  it (a stale hint stays visible and resettable); with several items
  selected, for every one of them. The rule is
  `is_extra_property_listed` in
  `src/editor/windows/attached_property_listing.{hpp,cpp}`, shared with
  D13; the same function lists a secondary property (D30) by the
  object's own value. Its row label is `Property_ui::label`
  or the qualified name (D3), under its group like any other row.

  Add Property. Every item section (not a sub-object's, D29) ends with an
  "Add Property" row whose button opens a popup with a text filter
  (focused on open) over the candidates: the attached registrations the
  listing rule does not list for the item
  (`collect_addable_properties`; `developer_only` ones in
  developer mode only; with several items selected, the union over
  them), grouped by the registering owner type's name and matched
  case-insensitively against the qualified name and the label. Choosing
  one queues a `Property_set_operation` (D11) per item without a local
  value whose `after` is the item's current effective value, so the add
  changes nothing but the layer and the row appears; undo removes the row
  again. The button is disabled on a sealed item (D24) and when nothing is
  addable.

  Remove Property. An attached row's context menu offers "Remove
  Property" next to "Reset to default", enabled when a selected item holds
  a local value and the item is writable; a row listed only because of
  its local value (`visible_when` does not hold) also shows an "x" button
  after its widget, since removing it makes the row disappear. Both are
  the "Reset to default" clear, so undo brings the row back. A
  class-chain row keeps "Reset to default" as its only clear, because
  clearing it never removes the row.
- D13 MCP. Three tools in `src/editor/mcp/`: `get_item_properties(item)` lists
  (name, type, effective value, source, local value) and
  `set_item_property(item, name, value)` writes through
  `Property_set_operation`. Values travel as strings through D16, so
  enumeration values travel as their labels; an object value (D28)
  travels as the referenced item's name with `reference_id` (its session
  id) and `reference_type` alongside, and `set_item_property` also takes
  `reference_id`. The listing has `sub_objects` and the write takes
  `sub_object` (D29). An attached property (R7) is listed by
  its qualified name (D3) with `attached` true, under the D12 listing
  rule, and is written by that name. `get_addable_item_properties(item)`
  lists the D12 Add Property candidates with the same per-property
  fields (`include_developer_only` adds the `developer_only` ones); an
  add is `set_item_property` with the qualified name, a remove is
  `set_item_property` with a `null` value. A `scene.set_property` command
  (`config/editor/commands.json`, `doc/editor/command_script.md`) with args
  `item`, `property`, `value` (and `sub_object`) uses the same conversion,
  so startup scripts can author properties.
- D14 Serialization. glTF import and export read and write the
  fields they natively map (`Node` TRS, `Material` PBR fields) through the
  typed accessors; the file format did not change except the D23 extras.
  Writing local values of non-glTF properties to extras
  (`item_local_properties_to_json` / `apply_item_local_property` in
  `erhe_gltf/gltf_item_flags.hpp`, honoring the `serialize` flag) is done
  for nodes, meshes (D23, `ERHE_node` `properties` / `mesh_properties`),
  lights (`ERHE_light` `properties`) and cameras (`ERHE_camera`
  `properties`); materials still export field-by-field through their
  native glTF fields plus the `ERHE_material` extension (section 6). An
  object value (D28) an owner maps natively rides that carrier - a
  primitive's material index, a material's `textureInfo` - and not the
  extras: the primitive's is member-backed (D18), which the extras writer
  skips, and materials write no extras (section 6). A node-held object
  reference rides the `properties` map as the referenced item's path, and a
  reference naming a node of the same file additionally rides `ERHE_node`
  `property_node_refs` as that node's glTF index, which is what the reader
  resolves (`doc/gltf_extensions/ERHE_node.md`; `Ik.pole_target` is the
  first user). A content-library folder's texture slot value (D30) rides
  `library_folders` by the referenced item's name.
- D15 Observers (R16). `Dependency_object::add_observer(property, callback)
  -> Observer_token` and `remove_observer(Observer_token)`; the token is a
  move-only RAII object that unsubscribes on destruction, and an object
  being destroyed invalidates its outstanding tokens (they become no-ops).
  Observers are stored in a per-object vector allocated on first
  subscription, and are invoked after the metadata callback and the virtual
  hook, with the same `Property_changed_args`, under the same batch rules as
  D9. The users are settled in D21.
- D16 String conversion (R18). `to_string(const Property_value&) ->
  std::string` and `parse_value(Property_type, std::string_view, const
  Enum_info*) -> std::optional<Property_value>` in
  `erhe_property/property_string.hpp`. Vectors and quaternions are
  space-separated components, a `glm::mat4` is its 16 components in glm's
  storage order (column 0 first, each column `x y z w`), an array is its
  components in the same space-separated form and the empty array is the
  empty text, booleans are
  `true` / `false`, enumerations are their `Enum_info` labels, strings and
  asset paths are verbatim. Both directions round-trip every value exactly for the
  non-floating-point types and to the shortest representation that
  round-trips for `float` and `double` (`std::to_chars`). An
  object reference (D28) needs the referencing object to parse, so a
  second overload `parse_value(const Dependency_object& context,
  property, text)` resolves the text through
  `context.resolve_expression_object` and delegates every other type to
  the plain one.
- D17 Value bags (R19). `Property_set` in `erhe_property/property_set.hpp`
  is a vector of (`const Dependency_property*`, `Property_value`) sorted by
  property index with `read_local_values(const Dependency_object&) ->
  Property_set` (R10 enumeration), `apply(Dependency_object&)` (one batch,
  D9), `diff(const Property_set&, const Property_set&) -> Property_set` and
  `operator==`. `Material::operator==` (section 4.1) compares the bags read
  from both materials.
- D18 Bridged storage. `Property_metadata::bridge` (`Property_bridge`
  with `get` / `set` callbacks) stores a property outside the entry store:
  the object's own member is the local value, `set_value` / `clear_value`
  go through `set` (clear writes the default), the property always reports
  `Value_source::local`, never inherits, is listed by
  `for_each_local_value` and `Property_set::read_local_values`, and is
  coerced on every read. For state that already has an engineered
  representation the object must keep. `Node`'s transform is the case
  (section 4.2): `Trs_transform` defers matrix decomposition and
  `set_parent_from_node` copies TRS components without a matrix round trip
  so rotation survives near-zero scale, and the physics writeback runs that
  path per body per frame; moving the components into the entry store would
  force decomposition on every matrix write and change the world matrix of
  glTF matrix nodes to compose(decompose(M)).
  `Property<T>::register_member(name, owner_type, member, metadata,
  after_set)` registers a bridged property without spelling the bridge
  out: the library builds `get` / `set` from a pointer-to-member or an
  accessor lambda (`[](auto& o) -> auto& { return o.a.b.c; }` for a
  nested member), `set` writes the member and then runs the optional
  `after_set(owner)` hook - the consequence a hand-written bridge ran
  inline - and a write of the value the member already holds does
  neither (R4). An object-level `validate` in the metadata's bridge is
  kept, and an expression result (D22) that it refuses is not written: the
  refusal is the expression's error.
  `Member_value_traits<Member>` converts between the member
  type and the stored value: the identity for every storable type, and
  for a `std::shared_ptr<U>` member the cast to and from an
  `Object_reference` (D28) plus a validate that rejects a pointee that is
  not a `U`. An enumeration member registers through the overload that
  takes its `Enum_info`, as `register_property` does. The mesh primitive
  material (section 4.9), the Camera projection fields (section 4.4) and
  the graph node parameters (section 4.5) register this way.

- D19 Item-side consequences through metadata callbacks. When a change of
  a property has a consequence inside the item library itself (not in the
  editor, which D11 covers), the owner registers the property with a
  `property_changed` callback (D4) that runs the consequence, so every
  writer - typed accessor, Properties row, `Property_set_operation`, MCP,
  `scene.set_property`, glTF import, `Property_set::apply` - reaches it
  and no call site has to remember a manual "notify" call. `Light` is the
  first user (section 4.3): the light-set re-resolve
  (`Scene_host::on_light_changed`) is the changed callback of every
  `Light` property, and `Light::notify_changed()` is not public API.
  A callback only fires on an effective change (R4), so a write of the
  current value costs nothing downstream, and D9 batching still collapses
  a multi-property write into one callback per property.
- D20 Logarithmic sliders. `Property_ui` has `bool logarithmic` (data
  only, like the rest of the block); the generic float slider row draws
  with `ImGuiSliderFlags_Logarithmic` and a `%.4f` no-rounding format when
  it is set. The light range / intensity and camera near / far rows are
  logarithmic and would lose usability as linear sliders over 0..20000.
- D21 Observer users. Of the three D15 candidates, one is an observer
  user; the other two are settled without observers:
  - `Thumbnails` (the material and brush thumbnails of the Hotbar and the
    Inventory window). A slot was rendered once when claimed and again
    only while hovered, so editing a material left its thumbnails stale
    until the next hover or eviction. Now a slot subscribes to the item
    it shows when it is claimed, with an any-property observer (below),
    and the callback only marks the slot stale. `Thumbnails::draw` of a
    stale slot re-queues the render callback through the same deferred
    path the hover re-render uses (stored in the slot, run from
    `Thumbnails::update` at the start of the next frame), so only
    thumbnails that are drawn re-render, at most once per frame, and a
    hidden one re-renders when it is next drawn. The token lives in the
    slot and is replaced when the slot is reclaimed for another item; a
    destroyed item deactivates it (D15). A texture slot's texture is a
    property (D28, section 4.1) and refreshes the thumbnail, as do its
    transform and sampler properties. The Properties window material
    preview keeps its per-frame render: it must follow the window size.
  - `Shadow_render_node`. The `cast_shadow` consequence already arrives
    through the D19 changed callback: `Scene_host::on_light_changed`
    invalidates the scene's light sets (one per frame in flight) and
    `Light_set::resolve` recomputes lazily. The node has no per-light state of its own; a direct observer
    would have to follow light registration to know which lights to
    subscribe to, which is what the `Scene_host` register / unregister
    hooks and the light set already do. No change.
  - Geometry graph `transform_from_node`. The driver's world transform is
    a derived cache, not a stored property (section 4.2); the direct
    `Trs_transform` writers (transform tool, physics writeback, animation)
    raise no property notification, and an ancestor move changes the
    driver's world transform with no property change on the driver at all.
    The world transform is a computed property since D26, and a computed
    property raises no observer notification, so `update_live` keeps
    polling (the transform serial is the cheap compare).
  - Library: `Dependency_object::add_observer(callback)` without a
    property subscribes to every property of the object, for a consumer
    that mirrors the whole object (a thumbnail, a preview, a serializer)
    rather than one value; same token, ordering and batch rules as D15.
    WPF has no equivalent (`DependencyPropertyDescriptor` is per
    property); it saves one token per registered property of the type.
  - `Node_physics` is the second any-property observer user: it observes
    its physics material so the backend body re-snapshots the material
    values on an edit (section 4.12).
- D22 Expressions and bindings (WPF `Expression`, `DependentList`,
  `SetCurrentValue`). A property of an object can be driven by a formula
  instead of a stored value; the formula sits at the local level of R3
  (WPF stores an expression as the local value) and its result goes
  through validate and coerce like a stored value. A binding is a formula
  that is one reference, so both share one implementation.
  - Text form. The formula string is the only authored representation
    (rows, MCP, `scene.set_property`, undo, future serialization). It is a
    comma-separated list of tinyexpr expressions, one per component of
    the target (`bool`, `int`, `float`, enumeration: one; `vec2` / `vec3`
    / `vec4`: two to four; `quat`: four, `x y z w`); a single expression
    on a vector target broadcasts. Top-level commas split components,
    commas inside parentheses are function arguments. A reference is
    written in braces: `{[object/]property[.component]}`, where `object`
    absent means the target's own object, `..` its inheritance parent,
    and anything else an item name resolved by the object
    (`resolve_expression_object`, below); `component` is `x`, `y`, `z`
    or `w`. A reference without a component in the formula of component
    `k` reads component `k` of the source (a scalar source reads its
    value), so `{../scale}` on a `vec3` target mirrors the parent's scale.
    `bool` sources read as `0` / `1`, enumerations as their integer.
    `string` and object (D28) properties are neither sources nor targets. Results convert
    per target type: `bool` is `value != 0`, `int` and enumeration round
    to nearest (an enumeration value outside its table is an error, the
    previous value stays), `float` truncates from `double`.
  - Store. `Effective_value_entry` carries `std::unique_ptr<Expression>`;
    `local` holds the last evaluated value, so every existing read path
    stays as it is. On a bridged property (D18) the entry carries only the
    expression and the evaluated value goes through `bridge.set`, so a
    node's `translation` can be driven the same way as any stored
    property. `get_value_source` reports `Value_source::expression`.
    `set_value` on a driven property replaces the formula with the value
    (WPF semantics); `set_current_value` writes the value and keeps the
    formula (WPF `SetCurrentValue`); `clear_value` drops both. A copy of
    the object (D10) copies the formula text unresolved; the copy resolves
    its references itself, lazily.
  - API. `set_expression(property, text) -> bool` compiles the text and
    installs it (a syntax error, a `string` target or a formula that
    references its own target property on the same object is rejected the
    way a failed validate is, D7: logged, nothing changes, `false`);
    `get_expression(property) -> std::optional<std::string_view>`;
    `get_expression_error(property) -> std::string_view` (empty when the
    last evaluation succeeded; else the unresolved reference, the type
    problem or the cycle); `set_current_value`; `read_local_state` /
    `apply_local_state` over `Local_state = std::variant<Property_value,
    Expression_text>`, the exact local layer for undo (D11).
  - Resolution and evaluation. References resolve lazily: at compile
    time only the syntax is checked, and each evaluation retries the
    references still unresolved through
    `virtual auto resolve_expression_object(std::string_view path) const
    -> Dependency_object*` (the library default resolves the empty path to
    the object itself). `Item_base` resolves `..` to
    `get_inheritance_parent()` and a name through its `Item_host`
    (`Item_host::find_hosted_item(name)`, implemented by `Scene_host`
    over the scene's prims and extended by the editor's
    `Scene_root` with the content library's materials), so a source is
    always hosted by the target's own host and evaluation runs under the
    target's item-host lock without a cross-host read order. A property
    named in a reference is the resolved object's answer to
    `virtual auto resolve_expression_source(std::string_view name) const
    -> Expression_source`: by default its own registered property of that
    name (`find_for_object` on its owner type); an object whose referable
    values are no registrations of its class hands out another object's
    property (the editor's texture graph group node, whose exposed
    parameters are per asset). `resolve_expressions()` retries the
    unresolved references of every expression on an object, for an owner
    that made a source reachable after the expressions were installed.
    tinyexpr binds each reference to a slot in a per-expression
    value array (variables `ref0`, `ref1`, ... substituted in parentheses
    for the braces); the compiled tree is kept for the life of the
    expression.
  - Push and pull. Each resolved source object keeps a dependent list of
    (target object, target property, source property), registered at
    resolution and removed when the expression is replaced or dropped,
    when the target is destroyed, or when the source is destroyed (which
    also turns the reference unresolved again). A change delivered on a
    source property (`deliver`, so batches collapse first) re-evaluates
    every dependent target and notifies it with the value before and
    after, through the target's own `notify` (batches, observers, D19
    callbacks and the editor hook all see an expression result exactly as
    a stored write). `invalidate_dependents(property)` is the public entry
    for a source whose storage changed outside `set_value`:
    `Node::handle_transform_update` calls it for `translation`, `rotation`
    and `scale`, so the transform tool, physics and animation drive
    expressions too; with no dependents it is one null check. A read of
    a driven property whose references are still unresolved retries the
    resolution first (pull), so a source that appears later, a loaded
    scene or a clone converge without a frame hook.
  - Cycles. `set_expression` rejects a direct self reference and walks the
    resolved expression graph from each reference back to the target,
    rejecting a formula that reaches it; a cycle closed later through lazy
    resolution is caught at evaluation by a per-expression re-entry
    guard, which reports `cycle` in the error and keeps the last value.
  - Undo (D11). `Property_set_operation` `before` / `after` are
    `std::optional<Local_state>`, so attaching, editing and removing a
    formula are undoable and undo of a value write restores the formula
    it replaced. `Property_set` (D17) and paste stay value bags: reading
    the local values of a driven property bakes its current result.
  - Rows (D12). A row whose first item is driven draws the formula text
    in place of the widget (commit on Enter or deactivation, one
    operation), a `=` label prefix, the error as a tooltip with a red
    frame, and `Source: expression` in the tooltip. The context menu
    has `Edit as expression` (starts from the current value in formula
    form) and `Remove expression` (bakes the current result as the local
    value); `Reset to default` clears both.
  - MCP and command (D13). `get_item_properties` reports `expression` (the
    text or `null`) and `expression_error`; `set_item_property` and
    `scene.set_property` accept `expression` instead of `value`.
  - Serialization stays with D14: formulas are session state until the
    property serialization work of section 6 lands.

- D23 Inherited flags (`visible`, `shadow_cast`, `lightmapped`).
  - `Item_flags::invisible_parent` is not visibility propagation: `Scene_root` sets it on the scene root
    node and the item tree skips that row and lists its children in its
    place; it stays as it is.
  - Properties. `Item_base` registers `visible` (default `true`) with
    owner type `Item_base::property_owner_type()`, the id every item class
    descends from (D27), so every item type lists it; `erhe::scene::Mesh`
    registers `shadow_cast` (default `false`) and `lightmapped` (default
    `false`), the two the renderers read on meshes only, so a mesh lists
    them and a node or a style holds `Mesh.shadow_cast` for the meshes
    below it (D30) instead of every item carrying a meaningless row. All
    three are inherits-flagged `bool` properties. The semantics are the D8 ones: the closest ancestor with a
    local value wins, as CSS `visibility` (a child under a hidden parent can
    be shown with a local `true`); WPF `IsVisible` (parent AND self) is not
    reproduced, because the coerced value of a local write is stored at
    write time (D7) and cannot follow a later parent change. None of the
    three carries an R15 editor flag: the draw lists read the derived bits
    (next point), so nothing in the editor hook is needed. `shadow_cast`
    and `lightmapped` carry `.ui.group = "Rendering"`; `visible` is
    ungrouped. All three keep `serialize`. Each property's changed
    callback mirrors the effective value into its `Item_flags::derived`
    bit (`Item_base::on_flag_property_changed`,
    `Mesh::on_render_flag_property_changed`); a copy rederives the bits
    from the copied entries (`Item_base::rederive_flag_bits`,
    `Mesh::rederive_render_flag_bits`).
  - Inheritance tree. Every inheriting item is a `Hierarchy`, so
    `Hierarchy::set_parent` is the one path that changes the inheritance
    parent: it captures the subtree's inheritance snapshot before the move
    and applies it after, so a mesh moved between nodes is notified of its
    new inherited visibility. The `selected` / `hovered_*` bits are
    mirrored by hand, as they are not properties.
  - Derived bits (R14). The three bits stay in the flag word as derived
    bits: the properties' shared changed callback writes the new effective
    value into the item's bit through a private `Item_base::
    set_derived_flag_bit`, which bumps the mutation serial and runs
    `handle_flag_bits_update` as `set_flag_bits` does. An inherited change
    reaches every descendant without a local value through D8, and a tree
    move through the snapshots, so the bit is always the effective value.
    Every reader is unchanged: `Item_filter` over the draw-list entry flag
    words, `is_visible()`, the shadow / lightmap / raytrace mask tests, the
    glTF exporter's flag list. `Item_base`'s constructor starts the word
    with `visible` set (the property default, no parent yet), and the copy
    constructor and assignment re-derive the three bits from the copied
    entries after `Dependency_object` is copied (a copy has no parent, so
    an inherited `false` does not survive the copy; the bit must agree).
  - Writers. `set_flag_bits` (and the `enable_` / `disable_` wrappers) with
    a derived bit in the mask is a programming error: it logs one error
    naming the bit and drops those bits from the mask. `set_visible` /
    `show` / `hide` write the `visible` property (local value), which is
    what the item tree and the tools need. Code that hides an item for a
    while restores the previous *local state* (`read_local_state` /
    `apply_local_state`), so an inherited value is not baked into a local
    one. Construction-site
    `enable_flag_bits(... | visible | ...)` masks dropped the `visible` bit:
    with the default `true` the item is visible, and a local `true` on a
    mesh would stop the node's hide from reaching it (the point of the
    change). A construction site that relied on the bit being absent to
    start hidden calls `hide()` explicitly. `shadow_cast` and `lightmapped`
    construction writes are `set_value(Mesh::shadow_cast_property, true)`
    (a local value, the per-mesh semantics; a group node's local
    value reaches only meshes without one).
  - Editor. The generic property rows (D12) draw the three checkboxes with
    source, reset and undo for free; the `Properties::item_flags` grid
    skips the derived bits. "Enable / Disable Lightmap (Recursive)" in the
    item context menu is one `Compound_operation` that sets the local
    value on the selected items and clears it on their descendants, so the
    subtree follows the ancestor afterward; `Item_set_flag_bits_operation`
    keeps serving `no_transform_update`. MCP `set_item_flags` rejects the
    three names with a message pointing at `set_item_property`;
    `get_item_properties` lists them.
  - Serialization (the first user of the D14 extras work). The
    `ERHE_node` extension carries `"properties"` (the node's) and
    `"mesh_properties"` (its mesh's) objects of local values, written with
    D16 `to_string` for every non-bridged, non-expression local value whose
    property has `serialize`, and read back through
    `parse_value` and `set_value` (a failed parse or an unknown name is
    logged and skipped). The same mechanism serves the `ERHE_light` and
    `ERHE_camera` `properties` objects (D14). The exporter does not list `visible`,
    `shadow_cast` and `lightmapped` in the `flags` arrays; the importer
    keeps reading them from old files (`visible` absent from a listed
    `flags` array sets local `false`; `shadow_cast` / `lightmapped` present
    set local `true` on a mesh) so existing scenes load as before.

- D24 Sealing (WPF `Freezable.Freeze`, reversible).
  - Before the change. `Item_flags::lock_edit` is the user's edit lock
    (toggled in the Properties window Locks row, MCP `lock_items` /
    `unlock_items`, persisted by name in glTF) and the prefab editing model
    seals an instance subtree with it (`seal_instance_subtree`, together
    with the two viewport locks, never unsealed: a refresh re-clones). It
    was honored only by hand-written checks: the Properties window disables
    its typed blocks and the name field, MCP `edit_material` refuses a
    locked material, delete skips locked items, and the transform and
    selection tools read the viewport locks. The generic property rows
    (D12), `Property_set_operation` (D11), MCP `set_item_property` and
    `scene.set_property` did not read it, so every registered property of a
    locked item, prefab interiors included, was editable through them; the
    seal at the write funnel closes that for every writer at once.
  - Library. `Dependency_object::seal()` / `unseal()` / `is_sealed()`.
    While sealed, the local layer is frozen: `set_value`,
    `set_current_value`, `clear_value`, `set_expression` and
    `apply_local_state` are rejected the way a read-only write is (D7: one
    logged error naming the property, nothing changes). Reads, inherited
    values and their notifications, coerce, observers and the evaluation
    of an expression already installed keep working: a sealed prefab
    interior still follows its instance root's `visible`, and a formula
    on a sealed object still tracks its sources; only authoring the local
    layer is closed. A property flagged
    `Property_flags::writable_when_sealed` is written even while sealed:
    it is the flag of the property that owns the seal
    (`Item_base::lock_edit_property`), so the lock is lifted through the
    same row, operation and MCP call that set it.
    `Dependency_object::is_write_sealed(property)` is the per-property
    form of the check for editors that disable a widget. `apply_local_state` and the untyped `set_value` /
    `clear_value` return `bool` so undo and MCP can report a rejected
    write instead of recording a no-op. A copy (D10) is not sealed (WPF
    `Clone` of a frozen object is unfrozen); `Item_base` re-derives the
    seal from its copied flags (next point). Unlike WPF, `unseal` exists
    because the editor's lock is a user toggle; the prefab code simply
    never calls it.
  - Item integration. The seal is the `lock_edit` flag: `Item_base::
    set_flag_bits` calls `seal()` / `unseal()` when the bit changes and
    the copy paths re-sync, so every existing writer of the flag (the
    Locks row, `lock_items`, `set_item_flags`, `seal_instance_subtree`,
    the scene builder's floor, glTF import) seals through the one path and
    `is_lock_edit()` and `is_sealed()` agree; the load of a file writes a
    sealed item through a `Sealed_write_scope` (`doc/erhe/item.md` "Locks of
    a loaded tree"). `set_name`, the flag word
    and the tags are not properties and keep their own checks.
  - Editor. The generic rows draw disabled for a sealed first item, queue
    nothing, and disable Reset to default, Edit as expression, Remove
    expression and Paste Properties (Copy stays); the row tooltip says
    `Sealed (lock_edit)`. `Property_set_operation` and
    `Property_set_apply_operation` log a warning when the write was
    rejected. MCP `set_item_property` and `scene.set_property` refuse a
    sealed item with a message naming `lock_edit` / `unlock_items`, and
    `get_item_properties` reports `sealed` on the item. The typed blocks'
    `edit_disabled` and the delete / transform / selection checks stay:
    they guard state that is not a property.

- D25 Style layer (WPF `Style` setters, `BaseValueSourceInternal.Style`).
  - Context. The graphics presets are a generated POD
    (`Graphics_preset_entry` inside `Graphics_settings`) that the Settings
    window edits in place, with no local-override concept to preserve; they
    stay as they are until `Graphics_settings` is an item (section 6). The
    layer is generic for every item type; its users are the content
    library's style items (`doc/editor/style_library.md`), which any item,
    node or folder can take.
  - Library. A style source is a `Dependency_object` whose LOCAL values
    are the style: `Dependency_object::set_style(std::shared_ptr<const
    Dependency_object>)` / `get_style()` install one source per object.
    `Property_style` (`erhe_property/property_style.hpp`) is the library's
    plain named source, filled from a `Property_set` (D17); the editor's
    style items are their own sources (`doc/editor/style_library.md` D2). R3 is
    coerced > local (a stored value or an expression) > style > inherited
    > default, with `Value_source::style`.
  - Style chain. A source is itself an object with a style, so the style
    layer of an object is the chain of the LOCAL values of its style, that
    style's style, and so on, nearest first: the first local value found on
    the chain is the style value. A value a style inherits from its own
    tree is not style - only what a style holds itself reaches its users -
    so the chain is a chain of local layers. `set_style` refuses (false,
    logged, nothing changes) a source whose chain reaches the object, the
    source being the object included, so a chain never cycles;
    `style_chain_reaches` is the same test for a picker leaving a candidate
    out. A local edit anywhere on the chain reaches every user that reads
    the chain past it, because the propagation forwards a style-sourced
    change to the source's own users the way it forwards a local one. A bridged property (D18) is
    always local and ignores a style entry (the node transform). A style entry for an inherits-flagged property is the
    object's effective value and so flows to descendants exactly as a
    local value would: the inheritance walk, the descendant notification
    and the tree-change snapshot treat "has a local value" as "has a local
    or style value". `set_style` notifies, through the normal path
    (batches, D19 callbacks, observers, descendants), every property in
    the union of the old and new source's local values whose effective
    value or source changes; local values are untouched and shadow the
    style (WPF `IsSetOnContainer`). A source keeps the list of its users
    (`set_style` registers, the copy of a user registers the copy, a
    user's destructor unregisters); when the source's local layer changes
    for a property, `notify` forwards the change to every user without a
    local value of it, with the user's old value taken from the old style
    value (or from the user's inherited / default value when the source
    held none) and its new value from the user's effective value, so an
    edited style is live. A sealed object (D24) rejects `set_style`. A
    copy (D10) carries the style pointer (it is authored state, WPF copies
    `StyleProperty`). `read_local_value`, `for_each_local_value` and
    `Property_set::read_local_values` stay local-only;
    `Material::operator==` also compares the style pointers.
  - Serialization. A style item and the style each material and library
    folder uses are saved by name (`doc/editor/style_library.md` D4); a source
    that is not an item is session state. The `properties` extras of D23
    stay local-only, and a material's own values export baked as before.
  - Editor. Every item has a `style` property, a bridged object reference
    over the source (`Item_base::style_property`, `doc/editor/style_library.md`
    D3) drawn as a row with the picker; `Style_set_operation` (item, style
    before, style after) is the undo step of the paste and MCP paths. The
    generic rows show `Source: style (<name>)` in the tooltip and the `*`
    prefix only for a local value; the context menu has `Paste Properties
    as Style` (the clipboard bag becomes a style item in the scene's
    Styles folder, named after the item it was copied from, and the style
    of every selected item, in one compound) and `Clear Style`. MCP:
    `set_item_style(item, source_item)` makes the style item from the
    source item's local values, `clear_item_style(item)`, and
    `get_item_properties` reports `style` (the name or `null`) on the
    item, the `style` row, and `style` as a property source.
  - Material library. `add_default_materials` creates one style item
    `Brushed metal` (roughness, metallic, BxDF model, circular brushed
    metal, anisotropy control) in the library's Styles folder and gives
    each metal only its base color as a local value plus that style, so
    the twelve materials share the traits and a material edited in the
    Properties window keeps its override when the style is swapped or
    cleared. `Material` has a name-only constructor that writes no local
    values; the `Material_create_info` constructor keeps writing every
    value field as a local value (a full snapshot, which would shadow a
    style).

- D26 Computed properties (WPF read-only dependency property whose value
  the owner provides; R6).
  - Context. `Property_key<T>` (D3) is the write permission for a
    stored read-only property, and nothing registers one: every read-only
    candidate (world transform, world bounds, child count) is
    derived state that its owner already keeps or can compute on demand
    (`Node_transforms::world_from_node`, `Mesh::get_aabb_world`,
    `Hierarchy::get_child_count`). Storing it through a key would keep a
    second copy in the entry store and cost a validate / store / notify
    write on every transform update of every node in a moving subtree (R14).
    `Property_key<T>` stays for a read-only property whose value is authored
    state with no other home; computed properties use a value provider.
  - Library. `Property_metadata::compute` (`Compute_callback =
    std::function<Property_value(const Dependency_object&)>`), registered
    through `Property<T>::register_computed(name, owner_type, compute,
    metadata)`, which sets `read_only`. A computed property reads
    `compute(*this)` on every `get_value` with `Value_source::computed`
    (`c_str` `computed`); it has no entry, so
    `has_local_value` is `false`, `read_local_value` is `nullopt`,
    `for_each_local_value` skips it, and with that `Property_set`, copy
    and paste, `operator==` of items, the glTF `properties` extras and a
    copy of the object (D10) never see it. The style layer, inheritance,
    validate and coerce do not apply: the provider's value is the effective
    value. Every write path (`set_value`, `set_current_value`,
    `clear_value`, `set_expression`, `apply_local_state`) is rejected by
    the read-only check (D7 style: one logged error,
    `false`, nothing changes). `default_value` stays the type's zero value
    and is not shown.
  - Push. The owner calls `invalidate_dependents(property)` where the
    provider's inputs change, exactly as bridged storage does (D22), so an
    expression reading a computed property re-evaluates on the change;
    with no dependents that is one null check. Changed callbacks and
    observers do not fire for a computed property: the store never holds
    its previous value, so `Property_changed_args` could not be filled. A
    consumer that needs to react to one reads it through an expression on a
    stored property of its own, or keeps polling its serial (the geometry
    graph `transform_from_node` of D21 stays a poll for this reason).
  - Writable. A computed property may carry a setter
    (`Property_metadata::compute_set`, `Compute_set_callback`) registered
    through the `register_computed` overload that also names the stored
    property the setter writes (`Property_metadata::compute_writes`); the
    property is then not read-only. `set_value` and `set_current_value`
    hand the value to the setter after the sealed check and validation
    and return `true`; the setter writes the stored property, which
    notifies as usual, and the computed property has no entry, no
    previous value and no notification of its own. `clear_value`,
    `set_expression` and `apply_local_state` with no value or an
    expression stay rejected (one logged error, `false`): there is no
    local layer. The value it presents is still the provider's
    (`Value_source::computed`), so a set through the setter is read back
    through the compute. The editor and the MCP server record an
    undoable edit of such a property as a `Property_set_operation` of the
    stored property (`make_computed_write_operation`,
    `Dependency_property_rows::recorded_property`): the value goes
    through the setter at once and the operation carries the stored
    property's local state before and after, so undo restores exactly
    that state; the row's tooltip names the property it writes
    (`Writes: intensity`) and `get_item_properties` reports it as
    `writes`. The context menu offers no expression entry for a computed
    property, writable or not. The Light flux slider (section 4.3) is the
    user: flux over intensity and the emission solid angle, its setter
    writing intensity.
  - Node. `world_translation` (vec3), `world_rotation` (quat) and
    `world_scale` (vec3) read the components of `world_from_node_transform()`
    (group `World Transform`, tooltips naming the world space; the bridged
    `translation`, `rotation` and `scale` sit in `Local Transform`);
    `child_count` (int)
    reads `get_child_count()`. `Node::handle_transform_update` invalidates
    the three world properties next to the three bridged ones: it runs on
    the node that was written and, through `Scene::update_node_transforms`
    and `Node::update_transform`, on every descendant whose world transform
    the pass recomputes, so a child's `world_translation` follows a parent
    move one propagation pass later, which is when the value itself
    changes. `Hierarchy::handle_add_child` / `handle_remove_child`
    invalidate `child_count`; the property is registered by `Hierarchy`
    with its own owner type, so `Node` and `Content_library_node`, the
    two classes deriving from it, both list it.
  - Mesh. `world_bounds_min` and `world_bounds_max` (vec3, group `World Transform`)
    read `get_aabb_world()`; a mesh whose box is invalid (no primitives)
    reports `0 0 0` for both. `Mesh::handle_transform_update` and
    the primitive mutation paths (`clear_primitives`, `add_primitive`,
    `set_primitives`, the primitive-data change notification) invalidate
    both. A skinned mesh's posed bounds move with its joints without any of
    these running; reading the property gives the current box, an
    expression on it follows only the pushes above.
  - Mesh_primitive (the D29 sub-object). `vertex_count`, `facet_count`,
    `edge_count` and `corner_count` (int, group `Geometry`) read the
    element counts of the render shape's authored geometry, 0 when the
    shape carries none (a triangle soup). Nothing invalidates them: a
    primitive swap replaces the sub-object's shape, and the rows read
    the provider each frame.
  - Skin. `skeleton` (string, the skeleton node's name or empty) and
    `joint_count` (int), group `Skin`.
  - Texture (`erhe::graphics::Texture`). `width`, `height` (int, level 0)
    and `pixelformat` (string, the `erhe::dataformat` name), group
    `Texture`.
  - Editor (D12). A computed row draws its widget disabled like any
    read-only row, with no `*` prefix (no local value), `Source: computed`
    in the tooltip, no `Default:` line, and the context menu's per-property
    entries (`Reset to default`, `Edit as expression`, `Remove expression`)
    disabled through the existing read-only test; the bag entries (copy,
    paste, style) act on the item and stay. MCP `get_item_properties` reports `source`
    `computed`, `local` `null` and `read_only` `true`; `set_item_property`
    refuses it as read-only. Expression references (D22) reach a
    computed property through `find_for_object` and `get_value` with no
    special case: `{cube/world_translation.y}` is a valid source.

- D27 Owner type id (WPF per-class `DependencyObjectType` keying). The
  registry key is a per-class `Owner_type` id (`erhe_property/owner_type.hpp`)
  with a parent link, not the `Item_type` bit mask: bits are shared by
  every graph node kind and carry no ancestor relation, so they can
  neither give a torus node and a sphere node different parameter sets nor
  resolve a metadata override unambiguously. Id 0 is the root that every
  `Dependency_object` belongs to; `allocate_owner_type(parent, name)`
  appends to the registry's id table. An object reports its id through
  `Dependency_object::get_property_owner_type()`. `Item<Base,
  Intermediate, Self>` allocates `Self`'s id under
  `Intermediate::property_owner_type()` in a function-local static, so
  every class in an `Item<>` chain has an id that follows its C++
  inheritance with no code of its own (`Mesh` -> `Gprim` -> ... ->
  `Item_base` -> root, `Node` -> `Hierarchy` -> `Item_base` -> root);
  `Item_base::property_owner_type()` is the id under the root that every
  item descends from. A class outside an `Item<>` chain (the geometry
  graph node kinds derive plainly from `Graph_editor_node`) keeps a
  `property_owner_type()` function-local static allocated under its base's
  id plus a `get_property_owner_type()` override; a runtime-defined kind
  allocates one id per kind under its class id (the texture graph
  descriptors, section 4.5). Lookup and listing walk the chain:
  `Property_registry::find(id, name)` is the exact registration,
  `find_for_object(id, name)` tries the object's id then each ancestor and
  the nearest registration wins (a derived-class registration shadows a
  base one by name), and `for_each_property_of_object(id)` lists the
  root's registrations first down to the object's own, each level in
  registration order, a shadowed name or a multiply-owned property
  (`add_owner`) once at its nearest level. Ids are run-local: nothing
  persists them, properties serialize by name everywhere (glTF extras,
  MCP, clipboard); the id's name serves logs only. A renamed property keeps
  its former name readable: `Property_registry::add_former_name(property,
  name)` (or `Property<T>::with_former_name(name)` chained onto the
  registration) makes `find()` of the former name on the property's owner
  type answer the property, so a qualified former name resolves in
  `find_for_object()` and older files and calls read; listings and
  `qualified_name()` give the current name only, so every write uses it. `Item_type` bits keep
  serving `Item_filter`, `is<T>`, the content library cache and the
  editor's type masks, and the library knows nothing of them.

- D28 Object references. `Object_reference` (the last `Property_value`
  alternative, `Property_type::object`) holds a strong
  `std::shared_ptr<Dependency_object>` compared by identity: the same
  lifetime the members it replaced had (a material keeps its textures
  alive, a mesh its materials), so a copy of the object (D10) shares the
  pointee and the store holds exactly what the member held. The library
  knows `Dependency_object`, not `Item_base` (D1).
  - Class restriction. The registration's validate (R4, value only)
    rejects a non-null pointee that is not of the owner's accepted class
    (`Member_value_traits<std::shared_ptr<U>>` supplies it for a
    member-backed registration, D18). For the editor, `Property_ui`
    carries `reference_item_types` (the `Item_type` mask the row accepts,
    opaque to the library) and `show_clear_button`.
  - Text form. `to_string` is the pointee's `get_reference_path()`, a
    `Dependency_object` virtual that is the inverse of
    `resolve_expression_object` (`Hierarchy`: the item's path,
    `doc/erhe/usd_compatibility_design.md` M1; `Item_base`: the item name; empty
    for a null reference), and the pointer an `Object_reference` stores comes
    from `get_shared_reference()` (`Item_base`: `shared_from_this`, null
    for an item no `shared_ptr` owns, which no reference can then hold).
    The library's context parse (D16) walks from the referencing object's
    `Item_host`; the editor resolves the text itself through
    `resolve_reference_by_name` (`scene/item_lookup`), the lookup in the
    scene `find_scene_root_for_item` finds for the item - its host, else
    the content library that lists it, else the asset manager's defining
    record - because an asset-typed item such as a material has no host.
    On glTF load the `properties` maps are applied before the items have
    a host and before the import's operations create the library items a
    reference may name, so `erhe::gltf` records such a value in
    `Gltf_data::unresolved_object_properties` instead of applying it, and
    the editor's `import_gltf_editor_state` appends one undoable operation
    per entry, after every item-creating operation, that resolves the text
    with `find_item_in_scene_by_reference` and sets the local value (a
    node-held `Node_physics.physics_material` survives a reload this way).
    Both forms resolve everywhere a stored reference is read: a text
    holding `/` is a path and every other text is a name, so a file
    written before paths existed keeps loading. A name is not unique,
    exactly as for D22 references; a path is, and MCP also disambiguates
    with `reference_id`.
  - Editor write funnel. `apply_item_property` applies an object value
    only when the referenced item belongs to the target's scene, or is a
    manager-owned asset (material, brush, animation) the asset manager
    reports cross-scene referenceable; a scene-hosted texture, graph
    texture or node never crosses scenes (the manager treats every item
    without a defining record as referenceable, which is meant for
    assets). A failing check logs a warning naming both items and
    applies nothing. `Property_set_operation` and
    `Property_set_apply_operation` adopt an `Asset_reference` usership
    for every managed asset in their before and after states at first
    execute (asset-manager plan R5.4) and report those items from
    `collect_item_references`.
  - Rows (D12). The row is `item_reference_imgui`: a drop target
    accepting an item whose type has a bit of `reference_item_types` (a
    base-type bit such as `texture_reference` included; a drag payload is
    named by the item's leaf class name) and that is shown in the UI, a
    drag source for a shown value, a picker over the
    target scene's items of that mask - the content library items, and
    the scene's prims for a node-typed reference
    (`collect_reference_candidates`, a caller-owned scratch cleared after
    the draw) - and a clear button when `show_clear_button` holds; it
    commits on selection like the enumeration combo. A string property with
    `reference_item_types` holds the name of an item: its row is the same
    picker and writes the name, and a name no candidate has stays, shown as
    unresolved.
  - Weak kind. `Weak_object_reference` (`Property_type::weak_object`,
    spelled `weak object` in text) holds a
    `std::weak_ptr<Dependency_object>` instead, for a reference whose
    target outlives it or is owned elsewhere (`Ik.pole_target`,
    section 4.19): reading it yields the locked target, and an expired
    target reads as an empty reference.
    Everything else of D28 is shared by the two kinds - the text form,
    the context parse, the row, the MCP get and set forms, the late glTF
    resolution, the editor write funnel - and generic code tells them
    apart with `is_object_reference_type(Property_type)`, reads either
    with `get_referenced_object(const Property_value&)` and builds the
    kind a property asks for with `make_object_reference(type, object)`.
    Two weak references are equal when they name the same control block
    (`owner_before` both ways), so an expired reference stays distinct
    from a null one. `Member_value_traits<std::weak_ptr<U>>` backs a
    `std::weak_ptr` member the way the strong traits back a
    `std::shared_ptr` one. Like the strong kind it is neither an
    expression source nor an expression target, and it carries no
    animatable value.
  - Everything else applies as to any type: inheritance, styles, coerce,
    computed and read-only, `Property_set` bags (a pasted bag shares the
    pointee), and `operator==` of items.

- D29 Property sub-objects. A `Dependency_object` an item owns by value
  that is not an item itself - a `Mesh_primitive` - is addressed as
  (item, index) through three `Item_base` virtuals with empty defaults:
  `get_property_sub_object_count()`, `get_property_sub_object(index)`
  (const and non-const) and `get_property_sub_object_label(index)`. The
  index is stable for the item's current list. `Property_set_operation`
  carries the optional index (D11), `Dependency_property_rows::
  add_sub_object_rows` draws a sub-object's registered properties with
  the same edit, undo and context-menu machinery (the bag entries - copy,
  paste, style - act on items and are not offered), MCP lists
  `sub_objects` and takes `sub_object` (D13), and a sub-object of a
  sealed item (D24) is as sealed as the item, checked in the editor
  funnel because the sub-object has no seal of its own. Section 4.9 is
  the user.
- D30 Secondary owner type. `Dependency_object::
  get_secondary_property_owner_type()` (default nullopt) names a second
  owner type whose properties the object may hold as local values for its
  inheritance descendants to read. A *secondary property* of an object
  (`Property_registry::is_secondary_property`) is a non-attached property
  registered on the secondary type, one of its ancestors or one of its
  descendants, not on the object's own owner chain, and neither bridged
  nor computed for the object (a bridge and a compute callback read the
  state of the registering class, which the object is not). For the
  same reason a holder never runs the registering class's
  `property_changed` callback for a secondary property (`deliver` skips
  it; the virtual hook and the observers still run) - the callback runs
  on the descendant of that class when the change propagates to it.
  `for_each_secondary_property` lists the secondary type's own chain
  first, then the own registrations of each descendant type in
  allocation order. It is addressed on the object by its qualified name
  (`Property_registry::find_for_object(object, name)` and
  `qualified_name(object, property)`, the object forms of D3's lookup and
  naming), so `Material.base_color` on a folder and `base_color` on a
  material name the same registration. The D12 rule lists a secondary
  property on the object when it holds an own value - local, or from
  its style (its `visible_when` belongs to the secondary type's objects
  and is never evaluated on the holder), Add Property offers every
  secondary property the rule does not list, "Remove Property" and the
  inline "x" clear a local one, MCP lists and writes it by the qualified
  name, and the glTF extras carry it under that name. Reading is D8
  unchanged: an `inherits` property of a descendant with no local value
  walks up to the holder. The users are the content-library folder
  (`doc/editor/content_library_folders.md` D8): a Materials folder holds
  `Material` values for the materials below it, which is why every
  `Material` value property of section 4.1 is registered `inherits`;
  and the scene node (section 4.2), whose secondary owner type is
  `Item_base` so that it holds the values of every other item class
  (`Light.color` on an empty node, `Mesh.shadow_cast` on a group) for the
  prims below it, which is why every `Light` property of
  section 4.3 is registered `inherits`. `Item_base` rather than a narrower
  type because those classes share no other base
  (`doc/erhe/usd_compatibility_design.md` C5). Section 6 records the registration-time check this makes
  wanted.
- D31 Per-object default. `Property_metadata::compute_default`, when
  bound, is the property's DEFAULT layer for an object: the value it
  returns for that object replaces `default_value` wherever the default
  layer is read (`Dependency_object::get_base_value`,
  `get_effective_value_below_style`, and the public
  `get_default_value(property)` that the Properties window tooltip, its
  "*" marker and the MCP `default` field ask). `default_value` stays the
  registration-time default, so the type check and the enumeration
  fallback are unchanged. Every layer above the default - inherited,
  style, expression, local - still wins, `Value_source::default_value` is
  what an object without one of those reports, and the object gets no
  entry, so an unauthored value is not a local value and is not
  serialized. A per-object default is below every inherited layer, so it
  never changes a descendant's effective value: when its inputs move, the
  owner reads the effective value and its source first and then calls the
  public `refresh_computed_default(property, old_value, old_source)` (the
  owner of an attached property calls it too: `Schematic.shown`),
  which notifies THIS object only (`notify_self`, the queue-or-deliver
  half of `notify` without the inheritance propagation). The user is
  `Item_base::purpose_property` (`doc/erhe/usd_compatibility_design.md` M3),
  whose default is derived from the item's editor-only flag bits and
  refreshed by `Item_base::set_flag_bits`.
  When the default is another property of the same object, the
  registration declares it instead of computing it:
  `Property_metadata::default_from` names the source property (registered
  first, same type, exclusive with `compute_default`), the default layer
  reads the source's effective value, and the registry lists the follower
  on the source (`Dependency_property::get_default_followers`). A delivered
  change of the source on an object then notifies each follower on that
  object whose value comes from its default, with the source's old and new
  values (coerced by the follower) - observers, `property_changed`,
  expression dependents and the Properties row follow without polling, and
  a follower holding any higher layer is not notified. The user is
  `Ik.rest_rotation`, whose default is `Rig.rest_rotation` (sections 4.19,
  4.28).

- D32 A local value is an authored value. `Value_source::local` means
  the value was authored - by a user edit, or by a file that carried an
  opinion for it - and `Value_source::default_value` means nothing
  authored it; the two states are the same distinction a USD layer draws
  between an authored opinion and a schema fallback
  (`doc/erhe/usd_compatibility_design.md` M4). An importer that fills an item
  field by field cannot say "the file left this alone", so every field it
  writes becomes a local value;
  `erhe::property::clear_default_valued_local_properties(object)` restores
  the distinction afterwards. It clears every stored local value that
  equals the object's own default layer (D31, `get_default_value`),
  skipping bridged (D18), computed (D26), attached (R7), read-only,
  write-sealed (D24), non-`serialize` and expression-driven (D22)
  properties, and it leaves a local value that shadows an inherited (R8),
  style (D25) or reference (D33) layer alone so no effective value moves. The pass is
  format independent: `parse_gltf` runs it over every parsed node, mesh,
  light, camera and material after the native glTF fields and before the
  `ERHE_*` extension pass whose `properties` maps carry the authored local
  set, and `erhe::usd`'s importer runs it at the end of its conversion
  (reading USD's own authored / fallback distinction instead is that
  plan's step I2). A whole-value snapshot applies the same rule at its
  source rather than relying on the pass: `Material::set_values` and
  `Material::set_data` clear the local value of a field equal to the
  default, because a snapshot cannot say "inherit".
  `Property_flags::native_gltf` marks the registrations whose value the
  glTF exporter writes through a native glTF field or a typed `ERHE_*`
  field whenever it differs from the default, so a property serializer
  writes no value entry of its own for them; the flag is data only, and
  `doc/erhe/property_inventory.md` owns the list of registrations that carry
  it. `Property_flags::item_flag` marks the bits of the item flags and
  `set_by_program` those the program sets on the items it makes, from which a
  USD save tells what it writes (`doc/erhe/usd.md` "Item flags").
- D33 Reference layer (a USD reference arc, `doc/erhe/usd_compatibility_design.md`
  X2).
  - Context. An instance of a template is the template's structure with
    per-item overrides, not a copy of its values: the values the template
    supplies sit in a layer of their own, below the instance's own local
    values, so a local value inside an instance is an override and
    clearing it exposes the template's value again. USD composes a
    reference arc weaker than inheritance, so the layer sits between style
    and inherited (R3).
  - Library. `Dependency_object::set_reference(std::shared_ptr<const
    Dependency_object>)` / `get_reference()` install one reference source -
    the counterpart - per object, with `Value_source::reference`. nullptr
    clears. `get_reference_user_count()` is the source's user count and
    `reference_chain_reaches` the chain test a picker asks.
  - What the layer reads. The reference layer of an object is the value
    its counterpart SUPPLIES ITSELF: the counterpart's base value when
    that value's source is local, expression, computed, style or
    (recursively) reference, and nothing when the counterpart would fall
    to its own inherited or default layer (`get_supplied_value`, the layer
    walk of `get_base_value` stopped before the inherited branch). A value
    the counterpart inherits from its own tree is not carried, because the
    instance's own tree provides inheritance: the instance mirrors the
    template's structure, and an override on an instance ancestor reaches
    the instance's descendants through the ordinary inherited walk, which
    a reference layer on every descendant would shadow. It is also what a
    USD reference arc composes: the target prim's opinions, not those of
    its ancestors.
  - Chain. A counterpart is itself an object with a reference, so what it
    supplies includes what its own reference supplies, nearest first;
    `set_reference` refuses (false, logged, nothing changes) a source
    whose reference chain reaches the object, the source being the object
    included, so a chain never cycles.
  - Inheritance and notification. A reference value of an inherits-flagged
    property is the object's effective value and flows to descendants
    exactly as a local value would: the inheritance walk, the descendant
    notification and the tree-change snapshot treat "has a local value" as
    "has a local, style or reference value" (`has_own_value`).
    `set_reference` notifies, through the normal path (batches, D19
    callbacks, observers, descendants), every property in the union of
    what the old and the new source supply whose effective value or source
    changes; local and style values are untouched and shadow the
    reference. A source keeps the list of its users (`set_reference`
    registers, the copy of a user registers the copy, a user's destructor
    unregisters); when a value it supplies changes, `notify` forwards the
    change to every user without a local or style value of that property,
    with the user's old value taken from the old supplied value (or from
    the user's own value below the reference layer when the source
    supplied none) and its new value from the user's effective value, so a
    template edit is live the way a style edit is (D25).
  - Local layer, copy and sealing. A bridged property (D18) is always
    local and ignores the reference layer. `read_local_value`,
    `for_each_local_value` and `Property_set::read_local_values` stay
    local-only, so an instance's overrides are exactly its local values.
    Default elision (D32) keeps a local value that shadows a reference
    value, as it keeps one shadowing an inherited or style value. A copy
    (D10) carries the reference pointer as it carries the style pointer. A
    sealed object (D24) rejects `set_reference`.
- D34 A list of scalars is one array property. The whole list is the
  value: an edit of one element is a set of the whole list, and the
  generic row of the Properties window draws one editor per element
  (`dependency_property_rows.cpp`; up to sixteen elements, a longer list
  and a selection whose lists disagree stay a read-only summary). Where
  the element count follows another property - the track count of a
  layout axis - it is a `coerce` callback (D7) on the array property, so
  the list is resized where the value is produced and the draw code
  mutates nothing. `Property_ui::array_size` says whether the count is
  the user's: `Array_size::fixed` (the default) draws element editors
  alone, `Array_size::editable` also draws a "-" per element and an
  "Add" button, each of which records one `Property_set_operation` of the
  whole list.
- D35 Array value types. `Property_type::float_array`
  (`std::vector<float>`), `int_array` (`std::vector<int>`) and
  `string_array` (`std::vector<std::string>`) carry a USD primvar and a
  list of names (a collision filter's systems). None of them is an
  expression target or source (`Expression::component_count` is zero).
  D16 text is the components space separated for the numeric pair, and
  for `string_array` a quoted, space-separated list - each element double
  quoted with `\"` and `\` escapes, so an element may hold spaces,
  quotes or be empty - with the empty list as the empty text. The USD
  types are `float[]`, `int[]` and `string[]`; a `string[]` custom
  attribute is read as the array it is rather than through the literal
  text, which would lose the quoting.

## 4. Implementation

Each subsection is the design of one owner's migration; the per-field
list of what each owner registers, with storage kinds, is
`doc/erhe/property_inventory.md`, updated together with these subsections.

### 4.1 Material

The following former `Material_data` fields are registered properties of
`Material` (owner type `Material::property_owner_type()`), with the previous initializers
as defaults: `base_color` (vec3), `opacity`, `roughness` (vec2), `metallic`,
`reflectance`, `emissive` (vec3), `ior`, `transmission`,
`normal_texture_scale`, `occlusion_texture_strength`, `double_sided` (bool),
`alpha_cutoff`, `use_circular_brushed_metal` (bool), `use_aniso_control`
(bool), and the enumerations `normalmap_encoding` (`Normalmap_encoding`),
`bxdf_model` (`Bxdf_model`), `blending_mode` (`Material_blending_mode`) and
`circular_brushed_metal_texgen_mode` (`Texgen_mode`), each with an
`Enum_info` table placed next to its existing `c_str` in
`erhe_primitive/enums.hpp` (D2a), with the tables defined next to the
`c_str` implementations in `primitive.cpp`. Validate callbacks reject
values outside [0, 1] for `opacity`, `metallic`, `transmission`,
`alpha_cutoff` and `occlusion_texture_strength`; `ior` has no validate so a
file value outside the UI slider range still loads. The same range as a coerce
callback clamps an animated value (D7, `doc/erhe/property_inventory.md`).

`double_sided`, `blending_mode` and `bxdf_model` register with
`affects_draw_list_partition`, `normalmap_encoding` and `bxdf_model` with
`affects_shader_variant`, so the D11 hook owns the rebuilds. Each migrated
field carries the `Property_ui` block of the hand-written row it replaced
(ranges, color presentation for `base_color` and `emissive`).

Every value property above is registered `inherits`, so a material with
no local value for it reads the closest content-library folder that
holds one (D30; a material's own values are local, set at construction
or by an edit, and "Reset to default" on the material is what lets a
folder value through). A save writes effective values into the glTF
material, so after a round trip every value is local again; the folder
keeps its own values in `ERHE_scene` `library_folders`.

`Material_data` keeps only `texture_samplers`, every field of which
mirrors a property (below). `Material` exposes typed
getters and setters for every migrated field (`get_base_color()`,
`set_base_color()`, ...) implemented on the property store, so call sites
(`Material_buffer` upload, shader variant derivation, glTF import/export, the
material preview, MCP tools, tests) use the accessor and nothing else
changed. `operator==(Material)` compares the remaining `Material_data`, the
property bags of D17 and the style pointers (D25).

The five texture slots are object properties (D28) in the entry store,
registered `inherits` like the value properties: `base_color_texture`,
`metallic_roughness_texture`, `normal_texture`, `occlusion_texture` and
`emissive_texture` (group `Textures`, `reference_item_types` texture |
graph texture, the PBR slots `visible_when` lit, validate
`Member_value_traits<Texture_slot>::validate` so only a
`Texture_reference` pointee is accepted), flagged `affects_shader_variant`
because a bound slot selects the texture-using variant and a normal
texture's two-component flag rides the texture. The slot transforms are
entry-store properties the same way: `<slot>_texture_texgen_mode`
(`Texgen_mode`, flagged `affects_shader_variant` because `Shader_key`
selects the texgen variant from it), `<slot>_texture_uv_rotation`
(`angle_degrees`), `<slot>_texture_uv_offset` and `<slot>_texture_uv_scale`
(vec2), each in the `<Slot> Texture` UI group and `visible_when` the slot
is bound (the PBR slots also lit). Each slot field of
`Material_data::texture_samplers` is a mirror of its property's effective
value - local, inherited from a content-library folder (D30) or the
default - kept current by `Material::on_property_changed`, so the
per-frame readers (`Material_buffer::gather_texture`, `Shader_key::derive`)
and the glTF export read the member with no variant access and see a
folder's texture like the material's own. The slot sampler is seven
entry-store properties the same way: `<slot>_texture_wrap_u`, `_wrap_v`
(`Sampler_address_mode`), `_min_filter`, `_mag_filter` (`Filter`),
`_mipmap_mode` (`Sampler_mipmap_mode`), `_max_anisotropy` (1..16) and
`_lod_bias` (developer-only), in the `<Slot> Sampler` group, `visible_when`
the slot is bound, mirrored into the slot's `Material_sampler_state`
(plain data whose defaults are those of `Sampler_create_info`). The
renderer resolves the GPU sampler from the state
(`Material_sampler_cache` in `Material_buffer`: one `Sampler` per
distinct state, created on first use, so equal states share one object
and the texture heap keys by it); the glTF export dedups its samplers by
state the same way, and the importer's `bind_material_textures` writes
the parsed glTF sampler into the slot with `set_slot_sampler`. No
`Sampler` object is ever stored on a material, so no writer needs a
device. `erhe::primitive` links `erhe::graphics` publicly for the sampler
enums the state names.
Writers of a live material use `set_base_color_texture()` and the other
setters, `set_slot_texture(slot, texture)` and `set_slot_sampler(slot,
state)` for a slot held by pointer (the glTF importer, the graph-texture
binders, `Rendertarget_mesh`), `set_value` on a slot property, or
`set_data(Material_data)` (what `Material_change_operation` applies:
every slot field through its property in one change batch). A
`Material_data` cannot say "inherit", so a slot field at its default - an
unbound texture, an identity transform, a default sampler field - clears
the local value and any other value becomes local; the constructor seeds
the store from `Material_create_info.data` by the same rule. The
Properties window draws every material row as a generic row.

### 4.2 Node

`Node` registers `translation` (vec3), `rotation` (quat) and `scale` (vec3)
with the identity defaults, flagged `affects_transform`, as bridged
properties (D18) over `Node_data::transforms.parent_from_node`: `get` reads
the `Trs_transform` component, `set` writes it and runs the same
`update_world_from_node` + `handle_transform_update` sequence as
`set_parent_from_node`, so every existing transform writer (transform tool,
physics writeback, animation, glTF import, MCP) is unchanged and every
property writer (Properties rows, `Property_set_operation`, MCP
`set_item_property`, `scene.set_property`) reaches the same state. The
transform's skew component stays internal. `world_from_node` stays a
derived cache; the world components are exposed as computed properties
(D26), not stored ones.

`Node` also registers the nine per-component transform channel locks
(`lock_translation_x` .. `lock_scale_z`, doc/plans/rigging/ik_settings.md
section 2) as bridged booleans over the `Item_flags::lock_*` bits, through
`Item_base::register_flag_bit_property` with `Node::property_owner_type()`
as the owner, so they list only for nodes, in the "Channel Locks" group.
The flag bits stay the storage: the Transform tool, numeric editing and IK
read them, and glTF carries them in `ERHE_node.flags` (the bridged
properties are skipped by the local-properties writer).

An `erhe::scene::Animation_channel` names the property it drives - a target
`erhe::Item_base` and a `Dependency_property` of it - so a clip animates any
registered property whose type a sampler can carry, and the three transform
components are the common case rather than the only one.
`Animation_sampler::apply` writes each sampled value through
`set_animated_value` (D5), so playback holds the pose in the animated layer
and the value the item authored stays readable as the base under it: a save
writes the base, an edit made while playing edits the base, and
`Animation_evaluator::clear` - what the editor's player calls when playback
stops - puts every target back on it.
`Xformable::authored_parent_from_node_transform()` is what the USD and glTF
writers read, and `Xformable::clear_animated_local_transform()` restores the
three components together. The rules the write paths follow are
`doc/erhe/scene.md` "Animation playback".

R14 holds by construction: an animated component write only stores, so a
playing node still updates its world transform and notifies once per frame,
as it did when playback wrote the `Trs_transform` directly.

`Node::get_secondary_property_owner_type()` is
`Item_base::property_owner_type()` (D30): a node holds the properties of
every item class by qualified name (`Light.color`, `Camera.fov_y`) for the
prims below it - directly on it and on its descendant nodes - to inherit,
and takes a style whose target is any of those classes
(`Item_base::style_applies`, `doc/editor/style_library.md` D3). `Mesh`'s
computed world bounds are left out by the D30 rule. The editor's `Style` item names the root type the same
way and so holds every class's values (`doc/editor/style_library.md` D2). `ERHE_node` carries the held values in its `properties`
map by qualified name and the node's style by name (`style`).

### 4.3 Light

Every `Light` public field except `layer_id` is a registered property
(owner type `Light::property_owner_type()`) stored in the entry store, the Material way
(section 4.1), every one `inherits` (a light without a local value reads
its node chain, section 4.2 / D30), with the previous initializers as
defaults: `light_type`
(`Light_type`, `Enum_info` table `c_light_type_enum_info` defined next to
`Light::c_type_strings` in `light.cpp`, labels Directional / Point / Spot;
named `light_type` with `get_light_type()` / `set_light_type()` because
`get_type()` is the `Item_base` type-bits accessor),
`color` (vec3, color presentation), `intensity` (float, logarithmic slider
0.01..20000, tooltip stating the KHR_lights_punctual units: lux for
directional, candela for point and spot), `temperature` (float, slider
0..12000, 0 = off), `range` (float, logarithmic slider 1..20000),
`inner_spot_angle` and `outer_spot_angle` (float, `angle_degrees`
presentation, 0..pi, `visible_when` the light is a spot light) and
`cast_shadow` (bool). `layer_id` stays a plain member: it is a resolver
output, not authored state. No property carries a validate callback:
`is_active()` already interprets non-positive range, intensity and spot
angles as "inactive", so a file that stores them must still load.

Every `Light` property registers with one shared `property_changed`
callback (D19) that calls the light-set re-resolve; `Light::notify_changed()`
is private and only called from that callback.

`Light` exposes `get_light_type()` ... `set_cast_shadow()` accessors on the
store (the same shape as Material's); every call site (glTF import / export,
scene builder, light buffer, shadow renderer, light set, lightmap baker,
light mesh, brush preview, MCP tools, debug visualizations, icon set, sky
renderer, example, tests) reads through them. The photometric helpers
(`get_solid_angle`, `get_luminous_flux`, `set_luminous_flux`,
`get_effective_color`, `is_active`, `casts_shadow`) read the store.
`Light(const Light&, for_clone)` copies only `layer_id`; the entries
copy through D10.

The derived rows are computed properties (D26): `flux` (float,
logarithmic slider 0.01..200000, label `Flux (lm)`, `visible_when` the
light is a point or spot light) reads `get_luminous_flux()` and is
writable, its setter `set_luminous_flux` writing `intensity`, which the
editor records for undo; `blackbody` (vec3, color presentation, read-only,
`visible_when` temperature is positive) reads `blackbody_color(temperature)`.
The shared changed callback invalidates both for expressions before it
re-resolves the light set, so `{flux}` in a formula follows an intensity
change. `Properties::light_properties` keeps only the zero-range warning
for point lights, a diagnostic; every other Light row comes from the
generic section.

### 4.4 Camera

`Camera` registers its `Projection` fields as entry-stored properties, the
Material way (section 4.1), every one `inherits` (a camera without a local
value reads its node chain, section 4.2 / D30, so an empty node or a style
holds `Camera.fov_y` for the cameras below it). `Camera::projection()`
returns a const `Projection` that mirrors the effective values:
`Camera::on_property_changed` refreshes the mirror on every change of a
`Camera` property, whatever its source, so the renderers, the shadow fit
and the XR views keep reading a plain struct. Writers use the setters
(`set_fov_y()` ... `set_infinite_z_far()`, `set_projection(const
Projection&)` for a whole projection); the XR per-frame projection update
calls `set_projection` and pays nothing while the values are unchanged
(the store early-outs on an equal value). The properties, all in the
`Projection` UI group:
`projection_type` (`Projection::Type`, table `c_projection_type_enum_info`
defined next to `Projection::c_type_strings` in `projection.cpp`),
`fov_x`, `fov_y`, `fov_left`, `fov_right`, `fov_up`, `fov_down`
(`angle_degrees`, each `visible_when` the current projection type uses it),
`ortho_left`, `ortho_width`, `ortho_bottom`, `ortho_height`,
`frustum_left`, `frustum_right`, `frustum_bottom`, `frustum_top`
(logarithmic sliders 0..1000, `visible_when` per type as the hand-written
rows switched), `perspective_z_near`, `perspective_z_far` (logarithmic
sliders 0..1000, `visible_when` the type is not orthographic),
`orthographic_z_near`, `orthographic_z_far` (plain signed rows,
`visible_when` the type is orthographic) and
`infinite_z_far` (bool, `visible_when` perspective types). The
`visible_when` callbacks read the mirror and are evaluated on `Camera`
objects only.

`exposure` and `shadow_range` (logarithmic sliders 0..800000 and 1..1000)
inherit the same way; `get_exposure()` / `set_exposure()` /
`get_shadow_range()` / `set_shadow_range()` read and write the store. The
clone constructor fills `m_projection` from the entries, which copy through
D10.
`ERHE_camera` keeps writing every projection field explicitly and the
`properties` map of local values; on load the map is the camera's
complete local set, the same rule as `ERHE_light`
(`doc/gltf_extensions/ERHE_camera.md`).

`Properties::camera_properties` is gone: every row it drew is a generic
row now.

### 4.5 Graph nodes (geometry and texture)

Every geometry graph node kind registers its parameters as properties
keyed on its own owner type id (D27) with `register_member` over its
existing members (D18), `editor::mark_node_dirty`
(`src/editor/graph_editor/graph_node_property_bridge.hpp`) as the
`after_set` hook and `Mesh_torus_node` as the recipe: a `property_owner_type()`
function-local static allocated under `Graph_editor_node`'s id, a
`get_property_owner_type()` override, one
static `Property<T>` member per parameter whose `Property_ui` carries the
canvas widget's ranges, and `flags = Property_flags::none` because the
graph asset's JSON (`write_parameters` / `read_parameters`) stays the
only serializer - the members are the storage, so evaluation (including
the off-main-thread shadow-clone snapshot) and serialization are
untouched by the migration. Enumeration parameters carry `Enum_info`
tables built from the canvas combo labels; per-mode rows use
`visible_when` (the Conway operator floats, the transform node's
rotation representations, the lattice cage bounds). A parameter whose
canvas edit has a side effect keeps it in a hand-written bridge `set`
(the lattice `auto_fit` cage freeze and `divisions` offset resample).

Hosting and reachability: graph nodes share their owning asset's
`Item_host` (the `Scene_root` that hosts the asset through the content
library; `Graph_asset::set_item_host` forwards it, the owning-setter
covers nodes added later, and `erase_node` clears it so a node held only
by the undo stack cannot dangle). A D22 expression on a node parameter
therefore resolves scene items as same-host sources under one item-host
lock - `{cube/world_translation.x}` on a torus radius re-bakes the mesh
when the cube moves, pushed through `Node::handle_transform_update`,
with no polling - and `find_item_in_scene` also walks the library's
graph assets and their nodes, so `Scene_root::find_hosted_item` and the
MCP property tools reach graph nodes by name or id.

Writers and undo: canvas `imgui()` widgets keep writing the members
directly plus `mark_dirty()`, and their undo stays the whole-node JSON
`Graph_parameter_operation` (one per edit gesture); the generic rows in
the Node Properties window, MCP `set_item_property` and expression
deliveries write through the bridge (one `Property_set_operation` per
edit, reset-to-default and formulas included). The two undo owners do
not interact: `Graph_editor_node::on_property_changed` refreshes the
committed JSON baseline when a parameter property changes outside a
canvas gesture, and `Graph_editor_node::mark_dirty` re-runs expressions
reading the node (`invalidate_dependents` behind a `has_dependents`
check; shadow clones never have dependents, so the worker path stays one
null check). That funnel skips an expression whose evaluation is in
progress, so a formula reading another parameter of its own node is no
cycle when its own write reaches the funnel. A canvas drag on an expression-driven parameter is
overwritten at the next delivery, the same way the gizmo behaves on a
driven translation (D22).

The canvas layout is five properties of `Graph_editor_node` itself, bridged
to its accessors and shown in the group "Node Layout" on every kind:
`canvas_position`, `node_size`, `pin_label_width`, `input_pin_edge` and `output_pin_edge`. They
carry no serialize flag either: the graph JSON holds them beside the
parameters, and a write does not mark the node dirty.

The Node Properties window draws the generic rows (D12) for every node: the
name and the other `Item_base` rows, the layout, and the parameters of a kind
that registers them; what cannot be a property - `Asset_reference`
pickers, the lattice control point editing - draws through the node's
`unregistered_parameters_imgui` override in an `Extra` row, and nodes
with no registered parameters (transform_from_node, passthrough, join,
unary-op, groups, brush source) keep the hand-rolled `Parameters` entry.

Texture graph: the parameters are per *descriptor*, not per C++ type
(`Texture_descriptor_node` holds a `Parameter_value` vector parallel to
its `erhe::texgen::Node_descriptor`), and the descriptors are
function-local statics built on first use, so registration cannot ride
C++ static initialization: `register_texture_graph_properties()`
(`src/editor/texture_graph/texture_graph_properties.cpp`), called once
from `run_editor()` while still single-threaded (the registry's write
window, D3 / R12), allocates one owner type id per descriptor under
`Texture_descriptor_node`'s id and registers
one property per float / color (vec4) / enum / bool / size parameter
plus the seed of a seeded descriptor, with `Enum_info` tables built from
the descriptor labels (pointer-stable process-lifetime storage) and
bridges reaching the node's `Parameter_value` by parameter index.
Gradient and curve parameters have no `Property_value` form and stay in
`imgui()`.

### 4.6 Usage

- Editor. The Properties window draws the generic rows for every selected
  item (D12): source and default in the tooltip, `*` prefix on a local
  value differing from the default, `=` prefix on a driven row, mixed
  multi-selection, and the context menu (Reset to default, Copy / Paste
  Properties, Paste Properties as Style, Clear Style, Edit as expression,
  Remove expression). Every edit is one undoable operation.
- MCP tools: `get_item_properties`, `set_item_property` (with `value` or
  `expression`), `set_item_style`, `clear_item_style`; `lock_items` /
  `unlock_items` toggle the seal; `set_item_flags` rejects the derived
  bits (`visible`, `shadow_cast`, `lightmapped`) with a hint to use
  `set_item_property`. Undo is verifiable through `undo` / `redo` and
  `get_undo_redo_stack`.
- Command scripts: `scene.set_property` (`config/editor/commands.json`,
  `doc/editor/command_script.md`) with `item`, `property` and `value` or
  `expression`, using the D16 string conversion (enumerations by label).
- Registering a new property: follow the D3 example; `Material`
  (section 4.1, stored, with member mirrors) and `Camera` (section 4.4,
  hand-written bridge) are the recipes. An enumeration needs its
  `Enum_info` table next to the `c_str`; a member that already exists is
  `register_member` (D18); a reference to another item is an
  `Object_reference` property (D28) with `reference_item_types` set.

### 4.7 Tests

- `src/erhe/property/test/` (gtest): registry and overrides (owner type
  chains included: listing order, shadowing, nearest-ancestor overrides,
  `add_owner` on the chain), every
  value type (the integer vectors included), validate, coerce, change
  notifications and batching, inheritance through a `Test_object` tree,
  observers, enumerations, string conversion, property sets, bridged
  storage, expressions (integer-vector targets and component sources
  included), sealing, styles, computed properties, object references and
  `register_member` (`test_object_reference.cpp`).
- `src/erhe/item/test/`: `test_properties.cpp` (inheritance through
  `Hierarchy`, reparent, clone), `test_item_visibility.cpp` (derived
  bits), `test_item_sealing.cpp` (`lock_edit` seal sync).
- `src/erhe/scene/test/`: `test_node_properties.cpp` (bridged transform),
  `test_prim_inheritance.cpp` (mesh inherits from its node),
  `test_light_properties.cpp`, `test_camera_properties.cpp`,
  `test_node_computed.cpp` (world properties, `child_count`, mesh bounds).
- `src/erhe/primitive/test/test_material_style.cpp` (the `Brushed metal`
  style), `test_material_textures.cpp` (the texture slot properties).
- `src/erhe/scene/test/test_mesh_primitive_material.cpp` (the primitive
  material property, the sub-object addressing, the owner stamp across
  copies).

### 4.8 Notes and gotchas

- Every binary that initializes `erhe::item` logging must call
  `erhe::property::initialize_logging()` first; the first library log
  call otherwise dereferences a null logger (bit the editor, the example
  and the test mains).
- `Material_preview::render_preview(command_buffer, texture, material)` generates the
  mipmap levels below the rendered one after the render; without that a
  thumbnail sampled at a fraction of its size reads uninitialized memory
  (was solid magenta on Metal).
- Behavior changes from the inherited `visible` default (D23): `grid_tool`
  "Add Grid" sets the visible bit explicitly, and `Quad_view` hides its
  rendertarget node explicitly at construction.
- The camera's glTF `properties` extras object repeats `exposure` /
  `shadow_range` next to the native `ERHE_camera` fields; both import to
  the same value.
- glTF export bakes a light's `temperature` into the exported color
  (KHR_lights_punctual has no temperature), so an export / import round
  trip matches on every light property except `temperature`.

### 4.9 Mesh primitives

`Mesh_primitive` derives from `Dependency_object` with its own owner type
(allocated under the root, named `Mesh_primitive`) and registers `material`
as an object property (D28) with `register_member` over its `material`
member (`reference_item_types` material, no clear button: a primitive keeps
a material). The registration's `after_set` calls the owning mesh's
`notify_primitive_material_changed()`, which is the `Scene_host::
on_mesh_material_changed` notification; `Mesh::set_primitive_material` writes
the property, so it stays the
one writer (draw list material set plan R4) and the generic rows, undo and
MCP reach the same funnel. Each primitive carries an owner link (mesh,
index) that `Mesh::stamp_primitive_owners()` writes after every change of
the primitive list - `add_primitive`, `set_primitives`, the clone
constructor and the move operations - so the link survives the vector
copies. The mesh addresses its primitives as property sub-objects (D29):
the count, `&m_primitives[index]`, and the primitive's name (`Primitive N`
when it has none) as the label; the Properties window's `Primitive N`
groups draw the sub-object rows.

Storage rule: `Mesh::m_primitives` is a `std::vector`, and a reallocation
copy-constructs the `Dependency_object` base, which keeps neither
observers nor expression dependents (D10). A `Mesh_primitive` therefore
registers member-backed properties only (no entries to lose) and nothing
subscribes an observer or an expression to a primitive; `get_primitives()`
is const, so no caller reaches `set_value` on a primitive except through
`Mesh`.

### 4.11 Grid and Brush_placement

`Grid` (the editor's grid, an item of its own owned by `Grid_tool`,
`doc/editor/grid.md`) registers its placement as entry-stored properties,
the Material way (section 4.1), every one `inherits` (a grid without a
local value reads its style, section 4.2 / D30, so a style holds
`Grid.rotation` for the grids using it): `plane_type`
(`Grid_plane_type`, `Enum_info` `c_grid_plane_type_enum_info` next to
`grid_plane_type_strings`), `frame_node` (a weak object reference, D28:
the node the Node plane follows, `visible_when` the plane is the Node
plane; per grid, so it does not inherit, and session state, so it carries
no serialize flag, section 4.23), `center` and `rotation` (degrees,
`visible_when` the plane is not the Node plane) and `intersect_enable`. The
private members the render and intersection paths read are a mirror of the
effective values: `Grid::on_property_changed` refreshes them on every change
of a `Grid` property, whatever its source, and re-derives the grid transform
after `plane_type`, `center`, `rotation` or `frame_node` (re-taking the
transform observer token on the frame node, `doc/editor/grid.md`). The
appearance and the snapping are not the grid's: they are the scene's
`Grid_config`. The
Grid window draws the name field by hand and everything else as generic
rows through its own `Property_editor` and `Dependency_property_rows`, so
a grid edit is a `Property_set_operation` with undo.

`editor::Brush_placement` (`src/editor/brushes/brush_placement.{hpp,cpp}`)
registers how a brush was placed as an attached value group of the placed
node itself (section 4.23), owner type
`Brush_placement`, holder type `erhe::scene::Node`, UI group
`Brush Placement`, qualified `Brush_placement.brush`, `.facet` and
`.corner`. Like `Ik`, `Layout` and `Draw_mode` it is a registration holder
with static members only, not a `Dependency_object`, so its owner type sits
directly under the root.

`Brush_placement.brush` is the group's KEY property: an object reference
(D28, `reference_item_types` the brush type bit, validated to null or a
`Brush`) whose default is the null reference, so a node is a brush placement
exactly while something names a brush on it. It is a strong reference, like
every other reference naming a content-library resource: the node's
reference is an ordinary resource usership and it dies with the node.
`.facet` and `.corner` are developer-only integers (-1 is `GEO::NO_INDEX`)
taking `attached_group_visible_when(Brush_placement.brush)` as their
`visible_when`, so the rows are listed on exactly the placed nodes. None of
the three inherits - a placement is the node's own seat - and none of them
carries `Property_flags::serialize` (section 4.23): they are session values, so both
exporters skip them through that flag alone and no file has a carrier to
keep in step. A clone carries them, which is what makes a duplicated
instance still a placement of its brush.

Readers go through `read_brush_placement(const erhe::scene::Node&) ->
std::optional<Brush_placement_data>`, a plain record of the effective
values; `carries_brush_placement(node)` is the key test,
`set_brush_placement(node, brush, facet, corner)` is what
`place_brush_in_scene()` and `Scene_builder` write it with (a local value
only where an argument differs from the property default), and
`set_brush_placement_corner()` is the brush tool's rotate step.
`Properties::brush_placement_properties` keeps the brush's polygon
count diagnostics, drawn on the placed node; MCP `get_node_details`
reports the record as the node's own `brush_placement` section.

### 4.12 Physics_material

`Physics_material` (`erhe::physics`, the KHR_physics_rigid_bodies material
item; the content library's Physics Materials category holds them, with
the Scene Hierarchy's "Create" > Physics Material on any prim, the Operations window and the
MCP `create_physics_material` making new ones and the "Default" item
`add_default_physics_materials` adds to every scene) describes how a kind
of matter behaves and registers its nine fields as entry-stored,
inheriting properties (owner type
`Physics_material::property_owner_type()`, so a folder or a style holds
them, D30) with the `c_default_*` constants of
`erhe_physics/physics_material.hpp` (also what a body without a material
behaves like) as the property defaults. The `KHR_physics_rigid_bodies`
fields: `static_friction` and `dynamic_friction` (0.6, validated
non-negative; the extension and the physics sense set no upper bound, so
a file value above the 0..1 slider still loads), `restitution` (0,
validated to [0, 1]) and the enumerations `friction_combine` and
`restitution_combine` (`Combine_mode`, `Enum_info` table
`c_combine_mode_enum_info` next to the enumeration in
`erhe_physics/physics_material.hpp`, defined in `physics_material.cpp`).
The erhe fields, which the KHR material has no carrier for and which
ride `ERHE_scene` `physics_materials` as the material's local values:
`linear_damping` and `angular_damping` (0.05, validated to [0, 1]),
`wind_receptivity` (0 kg/s, validated non-negative; the scene wind reads
it each fixed step) and `density` (1, validated positive; the mass of a
body without an explicit mass is its shape mass scaled by it).
The typed accessors (`get_static_friction()`, `set_static_friction()`, ...)
read and write the store, and every reader - the Jolt body snapshot, the
glTF physics import and export, the MCP physics tools, the scene wind,
the default library material - uses them.

The material is the only carrier of these scalars: neither `Node_physics`
nor `IRigid_body_create_info` holds one of its own (section 4.26; the
body keeps its own mass, and a brush-placed body's mass is explicit). The
consequence of an edit stays backend-neutral. A backend may snapshot the
material per body at `IRigid_body::set_physics_material()` (Jolt does,
so its contact listener reads the values without locks; the same call
applies the damping to the body's motion properties and, while the body
has no explicit mass, re-derives the mass from the density), and the
material does not know the bodies that reference it, so the holder of
the reference pushes it again: the editor's `Node_physics` subscribes an
any-property observer (D21) to its material whenever its
`physics_material` property is set (and in its constructors, which copy
the create info), with `reapply_physics_material()` as the callback; the
token lives in the scene's node physics system, so the callback never
outlives the body, and a material edit from any writer - Properties row, `Property_set_operation`,
MCP `edit_physics_material` or `set_item_property`, glTF import - reaches
every live body through the `IRigid_body` interface. The Properties
window draws the material as generic rows only.

### 4.13 Layout (attached to Node)

`erhe::scene::Layout` (`src/erhe/scene/erhe_scene/layout.{hpp,cpp}`) registers
a layout as an attached value group of the node itself (section 4.23),
owner type
`Layout::property_owner_type()`, holder type `erhe::scene::Node`, UI group
`Layout`, qualified `Layout.type` .. `Layout.grid_track_extent_z`. Like `Ik`
and `Draw_mode` it is a registration holder with static members only, not a
`Dependency_object`, so its owner type sits directly under the root.

`Layout.type` (`Layout_type`, `Enum_info` `c_layout_type_enum_info` next to
the enumeration in `erhe_scene/layout.hpp`) is the group's KEY property, with
the new enumerator `none` as its default and `inherits = false`: the node
arranges its children exactly while its effective type is `stack`, `grid` or
`flow`, and a child of a layout node does not become one. Every other
container value - `volume_min` and `volume_max`, `primary`, `secondary` and
`tertiary` (`Axis_direction`, `Enum_info` `c_axis_direction_enum_info`, signed
axis labels `+X` .. `-Z`), `gap` (0..10000 per component), `grid_track_count`
(1..1000, validated to at least 1 per axis) and the three per-axis track
extent lists `grid_track_extent_x`, `grid_track_extent_y` and
`grid_track_extent_z` (`float_array`, 0..10000 per element) - takes
`attached_group_visible_when(Layout.type)` as its `visible_when`, the grid
rows with "the node's type is grid" ANDed in, and every one of them
`inherits`: a node without a local value reads its node chain (section 4.2 /
D30), so an empty ancestor node or a Style holds `Layout.gap` for the layout
nodes below it. Every container value's `property_changed` is
`erhe::scene::node_system_property_changed`, which is what reaches the scene's
`Layout_system` (`doc/erhe/scene.md` "Node systems").

Readers go through `read_layout(const erhe::scene::Node&) ->
std::optional<Layout_data>`, a plain record of the effective container values;
`carries_layout(node)` is the key test and `get_layout_volume(node, out)` reads
the declared volume alone without copying the track extent lists.
`Layout_system` keeps one record per layout node and refreshes it on every
change, so the per-frame solve reads a record and allocates nothing. The values
ride the node's `ERHE_node` `properties` map (D14) by their qualified names, so
glTF carries a layout with no extension of its own; USD carries them as
`erhe:Layout:<name>` custom attributes through the generic path.

An extent list holds one absolute track size per track of its axis, and an
empty list means uniform tracks. The element count is the axis's own
`grid_track_count`, which is another value of the group, so it is a `coerce`
callback (D7): a non-empty list is sized to the track count (cut, or padded
with zero-size tracks) where the value is produced, and `grid_track_count`'s
own `property_changed` re-runs `coerce_value` on the three lists when the
count changes, so a stored coerced list follows it. A holder that is not a
layout node - a plain node or a Style holding `Layout.grid_track_extent_x` for
the layout nodes below it - has no track count of its own to size against, so
the coerce leaves its value as authored and the layout node reading it coerces
its own copy.

The Properties window has no hand-written layout rows. The generic array row
draws the list (one drag field per element, D34), and a `Property_row_action`
registered by `Properties` below each of the three rows is the "Custom track
sizes on / off" toggle: on an empty list it seeds one equal size per track from
the node's layout volume along that axis, on a non-empty one it sets the empty
list, and either way it records the `Property_set_operation` the generic row
and MCP `set_item_property` record.

Tests: `src/erhe/scene/test/test_layout_properties.cpp` and
`test_layout_system.cpp`.

### 4.14 Layout per-child hints (attached properties)

`Layout` registers the per-child hints as attached properties (R7, D3,
the first attached-property user; WPF `Grid.Row`): `align_x`, `align_y`,
`align_z` (`Layout_alignment`, `Enum_info` `c_layout_alignment_enum_info`
in `erhe_scene/layout.hpp`), `margin_min`, `margin_max`, `grid_cell_auto`,
`grid_cell` (validated non-negative) and `grid_span` (validated to at
least 1 per axis), UI group `Layout Item`, qualified `Layout.align_x` ..
`Layout.grid_span`, holder type `Node`. The value is set on the child
`Node`; `Node` knows nothing about layouts, and the layout solve
(`Layout_system`) reads each direct child's values (a child without local
values gets the defaults). Each hint's `visible_when` is "the object is a Node
whose parent node is a layout node" (section 4.13), the grid hints
additionally "that layout is a grid" and `grid_cell` "and `grid_cell_auto` is
off", so the D12 rule lists the rows on exactly the children a layout
arranges. There is no per-child class or hand-written row; a hint rides the child node's `ERHE_node` properties map
(D14) by its qualified name.

### 4.15 Rendertarget_mesh

`Rendertarget_mesh` (the editor's mesh that carries a render target
texture as its material) has its own owner type under `Mesh`'s (D27,
`Rendertarget_mesh::property_owner_type()`) and registers its size as
read-only computed properties (D26, group `Rendertarget`, not
serialized): `width` and `height` (the texture size in pixels; the mesh
is that over the pixels per meter, in meters) and `pixels_per_meter`
(set at creation). The size is
authored through `resize_rendertarget`, which needs a device, a command
buffer and the mesh memory, so it is not a property setter;
`resize_rendertarget` invalidates the two size properties for
expressions. The Properties window draws them as generic rows; it has no
hand-written rendertarget rows.

### 4.16 Animation

`Animation` (`erhe::scene`) registers editable `start_time` and `end_time`
playback bounds in seconds (group Animation). A new animation runs from zero
to ten seconds. An unset bound extends that default interval to an opposing
authored bound when needed. Key edits leave both playback bounds in place. See `doc/erhe/scene.md` "Animation playback".

`first_time`, `last_time`, `sampler_count` and `channel_count` are read-only
computed properties (D26). `Animation::notify_keyframes_changed()`
invalidates expressions that depend on the range or counts when the public
samplers and channels change. The Properties window draws the rows and
offers Open in Animation Window.

### 4.17 Joint

`editor::Joint` (the joint prim, section 4.26's sibling)
registers `body_0`, `body_1`, `joint_settings` and `enable_collision` (UI
group `Joint`). `body_0` and `body_1` name the joint's two FRAME nodes as
weak object references (D28, `reference_item_types` the xformable bit,
validated to null or a `Node`): a joint keeps no strong reference to a prim
of the scene, so a joint naming a node of its own subtree forms no cycle a
scene close cannot break. They are per instance and do not inherit - the two
nodes are what makes this joint this joint. `joint_settings` (an object
reference to a shared `Physics_joint_settings`, a content-library item) and
`enable_collision` (bool) are entry-stored and inherit (D30), so a scope or a
style holds them for the joints below it. The placing constructor writes
local values only where an argument differs from the property default.
`Joint::on_property_changed` hands a change of one of the four to the scene's
`Joint_system`, which rebuilds the constraint; the properties the joint
inherits from `Item_base` (name, visible, ...) do not rebuild, because a
rebuild re-captures the joint frames from the current poses and settles both
bodies, so renaming a joint or hiding it would otherwise stop a swinging body
dead. The `KHR_physics_rigid_bodies` joint carrier and the UsdPhysics joint
prim keep writing the effective values and reading them back as local ones
(neither carries a `properties` map). `Properties::joint_properties` keeps the
"Connect to Selected Node" and "Rebuild Joint" actions and the constraint
state diagnostic; the generic section draws the four rows. "Rebuild Joint" is
an action, not state: it re-captures the joint frames after the user has moved
the frame nodes, which no property change announces. An edit of the shared
settings item needs no such press, the observer of section 4.22 rebuilding on
its own.

### 4.18 Migration recipe

How a remaining member-backed registration or hand-written row becomes
an entry-store property, the verification it passes, and the traps
already hit. `doc/erhe/property_inventory.md` owns the per-field status and
is updated in the same commit as every registration change.

#### Recipe for a bridged owner

The Light (section 4.3), Camera (section 4.4), Node_physics (section
4.26) and Layout (section 4.13) migrations are the template; a
member-backed (bridged, D18) registration is always local, so no node,
folder or style can hold it and no descendant inherits it, and moving it
to the entry store is what makes it holdable. A property that models "this body
instance" belongs to the node; one that models "what kind of matter
this is" belongs to the shared material (Node_physics kept the KHR motion
fields and its role, the physics material took damping, wind receptivity
and density) - settle that split before registering anything.

- Register every field with `register_property` in the entry store,
  `.inherits = true`, the previous initializer as `.default_value`. An
  enumeration passes its `Enum_info` table.
- Keep the engineered struct the readers use (the rigid body create info,
  the `Projection`) as a MIRROR of the effective values: override
  `on_property_changed` (the virtual hook), test the property's owner
  type against the class's own with `is_owner_type_or_descendant`, and
  refresh the mirror from `get_value`. The hook runs for every source of
  a change - local, style, inherited - so a value held by the node above
  reaches the struct.
- Route every writer through setters (`set_x()` per field, plus a whole
  struct setter where writers set several at once). The non-const
  accessor to the struct goes away; `grep -rn "->struct()"` finds the
  writers. A per-frame writer (the XR camera) calls the setter and pays
  nothing while the value is unchanged: the store early-outs.
- Keep the consequence a change has (recreate the body, set the body's
  damping) in that same hook, which is where a member registration's
  `after_set` would have run it.
- `visible_when` callbacks may keep casting to the class: the D12
  listing rule never evaluates them on a holder (a holder lists a
  secondary property by its own value, D30).
- A `property_changed` METADATA callback (as opposed to the virtual hook)
  also casts to the class; `deliver` skips it on a holder. Prefer the
  virtual hook.
- Object references (D28) stay `Property<Object_reference>`; a holder
  resolves the reference by identity, and the picker's candidate list
  comes from `collect_reference_candidates`. On glTF load a reference in
  an `ERHE_node` / `ERHE_light` / `ERHE_camera` `properties` map resolves
  late through `Gltf_data::unresolved_object_properties` (D28); an owner
  with a native KHR carrier for the reference (Node_physics: the
  collider's material and filter) keeps the identity the constructor got
  and lets its own map decide only whether the value stays local.
- A constructor that takes an engineered struct (a create info) writes a
  local value only for the fields that differ from the property defaults,
  so a default-constructed instance stays open to a holder.
- A value that is "unset" in the engineered struct (an optional mass)
  maps to source `default`: test `get_value_source` in the hook instead
  of adding an "is set" property.
- glTF: the owner's extension keeps writing its explicit fields and the
  `properties` map of local values; on load the map is the item's
  complete local set (`clear_local_properties_not_listed`, the rule
  `ERHE_light` and `ERHE_camera` follow), so a value inherited from the
  node survives a reload. A post-load pass that "widens" or "adjusts" a
  value (the scene-open content fit) writes a LOCAL value only
  (`has_local_value`), never one that comes from a node or a style: the
  editor-state operations that assign styles run after such passes.
- Update `doc/erhe/property_inventory.md` (storage kind `entry`, `inherits`)
  and the owner's subsection in `doc/erhe/property_system.md` in the same
  commit. Add a test where the owner has a test directory
  (`src/erhe/scene/test/test_camera_properties.cpp` is the shape:
  defaults, setter to mirror, untyped access with enum labels, node-held
  value inherited into the mirror, clone).

#### Recipe for a hand-written row

The Material recipe of section 4.1 for a stored value; for a derived
value a writable computed property (D26, the Light flux slider of
section 4.3 is the shape): `register_computed` with the provider, a
setter that writes the stored property, and that property, so the
generic row edits it and undo records the stored property's change.
Delete the hand-written row in the same commit; the generic section
draws it.

#### Verification

Headless, from the repo root, the loop of `erhe-headless-verify`, for
every migration:

1. `cmake --build build_vs2026_vulkan --target editor --config Debug`,
   launch with `ERHE_AI_DRIVER=1`, wait for `Main loop: completed frame 12`
   in `logs/log.txt`.
2. Over `scripts/mcp_call.py` (or a small `urllib` script; `scene_name`
   is required by the node tools, item ids reshuffle per launch):
   `get_addable_item_properties` on an empty node lists `<Owner>.<name>`
   for every migrated field; `set_item_property` of one on the node and
   `null` on the prim below makes that prim read it with
   source `inherited`; `create_style` plus `set_item_property` of
   `<Owner>.<name>` on the style and the style on the node reads
   `inherited` on the prim too; the engineered struct reflects it
   (`get_node_details` / the owner's query tool); `save_scene`,
   `open_scene`: sources are still `inherited`; `close_scene` and
   `scene-close check: all N released` in the log.
3. `./scripts/build_ninja_win_vulkan.bat editor` links the windowed
   editor; the owner's gtest suite passes (`build_tests`, serially).
4. Hand off for the user's interactive check; do not keep headless
   testing after that.

#### Traps already hit

- A computed property of a descendant class (Mesh world bounds) listed as
  secondary on a node ran its compute on the node: the D30 rule excludes
  computed and bridged properties for that reason. Do not weaken it.
- `for_each_local_value` needs its bridged list sorted by index; the
  registration order across translation units is not the chain order.
- `find_scene("")` in the MCP server does not default to the first scene
  even where a tool's schema says so; default explicitly.
- MCP `edit_physics_body` is not undoable: an `undo` after it pops the
  previous operation.
- The Visual Studio MCP server may refuse connections; the crash fallback
  is the headless editor launched with stderr redirected to a file (the
  crash handler prints a symbolized backtrace there).

### 4.19 Ik (attached to Node)

`editor::Ik` (`src/editor/scene/ik_properties.{hpp,cpp}`) registers the
per-bone IK values as attached properties (R7, D3), owner type `Ik`, holder
type `erhe::scene::Node`, UI group `IK`, qualified `Ik.lock_x` ..
`Ik.pole_angle`: `lock_x`, `lock_y`, `lock_z`, `limit_x`, `limit_y`,
`limit_z` (bool), `limit_min` and `limit_max` (vec3 radians,
`angle_degrees` presentation, coerced per component to [-pi, 0] and
[0, pi]), `stiffness` (vec3, coerced to [0, 0.99]; read by the
constrained IK solve), `rest_rotation` (quat),
`pole_target` and `pole_angle` (float radians, `angle_degrees`
presentation over a -180 to +180 drag range and no coercion, because the
swivel angle is periodic). `Ik` is a registration holder with static
members only, not a `Dependency_object`, so its owner type sits directly
under the root and serves only to qualify the names; `erhe::scene` names
nothing of IK.

Every one of them is registered with `inherits = false`: a bone's limits
are its own, and a limit set shared by several bones is a Style holding the
`Ik.*` values, which D30 makes possible on any item. Each carries the same
`visible_when` - "the object is a Node carrying `Item_flags::bone`" - so
the D12 listing rule offers the rows on bones, and a node that holds a
local value still lists it. There is no class of its own and no `can_add`
gate.

`pole_target` is the weak reference kind (D28,
`reference_item_types = erhe::Item_type::xformable`), so a pole is a
reference and never an ownership edge: it accepts any node, a node of a
closed scene simply stops locking, and `Ik_drag::begin` decides
admissibility once per drag (`doc/plans/rigging/pole_target.md` R8).
`rest_rotation` has a per-object default (D31): the effective value of the
bone's `Rig.rest_rotation` (section 4.28), declared as its `default_from`,
so the limits frame and the rest pose are one thing - the bind-pose local
rotation unless a rest is authored, identity when no skin lists the node - and
a change of `Rig.rest_rotation` notifies `Ik.rest_rotation` where it follows
its default. The value is correct without any creation-time capture, and a
local value overrides it.

Readers go through `read_ik_settings(const erhe::scene::Node&) ->
Ik_settings_data`, a plain record of one node's effective values that the
IK drag's `resolve_ik_constraint()` fills once per chain joint, and through
`get_ik_pole_target` / `set_ik_pole_target` for the reference, which the
record does not hold. `has_local_ik_value` answers "does this node hold
any local `Ik.*` value".

The generic section draws every row.
A `Property_row_action` registered by `Properties` on
`Ik.rest_rotation` (`Dependency_property_rows::add_row_action`: a button
row drawn directly below a property's row, listed exactly when that row is
and disabled while it is write-sealed) adds the single "Set rest from
current pose" action, which records a `Property_set_operation` of
`Ik.rest_rotation` - the operation the generic rows and MCP
`set_item_property` record. The values ride the node's `ERHE_node`
`properties` map by their qualified names (D14), and the pole reference
rides `property_node_refs` beside it
(`doc/gltf_extensions/ERHE_node.md`). Tests:
`src/editor/transform/test/test_ik_properties.cpp` (target
`editor_ik_solver_tests`, which compiles `ik_properties.cpp` and links
`erhe::scene`).

### 4.20 Scene

`erhe::scene::Scene::ambient_light_property` (`ambient_light`, vec3, `color`
presentation, default `(0, 0, 0)`) is the scene-wide ambient color the
forward renderer, the DDGI sky radiance and the ray trace renderer take as
their ambient term. It is registered with `inherits = false`: a scene has no
holder above it, and a Style holds the value for a shared lighting preset
(D30).

`Scene` keeps a private `glm::vec3 m_ambient_light` as the MIRROR of the
effective value, refreshed in the `on_property_changed` hook (the bridged-owner
recipe of section 4.18), so every source of a change - a local value, a style,
an expression - reaches it. The per-frame readers call `get_ambient_light()`
and never the store; `set_ambient_light()` is the one writer entry point and
writes the local value. Writers are the scene-open paths of both file formats,
the brush preview's own scene, MCP `set_scene_settings` (which records a
`Property_set_operation`, so it is undoable like `set_item_property`) and the
`scene.add_lights` command script step, which records the same operation in its
compound. The generic section of the Properties window draws the row;
`Properties::scene_properties` keeps only the scene's setting groups
(`doc/editor/properties_window.md` R5).

The file forms keep the field they had: `ERHE_scene.ambient_light` and the USD
`erhe:scene` block write four numbers with the fourth `0` and read the first
three, which the load makes the scene item's local value. Both blocks also
carry the scene item's `properties` map and its `style`, the same two members
`ERHE_node` carries: the map is the item's complete local set (the rule of
section 4.18), so a value the `ambient_light` field made local that the map
does not name is cleared again and a style-held ambient color is still
style-held after a reload. The map is written even when empty, which is what
tells the load that the file carries it; a file without it leaves
`ambient_light` local. The `style` name is resolved once the file's style
items exist - after the glTF import operations run, and after the USD class
prims have become Style items of the scene.
Test: `src/erhe/scene/test/test_scene_properties.cpp` (default, setter
to mirror, untyped access, style-held value reaching the mirror). `Scene` has
no clone case: its copy constructor is `ERHE_FATAL`, a scene is never copied.

### 4.21 Collision_filter

`erhe::physics::Collision_filter` (the KHR_physics_rigid_bodies
`collisionFilters` entry and the USD `PhysicsCollisionGroup` prim; the
content library's Collision Filters category holds them) registers its three
system name lists as entry-stored `string_array` properties (D35), owner type
`Collision_filter::property_owner_type()`, UI group `Collision Filter`:
`collision_systems` (the systems this filter's body belongs to),
`collide_with_systems` (non-empty = allowlist) and
`not_collide_with_systems` (the denylist used while the allowlist is empty).
All three carry `Array_size::editable` (D34), so the generic array row draws a
text field, a "-" button per element and an "Add" button, and every completed
action is one `Property_set_operation` of the whole list. A filter states the
systems of its own body, so none of the three inherits: an empty list is what
the allowlist / denylist rule above is written against, and a value from a
folder or a style would change that rule silently.

`Collision_filter` keeps the three `std::vector<std::string>` members as
MIRRORS of the effective values, refreshed in `on_property_changed` (the
bridged-owner recipe of section 4.18); `get_collision_systems()` and the two
other getters read the mirror, the setters write the store, and the backends
(the Jolt and Box3D collision filter tables, the glTF and USD physics export)
read the getters. The consequence of an edit reaches the live simulation the
way a physics material's does (section 4.12): the editor's `Node_physics`
subscribes an any-property observer (D21) to its filter whenever its
`collision_filter` property is set and in its constructors, with
`reapply_collision_filter()` as the callback, so the backend recompiles the
filter snapshot after an edit from any writer - the generic row,
`Property_set_operation`, MCP `edit_collision_filter` or `set_item_property`,
a file load. No scan of the open scenes and no hand-written row remain.

Both file formats carry the three lists in their own entry, so the
registrations are flagged `Property_flags::native_gltf` (D32): the
`KHR_physics_rigid_bodies` `collisionFilters` entry holds them and the USD
writer spells them as the `erhe:Collision_filter:*` attributes of the
`PhysicsCollisionGroup` prim, which is also the name a resource prim's local
value would take, so the USD physics record excludes them
(`c_collision_filter_description_fields` in `src/editor/parsers/usd.cpp`) the
way the physics material's schema fields are excluded.
Test: `src/erhe/physics/test/test_collision_filter_properties.cpp` (defaults,
setter to mirror, untyped access through the D16 text, clone, no inheritance).

### 4.22 Physics_joint_settings

`erhe::physics::Physics_joint_settings` (the shared settings item a
`Joint` prim names, the content library's Physics Joints category) states its
six degrees of freedom as registered properties.

**The six axes.** The degrees of freedom are the closed set `trans_x`,
`trans_y`, `trans_z`, `rot_x`, `rot_y`, `rot_z`, indices 0..5 - the order of
`erhe::physics::Six_dof_constraint_settings::limits` and `::drives`, and the
axis order of the USD `transX`..`rotZ` multi-apply instances. An axis token is
the prefix of every property name of that axis, so a property name states
which degree of freedom it belongs to. A settings item states at most one
limit and at most one drive per axis, which is what both backends accept and
what the USD schemas admit: two limits on one axis, a drive naming an axis
that does not exist and a limit over several axes whose meaning the simulation
does not implement are not representable.

**The properties.** Eleven per axis, 66 in all, registered in the entry store
on `Physics_joint_settings::property_owner_type()` by a table walk over the
six axis tokens. All of them carry `Property_flags::serialize |
Property_flags::native_gltf` and inherit (D30): each has a plain scalar
default, so a value a Physics Joints folder or a Style supplies is an ordinary
opinion the item's own local value overrides.

| Name | Type | Default | UI |
|---|---|---|---|
| `<axis>_limit` | `Joint_axis_limit` (`free`, `limited`) | `free` | label "Limit" |
| `<axis>_limit_min` | float | 0 | `visible_when` the limit is `limited`; `angle_degrees` on a rotation axis |
| `<axis>_limit_max` | float | 0 | as `_limit_min` |
| `<axis>_limit_stiffness` | float | 0 | `visible_when` the limit is `limited`; min 0 |
| `<axis>_limit_damping` | float | 0 | `visible_when` the limit is `limited`; min 0 |
| `<axis>_drive` | `Joint_axis_drive` (`off`, `force`, `acceleration`) | `off` | label "Drive" |
| `<axis>_drive_max_force` | float | 0 | `visible_when` the drive is not `off`; min 0 |
| `<axis>_drive_position_target` | float | 0 | `visible_when` the drive is not `off`; `angle_degrees` on a rotation axis |
| `<axis>_drive_velocity_target` | float | 0 | as `_drive_position_target` |
| `<axis>_drive_stiffness` | float | 0 | `visible_when` the drive is not `off`; min 0 |
| `<axis>_drive_damping` | float | 0 | `visible_when` the drive is not `off`; min 0 |

A fixed axis is `limited` with equal min and max, which is what both formats
and both backends spell (`Joint_reach` calls an axis fixed when `max - min` is
below `c_fixed_axis_epsilon`). Three values say through their value source
what an unset optional used to say (the section 4.18 rule): `<axis>_limit_min`
and `<axis>_limit_max` with source `default` are the unbounded side of the
limit, for which the mirror substitutes the backend's unbounded value
(`std::numeric_limits<float>::lowest()` / `::max()` on a translation axis,
`-pi` / `+pi` on a rotation axis); `<axis>_limit_stiffness` of zero is a hard
limit and a non-zero value the soft-limit spring; `<axis>_drive_max_force` of
zero is an unlimited drive force, which zero is free to mean because a drive
that applies no force is `off`, and which keeps the generic float row
draggable.

**Mirrors and consumers.** The item keeps `std::array<Constraint_axis_limit,
6>` and `std::array<Constraint_axis_drive, 6>` as MIRRORS of the effective
values, refreshed in `on_property_changed` (the bridged-owner recipe of
section 4.18) and read through `get_axis_limits()` / `get_axis_drives()`.
The mirror types are the ones `Six_dof_constraint_settings` is made of, so
`Joint_system` copies the arrays whole; `Joint_reach` and
`Physics_drag_constraint` read those settings and are untouched;
`Operations::is_hinge_settings` reads the mirror; and
`build_physics_description` / `import_physics` translate between the
properties and `erhe::scene::Physics_joint_description`, which is also how the
USD reader and writer reach the item. An axis drive of `acceleration` mirrors
as `Constraint_axis_drive::mode == Drive_force_mode::acceleration`, which both
backends honor (`doc/erhe/physics.md`).

**The consequence of an edit.** A live constraint follows every source of a
change the way a collision filter's assignment does (section 4.21):
`Joint_system` subscribes an any-property observer (D21) to the settings item
a joint resolves, when the joint registers with the scene and whenever its
`joint_settings` property is set, with its constraint rebuild as the
callback. The observer
rebuilds only for a change of a property `Physics_joint_settings` owns
(`is_owner_type_or_descendant` on the changed property's owner type): a
rebuild re-captures the joint frames and teleports both bodies to rest, so a
toggle of the settings item's `visible` would otherwise stop a swinging body
dead. No scan of the open scenes remains.

**The Properties window.** The generic section draws all 66 rows, grouped by
axis through `Property_ui::group` into `Translation X`, `Translation Y`,
`Translation Z`, `Rotation X`, `Rotation Y`, `Rotation Z`, eleven rows each,
of which the `visible_when` callbacks leave two while the axis is free and
undriven. The axes are the six the joint has, so there is no add, remove or
reorder, and undo is the `Property_set_operation` every generic row records.

**Persistence.** The item has no child items, so no writer needs an exclusion
for one. USD: each axis whose `<axis>_limit` is `limited` is one
`PhysicsLimitAPI:<axis>` instance and each axis whose `<axis>_drive` is not
`off` is one `PhysicsDriveAPI:<axis>` instance, which
`write_joint_limits_and_drives` authors from the description; those attributes
are the native USD form of all 66 properties
(`native_usd_property_name` in `src/erhe/usd/erhe_usd/usd_export.cpp`), so
`write_erhe_properties` states none of them a second time as an
`erhe:Physics_joint_settings:` custom attribute. On read each instance sets
the properties of the axis it names, and a `distance` instance sets the three
translation axes to the same values. glTF: the `KHR_physics_rigid_bodies`
`physicsJoints` entry is built from the mirror, one `Physics_joint_limit` per
`limited` axis whose `linear_axes` or `angular_axes` names exactly that axis
and whose `min` / `max` are set only where the property has a value source
other than `default`, and one `Physics_joint_drive` per axis that is not
`off`; on read, each entry of `physicsJoints[i].limits` sets the properties of
every axis it names and each entry of `.drives` those of the axis it names,
the later entry winning with one warning naming the joint and the axis.
Beside that entry, `ERHE_scene` carries a `physics_joints` array of the same
shape as `physics_materials` - one `{"name", "properties"}` entry per
`physicsJoints` index, `properties` being the item's complete local set
(`doc/gltf_extensions/ERHE_scene.md`). It is what keeps a value the item
inherits from a folder or takes from a style supplied by that folder or style
after a reload, since the KHR entry states effective values, and it is where a
joint-settings item's name lives, `PhysicsJoint` having no name field.

**MCP.** Every tool keeps its argument shape, the KHR-shaped `limits` and
`drives` arrays being a facade over the properties:
`create_physics_joint_settings` and `edit_physics_joint_settings` apply an
entry per axis by the glTF read rule and refuse an entry that names no axis or
an axis outside 0..2 with an error naming the entry index;
`get_physics_items` rebuilds the arrays from the mirror, so a caller reads
back the array it wrote; `get_item_properties` / `set_item_property` /
`get_addable_item_properties` reach all 66 by qualified name.

Test: `src/erhe/physics/test/test_joint_settings_properties.cpp` (defaults,
setter to mirror, untyped access with enum labels, an inherited value reaching
the mirror, clone).

### 4.23 Attached value groups with a key property

A feature a node carries is a group of attached properties (R7, D3)
of the node itself, registered by one class on one holder class under one
UI group, and one value of the group is its KEY property. The holder carries
the feature exactly while the key property's effective value on it differs from
that holder's own default layer (D31) -
`erhe::property::carries_attached_group(object, key)` in
`erhe_property/attached_group.hpp`. The key property is registered first and
with `inherits = false`, so a holder below one carrying the feature does not
carry it; a Style that supplies the key does give it, like any other value
source (D25).

Every other value of the group takes
`erhe::property::attached_group_visible_when(key)` as its
`Property_ui::visible_when` - or the overload that ANDs a holder predicate
into it, for a group whose rows belong on some of the holder class's objects
only. Through the D12 listing rule the group's rows then appear on exactly
the holders that carry the feature, and Add Property offers the key property
on every other holder, which is how the feature is added. Clearing the key
takes the rows away again; a non-key value the holder still holds locally
stays listed by the local-value half of the rule, so it remains resettable.

`erhe::property::is_attached_property_listed` is the attached half of the
D12 rule and the one place that states it; the editor's
`is_extra_property_listed` (D12) answers through it and adds the secondary
branch (D30). The runtime state a group implies is owned by a node system
per scene (`doc/erhe/scene.md` "Node systems"), which is driven by the key
property through that system's `on_values_changed`.

**Session values.** A value of a group that no file keeps - because the
concept is the session's (a grid's frame node) or because a native file
carrier already states it (section 4.25) - is registered without
`Property_flags::serialize`, and both exporters skip it through that flag
alone, so no writer needs a list of exceptions. A clone copies every local
value whatever its flags, so a duplicated node keeps such a value, which is
what a brush placement (section 4.11) and a card-texture source directory
(section 4.24) want.

**A group inside a prefab instance.** Values of a group reach an instance
node from its template node through the reference layer (D33):
`link_instance_to_template` pairs the nodes of the two trees, so an instance
that authors nothing of a group reads the template's values and an edit on
the instance is a local value over them. A carrier prim (`doc/erhe/item.md`
"Composition arcs") that authors a value of any group is paired with the
prim the arc targets by `link_carrier_values_to_target`, which is how a
variant block's opinions on a carrier reach the content the arc brought in.

**Registering a group.** A class `X` that gives nodes a feature registers
its values with `register_attached`, owner type `X`, holder type
`erhe::scene::Node`, one UI group, from a holder class with static members
only (`src/editor/scene/<x>_properties.{hpp,cpp}`, or the owning library for
a group of `erhe::scene`'s own such as `Layout`). Then:

1. A value the feature would otherwise capture when it is created gets a
   computed default (D31), so it is correct on every node without an
   authoring step.
2. A value naming another node is a weak object reference (D28), so it is
   never an ownership edge; a value naming a content-library resource is a
   strong one, which is that resource's usership.
3. `inherits` is decided per value: a per-instance value does not inherit,
   and a set of values shared between nodes is a Style holding them (D25).
4. Consumers read the group through one free function
   `read_<x>(const erhe::scene::Node&) -> std::optional<X_data>` returning a
   plain record of the effective values, with `carries_<x>(node)` as the key
   test.
5. The values ride the node's `ERHE_node` `properties` map by their
   qualified names (D14), plus `property_node_refs` for a reference naming a
   node (`doc/gltf_extensions/ERHE_node.md`), unless a native carrier already
   holds them (`doc/editor/scene_serialization.md` "Native carriers").
6. The runtime state the group implies belongs to a node system, one per
   scene (`doc/erhe/scene.md` "Node systems"), and every value of the group
   takes `erhe::scene::node_system_property_changed` as its
   `property_changed` so the system sees each change.

Tests: `src/erhe/property/test/test_attached_group.cpp`.

### 4.24 Draw_mode (attached to Node)

`editor::Draw_mode` (`src/editor/scene/draw_mode_properties.{hpp,cpp}`)
registers `UsdGeomModelAPI` as an attached value group of the prim (section
4.23), owner type
`Draw_mode`, holder type `erhe::scene::Node`, qualified
`Draw_mode.apply_draw_mode` .. `Draw_mode.extents_hint_max`, which is the name
a file's opinion of one addresses it by. Like `Ik` it is a registration holder
with static members only, not a `Dependency_object`, so its owner type sits
directly under the root; the per-domain mapping to the schema's attributes is
the "Draw modes" table of `doc/erhe/usd_compatibility.md`.

`Draw_mode.apply_draw_mode` (bool, default `false`) is the group's KEY
property: the prim carries a draw mode exactly while its effective value is
true, which is the erhe form of `GeomModelAPI` being applied to the prim.
Authoring any other value of the group sets it, because in USD those
attributes exist because the schema is applied - that rule is the
`property_changed` callback of every non-key value, and it is what a variant
block carrying `prepend apiSchemas` plus its `model:` attributes relies on.
Every other value takes `attached_group_visible_when(apply_draw_mode)` as its
`visible_when`, the card rows with the "the prim resolves to `cards`"
predicate ANDed in.

None of the values inherits: each is the prim's own opinion, and
`Draw_mode::inherited` is USD's own deferral token, resolved by walking the
ancestor prims. Readers go through
`read_draw_mode(const erhe::scene::Node&) -> std::optional<Draw_mode_data>`, a
plain record of the effective values plus the two resolved ones, which holds
no path so a per-frame reader allocates nothing;
`resolve_card_texture_path(node, face)` is the path half.
`Draw_mode.source_directory` (string) is session state registered without
`Property_flags::serialize` (section 4.23): the directory a relative card-texture path
of this prim resolves against. It travels with the values, so an instance
holds none of its own and reads the template's through the reference layer,
which is the file whose variant block spelled the relative path.

`get_draw_mode_description` / `set_draw_mode_description` are the
`erhe::scene::Draw_mode_description` halves the USD reader and writer use,
with a value's authored flag being whether the node holds it locally (D32).
The values ride the node's `ERHE_node` `properties` map by their qualified
names (D14), so a draw mode survives a glTF round trip too. The runtime state
the group implies - the pruning of the prim's children, the cached extent and
the card proxy - is owned by `editor::Draw_mode_system`, one per scene
(`doc/erhe/scene.md` "Node systems", `doc/editor/scene.md`).

### 4.25 Geometry_graph_mesh (attached to Node)

`editor::Geometry_graph_mesh`
(`src/editor/geometry_graph/geometry_graph_mesh.{hpp,cpp}`) registers the
geometry graph a node sources its mesh from as an attached value group of the
node (section 4.23), owner type `Geometry_graph_mesh`, holder type `erhe::scene::Node`, qualified
`Geometry_graph_mesh.graph_mesh`. Like `Ik` and `Draw_mode` it is a
registration holder with static members only, not a `Dependency_object`, so
its owner type sits directly under the root.

`Geometry_graph_mesh.graph_mesh` is the group's only value and its KEY
property: a strong object reference (D18) validated to null or a `Graph_mesh`,
with the null reference as its default, so the node sources its mesh from a
graph exactly while something names one on it. Holding the asset strongly is
what makes the node a registered user of it, the rule every reference naming a
content-library resource follows. It does not inherit: a binding is a
per-instance value. Readers go through
`read_geometry_graph_mesh(const erhe::scene::Node&) -> std::optional<Geometry_graph_mesh_data>`
and writers through `set_geometry_graph_mesh(node, graph_mesh)`.

The value carries no `Property_flags::serialize` (section 4.23), because the binding's
file carriers are the native ones - `ERHE_node_graphs` `node_bindings` in
glTF, the `erhe:scene` block's `graph_meshes.bound_prims` in USD - which are
fed from `read_geometry_graph_mesh()` and consumed by writing the value
(`doc/editor/scene_serialization.md` "Native carriers").
Its `property_changed` is `erhe::scene::node_system_property_changed`: the
runtime state the group implies - the controlled mesh, the ghost mesh, the
controlled rigid body and the applied bake revision - is owned by
`editor::Geometry_graph_mesh_system`, one per scene (`doc/erhe/scene.md`
"Node systems", `doc/editor/geometry_graph_mesh.md`).

### 4.26 Node_physics (attached to Node)

`editor::Node_physics` (`src/editor/scene/node_physics.{hpp,cpp}`) registers a
node's rigid body as an attached value group of the node (section 4.23),
owner type `Node_physics`,
holder type `erhe::scene::Node`, UI group `Rigid Body`. The read-only state of
the body - its debug label, position, activity, collision shape, local center
of mass and inertia - is drawn by `Properties::node_physics_properties` at
the end of that same group, registered through
`Dependency_property_rows::add_group_rows` (`Property_group_rows`: hand-written
rows drawn inside one shared property group, after its property rows, with
the group's items; a hook whose `applies` predicate holds for the items
lists its group even when no registered property names it, which is how
the Properties window's own groups - Scene Settings, Variants, Skin,
Primitives, Mesh Raytrace, Texture, Polygons - take part in the shared fold
state and order; the readouts draw for a single item only). Like `Ik`, `Draw_mode`
and `Geometry_graph_mesh` it is a registration holder with static members only,
not a `Dependency_object`, so its owner type sits directly under the root. USD
gives the same shape: `PhysicsRigidBodyAPI`, `PhysicsCollisionAPI`,
`PhysicsMassAPI` and the `PhysicsMaterialAPI` binding are applied API schemas
contributing plain attributes to the prim.

`Node_physics.motion_mode` (`erhe::physics::Motion_mode`, `Enum_info` table
`c_motion_mode_enum_info` in `erhe_physics/irigid_body.hpp`) is the group's KEY
property, with `Motion_mode::e_none` as its default: the node carries a rigid
body exactly while its effective value is another mode. It does not inherit - a
body is a property of the one prim it simulates, and a subtree below a dynamic
body is carried by that body rather than made of bodies of its own.

The rest of the group inherits (D30), so a node above or a style holds it for
every body below: `is_trigger` (a sensor body; recreates the body),
`mass` (validated positive; with no value anywhere the body's mass is its shape
mass scaled by the material density, section 4.12), `gravity_factor` (0..2),
`initial_linear_velocity` and `initial_angular_velocity` (world space, given to
a dynamic body at each play's start, `doc/editor/physics.md` "What a play starts
from", and at (re)creation in a scene that simulates), `center_of_mass_offset` (realized as the
offset-center-of-mass wrapper around the collision shape),
`physics_material` and `collision_filter` (object references, D28,
`reference_item_types` the physics material and collision filter type bits).
`mass`, `gravity_factor` and the two velocities are `visible_when` the mode is
movable, through `attached_group_visible_when`. `collision_mesh` is a weak
object reference (D28) naming the `Mesh` prim a hull or triangle shape was
built from - none names the body's own mesh - and does not inherit: it must not
reach the bodies below.

What describes the kind of matter - friction, restitution, damping, wind
receptivity, density - is the material's (section 4.12); a body without a
material behaves like one with the material defaults.

Readers go through
`read_node_physics(const erhe::scene::Node&) -> std::optional<Node_physics_data>`
and `carries_node_physics(node)`; `make_node_physics_create_info(node)` and
`write_node_physics_create_info(node, create_info)` convert between the values
and `IRigid_body_create_info`, and `clear_node_physics(node)` takes the group
off the node. Every value's `property_changed` is
`erhe::scene::node_system_property_changed`: the runtime state the group
implies - the collision shape, the rigid body, the create-info mirror, the
world registration and the material / filter observers - is owned by
`editor::Node_physics_system`, one per `Scene_root`
(`doc/erhe/scene.md` "Node systems", `doc/editor/scene.md`). The collision
shape is built geometry rather than an opinion, so it is the system's and not a
value; it outlives the body, because an undo takes the node out of the scene
and a redo puts it back without rebuilding it.

### 4.27 Typed composition arcs

`erhe::Typed` renders the composition arcs it holds
(`doc/erhe/item.md` "Composition arcs") as `composition_arcs`, a read-only
computed string property (D26) of `Typed::property_owner_type()`, one line per
arc: the arc form, the source file, the target prim in brackets when the arc
names one, and the `variants` selection the arc carries when it carries one.
Its `visible_when` is `has_composition_arcs()`, so the row stands on a carrier
prim and on no other, in the UI group "Composition" under the label "Arcs".
`set_composition_arcs()` invalidates the property's dependents, the way a
computed property's inputs report a change.

The arcs themselves are prim-held structure rather than values: they are
neither authored per property nor inherited, a prim carries several of them,
and the file carriers - a glTF `externalAsset` reference and the USD
`references` / `payload` list ops with their `variants` selection - state them
as prim metadata. So the record is read and written directly and the property
exists for the Properties window and MCP alone.

### 4.28 Rig (attached to Node)

`editor::Rig` (`src/editor/scene/rig_properties.{hpp,cpp}`) registers the
per-bone rig values of `doc/plans/rigging/skeleton_editing.md` as attached
properties, owner type `Rig`, holder type `erhe::scene::Node`, UI group
`Rig`, the same registration-holder pattern as `Ik` (section 4.19): not
inheriting, listed on nodes carrying `Item_flags::bone` (`visible_when`).

The rest transform (R2, `Rig.rest_transform` in the plan) is three
properties, one per TRS channel - `rest_translation` (vec3), `rest_rotation`
(quat) and `rest_scale` (vec3), together the bone's local (parent-from-node)
transform at rest - because the property system has no TRS value type and
the posing verbs read the channels separately (Clear Location / Rotation /
Scale). Each has a per-object default (D31): that channel of
`erhe::scene::get_bind_pose_parent_from_node`, the bind-pose local transform
the skin's inverse bind matrices encode (`inverse_bind(parent) *
inverse(inverse_bind(joint))` under a joint parent of the same skin; a skin
root anchored at the node of the mesh the skin deforms), and the identity
channel when no skin lists the node. It does not follow the current pose.
Their `Property_bridge::validate` refuses a write on a node a skin lists,
naming the skin (R9): the rest of a bound bone is its bind pose; clearing a
value stays allowed. The bone creation verbs (`rig/bone_structure.hpp`)
record a created bone's creation local TRS as local values.
`read_rest_transform(const Node&)` composes the three effective values. The
properties are reached through accessors
(`Rig::rest_rotation_property()`) that register on first use, and a
namespace-scope reference registers them at static initialization: the `Ik`
registration in another translation unit names `rest_rotation` as its
`default_from`, and static initialization order across translation units is
unspecified.
`Rig.tail` (R3) is the bone's head-to-tail vector in its local frame. Its
per-object default is `compute_default_bone_tail` (`src/editor/rig/bone_tail.hpp`):
the skinned inference for a joint a skin lists, else the first bone child's
head, else the bone parent's tail length along +Y, else one unit along +Y. It
is read on every get (no cache), and a change of its inputs (a child's
translation, a skin entering the scene) is not notified as a value change:
the bone display re-reads it on the node touch and skin messages. Its
`Property_bridge::validate` (no `get`, so the property is stored, not
bridged) refuses a write on a node a skin lists, naming the skin (R9), and
its `property_changed` is `node_system_property_changed`, which is how the
bone display (`Rig_system`) learns of an edit. `Rig.connected` (R4, bool)
has no callback: the snaps it and a `Rig.tail` edit imply are follow-ups the
edit's `Property_set_operation` records into its own undo step
(`rig/bone_connect.hpp`), so a load moves nothing. The authored bone flag
itself is `Node::bone_property`, a bridged flag property of erhe::scene.
`Rig.display_color_mode` (enumeration `Bone_color_mode`, `style` |
`custom`, `Enum_info` `c_bone_color_mode_enum_info` next to it),
`Rig.display_color` (vec3, color presentation, `visible_when` the mode is
`custom`) and `Rig.display_shape` (enumeration `Bone_display_shape`,
`octahedral` | `stick` | `box`) are the bone display of R17: stored, no
validate (display is not bind-affecting, so a bound bone accepts them), and
`node_system_property_changed` as their `property_changed`, so the bone
display re-materials / reshapes on the edit. `get_bone_display_color` answers
the custom color or nullopt.
The values ride the node's `ERHE_node` `properties` map by their qualified
names (D14), as the `Ik.*` values do. Tests: `test_ik_properties.cpp`
(`editor_ik_solver_tests`) and `test_bone_pose.cpp` (`editor_rig_tests`),
both of which compile `rig_properties.cpp`.

### 4.29 Lod (attached to Node)

`erhe::scene::Lod` (`erhe_scene/lod.hpp`) registers mesh level of detail
control as an attached value group of the node (section 4.23), owner type
`Lod`, holder type `erhe::scene::Node`, UI group `Level of Detail`,
qualified `Lod.apply_lod` .. `Lod.max_level`. Like `Layout` it is a
registration holder of `erhe::scene` with static members only, not a
`Dependency_object`, so its owner type sits directly under the root; the
group lives in `erhe::scene` because its node system reaches the draw lists
through a `Scene_host` virtual.

`Lod.apply_lod` (bool, default `false`, does not inherit) is the group's KEY
property: the node carries a level of detail opinion exactly while it is true.
The values - `Lod.mode` (enumeration `Lod_mode`, `automatic` | `forced` |
`off`, default `automatic`, `Enum_info` `c_lod_mode_enum_info` next to it),
`Lod.forced_level` (int, default 0), `Lod.bias` (int, default 0),
`Lod.min_level` and `Lod.max_level` (int, defaults 0 and 7) - take
`attached_group_visible_when(Lod.apply_lod)` as their `visible_when` and all
inherit, so a group node carrying the key applies them to the meshes of its
subtree, and a mesh's own local value overrides an inherited one. Authoring a
value does not set the key: a node or a Style may hold values for the
carriers below it, as with `Layout`.

Readers go through `read_lod(const erhe::scene::Node&) ->
std::optional<Lod_data>` (the node's own effective values when it carries the
group) and `carries_lod(node)`; `resolve_lod(node)` is the record that applies
to a mesh: its own effective values when it or an ancestor carries the key,
the default record otherwise. `get_forced_lod_level(Lod_data)` is the level a
record asks for before automatic selection exists (`clamp(forced_level,
min_level, max_level)` under `forced`, 0 otherwise). Every value's
`property_changed` is `erhe::scene::node_system_property_changed`: the
runtime state the group implies - each mesh's effective record, mirrored into
the draw lists - is owned by `erhe::scene::Lod_system`, one per `Scene`
(`doc/erhe/scene.md` "Level of detail control"). The values ride the node's
`ERHE_node` `properties` map by their qualified names (D14), so they survive a
glTF round trip. Tests: `src/erhe/scene/test/test_lod_system.cpp`.

### 4.30 Character (attached to Node)

`editor::Character` (`src/editor/game/character_properties.{hpp,cpp}`)
registers a game character as an attached value group of the node (section
4.23), owner type `Character`, holder type `erhe::scene::Node`, UI group
`Character`, qualified `Character.kind` .. `Character.terminal_fall_speed`
and `Character.bot_speed_scale`.
`Character.kind` (enumeration `Character_kind`, `none` | `player` | `bot`,
default `none`, does not inherit) is the KEY property; the other values are
one float per `Character_settings` field, none inheriting, each taking
`attached_group_visible_when(Character.kind)`, and the float
`bot_speed_scale` (`Bot_settings`, read by `resolve_bot_settings(node)`),
whose `visible_when` also asks for the kind `bot`. `radius`, `height`,
`max_slope` and `max_climb` have a computed default (D31): the scene's
navigation agent value. Readers go through `resolve_character_settings(node)`
and `carries_character(node)`. Every value's `property_changed` is
`erhe::scene::node_system_property_changed`; the runtime state - the
controllers while the scene plays - is owned by `editor::Scene_characters`,
one per scene (`doc/editor/character_controller.md` "Scene").

### 4.31 Pickup (attached to Node)

`editor::Pickup` (`src/editor/game/pickup_properties.{hpp,cpp}`) registers a
pickup of the collection game as an attached value group of the node (section
4.23), owner type `Pickup`, holder type `erhe::scene::Node`, UI group
`Pickup`, qualified `Pickup.enabled` and `Pickup.radius`. `Pickup.enabled`
(bool, default false, does not inherit) is the KEY property; `Pickup.radius`
(float, default 0.5 m, coerced to at least 0.05 m, does not inherit) takes
`attached_group_visible_when(Pickup.enabled)`. Readers go through
`read_pickup(node) -> std::optional<Pickup_data>` and `carries_pickup(node)`.
Both values' `property_changed` is `erhe::scene::node_system_property_changed`;
the runtime state - the sensors while a round runs - is owned by
`editor::Scene_characters`, one per scene (`doc/editor/game.md` "Pickups").
The values ride the node's `ERHE_node` `properties` map by their qualified
names (D14).

### 4.32 Animation_sequence and Animation_clip

`Animation_sequence` registers `frame_rate`, `end_time` and `loop` in the entry
store. Its clips are property sub-objects (D29) with the owner type
`Animation_clip`, member-backed as the storage rule of section 4.9 asks, since
the sequence holds them by value in a vector. `animation` is a weak reference
(D28): the content library owns the animation, and a strong one would close a
cycle through a channel that targets the scene which names the sequence.

Each clip property carries an object-level `validate` that makes a copy of the
clip with the new value and asks `Animation_clip::get_write_refusal()`
(`doc/erhe/scene.md` "Animation sequence"); the clip reaches its sequence
through an owner link the sequence stamps and a copy does not take.

The sub-object index is the clip's place in the order of placement. A property
write and a move to another track leave it as it is, whatever they do to the
order in time. A removal moves the indices behind it, and the undo that
restores the arrangement brings them back, so an entry of the undo stack can
name a clip by its index. What lives outside the undo stack, a selection for
example, follows a removal itself.

## 5. Out of scope

Kept out deliberately, as they are the WPF parts that serve XAML UI rather
than a scene model: templates and triggers, `UncommonField`, dispatcher
thread affinity, the attached-property browsable attributes, and two-way
bindings (they exist for UI controls writing back to
a model; erhe's ImGui windows are immediate-mode and read the item
directly). Expressions and one-way bindings are D22, sealing is D24, the
style layer is D25 and the reference layer is D33.

## 6. Future work

- [plans/property_system.md](../plans/property_system.md) - glTF serialization of
  expressions, material local values and a per-type carrier; style users beyond
  the `Style` items; further computed properties; entry storage for graph node
  parameters; shader graph parameters; editor per-item attached properties.
- [plans/gltf_properties_extension.md](../plans/gltf_properties_extension.md) -
  the draft `ERHE_*_properties` extensions the serialization work needs.

## 7. Verification workflow (macOS, Metal build tree)

- Configure once after adding files: `bash scripts/configure_xcode_metal.sh`
  (or `cmake .` inside `build_xcode_metal` when only CMake lists changed).
  The generated Xcode project lists sources from the CMake files; an
  undefined-symbol link error after adding a file means the project is
  stale, re-run the configure script.
- Build: `cd build_xcode_metal && xcodebuild -project erhe.xcodeproj -target
  <target> -configuration Debug -parallelizeTargets -quiet`, targets
  `erhe_property_tests`, `erhe_item_tests`, `erhe_scene_tests`,
  `erhe_primitive_tests`, `erhe_scene_renderer_tests`,
  `erhe_scene_renderer_gpu_tests`, `editor`. Run the test executables one at
  a time from `build_xcode_metal/src/erhe/<lib>/test/Debug/`.
- Editor: from the repo root `ERHE_MCP_PORT=3743
  build_xcode_metal/bin/Debug/editor &`, wait for
  `MCP server: listening` in `logs/log.txt`, then drive it with
  `python3 scripts/mcp_call.py <tool> '<json>'`. Useful id sources:
  `list_scenes`, `get_scene_nodes`, `get_scene_materials`,
  `get_scene_lights`, `get_scene_cameras`, `get_node_details` (child prim
  ids). `reparent_item` builds subtrees; `get_undo_redo_stack` shows the
  operations a check queued.
- `capture_screenshot` works on the Metal swapchain (the same one-frame
  arm-then-collect protocol as the Vulkan windowed build), so the visual
  check of the Properties rows is `capture_screenshot` with a `path` in
  the scratch directory, cropped to the Properties window; system screen
  capture tools are not used (they trip the endpoint security agent).
- Gotchas seen during the phase verifications:
  - Imported lights appear in `get_scene_lights` only after the import
    settles; a query in the same second lists the originals only.
  - The scene builder's insert compound sits low on the undo stack; count
    the `undo` calls a check needs instead of undoing until empty.
  - The generic rows sit below the Mesh section for a mesh-carrying node;
    select an empty node for a Properties-window screenshot.
  - VirtualCity is not used for measurements on Metal: a present-stall
    hang there can wedge the machine.
  - The cube and cuboctahedron of the default scene are outside the
    default view; use the dodecahedron / icosahedron for visibility
    screenshots.
