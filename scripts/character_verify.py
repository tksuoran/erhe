#!/usr/bin/env python3
"""Verify the game characters in the scene (doc/editor/character_controller.md "Verification",
doc/plans/simple_game.md "Verification").

Launches a headless editor (ERHE_AI_DRIVER=1, ERHE_DETERMINISTIC_CLOCK=1, ERHE_DEFAULT_LAYOUT=1 through
prepared_asset_verify.Editor, stopped by its own pid) and checks over MCP. Every wait reads the character's
fixed step count or state; nothing sleeps.

- basic: in a new scene with a static box floor, character_create makes a player character with two
  overrides under a "Carrier" node, the resolved settings take the scene's navigation agent values for the
  capsule; game_play starts play with one controller; the character lands on the floor, grounded with the
  floor's node as its ground; walking forward, with the carrier's transform written in place every frame, it
  reaches the walk speed, advances by the walk speed times the time of the steps along its facing, its node's
  world transform follows the controller (read in the same frame) and it is never teleported; a jump leaves the
  ground, reaches the jump height and lands; a set_node_transform of the character teleports it once and it
  falls from there; a save and an export_gltf while playing are refused and write no file; game_stop restores
  the node's start pose (its node read, after play moved it); a character deactivated during play keeps its
  start pose for the stop, inactive at the stop or reactivated before it; a character reparented during play
  stops at its start world pose; a character deleted during play is back at its start pose after the stop and
  an undo; a save, close and open keep the character item and its overrides.
- stations: opens the character test level (doc/editor/character_test_level.md), builds its navigation mesh, creates
  one character per station of scripts/creations/creation_27_character_test_level.py at its start and plays them all
  with the clock in manual mode, one fixed step queued per frame, so every step of every character is read; checks
  each station's outcome, that every node stands at its controller's position, and the navigation mesh's path from
  start to goal against the controller's outcome (R4 of doc/plans/simple_game.md).

Usage: python3 scripts/character_verify.py [--editor <binary>] [--only-basic] [--only-stations] [--level <glb>]
       [--trace <station>] [--keep]
"""

import argparse
import math
import os
import shutil
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "creations"))
import prepared_asset_verify as pav  # noqa: E402
from prepared_asset_verify import Editor, check  # noqa: E402

DEFAULT_EDITORS = (
    "build_xcode_metal_headless/bin/Debug/editor",
    "build_ninja_linux_vulkan_headless/bin/editor",
)

FIXED_STEP_HZ = 240.0
WALK_SPEED    = 3.0
JUMP_HEIGHT   = 0.8
OVERRIDES     = {"walk_speed": WALK_SPEED, "jump_height": JUMP_HEIGHT}
START         = [1.0, 0.25, 2.0]
FLOOR_TOP     = 0.0

def group_warnings(log_start, scene, provoked):
    """The warning and error lines since log_start, less the box generator's own normal fallback (the floor) and the
    play refusals the group provokes itself, each of which must appear exactly once."""
    lines = pav.read_log()[log_start:].splitlines()
    expected = [f"{action} of '{scene}' refused: the scene is playing; stop play first, so the file holds the characters' start poses"
                for action in provoked]
    warnings = []
    for line in lines:
        if not (("] [W] [" in line) or ("] [E] [" in line)) or ("Used fallback smooth normal" in line):
            continue
        matched = next((text for text in expected if line.endswith(text)), None)
        if matched is not None:
            expected.remove(matched)
            continue
        warnings.append(line)
    return warnings + [f"missing provoked refusal: {text}" for text in expected]


def create_scene(editor):
    before = set(editor.scene_names())
    editor.call("create_scene")
    deadline = time.monotonic() + 60.0
    while time.monotonic() < deadline:
        added = sorted(set(editor.scene_names()) - before)
        if added:
            editor.wait_idle()
            return added[0]
    raise RuntimeError("create_scene made no scene")


def character_state(editor, node_id):
    return editor.call("get_character_state", {"node_id": node_id})


def wait_state(editor, node_id, label, predicate, max_steps, each_frame=None):
    """Reads the character once per frame until predicate(state) holds; None after max_steps fixed steps.
    each_frame(), when given, runs before each reading."""
    first = character_state(editor, node_id)
    state = first
    deadline = time.monotonic() + 300.0
    while not predicate(state):
        if (state["step_count"] - first["step_count"]) > max_steps:
            print(f"  {label}: not reached in {max_steps} steps; last state {state}", flush=True)
            return None
        if time.monotonic() > deadline:
            raise RuntimeError(f"{label}: no progress (step_count {state['step_count']})")
        if each_frame is not None:
            each_frame()
        state = character_state(editor, node_id)
    return state


def node_id_by_name(editor, scene, name):
    for node in editor.call("get_scene_nodes", {"scene_name": scene})["nodes"]:
        if node["name"] == name:
            return node["id"]
    return None


def node_world_translation(editor, scene, node_id):
    return editor.call("get_node_details", {"scene_name": scene, "node_id": node_id})["world_transform"]["translation"]


def state_and_node(editor, scene, node_id):
    """The character state and its node's world transform, read in one editor frame."""
    reply = editor.call("batch", {"calls": [
        {"tool": "get_character_state", "arguments": {"node_id": node_id}},
        {"tool": "get_node_details", "arguments": {"scene_name": scene, "node_id": node_id}}
    ]})
    results = reply["results"]
    return results[0]["result"], results[1]["result"]["world_transform"]


def near(a, b, tolerance):
    return abs(a - b) <= tolerance


def near3(a, b, tolerance):
    return all(near(a[i], b[i], tolerance) for i in range(3))


def overrides_match(overrides, expected):
    """The overrides are float32 values: compared to the requested ones within float precision."""
    return (set(overrides) == set(expected)) and all(near(overrides[key], value, 1e-6) for key, value in expected.items())


