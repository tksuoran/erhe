#!/usr/bin/env python3
"""Creation 28 - Region Workshop.

The yard of a machine workshop, built from the level kit shapes and the
demonstration graphs that came with 2D regions, facet tags, selections and
the modifiers (doc/editor/geometry_nodes.md "Regions", "Selections",
"Demonstration graphs"; doc/editor/level_kit_graph_shapes.md):

  Workshop    the building: two architecture.window_row walls and a plain
              wall under a shed roof, architecture.gutter along the eave
  Bench       a board on turned-over prop.bracket pieces under the windows,
              with the region parts: the plates of region_booleans, the stars
              of region_offset_fillet, the solids of region_extrude_holes
  Wheel Wall  prop.cog_wheel pieces hung as a train of three, a shelf on
              brackets with the six results of modifiers
  Table       the blocks of selection_bevel_inset, the lever of
              tags_and_selection whole and as its faces by tag, and the
              meshes of mesh_report
  Crates      prop.crate_open pieces with cog wheels, balls, rods, springs
              and bolts in them
  Floor Wheels  cog wheels that lean and lie, loose brackets

Every exhibit is a group node with a scene node per mesh output of its
demonstration file, each bound to a Graph Mesh of its own (a `group` node
with the path of the file and an Output node with the exhibit's material).
The group is built at the origin, measured, then scaled and set on its
place, so a changed demonstration file still stands on the bench.

Run: python3 scripts/creations/creation_28_region_workshop.py [--only <object>]
Images: logs/creations/region_workshop_<view>.png
"""

import math
import os
import random
import sys

sys.path.insert(0, os.path.dirname(__file__))

from common import (  # noqa: E402
    Creation,
    standard_args,
    fail_soft,
    reframe,
    hierarchy_report,
    look_at_quaternion,
    axis_angle_quaternion,
    quat_mul,
    quat_rotate,
    v_add,
    v_rotate,
)

TITLE = "Region Workshop"
BASE  = "logs/creations/region_workshop.png"
SAVE  = "res/editor/scenes/creations/region_workshop.glb"
DEMOS = "res/editor/graphs/demo"

SHOTS = [
    ("overview", [2.6, 3.4, 12.4],  [-0.2, 1.45, 0.0]),
    ("yard",     [6.9, 2.6, 9.0],   [0.4, 1.45, 0.0]),
    ("table",    [0.8, 1.9, 6.2],   [-0.6, 0.9, 1.5]),
    ("bench",    [2.1, 1.85, 2.5],  [0.15, 1.0, 0.15]),
    ("wheels",   [6.3, 2.3, 4.7],   [4.0, 1.65, 0.2]),
    ("crates",   [-2.3, 2.7, 5.4],  [-4.3, 0.5, 1.4]),
]

IMAGE_SIZE   = (1920, 1080)
FOV_Y        = 40.0   # degrees, of the scene's camera
SHADOW_RANGE = 24.0

WALL_HEIGHT = 3.4
WALL_FACE   = 0.125   # z of the front face of the walls, which stand on z = 0
ROOF_PITCH  = 15.0
ROOF_DEPTH  = 3.0
SUN_TOWARD  = [-0.42, -0.72, -0.55]   # the way the sun shines: onto the front of the wall, from the right

MATERIALS = {
    "ground":   {"base_color": [0.27, 0.33, 0.17], "roughness": 0.95},
    "paving":   {"base_color": [0.47, 0.46, 0.44], "roughness": 0.85},
    "board":    {"base_color": [0.56, 0.40, 0.23], "roughness": 0.65},
    "slate":    {"base_color": [0.13, 0.15, 0.17], "roughness": 0.8},
    "glass":    {"base_color": [0.05, 0.09, 0.12], "roughness": 0.08, "blending_mode": "alpha_blend", "opacity": 0.62},
    # Half metallic, as the kit's metals: a full metal has only the sky to mirror and turns dark.
    "copper":   {"base_color": [0.82, 0.45, 0.27], "roughness": 0.38, "metallic": 0.55},
    "steel":    {"base_color": [0.74, 0.76, 0.79], "roughness": 0.33, "metallic": 0.55},
    "brass":    {"base_color": [0.92, 0.70, 0.22], "roughness": 0.34, "metallic": 0.4},
    "bronze":   {"base_color": [0.62, 0.42, 0.24], "roughness": 0.42, "metallic": 0.5},
    "blued":    {"base_color": [0.22, 0.32, 0.52], "roughness": 0.36, "metallic": 0.5},
    "iron":     {"base_color": [0.21, 0.22, 0.24], "roughness": 0.55, "metallic": 0.6},
    "red":      {"base_color": [0.70, 0.12, 0.09], "roughness": 0.45},
    "blue":     {"base_color": [0.13, 0.32, 0.70], "roughness": 0.45},
    "green":    {"base_color": [0.16, 0.50, 0.30], "roughness": 0.45},
    "yellow":   {"base_color": [0.86, 0.68, 0.10], "roughness": 0.45},
    "orange":   {"base_color": [0.84, 0.40, 0.09], "roughness": 0.45},
    "violet":   {"base_color": [0.50, 0.27, 0.66], "roughness": 0.45},
    "ivory":    {"base_color": [0.84, 0.82, 0.76], "roughness": 0.55},
}


