#!/usr/bin/env python3
"""Makes a shipped kit shape file (res/editor/kit_shapes/<id>.json) as an author does: in the Geometry Graph window's group
editing, through the editor's MCP tools, ending with Save As.

The file is the one the editor writes; this script never writes it. It is the starting point of a shape: once a file is
edited in the editor, the file is the original and the script's entry goes.

Usage: python3 scripts/kit_shape_author.py <shape id> [--output FILE] [--image PNG] [--editor PATH] [--cwd DIR]
"""

import argparse
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import editor_build  # noqa: E402
import prepared_asset_verify as pav  # noqa: E402

WINDOW = "Geometry Graph"
SEED = {"name": "seed", "type": "int", "default": 1, "min": 0, "max": 1000000, "description": "Random seed; equal seeds give equal meshes and equal derived values"}


class Shape_author:
    """The entered group of one shape. Nodes are added at a canvas position, links go (source, sink, pin name)."""

    def __init__(self, editor, label, part="box"):
        self.editor = editor
        editor.call("create_scene")
        editor.wait_idle()
        scene = editor.scene_names()[-1]
        editor.call("create_graph_mesh", {"scene_name": scene, "name": label})
        editor.wait_idle()
        editor.call("set_window_layout", {"placements": [{"window": WINDOW}]})
        # What becomes the group: a part shown as a mesh.
        self.pins = {}
        part_node, mesh, output = self.add(part), self.add("part_to_geometry"), self.add("output")
        self.link(part_node, mesh, "part")
        self.link(mesh, output, "in")
        group = editor.call("geometry_graph_group_selected", {"node_ids": [part_node, mesh], "label": label})["id"]
        editor.call("geometry_graph_group", {"action": "enter", "node_id": group})
        self.wait_layout()
        nodes = {node["type"]: node["id"] for node in self.nodes()}
        self.part, self.mesh, self.mesh_output = nodes[part], nodes["part_to_geometry"], nodes["group_output"]
        self.input_count = 0
        self.connector_count = 0
        self.handle_count = 0
        self.placed = {}
        self.image_zoom = 0.7

    def nodes(self):
        return self.editor.call("get_geometry_graph")["nodes"]

    def wait_layout(self):
        while self.editor.call("get_geometry_graph")["layout_pending"]:
            self.editor.wait_frames()

    def add(self, type_name, position=None, **parameters):
        node = self.editor.call("geometry_graph_add_node", {"type": type_name})
        node_id = node["id"]
        self.pins[node_id] = [pin["name"] for pin in node["inputs"]]
        if parameters:
            self.set(node_id, **parameters)
        if position is not None:
            self.placed[node_id] = position
        return node_id

    def set(self, node_id, **parameters):
        self.editor.call("geometry_graph_set_parameter", {"node_id": node_id, "parameters": parameters})

    def link(self, source, sink, pin):
        if sink not in self.pins:
            self.pins[sink] = [entry["name"] for entry in next(node for node in self.nodes() if node["id"] == sink)["inputs"]]
        self.editor.call("geometry_graph_connect", {"source_node_id": source, "source_slot": 0, "sink_node_id": sink, "sink_slot": self.pins[sink].index(pin)})

    def input(self, position, **parameters):
        self.input_count += 1
        return self.add("group_input", position, order=self.input_count - 1, **parameters)

    def length(self, position, name, description, default, range_, derive, scale="modules"):
        """A length in meters; derive is (min, max, step)."""
        return self.input(position, name=name, type="float", default=default, description=description, unit="m", min=range_[0], max=range_[1],
                          default_scale=scale, derive=dict(zip(("min", "max", "step"), derive)))

    def times(self, position, source, factor):
        node = self.add("math", position, operation=2, b=factor)
        self.link(source, node, "A")
        return node

    def connector(self, position, name, outward, up=(0.0, 1.0, 0.0), at=None, **parameters):
        """at is (axis, source node); without it the connector is at the origin."""
        node = self.add("connector", position, name=name, order=self.connector_count, outward=list(outward), up=list(up), **parameters)
        self.connector_count += 1
        if at is not None:
            self.link(at[1], node, at[0])

    def handle(self, position, parameter, side, span="centered", **parameters):
        self.add("handle", position, order=self.handle_count, parameter=parameter, side=side, span=span, **parameters)
        self.handle_count += 1

    def supply(self, position, connector, property_name, length=None, **parameters):
        """The value of the property over the connector: the length of a node, or a material slot."""
        node = self.add("supply", position, connector=connector, property=property_name, **parameters)
        if length is not None:
            self.link(length, node, "length")

    def save(self, path, image):
        self.wait_layout()  # the edits ask for the automatic layout; the places given are set after it
        for node_id, position in self.placed.items():
            self.editor.call("geometry_graph_set_node_layout", {"node_id": node_id, "position": list(position)})
        self.editor.wait_frames(3)
        if image:
            self.editor.call("geometry_graph_set_view", {"zoom": self.image_zoom})
            self.editor.wait_frames(5)
            self.editor.call("capture_screenshot", {"path": os.path.abspath(image)})
        self.editor.call("geometry_graph_group", {"action": "save_as", "path": os.path.abspath(path)})


