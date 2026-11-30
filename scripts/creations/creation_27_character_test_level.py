#!/usr/bin/env python3
"""Creation 27 - Character Test Level.

A test LEVEL for the character controller (doc/editor/character_test_level.md,
doc/plans/simple_game.md "Test level"): a height field terrain and level kit
pieces laid out as stations, each exercising one item of R1 of the plan through
the real terrain and kit collision, a navigation seed with a built navigation
mesh, a player start, three bot starts and the pickups of the collection game.

The module is the DATA SOURCE of scripts/character_verify.py --only-stations,
which imports it; importing it has no side effects. make_level(agent) returns
the whole layout - the terrain heights, the kit pieces, the boxes and the
STATIONS - from the scene's navigation agent values (R4 of the plan), so the
level and its checks are one definition: every slope, ledge, ceiling and
doorway is derived from the agent's radius, height, maximum slope and maximum
climb with the margins below.

Every station walks toward -Z (yaw 0) unless its `move` says otherwise. A
station is a dict:

  name      the station's key (also the name of the verify's character)
  area      terrain or kit
  proves    the R1 item it proves
  geometry  what stands there
  start     feet position the character is created at
  move      [x, z] walk direction (None: no input)
  goal      the point the outcome refers to
  outcome   arrive, arrive_and_return, blocked, slide_down, fall, wall_slide,
            around, push_moves, push_holds or slot
  expect    the expected outcome in words
  nav       path (navigation_find_path start -> goal complete), no_path,
            detour (complete and longer than the straight line) or None
  nav_note  why the navigation mesh differs from the controller there, when
            it does by design
  ground    terrain or the node name the character stands on at the goal
  via       {node, z: [min, max]}: the node it stands on within that z range
  max_height, limit_z, box, ...: outcome parameters (see the verify)

Saved with save_scene to
res/editor/assets/character_test_level/character_test_level.glb (with its
terrain container .glb.erhe_terrain beside it; the navigation mesh lives in
the editor asset, a build product, so the verify builds it again). Built in a
self-launched headless editor (or --reuse an editor on --port).
"""

import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))

TITLE     = "Character Test Level"
SAVE_PATH = "res/editor/assets/character_test_level/character_test_level.glb"
BASE      = "logs/creations/character_test_level"

DEFAULT_EDITORS = (
    "build_xcode_metal_headless/bin/Debug/editor",
    "build_ninja_linux_vulkan_headless/bin/editor",
)

# Margins of the stations around the agent's limits.
SLOPE_MARGIN_DEGREES = 5.0   # ramps just under / just over the slope limit
LENGTH_MARGIN        = 0.1   # ledges, ceilings, the narrow doorway and the slot
LEDGE_OVER           = 0.02  # the ledge just above max_climb
CHARACTER_PADDING    = 0.02  # Jolt's character padding and Box3D's contact margin (doc/erhe/physics.md "Characters")
# The foot of a face too steep to walk is a concave corner with the floor: the round bottom rests against the face
# with the feet on the floor, within the characters' contact distance of it.
FOOT_HEIGHT          = CHARACTER_PADDING

# Pickups (doc/editor/game.md "Pickups"): the Pickup group's sensor sphere and the icosahedron drawn at its center,
# which is no navigation input (pass_through).
PICKUP_RADIUS        = 0.5
PICKUP_MESH_RADIUS   = 0.25
PICKUP_HEIGHT        = 0.5   # of the center above the ground

# Terrain: 0.25 m samples, 4 x 2 regions of 64 samples (64 m along x, 32 m along z).
TERRAIN_SPACING      = 0.25
TERRAIN_REGION_SIZE  = 64
TERRAIN_REGION_MIN   = [0, -2]
TERRAIN_REGION_COUNT = [4, 2]

# Kit area: one floor slab west of the terrain, its top at y = 0.
KIT_FLOOR_MIN = [-60.0, -30.0]
KIT_FLOOR_MAX = [0.0, 0.0]
KIT_FLOOR_THICKNESS = 0.2

WALL_THICKNESS = 0.25
WALL_HEIGHT    = 3.0
LANE_PITCH     = 3.0                       # kit lane wall spacing
LANE_INNER     = LANE_PITCH - WALL_THICKNESS
LANE_FRONT_Z   = -2.0
LANE_BACK_Z    = -16.0
FEATURE_Z      = -7.0
PLATFORM_RISE  = 1.0                       # stairs and ramp piece platforms

YAW_FORWARD = 0.0                          # faces -Z


def quat_yaw(yaw):
    """Rotation about +Y by yaw radians, [x, y, z, w]."""
    return [0.0, math.sin(0.5 * yaw), 0.0, math.cos(0.5 * yaw)]


Q_ALONG_Z = quat_yaw(0.5 * math.pi)      # a piece's +X along -Z


class Agent:
    """The navigation agent values the level is derived from (R4)."""

    def __init__(self, navigation):
        self.radius      = float(navigation.get("agent_radius", 0.3))
        self.height      = float(navigation.get("agent_height", 1.8))
        self.max_slope   = float(navigation.get("agent_max_slope", 45.0))
        self.max_climb   = float(navigation.get("agent_max_climb", 0.4))
        self.cell_size   = float(navigation.get("cell_size", 0.15))
        self.cell_height = float(navigation.get("cell_height", 0.1))


