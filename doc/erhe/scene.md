# erhe_scene

Stability: mostly stable

## Purpose
A glTF-like 3D scene graph providing hierarchical transforms, prim classes (see "Prim levels"), per-node value groups (physics, layout, grid, ...), animations, and scene management. Nodes form a parent-child tree with automatic world transform propagation. The library is graphics-API-agnostic and does not perform any rendering itself.

## Key Types
- `Scene` -- Top-level container owning the root node, flat node list, mesh layers, light layers, cameras, and skins. Provides `update_node_transforms()` and lookup by ID. Holds the `Wind_bound` its swaying meshes are drawn with (`set_wind_bound()`, set by the host where the wind changes; `doc/erhe/scene_renderer.md` "Wind response").
- `Xformable` (`Node`) -- The transform level of the prim class hierarchy, see "Prim levels". Holds `Node_transforms` (parent-from-node and world-from-node `Trs_transform`) and a `Scene_host` pointer. Supports cloning. Registers `translation`, `rotation` and `scale` as erhe::property properties bridged onto the parent-from-node `Trs_transform` (`Node::translation_property` etc.; writes run the same world-transform update as `set_parent_from_node`), so the editor's generic property rows, undo and MCP reach the transform without a second copy of it (doc/erhe/property_system.md section 4.2). `world_translation_property` / `world_rotation_property` / `world_scale_property` are computed properties (D26) reading `world_from_node_transform()`; `handle_transform_update` pushes them to expressions, so a descendant's values follow a parent move when `Scene::update_node_transforms` recomputes it. Under a parent whose world matrix is exactly the identity both world updates (`update_world_from_node`, `update_transform` of the propagation pass) copy the parent-from-node TRS, so a node's world bits do not depend on which of them ran last (a product with the identity turns the `-0` terms of a mirrored TRS into `+0`); a world-space key or a round-trip comparison of world transforms relies on that.
- `Imageable` / `Xform` / `Boundable` / `Gprim` -- The other prim levels this library owns, see "Prim levels".
- `Mesh_primitive` -- Primitive + Material pair, a `Dependency_object` with its own owner type: `material` is an object property (`Mesh_primitive::material_property`, `register_member` over the member, `doc/erhe/property_system.md` D28 / section 4.9) whose `after_set` notifies the owning mesh's scene host; `Mesh::set_primitive_material` writes it and is the one writer; `primitive` and `material` are still public members, and a direct member write bypasses the host notification. Carries an owner link (mesh, index) the mesh stamps after every primitive-list change. Registers member-backed properties only and is never observed: the mesh holds primitives by value, and a vector reallocation copy-constructs the base.
- `Mesh` -- A geometric prim (`Gprim`, see "Prim levels") holding a vector of `Mesh_primitive`: an `Xformable` with its own transform, name and children, a child prim of its parent, and a parent holds any number of them. Its override of the item-host hook registers it with the scene's mesh layers on top of the node registration the base does, and its override of `handle_transform_update` mirrors the world transform into the raytrace instances, the negative-determinant flag and the computed world bounds. Addresses its primitives as property sub-objects (D29: `get_property_sub_object_count` / `get_property_sub_object` / `get_property_sub_object_label`). Supports raytrace primitives for CPU-side picking. `get_aabb_world()` returns POSED world bounds for a skinned mesh: it unions the primitives' per-joint rest boxes (`Buffer_mesh::joint_bounding_boxes`) transformed by `world_from_bind` (`get_skinned_aabb_world()`), and does NOT apply the mesh's own transform, which skinning ignores. Correct because a skinned position is a convex combination of its per-joint images, so it lies inside the union. Uncached - joints move every frame and primitives can be rebuilt behind the Mesh's back, so there is no reliable invalidation signal. `world_bounds_min_property` / `world_bounds_max_property` are computed properties (D26) reading `get_aabb_world()` (zero for an invalid box), pushed to expressions from `handle_transform_update` and the primitive changes. `get_render_aabb_world()` is the bounds of what the renderer draws: `get_aabb_world()` for a mesh without a wind response, else each primitive's node-space box padded by `Wind_response::get_node_padding()` under the scene's `Wind_bound` (no padding outside a scene), so it follows the configured wind (`doc/erhe/scene_renderer.md` "Wind response").
- `Camera` -- A transformable prim (`Xformable`, see "Prim levels") with a `Projection` (perspective/orthographic/XR): a child prim of its parent with its own transform, and a parent holds any number of them. Its override of the item-host hook registers it with the scene's camera list on top of the node registration the base does. Computes `clip_from_world` transforms. The `Projection` fields are registered `erhe::property` properties held in the entry store, all inheriting (`Camera::perspective_z_far_property`, ...); `projection()` returns a mirror refreshed when one of them changes, and the setters write the properties; exposure and shadow range live in the property store (`doc/erhe/property_system.md` section 4.4).
- `Light` -- A transformable prim (`Xformable`, see "Prim levels") for directional, point and spot lights: a child prim of its parent with its own transform, and a parent holds any number of them. `light_type` picks the UsdLux schema the USD writer emits; one class per schema arrives when a light type needs properties of its own. Its override of the item-host hook registers it with the scene's light layer on top of the node registration the base does. Computes shadow projection transforms. The authored state (`light_type`, `color`, `intensity`, `temperature`, `range`, spot angles, `cast_shadow`) is registered `erhe::property` properties read through `get_color()`-style accessors, which return a mirror of the effective values refreshed by the shared changed callback (so a per-pass read is a load, not a walk of the property layers and ancestors); every change re-resolves the scene light set through the shared changed callback (`Scene_host::on_light_changed`), so no writer notifies by hand (`doc/erhe/property_system.md` section 4.3, D19).
- `Curve` -- A geometric prim (`Gprim`, the level of USD `UsdGeomBasisCurves`) holding one `erhe::math::Curve_path` in its own frame: control points with handles and kinds, open or closed (`doc/editor/curves.md`). `set_path()` is the one writer: it rebuilds the baked `Curve_path_table` and the draw points the curve keeps and calls `Scene_host::on_curve_changed(curve, Curve_change::shape)`; its override of `handle_transform_update` calls the same hook with `Curve_change::transform`. The hook has an empty default, so only a host with curve users implements it. A clone copies the path and builds its own table.
- `Camera_snapshot` / `Light_snapshot` -- The view parameters of a `Camera` (projection, world transform, exposure, shadow range) and the shading parameters of a `Light` (effective property values, light frame, id, name) copied for a render phase by the thread that owns the item (`capture()`), with the accessors and the projection methods of the originals: the renderers read the copies, so a camera or light may be edited on another thread while a frame is rendered. `Light::projection_transforms()` is a cold wrapper that computes on a temporary snapshot.
- `Layout` -- a value group of the node itself (`layout.hpp`, doc/erhe/property_system.md section 4.13, doc/erhe/layout.md), not an item: a node whose `Layout.type` is `stack` (one signed axis), `grid` (an X/Y/Z cell grid) or `flow` (children wrapped into lines along the primary axis, lines into sheets along the secondary axis, sheets stacked along the tertiary axis) owns a volume (an `Aabb` in the node's local space) and arranges its direct children inside it by computing each child's `parent_from_node`; `none`, the default, means the node arranges nothing. The layout owns each child's translation and (for `stretch` alignment) scale; child rotation is forced to identity. A child's footprint is measured via `compute_content_local_aabb()` (its own mesh primitives plus descendants); a child that is itself a layout node contributes its declared volume instead, which both matches intent and breaks the recursion cycle. `read_layout(node)` returns the effective container values as a `Layout_data` record, and `Layout_system` (see "Node systems") keeps one record per layout node and runs the solve.
- Per-child layout hints (alignment `negative`/`positive`/`stretch` per axis, margins, grid cell/span) are attached properties registered by `Layout` and set on the child `Node` (`Layout.align_x` .. `Layout.grid_span`, doc/erhe/property_system.md section 4.14); a child without local values is laid out using the defaults.
- `Projection` -- Camera projection configuration supporting many types (perspective vertical/horizontal, orthographic, XR asymmetric, generic frustum). The clip range is two pairs: `perspective_z_near` / `perspective_z_far` for every non-orthographic type, and `orthographic_z_near` / `orthographic_z_far` for the orthographic types, whose near plane may lie behind the camera (negative). `get_z_near()` / `get_z_far()` return the pair the projection type uses.
- `Transform` -- Matrix + inverse matrix pair with factory methods for projection setups.
- `Trs_transform` -- Extends `Transform` with decomposed translation, rotation, scale, and skew. Supports interpolation.
- `Animation` / `Animation_sampler` / `Animation_channel` -- Keyframe animation system supporting step, linear, and cubic spline interpolation of any animatable property of any item (see "Animation playback"). `Animation` is a typed prim (`erhe::Typed`, `doc/erhe/item.md` "Prim classes") with the fixed `typeName` token `Animation`, as `Skin` is with `Skin`.
- `Animation_sequence` / `Animation_track` / `Animation_clip` -- An arrangement of animations on one time axis (see "Animation sequence"), a typed prim with the token `Animation_sequence`.
- `Skin` -- Skeletal skinning data (joint nodes + inverse bind matrices, plus the optional glTF `skeleton` pivot node). `get_skin_transform_root()` returns the node an editor should transform to move a skinned mesh: skinning ignores the mesh node's own transform (glTF 2.0 requires it), so only a common ancestor of the joints moves the posed result. Uses `Skin_data::skeleton` when set, else the closest common ancestor of the joints. One `Skin` is shared by every `Mesh` it skins, and each of those meshes registers it with the scene, so `Scene::register_skin()` / `Scene::unregister_skin()` count the uses: `get_skins()` holds one entry per skin, the entry appears with the first skinned mesh and leaves with the last, and the returned `Skin_registry_change` tells a caller that announces the change (`Scene_root` publishes `Skin_registered_message`) to announce it once.
- `Mesh_layer` / `Light_layer` -- Organize meshes and lights into layers with flags and IDs.
- `Lod` -- a value group of the node itself (`lod.hpp`, doc/erhe/property_system.md section 4.29): mesh level of detail control, keyed on `Lod.apply_lod`; `Lod_system` (see "Level of detail control") mirrors each mesh's effective record into the scene host.
- `Scene_host` -- Abstract interface for registering/unregistering scene objects.

## Prim levels

Every scene is one tree of prims, and the erhe class of a prim sits in a class
hierarchy that mirrors the USD schema hierarchy
(`doc/erhe/usd_compatibility_design.md` C5); `erhe::item` owns the levels that need
no transform (`Typed`, `Scope`, see `doc/erhe/item.md`) and this library
owns the rest:

- **`Imageable`** (USD `UsdGeomImageable`, base `erhe::Typed`) is the level
  that renders, so it is the level `visible` and `purpose` belong to; both
  are registered on `Item_base` until a step moves them here.
- **`Xformable`** (USD `UsdGeomXformable`, base `Imageable`) is the level that
  carries a transform. `Node` is an alias of it, and the name most of erhe
  still spells it with; the alias is retired when the prim class hierarchy is
  complete.
- **`Xform`** (USD `Xform`, base `Xformable`) is a transform with children and
  nothing else. It is the class every node-creation path makes - the Create
  menu, the MCP `create_node` tool, the import of a transform-only node - so
  `Xformable` itself is never instantiated.
- **`Boundable`** (USD `UsdGeomBoundable`, base `Xformable`) is the level with
  an extent, and holds nothing until a step moves those values here.
  **`Gprim`** (USD `UsdGeomGprim`, base `Boundable`) is the level that draws
  geometry, and holds `double_sided` (USD `doubleSided`): an entry-store
  property, default false, that inherits, so a holding prim or a style can
  carry `Gprim.double_sided` for the geometry below it. It also holds
  `display_color` (USD `primvars:displayColor` at constant interpolation): the
  one color of the whole surface, an entry-store property that inherits the
  same way, defaulting to USD's fallback grey and authored exactly when the
  item has a local value. A `displayColor` that varies is vertex color data
  and stays in the geometry. **`Mesh`** (USD `Mesh`, base `Gprim`) is the
  geometric prim erhe draws. **`Curve`** (base `Gprim`, the level of USD
  `BasisCurves`) is one 3D curve; the editor draws it as an overlay
  (`doc/editor/curves.md`).
- `erhe::scene::is_double_sided(mesh, mesh_primitive)` (`mesh.hpp`) is the one
  place the double-sided rule is spelled, so no two render passes can
  disagree: a primitive is drawn from both sides when its material asks for it
  (`Material.double_sided`, glTF `material.doubleSided`) or when the prim
  itself does (`Gprim.double_sided`). Both draw-list classification
  (`draw_list_scene.cpp`) and bucket classification (`mesh_memory.cpp`) ask it,
  and a `double_sided` write reaches them through
  `Mesh::notify_primitives_changed()`, which re-registers the mesh's draw list
  entries - nothing polls the flag per frame.
- The display color reaches the renderers differently, because they read a
  mesh's own color out of its vertex data
  (`erhe::primitive::Buffer_mesh::has_vertex_colors`): a write states the
  change to the scene host (`Scene_host::on_mesh_display_color_changed`,
  `Mesh::handle_gprim_display_color_changed`), and the host rebuilds the
  mesh's primitives with the color, which needs the buffer sinks the mesh
  itself has no access to. In the editor that is
  `App_scenes::rebuild_display_colors()`, once per frame over the meshes the
  scene roots queued - change-driven, so a frame with no write does nothing.
  The rebuild edits neither the shared `Geometry` nor the shared
  `Triangle_soup`: a geometry build takes the color as
  `Build_info::constant_color`, a soup build gets a recolored copy of the soup
  (`erhe::primitive::make_triangle_soup_with_constant_color`).
  The frame's queued meshes are grouped by what decides the built bytes - the
  source geometry or triangle soup, the color, the normal style and whether
  the vertex format is the skinned one - and each group is one build: the
  `Primitive` it produces is the one every mesh of the group gets, so a file
  that places the same recolored geometry many times builds it once. Each
  build runs on an executor worker (a narrow `Scoped_worker_context` around
  the GPU buffer build) and swaps into the meshes on the main thread through
  `Scene_commit_queue`, between the scene root's `begin_mesh_rt_update` /
  `end_mesh_rt_update` brackets; a mesh that left the scene by then keeps the
  primitives it has and the build is dropped. The dispatch goes through
  `async_for_nodes_with_mesh`, which chains each task after any task still
  pending for the same mesh, so a mesh recolored again while a build is in
  flight ends up with the later color. A backend without worker contexts
  (GL, the null window) rebuilds on the main thread instead.

Any prim may parent any other prim, so the rules that walk the tree take it as
the tree of prims it is:

- `Xformable::get_parent_node()` returns the nearest `Xformable` ancestor, not
  the parent: a prim outside `Xformable` has no transform, so a transform
  composes with the first `Xformable` above it and passes through the prims
  that have none. Every reader of a parent transform goes through it. It walks
  rather than caching the ancestor, because a cache would have to be
  invalidated through the whole subtree on every reparent of an ancestor; the
  walk steps only over transformless prims, so on a tree of nodes it is the
  single hop the cast was.
- `Scene::update_subtree_transforms()` recurses THROUGH a prim that has no
  transform, so an `Xform` under a `Scope` follows its ancestor's move.
- `Xformable::handle_item_host_update()` registers the node with the scene host
  and carries the host to every prim child, `Scope`
  children included; `erhe::Typed` owns the hook and the parent-update rule
  that drives it (see `doc/erhe/item.md`), so a `Scope` attached under a
  hosted prim registers every `Xformable` in its subtree with the scene, and
  detaching it unregisters them.

A level has its own `Item_type` bit and a concrete class's static type is the
OR of its chain (`Xform::get_static_type()` is
`typed | imageable | xformable | xform`), so `is<Xformable>(xform)` holds by
the ordinary subset test and the property owner-type chain
(`doc/erhe/property_system.md` D27) follows the same levels: a node's registered
properties sit on `Xformable`, under `Imageable`, under `Typed`. A level below
`Xformable` clones through its `(src, for_clone)` constructor, because the
transform level owns a scene host that a plain copy does not reproduce.

## Authored xformOp stacks

A prim may carry the USD xformOp stack it was authored with next to the single
`Trs_transform` it composes to (`doc/erhe/usd_compatibility_design.md` M8), so an
imported stack round-trips as authored instead of collapsing to one
`xformOp:transform` matrix. `Xform_op` is one `xformOp:<type>[:<suffix>]` -
its type from USD's vocabulary (`translate`, `scale`, the single-axis and
three-angle rotates, `orient`, `transform`), the authored precision it is
written back as, its suffix, its `!invert!` flag, and its value in double
precision whatever the authored precision was. The value of a three-angle
rotate holds the x, y and z angles in degrees; the type names the order they
are applied to a point in. `Xform_op_stack` is the ordered `xformOpOrder` plus
the `!resetXformStack!` flag, which is stored and round-tripped and nothing
else: erhe's transform propagation always composes with the parent, so
`compose()` ignores it.

