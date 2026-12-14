from erhe_codegen import *

# How a buffer that leaves the choice to the scene evaluates its input
# (doc/editor/texture_graph.md "Faster and exact evaluation").
enum("Graph_evaluation",
    value("faster", 0, short_desc="Faster"),
    value("exact",  1, short_desc="Exact"),
    underlying_type=UInt,
)
