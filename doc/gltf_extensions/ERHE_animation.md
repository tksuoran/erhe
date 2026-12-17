# ERHE_animation

Stability: experimental

## Contributors / status

erhe project. Draft vendor extension (`doc/erhe/scene.md` "Animation playback").

## Dependencies

Written against glTF 2.0 and the glTF 2.1 unique IDs. Listed in
`extensionsUsed` only.

## Scope

**Asset root** extension, naming animations by index. It sits on the asset
root for the reason `ERHE_texture_properties` does: fastgltf passes generic
extensions through for the asset, scenes, nodes, cameras, materials, meshes
and primitives, not for animations or their channels.

## Overview

A core glTF channel animates the translation, rotation or scale of a node.
This extension carries every other channel of an erhe animation: one that
drives any registered property with a keyframe form (a light's intensity, a
material's base color, an item's visibility, the scene's ambient light). Its
keys are an ordinary sampler of the core animation, which a core channel may
share.

Transform channels stay core channels, so a reader without the extension
plays them and ignores the rest. Two kinds of transform channel are not
valid core channels and are carried here: a second channel on the same node
and component, and one whose `CUBICSPLINE` sampler has a single key.

## JSON layout

```json
"animations": [
  {"name": "Dusk",
   "channels": [{"sampler": 2, "target": {"path": "translation"}}],
   "samplers": [{"input": 0, "output": 1},
                {"input": 2, "output": 3, "interpolation": "STEP"},
                {"input": 4, "output": 5, "interpolation": "STEP"}]}
],
"extensions": {
  "ERHE_animation": {
    "version": 1,
    "animations": [
      {"animation": 0, "placeholder_sampler": 2, "channels": [
        {"sampler": 0, "target": {"uid": "8kQ2mB0xYt4LrW7c"}, "property": "intensity"},
        {"sampler": 1, "target": {"uid": "Zp3nV6aHs9DkE1uG"}, "property": "visible"}
      ]}
    ]
  }
}
```

| Field | Type | Meaning |
|---|---|---|
| `version` | integer | 1 |
| `animations` | array | one entry per animation that needs one |
| `animations[].animation` | integer | index into the core `animations` |
| `animations[].placeholder_sampler` | integer | the animation's last sampler, present when the animation has no core channel of its own ("Placeholder") |
| `animations[].start_time`, `animations[].end_time` | number | individually optional authored preview bounds in seconds |
| `animations[].channels` | array | the channels; empty for an animation that has none |
| `channels[].sampler` | integer | index into the animation's `samplers` |
| `channels[].target` | object | exactly one of `uid`, `scene`, `path` |
| `target.uid` | string | the `uid` of a node or a material of this file |
| `target.scene` | integer | index into `scenes`, 0: the scene item itself |
| `target.path` | string | the reference path of an item the file has no `uid` for, in the form the object references of `ERHE_node` `properties` use: a library item other than a material, or a material that is an `ERHE_asset_reference` proxy |
| `channels[].property` | string | the registered property by the name the target addresses it by, as in the `properties` map of `ERHE_node`: the plain name, or `<owner>.<name>` for an attached or secondary property |

## Samplers

The output accessor is `FLOAT` with the type of the property's component
count:

| Property type | Accessor type |
|---|---|
| bool, int, float, double, enumeration | `SCALAR` |
| vec2, ivec2 | `VEC2` |
| vec3, ivec3 | `VEC3` |
| vec4, ivec4, quaternion (x, y, z, w) | `VEC4` |

`STEP`, `LINEAR` and `CUBICSPLINE` (in-tangent, value, out-tangent per key)
mean what they mean in core glTF. A bool, integer or enumeration holds the
previous key whatever the interpolation. Keys are written as the floats the
animation holds, so they survive a save bit for bit.

## Placeholder

Core glTF requires at least one channel and one sampler in an animation. An
animation without a core channel is written with one more sampler, its last
(a single zero `VEC3` key at time 0), and one channel that uses it, with
path `translation` and no target `node`. Core glTF has readers ignore a
channel without a target node. `placeholder_sampler` names that sampler; a
reader of this extension drops it and the channel.

## Writing (erhe)

The exporter writes a channel when its target is in the file. Channels on
content outside the export, without a target, or with keys that do not fit
their property are named in one warning per animation and stay in the scene;
an animation whose channels are all skipped is written when a sequence
places it ([`ERHE_sequences`](ERHE_sequences.md)) or when it has an authored
preview bound. An empty animation is written as well.

## Loading (erhe)

A legacy file without playback bounds starts with a range that covers zero
through ten seconds and its imported keys. The loaded bounds stay fixed
when keys change.

`parse_gltf` makes the `uid` channels. A `scene` or `path` target exists
only in the scene the content enters: `Gltf_data::unresolved_animation_channels`
hands those channels to the editor, which makes them after the file's items
are in the scene (a `scene` channel of an imported file drives the scene it
is imported into). A `path` target is looked up in that scene by the rule of
the other references written as a path (the object references of `ERHE_node`
`properties`): a text holding `/` is a path from the scene's root, and a text
that is no path or matches none is an item name. The scene is the one the
file is imported into, with the content it already had, so a path can find an
item that did not come from the file. The channels of an animation follow its core channels, in
file order.

A channel is made for every property whose type has an accessor type above.
One on a property that erhe does not declare animatable is made too: it is
written back by a save and does not play, and one warning per animation names
each such property once (`doc/erhe/scene.md` "Animation playback").
A target that does not exist, a property the target does not have, a type
with no keyframe form and a sampler that does not fit are named in one
warning per animation; the other channels load. A file loaded as an asset
container enters no scene: its `scene` and `path` channels are lost and named
in the same form. Malformed entries are
counted in a warning; a `version` other than 1 makes the loader ignore the
extension.

## Schema

[`schema/ERHE_animation.schema.json`](schema/ERHE_animation.schema.json)
