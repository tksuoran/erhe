#!/usr/bin/env python3
"""Makes a shipped kit shape file (res/editor/kit_shapes/<id>.json) as an author does: in the Geometry Graph window's group
editing, through the editor's MCP tools, ending with Save As.

The file is the one the editor writes; this script never writes it. It is the starting point of a shape: once a file is
edited in the editor, the file is the original and the script's entry goes.

Usage: python3 scripts/kit_shape_author.py <shape id> [--output FILE] [--image PNG] [--editor PATH] [--cwd DIR]
"""

import argparse
import os
import shutil
import sys
import tempfile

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
        self.output = None
        self.derived_inputs = []
        self.member_place = (0, 0)
        self.input_count = 0
        self.connector_count = 0
        self.handle_count = 0
        self.check_count = 0
        self.light_frame_count = 0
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

    def first_pin(self, node_id):
        if node_id not in self.pins:
            self.pins[node_id] = [entry["name"] for entry in next(node for node in self.nodes() if node["id"] == node_id)["inputs"]]
        return self.pins[node_id][0]

    def link(self, source, sink, pin, source_slot=0):
        self.first_pin(sink)
        self.editor.call("geometry_graph_connect", {"source_node_id": source, "source_slot": source_slot, "sink_node_id": sink, "sink_slot": self.pins[sink].index(pin)})

    def unlink(self, source, sink, pin):
        self.editor.call("geometry_graph_disconnect", {"source_node_id": source, "source_slot": 0, "sink_node_id": sink, "sink_slot": self.pins[sink].index(pin)})

    def input(self, position, **parameters):
        self.input_count += 1
        node = self.add("group_input", position, order=self.input_count - 1, **parameters)
        if "derive" in parameters:
            self.pins[node] = ["seed"]  # the pin comes with the rule
            self.derived_inputs.append(node)
        return node

    def seed(self, position):
        """The input seed, linked to every input made so far that can take its value from it."""
        node = self.input(position, **SEED)
        for derived in self.derived_inputs:
            self.link(node, derived, "seed")

    def shape_output(self, position, members, part, **parameters):
        """The node that states the shape. members is where the first member() goes; the others go below it."""
        self.output = self.add("shape_output", position, **parameters)
        self.link(part, self.output, "mesh")
        self.member_place = members
        return self.output

    def member(self, type_name, pin, height, **parameters):
        """A node that is of the shape by its link to the pin of the shape_output."""
        x, y = self.member_place
        node = self.add(type_name, (x, y), **parameters)
        self.member_place = (x, y + height)
        self.link(node, self.output, pin)
        return node

    def length(self, position, name, description, default, range_, derive, scale="modules"):
        """A length in meters; derive is (min, max, step)."""
        return self.input(position, name=name, type="float", default=default, description=description, unit="m", min=range_[0], max=range_[1],
                          default_scale=scale, derive=dict(zip(("min", "max", "step"), derive)))

    def times(self, position, source, factor):
        node = self.add("math", position, operation=2, b=factor)
        self.link(source, node, "A")
        return node

    def expression(self, position, formula, *sources):
        """The formula over a, b, ... which are the sources in their order."""
        node = self.add("expression", position, formula=formula)
        for source, name in zip(sources, "abcdefgh"):
            self.link(source, node, name)
        return node

    def connector(self, position, name, outward, up=(0.0, 1.0, 0.0), at=None, **parameters):
        """at is (axis, source node); without it the connector is at the origin."""
        node = self.add("connector", position, name=name, order=self.connector_count, outward=list(outward), up=list(up), **parameters)
        self.connector_count += 1
        self.link(node, self.output, "connectors")
        if at is not None:
            self.link(at[1], node, at[0])
        return node

    def handle(self, parameter, side, span="centered", at=(0.5, 0.5, 0.5), **parameters):
        """parameter is an input node. at has for each axis a share of the bounds, or (factor, input node) from the origin; (meters, None) too."""
        coordinates = [{"unit": "from_origin", "value": entry[0]} if isinstance(entry, tuple) else {"unit": "bounds_share", "value": entry} for entry in at]
        node = self.member("handle", "handles", 120, order=self.handle_count, side=side, span=span, at=coordinates, **parameters)
        self.handle_count += 1
        self.link(parameter, node, "parameter")
        for axis, entry in zip("xyz", at):
            if isinstance(entry, tuple) and entry[1] is not None:
                self.link(entry[1], node, f"{axis} of")

    def supply(self, connector, property_name, length=None, **parameters):
        """The value of the property over a connector node: the length of a node, or a material slot."""
        node = self.member("supply", "supplies", 130, property=property_name, **parameters)
        self.link(connector, node, "connector")
        if length is not None:
            self.link(length, node, "length")

    def map_property(self, property_name, parameter=None, **parameters):
        """Where the property goes: to an input node, or to a material slot."""
        node = self.member("map_property", "properties", 110, property=property_name, **parameters)
        if parameter is not None:
            self.link(parameter, node, "parameter")

    def detail_count(self, parameter, **parameters):
        node = self.member("detail_count", "detail counts", 160, **parameters)
        self.link(parameter, node, "parameter")

    def check(self, position, kind, failure, message, *sources):
        """The message shows when the first source is less, or greater, than the second. A source is a node, (node, output slot) or a
        float; {a}, {b}, ... in the message show them."""
        node = self.add("check", position, order=self.check_count, kind=kind, failure=failure, message=message)
        self.check_count += 1
        self.link(node, self.output, "checks")
        for source, name in zip(sources, "abcd"):
            if isinstance(source, float):
                self.set(node, **{name: source})
            else:
                source, slot = source if isinstance(source, tuple) else (source, 0)
                self.link(source, node, name, slot)
        return node

    def light_frame(self, position, name, at=(), **parameters):
        """at is (axis, source node) pairs; the other coordinates are those of the field position."""
        node = self.add("light_frame", position, order=self.light_frame_count, name=name, **parameters)
        self.light_frame_count += 1
        self.link(node, self.output, "light frames")
        for axis, source in at:
            self.link(source, node, axis)
        return node

    def formula_profile(self, position, rows, *sources, **parameters):
        """rows are "x; y" or "x; y; slot" over a, b, ... which are the sources in their order."""
        node = self.add("formula_profile", position, rows=rows, **parameters)
        for source, name in zip(sources, "abcdefgh"):
            self.link(source, node, name)
        return node

    def box(self, position, low, high, **parameters):
        """low and high have for each axis a source node or a float."""
        numbers = [[value if isinstance(value, float) else 0.0 for value in corner] for corner in (low, high)]
        node = self.add("box", position, lo=numbers[0], hi=numbers[1], **parameters)
        for name, corner in (("low", low), ("high", high)):
            for axis, value in zip("xyz", corner):
                if not isinstance(value, float):
                    self.link(value, node, f"{name} {axis}")
        return node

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


