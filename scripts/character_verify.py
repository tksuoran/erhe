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

Usage: python3 scripts/character_verify.py [--editor <binary>] [--only-basic] [--keep]
"""

import argparse
import math
import os
import shutil
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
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


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--editor", default=None)
    parser.add_argument("--only-basic", action="store_true", help="run only the basic group")
    parser.add_argument("--keep", action="store_true", help="keep the work directory")
    args = parser.parse_args()
    run_all = not args.only_basic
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
