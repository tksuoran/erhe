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

- bots: doc/editor/character_controller.md "Verification" - on the test level, bots with character_set_goal: one per navigable
  station type arrives within its arrival radius (grounded where the stations group requires it), a goal on another
  island reports no_path and the bot stands, the ledge in the unclimbable band ends stuck within the derived stuck time;
  then two bots in a player-less play: a goal change and a navigation mesh rebuild mid-path each plan once again; then
  the player and a bot play at once with their two drivers.

- game: doc/editor/game.md "Verification" - a round of the collection game on the test level: the bots stand while
  a bot-driven player walks to every pickup (a bot placed in a pickup does not collect it), every pickup counts once
  and the round is won, the bots' goals follow the player once per arrival radius, the stop gives back the pickups,
  the round state and every node bit-exactly; a second round starts clean, the bots chase the standing player, and a
  touch sends it back to its start.
- play: doc/editor/game.md "Verification" - with the simulation setting off and a second scene open, plays the test
  level with a player character (game_play player_node_id) driven by real input events (key_press, mouse_drag,
  inject_input_events over the viewport, through erhe::commands to Player_driver) and a scripted pusher; checks the
  input focus (clicks, Delete, undo and redo do not act), the follow camera and its boom, camera-relative walking,
  jumps (held, repeated), the stop's exact restore of bodies, characters and camera, a body deleted during play and
  brought back by an undo, and the setting left as it was; it ends with request_exit while a player plays (exit code
  0, no error logged), so it runs last.