def box_part(shape, across, up, deep):
    """The box of a shape that is one: centered on its base in x and z. Returns its reaches by side."""
    left, right = shape.times((320, -260), across, -0.5), shape.times((320, -130), across, 0.5)
    back, front = shape.times((320, 760), deep, -0.5), shape.times((320, 890), deep, 0.5)
    for source, pin in ((left, "low x"), (back, "low z"), (right, "high x"), (up, "high y"), (front, "high z")):
        shape.link(source, shape.part, pin)
    shape.seed((-300, -130))
    shape.placed.update({shape.part: (640, -130), shape.mesh: (1280, 400), shape.mesh_output: (1560, 290)})
    shape.set(shape.mesh_output, name="mesh")
    return {"-x": ("x", left), "+x": ("x", right), "+y": ("y", up), "-z": ("z", back), "+z": ("z", front)}


SIDES = {"-x": (-1.0, 0.0, 0.0), "+x": (1.0, 0.0, 0.0), "-y": (0.0, -1.0, 0.0), "+y": (0.0, 1.0, 0.0), "-z": (0.0, 0.0, -1.0), "+z": (0.0, 0.0, 1.0)}
ALL_SIDES = ["-x", "+x", "-y", "+y", "-z", "+z"]
FACE_HANDLES = (("+x", "centered"), ("-x", "centered"), ("+y", "from_base"), ("+z", "centered"), ("-z", "centered"))


def box_connectors(shape, connectors):
    """connectors is (name, side, more fields). Returns the nodes by name."""
    rows = ("-y", "+y", "+z", "-z", "-x", "+x")  # the top beside the height, so that its link crosses no node
    nodes = {}
    for name, side, fields in connectors:
        up = (0.0, 0.0, 1.0) if side in ("-y", "+y") else (0.0, 1.0, 0.0)
        nodes[name] = shape.connector((640, 420 + 210 * rows.index(side)), name, SIDES[side], up=up, at=shape.reaches.get(side), **fields)
    return nodes


def wall_supplies(shape, connectors, length, height, thickness):
    """What the walls of a run and the riders on the top take."""
    for name in ("start", "end"):
        shape.supply(connectors[name], "wall.thickness", thickness)
        shape.supply(connectors[name], "room.height",    height)
        shape.supply(connectors[name], "wall.material",  slot="wall")
    shape.supply(connectors["top"], "wall.thickness", thickness)
    shape.supply(connectors["top"], "child.length",   length)


def wall_properties(shape, length, height, thickness):
    shape.map_property("room.height",    height)
    shape.map_property("child.length",   length)
    shape.map_property("wall.material",  slot="wall")
    shape.map_property("wall.thickness", thickness)