`Xform_op_stack::compose()` returns the glm column-vector matrix
`M(op0) * M(op1) * ... * M(opN)`, so a point is transformed by the last op
first and a `[translate, rotate, scale]` stack composes to `T * R * S`.

An op may also carry the time samples the file authored for it
(`Xform_op::samples`), in the authoring file's own time codes and in the op's
own value form; `Xform_op::value` stays the op's single value, so `compose()`
and the write-back need no notion of time. The samples are the authored record,
and their playable projection is an `Animation` built by the reader that
produced them; a save writes the samples back as authored unless that clip's
keys were edited, which the writer reconciles them with
(`doc/erhe/usd.md`, "Time samples"). A local-transform write-back
changes `value` alone and leaves the samples as authored.

A prim without a stack - the common case - carries a null pointer and nothing
else. While a stack is present it is the authoritative form of the local
transform: `Xformable::handle_local_transform_written`, the shared tail of
every local transform write (the `set_parent_from_node` / `set_node_from_parent`
/ `set_world_from_node` / `set_node_from_world` family and the bridged
translation / rotation / scale properties), writes the new TRS back into the
stack and then sets `parent_from_node` to the stack's composition, so a
rotation that goes through an Euler op comes back as that op composes it. The
write-back
(`write_trs_into_xform_op_stack`) sends the translation to the last
non-inverted `translate` op with no suffix, the rotation to the last
non-inverted `orient` or `rotate_*` op with no suffix (converted to that op's
form), and the scale to the last non-inverted `scale` op with no suffix; a
stack that is one plain `transform` op takes the whole matrix; every other op
keeps its value. Only components that changed are written, and the stack must
compose to the requested transform after the write. A component that changed
and has no designated op - no `scale` op and the scale changed, a `rotate_x`
op and the new rotation is not about x - or a composition that the ops which
were not written move away from the requested transform - a pivot pair around
the rotate op takes a rotation edit somewhere else - makes the stack unable to
carry the edit: the ops keep their authored values, and the whole stack is
replaced by one `transform` op holding the matrix, logged once per prim at
info level. So a prim always ends up exactly where the edit put it, whatever
its authored stack looks like.

