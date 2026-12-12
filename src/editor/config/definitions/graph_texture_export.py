from erhe_codegen import *

# What an Export does with the graph textures bound to material slots
# (doc/editor/prepared_assets.md "Export settings", D5 of doc/plans/mango_texture_compression.md).
enum("Graph_texture_export",
    value("prepare", 0, short_desc="Each bound bake is encoded to the target's block format and written as a Texture item; no graph textures"),
    value("load", 1, short_desc="The graph textures, their bindings and the images they sample are written; the device bakes and compresses them at its first start"),
    underlying_type=UInt,
)