def author_block(editor):
    shape = Shape_author(editor, "Block")
    lengths = [shape.length((0, y), name, f"Size along {axis}", 1.0, (0.05, 64.0), (0.5, 3.0, 0.25))
               for name, axis, y in (("width", "X", -130), ("height", "Y", 260), ("depth", "Z", 760))]
    shape.reaches = box_part(shape, *lengths)
    shape.shape_output(
        (1280, -130), (960, -130), shape.part,
        id="basic.block", kit="basic", display_name="Block",
        description="Box with its origin at the center of its base; tiles on the module grid.",
        tags=["obstacle", "walkable", "tiles", "size:1x1x1"], material_slots=["stone"], collision="box",
        mirror_planes=["x", "z"], seam_sides=ALL_SIDES
    )
    box_connectors(shape, [("base", "-y", {}), ("top", "+y", {}), ("front", "+z", {}), ("back", "-z", {}), ("left", "-x", {}), ("right", "+x", {})])
    for side, span in FACE_HANDLES:
        shape.handle(lengths["xyz".index(side[1])], side, span)
    return shape


CLEAR_WIDTH = 4  # the output of the agent node: twice its radius and the margin


def author_floor_slab(editor):
    shape = Shape_author(editor, "Floor slab")
    width = shape.length((0, -130), "width", "Size along X", 2.0, (0.1, 64.0), (1.0, 4.0, 0.5))
    depth = shape.length((0, 760), "depth", "Size along Z", 2.0, (0.1, 64.0), (1.0, 4.0, 0.5))
    thickness = shape.length((0, 260), "thickness", "Size along Y", 0.2, (0.01, 4.0), (0.1, 0.4, 0.05), scale="meters")
    shape.reaches = box_part(shape, width, thickness, depth)
    shape.shape_output(
        (1280, -130), (960, -130), shape.part,
        id="basic.floor_slab", kit="basic", display_name="Floor slab",
        description="Flat slab with its origin at the center of its base; its top is the walking surface.",
        tags=["walkable", "floor", "tiles", "size:2x2"], material_slots=["floor"], collision="box",
        mirror_planes=["x", "z"], seam_sides=ALL_SIDES
    )
    connectors = box_connectors(shape, [("base", "-y", {}), ("top", "+y", {}), ("front", "+z", {}), ("back", "-z", {}), ("left", "-x", {}), ("right", "+x", {})])
    for name in ("front", "back", "left", "right"):  # at the edge of the walking surface
        shape.link(thickness, connectors[name], "y")
    for side, span in FACE_HANDLES:
        shape.handle({"x": width, "y": thickness, "z": depth}[side[1]], side, span)
    narrow = shape.add("math", (320, 1080), operation=5)  # minimum
    shape.link(width, narrow, "A")
    shape.link(depth, narrow, "B")
    shape.check((960, 1080), "walkability", "less", "'width' {a} m is narrower than the agent's {b} m", narrow, (shape.add("agent", (320, 1240)), CLEAR_WIDTH))
    return shape