def yaw_of_rotation(xyzw):
    """The yaw (about +Y, 0 facing -Z) of a node rotation [x, y, z, w]."""
    x, y, z, w = xyzw
    # -Z rotated by the quaternion
    fx = -(2.0 * (x * z + w * y))
    fz = -(1.0 - 2.0 * (x * x + y * y))
    return math.atan2(-fx, -fz)


def play(editor, scene):
    return editor.call("game_play", {"scene_name": scene})


def stop(editor, scene):
    return editor.call("game_stop", {"scene_name": scene})


def walk_for(editor, node_id, steps):
    editor.call("character_set_input", {"node_id": node_id, "move": [0.0, -1.0], "facing_yaw": 0.0})
    first = character_state(editor, node_id)
    walked = wait_state(editor, node_id, "walk", lambda s: (s["step_count"] - first["step_count"]) >= steps, 4 * steps)
    editor.call("character_set_input", {"node_id": node_id, "move": [0.0, 0.0]})
    return walked


def run_basic(editor, work):
    scene = create_scene(editor)
    floor = editor.call("create_shape", {
        "scene_name": scene, "shape": "box", "size": [20.0, 1.0, 20.0], "position": [0.0, FLOOR_TOP - 0.5, 0.0],
        "motion_mode": "static", "name": "Floor"
    })
    editor.wait_idle()
    floor_id = floor.get("node_id", floor.get("id"))
    if floor_id is None:
        floor_id = node_id_by_name(editor, scene, "Floor")
    editor.call("create_node", {"scene_name": scene, "name": "Carrier"})
    editor.call("create_node", {"scene_name": scene, "name": "Shelf", "position": [5.0, 1.0, -3.0]})
    editor.wait_idle()
    carrier_id = node_id_by_name(editor, scene, "Carrier")
    shelf_id   = node_id_by_name(editor, scene, "Shelf")

    created = editor.call("character_create", {
        "scene_name": scene, "name": "Runner", "position": START, "yaw": 0.0, "kind": "player",
        "settings": OVERRIDES
    })
    node_id = created["node_id"]
    settings = created["settings"]
    editor.call("reparent_item", {"scene_name": scene, "item_id": node_id, "parent_id": carrier_id})
    editor.wait_idle()
    check("basic: character_create makes a player with the two overrides",
          (created["kind"] == "player") and overrides_match(created["overrides"], OVERRIDES),
          f"{created['kind']}, {created['overrides']}")
    check("basic: the capsule settings default to the navigation agent values",
          near(settings["radius"], 0.3, 1e-6) and near(settings["height"], 1.8, 1e-6)
          and near(settings["max_slope"], 45.0, 1e-6) and near(settings["max_climb"], 0.4, 1e-6),
          f"{settings}")
    before_play = character_state(editor, node_id)
    check("basic: before play the character has no controller and reports its node's pose",
          (not before_play["playing"]) and near3(before_play["position"], START, 1e-5),
          f"{before_play['playing']}, {before_play['position']}")
    refusal = editor.refusal("character_set_input", {"node_id": node_id, "move": [0.0, -1.0]})
    check("basic: character_set_input is refused before play", (refusal is not None) and ("not playing" in refusal), f"{refusal}")

    started = play(editor, scene)
    check("basic: game_play starts play with one controller",
          started["playing"] and (started["character_count"] == 1) and (started["playing_count"] == 1) and started["simulation_running"],
          f"{started}")

    landed = wait_state(editor, node_id, "land", lambda s: s["grounded"], 4 * int(FIXED_STEP_HZ))
    check("basic: the character lands on the floor and is grounded", landed is not None and near(landed["position"][1], FLOOR_TOP, 0.02),
          f"{landed['position'] if landed else None}")
    if landed is None:
        return
    check("basic: its ground is the floor, normal up",
          (landed["ground_state"] == "on_ground") and (landed["ground_node_id"] == floor_id) and near(landed["ground_normal"][1], 1.0, 1e-3),
          f"{landed['ground_state']}, ground node {landed['ground_node_id']} (floor {floor_id}), normal {landed['ground_normal']}")

    # The carrier's transform written in place each frame: its propagation reaches the character's node unchanged.
    def touch_carrier():
        editor.call("set_node_transform", {"scene_name": scene, "node_id": carrier_id, "translation": [0.0, 0.0, 0.0]})

    # Forward is -Z at yaw 0.
    editor.call("character_set_input", {"node_id": node_id, "move": [0.0, -1.0], "facing_yaw": 0.0})
    moving = wait_state(editor, node_id, "walk speed", lambda s: near(s["horizontal_speed"], WALK_SPEED, 1e-3), int(FIXED_STEP_HZ), touch_carrier)
    check("basic: walking reaches the walk speed", moving is not None, f"{moving['horizontal_speed'] if moving else None}")
    if moving is None:
        return
    walked = wait_state(editor, node_id, "walk", lambda s: (s["step_count"] - moving["step_count"]) >= 2 * int(FIXED_STEP_HZ), 4 * int(FIXED_STEP_HZ), touch_carrier)
    check("basic: the walk runs its steps", walked is not None, "")
    if walked is None:
        return
    seconds  = (walked["step_count"] - moving["step_count"]) / FIXED_STEP_HZ
    distance = moving["position"][2] - walked["position"][2]
    check("basic: the walk advances by the walk speed times the time along the facing",
          near(distance, WALK_SPEED * seconds, 0.01 * WALK_SPEED * seconds) and near(walked["position"][0], START[0], 1e-3)
          and near(walked["position"][1], FLOOR_TOP, 0.02) and near(walked["yaw"], 0.0, 1e-4),
          f"{distance:.4f} m in {seconds:.4f} s, expected {WALK_SPEED * seconds:.4f}; x {walked['position'][0]:.5f}, yaw {walked['yaw']:.5f}")
    check("basic: a carrier write that leaves the character in place does not teleport it", walked["teleport_count"] == 0,
          f"teleport_count {walked['teleport_count']}")
    in_frame, node_world = state_and_node(editor, scene, node_id)
    check("basic: the node's world transform is the controller's pose (same frame)",
          near3(node_world["translation"], in_frame["position"], 1e-4) and near(yaw_of_rotation(node_world["rotation_xyzw"]), in_frame["yaw"], 1e-4)
          and (in_frame["position"][2] < START[2] - 1.0),
          f"node {node_world['translation']}, state {in_frame['position']}")

    editor.call("character_set_input", {"node_id": node_id, "move": [0.0, 0.0]})
    rest = wait_state(editor, node_id, "rest", lambda s: s["horizontal_speed"] < 1e-4, int(FIXED_STEP_HZ))
    check("basic: without input the character brakes to rest", rest is not None and rest["grounded"], f"{rest['horizontal_speed'] if rest else None}")
    if rest is None:
        return

    ground_y = rest["position"][1]
    editor.call("character_set_input", {"node_id": node_id, "jump": True})
    airborne = wait_state(editor, node_id, "take off", lambda s: not s["grounded"], 60)
    check("basic: a jump leaves the ground", airborne is not None, "")
    if airborne is None:
        return
    apex = {"y": airborne["position"][1]}

    def track_landing(state):
        apex["y"] = max(apex["y"], state["position"][1])
        return state["grounded"]

    landed_again = wait_state(editor, node_id, "jump landing", track_landing, 2 * int(FIXED_STEP_HZ))
    check("basic: the jump reaches the jump height", near(apex["y"] - ground_y, JUMP_HEIGHT, 0.03), f"apex {apex['y'] - ground_y:.4f} m")
    check("basic: the jump lands back on the floor", (landed_again is not None) and near(landed_again["position"][1], ground_y, 0.02),
          f"{landed_again['position'] if landed_again else None}")
    if landed_again is None:
        return
    after = wait_state(editor, node_id, "no second jump", lambda s: (s["step_count"] - landed_again["step_count"]) >= 60, 120)
    check("basic: one jump request jumps once", (after is not None) and after["grounded"], f"{after['grounded'] if after else None}")

    # A transform write from outside teleports the controller once; it simulates on from there.
    target = [3.0, 1.0, -2.0]
    editor.call("set_node_transform", {"scene_name": scene, "node_id": node_id, "translation": target, "rotation_xyzw": [0.0, 0.0, 0.0, 1.0]})
    teleported = character_state(editor, node_id)
    check("basic: set_node_transform during play teleports the character once to the written pose",
          (teleported["teleport_count"] == 1) and near(teleported["position"][0], target[0], 1e-4) and near(teleported["position"][2], target[2], 1e-4)
          and near(teleported["position"][1], target[1], 0.05),
          f"teleport_count {teleported['teleport_count']}, position {teleported['position']}")
    fell = wait_state(editor, node_id, "fall after teleport", lambda s: s["grounded"], int(FIXED_STEP_HZ))
    check("basic: after the teleport it keeps simulating and falls onto the floor",
          (fell is not None) and near(fell["position"][1], FLOOR_TOP, 0.02) and (fell["teleport_count"] == 1),
          f"{fell['position'] if fell else None}, teleport_count {fell['teleport_count'] if fell else None}")

    state = editor.call("get_game_state", {"scene_name": scene})
    check("basic: get_game_state reports play and the step count", state["playing"] and (state["step_count"] >= (fell or after)["step_count"]), f"{state}")

    path = os.path.join(work, "character_basic.glb")
    try:
        job = editor.client.save("save_scene", {"scene_name": scene, "path": path})
        refusal = job.get("error", "") if job.get("state") == "failed" else None
    except RuntimeError as error:
        refusal = str(error)
    check("basic: a save while playing is refused and writes no file",
          (refusal is not None) and ("the scene is playing" in refusal) and not os.path.exists(path), f"{refusal}")
    export_path = os.path.join(work, "character_export.glb")
    refusal = editor.refusal("export_gltf", {"scene_name": scene, "path": export_path, "editor_state": True})
    check("basic: export_gltf while playing is refused and writes no file",
          (refusal is not None) and ("the scene is playing" in refusal) and not os.path.exists(export_path), f"{refusal}")

    stopped_reply = stop(editor, scene)
    stopped = character_state(editor, node_id)
    node_after = node_world_translation(editor, scene, node_id)
    check("basic: game_stop ends play and restores the start pose (the node, which play moved)",
          stopped_reply["stopped"] and (not stopped_reply["playing"]) and (not stopped["playing"])
          and near3(node_after, START, 1e-5) and near(stopped["yaw"], 0.0, 1e-5),
          f"node {node_after}, yaw {stopped['yaw']}")

    # Deactivated during play and still inactive at the stop.
    play(editor, scene)
    walk_for(editor, node_id, 120)
    editor.call("set_item_property", {"item_id": node_id, "property": "active", "value": "false"})
    editor.wait_idle()
    inactive = editor.call("get_game_state", {"scene_name": scene})
    stop(editor, scene)
    editor.call("set_item_property", {"item_id": node_id, "property": "active", "value": "true"})
    editor.wait_idle()
    node_after = node_world_translation(editor, scene, node_id)
    check("basic: a character inactive at the stop is restored to its start pose",
          (inactive["playing_count"] == 0) and near3(node_after, START, 1e-5), f"playing_count {inactive['playing_count']}, node {node_after}")

    # Deactivated and reactivated during play: the reactivation does not record a new start pose.
    play(editor, scene)
    walk_for(editor, node_id, 120)
    editor.call("set_item_property", {"item_id": node_id, "property": "active", "value": "false"})
    editor.wait_idle()
    editor.call("set_item_property", {"item_id": node_id, "property": "active", "value": "true"})
    editor.wait_idle()
    reactivated = editor.call("get_game_state", {"scene_name": scene})
    walk_for(editor, node_id, 120)
    stop(editor, scene)
    node_after = node_world_translation(editor, scene, node_id)
    check("basic: a character reactivated during play stops at its first start pose",
          (reactivated["playing_count"] == 1) and near3(node_after, START, 1e-5), f"playing_count {reactivated['playing_count']}, node {node_after}")

    # Reparented during play: the start world pose comes back through the new parent.
    play(editor, scene)
    walk_for(editor, node_id, 120)
    editor.call("reparent_item", {"scene_name": scene, "item_id": node_id, "parent_id": shelf_id})
    editor.wait_idle()
    walk_for(editor, node_id, 60)
    stop(editor, scene)
    node_after = node_world_translation(editor, scene, node_id)
    check("basic: a character reparented during play stops at its start world pose", near3(node_after, START, 1e-4), f"node {node_after}")
    editor.call("reparent_item", {"scene_name": scene, "item_id": node_id, "parent_id": carrier_id})
    editor.wait_idle()

    # Deleted during play: the node leaves at its start pose, so the undo brings it back there.
    play(editor, scene)
    walk_for(editor, node_id, 120)
    editor.call("delete_nodes", {"scene_name": scene, "ids": [node_id]})
    editor.wait_idle()
    deleted = editor.call("get_game_state", {"scene_name": scene})
    stop(editor, scene)
    editor.call("undo")
    editor.wait_idle()
    restored_id = node_id_by_name(editor, scene, "Runner")
    node_after = node_world_translation(editor, scene, restored_id) if restored_id is not None else None
    check("basic: a character deleted during play is back at its start pose after stop and undo",
          (deleted["character_count"] == 0) and (node_after is not None) and near3(node_after, START, 1e-5),
          f"character_count {deleted['character_count']}, node {node_after}")

    editor.save(scene, path)
    editor.close(scene)
    reopened = editor.load(path)
    reopened_id = node_id_by_name(editor, reopened, "Runner")
    check("basic: the reopened scene has the character node", reopened_id is not None, f"{reopened}")
    if reopened_id is None:
        return
    loaded = character_state(editor, reopened_id)
    check("basic: the reopened character keeps its kind, overrides and start pose",
          (loaded["kind"] == "player") and overrides_match(loaded["overrides"], OVERRIDES) and near3(loaded["position"], START, 1e-5),
          f"{loaded['kind']}, {loaded['overrides']}, {loaded['position']}")
    editor.close(reopened)
    return scene