class Level:
    """The whole layout of the level for one Agent."""

    def __init__(self, agent):
        self.agent = agent
        a = agent
        self.slope_half  = 0.5 * a.max_slope
        self.slope_under = a.max_slope - SLOPE_MARGIN_DEGREES
        self.slope_over  = a.max_slope + SLOPE_MARGIN_DEGREES
        # The highest ledge a character climbs is max_climb (ruling G9 of doc/plans/simple_game.md).
        self.ledge_low   = a.max_climb - LENGTH_MARGIN
        self.ledge_climb = a.max_climb
        self.ledge_over  = a.max_climb + LEDGE_OVER
        # The navigation mesh resolves heights to one cell: the lowest ledge it does not join by its own rule.
        self.ledge_nav_over = a.max_climb + a.cell_height + LEDGE_OVER
        self.ceiling_high = a.height + LENGTH_MARGIN
        self.ceiling_low  = a.height - LENGTH_MARGIN
        # The navigation mesh erodes the radius off each side of an opening: the
        # wide doorway leaves the capsule's width of walkable polygon between them.
        self.door_wide   = 2.0 * (2.0 * a.radius)
        self.door_narrow = (2.0 * a.radius) - LENGTH_MARGIN
        self.slot_width  = (2.0 * a.radius) - LENGTH_MARGIN
        self.slot_height = a.max_climb - LENGTH_MARGIN
        # Terrain feature heights in climbs, so each is well past one step.
        self.ramp_rise   = 5.0 * a.max_climb
        self.cliff_rise  = 5.0 * a.max_climb
        self.moat_depth  = 5.0 * a.max_climb
        self.ridge_rise  = 2.5 * a.max_climb
        self.bowl_radius = 4.0
        # Cosine bowl: its steepest slope, at half its radius, is half the slope limit.
        self.bowl_depth  = math.tan(math.radians(self.slope_half)) * 2.0 * self.bowl_radius / math.pi
        self.ramps = {}
        self.terrain_lanes()
        self.pieces = []
        self.boxes  = []
        self.kit_layout()
        self.stations = []
        self.make_stations()
        self.markers = self.make_markers()

    # --- terrain -------------------------------------------------------------

    def terrain_lanes(self):
        self.start_x     = 3.0
        self.ramp_width  = 4.0
        self.ramp_foot_z = -6.0
        self.plateau_length = 6.0
        for name, cx, degrees in (("ramp_half", 9.0, self.slope_half), ("ramp_under", 15.0, self.slope_under), ("ramp_over", 21.0, self.slope_over)):
            run = self.ramp_rise / math.tan(math.radians(degrees))
            self.ramps[name] = {"cx": cx, "degrees": degrees, "run": run,
                                "top_z": self.ramp_foot_z - run,
                                "end_z": self.ramp_foot_z - run - self.plateau_length}
        self.bowl_center  = [27.0, -14.0]
        self.ridge_x      = 33.0
        self.ridge_z      = -14.0
        self.ridge_half   = self.ridge_rise / math.tan(math.radians(self.slope_half))
        self.cliff_x      = 39.0
        self.cliff_z      = [-22.0, -10.0]   # plateau z range
        self.moat_x       = 48.0
        self.island_min   = [45.0, -22.0]
        self.island_max   = [51.0, -16.0]
        self.moat_width   = 2.0

    def height(self, x, z):
        """World height of the terrain at a sample position."""
        half = 0.5 * self.ramp_width
        for ramp in self.ramps.values():
            if abs(x - ramp["cx"]) <= half:
                if (z < self.ramp_foot_z) and (z >= ramp["end_z"]):
                    return min((self.ramp_foot_z - z) * math.tan(math.radians(ramp["degrees"])), self.ramp_rise)
                return 0.0
        dx = x - self.bowl_center[0]
        dz = z - self.bowl_center[1]
        distance = math.sqrt((dx * dx) + (dz * dz))
        if distance < self.bowl_radius:
            return -0.5 * self.bowl_depth * (1.0 + math.cos(math.pi * distance / self.bowl_radius))
        if abs(x - self.ridge_x) <= half:
            return max(0.0, self.ridge_rise - (abs(z - self.ridge_z) * math.tan(math.radians(self.slope_half))))
        if (abs(x - self.cliff_x) <= half) and (self.cliff_z[0] <= z <= self.cliff_z[1]):
            return self.cliff_rise
        inside_outer = ((self.island_min[0] - self.moat_width) <= x <= (self.island_max[0] + self.moat_width)) and \
                       ((self.island_min[1] - self.moat_width) <= z <= (self.island_max[1] + self.moat_width))
        inside_island = (self.island_min[0] <= x <= self.island_max[0]) and (self.island_min[1] <= z <= self.island_max[1])
        if inside_outer and not inside_island:
            return -self.moat_depth
        return 0.0

    def terrain_samples(self):
        """[(x, z, height)] of every sample whose height is not 0."""
        samples = []
        i0 = TERRAIN_REGION_MIN[0] * TERRAIN_REGION_SIZE
        j0 = TERRAIN_REGION_MIN[1] * TERRAIN_REGION_SIZE
        for i in range(i0, i0 + (TERRAIN_REGION_COUNT[0] * TERRAIN_REGION_SIZE)):
            for j in range(j0, j0 + (TERRAIN_REGION_COUNT[1] * TERRAIN_REGION_SIZE)):
                x = i * TERRAIN_SPACING
                z = j * TERRAIN_SPACING
                h = self.height(x, z)
                if h != 0.0:
                    samples.append((x, z, h))
        return samples

    # --- kit -------------------------------------------------------------------

    def lane_x(self, index):
        """Center x of kit lane `index` (lane 0 next to the terrain)."""
        return -2.0 - (0.5 * LANE_PITCH) - (LANE_PITCH * index)

    def piece(self, name, shape, position, parameters=None, rotation=None):
        self.pieces.append({"name": name, "shape": shape, "position": [float(v) for v in position],
                            "parameters": dict(parameters or {}), "rotation_xyzw": rotation})

    def kit_layout(self):
        floor_size = [KIT_FLOOR_MAX[0] - KIT_FLOOR_MIN[0], KIT_FLOOR_MAX[1] - KIT_FLOOR_MIN[1]]
        self.piece("Kit Floor", "basic.floor_slab",
                   [0.5 * (KIT_FLOOR_MIN[0] + KIT_FLOOR_MAX[0]), -KIT_FLOOR_THICKNESS, 0.5 * (KIT_FLOOR_MIN[1] + KIT_FLOOR_MAX[1])],
                   {"width": floor_size[0], "depth": floor_size[1], "thickness": KIT_FLOOR_THICKNESS})

        # Enclosed lanes: dead ends, so the only way to each goal is through the lane's feature.
        self.lane_names = ["door_wide", "door_narrow", "ceiling_high", "ceiling_low",
                           "ledge_low", "ledge_climb", "ledge_over", "ledge_nav_over", "stairs", "ramp_piece"]
        lane_count = len(self.lane_names)
        wall_length = LANE_FRONT_Z - LANE_BACK_Z
        for index in range(lane_count + 1):
            x = self.lane_x(index) + (0.5 * LANE_PITCH)
            self.piece(f"Lane Wall {index}", "architecture.wall", [x, 0.0, 0.5 * (LANE_FRONT_Z + LANE_BACK_Z)],
                       {"length": wall_length, "height": WALL_HEIGHT, "thickness": WALL_THICKNESS}, Q_ALONG_Z)
        back_length = (LANE_PITCH * lane_count) + WALL_THICKNESS
        back_x = 0.5 * ((self.lane_x(0) + (0.5 * LANE_PITCH)) + (self.lane_x(lane_count - 1) - (0.5 * LANE_PITCH)))
        self.piece("Lane Back Wall", "architecture.wall", [back_x, 0.0, LANE_BACK_Z - (0.5 * WALL_THICKNESS)],
                   {"length": back_length, "height": WALL_HEIGHT, "thickness": WALL_THICKNESS})

        lane = {name: self.lane_x(index) for index, name in enumerate(self.lane_names)}
        self.lane = lane
        for name, width in (("door_wide", self.door_wide), ("door_narrow", self.door_narrow)):
            self.piece(f"Door {name}", "architecture.door_wall", [lane[name], 0.0, FEATURE_Z],
                       {"length": LANE_INNER, "height": WALL_HEIGHT, "thickness": WALL_THICKNESS, "opening_width": width})
        for name, underside in (("ceiling_high", self.ceiling_high), ("ceiling_low", self.ceiling_low)):
            self.piece(f"Ceiling {name}", "basic.floor_slab", [lane[name], underside, FEATURE_Z],
                       {"width": LANE_INNER, "depth": 2.0, "thickness": 0.2})
        ledge_depth = FEATURE_Z - LANE_BACK_Z
        for name, rise in (("ledge_low", self.ledge_low), ("ledge_climb", self.ledge_climb), ("ledge_over", self.ledge_over),
                           ("ledge_nav_over", self.ledge_nav_over)):
            self.piece(f"Ledge {name}", "basic.block", [lane[name], 0.0, 0.5 * (FEATURE_Z + LANE_BACK_Z)],
                       {"width": LANE_INNER, "height": rise, "depth": ledge_depth})

        # Stairs layout (built with level_create_layout) from z = -6 up PLATFORM_RISE over 2 m onto a platform block.
        self.stairs_origin = [lane["stairs"], 0.0, -6.0]
        self.stairs_run    = 2.0
        stairs_top_z = self.stairs_origin[2] - self.stairs_run
        self.piece("Stairs Platform", "basic.block", [lane["stairs"], 0.0, 0.5 * (stairs_top_z + LANE_BACK_Z)],
                   {"width": LANE_INNER, "height": PLATFORM_RISE, "depth": stairs_top_z - LANE_BACK_Z})

        # Ramp piece (wedge, convex hull) at half the slope limit: its low front edge at z = -6.
        self.wedge_run = PLATFORM_RISE / math.tan(math.radians(self.slope_half))
        wedge_front_z  = -6.0
        wedge_top_z    = wedge_front_z - self.wedge_run
        self.wedge_z   = [wedge_top_z, wedge_front_z]
        self.piece("Ramp Piece", "basic.wedge", [lane["ramp_piece"], 0.0, wedge_front_z - (0.5 * self.wedge_run)],
                   {"run": self.wedge_run, "rise": PLATFORM_RISE, "width": LANE_INNER})
        self.piece("Ramp Platform", "basic.block", [lane["ramp_piece"], 0.0, 0.5 * (wedge_top_z + LANE_BACK_Z)],
                   {"width": LANE_INNER, "height": PLATFORM_RISE, "depth": wedge_top_z - LANE_BACK_Z})

        # Open stations west of the lanes.
        self.slot_x = -35.0
        self.slot_z = [-13.0, -3.0]
        block_width = 1.0
        for side, sign in (("Left", -1.0), ("Right", 1.0)):
            x = self.slot_x + (sign * ((0.5 * self.slot_width) + (0.5 * block_width)))
            self.piece(f"Slot Block {side}", "basic.block", [x, 0.0, 0.5 * (self.slot_z[0] + self.slot_z[1])],
                       {"width": block_width, "height": self.slot_height, "depth": self.slot_z[1] - self.slot_z[0]})

        self.slide_wall_x = -40.5
        self.piece("Slide Wall", "architecture.wall", [self.slide_wall_x, 0.0, -8.0],
                   {"length": 12.0, "height": WALL_HEIGHT, "thickness": WALL_THICKNESS}, Q_ALONG_Z)

        self.rock_position = [-46.0, 0.0, -9.0]
        self.piece("Rock", "nature.rock", self.rock_position, {"form": "angular", "size": 3.0, "derive": []})

        # Bridge (triangle mesh) over the terrain moat; its deck is raised to y = 0 after placing.
        self.bridge_z = [-17.0, -13.0]
        self.piece("Bridge", "architecture.bridge_deck", [self.moat_x, 0.0, 0.5 * (self.bridge_z[0] + self.bridge_z[1])],
                   {"supports": "none", "length": self.bridge_z[1] - self.bridge_z[0], "width": 2.5}, Q_ALONG_Z)

        # Dynamic boxes to push: one the push force moves, one it cannot.
        self.boxes.append({"name": "Push Box Light", "size": 0.6, "mass": 10.0, "position": [-51.0, 0.3, -7.0]})
        self.boxes.append({"name": "Push Box Heavy", "size": 1.0, "mass": 1000.0, "position": [-56.0, 0.5, -7.0]})

    # --- stations --------------------------------------------------------------

    def make_stations(self):
        a = self.agent
        s = self.stations
        lift = 0.01  # start the feet this far above the ground

        for name, degrees, label in (("ramp_half", self.slope_half, "half the slope limit"),
                                     ("ramp_under", self.slope_under, "just under the slope limit")):
            ramp = self.ramps[name]
            goal_z = ramp["top_z"] - (0.5 * self.plateau_length)
            s.append({"name": name, "area": "terrain",
                      "proves": "walks up ground up to the maximum slope; stays on the ground walking down",
                      "geometry": f"terrain ramp at {degrees:.1f} degrees ({label}), rising {self.ramp_rise:.2f} m onto a plateau",
                      "start": [ramp["cx"], lift, -3.0], "move": [0.0, -1.0], "goal": [ramp["cx"], self.ramp_rise, goal_z],
                      "outcome": "arrive_and_return", "return_goal": [ramp["cx"], 0.0, -3.5],
                      "expect": "reaches the plateau; walks back down grounded every step",
                      "nav": "path", "ground": "terrain"})
        ramp = self.ramps["ramp_over"]
        s.append({"name": "ramp_over", "area": "terrain",
                  "proves": "does not walk up ground steeper than the maximum slope",
                  "geometry": f"terrain ramp at {self.slope_over:.1f} degrees (just over the slope limit)",
                  "start": [ramp["cx"] - 1.0, lift, -3.0], "move": [0.0, -1.0],
                  "goal": [ramp["cx"] - 1.0, self.ramp_rise, ramp["top_z"] - (0.5 * self.plateau_length)],
                  "outcome": "blocked", "max_height": FOOT_HEIGHT, "walk_steps": 960,
                  "expect": "stays at the ramp's foot, its feet on the floor",
                  "nav": "no_path", "ground": "terrain"})
        mid_run = 0.5 * ramp["run"]
        s.append({"name": "ramp_over_slide", "area": "terrain",
                  "proves": "slides down steeper ground",
                  "geometry": f"the {self.slope_over:.1f} degree ramp, the character placed halfway up",
                  "start": [ramp["cx"] + 1.0, self.height(ramp["cx"] + 1.0, self.ramp_foot_z - mid_run) + lift, self.ramp_foot_z - mid_run],
                  "move": None, "goal": [ramp["cx"] + 1.0, 0.0, self.ramp_foot_z + a.radius],
                  "outcome": "slide_down", "walk_steps": 960,
                  "expect": "slides down to the foot without input and stands there on the ground",
                  "nav": None, "ground": "terrain"})
        bx, bz = self.bowl_center
        s.append({"name": "bowl", "area": "terrain",
                  "proves": "stays on the ground walking down and up a slope",
                  "geometry": f"cosine bowl, radius {self.bowl_radius:.1f} m, depth {self.bowl_depth:.2f} m, steepest at half the slope limit",
                  "start": [bx, lift, bz + 7.0], "move": [0.0, -1.0], "goal": [bx, 0.0, bz - 7.0],
                  "outcome": "arrive", "descent_z": [bz - 7.0, bz + 7.0], "min_height": -self.bowl_depth,
                  "expect": "crosses the bowl through its bottom, grounded every step",
                  "nav": "path", "ground": "terrain"})
        s.append({"name": "ridge", "area": "terrain",
                  "proves": "stays on the ground over a crest and walking down",
                  "geometry": f"ridge {self.ridge_rise:.2f} m high, flanks at half the slope limit",
                  "start": [self.ridge_x, lift, self.ridge_z + 7.0], "move": [0.0, -1.0], "goal": [self.ridge_x, 0.0, self.ridge_z - 7.0],
                  "outcome": "arrive", "descent_z": [self.ridge_z - 7.0, self.ridge_z + 7.0], "max_height_reached": self.ridge_rise,
                  "expect": "walks over the crest and down the far flank, grounded every step",
                  "nav": "path", "ground": "terrain"})
        s.append({"name": "cliff_wall", "area": "terrain",
                  "proves": "is stopped by a wall (a steep terrain cliff)",
                  "geometry": f"terrain cliff {self.cliff_rise:.2f} m high",
                  "start": [self.cliff_x - 1.0, lift, -6.0], "move": [0.0, -1.0],
                  "goal": [self.cliff_x - 1.0, self.cliff_rise, -16.0],
                  "outcome": "blocked", "max_height": FOOT_HEIGHT, "limit_z": self.cliff_z[1] - TERRAIN_SPACING, "walk_steps": 960,
                  "expect": "stops at the cliff's foot and does not climb it",
                  "nav": "no_path", "ground": "terrain"})
        s.append({"name": "cliff_fall", "area": "terrain",
                  "proves": "falls under gravity off a ledge and lands",
                  "geometry": f"the top of the {self.cliff_rise:.2f} m cliff, walking off its far edge",
                  "start": [self.cliff_x + 1.0, self.cliff_rise + lift, self.cliff_z[0] + 3.0], "move": [0.0, -1.0],
                  "goal": [self.cliff_x + 1.0, 0.0, self.cliff_z[0] - 4.0], "fall_height": self.cliff_rise,
                  "outcome": "fall",
                  "expect": "walks off the edge, falls at g and lands grounded at the goal",
                  "nav": "no_path", "nav_note": "the navigation mesh has no drop-down links (doc/plans/simple_game.md \"Later\")",
                  "ground": "terrain"})
        island_center_x = 0.5 * (self.island_min[0] + self.island_max[0])
        s.append({"name": "bridge", "area": "terrain",
                  "proves": "walks over a kit piece's triangle mesh across a terrain gap",
                  "geometry": f"bridge deck over a {self.moat_width:.1f} m wide, {self.moat_depth:.2f} m deep moat around an island",
                  "start": [island_center_x, lift, -9.0], "move": [0.0, -1.0], "goal": [island_center_x, 0.0, -19.0],
                  "outcome": "arrive",
                  "via": {"node": "Bridge", "z": [self.island_max[1] + 0.25, self.island_max[1] + self.moat_width - 0.25]},
                  "expect": "crosses the bridge onto the island, standing on the bridge over the moat",
                  "nav": "path", "ground": "terrain"})

        lane = self.lane
        for name, width, outcome in (("door_wide", self.door_wide, "arrive"), ("door_narrow", self.door_narrow, "blocked")):
            station = {"name": name, "area": "kit",
                       "proves": "fits through a doorway wider than the capsule, is stopped by a narrower one",
                       "geometry": f"door wall with a {width:.2f} m opening across a dead-end lane",
                       "start": [lane[name], lift, -3.5], "move": [0.0, -1.0], "goal": [lane[name], 0.0, -12.0],
                       "outcome": outcome, "nav": "path" if outcome == "arrive" else "no_path", "ground": "Kit Floor"}
            if outcome == "arrive":
                station["expect"] = "walks through the doorway to the goal"
            else:
                station.update({"expect": "is stopped at the doorway", "limit_z": FEATURE_Z, "max_height": a.max_climb, "walk_steps": 720})
            s.append(station)
        for name, underside, outcome in (("ceiling_high", self.ceiling_high, "arrive"), ("ceiling_low", self.ceiling_low, "blocked")):
            station = {"name": name, "area": "kit",
                       "proves": "passes under a ceiling above its height, is stopped by a lower one",
                       "geometry": f"slab with its underside {underside:.2f} m up across a dead-end lane",
                       "start": [lane[name], lift, -3.5], "move": [0.0, -1.0], "goal": [lane[name], 0.0, -12.0],
                       "outcome": outcome, "nav": "path" if outcome == "arrive" else "no_path", "ground": "Kit Floor"}
            if outcome == "arrive":
                station["expect"] = "walks under the ceiling to the goal"
            else:
                station.update({"expect": "is stopped at the ceiling's edge", "limit_z": FEATURE_Z + 1.0, "max_height": a.max_climb, "walk_steps": 720})
            s.append(station)
        for name, rise, outcome in (("ledge_low", self.ledge_low, "arrive"), ("ledge_climb", self.ledge_climb, "arrive"),
                                    ("ledge_over", self.ledge_over, "blocked"), ("ledge_nav_over", self.ledge_nav_over, "blocked")):
            station = {"name": name, "area": "kit",
                       "proves": "steps up a ledge up to the maximum climb, not one above it",
                       "geometry": f"block {rise:.3f} m high across a dead-end lane (climb {a.max_climb:.2f} m)",
                       "start": [lane[name], lift, -3.5], "move": [0.0, -1.0], "goal": [lane[name], rise, -12.0],
                       "outcome": outcome, "nav": "path" if (outcome == "arrive") else "no_path",
                       "ground": f"Ledge {name}"}
            if name == "ledge_over":
                station["nav"]      = None
                station["nav_note"] = (f"inside the navigation mesh's height resolution of one cell ({a.cell_height:.2f} m): "
                                       "it may join a ledge up to max_climb plus a cell")
            if outcome == "arrive":
                station["expect"] = "steps up onto the ledge and walks to the goal on it"
            else:
                station.update({"expect": "is stopped at the ledge's face", "limit_z": FEATURE_Z, "max_height": a.max_climb, "walk_steps": 720,
                                "ground": "Kit Floor"})
            s.append(station)
        s.append({"name": "stairs", "area": "kit",
                  "proves": "steps up the steps of a kit stairs; stays on the ground walking down them",
                  "geometry": f"stairs layout rising {PLATFORM_RISE:.1f} m over {self.stairs_run:.1f} m onto a platform",
                  "start": [lane["stairs"], lift, -3.5], "move": [0.0, -1.0], "goal": [lane["stairs"], PLATFORM_RISE, -12.0],
                  "outcome": "arrive_and_return", "return_goal": [lane["stairs"], 0.0, -4.0],
                  "via": {"node": "Stairs", "z": [-7.6, -6.4]},
                  "expect": "climbs onto the platform; walks back down grounded every step",
                  "nav": "path", "ground": "Stairs Platform"})
        s.append({"name": "ramp_piece", "area": "kit",
                  "proves": "walks up and down a kit ramp (convex hull) at half the slope limit",
                  "geometry": f"wedge rising {PLATFORM_RISE:.1f} m over {self.wedge_run:.2f} m onto a platform",
                  "start": [lane["ramp_piece"], lift, -3.5], "move": [0.0, -1.0], "goal": [lane["ramp_piece"], PLATFORM_RISE, -12.0],
                  "outcome": "arrive_and_return", "return_goal": [lane["ramp_piece"], 0.0, -4.0],
                  "via": {"node": "Ramp Piece", "z": [self.wedge_z[0] + 0.5, self.wedge_z[1] - 0.5]},
                  "expect": "walks up onto the platform; walks back down grounded every step",
                  "nav": "path", "ground": "Ramp Platform"})
        s.append({"name": "slot", "area": "kit",
                  "proves": "walks along a slot narrower than the capsule, supported on its two edges; jumps out",
                  "geometry": f"slot {self.slot_width:.2f} m wide between two blocks {self.slot_height:.2f} m high",
                  "start": [self.slot_x, self.slot_height + 0.3, -4.0], "move": [0.0, -1.0], "goal": [self.slot_x, 0.0, -11.0],
                  "outcome": "slot",
                  "expect": "rests on the two edges, grounded; walks along the slot to the goal; a jump leaves the ground",
                  "nav": "path", "ground": None})
        diagonal = math.sqrt(0.5)
        s.append({"name": "wall_slide", "area": "kit",
                  "proves": "is stopped by a wall and slides along it",
                  "geometry": "wall along z, walked into at 45 degrees",
                  "start": [self.slide_wall_x + 1.5, lift, -3.0], "move": [-diagonal, -diagonal],
                  "goal": [self.slide_wall_x + (0.5 * WALL_THICKNESS) + a.radius, 0.0, -11.0],
                  "wall_x": self.slide_wall_x + (0.5 * WALL_THICKNESS),
                  "outcome": "wall_slide",
                  "expect": "stops against the wall and slides along it at the walk speed's component along the wall",
                  "nav": "path", "ground": "Kit Floor"})
        rx, _, rz = self.rock_position
        s.append({"name": "rock", "area": "kit",
                  "proves": "is turned aside by a kit rock's convex hull and walks around it",
                  "geometry": "angular rock, size 3, steep faces slanted to the walk",
                  "start": [rx, lift, rz + 6.0], "move": [0.0, -1.0], "goal": [rx, 0.0, rz - 4.0],
                  "outcome": "around", "max_height": 1.0, "deflection": 1.0,
                  "expect": "slides along the rock's slanted face, around it, and on to the goal's line behind it",
                  "nav": "detour", "ground": "Kit Floor"})
        light, heavy = self.boxes
        s.append({"name": "push_light", "area": "kit",
                  "proves": "pushes a dynamic body with its bounded force",
                  "geometry": f"dynamic box {light['size']:.1f} m, {light['mass']:.0f} kg",
                  "start": [light["position"][0], lift, -3.0], "move": [0.0, -1.0], "goal": [light["position"][0], 0.0, -9.0],
                  "outcome": "push_moves", "box": light["name"], "walk_steps": 720,
                  "expect": "pushes the box ahead of it along -Z",
                  "nav": "path", "ground": "Kit Floor"})
        s.append({"name": "push_heavy", "area": "kit",
                  "proves": "its push force is bounded",
                  "geometry": f"dynamic box {heavy['size']:.1f} m, {heavy['mass']:.0f} kg",
                  "start": [heavy["position"][0], lift, -3.0], "move": [0.0, -1.0], "goal": [heavy["position"][0], 0.0, -9.0],
                  "outcome": "push_holds", "box": heavy["name"], "walk_steps": 720,
                  "limit_z": heavy["position"][2] + (0.5 * heavy["size"]),
                  "expect": "is stopped by the box, which does not move",
                  "nav": "path", "nav_note": "dynamic bodies are not navigation input (doc/editor/navigation.md \"Input\")",
                  "ground": "Kit Floor"})

    def make_markers(self):
        """The game content: player start, bot starts, pickup markers and the navigation seed."""
        x = self.start_x
        pickups = [
            [self.ramps["ramp_half"]["cx"], self.ramp_rise, self.ramps["ramp_half"]["top_z"] - 3.0],
            [self.bowl_center[0], -self.bowl_depth, self.bowl_center[1]],
            [self.moat_x, 0.0, -19.0],
            [self.lane["stairs"], PLATFORM_RISE, -12.0],
            [self.lane["ledge_low"], self.ledge_low, -12.0],
        ]
        return {
            "seed":    {"name": "Navigation Seed", "position": [x, 0.0, -4.0]},
            "player":  {"name": "Player", "position": [x, 0.0, -8.0]},
            "bots":    [{"name": f"Bot {n + 1}", "position": p} for n, p in enumerate(([x - 1.5, 0.0, -14.0], [x + 1.5, 0.0, -14.0], [x, 0.0, -20.0]))],
            "pickups": [{"name": f"pickup_{n + 1}", "position": [p[0], p[1] + PICKUP_HEIGHT, p[2]], "ground": list(p)} for n, p in enumerate(pickups)],
        }

    def station(self, name):
        return next(station for station in self.stations if station["name"] == name)


