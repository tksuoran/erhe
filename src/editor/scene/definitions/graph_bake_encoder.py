from erhe_codegen import *

# The encoder of the compressed texture graph bakes, named by their item keys
# (doc/editor/graph_texture.md "Bake format"): the values stay as they are.
enum("Graph_bake_encoder",
    value("gpu", 0, short_desc="GPU"),
    value("cpu", 1, short_desc="CPU"),
    underlying_type=UInt,
)