# --- stations ------------------------------------------------------------------------------------------------------

STEP_SECONDS = 1.0 / FIXED_STEP_HZ
STEP_SLACK   = 480


def yaw_of_move(move):
    """The yaw (0 facing -Z, counterclockwise seen from above) of a walk direction [x, z]."""
    return math.atan2(-move[0], -move[1])


def progress(position, move, origin):
    """How far position lies from origin along the walk direction move ([x, z], normalized here)."""
    length = math.hypot(move[0], move[1])
    return (((position[0] - origin[0]) * move[0]) + ((position[2] - origin[2]) * move[1])) / length


class Phase:
    """One input held until done(state, run) holds or max_steps fixed steps pass."""

    def __init__(self, label, move=None, jump=False, done=None, max_steps=480):
        self.label     = label
        self.move      = move
        self.jump      = jump
        self.done      = done
        self.max_steps = max_steps


class Station_run:
    def __init__(self, station, node_id, phases):
        self.station  = station
        self.node_id  = node_id
        self.phases   = phases
        self.index    = 0
        self.started  = None          # step count at the current phase's start, None until its input is sent
        self.traces   = [[] for _ in phases]
        self.reached  = [False for _ in phases]
        self.finished = False

    def phase(self):
        return self.phases[self.index]

    def input_arguments(self):
        phase = self.phase()
        arguments = {"node_id": self.node_id, "move": [0.0, 0.0]}
        if phase.move is not None:
            arguments["move"] = [float(phase.move[0]), float(phase.move[1])]
            arguments["facing_yaw"] = yaw_of_move(phase.move)
        if phase.jump:
            arguments["jump"] = True
        return arguments

    def observe(self, state):
        """Records the state in the current phase; True when the run moved on to a phase that needs its input sent."""
        if self.started is None:
            self.started = state["step_count"]
        phase = self.phase()
        self.traces[self.index].append(state)
        steps = state["step_count"] - self.started
        if (phase.done is not None) and phase.done(state, self):
            self.reached[self.index] = True
        elif steps < phase.max_steps:
            return False
        elif phase.done is not None:
            print(f"  {self.station['name']}: phase '{phase.label}' not done in {phase.max_steps} steps; last state "
                  f"{[round(v, 3) for v in state['position']]} {state['ground_state']}", flush=True)
            self.finished = True
            return False
        else:
            self.reached[self.index] = True
        self.index += 1
        self.started = None
        if self.index >= len(self.phases):
            self.finished = True
            return False
        return True