def make_level(navigation_settings):
    return Level(Agent(navigation_settings))


# --- builder -------------------------------------------------------------------

def stroke_arguments(scene, points, height):
    """A raise or lower stroke that moves each listed sample by exactly `height`: a circle brush of radius 0.1 m with
    a hard edge covers the one sample under each point, and raise adds strength * time_step metres."""
    amount = abs(height)
    if amount >= 0.01:
        strength, time_step = amount, 1.0
    else:
        strength, time_step = 0.01, amount / 0.01
    return {"scene_name": scene, "operation": "raise" if height > 0.0 else "lower", "radius": 0.1, "falloff": 0.0,
            "shape": "circle", "strength": strength, "time_step": time_step, "points": points}


def build_terrain(c, level):
    c.mutate("terrain_create", {"scene_name": c.scene, "name": "Terrain", "position": [0.0, 0.0, 0.0],
                                "sample_spacing": TERRAIN_SPACING, "region_size": TERRAIN_REGION_SIZE,
                                "region_min": TERRAIN_REGION_MIN, "region_count": TERRAIN_REGION_COUNT})
    groups = {}
    for x, z, h in level.terrain_samples():
        groups.setdefault(h, []).append([x, z])
    for h, points in sorted(groups.items()):
        for begin in range(0, len(points), 4096):
            c.mutate("terrain_stroke", stroke_arguments(c.scene, points[begin:begin + 4096], h))
    terrain = c.call("terrain_get", {"scene_name": c.scene})
    print(f"terrain: {len(groups)} heights, {sum(len(p) for p in groups.values())} samples moved, "
          f"heights {terrain['height_min']:.3f} .. {terrain['height_max']:.3f}, {terrain['collision_body_count']} bodies")