def turn(axis, degrees):
    return axis_angle_quaternion(axis, math.radians(degrees))


def about_y(degrees):
    return turn([0.0, 1.0, 0.0], degrees)


ON_EDGE_Z  = turn([1.0, 0.0, 0.0], 90.0)    # a lying wheel stood up, its face toward +Z
OVER       = turn([0.0, 0.0, 1.0], 180.0)   # a bracket turned over: the foot up, the leg still at -Z
ALONG_X    = turn([0.0, 0.0, 1.0], -90.0)   # what stands along +Y laid along +X


class Station:
    """A place with a heading: its local x, y, z are meters from its origin, turned about Y."""

    def __init__(self, origin, yaw=0.0):
        self.origin, self.yaw = list(origin), yaw

    def world(self, local):
        return v_add(self.origin, v_rotate([float(v) for v in local], [0.0, 1.0, 0.0], math.radians(self.yaw)))

    def rotation(self, local_rotation=None):
        return about_y(self.yaw) if local_rotation is None else quat_mul(about_y(self.yaw), local_rotation)


# --- kit pieces ---------------------------------------------------------------------------------

def place_pieces(c, parent, pieces):
    """level_place_pieces under parent (a piece with parent_index stays under that piece); the placed pieces by name."""
    for piece in pieces:
        if "parent_index" not in piece:
            piece["parent_id"] = int(parent)
    reply = c.mutate("level_place_pieces", {"scene_name": c.scene, "snap": "none", "pieces": pieces})
    return {piece["name"]: piece for piece in reply["pieces"]}


def surface_height(c, x, z, above):
    """Height of the first surface under the point x, above, z."""
    c.settle()
    hit = c.geometry_query([{"type": "raycast", "origin": [x, above, z], "direction": [0.0, -1.0, 0.0]}])[0]
    if not hit.get("hit"):
        raise RuntimeError(f"no surface under {x:.2f}, {above:.2f}, {z:.2f}")
    return hit["position"][1]


def shelf_on_brackets(c, m, parent, name, center_x, top, length, depth, bracket, count):
    """A board against the wall, its top at the given height, on turned-over brackets."""
    thickness = 0.045
    c.shape("box", name, [center_x, top - thickness / 2, WALL_FACE + depth / 2], size=[length, thickness, depth],
            material_name=m["board"], parent_node_id=parent, motion_mode="none")
    inset = 0.14 * length
    step = (length - 2 * inset) / (count - 1)
    place_pieces(c, parent, [
        {"shape": "prop.bracket", "name": f"{name} Bracket {index + 1}", "rotation_xyzw": OVER, "parameters": bracket,
         "position": [center_x - length / 2 + inset + index * step, top - thickness, WALL_FACE + bracket["depth"] / 2],
         "materials": {"metal": "Kit Steel"}}
        for index in range(count)])


# --- exhibits: graph meshes of the demonstration files --------------------------------------------

def graph_mesh_name(owner, label=""):
    return f"{owner}: {label}"


def delete_object(c, name):
    """The object's group with all below it, and its Graph Meshes, which are in the scene's own Scope."""
    prefix = graph_mesh_name(name)
    graph_meshes = [node["id"] for node in c.nodes() if (node.get("type") == "Graph_mesh") and node["name"].startswith(prefix)]
    c.delete_nodes(names=[name], ids=graph_meshes)


