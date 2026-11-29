from erhe_codegen import *

# What a Terrain tool brush weight is a function of (doc/editor/terrain.md "Terrain tool").
enum("Terrain_brush_shape",
    value("sphere", 0, short_desc="Sphere: the 3D distance from the brush centre on the terrain"),
    value("circle", 1, short_desc="Circle: the horizontal distance from the brush centre"),
    underlying_type=UInt,
)