def build_kit(c, level):
    pieces = []
    for piece in level.pieces:
        entry = {"shape": piece["shape"], "position": piece["position"], "name": piece["name"], "parameters": piece["parameters"]}
        if piece["rotation_xyzw"] is not None:
            entry["rotation_xyzw"] = piece["rotation_xyzw"]
        pieces.append(entry)
    reply = c.mutate("level_place_pieces", {"scene_name": c.scene, "snap": "none", "pieces": pieces})
    placed = {piece["name"]: piece for piece in reply["pieces"]}

    # The bridge deck's walking surface is above the piece origin: lower the piece so it lies at y = 0.
    bridge = placed["Bridge"]
    origin = bridge["position"]
    hit = c.geometry_query([{"type": "raycast", "origin": [origin[0], origin[1] + 5.0, origin[2]], "direction": [0.0, -1.0, 0.0]}])[0]
    if not hit.get("hit"):
        raise RuntimeError("no bridge deck under the bridge's origin")
    deck = hit["position"][1] - origin[1]
    c.mutate("set_node_transform", {"scene_name": c.scene, "node_id": int(bridge["id"]), "space": "world",
                                    "translation": [origin[0], origin[1] - deck, origin[2]]})

    stairs = c.mutate("level_create_layout", {
        "scene_name": c.scene, "name": "Stairs Layout", "position": level.stairs_origin, "rotation_xyzw": Q_ALONG_Z,
        "pattern": {"kind": "stairs", "stairs": {"width": LANE_INNER}},
        "points": [{"position": [0.0, 0.0, 0.0], "kind": "corner"}, {"position": [level.stairs_run, PLATFORM_RISE, 0.0], "kind": "corner"}]})
    fit = c.call("level_get_layouts", {"scene_name": c.scene})["layouts"][0]["stairs"]
    max_rise = max(abs(flight["rise"]) for flight in fit["flights"])
    if max_rise > level.agent.max_climb:
        raise RuntimeError(f"stairs step rise {max_rise} is above the climb {level.agent.max_climb}")
    print(f"kit: {len(placed)} pieces, bridge deck {deck:.3f} m above its origin, stairs '{stairs['name']}': {fit['summary']}")

    for box in level.boxes:
        c.shape("box", box["name"], box["position"], size=[box["size"]] * 3, motion_mode="dynamic", mass=box["mass"], reuse=False)


