from erhe_codegen import *

# The Navigation Paint tool (doc/editor/navigation.md "Painting").
struct("Navigation_paint_config",
    version=1,
    short_desc="Navigation Paint Tool",
    long_desc="The Navigation Paint tool's area of each mouse button and its brush radius.",
    developer=False,
    fields=[
        field("operation",       EnumRef("Navigation_paint_area"), added_in=1, default="Navigation_paint_area::walkable", short_desc="Left Operation",  long_desc="The area the left button gives the navigation polygons under the brush: walkable, blocked or steep."),
        field("right_operation", EnumRef("Navigation_paint_area"), added_in=1, default="Navigation_paint_area::blocked",  short_desc="Right Operation", long_desc="The area the right button gives the navigation polygons under the brush: walkable, blocked or steep."),
        field("radius",          Float,                            added_in=1, default="1.0f",                            short_desc="Radius",          long_desc="Meters: every polygon with a point within this horizontal distance of the pointer is painted (0 - 50); 0 paints the polygon under the pointer."),
    ],
)