A write that lands on what the stack already composes to carries nothing into
it and leaves it exactly as authored: re-deriving the ops from the matrix can
only lose the authored spelling (a `rotateXYZ` comes back from the quaternion
with its own signs).

Undo restores a recorded transform and its recorded stack verbatim through
`Xformable::restore_local_transform`, which runs no write-back, so a stack a
collapse replaced comes back whole; `Node_transform_operation` records the
stack next to the matrices. At a pose, restore writes the recorded translation,
rotation and scale beneath the animation and restores skew directly.

## Animation playback

An animation's `start_time` and `end_time` properties set its preview
playback bounds. The keyed range from `get_first_time()` and `get_last_time()`
still supplies clip defaults. Editing the playback bounds keeps the samplers
and existing clip trims intact.

An `Animation_channel` names the property it drives: a target
`std::shared_ptr<erhe::Item_base>` and the `erhe::property::Dependency_property`
of it that the sampler feeds. The three local transform components of an
`Xformable` are the common case; any other animatable property is driven the
same way. `get_animation_path` classifies a channel back into `Animation_path`
for the writers that have a carrier for the transform components only, and
`make_transform_channel` builds one.

`get_animation_refusal(item, property)` says why a channel may not drive a
property of an item, and `is_animatable` is "the refusal is empty". The reasons:
the type has no keyframe form (the sampler packing covers the scalars, the
2 / 3 / 4 component vectors and a quaternion), the property is computed, it is
read-only, or its metadata for the item's owner type does not carry
`Property_flags::animatable` (`doc/erhe/property_system.md` D4;
`doc/erhe/property_inventory.md` lists the declared ones). The answer is a
static text, so the question a playing channel asks on every frame and the text
the user reads are one function, without an allocation. `ensure_channel` is
called only for a property without a refusal.