def build_markers(c, level):
    markers = level.markers
    seed = c.mutate("create_node", {"scene_name": c.scene, "name": markers["seed"]["name"], "position": markers["seed"]["position"]})
    c.mutate("navigation_set_seed", {"scene_name": c.scene, "node_id": int(seed["node_id"]), "seed": True})
    c.mutate("character_create", {"scene_name": c.scene, "name": markers["player"]["name"], "position": markers["player"]["position"],
                                  "yaw": YAW_FORWARD, "kind": "player"})
    for bot in markers["bots"]:
        c.mutate("character_create", {"scene_name": c.scene, "name": bot["name"], "position": bot["position"], "yaw": YAW_FORWARD, "kind": "bot"})
    pickups = c.group("Pickups", [0.0, 0.0, 0.0])
    material = c.make_material("Pickup", base_color=[1.0, 0.8, 0.1], emissive=[1.0, 0.7, 0.0], roughness=0.3)
    for pickup in markers["pickups"]:
        created = c.mutate("create_shape", {"scene_name": c.scene, "shape": "regular_polyhedron", "kind": "icosahedron",
                                            "radius": PICKUP_MESH_RADIUS, "name": pickup["name"], "position": pickup["position"],
                                            "motion_mode": "none", "material_name": material, "parent_node_id": int(pickups)})
        node_id = int(created.get("node_id", created.get("id")))
        c.mutate("set_item_flags", {"scene_name": c.scene, "ids": [int(created.get("mesh_node_id", node_id))], "flags": ["pass_through"]})
        c.mutate("set_item_property", {"item_id": node_id, "property": "Pickup.enabled", "value": True})
        c.mutate("set_item_property", {"item_id": node_id, "property": "Pickup.radius", "value": PICKUP_RADIUS})