def walk_until_goal(station, goal, move, label):
    target = progress(goal, move, station["start"])
    distance = abs(target)
    return Phase(label, move=move, max_steps=int(2.0 * distance / 4.0 * FIXED_STEP_HZ) + STEP_SLACK,
                 done=lambda s, run: progress(s["position"], move, station["start"]) >= target)


def station_phases(station):
    move    = station["move"]
    outcome = station["outcome"]
    # At rest: grounded and not moving at all (the landing step still moves down).
    settle  = Phase("settle", done=lambda s, run: s["grounded"] and (math.hypot(*s["velocity"]) < 1e-3), max_steps=STEP_SLACK)
    if outcome == "arrive":
        return [settle, walk_until_goal(station, station["goal"], move, "walk")]
    if outcome == "arrive_and_return":
        back = [-move[0], -move[1]]
        goal_progress = progress(station["goal"], back, station["return_goal"])
        return_phase = Phase("return", move=back, max_steps=int(2.0 * abs(goal_progress) / 4.0 * FIXED_STEP_HZ) + STEP_SLACK,
                             done=lambda s, run: progress(s["position"], back, station["goal"]) >= abs(goal_progress))
        return [settle, walk_until_goal(station, station["goal"], move, "walk"), return_phase]
    if outcome in ("blocked", "push_moves", "push_holds"):
        return [settle, Phase("walk", move=move, max_steps=station["walk_steps"])]
    if outcome == "slide_down":
        return [Phase("slide", max_steps=station["walk_steps"],
                      done=lambda s, run: (len(run.traces[0]) > 1) and (s["ground_state"] == "on_ground") and (s["horizontal_speed"] < 1e-3))]
    if outcome == "fall":
        return [settle, Phase("walk", move=move, max_steps=4 * int(FIXED_STEP_HZ),
                              done=lambda s, run: s["grounded"] and (s["position"][2] <= station["goal"][2]))]
    if outcome in ("wall_slide", "around"):
        return [settle, Phase("walk", move=move, max_steps=6 * int(FIXED_STEP_HZ), done=lambda s, run: s["position"][2] <= station["goal"][2])]
    if outcome == "slot":
        return [settle,
                walk_until_goal(station, station["goal"], move, "walk"),
                Phase("brake", done=lambda s, run: s["horizontal_speed"] < 1e-3, max_steps=STEP_SLACK),
                Phase("jump", jump=True, done=lambda s, run: not s["grounded"], max_steps=60),
                Phase("land", done=lambda s, run: s["grounded"], max_steps=2 * int(FIXED_STEP_HZ))]
    raise RuntimeError(f"unknown outcome {outcome}")


