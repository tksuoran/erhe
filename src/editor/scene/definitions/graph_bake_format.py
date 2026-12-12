from erhe_codegen import *

# The version of the texture graph bakes the editor keeps on the GPU
# (doc/editor/graph_texture.md "Bake format").
enum("Graph_bake_format",
    value("uncompressed", 0, short_desc="Uncompressed"),
    value("native_compressed", 1, short_desc="Native Compressed"),
    underlying_type=UInt,
)