class Exhibit:
    """A group node with the chosen mesh outputs of one demonstration file, built at the origin and measured there."""

    def __init__(self, c, m, owner, parent, name, demo, outputs, scale, turn_degrees=0.0, values=None, lean=0.0, board=None):
        # owner: the object of BUILDERS the exhibit is part of, whose name its Graph Meshes start with.
        # lean: degrees about X by which what lies flat is stood up, its top toward +Z (on a station without a heading).
        # board: the material of a panel under the parts, which holds loose parts together when they lean.
        self.c, self.name, self.scale, self.turn, self.lean = c, name, scale, turn_degrees, lean
        self.group = c.group(name, [0.0, 0.0, 0.0], parent_node_id=parent)
        for output, material in outputs.items():
            # set_node_graph_mesh finds the node by its name, so that is no name of a group.
            label = f"{name} - {output}"
            graph_mesh = graph_mesh_name(owner, label)
            c.mutate("create_graph_mesh", {"scene_name": c.scene, "name": graph_mesh})
            file_node = c.call("geometry_graph_add_node", {"type": "group"})["id"]
            parameters = {"path": f"{DEMOS}/{demo}.json"}
            if values:
                parameters["values"] = values
            c.mutate("geometry_graph_set_parameter", {"node_id": file_node, "parameters": parameters})
            loaded = self.graph_node(file_node)
            if loaded["group"]["failed"] or (loaded["group"]["error"] is not None):
                raise RuntimeError(f"{demo}.json does not load: {loaded['group']['error']}")
            names = [pin["name"] for pin in loaded["group"]["interface"]["outputs"]]
            if output not in names:
                raise RuntimeError(f"{demo}.json has no output '{output}' (it has {names})")
            published = c.call("geometry_graph_add_node", {"type": "output"})["id"]
            c.mutate("geometry_graph_set_parameter", {"node_id": published, "parameters": {"name": label, "material": m[material]}})
            c.mutate("geometry_graph_connect", {"source_node_id": file_node, "source_slot": names.index(output),
                                                "sink_node_id": published, "sink_slot": 0})
            c.mutate("create_node", {"scene_name": c.scene, "name": label, "parent_node_id": int(self.group)})
            c.settle()
            c.mutate("set_node_graph_mesh", {"scene_name": c.scene, "node_name": label, "graph_mesh": graph_mesh})
            for node in (file_node, published):
                for warning in self.graph_node(node).get("warnings", []):  # get_geometry_graph is the evaluation barrier
                    print(f"WARNING {label}: {warning}", flush=True)
        c.settle()
        self.low, self.high = c.subtree_world_aabb(int(self.group))
        if board is not None:
            margin, thickness = 0.12, 0.08   # meters before the scale
            c.shape("box", f"{name} Board", [(self.low[0] + self.high[0]) / 2, self.low[1] - thickness / 2, (self.low[2] + self.high[2]) / 2],
                    size=[self.high[0] - self.low[0] + 2 * margin, thickness, self.high[2] - self.low[2] + 2 * margin],
                    material_name=m[board], parent_node_id=int(self.group), motion_mode="none", reuse=False)
            c.settle()
            self.low, self.high = c.subtree_world_aabb(int(self.group))
        size = [scale * (self.high[i] - self.low[i]) for i in range(3)]
        print(f"  {name}: {size[0]:.2f} x {size[1]:.2f} x {size[2]:.2f} m at scale {scale}", flush=True)

    def graph_node(self, node_id):
        return next(node for node in self.c.call("get_geometry_graph")["nodes"] if node["id"] == node_id)

    def rotation(self, yaw):
        turned = about_y(yaw)
        return quat_mul(turned, turn([1.0, 0.0, 0.0], self.lean)) if self.lean else turned

    def extent(self, yaw):
        """(minimum, maximum) of the scaled exhibit turned by yaw degrees about Y, about its origin."""
        rotation = self.rotation(yaw)
        corners = [quat_rotate(rotation, [self.scale * x, self.scale * y, self.scale * z])
                   for x in (self.low[0], self.high[0]) for y in (self.low[1], self.high[1]) for z in (self.low[2], self.high[2])]
        return [min(p[i] for p in corners) for i in range(3)], [max(p[i] for p in corners) for i in range(3)]

    def width(self):
        low, high = self.extent(self.turn)
        return high[0] - low[0]

    def put(self, spot, yaw):
        """The center of the base onto spot, turned by yaw degrees about Y; a leaning exhibit with its back at the z of spot."""
        low, high = self.extent(yaw)
        z = low[2] if self.lean else (low[2] + high[2]) / 2
        self.c.set_node_transform(int(self.group), translation=[spot[0] - (low[0] + high[0]) / 2, spot[1] - low[1], spot[2] - z],
                                  rotation_xyzw=self.rotation(yaw), scale=[self.scale] * 3)