def wait_navigation_job(editor, job_id):
    deadline = time.monotonic() + 600.0
    while time.monotonic() < deadline:
        status = editor.call("get_save_status", {"job_id": job_id})
        if status.get("state") in ("done", "failed"):
            return status
        editor.wait_frames()
    raise RuntimeError("navigation_build did not finish")


def ground_matches(state, expected, ids, chunk_ids):
    if expected is None:
        return True
    if expected == "terrain":
        return state["ground_node_id"] in chunk_ids
    return state["ground_node_id"] == ids.get(expected)


def check_navigation(editor, scene, level, controller_arrived):
    """R4: per station, the navigation mesh's path from start to goal against the controller's outcome."""
    disagreements = []
    for station in level.stations:
        expectation = station.get("nav")
        if expectation is None:
            continue
        name = station["name"]
        reply = editor.call("navigation_find_path", {"scene_name": scene, "start": station["start"], "end": station["goal"]})
        complete = bool(reply.get("found")) and bool(reply.get("complete"))
        straight = math.dist(station["start"], station["goal"])
        detail = f"found {reply.get('found')}, complete {reply.get('complete')}, length {reply.get('length')}, reason {reply.get('reason')}"
        if expectation == "path":
            ok = complete
        elif expectation == "detour":
            ok = complete and (reply.get("length", 0.0) > straight + 0.5)
            detail += f", straight {straight:.2f} m"
        else:
            ok = not complete
        start_reachable = editor.call("navigation_find_point", {"scene_name": scene, "position": station["start"]}).get("reachable", False)
        goal_reachable  = editor.call("navigation_find_point", {"scene_name": scene, "position": station["goal"]}).get("reachable", False)
        if expectation in ("path", "detour"):
            reach_ok = start_reachable and goal_reachable
        else:
            reach_ok = not (start_reachable and goal_reachable)
        check(f"stations: {name}: the navigation mesh {'joins' if expectation != 'no_path' else 'does not join'} start and goal ({expectation})",
              ok and reach_ok, f"{detail}; reachable start {start_reachable}, goal {goal_reachable}")
        arrived = controller_arrived.get(name)
        if arrived is None:
            continue
        nav_walks = complete
        if arrived != nav_walks:
            note = station.get("nav_note")
            line = f"{name}: controller {'arrives' if arrived else 'is stopped'}, navigation {'joins' if nav_walks else 'does not join'} start and goal"
            if note is not None:
                print(f"  navigation and controller differ by design: {line} ({note})", flush=True)
            else:
                disagreements.append(line)
    check("stations: the navigation mesh and the controller agree at every station but the documented ones", disagreements == [],
          "; ".join(disagreements))


