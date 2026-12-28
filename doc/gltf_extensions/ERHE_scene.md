# ERHE_scene

Stability: mostly stable

## Scope

**Scene** extension. Optional (`extensionsUsed` only).

## Overview

Marks a file as an erhe-authored scene and carries per-scene editor state.
Its presence in `extensionsUsed` is the discriminator between "open as a
full erhe scene" and "import as an asset": scene saves always write it,
plain interchange exports never do.

- `ambient_light`: the effective scene ambient light color as four numbers,
  the fourth `0` (erhe #237). The load reads the first three and makes them
  the scene item's local value.
- `properties`: the scene item's local property values as a name to text
  map, the form of `ERHE_node` `properties` (the registered properties of
  `erhe::scene::Scene` by name, `doc/erhe/property_system.md` section 4.20).
  The map is the item's COMPLETE local set: on load a value the
  `ambient_light` field above made local that the map does not name is
  cleared again, so an ambient color held by a style is still style-held
  after a reload. Written even when empty, which is what tells a reader
  that the file carries the map; a file without it (written before the map
  existed) leaves `ambient_light` local.
- `style` (optional): the name of the style item the scene uses
  (`doc/editor/style_library.md` D3), assigned after `styles` below has
  created every style of the file. Omitted when the scene uses none.
- `sequence` (optional): the animation sequence the scene plays, an index into
  `ERHE_sequences` `sequences`. The `properties` map leaves the property out.
  Omitted when the scene names none.
- `user_flags` (optional): the flags the user has set on the scene item
  ([flags.md](flags.md) "User flags"). An entry of `styles`,
  `physics_materials`, `physics_joints` and `library_folders` has the same
  member for its item.
- `enable_physics`: whether the scene owns a physics world.
- `editor_asset` (optional): the path of the scene's editor asset relative
  to the file (`doc/plans/prepared_assets.md` R2.2;
  `doc/editor/prepared_assets.md` "Locations"), written by Save Scene; an
  open of the file and an Export that reads it as a prefab source or a
  material container look for the editor asset there first. A prepared file
  and a Scene item carry none.
- `settings` (optional): the settings of the scene and per-scene editor
  data as a `Scene_settings` JSON object
  (the erhe_codegen schema in
  `src/editor/scene/definitions/scene_settings.py`; a group that is absent
  takes the editor settings of the editor that opens the file). The data fields are the
  scene id, the lightmap tile overrides, the variant selections and
  `export_settings` (`Scene_export_settings`, what Export writes
  the scene with: the LOD request, the world-space bake switch and its
  instancing mode, the potentially visible set bake grid `pvs_region_min` /
  `pvs_region_max` / `pvs_cell_size` (`doc/editor/pvs.md` D2),
  `texture_supercompression`, `raytrace_bvh` and `navigation`, the
  navigation mesh settings (`doc/editor/navigation.md` "Settings"); null or absent when the
  scene has none, `doc/editor/prepared_assets.md` "Export settings"). A v1
  `settings` object carries the three PVS fields at its top level; the
  import moves them into `export_settings`. Omitted entirely when every
  field has its default.
- `styles` (optional): the content library's style items
  (`doc/editor/style_library.md` D4): `name` and `properties` (the style's local
  values as a name to text map, the form of `ERHE_node` `properties`,
  keyed by qualified name such as `Material.roughness` or `Light.color`;
  omitted when empty), and `style` (optional), the name of the style that
  style uses itself (`doc/erhe/property_system.md` D25 style chain; omitted
  when it uses none). A `target` member of older files is ignored. The
  styles are loaded before anything that names a style, and a `style`
  member is assigned after every entry of the array exists, so the order
  inside the array does not matter. Omitted when the library has no
  styles.
- `physics_materials` (optional): one entry per `KHR_physics_rigid_bodies`
  `physicsMaterials` entry, by index (the KHR entries carry no name):
  `name` and `properties` (the material's local property values as a
  name to text map, the form of `ERHE_node` `properties`; the registered
  properties of `Physics_material` by name, so the erhe-only
  `linear_damping`, `angular_damping`, `wind_receptivity` and `density`
  have their carrier here). The map is the material's complete local
  set: on load, a value the KHR entry carried (friction, restitution, a
  combine mode) that the map does not name is cleared again, so a
  material that inherits it from its folder or style still does after a
  reload. Omitted when the file has no physics materials.
- `physics_joints` (optional): one entry per `KHR_physics_rigid_bodies`
  `physicsJoints` entry, by index (a `PhysicsJoint` carries no name):
  `name` and `properties` (the joint-settings item's local property values
  as a name to text map, the form of `ERHE_node` `properties`; the
  registered properties of `Physics_joint_settings` by name, the eleven
  per-axis limit and drive values of each of the six degrees of freedom).
  The map is the item's complete local set: on load, a value the KHR entry
  carried that the map does not name is cleared again, so an axis value the
  item inherits from its folder or takes from a style still does after a
  reload. This is also where a joint-settings item's name lives, since the
  KHR entry has no name field. Omitted when the file has no joints.
- `collision_filter_names` (optional): the names of the
  `KHR_physics_rigid_bodies` `collisionFilters` entries, by index, so the
  content library's collision filters keep their names across a save and
  reload. Omitted when the file has none.
- `collision_filter_user_flags` (optional): the user flags of the collision
  filters, an array of names per filter, by index. Omitted when no filter has
  one.
- `library_folders` (optional): where the scene's content-library resources
  sit in the scene tree (`doc/editor/content_library_folders.md` D5), parents before
  their children. Each entry has `path` (the prim's slash-separated path from
  the scene root as the nodes of the file have it; empty for the root), `properties` (the prim's local
  property values as a name to text map, the form of `ERHE_node`
  `properties`; omitted when empty), `items` (the names of the resources
  directly under the prim; omitted when empty) and `style` (the name of the
  style item the prim uses; omitted when none). A folder outside the content
  library is a node of the file (`ERHE_node` `prim_class` `"Scope"`): like
  any other such prim it has an entry only when it holds a resource, and its
  values, style and flags are in `ERHE_node`. A `path` whose first component
  names a resource kind's scope (`Materials`, `Brushes`, ...) is a scope path:
  the load creates the scopes it names. Any other `path` names a prim of the
  scene tree - an `Xform`, a `Mesh`, a `Scope` - and the load
  resolves it against the nodes of the file after they exist, never creating one. A
  resource no entry names loads into its kind scope, so an entry for a
  bare kind scope is written only for its `user_flags`, which it has alone.
  A node below a folder of the library has no place in the file, and the save
  names it in its lost content. Omitted when
  every resource sits under its kind scope and no such scope has a flag.

## JSON layout

```json
{
    "ambient_light": [0.1, 0.1, 0.12, 0],
    "properties": {"ambient_light": "0.1 0.1 0.12"},
    "style": "Ambience",
    "enable_physics": true,
    "settings": {
        "post_processing": false,
        "clear_color": [0, 0, 0, 1]
    },
    "styles": [
        {"name": "Metal", "properties": {"Material.metallic": "1"}},
        {"name": "Brushed metal", "properties": {"Material.roughness": "0.34 0.2"}, "style": "Metal"}
    ],
    "physics_materials": [
        {"name": "Rubber", "properties": {"restitution": "0.8", "linear_damping": "0.1"}}
    ],
    "physics_joints": [
        {"name": "Hinge", "properties": {"rot_z_limit": "limited", "rot_z_limit_min": "-0.785398"}}
    ],
    "collision_filter_names": ["Debris"],
    "library_folders": [
        {"path": "Materials/Metals", "properties": {"visible": "false"}, "items": ["Gold", "Copper"], "style": "Brushed metal"},
        {"path": "Brushes/Platonic Solids", "items": ["Cube", "Octahedron"]},
        {"path": "Panel/Looks", "items": ["Panel Paint"]},
        {"path": "Bound Box", "items": ["Box Paint"]}
    ]
}
```

## Load semantics

Consumed by the Open-Scene path when constructing the `Scene_root`.
Importing a file that carries `ERHE_scene` as an ASSET into an existing
scene ignores everything but `library_folders` - an import must not change
the target scene's settings, while the imported library entries keep their
folders. In both paths the folders are placed after every library entry of
the file exists; on an import a folder that already exists keeps its
property values and flags, and a listed item name the category does not hold is logged and skipped.

## Schema

[schema/ERHE_scene.schema.json](schema/ERHE_scene.schema.json)
(the `settings` object is validated by the erhe_codegen `Scene_settings`
schema, not duplicated here)
