from erhe_codegen import *

# The Terrain tool's brush (doc/editor/terrain.md "Terrain tool").
struct("Terrain_tool_config",
    version=1,
    short_desc="Terrain Tool",
    long_desc="The Terrain tool's brush operation, radius, strength and falloff.",
    developer=False,
    fields=[
        field("operation", EnumRef("Terrain_brush_operation"), added_in=1, default="Terrain_brush_operation::raise", short_desc="Operation", long_desc="Raise, lower, smooth or flatten the heights under the brush."),
        field("radius",    Float,                              added_in=1, default="20.0f", short_desc="Radius",   long_desc="Meters: the brush radius on the terrain (0.5 - 200, and at most 256 sample spacings of the terrain)."),
        field("strength",  Float,                              added_in=1, default="5.0f",  short_desc="Strength", long_desc="Raise and lower: metres per second; smooth and flatten: the share per second (0.01 - 100)."),
        field("falloff",   Float,                              added_in=1, default="0.5f",  short_desc="Falloff",  long_desc="The share of the radius over which the brush weight falls from 1 to 0 (0 - 1); 0 is a hard edge."),
    ],
)
