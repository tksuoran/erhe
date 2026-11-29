from erhe_codegen import *

# Where Smudge and Material Smudge lay their carried patch at each dab (doc/editor/terrain.md "Terrain tool").
enum("Terrain_smudge_patch_anchor",
    value("sample_grid",  0, short_desc="Sample grid: on the sample nearest the brush centre, moving in whole samples"),
    value("brush_center", 1, short_desc="Brush centre: on the centre itself, read and written by bilinear interpolation"),
    underlying_type=UInt,
)
