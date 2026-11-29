from erhe_codegen import *

# What a Terrain tool dab does to the heights or the surface map (doc/editor/terrain.md "Terrain tool").
enum("Terrain_brush_operation",
    value("raise",   0, short_desc="Raise: strength metres per second up"),
    value("lower",   1, short_desc="Lower: strength metres per second down"),
    value("smooth",  2, short_desc="Smooth: toward the mean of the 3 x 3 neighbourhood"),
    value("flatten", 3, short_desc="Flatten: toward the height under the stroke's first dab"),
    value("paint",   4, short_desc="Paint: the palette entry, where the brush weight passes one half"),
    value("spray",   5, short_desc="Spray: blend toward the palette entry at the spray strength"),
    value("unpaint", 6, short_desc="Unpaint: back to the rule, where the brush weight passes one half"),
    value("smudge",  7, short_desc="Smudge: toward a carried height that follows the height under the brush centre at the strength"),
    value("material_smooth", 8, short_desc="Material Smooth: the material weights toward the mean of the 3 x 3 neighbourhood"),
    value("material_smudge", 9, short_desc="Material Smudge: the material weights toward carried weights that follow those under the brush centre"),
    underlying_type=UInt,
)
