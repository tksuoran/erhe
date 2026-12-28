# ERHE_sequences

Stability: experimental

## Contributors / status

erhe project. Draft vendor extension (`doc/erhe/scene.md` "Animation sequence").

## Dependencies

Written against glTF 2.0. Listed in `extensionsUsed` only.

## Scope

**Asset root** extension, naming animations by index.

## Overview

The animation sequences of the file (`doc/erhe/scene.md` "Animation
sequence"): tracks of clips, each clip one placement of an animation. A
reader without the extension sees the animations alone. `ERHE_scene`
`sequence` names the one the scene plays.

## JSON layout

```json
"extensions": {
  "ERHE_sequences": {
    "version": 1,
    "sequences": [
      {"name": "Main",
       "properties": {"frame_rate": "24", "loop": "Repeat"},
       "tracks": [{"name": "Body", "muted": false}],
       "clips": [
         {"track": 0, "animation": 0,
          "properties": {"name": "", "start": "0", "source_in": "0.25", "source_out": "1.5",
                         "speed": "1", "direction": "Forward", "repeat_count": "1",
                         "before": "Hold", "after": "Hold", "muted": "false"}}
       ]}
    ]
  }
}
```

| Field | Type | Meaning |
|---|---|---|
| `version` | integer | 1 |
| `sequences[].name` | string | the name of the item |
| `sequences[].properties` | object | its local property values, name to text, as the `properties` map of `ERHE_node` |
| `sequences[].style` | string | the reference path of the style it uses; absent without one |
| `sequences[].user_flags` | array | the flags the user has set on it ([flags.md](flags.md) "User flags"); absent without one |
| `sequences[].tracks` | array | `name` and `muted` of each track |
| `sequences[].clips` | array | the clips, in placement order |
| `clips[].track` | integer | index into `tracks` |
| `clips[].animation` | integer | index into the core `animations`; absent for a missing animation |
| `clips[].properties` | object | every value of the clip but the animation, name to text |

The index is what tells two animations of one name apart, and a rename does
not reach it. A float is written in its shortest form that reads back to the
same bits.

## Writing (erhe)

Every sequence the caller hands over is written, in that order. A clip value
that an expression drives is written as the value it has. An animation that a
clip places is written also when the file can hold none of its channels, so the
clip keeps its reference.

## Loading (erhe)

`parse_gltf` gives each sequence in `Gltf_data::sequences`, with its arrangement
beside it: whether two clips may overlap depends on the channels of their
animations, which are complete only after the caller made
`Gltf_data::unresolved_animation_channels`. The caller then asks
`Animation_sequence::set_accepted_arrangement()`, which takes the tracks and, in
order, every clip that may join the ones before it. The clips left out are named
in one warning per sequence.

An entry keeps its index whatever it holds. A clip without a `track` or
`properties` is dropped, an animation index the file does not have loads as a
missing animation, and a value that does not parse keeps its default; a warning
counts them per sequence. A `version` other than 1 makes the loader ignore the
extension.

## Schema

[`schema/ERHE_sequences.schema.json`](schema/ERHE_sequences.schema.json)
