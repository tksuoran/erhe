# ERHE_node

Stability: mostly stable

## Scope

**Node** extension. Optional (`extensionsUsed` only).

## Overview

Carries the erhe Item state of a node that core glTF cannot express:

- `flags`: the node's persistent Item flags as a name list (see
  [flags.md](flags.md)). Migrates the legacy `erhe_flags` node extras
  (which carried only `exclude_from_prefab`); the extras remain parsed for
  older files, this extension wins when both are present.
- `properties`: the node's local property values as a name to text map
  (`doc/erhe/property_system.md` D14): the registered properties of `Node`
  by name, attached properties (D3) by their qualified
  `<owner>.<name>`, such as the `Layout.*` container values and per-child
  layout hints, and the other item classes'
  values the node holds for the prims below it (D30, `Light.color`)
  by the same qualified form. Enumerations travel as their labels; an
  object reference travels as the referenced item's name and is resolved
  in the scene once the file's items exist (`doc/erhe/property_system.md`
  D28), so a node-held `Node_physics.physics_material` names a physics
  material the same file's `KHR_physics_rigid_bodies` array defines. The
  item-level properties of every node travel here by their plain names:
  `visible`, `purpose` and `active`. `active`
  (`doc/erhe/usd_compatibility_design.md` X2) is USD's prim `active` metadatum -
  `"active": "false"` takes the node and its whole subtree out of
  rendering, picking, simulation and every consumer that walks content,
  and dims the row in the item tree. The subtree effect is derived from
  the values of the node and its ancestors, so it is never written; only
  the node's own value is.
- `property_node_refs` (optional): the glTF node index of the item each
  node-naming object-reference value of `properties` names, by the same
  qualified property name, e.g. `{"Ik.pole_target": 12}`. An object
  reference travels in `properties` as a path, which names the item in the
  scene the file was saved from; the index names the copy this file
  carries, so it is what the reader resolves - the path alone resolves
  against a different tree once the file is imported below an import root,
  or once a node of the path is renamed. Written for a reference whose
  target is a node of this file (a target elsewhere, such as a content
  library item, travels by path alone); an index the file has no node for
  is logged and resolves nothing. The reader applies these before
  `properties` and `flags`, so a seal the flags carry lands after them, and
  then leaves the path form of the same name unresolved.
- `style` (optional): the name of the style item the node uses
  (`doc/editor/style_library.md` D4), one of the scene's `ERHE_scene` `styles`;
  emitted only when the node has a style. Assigned on load once the
  styles exist; an unknown name is logged and assigns nothing.
- `prim_class` (optional): the erhe prim class of a node without a glTF
  payload that implies its type (`doc/erhe/usd_compatibility_design.md` C5).
  A `"Scope"` or `"Typed"` carries no transform. The writer gives it the
  identity transform and composes the transform that reached it into its
  children. A `"Mesh"` keeps its transform and children, and loads with
  empty geometry for the bound graph to populate.
- `prim_type_name` (optional): the USD `typeName` token a `Typed` prim
  carries, empty for a typeless `def`. Written for `"prim_class":
  "Typed"` only - a `Scope` names its own token.
- `arcs` (optional): the composition arcs of the prefab instance the node
  carries, in their order (`doc/erhe/item.md` "Composition arcs"). The
  `externalAsset` of a glTF 2.1 node names one file and no part of it, so this
  member is written when the instance has several arcs, or one that says more
  than its file. `externalAsset` is then the asset of the first arc, which is
  all that a reader without this member takes, and the reader of the member
  takes the arcs from it alone. One entry per arc:
  - `external_asset`: index into the root `externalAssets`. Two arcs into one
    file name the same entry.
  - `prim_path` (optional): the prim of a USD file, for example
    `/World/Chair`; absent for the default prim of the file and for a glTF
    file. A file can be named by its own prims this way.
  - `kind` (optional): `reference` (the default) or `payload`, which a USD
    save writes back.
  - `variants` (optional): the variants the arc selects in its target, each
    with the `path` of the prim below the target (empty for the target), the
    `set_name` and the `variant_name`.

  An entry without a valid `external_asset` is skipped with a warning, and an
  unknown `kind` is read as a reference with a warning. An arc whose file does
  not load, or that would make a file contain itself, stays an arc of the
  instance without content, so that a save writes it again.
