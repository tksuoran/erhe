from erhe_codegen import *

# The Terrain tool's brush (doc/editor/terrain.md "Terrain tool").
struct("Terrain_tool_config",
    version=8,
    short_desc="Terrain Tool",
    long_desc="The Terrain tool's brush operations of the two mouse buttons, radius, strength, falloff, palette entries of the two buttons, spray strength, brush shape, smudge patch anchor, whether a height stroke moves the content standing on the terrain and the tint color.",
    developer=False,
    fields=[
        field("operation", EnumRef("Terrain_brush_operation"), added_in=1, default="Terrain_brush_operation::raise", short_desc="Left Operation", long_desc="The left button: raise, lower, smooth, flatten or smudge the heights under the brush, paint, spray, unpaint, material smooth or material smudge its surface map, mark walkable, mark blocked or clear the walkability of its samples, or tint, wet or dry its color layer."),
        field("right_operation", EnumRef("Terrain_brush_operation"), added_in=3, default="Terrain_brush_operation::lower", short_desc="Right Operation", long_desc="The right button: one of the operations of the left button."),
        field("radius",    Float,                              added_in=1, default="20.0f", short_desc="Radius",   long_desc="Meters: the brush radius on the terrain (0.5 - 200, and at most 256 sample spacings of the terrain)."),
        field("strength",  Float,                              added_in=1, default="5.0f",  short_desc="Strength", long_desc="Raise and lower: metres per second; smooth and flatten: the share per second; smudge: the pickup rate per second of the carried patch's cells toward the heights under them (0.01 - 100)."),
        field("falloff",   Float,                              added_in=1, default="0.5f",  short_desc="Falloff",  long_desc="The share of the radius over which the brush weight falls from 1 to 0 (0 - 1); 0 is a hard edge."),
        field("entry",          Int,   added_in=2, default="0",    short_desc="Left Palette Entry",  long_desc="The palette entry the left button's paint and spray put on the surface (0 - 7)."),
        field("right_entry",    Int,   added_in=3, default="1",    short_desc="Right Palette Entry", long_desc="The palette entry the right button's paint and spray put on the surface (0 - 7)."),
        field("spray_strength", Float, added_in=2, default="1.0f", short_desc="Spray Strength", long_desc="Spray: full blends per second at brush weight 1; material smooth: the share per second; material smudge: the pickup rate per second of the carried patch's cells toward the weights under them; tint, wet and dry: full ranges per second at brush weight 1 (0.01 - 10)."),
        field("shape", EnumRef("Terrain_brush_shape"), added_in=4, default="Terrain_brush_shape::sphere", short_desc="Brush Shape", long_desc="Sphere: a sample's brush weight is of its 3D distance from the brush centre on the terrain, so a cliff above or below the centre is left out; circle: of its horizontal distance."),
        field("patch_anchor", EnumRef("Terrain_smudge_patch_anchor"), added_in=4, default="Terrain_smudge_patch_anchor::sample_grid", short_desc="Anchor Smudge Patch to Samples", long_desc="Smudge and material smudge carry a brush-sized patch of samples. Sample grid: the patch lies on the sample nearest the brush centre and moves in whole samples, so nothing is resampled and a still brush changes nothing; brush centre: the patch lies on the centre and is read and written by bilinear interpolation, so it follows motion below a sample, and a still brush off the grid blurs slightly."),
        field("move_content", Bool, added_in=6, default="true", short_desc="Move Content", long_desc="A height stroke's end moves the content meshes standing on the terrain under it by the rise under each one's origin, in the stroke's undo entry; off, the content stays where it is."),
        field("tint_color", Vec3, added_in=7, default="1.0f, 1.0f, 1.0f", short_desc="Tint Color", long_desc="Tint: the color the ground's base color is multiplied by, linear 0 - 1 per channel; white takes a tint off."),
    ],
)