def author_quay_wall(editor):
    shape = Shape_author(editor, "Quay wall", part="extrusion")
    shape.image_zoom = 0.38
    length = shape.length((0, 0), "length", "Size along X", 2.0, (1.0, 32.0), (2.0, 6.0, 1.0))
    height = shape.length((0, 420), "height", "Height of the walking surface", 1.0, (0.5, 16.0), (0.5, 1.25, 0.25), scale="wall_heights")
    thickness = shape.length((0, 840), "thickness", "Size of the top along Z; the agent fixes the least", 1.0, (1.0, 8.0), (1.0, 2.0, 0.5))
    batter = shape.input((0, 1260), name="batter", type="float", default=5.0, description="How far the water face leans from upright", unit="degrees",
                         min=0.0, max=10.0, derive={"min": 0.0, "max": 10.0, "step": 2.5})
    fenders = shape.input((0, 1680), name="fenders", type="int", default=2, description="Timber fenders on the water face", unit="count",
                          min=0, max=4, derive={"min": 1, "max": 3})
    shape.seed((-300, 0))

    left, right = shape.times((320, 0), length, -0.5), shape.times((320, 130), length, 0.5)
    half_top = shape.times((320, 840), thickness, 0.5)
    slope = shape.expression((320, 1260), "tan(rad(a))", batter)
    coping = shape.expression((640, 420), "min(0.15, 0.2 * a)", height)
    plinth = shape.expression((640, 620), "clamp(0.1 * a, 0.08, 0.3)", height)
    kerb = shape.expression((640, 840), "min(0.15, 0.24 * a)", half_top)
    foot = shape.expression((640, 1100), "a + b * c", half_top, height, slope)  # z of the water face at the base

    # The wall and the coping seen from +X, as (z, y): along the base to the land face, up it, over the coping's overhang and back
    # under it to the water face.
    outline = shape.formula_profile(
        (960, 420),
        ["e; 0", "-a; 0", "-a; b - c", "-a; b", "a + c * d; b", "a + 0.06; b", "a + 0.06; b - c", "a + c * d; b - c"],
        half_top, height, coping, slope, foot
    )
    wall = shape.part
    shape.set(wall, axis="x", map="along", pieces=[[0, 1, 2, 7], [7, 2, 3, 4], [6, 7, 4, 5]])
    for source, pin in ((outline, "outline"), (right, "front"), (left, "back")):
        shape.link(source, wall, pin)
    footing = shape.box((1280, 560), (left, 0.0, shape.expression((960, 900), "a - 0.05", half_top)), (right, plinth, shape.expression((960, 1100), "a + 0.06", foot)))
    timber = shape.box(
        (1280, 1120), (left, shape.expression((960, 1300), "a - 0.01", height), shape.expression((960, 1500), "a - b", half_top, kerb)),
        (right, shape.expression((960, 1700), "a + min(0.12, 0.8 * b)", height, kerb), shape.expression((960, 1900), "a + 0.03", half_top)),
        map_mode="along", map_axis="x", slot=1
    )

    # The fenders lean with the water face, from over the plinth to under the coping, in the middles of equal shares of the length.
    share = shape.expression((640, 2100), "a / max(b, 1)", length, fenders)
    first = shape.expression((960, 2100), "a + 0.5 * b", left, share)
    half = shape.expression((640, 2300), "min(0.08, 0.1 * a)", right)
    leaning = shape.add("frame", (960, 2840), form=2)
    foot_line = shape.add("vector", (640, 2700))
    shape.link(foot, foot_line, "z")
    shape.link(foot_line, leaning, "origin")
    shape.link(shape.times((640, 2840), slope, -1.0), leaning, "lean z")
    fender = shape.box(
        (1280, 2100), (shape.expression((960, 2300), "a - b", first, half), shape.times((960, 2700), plinth, 0.6), -0.02),
        (shape.expression((960, 2500), "a + b", first, half), shape.expression((640, 2500), "a - 1.3 * b", height, coping), 0.13),
        map_mode="along", map_axis="y", map_space="piece", slot=1
    )
    shape.link(leaning, fender, "frame")
    shape.link(leaning, fender, "texture frame")
    step, offset = shape.add("frame", (1280, 2700)), shape.add("vector", (960, 3000))
    shape.link(share, offset, "x")
    shape.link(offset, step, "origin")
    row = shape.add("repeat_part", (1600, 2100))
    for source, pin in ((fender, "in"), (fenders, "count"), (step, "step")):
        shape.link(source, row, pin)

    output = shape.shape_output(
        (2240, 0), (1920, 0), wall,
        id="harbour.quay_wall", kit="harbour", display_name="Quay wall",
        description="Quay segment along X, walkable on top: a stone wall upright toward the land (-Z) and battered toward the "
                    "water (+Z), where its foot stands out by the batter, on a plinth under a coping. A timber kerb runs along "
                    "the water's edge and timber fenders lean on the water face. The origin is under the middle of the top.",
        tags=["walkable", "quay", "harbour", "wall", "tiles", "size:2x1x3"], material_slots=["stone", "wood"],
        collision="triangle_mesh", origin_rule="base_contains_origin", mirror_planes=["x"]
    )
    for source in (footing, timber, row):
        shape.link(source, output, "mesh")
        shape.link(source, shape.mesh, "part")
    # An upright face without fenders is a box (3), else a triangle mesh (1).
    collision = shape.add("integer", (1600, 2400))
    shape.link(shape.expression((1280, 2860), "1 + 2 * and(eq(a, 0), eq(b, 0))", batter, fenders), collision, "value")
    shape.link(collision, output, "collision")

    shape.placed.update({wall: (1280, 0), shape.mesh: (2240, 700), shape.mesh_output: (2560, 700)})
    shape.set(shape.mesh_output, name="mesh")
    for i, (name, side, reach) in enumerate((("start", "-x", left), ("end", "+x", right), ("base", "-y", None), ("top", "+y", None))):
        connector = shape.connector((1600, 210 * i), name, SIDES[side], up=(0.0, 0.0, 1.0) if side[1] == "y" else (0.0, 1.0, 0.0))
        if reach is not None:
            shape.link(reach, connector, "x")
        if name != "base":
            shape.link(height, connector, "y")
    shape.handle(length, "+x")
    shape.handle(length, "-x")
    shape.handle(height, "+y", "from_base", kind="line", at=(0.5, 0.5, (0.0, None)))
    shape.handle(thickness, "+z", kind="line", at=(0.5, 0.95, 0.5))
    shape.handle(thickness, "-z", kind="line", at=(0.5, 0.95, 0.5))
    # Between the land face and the kerb.
    clear = shape.expression((1280, 3060), "2 * a - b", half_top, kerb)
    shape.check((1920, 700), "walkability", "less", "the top's clear width {a} m is narrower than the agent's {b} m", clear, (shape.add("agent", (1600, 3060)), CLEAR_WIDTH))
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
    shape.shape_output(
        (1280, -130), (960, -130), shape.part,
        id="architecture.wall", kit="architecture", display_name="Wall",
        description="Straight wall along X with its faces toward +Z and -Z; origin at the center of its base.",
        tags=["obstacle", "wall", "tiles", "size:4x1"], material_slots=["wall"], collision="box",
        mirror_planes=["x", "z"], seam_sides=ALL_SIDES
    )
    run = {"types": ["generic", "wall"]}
    connectors = box_connectors(shape, [
        ("start", "-x", run), ("end", "+x", run), ("base", "-y", {"types": ["wall-floor"]}), ("top", "+y", {"types": ["generic", "rail"], "rail_end": "host"}),
        ("front", "+z", {}), ("back", "-z", {})
    ])
    wall_supplies(shape, connectors, *lengths)
    wall_properties(shape, *lengths)
    for side, span in FACE_HANDLES:
        shape.handle(lengths["xyz".index(side[1])], side, span)
    return shape