def evaluate_station(run, level, ids, chunk_ids, settings, boxes_before, boxes_after):
    """The checks of one station's outcome; returns whether the controller arrived (None for no walk)."""
    station = run.station
    name    = station["name"]
    outcome = station["outcome"]
    traces  = run.traces
    walk_speed = settings["walk_speed"]
    radius     = settings["radius"]
    label   = f"stations: {name}"
    every   = [state for trace in traces for state in trace]
    last    = every[-1] if every else None

    def max_airborne(trace):
        return max((state["steps_since_grounded"] or 0) if state["steps_since_grounded"] is not None else 10**9 for state in trace) if trace else None

    # Every outcome but the slide starts with a settle; one that never settled has nothing to judge.
    if (outcome != "slide_down") and not traces[1]:
        check(f"{label}: settles and walks", False, f"settle reached {run.reached[0]}")
        return None

    if outcome in ("arrive", "arrive_and_return"):
        walk = traces[1]
        check(f"{label}: arrives at the goal ({station['expect']})", run.reached[1],
              f"last {[round(v, 3) for v in walk[-1]['position']] if walk else None}")
        if run.reached[1]:
            at_goal = walk[-1]
            check(f"{label}: at the goal it stands on {station['ground']}, grounded",
                  at_goal["grounded"] and ground_matches(at_goal, station["ground"], ids, chunk_ids)
                  and abs(at_goal["position"][1] - station["goal"][1]) < 0.05,
                  f"ground {at_goal['ground_node_id']} ({station['ground']} {ids.get(station['ground'], 'chunks')}), y {at_goal['position'][1]:.3f}")
            check(f"{label}: walks straight (its x stays at the start's)", all(abs(s["position"][0] - station["start"][0]) < 0.02 for s in walk),
                  f"x {min(s['position'][0] for s in walk):.3f} .. {max(s['position'][0] for s in walk):.3f}")
        if "descent_z" in station:
            low_z, high_z = station["descent_z"]
            descent = [s for s in walk if low_z <= s["position"][2] <= high_z]
            airborne = max_airborne(descent)
            check(f"{label}: grounded at every step (z {low_z:.2f} .. {high_z:.2f})", (len(descent) > 0) and (airborne == 0),
                  f"{len(descent)} steps, most steps since grounded {airborne}")
        if "min_height" in station:
            low = min(s["position"][1] for s in walk)
            check(f"{label}: passes the lowest point", low <= station["min_height"] + 0.05, f"lowest y {low:.3f}, bottom {station['min_height']:.3f}")
        if "max_height_reached" in station:
            high = max(s["position"][1] for s in walk)
            check(f"{label}: passes the crest", high >= station["max_height_reached"] - 0.05, f"highest y {high:.3f}, crest {station['max_height_reached']:.3f}")
        if "via" in station:
            via = station["via"]
            over = [s for trace in traces[1:] for s in trace if (via["z"][0] <= s["position"][2] <= via["z"][1]) and s["grounded"]]
            on_via = [s for s in over if s["ground_node_id"] == ids.get(via["node"])]
            check(f"{label}: grounded between z {via['z'][0]:.2f} and {via['z'][1]:.2f}, it stands on {via['node']}",
                  (len(over) > 0) and (len(on_via) == len(over)),
                  f"{len(on_via)} of {len(over)} steps there on {via['node']} ({ids.get(via['node'])}); others "
                  f"{sorted({s['ground_node_id'] for s in over if s not in on_via}, key=str)}")
        if outcome == "arrive_and_return":
            back = traces[2]
            check(f"{label}: walks back down to the start", run.reached[2], f"last {[round(v, 3) for v in back[-1]['position']] if back else None}")
            airborne = max_airborne(back)
            check(f"{label}: grounded at every step walking down", airborne == 0, f"most steps since grounded {airborne}")
        return run.reached[1]

    if outcome == "blocked":
        walk = traces[1]
        check(f"{label}: walks into the obstacle for its steps", run.reached[1] and len(walk) >= station["walk_steps"], f"{len(walk)} steps")
        if not walk:
            return None
        high = max(s["position"][1] for s in walk)
        far  = min(s["position"][2] for s in walk)
        ok = high <= station["max_height"]
        if "limit_z" in station:
            ok = ok and (far > station["limit_z"])
        check(f"{label}: is stopped ({station['expect']})", ok and (walk[-1]["horizontal_speed"] < 0.05),
              f"highest y {high:.3f} (limit {station['max_height']:.3f}), least z {far:.3f} (limit {station.get('limit_z')}), "
              f"final speed {walk[-1]['horizontal_speed']:.3f}")
        check(f"{label}: stays grounded on {station['ground']}", walk[-1]["grounded"] and ground_matches(walk[-1], station["ground"], ids, chunk_ids),
              f"{walk[-1]['ground_state']}, ground {walk[-1]['ground_node_id']}")
        return False

    if outcome == "slide_down":
        slide = traces[0]
        steep = [s for s in slide if s["ground_state"] == "on_steep_ground"]
        check(f"{label}: is on steep ground and slides down to the foot ({station['expect']})",
              run.reached[0] and (len(steep) > 0) and (last["position"][1] < 0.05) and ground_matches(last, "terrain", ids, chunk_ids)
              and (last["ground_state"] == "on_ground"),
              f"{len(steep)} steep steps, final y {last['position'][1]:.3f} z {last['position'][2]:.3f}, {last['ground_state']}")
        check(f"{label}: ends at the foot of the ramp", abs(last["position"][2] - station["goal"][2]) < 0.5,
              f"z {last['position'][2]:.3f}, foot {station['goal'][2]:.3f}")
        return None

    if outcome == "fall":
        walk = traces[1]
        airborne = max_airborne(walk)
        # Rolling over the edge, floor sticking lowers it first; the fall is the airborne part, from where it leaves.
        in_air = [s for s in walk if not s["grounded"]]
        drop = (in_air[0]["position"][1] - last["position"][1]) if in_air else 0.0
        # The round bottom rolls over the edge before it leaves: the fall is the cliff less at most a radius.
        check(f"{label}: it falls from the cliff's top", (station["fall_height"] - radius) <= drop <= station["fall_height"],
              f"fell {drop:.3f} m of the {station['fall_height']:.2f} m cliff")
        expected_steps = math.sqrt(2.0 * drop / 9.81) * FIXED_STEP_HZ
        fastest = -min((s["velocity"][1] for s in in_air), default=0.0)
        expected_speed = math.sqrt(2.0 * 9.81 * drop)
        check(f"{label}: walks off the edge and falls for the fall time", (airborne is not None) and (abs(airborne - expected_steps) <= 0.1 * expected_steps),
              f"airborne {airborne} steps, free fall from {drop:.3f} m {expected_steps:.0f}")
        check(f"{label}: falls at g (fastest descent sqrt(2 g h))", abs(fastest - expected_speed) <= 0.05 * expected_speed,
              f"fastest {fastest:.3f} m/s, expected {expected_speed:.3f}")
        check(f"{label}: lands grounded on the low ground at the goal", run.reached[1] and (abs(last["position"][1]) < 0.05)
              and ground_matches(last, "terrain", ids, chunk_ids), f"{[round(v, 3) for v in last['position']]}, {last['ground_state']}")
        return run.reached[1]

    if outcome == "wall_slide":
        walk = traces[1]
        rest_x = station["wall_x"] + radius
        touching = [s for s in walk if s["position"][0] <= rest_x + 0.03]
        least_x = min(s["position"][0] for s in walk)
        check(f"{label}: is stopped by the wall", least_x >= rest_x - 0.01, f"least x {least_x:.4f}, wall face + radius {rest_x:.4f}")
        tail = touching[-60:]
        along = walk_speed * abs(station["move"][1]) / math.hypot(*station["move"])
        mean_vz = (sum(-s["velocity"][2] for s in tail) / len(tail)) if tail else 0.0
        check(f"{label}: slides along the wall at the walk speed's component along it", (len(touching) >= 60) and abs(mean_vz - along) <= 0.02 * along,
              f"{len(touching)} steps at the wall, along-wall speed {mean_vz:.4f}, expected {along:.4f}")
        check(f"{label}: reaches the goal along the wall", run.reached[1], f"{[round(v, 3) for v in last['position']]}")
        return run.reached[1]

    if outcome == "around":
        walk = traces[1]
        aside = max(abs(s["position"][0] - station["start"][0]) for s in walk) if walk else 0.0
        high  = max(s["position"][1] for s in walk) if walk else 0.0
        check(f"{label}: is turned aside by the obstacle ({station['expect']})", aside >= station["deflection"],
              f"most {aside:.3f} m aside of its walk line")
        check(f"{label}: walks around it on the floor, not over it", high <= station["max_height"], f"highest y {high:.3f}")
        check(f"{label}: reaches the goal's line behind it, grounded on {station['ground']}",
              run.reached[1] and last["grounded"] and ground_matches(last, station["ground"], ids, chunk_ids),
              f"{[round(v, 3) for v in last['position']]}, ground {last['ground_node_id']}")
        return run.reached[1]

    if outcome in ("push_moves", "push_holds"):
        walk = traces[1]
        box = station["box"]
        before = boxes_before[box]
        after  = boxes_after[box]
        moved  = before[2] - after[2]
        drift  = math.hypot(after[0] - before[0], after[2] - before[2])
        if outcome == "push_moves":
            check(f"{label}: the push moves the box along -Z", moved >= 0.5, f"box moved {moved:.3f} m")
            check(f"{label}: the character follows the box", (walk[0]["position"][2] - walk[-1]["position"][2]) >= 0.5,
                  f"z {walk[0]['position'][2]:.3f} -> {walk[-1]['position'][2]:.3f}")
            return True
        far = min(s["position"][2] for s in walk)
        check(f"{label}: the box does not move", drift < 0.02, f"box moved {drift:.4f} m")
        check(f"{label}: the character is stopped at the box", far > station["limit_z"], f"least z {far:.3f}, box face {station['limit_z']:.3f}")
        return False

    if outcome == "slot":
        rest = traces[0][-1] if traces[0] else None
        check(f"{label}: comes to rest in the slot, grounded", run.reached[0],
              f"{rest['ground_state'] if rest else None}, y {rest['position'][1] if rest else None}")
        if rest is not None:
            check(f"{label}: at rest it is on the ground (supported by the two edges)", rest["ground_state"] == "on_ground",
                  f"{rest['ground_state']}, y {rest['position'][1]:.3f}")
        walk = traces[1]
        check(f"{label}: walks along the slot to the goal", run.reached[1],
              f"last {[round(v, 3) for v in walk[-1]['position']] if walk else None}, speed {walk[-1]['horizontal_speed'] if walk else None}")
        if run.reached[3]:
            apex = max(s["position"][1] for s in traces[3] + traces[4])
            check(f"{label}: a jump leaves the slot", (apex - traces[2][-1]["position"][1]) >= 0.9 * settings["jump_height"],
                  f"rose {apex - traces[2][-1]['position'][1]:.3f} m")
        else:
            check(f"{label}: a jump leaves the slot", False, "did not leave the ground")
        return run.reached[1]
    raise RuntimeError(f"unknown outcome {outcome}")


