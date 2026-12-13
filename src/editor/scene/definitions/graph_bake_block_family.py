from erhe_codegen import *

# The block family of the compressed texture graph bakes, where the device
# samples it (doc/editor/graph_texture.md "Bake format").
enum("Graph_bake_block_family",
    value("automatic", 0, short_desc="Automatic"),
    value("bc", 1, short_desc="BC"),
    value("astc_4x4", 2, short_desc="ASTC 4x4"),
    underlying_type=UInt,
)
