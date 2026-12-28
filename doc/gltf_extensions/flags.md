# Persistent Item flag names

Stability: mostly stable

Several `ERHE_*` extensions carry erhe `Item_flags` as a JSON array of
names (`"flags"`, `"mesh_flags"`). Names, never raw bit values: bit
positions are not stable across erhe versions. Writers emit only names
from this set; readers ignore unknown names (so the set can grow) and
apply the listed set exactly - a listed flag is enabled, an unlisted
persistent flag is disabled, flags outside this set are untouched.

Defined names (source of truth:
`src/erhe/gltf/erhe_gltf/gltf_item_flags.cpp`):

```
no_message
no_transform_update
transform_world_normative
show_in_ui
show_debug_visualizations
shadow_cast
lock_viewport_selection
lock_viewport_transform
visible
invisible_parent
render_wireframe
render_bounding_volume
content
id
tool
brush
controller
rendertarget
expand
lock_edit
show_in_developer_ui
exclude_from_prefab
lightmapped
ik_lock
bone
lock_translation_x
lock_translation_y
lock_translation_z
lock_rotation_x
lock_rotation_y
lock_rotation_z
lock_scale_x
lock_scale_y
lock_scale_z
navigation_seed
pass_through
foliage
foliage_animation
```

`bone` is the authored skeleton-bone flag
(`doc/plans/rigging/skeleton_editing.md` R1): a node listed with it is a
bone whether or not a skin lists it.

`navigation_seed` is an editor flag: the node's origin is a navigation
seed (`doc/editor/navigation.md` "Seeds").

Deliberately absent: transient presentation state (`selected`,
`hovered_*`, `negative_determinant`, `affects_shadow`) and the
structurally handled `import_root`.

## User flags

A flag that only the user sets (`Property_flags::is_user_flag()`: `lock_edit`,
the other locks, `ik_lock`, `bone`, `foliage_animation`) is kept on every kind
of item that a scene file holds. A node has it in the full `flags` list above.
Every other item has a `user_flags` array, which is written only when a flag is
set:

| Item | Place of `user_flags` |
|---|---|
| material, texture, animation, skin | [`ERHE_item_flags`](ERHE_item_flags.md) |
| style, physics material, collision filter, physics joint settings, library folder, the scene | [`ERHE_scene`](ERHE_scene.md) |
| brush | [`ERHE_brushes`](ERHE_brushes.md) |
| Graph Texture, Graph Mesh | [`ERHE_node_graphs`](ERHE_node_graphs.md) |
| animation sequence | [`ERHE_sequences`](ERHE_sequences.md) |
| item of a prefab instance | the `overrides` of [`ERHE_node`](ERHE_node.md), when it differs from the template's |

`user_flags` holds the names of the flags that are set, and says nothing about
the other flags. A reader sets the listed ones after the values of the item and
warns about a name that it does not know.