A file may hold a channel with a refusal: one on a property that is not
declared, a value of a physics group among them. The load keeps the channel,
`Animation_sampler::apply` writes nothing for it, and a save writes it back, so
no channel is lost. `Animation::report_refused_channels` names these channels in
one warning for the animation, each property once; the glTF load calls it, and
the evaluator and `Animation::apply` call it for a channel nothing has named
yet. MCP
`get_scene_animations` gives each channel's `refusal`. What the load cannot make
at all (a type with no keyframe form among them) is named in a warning of its
own (`doc/gltf_extensions/ERHE_animation.md` "Loading (erhe)").

`Animation_sampler::evaluate` holds the earlier key when the time between two
keys is zero, negative or not finite.

A value that has nothing between two keys - a boolean, an integer, an
enumeration, an integer vector (`is_step_valued`) - holds the previous key
whatever the sampler's interpolation mode says. A new channel on such a
property starts with a STEP sampler (`get_default_interpolation_mode`); a LINEAR
or CUBICSPLINE sampler a file gives it is kept as it is and plays held.

`erhe_scene/animation_edit.hpp` holds the edit helpers that touch only
`Animation` storage, shared by the editor's Animation window, its undo
operations and the MCP tools. A key edit (`insert_keyframe`, `delete_keyframe`,
`set_keyframe_time`, `set_keyframe_value`, `set_keyframe_tangent`,
`set_sampler_interpolation_mode`) keeps the timestamps strictly increasing and
the glTF key layout of the sampler (one value block per key for STEP and
LINEAR, the in-tangent, value, out-tangent triplet for CUBICSPLINE;
`Animation_channel::value_offset` points at the value element), and a
structural edit ends in `reset_channel_seek_state`, which puts every channel
cursor back at the first key. `find_channel` and `ensure_channel` are keyed on
(target item, `Dependency_property`): `ensure_channel` creates a sampler
with one key holding the value it is given and the channel; `set_key` writes a
value as a key. `get_key_value` is the target's effective value of a property in
that form (a transform component reads the node's local transform), so a caller
can read the value before it writes the key. `Animation_sampler_state`
snapshots one sampler and `Animation_state` all samplers and channels, for undo;
`remove_channels` serves the exclusivity resolution. `pack_property_value` is the property-value to sampler
packing. Tests: `test_animation_edit.cpp`.

An animation plays through the animated layer of the driven property
(`doc/erhe/property_system.md` D5), never over the value the item authored.
`Animation_sampler::apply` writes each sampled value with `set_animated_value`,
so the item reads the pose while what it authored stays readable underneath it
as the base (`Xformable::authored_parent_from_node_transform`,
`is_local_transform_animated` for the transform). Three rules follow, and every
serializer and every transform writer relies on them:

- A pose is not authored state: it is not a local value, a save never sees it,
  and it is not written back into the authored xformOp stack. The stack carries
  the base.
- Every serializer writes the base, whatever the playhead says: the USD and
  glTF writers read `authored_parent_from_node_transform()` for a transform and
  `get_animation_base_value()` for every other property, through
  `Camera::get_authored_projection()` and `Material::get_authored_values()` where
  they write a whole set. `get_value()` and the mirrors (`Light::get_intensity()`,
  `Camera::projection()`, `Material::get_values()`) hold the pose. An override of
  an instance is told by the authored transforms too.
- A transform written while the layer is present edits the base - the public
  setters route to the bridged properties, whose write goes below the layer -
  so a keyed edit during playback changes the authored pose and the next
  sampled frame still plays.

A copy of a posed item holds the authored state and no pose
(`doc/erhe/property_system.md` D10), so a duplicate, a paste and a prefab
instance stand where the item stands after a stop.

A pose is written one component at a time, so the per-component write only
stores. `Animated_layer_batch` is the one place that writes and drops the layer
of many properties: `write()` samples a channel, `release()` drops the layer of
one property, and `finish()` runs the world-transform update and
`handle_transform_update` once per node that had a transform component written
or released, when its transform is whole. A node with a released component runs
`handle_local_transform_written`, the tail of an authored write, since its
authored xformOp stack may have to take the base. A property that is no
transform component needs nothing beyond the write - `set_animated_value`
notifies its readers. `Descendant_update::immediate` brings the scenes of these
nodes up to date as well, so the nodes below them follow at once.

The editor plays through `Animation_evaluator` ("Animation evaluator").
It checks the targets of every animation in the scene, including ones
outside the active sequence, before starting physics
(`doc/editor/physics.md` "Animation and physics on one node"). The animation
transport works while physics runs. Editing waits for the last play to end
(`doc/editor/operations.md` "While a scene plays").
`Animation::apply(time)` and `Animation::clear_applied()` do the same for a
caller that has one animation and no arrangement.

Core glTF carries transform channels only; a channel driving any other
property is written in `ERHE_animation`
(`doc/gltf_extensions/ERHE_animation.md`).

glTF does not carry the stack (`doc/erhe/usd_compatibility_design.md` C1): a glTF
save writes the composed TRS, and a glTF scene has no stack to start with.

## Animation sequence

An `Animation_sequence` (`erhe_scene/animation_sequence.hpp`) places
animations on tracks along one time axis that starts at zero. An
`Animation_clip` is one placement: it names an `Animation` and holds no keys,
so every clip of an animation plays the same keys on the same targets. The
tracks and clips together are the `Animation_arrangement`;
`get_arrangement()` reads it, and a copy of it is the snapshot an undo entry
holds. Times are seconds in `float`, the unit of the sampler timestamps; a
caller whose playhead has another unit converts it before it asks.

A clip plays the source range `source_in` - `source_out` of its animation
`repeat_count` times at `speed`, forward or in reverse, so it is
`(source_out - source_in) * repeat_count / speed` long. A new clip takes the
keyed range the animation has at that moment; keys added later leave the range
as it is. `get_clip_local_time(clip, time)` is the one mapping from sequence
time to animation time. A seam between two repeats plays the first sample of
the repeat that starts there, the end plays the last sample, and a time outside
the clip gives the first or the last sample. A clip of one key has no length
and plays that key. `find_clip_local_time()` is the same mapping for an edit at
a time: it is empty outside the clip, and the end is inside.
`get_clip_sequence_time()` is the inverse, for a scrub in animation time. It
counts from the clip's start in either direction, gives the start or the end of
the clip for a time outside the source range, and of a repeated clip a time of
its first repeat.

`find_extended_source_out()` gives the `source_out` with which a clip reaches a
later time, for a clip that ends at the last key of its animation, runs forward
and plays once; a key made there makes that the last key, so the clip can be
extended again. `split_clip()` cuts a clip into two that touch and play what it
played; a repeated clip is cut where a repeat ends.

The sequence ends at `get_end_time()`: its `end_time` property, or the end of
its last clip when that is later.

A sequence holds no arrangement in which two clips write one property at one
time. `get_placement_refusal()` says why a clip may not take a place, in a text
that names both clips:

- clips of one track do not overlap, whatever they drive, muted ones included;
- clips on different tracks do not overlap when both animations drive one
  property of one target, unless the clip or the track of one is muted. A
  channel `get_animation_refusal()` has a text for drives nothing.

A clip owns the time from its start up to, not including, its end, and always
the moment it starts at, so a clip that starts at `Animation_clip::get_end_time()`
of its neighbor is accepted. `set_arrangement()` returns the refusal and
leaves the sequence unchanged. A write of one clip property asks the same
function through the property's object-level validation, so a Properties row,
MCP and an expression are refused with the same text. An expression on a clip
property follows its sources through every replacement of the clips: the sequence
resolves the expressions of the clips it takes over, so a read of a clip value
never changes the arrangement. The check runs at these
edits: whoever adds a channel to an animation that a clip places asks
`get_channel_placement_refusal()` before adding it.

The content of a scene file goes through `set_accepted_arrangement()`: it takes
the tracks and, in order, every clip that may join the ones before it, and
returns the refusals of the others. A loader hands the item and the clips over
apart, as a `Loaded_animation_sequence`, since the clips are judged only when
their animations have all their channels. `for_each_clip_file_value()` and
`set_clip_file_value()` are the values a file carries of a clip
(`doc/gltf_extensions/ERHE_sequences.md`, `doc/erhe/usd.md` "Animation and
sequence prims").

### Clip edits

`erhe_scene/animation_clip_edit.hpp` holds the edits of a drag: each takes the
place asked for and gives the nearest one the sequence accepts, with the clip in
the way as a `Clip_conflict` (both clip indices and, when they do not share a
track, the property both drive) and the refusal text.

- `get_free_time_range()` is the time around a clip up to the nearest clips it may
  not overlap. `find_exclusion()` says whether two clips may not overlap, wherever
  they are in time.
- `move_clips()` moves clips together, by tracks and by time. They keep their
  distances, and none starts before zero. When two of them may not overlap on the
  other tracks (those are not muted, say) they take the nearest tracks they can.
- `trim_clip()` moves one edge and keeps what the rest of the clip plays at each
  time. The start of a forward clip is its `source_in`, of a reversed one its
  `source_out`; the edge stops at the first or the last key. The end of a repeated
  clip changes `repeat_count`; its start is where `split_clip()` can cut, or whole
  repeats earlier, and free in the last repeat.
- `retime_clip()` moves one edge by `speed` alone.

An edge put at the time it has gives the clip back bit for bit, and a place that
touches another clip is rounded to the side the sequence accepts.

`set_arrangement_changed_callback()` names the one function that runs after every
change of the arrangement, a write of a clip property included. The player of
the sequence sets it, and hands its evaluator the arrangement again.

`Scene.sequence` (`Scene::sequence_property`) is a weak reference to the sequence
the scene plays, one of its own content library, or none. The editor's
`Scene_animation` observes it (`doc/editor/editor.md` "Scene playback").

A clip refers to its animation weakly, as the scene's content library owns it.
A clip whose animation is gone, or that names none, keeps its place and its
length and drives nothing. Whoever removes an animation from a scene clears the
references of its clips, since an undo entry keeps the removed animation
alive.

`build_animation_lanes()` fills an `Animation_lanes` the caller owns: one
`Animation_lane` for each (target, property) that a clip drives, with its clips by
start time. Muted clips and channels that do not play are in no lane, and of
two channels of one animation on one property the last is the writer, as in
`Animation::apply`.

The clips are the sequence's property sub-objects
(`doc/erhe/property_system.md` section 4.32). A copy of a sequence has its own
tracks and clips and places the same animations.

## Animation evaluator

`Animation_evaluator` (`erhe_scene/animation_evaluator.hpp`) shows an
arrangement at a time on the targets of its clips. It holds a copy of the
arrangement and its lanes, and runs on the main thread.

`evaluate(time)` gives each lane one value:

- inside a clip, the clip's sample;
- in a gap, the last sample of the clip before it when that clip's `after` is
  `hold`; else the first sample of the clip after it when that clip's `before`
  is `hold`; else the authored value, for which the animated layer is dropped.
  The time before the first clip and the time after the last one are gaps with
  one neighbor.

"First" and "last" are in the order the clip plays, so a reversed clip holds the
end of its source range in front of it. A lane with a writer is written by every
call, also when the sample is the one it wrote before: an edit that adopted the
pose has dropped the layer in between, and the next evaluation covers it again.
Nothing is written while nobody calls. `evaluate_properties()` does the same for
some properties of one item. `clear()` drops the layer of every lane and keeps
the lanes. `evaluate()` allocates nothing.

The lanes are derived state. Whoever changes the arrangement, or the channels or
keys of an animation it places, calls `set_arrangement()` after the change; the
channels are read by index, so no evaluation runs between the two. The call
builds the lanes again, and a property that lost its lane - a removed or muted
clip, a removed channel, a channel whose target was let go - shows its authored
value again at once, while the other lanes keep their pose. The evaluator then
holds no reference to the item.

`make_preview_arrangement(animation)` is the arrangement that plays one
animation alone: one clip that starts at time zero with a source range from zero
to the last key, so the sequence time is the animation time. It holds on both
sides, which is what the sampler does outside its keys. An animation with keys
before zero has its clip start at the first key.

## Instance overrides

`instance_override.hpp` owns what an override of a prefab instance item is
(`doc/erhe/usd_compatibility_design.md` X2, `doc/erhe/property_system.md` D33): a local
value of a serializable, non-bridged, non-computed property without an
expression, a local transform that differs from the template counterpart's, or
a material bound to a primitive of the item's mesh that differs from the one
the counterpart's primitive at the same index binds. The name is structure and
is never an override. The walk starts at the
referencing item (the carrier): its children are the arcs' clones of the
target prims, and every item below one that names a counterpart
(`Dependency_object::get_reference`) is instance content - an item that names
none was parented under the carrier by hand and is reported by neither
collector.

`collect_instance_override_items` reports the items, for a writer that reads
the values in its own file format (`erhe::usd`);
`collect_instance_overrides` reports the same set with the values read out as
qualified name / D16 text pairs, the transform as a matrix plus the authored
xformOp stack, and a material binding as the path of the material item, so it
survives the items it came from - that form is what `erhe::gltf` writes, what
a file reader produces, and what `apply_instance_overrides` puts back on a
freshly attached instance. Both take an `Instance_flag_overrides`: `collect`
adds the flags of the user that differ from the counterpart's, `ignore` is for
an instance that the editor seals, whose flags are the seal.

An override path is the path the file's own composition gives the item, so it
skips the extra level erhe keeps at every carrier it crosses, not only at the
one it starts at: USD composes an arc's content directly under the referencing
prim, while erhe keeps the arc's target clone as a level of its own
(`doc/erhe/usd_compatibility_design.md` X1). `apply_instance_overrides` therefore
resolves a path one segment at a time: among the direct children of an
ordinary item, and at the carrier it starts at and at every item along the way
that is itself a carrier, one level down through each clone first and among
the carrier's own children after. The referencing prim and the clone of its
target are one prim in the composed stage, so a prim authored beside the clone
has the same composed path as one inside it and both forms resolve - which is
also what makes the path `collect_instance_overrides` spells, naming the clone
level the item tree has, reach the item again. A carrier
is a prim holding a composition arc (`doc/erhe/item.md`, "Composition arcs"),
which `erhe::Typed::has_composition_arcs()` answers on any prim. An empty path is the
carrier's own clone. This is the shape a real asset has: a referencing prim
whose target references another file in turn, with the override authored at
the path USD composes (`over "geo" { over "default" { over "Body" } }`).

A value's name is resolved by `find_override_property_target`. An applied API
schema's attributes are attached properties of the prim itself
(`doc/erhe/property_system.md` section 4.23), so a name qualified with the
registering class's name (`Draw_mode.card_geometry`) resolves on the item
through `find_override_property`: USD authors such a schema's attributes on
the prim, and so does erhe. A prim need hold no value of the group yet -
`prepend apiSchemas` in a variant block is what makes the schema present, and
an opinion naming one of its values is authored on the prim as any other value
is. Every name resolves on the item itself.

A binding that covers one group of facets rather than the whole mesh is an
entry of its own whose relative path ends in the name of the group, the way a
USD GeomSubset is a prim below its mesh; the group of a primitive is named by
the primitive's geometry, which the importer names `<mesh name>.<subset
name>`. Applying a binding resolves its path below the carrier first (a path
a file authors starts at the arc's target prim, which is the clone the carrier
holds) and then from the carrier's ancestors, with the extra level an instance
keeps treated as transparent: USD composes an arc's content directly under the
referencing prim, while erhe keeps the target clone as a level of its own
(`doc/erhe/usd_compatibility_design.md` X1).

## Draw mode description

`draw_mode_description.hpp` owns `erhe::scene::Draw_mode_description`, the
format-neutral plain-data record of one prim's `UsdGeomModelAPI`: the draw
mode, the apply flag, the card geometry and visibility, the six card texture
paths, the draw-mode color and the extents hint, each with the flag that says
whether the file authored it. The three enumerations spell USD's tokens
verbatim (`c_str` / `*_from_string`, and one `Enum_info` table each for the
property registration of the prim that holds them), so a value travels
as that token wherever it travels as text. The header holds plain data and the
enumerator tables and nothing else; the mapping is the "Draw modes" table of
`doc/erhe/usd_compatibility.md`, the reader and writer are `erhe::usd`, and what
the record draws is the editor's.

## Node systems

`node_system.hpp` owns `erhe::scene::INode_system`, the interface a per-scene
owner of node runtime state implements. A node value group - the
attached properties one class registers on `Node`, keyed on one of them
(`doc/erhe/property_system.md` section 4.23) - states what the user authored;
the objects that exist because of it (a physics body, a card proxy mesh, a
layout solve registration, the mesh a geometry graph bakes) are owned by one
system per group per scene. The
system keeps its record per node in a container keyed by `Node*`, holds no
`shared_ptr` to a node, and erases the record in `on_node_unregistered`, so a
scene close releases what it holds without a `close_scene` subscription.

A system is added to a scene with `Scene::add_node_system` and removed with
`Scene::remove_node_system`; the list holds non-owning pointers, so the system
is owned by whoever created it - the editor's `Scene_root` for the groups it
serves, the `Scene` itself for a group of its own: `Layout_system`
(`layout_system.hpp`, `doc/erhe/layout.md`), the layout nodes of the scene
with their effective container values, driven by the key property
`Layout.type` and run once per frame by `Scene::update_layouts()`; and
`Lod_system` (`lod_system.hpp`, "Level of detail control" below). Both
`add_node_system` and `remove_node_system` are called while no notification is
being delivered and no other thread can reach the scene (the constructor and
the destructor of the host): the list is walked in place without a lock. A
callback may therefore write values of the same scene, which reaches the
systems again on the same thread, and may lock the host's `item_host_mutex`.

The scene drives a system from three change sites:

1. `Scene::register_node` / `unregister_node` call `on_node_registered` /
   `on_node_unregistered`, where the system tests the group's key property and
   creates or erases its record. A node that already carries the feature gets
   its record when it enters a scene.
2. Every value of the group is registered with
   `erhe::scene::node_system_property_changed` as its
   `Property_metadata::property_changed`; it finds the node's scene and calls
   `on_values_changed` on each of its systems. A change of the key property
   creates or destroys the record.
3. `Xformable::handle_flag_bits_update` calls `on_node_active_changed` when
   the derived `erhe::Item_flags::active` bit moves, so the system takes the
   node's subtree out of rendering, picking and simulation with it.

Tests: `src/erhe/scene/test/test_node_systems.cpp`,
`test_layout_system.cpp` and `test_lod_system.cpp`.

## Level of detail control

The `Lod` value group (`lod.hpp`, `doc/erhe/property_system.md` section 4.29)
states how the meshes at and below a node pick their level of detail
(`doc/plans/lod.md`): `Lod.apply_lod` is the key, and `mode` (`automatic` |
`forced` | `off`), `forced_level`, `bias`, `min_level` and `max_level`
inherit. `resolve_lod(node)` is the `Lod_data` record that applies to a mesh:
its own effective values when it or an ancestor carries the key, the default
record otherwise.

`Lod_system` (`lod_system.hpp`), owned by each `Scene` and added to it like
`Layout_system`, keeps the effective record of every mesh that resolves to a
non-default one, keyed by `Node*`. It resolves a mesh when the mesh enters the
scene, when a value of the group changes on it (an inherited value reaches each
node below whose effective value moved through that node's own notification,
`doc/erhe/property_system.md` R8), and for the whole subtree when the key
changes on a node, since the key does not inherit. When a mesh's record
changes - and only then - it calls
`Scene_host::on_mesh_lod_changed(mesh, record)`, which is how the record
reaches the draw lists without `erhe::scene` seeing them
(`doc/erhe/draw_list_renderer.md` R1c). A mesh leaving the scene drops its
record on both sides; its re-entry resolves it again. Nothing runs per frame,
and the draw path never walks the hierarchy.

Reparenting a mesh inside one scene re-resolves it only through the inherited
values whose effective value moved; a reparent that changes only whether a
carrier lies above the mesh is not seen until the next change of the group on
the mesh.

## Transform observers

`transform_observer.hpp` owns `erhe::scene::Transform_observer_token` and the
per-prim `Transform_observer_list` behind it. A part that has to follow
one prim's world transform without being an item in the scene subscribes with
`Xformable::add_transform_observer(callback)` and keeps the returned token; the
callback runs from `Xformable::handle_transform_update`, so every transform
writer (a tool, a parent node, animation, undo, MCP, the propagation pass)
reaches it. The token unsubscribes on destruction or `release()` and is safe
when the prim dies first, which is what lets a subscriber name its prim by
`weak_ptr` and keep nothing of a closed scene alive.

A prim nobody follows carries a null list pointer and costs one test per
transform update; a prim with observers costs the calls alone, since the
notification allocates nothing. A callback may release its own token or add an
observer to the same prim - an observer added during a notification is first
called by the next one - and must not write the transform of the prim it
observes. A clone gets no observers.

The subscribers are `editor::Frame_controller` (the fly camera's 6DOF pose,
`doc/editor/tools.md`) and `editor::Four_view` (the camera links,
`doc/editor/four_view.md`). Tests:
`src/erhe/scene/test/test_transform_observers.cpp`.

## Physics description

`physics_description.hpp` owns `erhe::scene::Physics_description`, the
format-neutral plain-data record of a scene file's physics content: implicit
shapes, physics materials, collision filters, joint descriptions, per-node body
descriptions (motion / collider / trigger / joint) and export-only
`synthesized_colliders` (colliders a writer places on child nodes it
synthesizes: compound shape children, non-Y shape axes, non-node wrapper
scales). It holds plain data only - glm and std types plus `shared_ptr`
references into the parsed node set - and names no physics engine type.

The glTF reader fills it from KHR_implicit_shapes + KHR_physics_rigid_bodies
and the USD reader fills it from UsdPhysics; the editor performs all mapping
between this record and `erhe::physics` / `Node_physics`, in both directions
(`doc/erhe/khr_physics_rigid_bodies_support.md`,
`doc/erhe/usd_compatibility_design.md` P1). It lives in `erhe::scene` because both
readers and the editor's export builder need it and `erhe::usd` does not link
`erhe::gltf`.

## Potentially visible sets

`pvs_database.hpp` owns `erhe::scene::Pvs_database`, the plain-data
potentially visible set (PVS) database of a scene (`doc/editor/pvs.md`): which baked draw entries can be seen from each cell of a
uniform grid. It holds no GPU objects and has no per-frame API; its GPU
copy and its consumer live in `erhe::scene_renderer`. It is in
`erhe::scene` because `erhe::gltf` reads and writes it (the asset-root
extension `ERHE_pvs` of a Scene item, `doc/erhe/gltf.md` "PVS items", and
the PVS item) and already links this library.

- `Pvs_header`: `version`, the scene's `scene_id`, the grid (`grid_origin`,
  `cell_size`, `cell_counts`), `page_size` (cells per page axis, 1 to 4,
  default 4), the bake parameters (`Pvs_bake_parameters`, among them the
  `Pvs_bake_method`: `sampled`, the union of id captures from points in
  each cell, not conservative, or `disocclusion`) and the bake's duration.
- `Pvs_column`: one baked entry, the column of its bit. Its identity is the
  mesh node's glTF uid and the mesh primitive index; it records the world
  transform (12 floats, the 3 rows of the 4 columns of `world_from_node`)
  and world bounds (6 floats) the bake saw, and `transform_hash`, 64-bit
  FNV-1a over those 18 floats' bits (`compute_pvs_transform_hash()`), which
  the staleness check compares against. `make_pvs_world_transform()`,
  `make_pvs_world_bounds()` and `compute_pvs_transform_hash(world_from_node,
  world_aabb)` are the one extraction the bake and the draw lists'
  staleness rule both use.
- Static content: `is_static_shape(mesh)` (`mesh.hpp`) is false for a mesh
  whose vertices move relative to its node (skinned, or with a wind
  response). It is the one predicate of the bakes: the PVS bake gives such
  a mesh no column and the draw lists register it untracked
  (`doc/editor/pvs.md` D3), and the lightmap baker and the world-space bake
  of prepared assets leave it out (`doc/editor/lightmap_baking.md`,
  `doc/editor/world_space_bake.md`). The editor's pointer pick asks it too:
  the CPU raytrace leaves such a mesh to the ID render
  (`doc/editor/rendering.md` "ID renderer").
- Cell index `x + dims.x * (y + dims.y * z)`; `find_cell(position)` gives
  the cell of a world position or nullopt outside the grid.
- Pages: cells are grouped into pages of `page_size`^3 cells, the storage
  unit and the unit of GPU residency and streaming
  (`doc/erhe/draw_list_renderer.md` Q6 "PVS resident set and page
  table"). The page table
  (`Pvs_page_entry`, 16 bytes: `word_offset`, reserved, `cells_with_pvs`)
  has one entry per page; `page_of_cell()` and `local_cell()` locate a
  cell. A page with no cell holding a PVS is not stored
  (`page_not_stored`). The bits are the stored pages back to back, each
  `page_size^3 * words_per_cell` words with its cells dense; a cell without
  a PVS in a stored page holds all-ones words. So every lookup is
  conservative without a sentinel: `is_column_visible(cell, column)` is
  true for a cell without a PVS, in a page that is not stored, or outside
  the grid. `has_cell_pvs()` and `is_page_stored()` read the page table;
  `get_page_words()`, `get_cell_words()`, `is_column_visible()` and
  `get_cell_pvs_size()` read the bits, `count_pvs_words()` counts a cell's
  words.
- The bits: a database holds them for its life, unchanged after the
  constructor (from a bake, or from the PVS item a Scene item names), so
  every read is a plain copy from any thread with no lock.
  `read_page_words()` and `read_cell_words()` copy one stored page's or
  cell's words (the PVS page streamer's worker uploads pages with the
  former); `get_bits()` is the whole array. `get_bits_hash()` is the bits'
  FNV-1a, computed once by the constructor. The glTF writer (the PVS item)
  and the MCP cell diagnostics read through them.
- `find_column(uid, primitive_index)`: the identity-to-column lookup, a hash
  map built once by the constructor; `untracked_column` for an identity the
  bake did not see.
- `validate()` checks consistency (bake method, grid, page table, bits size, hashes,
  padding bits, all-ones cells); a parser calls it before constructing.
- State: a database is created `ready`; `mark_stale()` turns it `stale`
  once (any thread, mutex-guarded) and reports whether it did. `absent` is
  the state of a scene without a database. Only a rebake returns to ready.

The editor's `Scene_root` owns the scene's database
(`set_pvs_database()` / `get_pvs_database()` / `mark_pvs_stale()`, which
announce state changes with `Pvs_state_changed_message`), `Pvs_baker`
bakes it (`doc/editor/renderers.md`) and MCP `get_pvs_status` reports it.

## Public API
- Create a `Scene`, add nodes with `register_node()`, attach meshes/cameras/lights.
- Call `scene.update_node_transforms()` each frame to propagate world transforms.
- Use `Node::set_parent_from_node()` / `set_world_from_node()` to position nodes.
- `Camera::projection_transforms(viewport)` returns clip-from-world matrices.
- `Animation_evaluator::evaluate(time)` drives the animated properties of any item from keyframe data.

## Dependencies
- erhe::item (Item, Hierarchy, Unique_id)
- erhe::hash (FNV-1a of the PVS transform hash)
- erhe::file (`Positional_file_reader`: PVS page reads by range)
- erhe::primitive (Primitive, Material)
- erhe::raytrace (IGeometry, IInstance, IScene -- for CPU raytrace picking)
- erhe::math (Viewport, Aabb)
- glm

## Notes
- Transform updates use a global serial number to avoid redundant recomputation; the counter is mutex-protected, since the geometry workers that build brush previews write node transforms beside the main thread.
- `get_mesh(item)` answers the one-mesh case: the item when it is a `Mesh`, else its first `Mesh` child. `get_camera(item)` and `get_light(item)` answer the same question for a `Camera` and a `Light`. `for_each_mesh_child(item, callback)` visits every `Mesh` child and allocates nothing, so per-frame code can use it. `set_prim_parent(prim, parent)` makes any `Xformable` a child prim keeping its LOCAL transform - `Xformable::set_parent` preserves the WORLD transform, which would give a prim created at the origin a local transform cancelling its new parent's; `set_mesh_parent(mesh, parent)` is the name the mesh call sites spell it with.
- Mesh layers use a `Layer_id` (uint64) and flag bits for filtering during rendering.