- `overrides` (optional): the sparse overrides the prefab instance the
  node carries holds (`doc/erhe/usd_compatibility_design.md` X2). A carrier node
  is written with what it is itself, for example a mesh, with `externalAsset`
  and with those children alone that no arc
  supplies - the referenced files supply the instance content - but a value the user changed inside
  the instance belongs to this file, and this is where it travels. One
  entry per item inside the instance that holds any; what an override is
  is stated once, in `src/erhe/scene/erhe_scene/instance_override.hpp`.
  - `path`: the item's path below the arc's target clone, in the erhe
    path form (`Hierarchy::get_path()`, names separated by `/`). The empty
    path is the target clone itself.
  - `target` (optional): which target clone the path starts at, an index over
    the targets of all arcs in their order (an arc into a glTF file has one
    per root node of the file); absent for 0. When the clone does not have the
    path, because the file of the arc has changed, the first one that has it
    takes the entry.
  - `properties`: the item's own local values, in the same name to text
    form `properties` above uses; `active` rides it like any other. A scene
    save adds the user flags ([flags.md](flags.md) "User flags") that differ
    from the template counterpart's, `"true"` or `"false"`, unless the editor
    seals the instance.
  - `transform` (optional): the item's local transform as 16 floats in
    erhe's column-major order, written only when it differs from the
    template counterpart's.
  - `material` (optional): the path of the material item the entry binds,
    in the same path form `path` uses, written only when the item's mesh
    binds a material the template counterpart's mesh does not. A binding
    that covers one group of facets rather than the whole mesh is an entry
    of its own whose `path` ends in the name of the group.
  - `material_index` (optional): the same material as an index into the
    `materials` of this file, written for a material that no arc supplies.
    The reader takes it before `material`, whose path is that of the scene the
    file was saved from.

  The reader records them and the editor applies them once every instance of
  the file has its content, also to a sealed glTF instance; a template reload re-reads the overrides off the clones
  and puts them back, so an edit inside an instance survives it.
- `mesh_flags` (optional): the persistent Item flags of the node's mesh
  prim. They ride the node because core glTF meshes have no erhe
  payload of their own and erhe `Mesh` prims are per node while glTF
  meshes are shareable.

## JSON layout

```json
{
    "flags": ["content", "visible", "show_in_ui"],
    "properties": {"active": "false", "Layout.align_y": "Stretch", "Light.color": "1 0.9 0.8", "Ik.pole_target": "rig/pole"},
    "property_node_refs": {"Ik.pole_target": 12},
    "prim_class": "Typed",
    "prim_type_name": "Cube",
    "style": "Warm lights",
    "arcs": [
        {"external_asset": 0, "prim_path": "/World/Robot", "variants": [{"path": "", "set_name": "color", "variant_name": "red"}]},
        {"external_asset": 1, "kind": "payload"}
    ],
    "overrides": [
        {"path": "arm", "properties": {"visible": "false"}, "transform": [1,0,0,0, 0,1,0,0, 0,0,1,0, 1,2,3,1]},
        {"path": "arm/plate", "target": 1, "properties": {"active": "false"}},
        {"path": "arm/plate/front", "properties": {}, "material": "Materials/Copper", "material_index": 3}
    ],
    "mesh_flags": ["content", "visible", "shadow_cast", "id", "show_in_ui"]
}
```

## Load semantics

The listed set is applied exactly: listed persistent flags are enabled,
unlisted persistent flags are disabled, unknown names are ignored. This
replaces the old fixed default flag sets the loader used to assign.

## Schema

[schema/ERHE_node.schema.json](schema/ERHE_node.schema.json)
