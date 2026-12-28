# ERHE_item_flags

Stability: experimental

## Contributors / status

erhe project. Draft vendor extension (`doc/erhe/gltf.md` "Item flags").

## Dependencies

Written against glTF 2.0. Listed in `extensionsUsed` only.

## Scope

**Asset root** extension, naming materials, images, animations and skins by
index. fastgltf passes generic extensions through for the asset, scenes,
nodes, cameras, materials, meshes and primitives, not for images, animations
and skins, and one table holds the flags of all four kinds.

## Overview

The flags that the user has set, for example `lock_edit`, on the items of the
content library that a glTF array holds. [flags.md](flags.md) "User flags"
names the flags and tells where the other kinds of item have theirs. Only an
item with such a flag has an entry, and a scene without one has no extension.

## JSON layout

```json
"extensions": {
  "ERHE_item_flags": {
    "version": 1,
    "materials":  [{"material": 2, "user_flags": ["lock_edit"]}],
    "images":     [{"image": 0, "user_flags": ["lock_edit"]}],
    "animations": [{"animation": 1, "user_flags": ["lock_edit"]}],
    "skins":      [{"skin": 0, "user_flags": ["lock_edit"]}]
  }
}
```

| Field | Type | Meaning |
|---|---|---|
| `version` | integer | 1 |
| `materials`, `images`, `animations`, `skins` | array | one entry per item with a flag; absent without one |
| `material`, `image`, `animation`, `skin` | integer | index into the glTF array of the same name |
| `user_flags` | array of strings | the flags that are set |

## Writing (erhe)

A scene save writes it, a plain glTF export does not. A material that another
file defines (`ERHE_asset_reference`) has no entry: its flags are in its own
file.

## Loading (erhe)

`parse_gltf` sets the flags after every value of the item; a texture gets them
when its image becomes a texture. An entry without a valid index or flag list is
skipped and counted in a warning; a `version` other than 1 makes the loader
ignore the extension.

## Schema

[`schema/ERHE_item_flags.schema.json`](schema/ERHE_item_flags.schema.json)