def print_trace(run):
    for index, trace in enumerate(run.traces):
        for s in trace:
            p, v = s["position"], s["velocity"]
            print(f"  trace {run.station['name']} {run.phases[index].label} {s['step_count']}: p {p[0]:.4f} {p[1]:.4f} {p[2]:.4f} "
                  f"v {v[0]:.3f} {v[1]:.3f} {v[2]:.3f} {s['ground_state']} grounded {s['grounded']} since {s['steps_since_grounded']} "
                  f"ground {s['ground_node_id']}", flush=True)


def run_stations(editor, level_path, trace_names=()):
    import creation_27_character_test_level as asset

    scene = editor.load(level_path)
    navigation = editor.scene_settings(scene)["export_settings"]["navigation"]
    level = asset.make_level(navigation)
    job = editor.call("navigation_build", {"scene_name": scene})
    status = wait_navigation_job(editor, job["job_id"])
    editor.wait_idle()
    check("stations: the navigation mesh builds", status.get("state") == "done", f"{status.get('state')} {status.get('error', '')}")

    nodes = editor.call("get_scene_nodes", {"scene_name": scene})["nodes"]
    # By name; a content library item (a material) may share a piece's name, so a Mesh node wins.
    ids = {}
    for node in nodes:
        if (node["name"] not in ids) or (node.get("type") == "Mesh"):
            ids[node["name"]] = node["id"]
    chunk_ids = {chunk["id"] for chunk in editor.call("terrain_get", {"scene_name": scene})["chunks"]}
    expected_names = [piece["name"] for piece in level.pieces] + ["Stairs", "Navigation Seed", "Player", "Bot 1", "Bot 2", "Bot 3"] \
        + [box["name"] for box in level.boxes] + [pickup["name"] for pickup in level.markers["pickups"]]
    missing = [name for name in expected_names if name not in ids]
    check("stations: the level holds every piece, marker and box of the station tables", missing == [], f"missing {missing}")

    # Every station has its own character, created at its start.
    runs = []
    settings = None
    for station in level.stations:
        yaw = yaw_of_move(station["move"]) if station["move"] is not None else 0.0
        created = editor.call("character_create", {"scene_name": scene, "name": station["name"], "position": station["start"], "yaw": yaw})
        settings = created["settings"]
        runs.append(Station_run(station, created["node_id"], station_phases(station)))
    editor.wait_idle()
    check("stations: the characters take the level's navigation agent values",
          near(settings["radius"], level.agent.radius, 1e-6) and near(settings["height"], level.agent.height, 1e-6)
          and near(settings["max_slope"], level.agent.max_slope, 1e-4) and near(settings["max_climb"], level.agent.max_climb, 1e-6), f"{settings}")

    def box_positions():
        return {box["name"]: node_world_translation(editor, scene, ids[box["name"]]) for box in level.boxes}

    # One fixed step per editor frame (manual time), so every step of every character is read.
    editor.call("advance_time", {"mode": "manual"})
    started = play(editor, scene)
    check("stations: game_play plays every character", started["playing_count"] == started["character_count"], f"{started}")
    boxes_before = box_positions()
    pending_inputs = [run for run in runs]
    deadline = time.monotonic() + 1800.0
    while any(not run.finished for run in runs):
        if time.monotonic() > deadline:
            raise RuntimeError("stations did not finish")
        calls = [{"tool": "character_set_input", "arguments": run.input_arguments()} for run in pending_inputs if not run.finished]
        calls.append({"tool": "advance_time", "arguments": {"seconds": STEP_SECONDS}})
        active = [run for run in runs if not run.finished]
        calls += [{"tool": "get_character_state", "arguments": {"node_id": run.node_id}} for run in active]
        reply = editor.call("batch", {"calls": calls})
        results = reply["results"][-len(active):]
        pending_inputs = []
        for run, result in zip(active, results):
            if run.observe(result["result"]):
                pending_inputs.append(run)
    boxes_after = box_positions()

    # The node follows the controller (one frame, no step between the readings).
    mismatched = []
    for run in runs:
        state, node_world = state_and_node(editor, scene, run.node_id)
        if not near3(node_world["translation"], state["position"], 1e-4):
            mismatched.append(f"{run.station['name']}: node {node_world['translation']}, state {state['position']}")
    check("stations: every character's node stands at its controller's position", mismatched == [], "; ".join(mismatched[:3]))

    for run in runs:
        if run.station["name"] in trace_names:
            print_trace(run)
    arrived = {}
    for run in runs:
        arrived[run.station["name"]] = evaluate_station(run, level, ids, chunk_ids, settings, boxes_before, boxes_after)
    check_navigation(editor, scene, level, {name: value for name, value in arrived.items() if value is not None})

    stop(editor, scene)
    editor.call("advance_time", {"mode": "wall_clock"})
    editor.close(scene)
    return scene


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--editor", default=None)
    parser.add_argument("--only-basic", action="store_true", help="run only the basic group")
    parser.add_argument("--only-stations", action="store_true", help="run only the stations group")
    parser.add_argument("--level", default="res/editor/assets/character_test_level/character_test_level.glb",
                        help="the test level the stations group opens")
    parser.add_argument("--trace", action="append", default=[], help="print every step of the named station (repeatable)")
    parser.add_argument("--keep", action="store_true", help="keep the work directory")
    args = parser.parse_args()
    run_all = not (args.only_basic or args.only_stations)
    editor_path = args.editor
    if editor_path is None:
        editor_path = next((path for path in DEFAULT_EDITORS if os.path.isfile(os.path.join(pav.REPO_ROOT, path))), DEFAULT_EDITORS[0])

    work = os.path.realpath(tempfile.mkdtemp(prefix="character_verify_"))
    print(f"work directory {work}", flush=True)
    editor = None
    try:
        editor = Editor(editor_path)
        if run_all or args.only_basic:
            log_start = len(pav.read_log())
            scene = run_basic(editor, work)
            # The refused save is logged by the save service and by the MCP save job; the refused export once.
            warnings = group_warnings(log_start, scene, ("Save", "Save", "glTF export")) if scene else ["the group did not finish"]
            check("basic: the group logs no warning or error", warnings == [], "; ".join(warnings[:3])[:400])
        if run_all or args.only_stations:
            log_start = len(pav.read_log())
            scene = run_stations(editor, os.path.join(pav.REPO_ROOT, args.level), args.trace)
            warnings = group_warnings(log_start, scene, ()) if scene else ["the group did not finish"]
            check("stations: the group logs no warning or error", warnings == [], "; ".join(warnings[:3])[:400])
    finally:
        if editor is not None:
            editor.stop()
        if not args.keep:
            shutil.rmtree(work, ignore_errors=True)

    failed = [label for label, ok in pav.RESULTS if not ok]
    print(f"{len(pav.RESULTS) - len(failed)} / {len(pav.RESULTS)} checks passed", flush=True)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