def wait_navigation(c, job_id):
    """The navigation build job's final status; one editor frame between readings."""
    import time
    deadline = time.monotonic() + 600.0
    while time.monotonic() < deadline:
        status = c.call("get_save_status", {"job_id": job_id})
        if status.get("state") in ("done", "failed"):
            if status.get("state") != "done":
                raise RuntimeError(f"navigation_build failed: {status}")
            return status
        c.call("wait_frames", {"frames": 1})
    raise RuntimeError("navigation_build did not finish")


def wait_idle(c, timeout=600.0):
    """Returns once get_async_status reads settled in three consecutive calls; each call is a later editor frame."""
    import time
    deadline = time.monotonic() + timeout
    idle_count = 0
    while time.monotonic() < deadline:
        status = c.call("get_async_status")
        settled = status.get("idle", False) and all(
            status.get(field, 0) == 0 for field in ("pending_scene_commits", "queued_operations", "asset_loads"))
        idle_count = (idle_count + 1) if settled else 0
        if idle_count >= 3:
            return
    raise RuntimeError("editor not idle")


def new_scene(c, timeout=60.0):
    """Closes the scenes the editor holds, creates one and makes it the active scene; every wait reads the scene list."""
    import time
    for scene in c.call("list_scenes").get("scenes", []):
        c.mutate("close_scene", {"scene_name": scene["name"]})
    deadline = time.monotonic() + timeout
    while c.call("list_scenes").get("scenes", []):
        if time.monotonic() > deadline:
            raise RuntimeError("the editor's scenes did not close")
    c.mutate("create_scene")
    while True:
        names = [scene["name"] for scene in c.call("list_scenes").get("scenes", [])]
        if names:
            c.scene = names[0]
            c.mutate("set_active_scene", {"scene_name": c.scene})
            wait_idle(c)
            return c.scene
        if time.monotonic() > deadline:
            raise RuntimeError("create_scene made no scene")


