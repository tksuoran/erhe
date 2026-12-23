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

    def __init__(self, editor, label):
        self.editor = editor
        editor.call("create_scene")
        editor.wait_idle()
        scene = editor.scene_names()[-1]
        editor.call("create_graph_mesh", {"scene_name": scene, "name": label})
        editor.wait_idle()
        editor.call("set_window_layout", {"placements": [{"window": WINDOW}]})
        # What becomes the group: a part shown as a mesh.
        self.pins = {}
        box, mesh, output = self.add("box"), self.add("part_to_geometry"), self.add("output")
        self.link(box, mesh, "part")
        self.link(mesh, output, "in")
        group = editor.call("geometry_graph_group_selected", {"node_ids": [box, mesh], "label": label})["id"]
        editor.call("geometry_graph_group", {"action": "enter", "node_id": group})
        self.wait_layout()
        nodes = {node["type"]: node["id"] for node in self.nodes()}
        self.box, self.mesh, self.mesh_output = nodes["box"], nodes["part_to_geometry"], nodes["group_output"]
        self.input_count = 0
        self.connector_count = 0
        self.handle_count = 0
        self.placed = {}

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

    def save(self, path, image):
        self.wait_layout()  # the edits ask for the automatic layout; the places given are set after it
        for node_id, position in self.placed.items():
            self.editor.call("geometry_graph_set_node_layout", {"node_id": node_id, "position": list(position)})
        self.editor.wait_frames(3)
        if image:
            self.editor.call("geometry_graph_set_view", {"zoom": 0.9})
            self.editor.wait_frames(5)
            self.editor.call("capture_screenshot", {"path": os.path.abspath(image)})
        self.editor.call("geometry_graph_group", {"action": "save_as", "path": os.path.abspath(path)})


def author_block(editor):
    shape = Shape_author(editor, "Block")
    width, height, depth = (shape.length((0, y), name, f"Size along {axis}", 1.0, (0.05, 64.0), (0.5, 3.0, 0.25))
                            for name, axis, y in (("width", "X", 0), ("height", "Y", 260), ("depth", "Z", 640)))
    shape.input((0, 900), **SEED)
    left, right = shape.times((320, -130), width, -0.5), shape.times((320, 0), width, 0.5)
    back, front = shape.times((320, 640), depth, -0.5), shape.times((320, 770), depth, 0.5)

    shape.placed.update({shape.box: (640, 0), shape.mesh: (960, 220), shape.mesh_output: (1240, 220)})
    for source, pin in ((left, "low x"), (back, "low z"), (right, "high x"), (height, "high y"), (front, "high z")):
        shape.link(source, shape.box, pin)
    shape.set(shape.mesh_output, name="mesh")
    output = shape.add(
        "shape_output", (960, 0),
        id="basic.block", kit="basic", display_name="Block",
        description="Box with its origin at the center of its base; tiles on the module grid.",
        tags=["obstacle", "walkable", "tiles", "size:1x1x1"], material_slots=["stone"], collision="box",
        mirror_planes=["x", "z"], seam_sides=["-x", "+x", "-y", "+y", "-z", "+z"]
    )
    shape.link(shape.box, output, "mesh")

    shape.connector((640, 420), "base",  (0.0, -1.0, 0.0), up=(0.0, 0.0, 1.0))
    shape.connector((640, 560), "top",   (0.0, 1.0, 0.0),  up=(0.0, 0.0, 1.0), at=("y", height))
    shape.connector((640, 700), "front", (0.0, 0.0, 1.0),  at=("z", front))
    shape.connector((640, 840), "back",  (0.0, 0.0, -1.0), at=("z", back))
    shape.connector((640, 980), "left",  (-1.0, 0.0, 0.0), at=("x", left))
    shape.connector((640, 1120), "right", (1.0, 0.0, 0.0), at=("x", right))

    for y, (parameter, side, span) in zip(range(560, 1000, 70), (
            ("width", "+x", "centered"), ("width", "-x", "centered"), ("height", "+y", "from_base"), ("depth", "+z", "centered"), ("depth", "-z", "centered"))):
        shape.handle((960, y), parameter, side, span)
    return shape


AUTHORS = {"basic.block": author_block}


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
