from erhe_codegen import *

# What a Terrain tool dab does to the heights (doc/editor/terrain.md "Terrain tool").
enum("Terrain_brush_operation",
    value("raise",   0, short_desc="Raise: strength metres per second up"),
    value("lower",   1, short_desc="Lower: strength metres per second down"),
    value("smooth",  2, short_desc="Smooth: toward the mean of the 3 x 3 neighbourhood"),
    value("flatten", 3, short_desc="Flatten: toward the height under the stroke's first dab"),
    underlying_type=UInt,
)
