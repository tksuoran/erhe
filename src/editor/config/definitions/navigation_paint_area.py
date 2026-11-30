from erhe_codegen import *

# The area a Navigation Paint tool button gives the polygons under the brush (doc/editor/navigation.md "Painting").
enum("Navigation_paint_area",
    value("walkable", 0, short_desc="Mark Walkable: the polygons are walkable, reachable when the flood from the seeds reaches them"),
    value("blocked",  1, short_desc="Mark Blocked: the polygons have no island, are never reachable and no query finds them"),
    value("steep",    2, short_desc="Mark Steep: the polygons are steep ground, drawn but never reachable"),
    underlying_type=UInt,
)