def wait_node(c, name, timeout=60.0):
    """The id of the named node, read until it is in the scene (a light node is inserted on the next frame)."""
    import time
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        node = c.node_by_name(name)
        if node is not None:
            return node["id"]
    raise RuntimeError(f"no node {name}")


def save_level(c):
    """Saves the scene with its terrain container. A rebuild is a new scene, whose terrain store refuses a container
    of the previous build's scene (doc/editor/terrain.md "Storage"), so the previous files go first; the editor asset
    is a build product and goes with them."""
    from erhe_mcp import wait_for_save
    import prepared_asset_verify as pav
    path = os.path.join(pav.REPO_ROOT, SAVE_PATH)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    stem = os.path.splitext(path)[0]
    for stale in (path + ".erhe_terrain", path + ".erhe_terrain-journal", stem + ".erhe_editor", stem + ".erhe_editor-wal", stem + ".erhe_editor-shm"):
        if os.path.exists(stale):
            os.remove(stale)
    job = wait_for_save(c.call, c.mutate("save_scene", {"scene_name": c.scene, "path": SAVE_PATH}))
    store = job.get("terrain_store") or {}
    if (job.get("state") != "done") or (store.get("outcome") != "stored"):
        raise RuntimeError(f"save of {SAVE_PATH} did not store the terrain: {job}")
    print(f"saved scene to {SAVE_PATH} (terrain store: {store.get('outcome')}, {store.get('region_count', store.get('written_region_count'))} regions)")