def lay_row(station, exhibits, y, z, center_x=0.0, gap=0.06, room=None):
    """The exhibits side by side along the station's x, their bases at y, centered on center_x, z."""
    widths = [exhibit.width() for exhibit in exhibits]
    total = sum(widths) + gap * (len(exhibits) - 1)
    if (room is not None) and (total > room):
        print(f"WARNING a row of {len(exhibits)} exhibits is {total:.2f} m wide and has {room:.2f} m", flush=True)
    x = center_x - total / 2
    for exhibit, width in zip(exhibits, widths):
        exhibit.put(station.world([x + width / 2, y, z]), station.yaw + exhibit.turn)
        x += width + gap


# --- the objects ----------------------------------------------------------------------------------

def build_workshop(c, m):
    root = c.group("Workshop", [0.0, 0.0, 0.0])
    high = WALL_HEIGHT
    side = ROOF_DEPTH - 2 * WALL_FACE
    window = {"height": high, "sill_depth": 0.08}
    plaster = {"wall": "Kit Plaster", "trim": "Kit Stone"}
    gutter = {"length": 4.0, "width": 0.2, "wall": 0.008, "brackets": 3}
    gutter_at = [high - 0.27, WALL_FACE + 1.15 * gutter["width"] / 2]   # under the eave, the bracket plates on the wall
    place_pieces(c, root, [
        {"shape": "architecture.window_row", "name": "Arched Windows", "position": [-4.0, 0.0, 0.0], "materials": plaster,
         "parameters": {**window, "windows": 3, "window_width": 0.7, "window_height": 1.5, "sill_height": 1.15, "arch_radius": 0.35}},
        {"shape": "architecture.window_row", "name": "Bench Windows", "position": [0.0, 0.0, 0.0], "materials": plaster,
         "parameters": {**window, "windows": 2, "window_width": 1.15, "window_height": 1.25, "sill_height": 1.4, "arch_radius": 0.14}},
        {"shape": "architecture.wall", "name": "Wheel Wall Panel", "position": [4.0, 0.0, 0.0], "materials": {"wall": "Kit Plaster"},
         "parameters": {"length": 4.0, "height": high}},
        {"shape": "architecture.wall", "name": "Back Wall", "position": [0.0, 0.0, -ROOF_DEPTH], "rotation_xyzw": about_y(180.0),
         "parameters": {"length": 12.0, "height": high}},
        {"shape": "architecture.wall", "name": "Left Wall", "position": [-6.0 + WALL_FACE, 0.0, -ROOF_DEPTH / 2], "rotation_xyzw": about_y(-90.0),
         "parameters": {"length": side, "height": high}},
        {"shape": "architecture.wall", "name": "Right Wall", "position": [6.0 - WALL_FACE, 0.0, -ROOF_DEPTH / 2], "rotation_xyzw": about_y(90.0),
         "parameters": {"length": side, "height": high}},
        {"shape": "architecture.roof", "name": "Roof", "position": [0.0, high, -ROOF_DEPTH / 2],
         "parameters": {"form": "shed", "width": 12.0, "depth": ROOF_DEPTH, "pitch": ROOF_PITCH, "overhang": 0.3}},
        {"shape": "architecture.gutter", "name": "Gutter Left", "position": [-4.0, *gutter_at], "materials": {"metal": m["copper"]},
         "parameters": {**gutter, "ends": "start"}},
        {"shape": "architecture.gutter", "name": "Gutter Middle", "position": [0.0, *gutter_at], "materials": {"metal": m["copper"]},
         "parameters": gutter},
        {"shape": "architecture.gutter", "name": "Gutter Right", "position": [4.0, *gutter_at], "materials": {"metal": m["copper"]},
         "parameters": {**gutter, "ends": "end"}},
    ])
    # The downpipe at the left end of the gutter: a pipe that lies along X, stood up.
    pipe = 0.1
    place_pieces(c, root, [
        {"shape": "industrial.pipe", "name": "Downpipe", "rotation_xyzw": turn([0.0, 0.0, 1.0], 90.0), "materials": {"metal": m["copper"]},
         "position": [-5.8 + pipe / 2, gutter_at[0] / 2, gutter_at[1]],
         "parameters": {"form": "straight", "diameter": pipe, "length": gutter_at[0], "flanges": "none", "segments": 12}},
        {"shape": "prop.barrel", "name": "Rain Barrel", "position": [-5.5, 0.0, 0.56], "parameters": {"height": 0.95, "radius": 0.33, "derive": []}},
    ])
    # One pane behind all five windows, in the middle of the wall's thickness.
    c.shape("box", "Glazing", [-2.0, 1.95, 0.0], size=[7.8, 1.9, 0.02], material_name=m["glass"], parent_node_id=root, motion_mode="none")