Usage: python3 scripts/character_verify.py [--editor <binary>] [--only-basic] [--only-stations] [--only-bots] [--only-game] [--only-play]
       [--level <glb>] [--trace <station>] [--keep]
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
import editor_build  # noqa: E402
import prepared_asset_verify as pav  # noqa: E402
from prepared_asset_verify import Editor, check  # noqa: E402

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
    expected = [f"{action} of '{scene}' refused: the scene is playing; stop or revert the play first"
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


# --- bots ----------------------------------------------------------------------------------------------------------

BOT_REST_SPEED  = 1.0e-3   # m/s: at rest
BOT_HOLD_STEPS  = 300      # steps a stopped bot is watched for
# A box placed across a bot's route during play, then the navigation mesh rebuilt (x, z center; x, z size).
REBUILD_BOX     = {"center": [-26.0, -21.0], "size": [1.0, 4.0], "height": 1.0}


def horizontal_distance(a, b):
    return math.hypot(a[0] - b[0], a[2] - b[2])


def float32_ulp(value):
    """The spacing of float32 values at |value|."""
    magnitude = max(abs(value), 1.0e-30)
    return 2.0 ** (math.floor(math.log2(magnitude)) - 23)


def same_float32(a, b):
    """The reported float32 values a are the values b rounded to float32."""
    return all(abs(x - y) <= 0.5 * float32_ulp(y) for x, y in zip(a, b))


def speed_rounding(states):
    """The rounding bound of an achieved speed over a walk: a position difference over one fixed step, whose two
    positions round to half an ulp each and whose sum rounds to another, so at most two ulps of the largest coordinate."""
    largest = max(abs(v) for s in states for v in s["position"])
    return 2.0 * float32_ulp(largest) * FIXED_STEP_HZ


def bot_speed(settings, speed_scale):
    return settings["walk_speed"] * min(max(speed_scale, 0.0), settings["max_speed_scale"])


def stuck_time_of(settings, speed_scale):
    """The stuck time doc/editor/character_controller.md "Bots" derives from the character's settings."""
    speed = bot_speed(settings, speed_scale)
    return (2.0 * speed / settings["ground_acceleration"]) + (settings["radius"] / (speed * math.cos(math.radians(settings["max_slope"]))))


class Bot_leg:
    """One goal of a bot and the outcome it expects: arrive, no_path or stuck."""

    def __init__(self, label, goal, expect, failure=None, grounded=False, grounded_z=None, via=None, detour=False, plans=1):
        self.label      = label
        self.goal       = [float(v) for v in goal]
        self.expect     = expect
        self.failure    = failure
        self.grounded   = grounded     # grounded at every step of the walk
        self.grounded_z = grounded_z   # grounded at every step within this z range
        self.via        = via          # {node, z}: the node it stands on within that z range
        self.detour     = detour       # the path turns around an obstacle
        self.plans      = plans        # the plans the leg makes: one per goal set and per navigation change
        self.max_steps  = None         # set by Bot_run


class Bot_run:
    """A bot that settles, then walks its legs in turn; every step's state is recorded per leg, and every state in
    `states`."""

    def __init__(self, name, node_id, legs, start, settings, speed_scale):
        self.name     = name
        self.node_id  = node_id
        self.legs     = legs
        self.index    = 0
        self.phase    = "settle"   # settle, walk, rest, hold, done
        self.pending  = False      # the current leg's goal is still to be sent
        self.started  = None       # step count at the phase's start
        self.walks    = [[] for _ in legs]
        self.holds    = [[] for _ in legs]
        self.ended    = [None for _ in legs]  # the state the walk ended in
        self.plans_before = [0 for _ in legs] # the plan count before the leg's goal
        self.states   = []
        self.failed   = None
        # A timeout, not an outcome: twice the straight walk time from the previous point, plus the slack.
        speed = bot_speed(settings, speed_scale)
        previous = start
        for leg in legs:
            leg.max_steps = int(2.0 * math.dist(previous, leg.goal) / speed * FIXED_STEP_HZ) + STEP_SLACK
            previous = leg.goal

    @property
    def finished(self):
        return self.phase == "done"

    def leg(self):
        return self.legs[self.index]

    def goal_call(self):
        return {"tool": "character_set_goal", "arguments": {"node_id": self.node_id, "goal": self.leg().goal}}

    def next_leg(self, state):
        self.index += 1
        if self.index >= len(self.legs):
            self.phase = "done"
            return
        self.plans_before[self.index] = state["bot"]["plan_count"] if state["bot"] is not None else 0
        self.phase   = "walk"
        self.pending = True
        self.started = None

    def observe(self, state):
        self.states.append(state)
        if self.started is None:
            self.started = state["step_count"]
        steps = state["step_count"] - self.started
        if self.phase == "settle":
            if state["grounded"] and (math.hypot(*state["velocity"]) < BOT_REST_SPEED):
                self.index = -1
                self.next_leg(state)
            elif steps > STEP_SLACK:
                self.failed = f"did not settle: {state['ground_state']}"
                self.phase  = "done"
            return
        leg = self.leg()
        if self.phase == "walk":
            self.walks[self.index].append(state)
            bot = state["bot"]
            if (bot is not None) and (not bot["plan_pending"]) and (bot["state"] != "following") and (bot["goal"] is not None) \
                    and same_float32(bot["goal"], leg.goal):
                self.ended[self.index] = state
                self.phase   = "rest" if bot["state"] == "arrived" else "hold"
                self.started = state["step_count"]
            elif steps > leg.max_steps:
                self.failed = f"{leg.label}: still {bot['state'] if bot else None} after {leg.max_steps} steps at {[round(v, 3) for v in state['position']]}"
                self.phase  = "done"
            return
        self.holds[self.index].append(state)
        if self.phase == "rest":
            if (state["horizontal_speed"] < BOT_REST_SPEED) or (steps > STEP_SLACK):
                self.next_leg(state)
        elif self.phase == "hold" and steps >= BOT_HOLD_STEPS:
            self.next_leg(state)


def step_bots(editor, runs, label, before_step=None, deadline_seconds=1800.0):
    """One fixed step per editor frame (manual time) until every run is done; every run's state read each step.
    A batch's reads come before its own step. before_step(states), when given, returns extra calls for the next batch."""
    deadline = time.monotonic() + deadline_seconds
    extra = []
    while any(not run.finished for run in runs):
        if time.monotonic() > deadline:
            raise RuntimeError(f"{label} did not finish")
        calls = list(extra)
        for run in runs:
            if (not run.finished) and run.pending:
                calls.append(run.goal_call())
                run.pending = False
        calls.append({"tool": "advance_time", "arguments": {"seconds": STEP_SECONDS}})
        active = [run for run in runs if not run.finished]
        calls += [{"tool": "get_character_state", "arguments": {"node_id": run.node_id}} for run in active]
        reply = editor.call("batch", {"calls": calls})
        errors = [result for result in reply["results"][:len(calls) - len(active)] if "error" in result]
        if errors:
            raise RuntimeError(f"{label}: {errors[:2]}")
        states = {}
        for run, result in zip(active, reply["results"][-len(active):]):
            run.observe(result["result"])
            states[run.name] = result["result"]
        extra = before_step(states) if before_step is not None else []


def segment_hits_rectangle(a, b, rect_min, rect_max):
    """Seen from above: does the segment a - b ([x, y, z]) cross the rectangle [x, z] rect_min .. rect_max."""
    for i in range(65):
        t = i / 64.0
        x = a[0] + ((b[0] - a[0]) * t)
        z = a[2] + ((b[2] - a[2]) * t)
        if (rect_min[0] <= x <= rect_max[0]) and (rect_min[1] <= z <= rect_max[1]):
            return True
    return False


def evaluate_bot_run(run, ids, foot_height):
    label = f"bots: {run.name}"
    if run.failed is not None:
        check(f"{label}: walks its legs", False, run.failed)
    for index, leg in enumerate(run.legs):
        walk  = run.walks[index]
        hold  = run.holds[index]
        ended = run.ended[index]
        leg_label = f"{label}: {leg.label}"
        if ended is None:
            check(f"{leg_label}: ends {leg.expect}", False, f"{len(walk)} steps, did not end")
            continue
        bot = ended["bot"]
        settings = ended["settings"]
        last = hold[-1] if hold else ended
        plans = last["bot"]["plan_count"] - run.plans_before[index]
        check(f"{leg_label}: plans {leg.plans} time{'s' if leg.plans != 1 else ''} (once per goal set and navigation change)", plans == leg.plans,
              f"{plans} plans")
        if leg.expect == "arrive":
            rest = last
            distance = horizontal_distance(rest["position"], leg.goal)
            # The feet rest on the surface within the characters' contact distance.
            check(f"{leg_label}: arrives and rests within the arrival radius of the goal",
                  (bot["state"] == "arrived") and (distance <= bot["arrival_radius"]) and (abs(rest["position"][1] - leg.goal[1]) <= foot_height)
                  and rest["grounded"] and (rest["horizontal_speed"] < BOT_REST_SPEED) and (rest["bot"]["state"] == "arrived"),
                  f"{bot['state']} {bot['failure']}, rest {[round(v, 3) for v in rest['position']]} {distance:.3f} m from the goal "
                  f"(radius {bot['arrival_radius']:.2f}), y {rest['position'][1] - leg.goal[1]:+.3f}, speed {rest['horizontal_speed']:.4f}")
            following = [s for s in walk if (s["bot"] is not None) and (s["bot"]["state"] == "following")]
            if leg.grounded:
                airborne = [s["step_count"] for s in following if not s["grounded"]]
                check(f"{leg_label}: grounded at every step", (len(following) > 0) and (airborne == []),
                      f"{len(following)} steps, airborne at {airborne[:5]}")
            if leg.grounded_z is not None:
                low_z, high_z = leg.grounded_z
                inside = [s for s in following if low_z <= s["position"][2] <= high_z]
                airborne = [s["step_count"] for s in inside if not s["grounded"]]
                check(f"{leg_label}: grounded at every step (z {low_z:.2f} .. {high_z:.2f})", (len(inside) > 0) and (airborne == []),
                      f"{len(inside)} steps, airborne at {airborne[:5]}")
            if leg.via is not None:
                via = leg.via
                over = [s for s in following if (via["z"][0] <= s["position"][2] <= via["z"][1]) and s["grounded"]]
                on_via = [s for s in over if s["ground_node_id"] == ids.get(via["node"])]
                check(f"{leg_label}: grounded between z {via['z'][0]:.2f} and {via['z'][1]:.2f}, it stands on {via['node']}",
                      (len(over) > 0) and (len(on_via) == len(over)), f"{len(on_via)} of {len(over)} steps")
            if leg.detour and following:
                first = following[0]["bot"]
                straight = math.dist(first["corners"][0], first["corners"][-1])
                check(f"{leg_label}: its path turns around the obstacle (a corner between start and goal, longer than the straight line)",
                      (first["corner_count"] > 2) and (first["path_length"] > straight),
                      f"{first['corner_count']} corners, path {first['path_length']:.2f} m, straight {straight:.2f} m")
        elif leg.expect == "no_path":
            drift = max((horizontal_distance(s["position"], ended["position"]) for s in hold), default=0.0)
            check(f"{leg_label}: reports no path ({leg.failure}) and does not move",
                  (bot["state"] == "no_path") and (bot["failure"] == leg.failure) and (len(hold) >= BOT_HOLD_STEPS) and (drift == 0.0)
                  and all(s["bot"]["state"] == "no_path" for s in hold),
                  f"{bot['state']} {bot['failure']}, moved {drift:.6f} m over {len(hold)} steps")
        elif leg.expect == "stuck":
            stuck_time = stuck_time_of(settings, bot["speed_scale"])
            check(f"{leg_label}: the stuck time is the one derived from the settings",
                  (bot["stuck_time"] is not None) and (abs(bot["stuck_time"] - stuck_time) <= float32_ulp(stuck_time)),
                  f"{bot['stuck_time']} s, derived {stuck_time:.7f} s")
            # Stopped: the first step its horizontal speed falls under 5 % of its speed after it walked at over half of it.
            speed = bot_speed(settings, bot["speed_scale"])
            walking = False
            blocked = None
            for s in walk:
                if s["horizontal_speed"] > 0.5 * speed:
                    walking = True
                elif walking and (s["horizontal_speed"] < 0.05 * speed):
                    blocked = s["step_count"]
                    break
            # The stuck time and the two steps of its rounding.
            stuck_steps = math.ceil(stuck_time * FIXED_STEP_HZ) + 2
            delay = (ended["step_count"] - blocked) if blocked is not None else None
            check(f"{leg_label}: reports stuck within the stuck time of being stopped",
                  (bot["state"] == "stuck") and (delay is not None) and (0 <= delay <= stuck_steps),
                  f"{bot['state']}, stopped at step {blocked}, stuck at {ended['step_count']} ({delay} steps, at most {stuck_steps})")
            # Braking to rest takes speed / ground_braking; then it stands still.
            rest_steps = math.ceil(speed / settings["ground_braking"] * FIXED_STEP_HZ)
            tail = hold[rest_steps:]
            drift = max((math.dist(s["position"], tail[0]["position"]) for s in tail), default=1.0)
            check(f"{leg_label}: then stands without pushing or planning again",
                  (len(tail) >= BOT_HOLD_STEPS - rest_steps) and (drift == 0.0) and all(s["bot"]["state"] == "stuck" for s in hold)
                  and (hold[-1]["bot"]["stuck_count"] == 1),
                  f"moved {drift:.6f} m over {len(tail)} steps, stuck reports {hold[-1]['bot']['stuck_count'] if hold else None}")


def check_bot_speed(run, label):
    """The fastest horizontal speed of the run's first walk is the bot's speed: the controller's target speed."""
    walk = run.walks[0]
    if not walk:
        check(label, False, "no walk")
        return
    settings = walk[0]["settings"]
    expected = bot_speed(settings, walk[-1]["bot"]["speed_scale"])
    fastest = max(s["horizontal_speed"] for s in walk)
    tolerance = speed_rounding(walk)
    check(label, abs(fastest - expected) <= tolerance, f"fastest {fastest:.6f} m/s, expected {expected:.6f} within {tolerance:.6f}")


def replay_as_scripted(editor, scene, run, start, yaw):
    """The bot's input at every recorded step given to a scripted character from the same start: the same controller
    gives the same trajectory."""
    by_step = {s["step_count"]: s for s in run.states}
    last_step = max(by_step)
    twin = editor.call("character_create", {"scene_name": scene, "name": f"{run.name} twin", "position": start, "yaw": yaw, "kind": "player"})["node_id"]
    editor.wait_idle()
    started = play(editor, scene)
    differing = []
    compared = 0
    for step in range(1, last_step + 2):
        calls = []
        if step <= last_step:
            recorded = by_step[step]["input"]
            arguments = {"node_id": twin, "move": recorded["move"], "speed_scale": recorded["speed_scale"]}
            if recorded["facing_yaw"] is not None:
                arguments["facing_yaw"] = recorded["facing_yaw"]
            calls.append({"tool": "character_set_input", "arguments": arguments})
            calls.append({"tool": "advance_time", "arguments": {"seconds": STEP_SECONDS}})
        calls.append({"tool": "get_character_state", "arguments": {"node_id": twin}})
        state = editor.call("batch", {"calls": calls})["results"][-1]["result"]
        bot_state = by_step.get(state["step_count"])
        if bot_state is None:
            continue
        compared += 1
        if (state["position"] != bot_state["position"]) or (state["yaw"] != bot_state["yaw"]):
            differing.append(f"step {state['step_count']}: twin {state['position']}, bot {bot_state['position']}")
    stop(editor, scene)
    check(f"bots: a scripted character given the {run.name} bot's input at every step walks the bot's trajectory exactly (one controller, two drivers)",
          started["playing"] and (compared >= last_step) and (differing == []),
          f"{compared} steps compared, {len(differing)} differ: {differing[:2]}")


def run_bots(editor, level_path):
    import creation_27_character_test_level as asset

    scene = editor.load(level_path)
    navigation = editor.scene_settings(scene)["export_settings"]["navigation"]
    level = asset.make_level(navigation)
    job = editor.call("navigation_build", {"scene_name": scene})
    status = wait_navigation_job(editor, job["job_id"])
    editor.wait_idle()
    check("bots: the navigation mesh builds", status.get("state") == "done", f"{status.get('state')} {status.get('error', '')}")
    ids = {}
    for node in editor.call("get_scene_nodes", {"scene_name": scene})["nodes"]:
        if (node["name"] not in ids) or (node.get("type") == "Mesh"):
            ids[node["name"]] = node["id"]
    foot_height = asset.FOOT_HEIGHT

    # --- routes: one bot per navigable station type, the unreachable goal and the unclimbable ledge, all at once ---
    routes = []
    for name in ("ramp_half", "ramp_under", "stairs"):
        station = level.station(name)
        down_z = sorted([station["goal"][2], station["return_goal"][2]])
        routes.append((name, station, {}, [
            Bot_leg("up", station["goal"], "arrive", via=station.get("via")),
            Bot_leg("back down", station["return_goal"], "arrive", grounded=True, grounded_z=down_z)]))
    for name in ("bowl", "ridge"):
        station = level.station(name)
        routes.append((name, station, {}, [Bot_leg("across", station["goal"], "arrive", grounded_z=station["descent_z"])]))
    station = level.station("bridge")
    routes.append(("bridge", station, {}, [Bot_leg("over the bridge", station["goal"], "arrive", via=station["via"])]))
    station = level.station("door_wide")
    # Half speed: the bot's behaviour value scales its walk.
    routes.append(("door_wide", station, {"bot_speed_scale": 0.5}, [Bot_leg("through the doorway", station["goal"], "arrive")]))
    station = level.station("ledge_climb")
    routes.append(("ledge_climb", station, {}, [Bot_leg("up the ledge", station["goal"], "arrive")]))
    station = level.station("rock")
    routes.append(("rock", station, {}, [Bot_leg("around the rock", station["goal"], "arrive", detour=True)]))
    # From the island back west to the stairs platform: the path runs along the terrain lanes' feet and turns at the
    # foot corner of the 50 degree ramp, which the navigation mesh leaves no margin against (steep ground).
    island = {"start": [level.moat_x, 0.01, -19.0], "move": [-1.0, 0.0]}
    routes.append(("island_west", island, {}, [Bot_leg("from the island west past the 50 degree ramp's foot corner", level.station("stairs")["goal"], "arrive")]))
    station = level.station("door_narrow")
    routes.append(("door_narrow", station, {}, [Bot_leg("behind the narrow doorway", station["goal"], "no_path", failure="different_islands")]))

    # The ledge in (max_climb, max_climb + a cell]: ledge_over when the navigation mesh joins it; otherwise the case is
    # made: a bot whose own climb is under the ledge_low block the navigation mesh joins.
    over = level.station("ledge_over")
    over_path = editor.call("navigation_find_path", {"scene_name": scene, "start": over["start"], "end": over["goal"]})
    if bool(over_path.get("found")) and bool(over_path.get("complete")):
        print(f"  the navigation mesh joins ledge_over ({level.ledge_over:.2f} m): its bot walks into it", flush=True)
        routes.append(("ledge_over", over, {}, [Bot_leg("onto the ledge over the climb", over["goal"], "stuck")]))
    else:
        low = level.station("ledge_low")
        climb = level.ledge_low - asset.LENGTH_MARGIN
        print(f"  the navigation mesh does not join ledge_over ({over_path.get('reason')}): a bot with max_climb {climb:.2f} at ledge_low "
              f"({level.ledge_low:.2f} m, joined)", flush=True)
        routes.append(("ledge_low_unclimbable", low, {"settings": {"max_climb": climb}},
                       [Bot_leg("onto a ledge over its climb", low["goal"], "stuck")]))

    runs = []
    for name, station, extra, legs in routes:
        arguments = {"scene_name": scene, "name": f"Bot {name}", "position": station["start"], "yaw": yaw_of_move(station["move"]), "kind": "bot"}
        arguments.update(extra)
        created = editor.call("character_create", arguments)
        runs.append(Bot_run(name, created["node_id"], legs, station["start"], created["settings"], created["bot"]["speed_scale"]))
    editor.wait_idle()
    refusal = editor.refusal("character_set_goal", {"node_id": runs[0].node_id, "goal": [0.0, 0.0, 0.0]})
    check("bots: character_set_goal is refused before play", (refusal is not None) and ("not playing" in refusal), f"{refusal}")

    editor.call("advance_time", {"mode": "manual"})
    started = play(editor, scene)
    check("bots: game_play plays every character, without a player",
          (started["playing_count"] == started["character_count"]) and (started["player_node_id"] is None), f"{started}")
    player_id = ids.get(level.markers["player"]["name"])
    refusal = editor.refusal("character_set_goal", {"node_id": player_id, "goal": [0.0, 0.0, 0.0]})
    check("bots: character_set_goal is refused for a character that is not a bot", (refusal is not None) and ("not a bot" in refusal), f"{refusal}")
    step_bots(editor, runs, "bots routes")
    for run in runs:
        evaluate_bot_run(run, ids, foot_height)
    check_bot_speed(next(run for run in runs if run.name == "door_wide"), "bots: a bot walks at its bot speed scale (0.5) times the walk speed")
    stop(editor, scene)

    # --- one controller, two drivers: the rock bot's walk replayed by a scripted character from the same start ---
    rock = next(run for run in runs if run.name == "rock")
    rock_station = level.station("rock")
    editor.call("delete_nodes", {"scene_name": scene, "ids": [rock.node_id]})
    editor.wait_idle()
    replay_as_scripted(editor, scene, rock, rock_station["start"], yaw_of_move(rock_station["move"]))

    # --- replan: two bots and no player; a goal change and a navigation mesh rebuild mid-path ---
    goal_start, goal_a, goal_b = [-6.0, 0.01, -27.0], [-34.0, 0.0, -27.0], [-12.0, 0.0, -29.0]
    rebuild_start, rebuild_goal = [-6.0, 0.01, -21.0], [-34.0, 0.0, -21.0]
    goal_created    = editor.call("character_create", {"scene_name": scene, "name": "Goal Bot", "position": goal_start, "yaw": -0.5 * math.pi, "kind": "bot"})
    rebuild_created = editor.call("character_create", {"scene_name": scene, "name": "Rebuild Bot", "position": rebuild_start, "yaw": -0.5 * math.pi, "kind": "bot"})
    goal_bot, rebuild_bot = goal_created["node_id"], rebuild_created["node_id"]
    editor.wait_idle()
    # The goal change plans once more, and the rebuild once more for each bot that follows then.
    goal_run    = Bot_run("goal change", goal_bot, [Bot_leg("to goal A, then B", goal_a, "arrive", plans=3)], goal_start,
                          goal_created["settings"], goal_created["bot"]["speed_scale"])
    rebuild_run = Bot_run("navigation rebuild", rebuild_bot, [Bot_leg("across the rebuilt mesh", rebuild_goal, "arrive", plans=2)], rebuild_start,
                          rebuild_created["settings"], rebuild_created["bot"]["speed_scale"])
    started = play(editor, scene)
    check("bots: a second play without a player plays both bots", started["player_node_id"] is None, f"{started}")
    replan = {"goal_sent": None, "goal_plans": None, "goal_checked": False, "rebuilt": None, "rebuild_checked": False, "both_following": False}

    def before_step(states):
        goal_state    = states.get("goal change")
        rebuild_state = states.get("navigation rebuild")
        if (goal_state is not None) and (rebuild_state is not None) and goal_state["bot"] and rebuild_state["bot"] \
                and (goal_state["bot"]["state"] == "following") and (rebuild_state["bot"]["state"] == "following"):
            replan["both_following"] = True
        if (goal_state is not None) and (goal_state["bot"] is not None) and (goal_state["bot"]["state"] == "following"):
            bot = goal_state["bot"]
            if (replan["goal_sent"] is None) and (bot["remaining_length"] < 0.5 * bot["path_length"]):
                replan["goal_sent"]  = goal_state["step_count"]
                replan["goal_plans"] = bot["plan_count"]
                goal_run.legs[0].goal = goal_b
                return [{"tool": "character_set_goal", "arguments": {"node_id": goal_bot, "goal": goal_b}}]
            # A batch's reads come before its own step: the plan shows once a read finds it no longer pending.
            if (replan["goal_sent"] is not None) and (not replan["goal_checked"]) and (goal_state["step_count"] > replan["goal_sent"]) \
                    and (not bot["plan_pending"]):
                replan["goal_checked"] = True
                # The plan ran at the start of the step this read follows, from the position the previous read gave; on
                # open floor the start snapped onto the mesh lies straight below it.
                planned_from = goal_run.states[-2]["position"]
                check("bots: a goal change mid-path plans once again, to the new goal from where the bot is",
                      (bot["plan_count"] == replan["goal_plans"] + 1) and (horizontal_distance(bot["corners"][-1], goal_b) == 0.0)
                      and (horizontal_distance(bot["corners"][0], planned_from) == 0.0),
                      f"plans {replan['goal_plans']} -> {bot['plan_count']}, path {bot['corners'][0]} .. {bot['corners'][-1]}, planned from {planned_from}")
        if replan["goal_checked"] and (replan["rebuilt"] is None) and (rebuild_state is not None) and (rebuild_state["bot"] is not None) \
                and (rebuild_state["bot"]["state"] == "following"):
            # No step runs while the box goes in and the mesh rebuilds (manual time).
            plans = {"goal change": goal_state["bot"]["plan_count"], "navigation rebuild": rebuild_state["bot"]["plan_count"]}
            old_corners = rebuild_state["bot"]["corners"]
            cx, cz = REBUILD_BOX["center"]
            sx, sz = REBUILD_BOX["size"]
            editor.call("create_shape", {"scene_name": scene, "shape": "box", "size": [sx, REBUILD_BOX["height"], sz],
                                         "position": [cx, 0.5 * REBUILD_BOX["height"], cz], "motion_mode": "static", "name": "Rebuild Box"})
            editor.wait_idle()
            rebuild_job = editor.call("navigation_build", {"scene_name": scene})
            rebuild_status = wait_navigation_job(editor, rebuild_job["job_id"])
            pending = {name: character_state(editor, node_id)["bot"]["plan_pending"] for name, node_id in (("goal change", goal_bot), ("navigation rebuild", rebuild_bot))}
            check("bots: the navigation mesh rebuilds during play, and both following bots are told to plan again",
                  (rebuild_status.get("state") == "done") and all(pending.values()), f"{rebuild_status.get('state')} {rebuild_status.get('error', '')}, pending {pending}")
            replan["rebuilt"] = {"step": rebuild_state["step_count"], "plans": plans, "old_corners": old_corners}
            return []
        if (replan["rebuilt"] is not None) and (not replan["rebuild_checked"]) and (rebuild_state is not None) \
                and (rebuild_state["step_count"] > replan["rebuilt"]["step"]) and (not rebuild_state["bot"]["plan_pending"]):
            replan["rebuild_checked"] = True
            bot = rebuild_state["bot"]
            box_min = [REBUILD_BOX["center"][0] - 0.5 * REBUILD_BOX["size"][0], REBUILD_BOX["center"][1] - 0.5 * REBUILD_BOX["size"][1]]
            box_max = [REBUILD_BOX["center"][0] + 0.5 * REBUILD_BOX["size"][0], REBUILD_BOX["center"][1] + 0.5 * REBUILD_BOX["size"][1]]
            corners = bot["corners"]
            old_hit = any(segment_hits_rectangle(a, b, box_min, box_max) for a, b in zip(replan["rebuilt"]["old_corners"], replan["rebuilt"]["old_corners"][1:]))
            new_hit = any(segment_hits_rectangle(a, b, box_min, box_max) for a, b in zip(corners, corners[1:]))
            check("bots: after the rebuild the bot plans once again, around the new box its old path crossed",
                  (bot["plan_count"] == replan["rebuilt"]["plans"]["navigation rebuild"] + 1) and old_hit and (not new_hit) and (bot["state"] == "following"),
                  f"plans {replan['rebuilt']['plans']['navigation rebuild']} -> {bot['plan_count']}, old path crosses the box {old_hit}, "
                  f"new {new_hit}, {len(corners)} corners")
        return []

    step_bots(editor, [goal_run, rebuild_run], "bots replan", before_step)
    check("bots: the two bots follow their paths at the same time in the player-less play", replan["both_following"], "")
    check("bots: the goal change was made mid-path", replan["goal_checked"], f"{replan['goal_sent']}")
    check("bots: the rebuild was made mid-path", replan["rebuild_checked"], f"{replan['rebuilt']}")
    for run in (goal_run, rebuild_run):
        evaluate_bot_run(run, ids, foot_height)
    check_bot_speed(goal_run, "bots: a bot walks at the walk speed on flat ground (the controller's target speed)")
    stop(editor, scene)

    # --- the player and a bot in one play ---
    # Without the round's rules, which would give the bots the player as their goal.
    started = editor.call("game_play", {"scene_name": scene, "player_node_id": player_id, "round": False})
    editor.call("character_set_goal", {"node_id": goal_bot, "goal": goal_a})
    editor.call("advance_time", {"seconds": 60 * STEP_SECONDS})
    editor.wait_frames(2)
    player = character_state(editor, player_id)
    bot    = character_state(editor, goal_bot)
    check("bots: the player and a bot play at once, driven by the player's driver and the bot driver",
          started["playing"] and player["playing"] and bot["playing"] and (player["driver"] == "player") and (bot["driver"] == "bot")
          and (bot["bot"] is not None) and (bot["bot"]["state"] == "following") and (player["bot"] is None),
          f"player {player['driver']}, bot {bot['driver']} {bot['bot']['state'] if bot['bot'] else None}")
    refusal = editor.refusal("character_set_input", {"node_id": goal_bot, "move": [0.0, -1.0]})
    check("bots: character_set_input is refused for a bot with a goal", (refusal is not None) and ("scripted driver" in refusal), f"{refusal}")
    stop(editor, scene)
    editor.call("advance_time", {"mode": "wall_clock"})
    editor.close(scene)
    return scene


# --- game ----------------------------------------------------------------------------------------------------------

GAME_STEPS_PER_FRAME = 4         # the deterministic clock's 1/60 s frame at the 240 Hz fixed step
GAME_REST_SPEED      = 1.0e-3


def item_visible(editor, item_id):
    """The node's effective visibility and whether it holds a local value."""
    for entry in editor.call("get_item_properties", {"item_id": item_id})["properties"]:
        if entry["name"] in ("visible", "Item_base.visible"):
            return entry["value"] == "true", entry.get("local_value")
    raise RuntimeError(f"item {item_id} lists no visible property")


def coordinate_slack(*points):
    """Float32 rounding of a distance between the given points: 8 float32 ulps of their largest coordinate."""
    return 8.0 * float32_ulp(max(abs(c) for point in points for c in point))


def game_frame(editor, scene, player_id, extra=None):
    """One editor frame of GAME_STEPS_PER_FRAME fixed steps; returns the round and the player's state read after
    the previous frame's steps (a batch's reads come before its own step)."""
    calls = list(extra or [])
    calls.append({"tool": "advance_time", "arguments": {"seconds": GAME_STEPS_PER_FRAME * STEP_SECONDS}})
    calls.append({"tool": "get_game_state", "arguments": {"scene_name": scene}})
    calls.append({"tool": "get_character_state", "arguments": {"node_id": player_id}})
    reply = editor.call("batch", {"calls": calls})
    errors = [result for result in reply["results"] if "error" in result]
    if errors:
        raise RuntimeError(f"game frame: {errors[:2]}")
    return reply["results"][-2]["result"]["round"], reply["results"][-1]["result"]


def retarget_threshold(bot):
    """The goal shift a bot's goal follows the player beyond (Game::should_retarget(), c_retarget_remaining_fraction)."""
    return max(bot["arrival_radius"], RETARGET_REMAINING_FRACTION * bot["remaining_length"])


RETARGET_REMAINING_FRACTION = 0.25


def run_game(editor, level_path):
    import creation_27_character_test_level as asset

    scene = editor.load(level_path)
    navigation = editor.scene_settings(scene)["export_settings"]["navigation"]
    level = asset.make_level(navigation)
    job = editor.call("navigation_build", {"scene_name": scene})
    status = wait_navigation_job(editor, job["job_id"])
    editor.wait_idle()
    check("game: the navigation mesh builds", status.get("state") == "done", f"{status.get('state')} {status.get('error', '')}")
    ids = {}
    for node in editor.call("get_scene_nodes", {"scene_name": scene})["nodes"]:
        if node["name"] not in ids:
            ids[node["name"]] = node["id"]
    player_id = ids[level.markers["player"]["name"]]
    bot_ids   = [ids[bot["name"]] for bot in level.markers["bots"]]
    pickups   = level.markers["pickups"]
    pickup_ids = [ids[pickup["name"]] for pickup in pickups]

    idle = editor.call("get_game_state", {"scene_name": scene})
    listed = {entry["name"]: entry for entry in idle["round"]["pickups"]}
    check("game: the level's pickups are Pickup items, out of any round before play",
          (idle["round"]["state"] == "none") and (sorted(listed) == sorted(p["name"] for p in pickups))
          and all((not entry["in_round"]) and (not entry["collected"]) for entry in listed.values()),
          f"{idle['round']['state']}, {sorted(listed)}")

    # Round one: the bots stand (bot speed scale 0) and keep the player as their goal; the player walks its goals.
    for bot_id in bot_ids:
        editor.call("set_item_property", {"item_id": bot_id, "property": "Character.bot_speed_scale", "value": 0.0})
    editor.wait_idle()
    tracked = [player_id] + bot_ids + pickup_ids
    before_calls = [{"tool": "get_node_details", "arguments": {"scene_name": scene, "node_id": node_id}} for node_id in tracked]
    before = {node_id: result["result"]["world_transform"] for node_id, result in zip(tracked, editor.call("batch", {"calls": before_calls})["results"])}
    visible_before = {node_id: item_visible(editor, node_id) for node_id in pickup_ids}

    editor.call("advance_time", {"mode": "manual"})
    started = editor.call("game_play", {"scene_name": scene, "player_node_id": player_id, "player_driver": "bot"})
    game = started["round"]
    start = before[player_id]["translation"]
    check("game: a play with a player starts a round of every pickup, from the player's start",
          (game["state"] == "playing") and (game["pickup_count"] == len(pickups)) and (game["pickups_left"] == len(pickups))
          and (game["score"] == 0) and (game["caught_count"] == 0) and (game["player_driver"] == "bot")
          and all(entry["in_round"] for entry in game["pickups"]) and (game["start_position"] == start),
          f"{ {k: game[k] for k in ('state', 'pickup_count', 'pickups_left', 'score', 'start_position')} }")
    check("game: at the round's start every bot has the player as its goal",
          all((bot["driver"] == "bot") and (bot["goal"] == start) for bot in game["bots"]),
          f"{[(bot['name'], bot['goal']) for bot in game['bots']]}")
    camera = started["camera"]
    check("game: the follow camera's boom passes through the player's own body (full length at the start)",
          (camera is not None) and (not camera["shortened"]) and (camera["boom_length"] == camera["full_boom_length"]), f"{camera}")

    # A bot inside a pickup: that pickup's sensor reports the bot's body, and the pickup stays.
    first = pickups[0]
    bot_one = bot_ids[0]
    radius = level.agent.radius
    editor.call("set_node_transform", {"scene_name": scene, "node_id": bot_one, "space": "world", "translation": first["ground"]})
    for _ in range(4):
        game, player = game_frame(editor, scene, player_id)
    bot_state = character_state(editor, bot_one)
    entry = next(e for e in game["pickups"] if e["name"] == first["name"])
    reach = asset.PICKUP_RADIUS + radius
    check("game: a bot in a pickup is reported by the pickup's sensor and does not collect it",
          (entry["other_enter_count"] == 1) and (entry["player_enter_count"] == 0) and (not entry["collected"])
          and (game["pickups_left"] == len(pickups)) and (horizontal_distance(bot_state["position"], first["position"]) < reach),
          f"{entry}, bot at {bot_state['position']}, sensor reach {reach}")
    editor.call("set_node_transform", {"scene_name": scene, "node_id": bot_one, "space": "world", "translation": before[bot_one]["translation"]})
    # The bot plans again from where the teleport put it; the count below starts after that.
    for _ in range(2):
        game, player = game_frame(editor, scene, player_id)

    # The player walks to each pickup in turn - from the island to the stairs along the terrain lanes' feet, past the
    # 50 degree ramp's foot corner. Each read checks every bot's goal against the player: within the bot's retarget
    # threshold of it, and a changed goal is the player's position, set for a shift beyond the threshold.
    walked = 0.0
    previous = None
    goal_far = []
    bad_changes = []
    first_goals  = {bot["node_id"]: bot["goal"] for bot in game["bots"]}
    goal_changes = {bot["node_id"]: 0 for bot in game["bots"]}
    last_bots    = {bot["node_id"]: bot for bot in game["bots"]}
    max_threshold = {bot["node_id"]: 0.0 for bot in game["bots"]}
    max_step = 0.0
    scores = []
    frames_walked = 0
    for pickup in pickups:
        game, player = game_frame(editor, scene, player_id, [{"tool": "character_set_goal", "arguments": {"node_id": player_id, "goal": pickup["ground"]}}])
        frames = 0
        while True:
            game, player = game_frame(editor, scene, player_id)
            frames += 1
            if previous is not None:
                step = math.dist(previous, player["position"])
                walked += step
                max_step = max(max_step, step)
            previous = player["position"]
            for bot in (game["bots"] if game["state"] == "playing" else []):
                node_id = bot["node_id"]
                last = last_bots[node_id]
                slack = coordinate_slack(player["position"], bot["goal"] or player["position"])
                if bot["goal"] != last["goal"]:
                    goal_changes[node_id] += 1
                    shift = math.dist(last["goal"], player["position"])
                    if (bot["goal"] != player["position"]) or (shift + slack <= retarget_threshold(last)):
                        bad_changes.append((pickup["name"], bot["name"], last["goal"], bot["goal"], player["position"], retarget_threshold(last)))
                if (not bot["plan_pending"]) and (math.dist(bot["goal"], player["position"]) > retarget_threshold(bot) + slack):
                    goal_far.append((pickup["name"], bot["name"], bot["goal"], player["position"], retarget_threshold(bot)))
                max_threshold[node_id] = max(max_threshold[node_id], retarget_threshold(bot))
                last_bots[node_id] = bot
            bot_report = player["bot"]
            if (bot_report is not None) and (not bot_report["plan_pending"]) and (bot_report["state"] != "following"):
                break
            if frames > 3600:
                break
        frames_walked += frames
        for _ in range(2):
            game, player = game_frame(editor, scene, player_id)
        entry = next(e for e in game["pickups"] if e["name"] == pickup["name"])
        scores.append((pickup["name"], player["bot"]["state"] if player["bot"] else None, entry["collected"], game["score"], game["pickups_left"], game["state"]))
        check(f"game: the player walks to {pickup['name']} and collects it",
              (player["bot"] is not None) and (player["bot"]["state"] == "arrived") and entry["collected"]
              and (entry["player_enter_count"] >= 1) and (game["score"] + game["pickups_left"] == len(pickups)) and (game["caught_count"] == 0),
              f"{scores[-1]}, at {[round(v, 3) for v in player['position']]}")
        if game["state"] != "playing":
            break
    check("game: collecting every pickup wins the round, each pickup counted once",
          (game["state"] == "won") and (game["score"] == len(pickups)) and (game["pickups_left"] == 0)
          and [score for _, _, _, score, _, _ in scores] == list(range(1, len(pickups) + 1)), f"{scores}")
    check("game: while the round plays every bot's goal is within its retarget threshold of the player", goal_far == [], f"{goal_far[:3]}")
    check("game: a bot's goal changes only to the player's position, for a shift beyond its retarget threshold", bad_changes == [], f"{bad_changes[:3]}")
    # Each change moves a goal by at most the largest threshold plus a frame's walk, and needs a shift over the arrival
    # radius: the counts lie between the two bounds these give.
    seconds = frames_walked * GAME_STEPS_PER_FRAME / FIXED_STEP_HZ
    bounds = {}
    for node_id, count in goal_changes.items():
        final_goal = last_bots[node_id]["goal"]
        lower = math.floor((math.dist(first_goals[node_id], previous) - max_threshold[node_id]) / (max_threshold[node_id] + max_step))
        upper = int(walked / radius) + 1
        bounds[node_id] = (lower, count, upper)
    check("game: the bots' goals follow the player as often as its walk and the threshold require, no more",
          all(lower <= count <= upper for lower, count, upper in bounds.values()),
          f"walked {walked:.2f} m in {seconds:.1f} s, (lower, changes, upper) per bot {bounds}, "
          f"{[round(count / seconds, 2) for count in goal_changes.values()]} goal changes per second")
    check("game: after the win the bots stand idle", all(bot["state"] == "idle" for bot in game["bots"]), f"{[(b['name'], b['state']) for b in game['bots']]}")
    hidden = {node_id: item_visible(editor, node_id) for node_id in pickup_ids}
    check("game: the collected pickups are hidden", all(not visible for visible, _ in hidden.values()), f"{hidden}")

    # A collected pickup deleted during the round leaves it with its visibility from before the round, so the undo
    # after the stop brings it back visible.
    deleted_id = pickup_ids[0]
    editor.call("delete_nodes", {"scene_name": scene, "ids": [deleted_id]})
    for _ in range(2):
        game, player = game_frame(editor, scene, player_id)
    check("game: a collected pickup deleted during the round leaves it, its score kept",
          (pickups[0]["name"] not in [entry["name"] for entry in game["pickups"]]) and (game["score"] == len(pickups)) and (game["state"] == "won"),
          f"{[entry['name'] for entry in game['pickups']]}, score {game['score']}")
    present = [node_id for node_id in tracked if node_id != deleted_id]

    # The stop, read in the same frame: the round, the pickups and every node as before play.
    calls = [{"tool": "game_stop", "arguments": {"scene_name": scene}}] + [call for node_id, call in zip(tracked, before_calls) if node_id != deleted_id]
    results = editor.call("batch", {"calls": calls})["results"]
    stopped = results[0]["result"]
    after = {node_id: result["result"]["world_transform"] for node_id, result in zip(present, results[1:])}
    editor.call("undo")
    editor.wait_idle()
    restored = editor.call("get_game_state", {"scene_name": scene})["round"]["pickups"]
    after[deleted_id] = editor.call("get_node_details", {"scene_name": scene, "node_id": deleted_id})["world_transform"]
    check("game: the undo of the delete brings the pickup back as a Pickup item",
          pickups[0]["name"] in [entry["name"] for entry in restored], f"{[entry['name'] for entry in restored]}")
    visible_after = {node_id: item_visible(editor, node_id) for node_id in pickup_ids}
    check("game: the stop ends the round and takes the pickups out of it",
          (stopped["round"]["state"] == "none") and (stopped["round"]["score"] == 0) and (stopped["round"]["pickups_left"] == 0)
          and all((not entry["in_round"]) and (not entry["collected"]) for entry in stopped["round"]["pickups"]), f"{stopped['round']['state']}")
    check("game: the stop gives every pickup its visibility from before the round", visible_after == visible_before, f"{visible_before} -> {visible_after}")
    moved = [node_id for node_id in tracked if after[node_id] != before[node_id]]
    check("game: the stop restores the player, the bots and the pickups bit-exactly", moved == [],
          f"{[(node_id, before[node_id]['translation'], after[node_id]['translation']) for node_id in moved][:3]}")

    # Round two: the bots chase (their speed back to the default); the player walks away from the start and stands.
    for bot_id in bot_ids:
        editor.call("set_item_property", {"item_id": bot_id, "property": "Character.bot_speed_scale", "value": None})
    editor.wait_idle()
    started = editor.call("game_play", {"scene_name": scene, "player_node_id": player_id, "player_driver": "bot"})
    game = started["round"]
    check("game: a second round after the stop starts clean",
          (game["state"] == "playing") and (game["score"] == 0) and (game["pickups_left"] == len(pickups)) and (game["caught_count"] == 0)
          and all(entry["in_round"] and (not entry["collected"]) and (entry["player_enter_count"] == 0) and (entry["other_enter_count"] == 0) for entry in game["pickups"])
          and all(item_visible(editor, node_id) == visible_before[node_id] for node_id in pickup_ids), f"{game['state']}, {game['score']}")
    # A pickup deactivated during the round leaves it: one fewer to collect.
    deactivated_id = pickup_ids[1]
    editor.call("set_item_property", {"item_id": deactivated_id, "property": "active", "value": False})
    editor.wait_idle()
    away = [start[0], start[1], start[2] + 4.0]
    game, player = game_frame(editor, scene, player_id, [{"tool": "character_set_goal", "arguments": {"node_id": player_id, "goal": away}}])
    entry = next(e for e in game["pickups"] if e["node_id"] == deactivated_id)
    check("game: a pickup deactivated during the round leaves it",
          (not entry["in_round"]) and (game["pickup_count"] == len(pickups) - 1) and (game["pickups_left"] == len(pickups) - 1),
          f"{entry}, count {game['pickup_count']}, left {game['pickups_left']}")
    teleports_before = player["teleport_count"]
    caught = None
    cleared = False
    away_position = None
    for _ in range(2400):
        extra = []
        if (not cleared) and (player["bot"] is not None) and (player["bot"]["state"] == "arrived"):
            extra = [{"tool": "character_set_goal", "arguments": {"node_id": player_id, "clear": True}}]
            cleared = True
            away_position = player["position"]
        game, player = game_frame(editor, scene, player_id, extra)
        if game["caught_count"] > 0:
            caught = (game, player)
            break
    check("game: the player walked away from the start before the bots came", cleared, f"{player['position']}")
    if caught is not None:
        game, player = caught
        check("game: a bot's touch sends the player back to its start exactly; the round goes on",
              (game["caught_count"] == 1) and (game["state"] == "playing") and (player["teleport_count"] == teleports_before + 1)
              and (player["position"] == start) and (away_position is not None) and (math.dist(away_position, start) > 3.0),
              f"caught {game['caught_count']}, teleports {teleports_before} -> {player['teleport_count']}, at {player['position']}, start {start}")
        game, player = game_frame(editor, scene, player_id)
        game, player = game_frame(editor, scene, player_id)
        check("game: the bots take the player's start as their goal after the touch",
              all(bot["goal"] == player["position"] for bot in game["bots"]), f"{[(bot['name'], bot['goal']) for bot in game['bots']]}")
    else:
        check("game: a bot's touch sends the player back to its start exactly; the round goes on", False, f"no touch, player at {player['position']}")

    # The player deleted during the round ends it: no round, the bots stand.
    editor.call("delete_nodes", {"scene_name": scene, "ids": [player_id]})
    editor.wait_idle()
    for _ in range(2):
        round_state = editor.call("get_game_state", {"scene_name": scene})["round"]
        editor.call("advance_time", {"seconds": GAME_STEPS_PER_FRAME * STEP_SECONDS})
    round_state = editor.call("get_game_state", {"scene_name": scene})["round"]
    check("game: the player deleted during the round ends it, and the bots stand",
          (round_state["state"] == "none") and all(bot["state"] == "idle" for bot in round_state["bots"]),
          f"{round_state['state']}, {[(bot['name'], bot['state']) for bot in round_state['bots']]}")

    calls = [{"tool": "game_stop", "arguments": {"scene_name": scene}}] + [call for node_id, call in zip(tracked, before_calls) if node_id != player_id]
    results = editor.call("batch", {"calls": calls})["results"]
    present = [node_id for node_id in tracked if node_id != player_id]
    after = {node_id: result["result"]["world_transform"] for node_id, result in zip(present, results[1:])}
    editor.call("undo")
    editor.wait_idle()
    after[player_id] = editor.call("get_node_details", {"scene_name": scene, "node_id": player_id})["world_transform"]
    editor.call("set_item_property", {"item_id": deactivated_id, "property": "active", "value": True})
    editor.wait_idle()
    moved = [node_id for node_id in tracked if after[node_id] != before[node_id]]
    check("game: the second stop, and the undo of the player's delete, restore every node bit-exactly",
          (results[0]["result"]["round"]["state"] == "none") and (moved == []),
          f"{[(node_id, before[node_id]['translation'], after[node_id]['translation']) for node_id in moved][:3]}")
    editor.call("advance_time", {"mode": "wall_clock"})
    editor.close(scene)
    return scene


# --- play ----------------------------------------------------------------------------------------------------------

# The follow camera's values (Follow_camera_settings, doc/editor/game.md "Follow camera").
BOOM_LENGTH            = 4.0
PROBE_RADIUS           = 0.2
PIVOT_HEIGHT_FRACTION  = 0.9
LOOK_RADIANS_PER_PIXEL = 0.005
# Float rounding of world coordinates near |x| = 40 (a few float ulps), not a cast tolerance.
FLOAT_SLACK            = 1.0e-5
PLAY_JUMP_HEIGHT       = 1.0      # the Character_settings default
PLAY_YAW               = -0.5 * math.pi  # faces +X, so the camera behind the player looks at it from the Slide Wall's side


def direction_of_yaw(yaw):
    """[x, z] of the yaw's direction on the ground plane (0 faces -Z, counterclockwise seen from above)."""
    return [-math.sin(yaw), -math.cos(yaw)]


def angle_between(a, b):
    """Degrees between two [x, z] directions."""
    dot = (a[0] * b[0]) + (a[1] * b[1])
    return math.degrees(math.acos(max(-1.0, min(1.0, dot / (math.hypot(*a) * math.hypot(*b))))))


def shown_windows(editor):
    """The shown, non-child ImGui windows of the desktop host with their rectangles."""
    return [window for window in editor.call("get_imgui_windows", {})["windows"]
            if window["active"] and (not window["hidden"]) and (not window["collapsed"]) and (not window["child"])
            and (window["width"] >= 8.0) and (window["height"] >= 8.0)]


def viewport_point(editor, viewport):
    """A point of the viewport's rectangle that no other shown window covers (a floating window over the viewport
    takes the pointer), the center first; windows that hold the whole viewport (its own window, the dock space) do not
    cover it. None without one."""
    vx0, vy0 = viewport["x"], viewport["y"]
    vx1, vy1 = vx0 + viewport["width"], vy0 + viewport["height"]
    covering = []
    for window in shown_windows(editor):
        x0, y0 = window["x"], window["y"]
        x1, y1 = x0 + window["width"], y0 + window["height"]
        if (x0 <= vx0) and (y0 <= vy0) and (x1 >= vx1) and (y1 >= vy1):
            continue
        covering.append((x0, y0, x1, y1))
    fractions = [0.5] + [0.1 * i for i in range(1, 10) if i != 5]
    for fy in fractions:
        for fx in fractions:
            x = vx0 + (fx * viewport["width"])
            y = vy0 + (fy * viewport["height"])
            if not any((x0 <= x <= x1) and (y0 <= y <= y1) for x0, y0, x1, y1 in covering):
                return [x, y]
    return None


def outside_point(editor, viewport):
    """The center of the largest shown, non-child ImGui window that lies within the OS window and does not overlap the
    viewport's rectangle: a place the pointer can leave the viewport to whatever the window set is. None without one."""
    host = next((h for h in editor.call("get_imgui_hosts", {})["hosts"] if h["default"]), None)
    if host is None:
        return None
    vx0, vy0 = viewport["x"], viewport["y"]
    vx1, vy1 = vx0 + viewport["width"], vy0 + viewport["height"]
    best = None
    for window in shown_windows(editor):
        x0, y0, w, h = window["x"], window["y"], window["width"], window["height"]
        if (x0 < 0.0) or (y0 < 0.0) or (x0 + w > host["width"]) or (y0 + h > host["height"]):
            continue
        if (x0 < vx1) and (vx0 < x0 + w) and (y0 < vy1) and (vy0 < y0 + h):
            continue
        if (best is None) or (w * h > best[2] * best[3]):
            best = (x0, y0, w, h, window["name"])
    if best is None:
        return None
    return [best[0] + (0.5 * best[2]), best[1] + (0.5 * best[3]), best[4]]


def run_play(editor, level_path, work):
    import creation_27_character_test_level as asset
    from mcp_viewport_isolation import isolate_viewport

    # Every scene's simulation setting off: the playing scene steps anyway, another open scene does not (ruling G7).
    other_scene = create_scene(editor)
    editor.call("toggle_physics", {"enabled": False})
    other = editor.call("create_shape", {"scene_name": other_scene, "shape": "box", "size": [0.5, 0.5, 0.5], "position": [0.0, 5.0, 0.0],
                                         "motion_mode": "dynamic", "name": "Idle Box"})
    editor.wait_idle()
    other_id = other.get("node_id", other.get("id"))
    if other_id is None:
        other_id = node_id_by_name(editor, other_scene, "Idle Box")

    scene = editor.load(level_path)
    setting_before = editor.call("get_game_state", {"scene_name": scene})["simulation_setting"]
    editor.call("toggle_physics", {"scene_name": scene, "enabled": False})
    navigation = editor.scene_settings(scene)["export_settings"]["navigation"]
    level = asset.make_level(navigation)
    wall_face_x = level.slide_wall_x + (0.5 * asset.WALL_THICKNESS)
    ids = {}
    for node in editor.call("get_scene_nodes", {"scene_name": scene})["nodes"]:
        if (node["name"] not in ids) or (node.get("type") == "Mesh"):
            ids[node["name"]] = node["id"]
    light, heavy = level.boxes
    box_ids = [ids[light["name"]], ids[heavy["name"]]]
    # A plain marker node: deleting and restoring a selected body logs a warning of its own (Scene_root's physics
    # disabled nodes), which is not this group's subject.
    marker_name = level.markers["pickups"][0]["name"]
    marker_id = ids[marker_name]

    viewport = isolate_viewport(lambda tool, arguments: editor.call(tool, arguments), scene_name=scene)
    # The pointer's place over the viewport: no floating window of the window set may cover it.
    center = viewport_point(editor, viewport)
    if center is None:
        check("play: a point of the viewport is free of other windows", False, f"viewport {viewport}")
        return scene
    outside = outside_point(editor, viewport)
    camera_ids = [camera["id"] for camera in editor.call("get_scene_cameras", {"scene_name": scene})["cameras"]]

    # The player 1.375 m east of the Slide Wall facing +X: the boom behind it reaches the wall. A scripted pusher at the
    # push_light station pushes its box.
    start = [wall_face_x + 1.375, 0.05, -8.0]
    player_id = editor.call("character_create", {"scene_name": scene, "name": "Play Runner", "position": start, "yaw": PLAY_YAW})["node_id"]
    push = level.station("push_light")
    pusher_id = editor.call("character_create", {"scene_name": scene, "name": "Play Pusher", "position": push["start"], "yaw": 0.0, "kind": "bot"})["node_id"]
    # A dynamic box (positions are world space) under a moved and turned parent, deleted during play and brought back by an undo after the stop.
    editor.call("create_node", {"scene_name": scene, "name": "Turned Shelf", "position": [-45.0, 0.0, -22.0]})
    editor.wait_idle()
    shelf_id = node_id_by_name(editor, scene, "Turned Shelf")
    editor.call("set_node_transform", {"scene_name": scene, "node_id": shelf_id, "rotation_xyzw": [0.0, math.sin(math.pi / 12.0), 0.0, math.cos(math.pi / 12.0)]})
    editor.call("create_shape", {"scene_name": scene, "shape": "box", "size": [0.6, 0.6, 0.6], "position": [-44.0, 0.3, -22.0], "motion_mode": "dynamic",
                                 "name": "Shelf Box", "parent_node_id": shelf_id})
    editor.wait_idle()
    shelf_box_id = node_id_by_name(editor, scene, "Shelf Box")
    # A body - plain node - body chain in the air: play moves both bodies, and the stop restores all three exactly.
    editor.call("create_shape", {"scene_name": scene, "shape": "box", "size": [0.5, 0.5, 0.5], "position": [-48.0, 2.0, -25.0],
                                 "motion_mode": "dynamic", "name": "Chain Top"})
    editor.wait_idle()
    chain_top_id = node_id_by_name(editor, scene, "Chain Top")
    editor.call("create_node", {"scene_name": scene, "name": "Chain Link", "parent_node_id": chain_top_id, "position": [-46.5, 2.0, -25.0]})
    editor.wait_idle()
    chain_link_id = node_id_by_name(editor, scene, "Chain Link")
    editor.call("set_node_transform", {"scene_name": scene, "node_id": chain_link_id, "rotation_xyzw": [0.0, math.sin(math.pi / 8.0), 0.0, math.cos(math.pi / 8.0)]})
    editor.call("create_shape", {"scene_name": scene, "shape": "box", "size": [0.5, 0.5, 0.5], "position": [-45.5, 2.0, -25.0], "motion_mode": "dynamic",
                                 "name": "Chain Bottom", "parent_node_id": chain_link_id})
    editor.wait_idle()
    chain_bottom_id = node_id_by_name(editor, scene, "Chain Bottom")
    editor.call("wake_physics_bodies", {"scene_name": scene, "node_ids": [chain_top_id, chain_bottom_id]})
    chain_ids = [chain_top_id, chain_link_id, chain_bottom_id]
    # What the Delete key would remove: an editor tool's key, refused during play.
    editor.call("select_items", {"scene_name": scene, "ids": [marker_id]})
    editor.wait_idle()

    tracked_ids = box_ids + camera_ids + [player_id, pusher_id, shelf_box_id] + chain_ids

    def read_poses():
        """Node world transforms and box body states in one editor frame."""
        calls = [{"tool": "get_node_details", "arguments": {"scene_name": scene, "node_id": node_id}} for node_id in tracked_ids]
        calls += [{"tool": "get_physics_state", "arguments": {"scene_name": scene, "node_id": node_id}} for node_id in box_ids]
        results = editor.call("batch", {"calls": calls})["results"]
        nodes  = {node_id: results[i]["result"]["world_transform"] for i, node_id in enumerate(tracked_ids)}
        bodies = {node_id: results[len(tracked_ids) + i]["result"] for i, node_id in enumerate(box_ids)}
        return nodes, bodies

    def body_motion(body):
        return {key: body[key] for key in ("position", "linear_velocity", "angular_velocity", "motion_mode")}

    def at_rest(body):
        """The body's pose at play without a velocity: what a stop leaves."""
        return {**body_motion(body), "linear_velocity": [0.0, 0.0, 0.0], "angular_velocity": [0.0, 0.0, 0.0]}

    def other_box():
        return editor.call("get_node_details", {"scene_name": other_scene, "node_id": other_id})["world_transform"]

    def game_state():
        return editor.call("get_game_state", {"scene_name": scene})

    nodes_before, bodies_before = read_poses()
    other_before = other_box()
    idle = game_state()
    check("play: before play the setting is off and the level does not simulate",
          (not idle["simulation_setting"]) and (not idle["simulation_running"]), f"{idle['simulation_setting']}, {idle['simulation_running']}")
    physics_library = bodies_before[box_ids[0]].get("physics_library", "jolt")

    # Without the round's rules: the level's bots would chase the player (the game group runs the round).
    started = editor.call("game_play", {"scene_name": scene, "player_node_id": player_id, "round": False})
    camera = started.get("camera")
    check("play: game_play with a player starts play, takes the input and simulates the scene with the setting off",
          started["playing"] and (started["player_node_id"] == player_id) and started["input_focus"] and started["simulation_running"]
          and (not started["simulation_setting"]),
          f"{ {k: started[k] for k in ('playing', 'player_node_id', 'input_focus', 'simulation_running', 'simulation_setting')} }")
    check("play: the follow camera drives the camera of the scene's viewport",
          (camera is not None) and (camera["node_id"] in camera_ids), f"camera {camera}")
    if camera is None:
        return scene
    camera_id = camera["node_id"]
    player_state = character_state(editor, player_id)
    check("play: the player is driven by the player's driver, the pusher by the scripted one",
          player_state["player"] and (not player_state["scripted"]) and character_state(editor, pusher_id)["scripted"],
          f"player {player_state['player']}, scripted {player_state['scripted']}")
    refusal = editor.refusal("character_set_input", {"node_id": player_id, "move": [0.0, -1.0]})
    check("play: character_set_input is refused for the player", (refusal is not None) and ("scripted driver" in refusal), f"{refusal}")

    # The pointer over the viewport, so the keyboard reaches the commands; a click there selects nothing during play.
    editor.call("mouse_click", {"x": center[0], "y": center[1]})
    selection = [item["id"] for item in editor.call("get_selection").get("items", [])]
    check("play: a click in the viewport does not reach the selection tool", selection == [marker_id], f"selection {selection}")
    editor.call("key_press", {"key": "delete"})
    editor.wait_idle()
    check("play: the Delete key does not reach the selection tool", node_id_by_name(editor, scene, marker_name) is not None, "")
    for action in ("undo", "redo"):
        refusal = editor.refusal(action, {})
        check(f"play: {action} is refused while the scene plays", (refusal is not None) and ("the scene is playing" in refusal), f"{refusal}")

    # The pusher pushes the light box, so the stop has a moved dynamic body to restore.
    editor.call("character_set_input", {"node_id": pusher_id, "move": [0.0, -1.0], "facing_yaw": 0.0})
    pushed = wait_state(editor, pusher_id, "push", lambda s: s["position"][2] < (light["position"][2] - 1.5), 4 * int(FIXED_STEP_HZ))
    editor.call("character_set_input", {"node_id": pusher_id, "move": [0.0, 0.0]})
    box_moved = node_world_translation(editor, scene, box_ids[0])
    check("play: the pusher pushes the light box", (pushed is not None) and (light["position"][2] - box_moved[2] > 0.5), f"box at {box_moved}")
    check("play: a dynamic body of another open scene does not move while the setting is off", other_box() == other_before,
          f"{other_before['translation']} -> {other_box()['translation']}")
    editor.call("delete_nodes", {"scene_name": scene, "ids": [shelf_box_id]})
    editor.wait_idle()

    # The boom against the wall behind the player: the probe sphere stops a radius in front of the wall's face.
    rested = wait_state(editor, player_id, "player rest", lambda s: s["grounded"] and (s["horizontal_speed"] < 1e-3), 2 * int(FIXED_STEP_HZ))
    camera = game_state()["camera"]
    check("play: the camera looks at the pivot above the player's feet",
          (rested is not None) and near3(camera["target"], [rested["position"][0], rested["position"][1] + PIVOT_HEIGHT_FRACTION * rested["settings"]["height"], rested["position"][2]], 1e-4),
          f"target {camera['target']}, feet {rested['position'] if rested else None}")
    # Along the face normal, Jolt's cast ends the probe a radius from the face; Box3D's 3.75 to 5 mm into it
    # (doc/erhe/physics.md "Box3D backend"). The slack is the float rounding of world coordinates near |x| = 40.
    separation = camera["position"][0] - wall_face_x
    if physics_library == "box3d":
        in_range = (PROBE_RADIUS - 0.005 - FLOAT_SLACK) <= separation <= (PROBE_RADIUS - 0.00375 + FLOAT_SLACK)
    else:
        in_range = near(separation, PROBE_RADIUS, FLOAT_SLACK)
    check("play: backed against the Slide Wall, the boom shortens to the wall",
          camera["shortened"] and (camera["boom_length"] < BOOM_LENGTH) and in_range,
          f"{physics_library}: boom {camera['boom_length']:.5f}, probe center {separation:.6f} m from the wall face")
    camera_node = editor.call("get_node_details", {"scene_name": scene, "node_id": camera_id})["world_transform"]
    check("play: the viewport's camera node stands at the follow camera's pose",
          near3(camera_node["translation"], camera["position"], 1e-4)
          and all(near(camera_node["rotation_xyzw"][i] * math.copysign(1.0, camera_node["rotation_xyzw"][3] * camera["rotation_xyzw"][3]), camera["rotation_xyzw"][i], 1e-4) for i in range(4)),
          f"node {camera_node['translation']}, camera {camera['position']}")

    # Mouse look: a right drag of -314 px turns the camera 1.57 rad to the left, its boom over the open floor.
    yaw_before = camera["yaw"]
    drag_pixels = -314.0
    editor.call("mouse_drag", {"from": center, "to": [center[0] + drag_pixels, center[1]], "button": "right", "frames": 20})
    camera = game_state()["camera"]
    check("play: a right drag turns the follow camera by the look rate",
          near(camera["yaw"], yaw_before - (drag_pixels * LOOK_RADIANS_PER_PIXEL), 1e-4), f"yaw {yaw_before:.5f} -> {camera['yaw']:.5f}")
    check("play: in the open the boom returns to full length", (not camera["shortened"]) and (camera["boom_length"] == BOOM_LENGTH),
          f"boom {camera['boom_length']:.4f}, shortened {camera['shortened']}")

    def walk_key(key, frames, label, camera_direction):
        first = character_state(editor, player_id)
        editor.call("key_press", {"key": key, "hold_frames": frames})
        rest = wait_state(editor, player_id, f"{label} rest", lambda s: s["horizontal_speed"] < 1e-3, 2 * int(FIXED_STEP_HZ))
        if rest is None:
            check(f"play: {label}", False, "did not come to rest")
            return
        moved = [rest["position"][0] - first["position"][0], rest["position"][2] - first["position"][2]]
        angle = angle_between(moved, camera_direction)
        check(f"play: {label}", (math.hypot(*moved) > 0.5) and (angle < 0.5),
              f"moved {math.hypot(*moved):.3f} m, {angle:.3f} degrees off the camera's direction")

    yaw = camera["yaw"]
    walk_key("w", 60, "W walks along the camera's forward", direction_of_yaw(yaw))
    walk_key("d", 15, "D walks to the camera's right", direction_of_yaw(yaw - (0.5 * math.pi)))

    # W pressed over the viewport, then the pointer leaves it for another window with the key still down (a release
    # ImGui would take): the held move ends with the hover change.
    if outside is None:
        check("play: a move key held while the pointer leaves the viewport stops moving the player", False,
              "no shown ImGui window outside the viewport to move the pointer to")
    else:
        # The pointer back over the viewport (the look drag left it elsewhere), read once the move has been applied.
        editor.call("inject_input_events", {"events": [{"type": "mouse_move", "x": center[0], "y": center[1], "dx": 0.0, "dy": 0.0, "frame": 0}]})
        editor.wait_frames(3)
        hovered_before = editor.call("get_input_state")["hovered_scene"]
        editor.call("inject_input_events", {"events": [
            {"type": "key", "keycode": "w", "pressed": True, "frame": 0},
            {"type": "mouse_move", "x": outside[0], "y": outside[1], "dx": outside[0] - center[0], "dy": outside[1] - center[1], "frame": 20}
        ]})
        rest = wait_state(editor, player_id, "rest after the pointer left", lambda s: s["horizontal_speed"] < 1e-3, 2 * int(FIXED_STEP_HZ))
        # Read after the gesture's frames: the pointer stays where the move left it.
        hovered = editor.call("get_input_state")["hovered_scene"]
        check("play: a move key held while the pointer leaves the viewport stops moving the player",
              (hovered_before == scene) and (hovered != scene) and (rest is not None),
              f"hovered scene {hovered_before} -> {hovered} (pointer over '{outside[2]}'), speed {character_state(editor, player_id)['horizontal_speed']:.3f}")
    editor.call("inject_input_events", {"events": [{"type": "key", "keycode": "w", "pressed": False, "frame": 0}]})
    editor.call("mouse_click", {"x": center[0], "y": center[1]})

    # A Space press jumps to the jump height and lands.
    ground = character_state(editor, player_id)
    editor.call("key_press", {"key": "space", "hold_frames": 1})
    airborne = wait_state(editor, player_id, "take off", lambda s: not s["grounded"], 60)
    apex = {"y": airborne["position"][1] if airborne else 0.0}

    def track(s):
        apex["y"] = max(apex["y"], s["position"][1])
        return s["grounded"]

    landed = wait_state(editor, player_id, "jump landing", track, 2 * int(FIXED_STEP_HZ)) if airborne else None
    check("play: Space jumps to the jump height and the player lands",
          (landed is not None) and near(apex["y"] - ground["position"][1], PLAY_JUMP_HEIGHT, 0.03) and near(landed["position"][1], ground["position"][1], 0.02),
          f"apex {apex['y'] - ground['position'][1]:.4f} m, landed {landed['position'] if landed else None}")
    # Held past the landing (90 frames, the jump takes about 55): neither the held key nor its release jumps again.
    editor.call("key_press", {"key": "space", "hold_frames": 90})
    released = character_state(editor, player_id)
    stay = wait_state(editor, player_id, "grounded after the held jump", lambda s: (s["step_count"] - released["step_count"]) >= 60, 120)
    check("play: a held Space jumps once",
          (stay is not None) and stay["grounded"] and released["grounded"] and (stay["steps_since_grounded"] == 0),
          f"grounded at the release {released['grounded']}, 60 steps later {stay['grounded'] if stay else None}")
    # Key repeats of a held Space (presses without a release, as the platform window delivers them), several inside
    # the jump buffer before the landing: one jump.
    repeats = [{"type": "key", "keycode": "space", "pressed": True, "frame": frame} for frame in (0, 10, 20, 30, 40, 48, 52, 56, 60, 64)]
    editor.call("inject_input_events", {"events": repeats + [{"type": "key", "keycode": "space", "pressed": False, "frame": 70}]})
    released = character_state(editor, player_id)
    stay = wait_state(editor, player_id, "grounded after the repeats", lambda s: (s["step_count"] - released["step_count"]) >= 60, 120)
    check("play: key repeats of a held Space jump once",
          (stay is not None) and stay["grounded"] and released["grounded"],
          f"grounded after the repeats {released['grounded']}, 60 steps later {stay['grounded'] if stay else None}")

    chain_moved = [node_world_translation(editor, scene, node_id) for node_id in (chain_top_id, chain_bottom_id)]
    check("play: play moves both bodies of the body - node - body chain",
          all(chain_moved[i] != nodes_before[node_id]["translation"] for i, node_id in enumerate((chain_top_id, chain_bottom_id))),
          f"{chain_moved}")

    path = os.path.join(work, "character_play.glb")
    try:
        job = editor.client.save("save_scene", {"scene_name": scene, "path": path})
        refusal = job.get("error", "") if job.get("state") == "failed" else None
    except RuntimeError as error:
        refusal = str(error)
    check("play: a save while playing is refused and writes no file",
          (refusal is not None) and ("the scene is playing" in refusal) and not os.path.exists(path), f"{refusal}")

    # The stop, read in the same frame: the poses and the motion at play are back.
    calls = [{"tool": "game_stop", "arguments": {"scene_name": scene}}]
    calls += [{"tool": "get_node_details", "arguments": {"scene_name": scene, "node_id": node_id}} for node_id in tracked_ids if node_id != shelf_box_id]
    calls += [{"tool": "get_physics_state", "arguments": {"scene_name": scene, "node_id": node_id}} for node_id in box_ids]
    results = editor.call("batch", {"calls": calls})["results"]
    stopped = results[0]["result"]
    present = [node_id for node_id in tracked_ids if node_id != shelf_box_id]
    nodes_after  = {node_id: results[1 + i]["result"]["world_transform"] for i, node_id in enumerate(present)}
    bodies_after = {node_id: results[1 + len(present) + i]["result"] for i, node_id in enumerate(box_ids)}
    check("play: game_stop ends play and gives the input back; the simulation setting stays off",
          stopped["stopped"] and (not stopped["playing"]) and (not stopped["input_focus"]) and (stopped["camera"] is None)
          and (stopped["player_node_id"] is None) and (not stopped["simulation_running"]) and (not stopped["simulation_setting"]), f"{stopped}")
    check("play: the other scene's body has not moved", other_box() == other_before, "")
    for node_id, label in ((box_ids[0], "the pushed light box"), (box_ids[1], "the heavy box")):
        check(f"play: the stop restores {label}'s node pose exactly", nodes_after[node_id] == nodes_before[node_id],
              f"{nodes_before[node_id]['translation']} -> {nodes_after[node_id]['translation']}")
        check(f"play: the stop restores {label}'s body pose exactly and leaves it no velocity",
              body_motion(bodies_after[node_id]) == at_rest(bodies_before[node_id]),
              f"{body_motion(bodies_before[node_id])} -> {body_motion(bodies_after[node_id])}")
    check("play: the stop gives the camera node its transform from before play exactly", nodes_after[camera_id] == nodes_before[camera_id],
          f"{nodes_before[camera_id]['translation']} -> {nodes_after[camera_id]['translation']}")
    for node_id, label in ((player_id, "player"), (pusher_id, "pusher")):
        check(f"play: the stop restores the {label}'s start pose exactly", nodes_after[node_id] == nodes_before[node_id],
              f"{nodes_before[node_id]['translation']} -> {nodes_after[node_id]['translation']}")
    for node_id, label in zip(chain_ids, ("top body", "plain link node", "bottom body")):
        check(f"play: on the stop frame the chain's {label} is at its world pose at play exactly", nodes_after[node_id] == nodes_before[node_id],
              f"{nodes_before[node_id]['translation']} -> {nodes_after[node_id]['translation']}")
    # The simulation is off: nothing moves the restored bodies later.
    editor.wait_frames(30)
    later = editor.call("batch", {"calls": [{"tool": "get_physics_state", "arguments": {"scene_name": scene, "node_id": node_id}} for node_id in box_ids]})["results"]
    check("play: the restored bodies stay where the stop put them",
          all(body_motion(later[i]["result"]) == at_rest(bodies_before[node_id]) for i, node_id in enumerate(box_ids)), "")

    # The tools have the input again: the Delete key removes the selected marker, an undo brings it back.
    editor.call("key_press", {"key": "delete"})
    editor.wait_idle()
    check("play: after the stop the Delete key reaches the selection tool again", node_id_by_name(editor, scene, marker_name) is None, "")
    editor.call("undo")
    editor.wait_idle()
    # The next undo brings back the box deleted during play, under its turned parent at its pose at play.
    editor.call("undo")
    editor.wait_idle()
    restored_shelf_box = node_id_by_name(editor, scene, "Shelf Box")
    shelf_box_after = editor.call("get_node_details", {"scene_name": scene, "node_id": restored_shelf_box})["world_transform"] if restored_shelf_box else None
    check("play: a body deleted during play is back at its pose at play after the stop and an undo",
          shelf_box_after == nodes_before[shelf_box_id], f"{nodes_before[shelf_box_id]['translation']} -> {shelf_box_after['translation'] if shelf_box_after else None}")
    editor.call("select_items", {"scene_name": scene, "ids": [marker_id]})
    editor.wait_idle()
    editor.call("mouse_click", {"x": center[0], "y": center[1]})
    selection = [item["id"] for item in editor.call("get_selection").get("items", [])]
    check("play: after the stop a click in the viewport reaches the selection tool again", selection != [marker_id], f"selection {selection}")

    # With the setting on, a box that falls at play is back at its pose at play, without the velocity it had then.
    editor.call("toggle_physics", {"enabled": True})
    editor.call("create_shape", {"scene_name": scene, "shape": "box", "size": [0.5, 0.5, 0.5], "position": [-45.0, 25.0, -10.0],
                                 "motion_mode": "dynamic", "name": "Falling Box"})
    editor.wait_idle()
    falling_id = node_id_by_name(editor, scene, "Falling Box")
    editor.call("wake_physics_bodies", {"scene_name": scene, "node_ids": [falling_id]})
    editor.wait_frames(15)
    falling_calls = [{"tool": "get_node_details", "arguments": {"scene_name": scene, "node_id": falling_id}},
                     {"tool": "get_physics_state", "arguments": {"scene_name": scene, "node_id": falling_id}}]
    before = editor.call("batch", {"calls": falling_calls + [{"tool": "game_play", "arguments": {"scene_name": scene}}]})["results"]
    editor.wait_frames(10)
    after = editor.call("batch", {"calls": [{"tool": "game_stop", "arguments": {"scene_name": scene}}] + falling_calls})["results"]
    falling_before = body_motion(before[1]["result"])
    falling_after  = body_motion(after[2]["result"])
    check("play: the stop restores a falling body's node pose and body pose exactly and leaves it no velocity",
          (before[0]["result"]["world_transform"] == after[1]["result"]["world_transform"])
          and (falling_after == at_rest(before[1]["result"])) and (falling_before["linear_velocity"][1] < -1.0),
          f"{falling_before} -> {falling_after}")
    check("play: the simulation setting reads as the script set it, before and after play",
          before[2]["result"]["simulation_setting"] and after[0]["result"]["simulation_setting"], "")

    editor.call("toggle_physics", {"scene_name": scene, "enabled": setting_before})

    # Exit while a player plays, through the window close path: the editor ends the player's play in its teardown.
    replay = editor.call("game_play", {"scene_name": scene, "player_node_id": player_id})
    exit_log_start = len(pav.read_log())
    editor.call("request_exit")
    try:
        code = editor.process.wait(timeout=300)
    except Exception:
        code = None
    errors = [line for line in pav.read_log()[exit_log_start:].splitlines() if "] [E] [" in line]
    check("play: the editor exits with code 0 while a player plays, and logs no error", replay["input_focus"] and (code == 0) and (errors == []),
          f"exit code {code}; {errors[:2]}")
    return scene


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--editor", default=None)
    parser.add_argument("--only-basic", action="store_true", help="run only the basic group")
    parser.add_argument("--only-stations", action="store_true", help="run only the stations group")
    parser.add_argument("--only-bots", action="store_true", help="run only the bots group")
    parser.add_argument("--only-game", action="store_true", help="run only the game group")
    parser.add_argument("--only-play", action="store_true", help="run only the play group")
    parser.add_argument("--level", default="res/editor/assets/character_test_level/character_test_level.glb",
                        help="the test level the stations group opens")
    parser.add_argument("--trace", action="append", default=[], help="print every step of the named station (repeatable)")
    parser.add_argument("--keep", action="store_true", help="keep the work directory")
    args = parser.parse_args()
    run_all = not (args.only_basic or args.only_stations or args.only_bots or args.only_game or args.only_play)
    editor_path = args.editor
    if editor_path is None:
        editor_path = editor_build.default_editor()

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
        if run_all or args.only_bots:
            log_start = len(pav.read_log())
            scene = run_bots(editor, os.path.join(pav.REPO_ROOT, args.level))
            warnings = group_warnings(log_start, scene, ()) if scene else ["the group did not finish"]
            check("bots: the group logs no warning or error", warnings == [], "; ".join(warnings[:3])[:400])
        if run_all or args.only_game:
            log_start = len(pav.read_log())
            scene = run_game(editor, os.path.join(pav.REPO_ROOT, args.level))
            warnings = group_warnings(log_start, scene, ()) if scene else ["the group did not finish"]
            check("game: the group logs no warning or error", warnings == [], "; ".join(warnings[:3])[:400])
        # The play group exits the editor, so it runs last.
        if run_all or args.only_play:
            log_start = len(pav.read_log())
            scene = run_play(editor, os.path.join(pav.REPO_ROOT, args.level), work)
            # The refused save is logged by the save service and by the MCP save job.
            warnings = group_warnings(log_start, scene, ("Save", "Save")) if scene else ["the group did not finish"]
            check("play: the group logs no warning or error", warnings == [], "; ".join(warnings[:3])[:400])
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