def box_part(shape, across, up, deep, seed_y=1020):
    """The box of a shape that is one: centered on its base in x and z. Returns its reaches by side."""
    left, right = shape.times((320, -260), across, -0.5), shape.times((320, -130), across, 0.5)
    back, front = shape.times((320, 760), deep, -0.5), shape.times((320, 890), deep, 0.5)
    for source, pin in ((left, "low x"), (back, "low z"), (right, "high x"), (up, "high y"), (front, "high z")):
        shape.link(source, shape.part, pin)
    shape.input((0, seed_y), **SEED)
    shape.placed.update({shape.part: (640, -130), shape.mesh: (960, 290), shape.mesh_output: (1240, 290)})
    shape.set(shape.mesh_output, name="mesh")
    return {"-x": ("x", left), "+x": ("x", right), "+y": ("y", up), "-z": ("z", back), "+z": ("z", front)}


SIDES = {"-x": (-1.0, 0.0, 0.0), "+x": (1.0, 0.0, 0.0), "-y": (0.0, -1.0, 0.0), "+y": (0.0, 1.0, 0.0), "-z": (0.0, 0.0, -1.0), "+z": (0.0, 0.0, 1.0)}
ALL_SIDES = ["-x", "+x", "-y", "+y", "-z", "+z"]
FACE_HANDLES = (("+x", "centered"), ("-x", "centered"), ("+y", "from_base"), ("+z", "centered"), ("-z", "centered"))


def box_members(shape, connectors, lengths):
    """connectors is (name, side, more fields); lengths the inputs along x, y and z, each with its handles."""
    reaches = shape.reaches
    rows = ("-y", "+y", "+z", "-z", "-x", "+x")  # the top beside the height, so that its link crosses no node
    for name, side, fields in connectors:
        up = (0.0, 0.0, 1.0) if side in ("-y", "+y") else (0.0, 1.0, 0.0)
        shape.connector((640, 420 + 210 * rows.index(side)), name, SIDES[side], up=up, at=reaches.get(side), **fields)
    for i, (side, span) in enumerate(FACE_HANDLES):
        shape.handle((960, 620 + 70 * i), lengths["xyz".index(side[1])], side, span)


def author_block(editor):
    shape = Shape_author(editor, "Block")
    lengths = [shape.length((0, y), name, f"Size along {axis}", 1.0, (0.05, 64.0), (0.5, 3.0, 0.25))
               for name, axis, y in (("width", "X", -130), ("height", "Y", 260), ("depth", "Z", 760))]
    shape.reaches = box_part(shape, *lengths)
    output = shape.add(
        "shape_output", (960, -130),
        id="basic.block", kit="basic", display_name="Block",
        description="Box with its origin at the center of its base; tiles on the module grid.",
        tags=["obstacle", "walkable", "tiles", "size:1x1x1"], material_slots=["stone"], collision="box",
        mirror_planes=["x", "z"], seam_sides=ALL_SIDES
    )
    shape.link(shape.part, output, "mesh")
    box_members(shape, [("base", "-y", {}), ("top", "+y", {}), ("front", "+z", {}), ("back", "-z", {}), ("left", "-x", {}), ("right", "+x", {})],
                ("width", "height", "depth"))
    return shape