def build_bench(c, m):
    owner = "Bench"
    station = Station([0.0, 0.0, 0.0])
    root = c.group(owner, station.origin)
    top, length, depth = 0.86, 3.7, 0.74
    shelf_on_brackets(c, m, root, "Bench Board", 0.0, top, length, depth,
                      {"width": 0.09, "height": 0.5, "depth": 0.6, "thickness": 0.028, "holes": 1, "bolt": 0.03, "bevel": 0.006}, 4)
    # The flat parts lean on the wall under the sills, the solids lie before them.
    lean = 68.0
    flat = [Exhibit(c, m, owner, root, name, demo, {output: material}, scale, lean=lean, board=board)
            for name, demo, output, material, scale, board in (
                ("Union Plate", "region_booleans", "union", "steel", 0.33, None),
                ("Difference Plate", "region_booleans", "difference", "brass", 0.33, None),
                ("Intersection Plate", "region_booleans", "intersection", "copper", 0.33, None),
                ("Xor Plate", "region_booleans", "xor", "blued", 0.33, None),
                ("Offset Stars", "region_offset_fillet", "offsets", "brass", 0.125, "slate"),
                ("Filleted Stars", "region_offset_fillet", "corners", "steel", 0.14, "slate"))]
    solids = [Exhibit(c, m, owner, root, name, "region_extrude_holes", {output: material}, 0.3)
              for name, output, material in (("Drilled Plate", "plate", "blued"), ("Tapered Block", "block", "bronze"),
                                             ("Lathed Ring", "ring", "brass"), ("Bent Tube", "tube", "copper"))]
    lay_row(station, flat, top, WALL_FACE + 0.01, gap=0.08, room=length - 0.1)
    lay_row(station, solids, top, WALL_FACE + 0.52, gap=0.3, room=length - 0.1)


def build_wheel_wall(c, m):
    owner = "Wheel Wall"
    root = c.group(owner, [4.0, 0.0, 0.0])
    # A train of three with one tooth pitch: the diameter over the teeth count is the same.
    place_pieces(c, root, [
        {"shape": "prop.cog_wheel", "name": "Great Wheel", "position": [3.45, 2.32, WALL_FACE], "rotation_xyzw": ON_EDGE_Z,
         "materials": {"metal": m["iron"]},
         "parameters": {"diameter": 1.5, "teeth": 24, "spokes": 6, "thickness": 0.1, "bore": 0.16, "bevel": 0.012}},
        {"shape": "prop.cog_wheel", "name": "Pinion", "position": [4.47, 2.62, WALL_FACE], "materials": {"metal": m["brass"]},
         "rotation_xyzw": quat_mul(ON_EDGE_Z, about_y(15.0)),
         "parameters": {"diameter": 0.75, "teeth": 12, "spokes": 4, "thickness": 0.1, "bore": 0.1}},
        {"shape": "prop.cog_wheel", "name": "Idler", "position": [4.98, 2.24, WALL_FACE], "materials": {"metal": "Kit Rust"},
         "rotation_xyzw": quat_mul(ON_EDGE_Z, about_y(22.5)),
         "parameters": {"diameter": 0.5, "teeth": 8, "spokes": 3, "thickness": 0.1, "bore": 0.07}},
    ])
    top, length, depth = 1.0, 2.5, 0.34
    center_x = 3.5
    shelf_on_brackets(c, m, root, "Shelf Board", center_x, top, length, depth,
                      {"width": 0.06, "height": 0.28, "depth": 0.28, "thickness": 0.014, "holes": 1, "bolt": 0.014, "bevel": 0.004}, 3)
    parts = [Exhibit(c, m, owner, root, name, "modifiers", {output: material}, 0.36, turn_degrees)
             for name, output, material, turn_degrees in (("Shelled Tub", "shell", "blue", 0.0), ("Mirrored Gate", "mirror", "orange", 0.0),
                                                          ("Bent Post", "bend", "steel", 0.0), ("Twisted Bar", "twist", "brass", 0.0),
                                                          ("Tapered Pillar", "taper", "copper", 0.0), ("Decimated Ball", "decimate", "red", 0.0))]
    lay_row(Station([center_x, 0.0, 0.0]), parts, top, WALL_FACE + depth / 2, gap=0.12, room=length - 0.1)