def author_cylinder(editor):
    shape = Shape_author(editor, "Cylinder", part="prism")
    shape.image_zoom = 1.0
    radius = shape.length((0, 0), "radius", "Radius", 0.5, (0.025, 32.0), (0.25, 1.5, 0.05))
    height = shape.length((0, 430), "height", "Size along Y", 1.0, (0.05, 64.0), (0.5, 3.0, 0.25))
    segments = shape.input((0, 170), name="segments", type="int", default=16, min=3, max=64, unit="count", description="Sides around the axis")
    shape.seed((-300, 0))
    for source, pin in ((radius, "radius"), (height, "high y"), (segments, "segments")):
        shape.link(source, shape.part, pin)
    shape.placed.update({shape.part: (320, 0), shape.mesh: (960, 530), shape.mesh_output: (1240, 320)})
    shape.set(shape.mesh, hard_edge_angle=45.0)
    shape.set(shape.mesh_output, name="mesh")
    shape.shape_output(
        (960, 0), (640, 0), shape.part,
        id="basic.cylinder", kit="basic", display_name="Cylinder",
        description="Upright cylinder around Y with its origin at the center of its base.",
        tags=["obstacle", "walkable", "size:1x1x1"], material_slots=["stone"], hard_edge_angle=45.0, default_shading="smooth",
        mirror_planes=["z"]
    )
    shape.connector((320, 380), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    shape.connector((320, 590), "top", SIDES["+y"], up=(0.0, 0.0, 1.0), at=("y", height))
    shape.detail_count(segments, least=6)
    # The radius across the top cap from the axis to the rim on +X.
    shape.handle(radius, "+x", "from_base", kind="line", at=(0.5, 1.0, 0.5))
    shape.handle(height, "+y", "from_base")
    return shape


def author_ladder(editor):
    shape = Shape_author(editor, "Ladder")
    shape.image_zoom = 0.6
    height = shape.length((0, 0), "height", "Size along Y", 1.0, (0.5, 12.0), (0.75, 1.25, 0.05), scale="wall_heights")
    width = shape.length((0, 1050), "width", "Size along X", 0.5, (0.3, 1.5), (0.4, 0.6, 0.05))
    spacing = shape.input((0, 160), name="rung_spacing", type="float", default=0.3, description="The most from a rung to the next", unit="m", min=0.15, max=0.5)
    lean = shape.input((0, 420), name="lean", type="float", default=10.0, description="How far the ladder leans toward -Z from upright",
                       unit="degrees", min=0.0, max=20.0, derive={"min": 0.0, "max": 20.0, "step": 5.0})
    shape.seed((-300, 0))

    # Equal steps from the ground to the top, each at most the spacing; the rungs are one less.
    rungs = shape.expression((320, 80), "ceil(a / b - 0.0001) - 1", height, spacing)
    rise = shape.expression((640, 80), "a / (b + 1)", height, rungs)
    count = shape.add("integer", (640, -20))
    shape.link(rungs, count, "value")
    # How far a point goes along Z per meter up.
    lean_z = shape.expression((320, 420), "-tan(rad(a))", lean)
    step = shape.add("vector", (1280, 80))
    shape.link(rise, step, "y")
    shape.link(shape.expression((960, 160), "a * b", rise, lean_z), step, "z")
    place = shape.add("frame", (1600, 80))
    shape.link(step, place, "origin")

    leaning = shape.add("frame", (640, 420), form=2)
    shape.link(lean_z, leaning, "lean z")
    rail = shape.expression((320, 1050), "clamp(0.09 * a, 0.025, 0.06)", width)
    left, right = shape.times((640, 640), width, -0.5), shape.times((640, 1160), width, 0.5)
    back, front = shape.times((640, 900), rail, -0.8), shape.times((640, 1030), rail, 0.8)
    rails = [shape.part, shape.add("box", (1280, 960))]
    for box, low_x, high_x in ((rails[0], left, shape.expression((960, 640), "a + b", left, rail)), (rails[1], shape.expression((960, 1110), "a - b", right, rail), right)):
        shape.set(box, map_mode="along", map_axis="y")
        for source, pin in ((leaning, "frame"), (low_x, "low x"), (back, "low z"), (high_x, "high x"), (height, "high y"), (front, "high z")):
            shape.link(source, box, pin)

    # A rung ends in the middle of the rails. One map runs over all of them, so that their textures differ.
    rung = shape.expression((640, 1420), "clamp(0.06 * a, 0.018, 0.035)", width)
    reach = shape.expression((960, 1340), "0.5 * (a - b)", width, rail)
    member = shape.add("box", (1600, 1340), map_mode="along", map_axis="x", map_space="piece")
    shape.link(place, member, "frame")
    for i, (source, factor, pin) in enumerate(((reach, -1.0, "low x"), (rung, -0.5, "low y"), (rung, -0.6, "low z"), (rung, 0.5, "high y"), (rung, 0.6, "high z"))):
        shape.link(shape.times((1280, 1520 + 130 * i), source, factor), member, pin)
    shape.link(reach, member, "high x")
    repeat = shape.add("repeat_part", (1920, -20))
    for source, pin in ((member, "in"), (count, "count"), (place, "step")):
        shape.link(source, repeat, pin)

    output = shape.shape_output(
        (2560, -20), (2240, 1204), shape.part,
        id="traversal.ladder", kit="traversal", display_name="Ladder",
        description="Ladder standing on its origin: two rails with level feet and tops, and rungs in equal steps of at most "
                    "the rung spacing. It stands upright or leans toward -Z, its top connector on the rails' tops facing -Z.",
        tags=["traversal", "ladder", "climb", "size:0.5x3"], material_slots=["wood"], collision="triangle_mesh", mirror_planes=["x"]
    )
    for source in (rails[1], repeat):
        shape.link(source, output, "mesh")
        shape.link(source, shape.mesh, "part")
    shape.placed.update({shape.part: (1280, 420), shape.mesh: (2560, 510), shape.mesh_output: (2880, 420)})
    shape.set(shape.mesh_output, name="mesh")
    shape.connector((2240, 720), "bottom", SIDES["-y"], up=(0.0, 0.0, 1.0))
    top = shape.connector((2240, 930), "top", SIDES["-z"], at=("y", height))
    shape.link(shape.expression((1920, 930), "a * b", height, lean_z), top, "z")
    shape.handle(width, "+x")
    shape.handle(width, "-x")
    shape.handle(height, "+y", "from_base", at=(0.05, 0.5, 0.05))
    return shape


# The rings of the pillar's parts from the bottom up, as shares: of the radius, and of the height of the base or the capital.
PIER_BASE = [(1.00, 0.0), (1.00, 0.58),               # plinth
             (0.90, 0.66), (0.90, 0.92),              # base course
             (0.80, 1.0)]                             # shaft
PIER_CAPITAL = [(0.80, 0.0),
                (0.87, 0.05), (0.87, 0.17),           # necking band
                (0.80, 0.22), (0.80, 0.46),
                (0.94, 0.58),                         # flare
                (1.00, 0.64), (1.00, 1.0)]            # abacus
COLUMN_BASE = [(1.00, 0.0), (1.00, 0.38),             # plinth
               (0.88, 0.44),
               (0.95, 0.56), (0.95, 0.70),            # torus
               (0.87, 0.84),
               (0.80, 1.0)]                           # shaft, tapering
COLUMN_CAPITAL = [(0.70, 0.0),
                  (0.78, 0.10),                       # astragal
                  (0.70, 0.20), (0.70, 0.38),         # necking
                  (0.86, 0.54), (0.95, 0.66),         # echinus
                  (1.00, 0.70), (1.00, 1.0)]          # abacus


def author_pillar(editor):
    shape = Shape_author(editor, "Pillar", part="lathe")
    shape.image_zoom = 0.6
    profile = shape.input((0, 0), name="profile", type="int", default=0, labels=["square", "round"], derive={}, description="Cross section")
    width = shape.length((0, 420), "width", "Width or diameter", 0.5, (0.05, 16.0), (0.3, 1.0, 0.05))
    height = shape.length((0, 840), "height", "Size along Y", 1.0, (0.1, 64.0), (0.5, 1.5, 0.05), scale="wall_heights")
    segments = shape.input((0, 1160), name="segments", type="int", default=12, min=3, max=64, unit="count", description="Sides of a round pillar")
    shape.seed((-300, 0))

    # Base and capital follow the width; a low pillar gives each a share of its height, a thin tall one a least height.
    radius = shape.times((320, 420), width, 0.5)
    base = shape.expression((320, 600), "min(max(0.34 * a, 0.02 * b), 0.2 * b)", width, height)
    capital = shape.expression((320, 840), "min(max(0.4 * a, 0.02 * b), 0.22 * b)", width, height)
    neck = shape.expression((640, 840), "a - b", height, capital)

    def rings(x, y, base_rows, capital_rows):
        """The base, and the capital from the neck up."""
        lower = shape.add("profile", (x, y), rows=[list(row) for row in base_rows])
        upper = shape.add("profile", (x + 320, y), rows=[list(row) for row in capital_rows])
        for source, sink, pin in ((radius, lower, "scale x"), (base, lower, "scale y"), (lower, upper, "before"),
                                  (radius, upper, "scale x"), (capital, upper, "scale y"), (neck, upper, "offset y")):
            shape.link(source, sink, pin)
        return upper

    pier, column = shape.part, shape.add("lathe", (1600, 860))
    shape.link(rings(960, 160, PIER_BASE, PIER_CAPITAL), pier, "profile")
    shape.link(rings(960, 860, COLUMN_BASE, COLUMN_CAPITAL), column, "profile")
    shape.link(shape.add("profile", (1280, -200), rows=[[1.0, -1.0], [-1.0, -1.0], [-1.0, 1.0], [1.0, 1.0]]), pier, "plan")
    shape.link(segments, column, "segments")
    chosen = shape.add("switch_part", (1920, 420))
    for source, pin in ((profile, "index"), (pier, "option 0"), (column, "option 1")):
        shape.link(source, chosen, pin)

    output = shape.shape_output(
        (2560, 0), (2240, 1204), chosen,
        id="architecture.pillar", kit="architecture", display_name="Pillar",
        description="Upright pillar with a base and a capital, a square pier or a round column, with its origin at the center of its base.",
        tags=["obstacle", "pillar", "size:0.5x1"], material_slots=["trim"], hard_edge_angle=45.0, default_shading="smooth",
        mirror_planes=["z"]
    )
    shape.link(chosen, shape.mesh, "part")
    shape.unlink(pier, shape.mesh, "part")
    # The plinth and the abacus of the pier fill its bounds: its hull is its box (3), and it has a seam at the bottom and the top.
    is_square = shape.add("compare", (1600, -200), operation=4, b=0.0)  # equal
    shape.link(profile, is_square, "A")
    collision = shape.add("switch_int", (1920, 100))
    shape.link(is_square, collision, "index")
    shape.link(shape.add("integer", (1600, 60), value=0), collision, "option 0")
    shape.link(shape.add("integer", (1600, 140), value=3), collision, "option 1")
    shape.link(collision, output, "collision")
    for side in ("-y", "+y"):
        shape.link(is_square, output, f"seam {side}")

    shape.placed.update({pier: (1600, 260), shape.mesh: (2560, 530), shape.mesh_output: (2880, 420)})
    shape.set(shape.mesh, hard_edge_angle=45.0)
    shape.set(shape.mesh_output, name="mesh")
    shape.connector((2240, 720), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    shape.connector((2240, 930), "top", SIDES["+y"], up=(0.0, 0.0, 1.0), at=("y", height))
    shape.detail_count(segments, least=6)
    # The width on X only: a round pillar's Z extent is the width at segment counts divisible by four alone.
    on_base = (0.5, (0.12, width), 0.5)
    shape.handle(width, "+x", at=on_base)
    shape.handle(width, "-x", at=on_base)
    shape.handle(height, "+y", "from_base")
    return shape


def author_opening_wall(editor):
    shape = Shape_author(editor, "Wall with placed opening")
    shape.image_zoom = 0.45
    length = shape.length((0, 0), "length", "Size along X", 4.0, (1.0, 64.0), (2.5, 6.0, 0.5))
    height = shape.length((0, 260), "height", "Size along Y", 1.0, (0.5, 32.0), (0.85, 1.25, 0.05), scale="wall_heights")
    thickness = shape.length((0, 520), "thickness", "Size along Z", 0.25, (0.02, 4.0), (0.15, 0.4, 0.05), scale="meters")
    opening_width = shape.length((0, 780), "opening_width", "Width of the opening", 1.0, (0.2, 32.0), (0.6, 2.0, 0.1), scale="meters")
    opening_height = shape.length((0, 1040), "opening_height", "Height of the opening", 1.2, (0.2, 16.0), (0.8, 1.4, 0.05), scale="meters")
    opening_x = shape.length((0, 1300), "opening_x", "The middle of the opening from the middle of the wall", 0.8, (-32.0, 32.0), (-1.0, 1.0, 0.1), scale="meters")
    sill_height = shape.length((0, 1560), "sill_height", "The opening's lower edge above the base; 0 is a doorway", 0.9, (0.0, 16.0), (0.6, 1.1, 0.05), scale="meters")
    shape.seed((-300, 0))

    # The wall keeps 0.1 m beside the opening and above it, and no sill lower than 0.05 m.
    width = shape.expression((320, 780), "min(b, a - 0.2)", length, opening_width)
    middle = shape.expression((640, 1040), "clamp(c, 0.1 + b / 2 - a / 2, a / 2 - b / 2 - 0.1)", length, width, opening_x)
    sill = shape.expression((320, 1560), "min(b, a - 0.3) * ge(b, 0.05)", height, sill_height)
    top = shape.expression((640, 1300), "min(b + c, a - 0.1)", height, sill, opening_height)

    # The cutter reaches past the faces, and past the base below a doorway.
    left, right = shape.times((320, -260), length, -0.5), shape.times((320, -130), length, 0.5)
    back, front = shape.times((320, 390), thickness, -0.5), shape.times((320, 520), thickness, 0.5)
    for source, pin in ((left, "low x"), (back, "low z"), (right, "high x"), (height, "high y"), (front, "high z")):
        shape.link(source, shape.part, pin)
    cutter = shape.add("box", (1280, 700))
    for source, pin in ((shape.expression((960, 780), "a - b / 2", middle, width), "low x"), (shape.expression((960, 1300), "a - eq(a, 0)", sill), "low y"),
                        (shape.times((640, 390), thickness, -1.0), "low z"), (shape.expression((960, 910), "a + b / 2", middle, width), "high x"),
                        (top, "high y"), (thickness, "high z")):
        shape.link(source, cutter, pin)
    cutter_mesh = shape.add("part_to_geometry", (1600, 700))
    shape.link(cutter, cutter_mesh, "part")
    cut = shape.add("mesh_boolean", (1920, 0), operation=2)  # difference
    shape.link(shape.mesh, cut, "A")
    shape.link(cutter_mesh, cut, "B")
    mapped = shape.add("kit_map", (2240, 0))
    shape.link(cut, mapped, "in")
    part = shape.add("geometry_part", (2560, 0), edges="hard")
    shape.link(mapped, part, "geometry")
    shown = shape.add("part_to_geometry", (3200, 860))
    shape.link(part, shown, "part")
    shape.link(shown, shape.mesh_output, shape.first_pin(shape.mesh_output)) # in place of the link from the wall alone
    shape.placed.update({shape.part: (1280, 0), shape.mesh: (1600, 0), shape.mesh_output: (3520, 860)})
    shape.set(shape.mesh_output, name="mesh")

    output = shape.shape_output(
        (3200, 0), (2880, 0), part,
        id="architecture.opening_wall", kit="architecture", display_name="Wall with placed opening",
        description="Wall along X with an opening of any size at any place, a window or a doorway without a frame; ends and top meet plain walls.",
        tags=["obstacle", "wall", "window", "tiles", "size:4x1"], material_slots=["wall"], collision="triangle_mesh",
        origin_rule="base_contains_origin",
        mirror_planes=["z"], seam_sides=["-x", "+x", "+y"]
    )
    has_sill = shape.add("compare", (2560, 420), operation=2, b=0.0)
    shape.link(sill, has_sill, "A")
    shape.link(has_sill, output, "seam -y")

    run = {"types": ["generic", "wall"]}
    x, y = 2240, 1100
    connectors = {
        "start": shape.connector((x, y), "start", SIDES["-x"], at=("x", left), **run),
        "end":   shape.connector((x, y + 210), "end", SIDES["+x"], at=("x", right), **run),
        "base":  shape.connector((x, y + 420), "base", SIDES["-y"], up=(0.0, 0.0, 1.0), types=["wall-floor"]),
        "top":   shape.connector((x, y + 630), "top", SIDES["+y"], up=(0.0, 0.0, 1.0), at=("y", height), types=["generic", "rail"], rail_end="host")
    }
    # At the foot of the opening, so that a window or a door joined there follows it.
    for name, side, reach, below in (("opening_front", "+z", front, 840), ("opening_back", "-z", back, 1050)):
        opening = shape.connector((x, y + below), name, SIDES[side], at=("z", reach))
        shape.link(middle, opening, "x")
        shape.link(sill, opening, "y")
    wall_supplies(shape, connectors, length, height, thickness)
    wall_properties(shape, length, height, thickness)
    for parameter, side, span in ((length, "+x", "centered"), (length, "-x", "centered"), (height, "+y", "from_base"), (thickness, "+z", "centered"), (thickness, "-z", "centered")):
        shape.handle(parameter, side, span, at=(0.5, 0.95 if parameter == thickness else 0.5, 0.5))
    return shape


AUTHORS = {"basic.block": author_block, "basic.floor_slab": author_floor_slab, "harbour.quay_wall": author_quay_wall, "architecture.wall": author_wall, "basic.cylinder": author_cylinder, "traversal.ladder": author_ladder, "architecture.pillar": author_pillar,
           "architecture.opening_wall": author_opening_wall}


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
        # Beside the kit shape directory first: Save As does not replace the file of a shape.
        with tempfile.TemporaryDirectory() as folder:
            made = os.path.join(folder, os.path.basename(output))
            AUTHORS[args.shape](editor).save(made, args.image)
            shutil.move(made, output)
    finally:
        editor.stop()
    print(output)
    return 0


if __name__ == "__main__":
    sys.exit(main())