def author_wall(editor):
    shape = Shape_author(editor, "Wall")
    shape.image_zoom = 0.6
    lengths = [
        shape.length((0, -130), "length", "Size along X", 4.0, (0.1, 64.0), (1.0, 6.0, 0.5)),
        shape.length((0, 260), "height", "Size along Y", 1.0, (0.1, 32.0), (0.75, 1.25, 0.05), scale="wall_heights"),
        shape.length((0, 760), "thickness", "Size along Z", 0.25, (0.02, 4.0), (0.15, 0.4, 0.05), scale="meters")
    ]
    shape.reaches = box_part(shape, *lengths)
    length, height, thickness = lengths
    output = shape.add(
        "shape_output", (960, -130),
        id="architecture.wall", kit="architecture", display_name="Wall",
        description="Straight wall along X with its faces toward +Z and -Z; origin at the center of its base.",
        tags=["obstacle", "wall", "tiles", "size:4x1"], material_slots=["wall"], collision="box",
        mirror_planes=["x", "z"], seam_sides=ALL_SIDES,
        property_mappings=[{"property": "room.height", "target": "height"}, {"property": "child.length", "target": "length"},
                           {"property": "wall.material", "target": "wall"}, {"property": "wall.thickness", "target": "thickness"}]
    )
    shape.link(shape.part, output, "mesh")
    run = {"types": ["generic", "wall"]}
    box_members(shape, [("start", "-x", run), ("end", "+x", run), ("base", "-y", {"types": ["wall-floor"]}), ("top", "+y", {"types": ["generic", "rail"], "rail_end": "host"}),
                        ("front", "+z", {}), ("back", "-z", {})], ("length", "height", "thickness"))
    # What the walls of a run and the riders on the top take.
    y = 1100
    for connector in ("start", "end"):
        shape.supply((320, y),       connector, "wall.thickness", thickness)
        shape.supply((320, y + 80),  connector, "room.height",    height)
        shape.supply((320, y + 160), connector, "wall.material",  slot="wall")
        y += 240
    shape.supply((320, y),      "top", "wall.thickness", thickness)
    shape.supply((320, y + 80), "top", "child.length",   length)
    return shape


def author_cylinder(editor):
    shape = Shape_author(editor, "Cylinder", part="prism")
    shape.image_zoom = 1.0
    radius = shape.length((0, 0), "radius", "Radius", 0.5, (0.025, 32.0), (0.25, 1.5, 0.05))
    height = shape.length((0, 430), "height", "Size along Y", 1.0, (0.05, 64.0), (0.5, 3.0, 0.25))
    segments = shape.input((0, 170), name="segments", type="int", default=16, min=3, max=64, unit="count", description="Sides around the axis")
    shape.input((0, 600), **SEED)
    for source, pin in ((radius, "radius"), (height, "high y"), (segments, "segments")):
        shape.link(source, shape.part, pin)
    shape.placed.update({shape.part: (320, 0), shape.mesh: (640, 320), shape.mesh_output: (920, 320)})
    shape.set(shape.mesh, hard_edge_angle=45.0)
    shape.set(shape.mesh_output, name="mesh")
    output = shape.add(
        "shape_output", (640, 0),
        id="basic.cylinder", kit="basic", display_name="Cylinder",
        description="Upright cylinder around Y with its origin at the center of its base.",
        tags=["obstacle", "walkable", "size:1x1x1"], material_slots=["stone"], hard_edge_angle=45.0, default_shading="smooth",
        mirror_planes=["z"], detail_counts=[{"parameter": "segments", "least": 6}]
    )
    shape.link(shape.part, output, "mesh")
    shape.connector((320, 380), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    shape.connector((320, 590), "top", SIDES["+y"], up=(0.0, 0.0, 1.0), at=("y", height))
    # The radius across the top cap from the axis to the rim on +X.
    shape.handle((640, 600), "radius", "+x", "from_base", kind="line",
                 at=[{"unit": "bounds_share", "value": value, "parameter": ""} for value in (0.5, 1.0, 0.5)])
    shape.handle((640, 670), "height", "+y", "from_base")
    return shape


AUTHORS = {"basic.block": author_block, "architecture.wall": author_wall, "basic.cylinder": author_cylinder}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("shape", choices=sorted(AUTHORS), help="the shape to make")
    parser.add_argument("--output", help="the file (default: the shape's in res/editor/kit_shapes)")
    parser.add_argument("--image", help="a PNG of the graph on the canvas")
    parser.add_argument("--editor", default=editor_build.default_editor(), help="editor binary (relative to the repository root or absolute)")
    parser.add_argument("--cwd", default=pav.REPO_ROOT, help="working directory of the editor: its config/, res/ and logs/")
    args = parser.parse_args()
    output = args.output or os.path.join(pav.REPO_ROOT, "res", "editor", "kit_shapes", f"{args.shape}.json")
    os.makedirs(os.path.dirname(os.path.abspath(output)), exist_ok=True)
    editor = pav.Editor(args.editor if os.path.isabs(args.editor) else os.path.join(pav.REPO_ROOT, args.editor), args.cwd)
    try:
        AUTHORS[args.shape](editor).save(output, args.image)
    finally:
        editor.stop()
    print(output)
    return 0


if __name__ == "__main__":
    sys.exit(main())
