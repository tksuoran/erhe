# erhe glTF vendor extensions (`ERHE_*`)

Stability: mostly stable

erhe persists full editor scenes as single glTF files (process and parts:
[`../scene_serialization.md`](../editor/scene_serialization.md); the design record:
[`../gltf_scene_roundtrip.md`](../editor/gltf_scene_roundtrip.md)).
Editor state that core glTF 2.x cannot express is carried in the vendor
extensions specified here. Conventions shared by all of them:

- Every `ERHE_*` extension is **optional**: files list them in
  `extensionsUsed` only, never `extensionsRequired`, so any glTF loader can
  open a saved scene and see the plain render content.
- Item flags serialize as **name lists** (never raw bit values - erhe flag
  bit positions are not stable across versions). Unknown names are ignored
  on load. The persistent flag name set is defined in
  [`flags.md`](flags.md).
- Floats are written in shortest-round-trip decimal form.
- Cross-references use **glTF indices within the same asset** (node index,
  material index, mesh index); names appear only inside node-graph JSON.
  `ERHE_animation` targets are the exception: they name the target's `uid`.
- The `ERHE_` prefix is registered (to be registered) in the Khronos glTF
  registry `extensions/Prefixes.md`.

Presence of `ERHE_scene` in `extensionsUsed` marks a file as an
erhe-authored scene (the editor opens it as a full scene instead of
importing it as an asset).

A scene file carries authoring data alone (R1.1 of
`../plans/prepared_assets.md`). The derived data of a scene - prepared mesh
cores, their colocation, GPU vertex streams, raytrace BVHs, LOD chains, raw
block textures, the potentially visible set - is held in the items of its
editor asset and prepared assets, whose formats `../erhe/gltf.md` describes
("Mesh items" and the sections after it); they are not glTF file extensions,
and a glTF file parse reads none of them.

| Extension | Attaches to | Carries |
|---|---|---|
| [`ERHE_geometry`](ERHE_geometry.md) | mesh primitive | polygon rings + full geogram attribute dump (bit-exact geometry) |
| [`ERHE_mesh_lod`](ERHE_mesh_lod.md) | mesh primitive | draft: the primitive's LOD request (the settings of the chain to generate) |
| [`ERHE_node`](ERHE_node.md) | node | node Item flags, mesh-prim Item flags |
| [`ERHE_camera`](ERHE_camera.md) | camera | full erhe projection, exposure, shadow range, Item flags |
| [`ERHE_light`](ERHE_light.md) | node (light-carrying) | cast_shadow, infinite_range, Item flags |
| [`ERHE_curve`](ERHE_curve.md) | node (Curve prim) | the curve path: control points with handles and kinds, closed |
| [`ERHE_physics_joint`](ERHE_physics_joint.md) | node (KHR joint-carrying) | Joint prim name, Item flags, local values (active) |
| [`ERHE_material`](ERHE_material.md) | material | roughness_y, bxdf_model, blending_mode, brushed-metal fields |
| [`ERHE_scene`](ERHE_scene.md) | scene | per-scene settings, ambient light, enable_physics |
| [`ERHE_brushes`](ERHE_brushes.md) | asset root | brush library (geometry via unreferenced meshes) |
| [`ERHE_node_graphs`](ERHE_node_graphs.md) | asset root | procedural texture / mesh node graphs + bindings |
| [`ERHE_collections`](ERHE_collections.md) | asset root | named node collections (item tags) |
| [`ERHE_animation`](ERHE_animation.md) | asset root | animation channels core glTF cannot carry: any registered property with a keyframe form |
| [`ERHE_sequences`](ERHE_sequences.md) | asset root | the animation sequences: tracks and clips that place the animations |
| [`ERHE_texture_properties`](ERHE_texture_properties.md) | asset root | draft: per-image texture properties (transfer function, normal encoding, mipmap generation, wrap) |
| [`ERHE_item_flags`](ERHE_item_flags.md) | asset root | draft: the flags the user has set on materials, images, animations and skins |
| [`ERHE_asset_reference`](ERHE_asset_reference.md) | top-level object (materials first) | proxy for a definition in another glTF file ({file, uid}) |

JSON schemas live in [`schema/`](schema/); each `*.schema.json` validates
the extension's JSON value (the object stored under the extension name in
`"extensions"`).

Writer / reader: `src/erhe/gltf/erhe_gltf/gltf_fastgltf.cpp` (library-domain
extensions: animation, sequences, item_flags, geometry, node, camera, light, curve, material, the prepared mesh data
(including the LOD chains),
texture_ktx2, texture_properties, pvs) and
`src/editor/parsers/gltf_extensions_export.cpp` /
`gltf_extensions_import.cpp` (editor-domain extensions: physics, scene,
layout, rig, brushes, node_graphs, collections). Legacy carriers (`erhe_flags`
node extras, material extras) remain parsed for one transition period but
are no longer written.