def main():
    import argparse
    import prepared_asset_verify as pav
    from common import Creation

    parser = argparse.ArgumentParser(description=TITLE)
    parser.add_argument("--editor", default=None, help="editor binary to launch (default: the macOS or Linux headless Debug editor)")
    parser.add_argument("--reuse", action="store_true", help="use the editor already running on --port instead of launching one")
    parser.add_argument("--port", type=int, default=3743)
    parser.add_argument("--no-save", action="store_true", help="build without saving")
    args = parser.parse_args()

    editor = None
    port = args.port
    if not args.reuse:
        editor_path = args.editor or next((p for p in DEFAULT_EDITORS if os.path.isfile(os.path.join(pav.REPO_ROOT, p))), DEFAULT_EDITORS[0])
        editor = pav.Editor(editor_path)
        port = int(editor.client.url.split(":")[2].split("/")[0])
    try:
        c = Creation(TITLE, port=port, pause_s=0.0, reuse=True, keep_scenes=True, manage_windows=False)
        print(f"scene: {new_scene(c)}")
        c.set_physics(False)
        c.mutate("set_scene_settings", {"scene_name": c.scene, "merge": True, "settings": {"_version": 3, "export_settings": {}}})
        navigation = c.call("get_scene_settings", {"scene_name": c.scene})["settings"]["export_settings"]["navigation"]
        level = make_level(navigation)
        a = level.agent
        print(f"agent: radius {a.radius}, height {a.height}, max slope {a.max_slope}, max climb {a.max_climb}")

        c.light("directional", "Sun", [0.0, 20.0, 0.0], [1.0, 0.97, 0.92], 3.0)
        c.mutate("set_node_transform", {"scene_name": c.scene, "node_id": int(wait_node(c, "Sun")), "space": "world",
                                        "rotation_xyzw": [-0.3535534, 0.3535534, 0.1464466, 0.8535534]})
        c.ambience(ambient=[0.25, 0.27, 0.3])
        c.shadow_range(80.0, z_far=300.0)

        build_terrain(c, level)
        build_kit(c, level)
        build_markers(c, level)
        wait_idle(c)
        status = wait_navigation(c, c.mutate("navigation_build", {"scene_name": c.scene})["job_id"])
        nav = status.get("navigation", {})
        print(f"navigation: {nav.get('polygon_count')} polygons, {nav.get('island_count')} islands, "
              f"{nav.get('reachable_island_count')} reachable, steep {nav.get('steep_polygon_count')}")

        c.place_camera([-10.0, 30.0, 25.0], [0.0, 0.0, -12.0])
        os.makedirs(os.path.join(pav.REPO_ROOT, os.path.dirname(BASE)), exist_ok=True)
        c.call("render_scene_image", {"scene": c.scene, "width": 1280, "height": 720, "output": "png", "path": f"{BASE}_overview.png",
                                      "camera": {"eye": [-12.0, 34.0, 22.0], "target": [2.0, 0.0, -14.0], "fov_y_degrees": 60.0,
                                                 "near": 0.1, "far": 300.0}})
        if not args.no_save:
            # The scene's default brush library: the level uses kit pieces and private boxes only.
            c.mutate("delete_nodes", {"scene_name": c.scene, "names": ["Brushes"]})
            wait_idle(c)
            save_level(c)
        print(f"{TITLE} complete.")
    finally:
        if editor is not None:
            editor.stop()


if __name__ == "__main__":
    main()