def build_table(c, m):
    owner = "Table"
    station = Station([-0.3, 0.0, 3.1], yaw=-7.0)
    root = c.group(owner, station.origin)
    width, depth = 2.5, 1.1
    place_pieces(c, root, [{"shape": "prop.table", "name": "Display Table", "position": station.origin, "rotation_xyzw": station.rotation(),
                            "materials": {"wood": "Kit Pale Wood"},
                            "parameters": {"form": "table", "width": width, "depth": depth, "height": 0.75, "legs": "trestles"}}])
    top = surface_height(c, station.origin[0], station.origin[2], 2.0)
    blocks = [Exhibit(c, m, owner, root, name, "selection_bevel_inset", outputs, 0.25)
              for name, outputs in (("Plain Block", {"base": "ivory"}), ("Bevelled Rims", {"bevel rims": "steel"}),
                                    ("Inset Sides", {"inset sides": "brass"}), ("Open Top", {"open top": "green", "inside": "iron"}),
                                    ("Bevelled Uprights", {"bevel uprights": "copper"}), ("All Three", {"all three": "blued"}))]
    lever = Exhibit(c, m, owner, root, "Lever", "tags_and_selection", {"solid": "steel"}, 0.3)
    tagged = Exhibit(c, m, owner, root, "Lever Faces By Tag", "tags_and_selection",
                     {"top": "blue", "bevel": "yellow", "wall": "orange", "round": "green", "hole": "violet", "seam": "red"}, 0.3,
                     values={"explode": 0.1})
    report = Exhibit(c, m, owner, root, "Mesh Report", "mesh_report", {"solid": "ivory", "crate": "orange", "gauges": "steel"}, 0.16)
    lay_row(station, [lever, tagged, report], top, -0.26, gap=0.13, room=width - 0.15)
    lay_row(station, blocks, top, 0.27, gap=0.1, room=width - 0.15)


