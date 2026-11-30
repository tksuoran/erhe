from erhe_codegen import *

# What a Terrain tool dab does to the heights, the surface map or the color layer (doc/editor/terrain.md "Terrain tool").
enum("Terrain_brush_operation",
    value("raise",   0, short_desc="Raise: strength metres per second up"),
    value("lower",   1, short_desc="Lower: strength metres per second down"),
    value("smooth",  2, short_desc="Smooth: toward the mean of the 3 x 3 neighbourhood"),
    value("flatten", 3, short_desc="Flatten: toward the height under the stroke's first dab"),
    value("paint",   4, short_desc="Paint: the palette entry, where the brush weight passes one half"),
    value("spray",   5, short_desc="Spray: blend toward the palette entry at the spray strength"),
    value("unpaint", 6, short_desc="Unpaint: back to the rule, where the brush weight passes one half"),
    value("smudge",  7, short_desc="Smudge: carries a brush-sized patch of heights along the drag, picking up the ground at the strength"),
    value("material_smooth", 8, short_desc="Material Smooth: the material weights toward the mean of the 3 x 3 neighbourhood"),
    value("material_smudge", 9, short_desc="Material Smudge: carries a brush-sized patch of material weights along the drag"),
    # 10 - 12 were the walkability operations, which the Navigation Paint tool's polygon paint replaced; a saved one reads as the default.
    value("tint",              13, short_desc="Tint: the ground color under the brush toward the Tint Color at the spray strength"),
    value("wet",               14, short_desc="Wet: the wetness under the brush up at the spray strength"),
    value("dry",               15, short_desc="Dry: the wetness under the brush down at the spray strength"),
    underlying_type=UInt,
)
