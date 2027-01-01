"""res/editor/graphs/demo/region_booleans.json: two outlines, a rounded rectangle and a circle that moves over it, and their union,
difference, intersection and xor side by side as plates on the ground, with the area of each."""

from .common import COLUMN, Case, Demo, Demo_author

SIZE = (1.2, 0.8)      # of the rectangle, in meters
TOP = 0.08             # height of a plate
# On the ground: the two outlines on the left, the circle over the rectangle, and the four results in two rows right of them.
OPERANDS, LEFT, RIGHT, BACK, FRONT = -2.9, -0.1, 2.7, -1.2, 1.2
# The canvas: the outlines, the four operations below each other, a plate of each, the outputs.
SOURCE, MOVED, OPERATION, PLATE, RESULT = COLUMN, 2 * COLUMN, 3 * COLUMN + 60, 4 * COLUMN + 120, 5 * COLUMN + 180
ROW = 330              # from one operation to the next


def author_region_booleans(editor):
    demo = Demo_author(editor, "Region booleans", first="region_rectangle")
    demo.image_zoom = 0.62
    radius = demo.value((0, 2 * ROW),       "radius", "float", 0.42, "Radius of the circle", (0.1, 0.8), "m")
    move_x = demo.value((0, 2 * ROW + 170), "move x", "float", 0.45, "The circle's center from that of the rectangle, along X", (-1.6, 1.6), "m")
    move_y = demo.value((0, 2 * ROW + 340), "move y", "float", 0.25, "The circle's center from that of the rectangle, away from the viewer", (-1.2, 1.2), "m")
    corner = demo.value((0, 0),             "corner", "float", 0.1,  "Corner radius of the rectangle", (0.0, 0.4), "m")

    a = demo.place(demo.first, (MOVED, 0), size_x=SIZE[0], size_y=SIZE[1], edge_name="a")
    demo.link(corner, a, "corner radius")
    circle = demo.add("region_circle", (SOURCE, 2 * ROW), edge_name="b")
    demo.link(radius, circle, "radius")
    b = demo.add("region_transform", (MOVED, 2 * ROW))
    for source, pin in ((circle, "region"), (move_x, "x"), (move_y, "y")):
        demo.link(source, b, pin)

    plates = demo.plate_group((PLATE, -2 * ROW))
    shown = {"a": demo.plate((PLATE, -2 * ROW), plates, a, (OPERANDS, 0.0, 0.0), 0.75 * TOP),
             "b": demo.plate((PLATE, -ROW), plates, b, (OPERANDS, 0.0, 0.0), TOP)}
    places = {"union": (LEFT, BACK), "difference": (RIGHT, BACK), "intersection": (LEFT, FRONT), "xor": (RIGHT, FRONT)}
    for row, (operation, (x, z)) in enumerate(places.items()):
        combined = demo.add("region_boolean", (OPERATION, row * ROW), operation=operation)
        demo.link(a, combined, "a")
        demo.link(b, combined, "b")
        shown[operation] = demo.plate((PLATE, row * ROW), plates, combined, (x, 0.0, z), TOP)

    # In the order of the pins: the meshes, then the areas.
    for row, (name, plate) in enumerate(shown.items()):
        demo.result((RESULT, (row - 2) * ROW), name, "geometry", (plate, "plate"))
    for row, (name, plate) in enumerate(shown.items()):
        demo.result((RESULT + COLUMN, (row - 2) * ROW), f"{name} area", "float", (plate, "area"))
    return demo


CLOSED = {"closed": True, "genus": 0, "component_count": 1}


DEMO = Demo(
    author_region_booleans,
    materials={"a": {"base_color": [0.16, 0.36, 0.75]}, "b": {"base_color": [0.85, 0.42, 0.10]}, "union": {"base_color": [0.20, 0.55, 0.35]},
               "difference": {"base_color": [0.16, 0.36, 0.75]}, "intersection": {"base_color": [0.55, 0.30, 0.70]}, "xor": {"base_color": [0.85, 0.70, 0.15]}},
    eye=[0.0, 6.6, 4.6], target=[0.0, 0.0, 0.3],
    cases=[
        # The areas are those of the outlines as polygons within the chord error: a little under 0.96 - (4 - pi) * 0.1^2 and pi * 0.42^2.
        Case("defaults", {},
             {"a area": 0.95121, "b area": 0.55329, "union area": 1.22271, "difference area": 0.66943, "intersection area": 0.28179, "xor area": 0.94093},
             {"a": CLOSED, "b": CLOSED, "union": CLOSED, "difference": CLOSED, "intersection": CLOSED, "xor": {"closed": True, "genus": 0, "component_count": 2}}),
        Case("inside", {"radius": 0.25, "move x": 0.0, "move y": 0.0},
             {"b area": 0.19603, "union area": 0.95121, "difference area": 0.75518, "intersection area": 0.19603, "xor area": 0.75518},
             {"union": CLOSED, "difference": {"closed": True, "genus": 1, "component_count": 1}, "intersection": CLOSED,
              "xor": {"closed": True, "genus": 1, "component_count": 1}}),
        Case("apart", {"move x": 0.0, "move y": -0.95},
             {"union area": 1.50450, "difference area": 0.95121, "intersection area": 0.0, "xor area": 1.50450},
             {"union": {"closed": True, "genus": 0, "component_count": 2}, "difference": CLOSED, "xor": {"closed": True, "genus": 0, "component_count": 2}},
             [("Extrude Region", "The region is empty")], empty=["intersection"]),
    ])