def build_crates(c, m):
    root = c.group("Crates", [-4.3, 0.0, 1.6])
    rng = random.Random(28)
    wood = {"wood": "Kit Wood", "trim": "Kit Pale Wood"}
    dark = {"wood": "Kit Dark Wood", "trim": "Kit Wood"}
    wall = 0.03

    # A crate of cog wheels on edge.
    wheels = Station([-3.55, 0.0, 1.25], yaw=-14.0)
    pieces = [{"shape": "prop.crate_open", "name": "Wheel Crate", "position": wheels.origin, "rotation_xyzw": wheels.rotation(), "materials": wood,
               "parameters": {"width": 0.95, "height": 0.42, "depth": 0.62, "wall": wall}}]
    for index, (diameter, teeth, metal) in enumerate(((0.5, 12, m["iron"]), (0.46, 11, m["brass"]), (0.5, 12, "Kit Rust"), (0.42, 10, m["steel"]),
                                                      (0.5, 12, m["iron"]))):
        lean = turn([0.0, 0.0, 1.0], -90.0 + rng.uniform(-7.0, 7.0))
        pieces.append({"shape": "prop.cog_wheel", "name": f"Crated Wheel {index + 1}", "parent_index": 0, "materials": {"metal": metal},
                       "position": wheels.world([-0.3 + index * 0.15, wall + diameter / 2 + 0.01, rng.uniform(-0.02, 0.02)]),
                       "rotation_xyzw": wheels.rotation(lean),
                       "parameters": {"diameter": diameter, "teeth": teeth, "spokes": 4, "thickness": 0.05, "bore": 0.06, "bevel": 0.006}})
    place_pieces(c, root, pieces)

    # Two crates on each other, the posts of the lower carrying the upper, with springs and bolts in the upper.
    stack = Station([-4.72, 0.0, 1.15], yaw=9.0)
    pieces = [{"shape": "prop.crate_open", "name": "Lower Crate", "position": stack.origin, "rotation_xyzw": stack.rotation(), "materials": dark,
               "parameters": {}},
              {"shape": "prop.crate_open", "name": "Spring Crate", "position": stack.world([0.0, 0.5, 0.0]), "rotation_xyzw": stack.rotation(),
               "materials": wood, "parameters": {}}]
    floor = 0.5 + wall
    for index in range(4):
        pieces.append({"shape": "machine.spring", "name": f"Spring {index + 1}", "parent_index": 1,
                       "position": stack.world([-0.26 + (index % 2) * 0.24, floor, -0.13 + (index // 2) * 0.26]), "rotation_xyzw": stack.rotation(),
                       "parameters": {"diameter": 0.18, "wire": 0.022, "coils": 7, "length": 0.36 + 0.06 * (index % 2)}})
    for index in range(5):
        pieces.append({"shape": "machine.bolt", "name": f"Bolt {index + 1}", "parent_index": 1,
                       "position": stack.world([0.16 + (index % 2) * 0.12, floor, -0.2 + index * 0.095]), "rotation_xyzw": stack.rotation(),
                       "parameters": {"diameter": 0.055, "length": 0.34 + 0.05 * (index % 3), "head": ("hex", "socket")[index % 2]}})
    place_pieces(c, root, pieces)

    # A long tray of rods.
    tray = Station([-3.7, 0.0, 2.75], yaw=18.0)
    placed = place_pieces(c, root, [{"shape": "prop.crate_open", "name": "Rod Tray", "position": tray.origin, "rotation_xyzw": tray.rotation(),
                                     "materials": dark, "parameters": {"width": 1.7, "height": 0.24, "depth": 0.5, "wall": wall, "frame": 0.04}}])
    radius, length = 0.036, 1.5
    metals = (m["steel"], m["brass"], m["copper"], m["steel"], m["blued"], m["steel"], m["brass"], m["steel"], m["copper"])
    for index, metal in enumerate(metals):
        layer, column = (0, index) if index < 5 else (1, index - 5)
        z = (-0.16 + column * 0.08) if layer == 0 else (-0.12 + column * 0.08)
        z *= radius / 0.036 * 0.95
        y = wall + radius + layer * radius * 1.75
        # A cone's base is its origin: the rod starts at -length / 2.
        c.shape("cone", f"Rod {index + 1}", tray.world([-length / 2 + rng.uniform(-0.04, 0.04), y, z]), height=length, bottom_radius=radius,
                top_radius=radius, slice_count=16, stack_count=1, rotation_xyzw=tray.rotation(ALONG_X), material_name=metal,
                parent_node_id=int(placed["Rod Tray"]["id"]), motion_mode="none")

    # A small crate of balls.
    balls = Station([-2.75, 0.0, 2.2], yaw=-30.0)
    placed = place_pieces(c, root, [{"shape": "prop.crate_open", "name": "Ball Crate", "position": balls.origin, "rotation_xyzw": balls.rotation(),
                                     "materials": wood, "parameters": {"width": 0.62, "height": 0.34, "depth": 0.5, "wall": wall, "frame": 0.05}}])
    radius = 0.062
    spots = [(-0.195 + i * 0.13, wall + radius, -0.13 + j * 0.13) for j in range(3) for i in range(4)]
    spots += [(-0.13 + i * 0.13, wall + radius * 2.42, -0.065 + j * 0.13) for j in range(2) for i in range(3)]
    for index, spot in enumerate(spots):
        c.shape("uv_sphere", f"Ball {index + 1}", balls.world(spot), radius=radius, slice_count=20, stack_count=12,
                material_name=m[("steel", "brass", "steel", "copper")[rng.randrange(4)]], parent_node_id=int(placed["Ball Crate"]["id"]),
                motion_mode="none")


def build_floor_wheels(c, m):
    root = c.group("Floor Wheels", [5.0, 0.0, 1.5])
    lean = 74.0
    radius = 0.55
    lying = Station([4.55, 0.0, 2.05], yaw=12.0)
    place_pieces(c, root, [
        # Leaning on the wall: the rim on the ground, the back of the wheel against the wall.
        {"shape": "prop.cog_wheel", "name": "Leaning Wheel", "materials": {"metal": "Kit Rust"},
         "position": [5.38, radius * math.sin(math.radians(lean)), WALL_FACE + radius * math.cos(math.radians(lean)) + 0.01],
         "rotation_xyzw": quat_mul(turn([1.0, 0.0, 0.0], lean), about_y(9.0)),
         "parameters": {"diameter": 2 * radius, "teeth": 14, "spokes": 5, "thickness": 0.09, "bore": 0.12}},
        {"shape": "prop.cog_wheel", "name": "Lying Wheel", "position": lying.origin, "rotation_xyzw": lying.rotation(), "materials": {"metal": m["iron"]},
         "parameters": {"diameter": 1.0, "teeth": 16, "spokes": 6, "thickness": 0.09, "bore": 0.12}},
        {"shape": "prop.cog_wheel", "name": "Wheel On It", "position": lying.world([0.07, 0.09, -0.05]), "rotation_xyzw": about_y(31.0),
         "materials": {"metal": m["brass"]}, "parameters": {"diameter": 0.6, "teeth": 12, "spokes": 4, "thickness": 0.07}},
        {"shape": "prop.cog_wheel", "name": "Small Wheel On Top", "position": lying.world([0.03, 0.16, -0.02]), "rotation_xyzw": about_y(5.0),
         "materials": {"metal": m["steel"]}, "parameters": {"diameter": 0.34, "teeth": 8, "spokes": 3, "thickness": 0.05, "bore": 0.05, "bevel": 0.005}},
        {"shape": "prop.bracket", "name": "Loose Bracket", "position": [3.1, 0.0, 1.55], "rotation_xyzw": about_y(38.0),
         "materials": {"metal": "Kit Steel"}, "parameters": {}},
        {"shape": "prop.bracket", "name": "Loose Bracket On Its Side", "position": [3.55, 0.1, 1.2], "rotation_xyzw": quat_mul(about_y(-25.0), ALONG_X),
         "materials": {"metal": "Kit Steel"}, "parameters": {"holes": 3, "width": 0.3}},
    ])


def build_yard(c, m):
    root = c.group("Yard", [0.0, 0.0, 0.0])
    # Thin slabs inside the shadow range; the paving's top is the ground the pieces stand on.
    c.shape("box", "Ground", [0.0, -0.06, 2.0], size=[44.0, 0.08, 44.0], material_name=m["ground"], parent_node_id=root, motion_mode="none")
    c.shape("box", "Paving", [0.0, -0.03, 4.8], size=[16.0, 0.06, 18.0], material_name=m["paving"], parent_node_id=root, motion_mode="none")


BUILDERS = {
    "Workshop": build_workshop,
    "Bench": build_bench,
    "Wheel Wall": build_wheel_wall,
    "Table": build_table,
    "Crates": build_crates,
    "Floor Wheels": build_floor_wheels,
}


def main():
    args = standard_args("Region Workshop - the kit shapes and demonstration graphs of regions, selections and modifiers")
    if reframe(args, TITLE, BASE, SHOTS, render_size=IMAGE_SIZE):
        return
    only = args.only
    if only and (only not in BUILDERS):
        raise SystemExit(f"--only: unknown object '{only}' (known: {', '.join(BUILDERS)})")
    c = Creation(TITLE, port=args.port, pause_s=0.0 if only else args.pause, editor_exe=args.editor_exe, reuse=args.reuse or bool(only),
                 keep_scenes=args.keep_scenes or bool(only), manage_windows=not args.keep_windows)
    if only:
        c.attach_scene()
        delete_object(c, only)
    else:
        print(f"scene: {c.new_scene()}")

    with fail_soft(c, BASE):
        m = {key: c.ensure_material(f"Workshop {key.capitalize()}", **fields) for key, fields in MATERIALS.items()}
        if only:
            BUILDERS[only](c, m)
        else:
            # Light first, so that a windowed build is lit and shadowed from the first piece on.
            c.ambience(ambient=[0.16, 0.18, 0.22], grid=False, sky={"_version": 3, "enabled": True, "mode": 1})
            c.shadow_range(SHADOW_RANGE, z_far=400.0)
            c.mutate("edit_camera", {"scene_name": c.scene, "camera_name": c.camera_name(), "fov_y": math.radians(FOV_Y)})
            c.light("directional", "Sun", [6.0, 12.0, 9.0], [1.0, 0.96, 0.88], 3.2, cast_shadow=True)
            sun_at = [6.0, 12.0, 9.0]
            c.set_node_transform("Sun", rotation_xyzw=look_at_quaternion(sun_at, v_add(sun_at, SUN_TOWARD)))
            build_yard(c, m)
            for name, build in BUILDERS.items():
                print(f"building {name}", flush=True)
                build(c, m)
        c.settle()
        hierarchy_report(c, TITLE)
        c.render_views(BASE, SHOTS, IMAGE_SIZE)
        if not (args.no_save or only):
            c.save(SAVE)
    print(f"{TITLE} complete.")


if __name__ == "__main__":
    main()
