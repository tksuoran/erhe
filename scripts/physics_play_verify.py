#!/usr/bin/env python3
"""Verify the physics play of a scene (doc/editor/physics.md "Play").

Launches a headless editor through prepared_asset_verify.Editor (deterministic clock, default layout, stopped by its
own pid) and checks over MCP. Every wait reads a reply; nothing sleeps. Transforms are compared as the exact values of
their floats.

- default: physics is off until a scene plays. A new scene and a loaded one read stopped and their bodies stand at their
  nodes over many frames; a file that states the former simulation setting on opens the same way and saves without it; a play
  with a player is not ended by physics_stop keep.

- ends: a scene with a static floor, a dynamic box over it and a body - plain node - body chain. A revert gives
  every node back bit for bit and leaves the undo stack, the prepared status and the assets' dirty flags as they were; a body asleep before a play falls in it, in the
  first play and in the next one after a revert; a keep records one
  "Physics play" entry whose undo and redo give both states exactly with the bodies at rest at their nodes; a save is
  refused during a play; a held physics_drag ends with the
  play and stays held when a second start is refused; a scene closed while it plays, with a player and without one, ends
  its play in the close and leaves nothing behind.

- bodies: what reaches the bodies of a scene. In a stopped scene a physics ray meets a body where the frame's pose
  pass put it after a node edit. Two plays and one after a save and reload, under wind with gusts, move a body alike. A force
  and a torque applied in the frame of a stop do not act in the next play. A static body carried away by a simulated
  node during a play wakes the body that slept on it.

- controls: the viewport toolbar's Play, Stop and Revert clicked through imgui_click, Ctrl+F6 and Ctrl+Shift+F6 pressed
  over the viewport (Ctrl+F6 starts no game play), the state read through get_physics_play_state and the undo stack, the
  Physics window's controls, the status bar's text of a playing and a stopped scene, and the disabled Play of a scene
  without a physics world with its refusal as the tooltip. A play and a save wait for a Properties row or a scene
  setting that is held, and a lightmap bake refuses a play. --screenshot-dir adds screenshots for a person to look at.

- gate: while a scene plays every edit is refused (doc/editor/operations.md "While a scene plays"). Edits that reach the
  undo stack past the MCP table leave the scene as it was: a drag of a plain node, a live drag of a Properties row, the
  Delete key, a menu command. A drag of a jointed body pulls it and records nothing. A save of another scene and a status
  job, a geometry graph that a simulated node drives (evaluated once at the stop), a background terrain solve that ends
  during the play (held, applied after it; a second scene plays meanwhile), and two scenes that play and stop on their own.

- affordances: while a scene plays the gestures and controls that would edit it are refused where the user meets them
  (doc/editor/operations.md "While a scene plays"). A gizmo drag, a Properties row, a Hierarchy drag, the Hierarchy's
  context menu entries, the Undo key, the Operations window's Delete, the Create window's buttons and the Animation window's
  keying buttons each leave the scene as it was and give the refusal as a tooltip or in the status bar until the next
  press of any device or the end of the last play. A gizmo pull of a jointed body works. A key of the Animation window is
  selected by a click, its drag is refused. Controls that edit no scene stay enabled, and an empty block takes no space.
  The same controls work after the stop.

- exclusivity: a node is animated or physics-bound, not both (doc/editor/physics.md "Animation and physics on one node"),
  where the edit has no MCP tool that reports the refusal. The Animation window's "+ Key" on and above bodies: refused
  with the text in its popup and the status bar, and "Remove Body and Insert Key" as one undo entry. The Hierarchy's
  drag of a body under a keyed node, the binding of a geometry graph with a body to one, Merge onto a keyed mesh,
  Replace of a keyed kit piece without a body: each leaves the scene as it was and names the refusal. A file with both on one node loads whole.
  Conflicts (doc/editor/physics.md "Conflicts in loaded data") of a glTF written here, of its save and of a prefab's reload: one
  warning per node, one status bar line, Play disabled, the Physics window's list with its two buttons, playback over the
  conflict, the save of both sides, and a body inside a prefab instance.

Usage: python3 scripts/physics_play_verify.py [--editor <binary>] [--cwd <working directory>] [--only-default] [--only-ends] [--only-bodies]
       [--only-controls] [--only-gate] [--only-affordances] [--only-exclusivity] [--screenshot-dir <directory>]
"""

import argparse
import json
import os
import shutil
import struct
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import editor_build  # noqa: E402
from erhe_mcp import IMGUI_CTRL, wait_for_scene_release  # noqa: E402
from prepared_asset_verify import RESULTS, Editor, check  # noqa: E402

NODES  = ("Box", "Chain Top", "Chain Link", "Chain Bottom")
BODIES = ("Box", "Chain Top", "Chain Bottom")

PROVOKED = "refused: the scene is playing; stop or revert the play first"


def create_scene(editor):
    """The name of a new scene."""
    before = set(editor.scene_names())
    editor.call("create_scene")
    deadline = time.monotonic() + 60.0
    while not (set(editor.scene_names()) - before):
        if time.monotonic() > deadline:
            raise RuntimeError("create_scene made no scene")
    editor.wait_idle()
    return sorted(set(editor.scene_names()) - before)[0]


class Scene:
    """One open scene of the group, addressed by its name."""

    def __init__(self, editor):
        self.editor = editor
        self.name = create_scene(editor)
        self.shape("Floor", [20.0, 1.0, 20.0], [0.0, -0.5, 0.0], "static")
        self.shape("Box", [0.5, 0.5, 0.5], [2.0, 1.1, 0.4], "dynamic")
        self.shape("Chain Top", [0.5, 0.5, 0.5], [-2.0, 2.0, 0.0], "dynamic")
        self.call("create_node", name="Chain Link", parent_node_name="Chain Top", position=[-0.5, 2.0, 0.0])
        editor.wait_idle()
        self.call("set_node_transform", node_name="Chain Link", rotation_xyzw=[0.0, 0.3826834, 0.0, 0.9238795])
        self.shape("Chain Bottom", [0.5, 0.5, 0.5], [0.5, 2.3, 0.0], "dynamic", parent_node_name="Chain Link")
        # A plain node elsewhere, for the edits the gate refuses.
        self.call("create_node", name="Shelf", position=[4.0, 1.0, -3.0])
        editor.wait_idle()

    def call(self, tool, **arguments):
        return self.editor.call(tool, {"scene_name": self.name, **arguments})

    def refusal(self, tool, **arguments):
        return self.editor.refusal(tool, {"scene_name": self.name, **arguments})

    def shape(self, name, size, position, motion_mode, **arguments):
        self.call("create_shape", shape="box", size=size, position=position, motion_mode=motion_mode, name=name, **arguments)
        self.editor.wait_idle()

    def asleep(self, name):
        return not self.call("get_physics_state", node_name=name)["is_active"]

    def details(self, name):
        return self.call("get_node_details", node_name=name)

    def transforms(self, names=NODES):
        result = {}
        for name in names:
            details = self.details(name)
            result[name] = (details["parent"], details["local_transform"], details["world_transform"])
        return result

    def bodies_rest_at_nodes(self, names=BODIES):
        """The bodies that move or stand away from their nodes."""
        failed = []
        for name in names:
            body = self.call("get_physics_state", node_name=name)
            node = self.details(name)["world_transform"]["translation"]
            distance = max(abs(a - b) for a, b in zip(body["position"], node))
            if (body["linear_speed"] != 0.0) or (body["angular_speed"] != 0.0) or (distance > 1e-5):
                failed.append((name, body["linear_speed"], body["angular_speed"], distance))
        return failed

    def play(self, frames=0):
        state = self.call("physics_play")
        if frames > 0:
            self.editor.wait_frames(frames)
        return state

    def stop(self, result):
        return self.call("physics_stop", result=result)

    def wait_asleep(self, name):
        deadline = time.monotonic() + 120.0
        while not self.asleep(name):
            if time.monotonic() > deadline:
                raise RuntimeError(f"{name} does not fall asleep")

    def saved_state(self):
        """What tells an edited scene from an unedited one: the undo stacks, the assets' dirty flags, the prepared status."""
        containers = self.editor.call("query_asset_manager")["containers"]
        return (self.editor.call("get_undo_redo_stack"), [(c["id"], c["dirty"]) for c in containers],
                self.call("get_prepared_status")["stale"])


def check_close(editor, name, label):
    """Closes a playing scene: the play ends inside the close, not when the last reference to the scene goes."""
    start = len(editor.read_log())
    editor.close(name)
    released, leaks = wait_for_scene_release(lambda: editor.read_log()[start:], editor.wait_frames, name)
    log   = editor.read_log()[start:]
    ended = log.find(f"play of '{name}' abandoned after")
    check(f"{label} ends its play in the close", 0 <= ended < log.find(f"Closed scene '{name}'"), f"at {ended}")
    check(f"{label} is released", released, leaks)


def check_stands_still(editor, scene, start, label):
    """The scene reads stopped, and after many frames its nodes are bit for bit where they were, the bodies at rest at them."""
    editor.wait_frames(120)
    state = scene.call("get_physics_play_state")
    game  = scene.call("get_game_state")
    check(f"default: {label} is stopped and its bodies stand still",
          (state["state"] == "stopped") and (not game["simulation_running"]) and (scene.transforms() == start) and (scene.bodies_rest_at_nodes() == []),
          f"{state} {scene.bodies_rest_at_nodes()}")


def scene_extensions(path):
    with open(path, "r", encoding="utf-8") as file:
        document = json.load(file)
    return document, [scene["extensions"]["ERHE_scene"] for scene in document["scenes"]]


def run_default(editor, work):
    log_start = len(editor.read_log())
    scene = Scene(editor)
    start = scene.transforms()
    check_stands_still(editor, scene, start, "a new scene")
    physics = editor.scene_settings(scene.name)["physics"]
    check("default: the scene's physics settings hold no switch", not ({"static_enable", "dynamic_enable"} & set(physics)), f"{sorted(physics)}")

    # A file as the editor wrote it while the simulation was a setting of the scene.
    path = os.path.join(work, "former.gltf")
    editor.save(scene.name, path)
    editor.close(scene.name)
    document, extensions = scene_extensions(path)
    for extension in extensions:
        group = extension["settings"]["physics"]
        group.pop("_version")
        group.update({"static_enable": True, "dynamic_enable": True, "wind_speed": 4.5})
    with open(path, "w", encoding="utf-8") as file:
        json.dump(document, file)
    scene.name = editor.load(path)
    check("default: a file with the former setting on opens with its other values", editor.scene_settings(scene.name)["physics"]["wind_speed"] == 4.5)
    check_stands_still(editor, scene, scene.transforms(), "a loaded scene whose file states the former setting on")
    far = max(abs(a - b) for name in NODES for a, b in zip(scene.details(name)["world_transform"]["translation"], start[name][2]["translation"]))
    check("default: its nodes are at their authored places", far < 1e-5, f"{far}")
    saved = os.path.join(work, "saved.gltf")
    editor.save(scene.name, saved)
    groups = [extension["settings"]["physics"] for extension in scene_extensions(saved)[1]]
    check("default: a save writes the group without the former switches",
          all((group["_version"] == 2) and not ({"static_enable", "dynamic_enable"} & set(group)) for group in groups), f"{groups}")
    scene.play(12)
    check("default: it falls in a play", scene.details("Box")["world_transform"]["translation"][1] < (start["Box"][2]["translation"][1] - 0.01))
    scene.stop("revert")

    player = scene.call("character_create", position=[5.0, 0.1, 5.0])["node_id"]
    editor.wait_idle()
    scene.call("game_play", player_node_id=player)
    refusal = scene.refusal("physics_stop", result="keep")
    check("default: physics_stop keep does not end a play with a player",
          ("a play with a player ends with a revert" in str(refusal)) and (scene.call("get_physics_play_state")["state"] == "playing"), f"{refusal}")
    scene.call("game_stop")
    editor.close(scene.name)
    lines = [line for line in editor.read_log()[log_start:].splitlines()
             if (("] [W] [" in line) or ("] [E] [" in line)) and ("Used fallback smooth normal" not in line) and ("a play with a player ends with a revert" not in line)]
    check("default: the group logs no warning or error", lines == [], "; ".join(lines[:3])[:400])


def run_ends(editor, work):
    scene = Scene(editor)
    # The prepared status needs export settings, a source file and an Export.
    editor.set_export_settings(scene.name, {})
    editor.wait_idle()
    job = editor.client.save("save_scene", {"scene_name": scene.name, "path": os.path.join(work, "scene.glb"), "set_as_source": True})
    check("ends: the scene saves before the play", job.get("state") == "done", f"{job.get('error')}")
    exported = editor.export(scene.name)
    check("ends: the scene exports before the play", exported.get("state") == "done", f"{exported.get('error')}")
    log_start = len(editor.read_log())  # the Export warns about the boxes it makes no LOD chain for
    start = scene.transforms()
    editor.status(scene.name)
    state = scene.saved_state()
    check("ends: the prepared status is current before the play", state[2] is False, f"stale {state[2]}")

    # Revert.
    asleep = [name for name in BODIES if scene.asleep(name)]
    scene.play(12)
    moved = scene.transforms()
    check("ends: the three bodies are asleep before the first play and fall in it",
          (asleep == list(BODIES)) and all(moved[name][2]["translation"][1] < start[name][2]["translation"][1] for name in BODIES), f"asleep {asleep}")
    playing = scene.saved_state()
    check("ends: the fixed steps and the writeback record nothing and mark nothing changed", (playing[0]["undo"], playing[1:]) == (state[0]["undo"], state[1:]),
          f"dirty {playing[1]}, stale {playing[2]}")
    path = os.path.join(work, "playing.glb")
    refusal = scene.refusal("save_scene", path=path)
    check("ends: a save during the play is refused and writes no file", (PROVOKED in str(refusal)) and not os.path.exists(path), f"{refusal}")
    scene.wait_asleep("Box")
    landed = scene.details("Box")["world_transform"]["translation"][1]
    stopped = scene.stop("revert")
    check("ends: a revert gives back every node bit for bit", scene.transforms() == start, f"{stopped}")
    check("ends: a revert leaves the undo stack, the assets and the prepared status as before the play", scene.saved_state() == state)
    check("ends: after a revert every body rests at its node", scene.bodies_rest_at_nodes() == [], f"{scene.bodies_rest_at_nodes()}")
    editor.wait_frames(10)
    check("ends: the reverted scene stands still", scene.transforms() == start)

    # The box slept on the floor when it was put back.
    asleep = scene.asleep("Box")
    scene.play(12)
    height = scene.details("Box")["world_transform"]["translation"][1]
    check("ends: a body asleep after the revert falls again in the next play", asleep and (height < start["Box"][2]["translation"][1]),
          f"asleep {asleep}, height {height}, landed at {landed}")

    # Keep.
    scene.wait_asleep("Box")
    stopped = scene.stop("keep")
    kept = scene.transforms()
    stack = editor.call("get_undo_redo_stack")
    check("ends: a keep records one 'Physics play' entry",
          (len(stack["undo"]) == len(state[0]["undo"]) + 1) and ("Physics play" in str(stack["undo"])) and (stopped["changed_node_count"] == 3), f"{stopped}")
    check("ends: a keep leaves the bodies at rest at the nodes it keeps", (kept["Box"] != start["Box"]) and (scene.bodies_rest_at_nodes() == []),
          f"{scene.bodies_rest_at_nodes()}")
    for cycle in (1, 2):
        editor.call("undo")
        check(f"ends: undo {cycle} of the keep gives the nodes before the play bit for bit, the bodies with them",
              (scene.transforms() == start) and (scene.bodies_rest_at_nodes() == []), f"{scene.bodies_rest_at_nodes()}")
        editor.call("redo")
        check(f"ends: redo {cycle} gives the kept nodes bit for bit, the bodies with them",
              (scene.transforms() == kept) and (scene.bodies_rest_at_nodes() == []), f"{scene.bodies_rest_at_nodes()}")
    editor.save(scene.name, os.path.join(work, "kept.glb"))
    check("ends: the kept scene saves", os.path.exists(os.path.join(work, "kept.glb")))
    editor.call("undo")

    # A held drag.
    scene.play(4)
    held = scene.call("physics_drag", node_name="Box", translation=[0.0, 1.0, 0.0], frames=4, release=False)
    scene.stop("revert")
    check("ends: a held physics_drag ends with the play",
          (held["released"] is False) and (editor.refusal("physics_drag", {"action": "release"}) is not None), f"{held['state']['attached']}")

    # A second start is refused before it ends anything: the held drag is still there to release.
    scene.play(4)
    scene.call("physics_drag", node_name="Box", translation=[0.0, 1.0, 0.0], frames=4, release=False)
    refusals = [scene.refusal(tool) for tool in ("game_play", "physics_play")]
    released = editor.refusal("physics_drag", {"action": "release"})
    check("ends: a playing scene refuses a second play, which leaves its held drag alone",
          all((refusal is not None) and ("already playing" in refusal) for refusal in refusals) and (released is None), f"{refusals} {released}")

    # A close while playing.
    check_close(editor, scene.name, "ends: a scene closed while it plays")
    for attempt in ("first", "second"):  # the second player plays only when the first one's play ended
        game = Scene(editor)
        player = game.call("character_create", position=[5.0, 0.1, 5.0])["node_id"]
        editor.wait_idle()
        game.call("game_play", player_node_id=player)
        editor.wait_frames(4)
        check_close(editor, game.name, f"ends: the {attempt} scene closed while its player plays")
    log = editor.read_log()
    lines = [line for line in log[log_start:].splitlines()
             if (("] [W] [" in line) or ("] [E] [" in line)) and (PROVOKED not in line) and ("Used fallback smooth normal" not in line)]
    check("ends: the group logs no warning or error", lines == [], "; ".join(lines[:3])[:400])


def advance(editor, seconds):
    """Runs exactly this much simulation; the clock is in manual mode."""
    editor.call("advance_time", {"seconds": seconds})
    while editor.call("advance_time")["pending_seconds"] > 0.0:
        pass


def check_bodies_pose_pass(editor):
    """physics_raycast reads the bodies as they stand (get_physics_state and a play's start place them first): the frame's pose pass has to."""
    scene = Scene(editor)

    def hit_below(place):
        """What a ray down onto the middle of a box at this place meets."""
        return scene.call("physics_raycast", origin=[place[0], place[1] + 1.0, place[2]], direction=[0.0, -1.0, 0.0])

    def stands_at(hit, place):
        return (hit.get("node_name") == "Box") and (abs(hit["position"][1] - (place[1] + 0.25)) < 1e-3)

    start, moved = [2.0, 1.1, 0.4], [3.0, 10.0, 0.75]
    check("bodies: a ray meets the body of a stopped scene at its node", stands_at(hit_below(start), start), f"{hit_below(start)}")
    scene.call("set_node_transform", node_name="Box", translation=moved)
    editor.wait_frames(2)
    hits = (hit_below(start), hit_below(moved))
    check("bodies: the pose pass of a stopped scene places the body of an edited node", (hits[0].get("node_name") == "Floor") and stands_at(hits[1], moved), f"{hits}")
    editor.call("undo")
    editor.wait_frames(2)
    hits = (hit_below(start), hit_below(moved))
    check("bodies: and again after the undo of the edit", stands_at(hits[0], start) and (hits[1].get("node_name") == "Floor"), f"{hits}")
    editor.close(scene.name)


def check_bodies_wind(editor, work):
    scene = Scene(editor)
    scene.call("set_scene_settings", merge=True, settings={"_version": 11, "physics": {
        "_version": 2,
        "wind_enable": True, "wind_speed": 3.0, "wind_gust_amplitude": 2.5, "wind_gust_frequency": 0.37, "wind_turbulence": 0.5}})
    scene.call("create_physics_material", name="Sail", wind_receptivity=3.0)
    editor.wait_idle()
    scene.shape("Kite", [0.5, 0.5, 0.5], [0.0, 30.0, 0.0], "dynamic")
    scene.call("edit_physics_body", node_name="Kite", material_name="Sail", gravity_factor=0.0)
    editor.wait_idle()
    editor.call("advance_time", {"mode": "manual"})

    def play_once():
        scene.play()
        advance(editor, 1.3)
        pose = scene.details("Kite")["world_transform"]
        scene.stop("revert")
        return pose

    start  = scene.details("Kite")["world_transform"]
    first  = play_once()
    second = play_once()
    check("bodies: the wind moves a body with receptivity", abs(first["translation"][0] - start["translation"][0]) > 0.1, f"{first['translation']}")
    check("bodies: a second play under gusts moves the body as the first", second == first, f"{first['translation']} {second['translation']}")
    path = os.path.join(work, "wind.glb")
    editor.save(scene.name, path)
    editor.close(scene.name)
    scene.name = editor.load(path)
    reloaded = play_once()
    check("bodies: a play of the saved and reloaded scene meets the same gusts",
          max(abs(a - b) for a, b in zip(reloaded["translation"], first["translation"])) < 1e-4, f"{first['translation']} {reloaded['translation']}")
    editor.call("advance_time", {"mode": "wall_clock"})
    editor.close(scene.name)


def check_bodies_late_force(editor):
    scene = Scene(editor)
    scene.call("edit_physics_body", node_name="Box", gravity_factor=0.0)
    editor.wait_idle()
    scene.play(4)
    pushes = ({"force": [5000.0, 0.0, 0.0]}, {"force": [0.0, 0.0, 3000.0], "point": [2.2, 1.3, 0.4]}, {"torque": [0.0, 900.0, 0.0]})
    reply = editor.call("batch", {"calls": [{"tool": "apply_physics_force", "arguments": {"scene_name": scene.name, "node_name": "Box", **push}} for push in pushes]
                                           + [{"tool": "physics_stop", "arguments": {"scene_name": scene.name, "result": "revert"}}]})
    scene.play(4)
    body = scene.call("get_physics_state", node_name="Box")
    check("bodies: a force and a torque applied in the frame of a stop do not act in the next play",
          (reply["error_count"] == 0) and (body["linear_speed"] < 1e-3) and (body["angular_speed"] < 1e-3), f"{body['linear_velocity']} {body['angular_velocity']}")
    scene.stop("revert")
    editor.close(scene.name)


def check_bodies_static_leaves(editor):
    """Cart (dynamic, no gravity) carries Shelf Board (static) away from under Sleeper."""
    scene = Scene(editor)
    scene.shape("Cart", [0.5, 0.5, 0.5], [8.0, 3.0, 4.0], "dynamic")
    scene.call("edit_physics_body", node_name="Cart", gravity_factor=0.0)
    editor.wait_idle()
    scene.shape("Shelf Board", [1.0, 0.2, 1.0], [5.0, 3.0, 4.0], "static", parent_node_name="Cart")
    scene.shape("Sleeper", [0.4, 0.4, 0.4], [5.0, 3.3, 4.0], "dynamic")
    scene.play()
    scene.wait_asleep("Sleeper")
    rested = scene.call("get_physics_state", node_name="Sleeper")["position"]
    scene.call("apply_physics_force", node_name="Cart", impulse=[0.0, 0.0, 4.0 * scene.details("Cart")["physics"]["mass"]])
    editor.wait_frames(45)
    board = scene.details("Shelf Board")["world_transform"]["translation"]
    body  = scene.call("get_physics_state", node_name="Sleeper")
    check("bodies: the board a simulated node carries leaves from under the sleeping body", (abs(rested[1] - 3.3) < 0.05) and (board[2] > 5.5), f"{rested} {board}")
    check("bodies: the body wakes and falls", body["position"][1] < rested[1] - 0.5, f"{rested} -> {body['position']}, active {body['is_active']}")
    scene.stop("revert")
    editor.close(scene.name)


def run_bodies(editor, work):
    check_bodies_pose_pass(editor)
    check_bodies_wind(editor, work)
    check_bodies_late_force(editor)
    check_bodies_static_leaves(editor)


def toolbar_item(editor, window, suffix):
    """The viewport toolbar's control whose label ends with the id suffix; None while it is not drawn."""
    items = editor.call("get_imgui_items", {"window": window, "visible_only": False, "limit": 400})["items"]
    found = [item for item in items if item.get("label", "").endswith(suffix) and item["status"]["visible"]]
    return found[0] if found else None


def click_toolbar(editor, window, suffix):
    item = toolbar_item(editor, window, suffix)
    if item is None:
        raise RuntimeError(f"no {suffix} in {window}")
    editor.call("imgui_click", {"window": window, "id": item["id"]})
    editor.wait_frames(3)


def status_texts(editor):
    """The status bar's lines that name a playing scene."""
    items = editor.call("get_imgui_items", {"limit": 5000})["items"]
    return [item["label"] for item in items if ("StatusBar" in item.get("window", "")) and item.get("label", "").startswith(("Physics: ", "Game: "))]


def load_scene_without_world(editor, work):
    """An empty scene whose file says it has no physics world."""
    path = os.path.join(work, "no_world.gltf")
    name = create_scene(editor)
    editor.save(name, path)
    editor.close(name)
    with open(path, "r", encoding="utf-8") as file:
        document = json.load(file)
    for scene in document["scenes"]:
        scene["extensions"]["ERHE_scene"]["enable_physics"] = False
    with open(path, "w", encoding="utf-8") as file:
        json.dump(document, file)
    return editor.load(path)


def show_viewport(editor, name):
    """Brings the viewport that shows the scene to the front, so it draws its toolbar; returns its ImGui window."""
    viewport = [v for v in editor.call("get_viewports")["viewports"] if v.get("scene") == name][0]
    editor.call("set_window_visibility", {"title": viewport["title"], "visible": True, "focus": True})
    editor.wait_frames(8)
    return [w["name"] for w in editor.call("get_imgui_windows")["windows"] if w["name"].startswith(f"{name}###Viewport_window") and ("/" not in w["name"])][0]


def check_disabled_play(editor, work):
    name    = load_scene_without_world(editor, work)
    window  = show_viewport(editor, name)
    cause   = "the scene has no physics world"
    refusal = editor.refusal("physics_play", {"scene_name": name})
    play    = toolbar_item(editor, window, "##physics_play")
    check("controls: Play is disabled in a scene without a physics world", (play is not None) and play["status"]["disabled"] and (cause in str(refusal)), f"{play} {refusal}")
    editor.call("imgui_hover", {"window": window, "id": play["id"]})
    # The tooltip comes after ImGui's hover delay, which counts frames of the deterministic clock.
    texts    = []
    deadline = time.monotonic() + 30.0
    while (cause not in texts) and (time.monotonic() < deadline):
        editor.wait_frames(2)
        items = editor.call("get_imgui_items", {"label_contains": cause, "limit": 100})["items"]
        texts = [item["label"] for item in items if item.get("window", "").startswith("##Tooltip_")]
    check("controls: the disabled Play's tooltip is the refusal", texts == [cause], f"{texts}")
    editor.close(name)


def play_state(scene):
    return scene.call("get_physics_play_state")["state"]


def hold_drag(editor, window, label):
    """Presses the row's widget and drags it 30 pixels without a release; returns the pointer, or None without the row."""
    rows = [item for item in window_items(editor, window) if item.get("label", "").lstrip("* ") == label]
    if not rows:
        return None
    editor.call("imgui_scroll_to_item", {"window": window, "id": rows[0]["id"], "align": "center"})
    editor.wait_frames(3)
    row = [item for item in window_items(editor, window) if item["id"] == rows[0]["id"]][0]
    x, y = row["center_x"], row["center_y"]
    editor.call("mouse_drag", {"from": [x, y], "to": [x + 30.0, y], "frames": 6, "hold": True})
    editor.wait_frames(2)
    return x + 30.0, y


def check_held_edits(editor, work):
    """A play and a save wait for the end of an edit that writes its value live."""
    cause = "a value is being edited"
    scene = Scene(editor)
    scene.call("create_light", name="Lamp", type="point", position=[0.0, 5.0, 0.0])
    editor.wait_idle()
    scene.call("select_items", paths=["Lamp"])
    window = show_viewport(editor, scene.name)
    editor.call("set_window_visibility", {"title": "Properties", "visible": True, "focus": True})
    editor.wait_frames(8)
    values  = lambda: item_values(scene, "Lamp", ("range",))
    before  = values()
    entries = undo_entries(editor)
    pointer = hold_drag(editor, "Properties", "Range")
    held    = values()
    refusal = scene.refusal("physics_play")
    path    = os.path.join(work, "held.glb")
    job     = scene.call("save_scene", path=path)["job_id"]
    editor.call("inject_input_events", {"events": [{"type": "mouse_move", "frame": 0, "x": pointer[0] + 30.0, "y": pointer[1], "dx": 30.0, "dy": 0.0}]})
    editor.wait_frames(6)
    dragged = values()
    waiting = editor.job(job)["state"]
    check("controls: a play is refused and a save waits while a Properties row is held, and the row keeps its edit",
          (held != before) and (dragged != held) and (cause in str(refusal)) and (play_state(scene) == "stopped") and (waiting == "pending") and not os.path.exists(path), f"{before} {held} {dragged}, {refusal}, save {waiting}")
    editor.call("mouse_release", {})
    ended = editor.finish_export(job)
    editor.wait_idle()
    check("controls: the release records the edit and the save runs", (values() == dragged) and (len(undo_entries(editor)) == len(entries) + 1) and (ended["state"] == "done"), f"{ended}")

    # A scene setting, which its window writes in place.
    editor.call("set_window_visibility", {"title": "Physics", "visible": True, "focus": True})
    editor.wait_frames(8)
    editor.call("imgui_scroll_to_item", {"window": "Physics", "label": "Wind"})
    editor.call("imgui_click", {"window": "Physics", "label": "Wind"})
    editor.wait_frames(4)
    settings = [editor.scene_settings(name) for name in editor.scene_names()]  # the window picks its scene
    pointer  = hold_drag(editor, "Physics", "Gust Wavelength")
    changed  = [editor.scene_settings(name) for name in editor.scene_names()] != settings
    refusal  = scene.refusal("physics_play")
    editor.call("mouse_release", {})
    editor.wait_idle()
    check("controls: a play is refused while a scene setting is held", (pointer is not None) and changed and (cause in str(refusal)), f"{pointer} {changed} {refusal}")

    # A focused text field: the press on Play ends its edit, so Play is drawn enabled.
    editor.call("set_window_visibility", {"title": "Operations", "visible": True, "focus": True})
    editor.wait_frames(8)
    editor.call("imgui_click", {"window": "Operations", "label": "Filter"})
    editor.call("type_text", {"text": "x"})
    editor.wait_frames(3)
    refusal = scene.refusal("physics_play")
    show_viewport(editor, scene.name)
    click_toolbar(editor, window, "##physics_play")
    check("controls: a click on Play ends the edit of a focused text field and plays", (cause in str(refusal)) and (play_state(scene) == "playing"), f"{refusal}, {play_state(scene)}")
    set_operations_filter(editor, "")
    if play_state(scene) == "playing":
        scene.stop("revert")

    # A lightmap bake reads the scene.
    editor.call("lightmap_set_baking", {"enabled": True})
    refusal = scene.refusal("physics_play")
    editor.call("lightmap_set_baking", {"enabled": False})
    check("controls: a play is refused while a lightmap bake runs", "a lightmap bake is running" in str(refusal), f"{refusal}")
    check("controls: after the bake the scene plays", scene.refusal("physics_play") is None)
    scene.stop("revert")
    editor.close(scene.name)


def set_operations_filter(editor, text):
    """Replaces the text of the Operations window's filter and ends its edit."""
    editor.call("set_window_visibility", {"title": "Operations", "visible": True, "focus": True})
    editor.wait_frames(6)
    editor.call("imgui_scroll_to_item", {"window": "Operations", "label": "Filter"})
    editor.call("imgui_click", {"window": "Operations", "label": "Filter"})
    editor.call("key_press", {"key": "a", "modifiers": IMGUI_CTRL})
    editor.call("key_press", {"key": "delete"})
    if text:
        editor.call("type_text", {"text": text})
    editor.call("key_press", {"key": "enter"})
    editor.wait_frames(6)


def run_controls(editor, work, screenshot_dir):
    log_start = len(editor.read_log())
    scene = Scene(editor)
    window = show_viewport(editor, scene.name)
    start = scene.transforms()
    depth = len(editor.call("get_undo_redo_stack")["undo"])

    # The toolbar.
    check("controls: a stopped scene shows Play and no Stop", (toolbar_item(editor, window, "##physics_play") is not None) and (toolbar_item(editor, window, "##physics_stop") is None))
    check("controls: the status bar names no scene while none plays", status_texts(editor) == [], f"{status_texts(editor)}")
    if screenshot_dir:
        editor.call("capture_screenshot", {"path": os.path.join(screenshot_dir, "physics_controls_stopped.png")})
    click_toolbar(editor, window, "##physics_play")
    check("controls: Play starts the play", play_state(scene) == "playing", f"{play_state(scene)}")
    check("controls: the status bar names the playing scene", status_texts(editor) == [f"Physics: {scene.name}"], f"{status_texts(editor)}")
    check("controls: a playing scene shows Stop and Revert and no Play",
          all(toolbar_item(editor, window, suffix) is not None for suffix in ("##physics_stop", "##physics_revert")) and (toolbar_item(editor, window, "##physics_play") is None))
    editor.wait_frames(12)
    if screenshot_dir:
        editor.call("capture_screenshot", {"path": os.path.join(screenshot_dir, "physics_controls_playing.png")})
    click_toolbar(editor, window, "##physics_revert")
    check("controls: Revert ends the play and gives the nodes back", (play_state(scene) == "stopped") and (scene.transforms() == start))
    check("controls: the status bar names no scene after the play", status_texts(editor) == [], f"{status_texts(editor)}")
    check("controls: Revert records nothing", len(editor.call("get_undo_redo_stack")["undo"]) == depth)

    click_toolbar(editor, window, "##physics_play")
    editor.wait_frames(12)
    click_toolbar(editor, window, "##physics_stop")
    check("controls: Stop ends the play and keeps one 'Physics play' entry",
          (play_state(scene) == "stopped") and (len(editor.call("get_undo_redo_stack")["undo"]) == depth + 1), f"{editor.call('get_undo_redo_stack')['undo'][depth:]}")
    editor.call("undo")

    # The keys, with the pointer over the viewport.
    center = [item for item in editor.call("get_imgui_items", {"window": window, "visible_only": False, "limit": 400})["items"] if item.get("height", 0) > 500]
    editor.call("imgui_hover", {"window": window, "id": center[0]["id"]})
    editor.wait_frames(3)
    editor.call("key_press", {"key": "f6", "modifiers": ["ctrl"]})
    editor.wait_frames(3)
    state = scene.call("get_physics_play_state")
    check("controls: Ctrl+F6 starts the play and no game play", (state["state"] == "playing") and (state["player_node_id"] is None), f"{state}")
    editor.wait_frames(12)
    editor.call("key_press", {"key": "f6", "modifiers": ["ctrl"]})
    editor.wait_frames(3)
    check("controls: Ctrl+F6 on a playing scene stops it and keeps the result", (play_state(scene) == "stopped") and (len(editor.call("get_undo_redo_stack")["undo"]) == depth + 1))
    editor.call("undo")
    editor.call("key_press", {"key": "f6", "modifiers": ["ctrl"]})
    editor.wait_frames(12)
    editor.call("key_press", {"key": "f6", "modifiers": ["ctrl", "shift"]})
    editor.wait_frames(3)
    check("controls: Ctrl+Shift+F6 reverts", (play_state(scene) == "stopped") and (scene.transforms() == start) and (len(editor.call("get_undo_redo_stack")["undo"]) == depth))

    # The Physics window shows the same controls.
    editor.call("set_window_visibility", {"title": "Physics", "visible": True, "focus": True})
    editor.wait_frames(8)
    window_items = editor.call("get_imgui_items", {"window": "Physics", "visible_only": False, "limit": 100})["items"]
    play = [item for item in window_items if item.get("label", "") == "Play##physics_play"]
    check("controls: the Physics window shows Play and no other switch", (len(play) == 1) and not any("enabled" in item.get("label", "") for item in window_items), f"{[item.get('label') for item in window_items][:8]}")
    editor.call("imgui_click", {"window": "Physics", "id": play[0]["id"]})
    editor.wait_frames(3)
    check("controls: the Physics window's Play starts the play", play_state(scene) == "playing")
    editor.call("capture_screenshot", {"path": os.path.join(screenshot_dir, "physics_controls_window.png")}) if screenshot_dir else None
    window_items = editor.call("get_imgui_items", {"window": "Physics", "visible_only": False, "limit": 100})["items"]
    revert = [item for item in window_items if item.get("label", "") == "Revert##physics_revert"]
    editor.call("imgui_click", {"window": "Physics", "id": revert[0]["id"]})
    editor.wait_frames(3)
    check("controls: the Physics window's Revert ends the play", (play_state(scene) == "stopped") and (scene.transforms() == start))

    check_disabled_play(editor, work)
    check_held_edits(editor, work)
    editor.close(scene.name)  # a later group looks its rows up by name in any hierarchy

    log = editor.read_log()[log_start:]
    lines = [line for line in log.splitlines() if (("] [W] [" in line) or ("] [E] [" in line)) and ("Used fallback smooth normal" not in line) and ("no bearer token" not in line)]
    check("controls: the group logs no warning or error", lines == [], "; ".join(lines[:3])[:400])


def undo_entries(editor):
    return [str(entry) for entry in editor.call("get_undo_redo_stack")["undo"]]


def drag_property_row(editor, label):
    """Drags the Properties window's row by 60 pixels; returns whether the row was there."""
    items = editor.call("get_imgui_items", {"window": "Properties", "visible_only": False, "limit": 400})["items"]
    rows = [item for item in items if item.get("label", "").lstrip("* ") == label]
    if not rows:
        return False
    editor.call("imgui_scroll_to_item", {"window": "Properties", "id": rows[0]["id"], "align": "center"})
    editor.wait_frames(3)
    row  = [item for item in window_items(editor, "Properties") if item["id"] == rows[0]["id"]][0]
    x, y = row["center_x"], row["center_y"]
    editor.call("mouse_drag", {"from": [x, y], "to": [x + 60.0, y], "frames": 10})
    editor.wait_frames(4)
    return True


def item_values(scene, name, properties):
    listed = scene.call("get_item_properties", item_id=scene.details(name)["id"])["properties"]
    return {entry["name"]: (entry["value"], entry["local"]) for entry in listed if entry["name"] in properties}


def check_gate_edits(editor):
    """Edits that pass the MCP table (the input drivers, drag_selection) and meet the gate at the undo stack."""
    scene  = Scene(editor)
    window = show_viewport(editor, scene.name)
    scene.call("create_light", name="Lamp", type="point", position=[0.0, 5.0, 0.0])
    editor.wait_idle()
    lamp_properties = ("intensity", "range", "color")
    start       = scene.transforms(NODES + ("Shelf", "Floor", "Lamp"))
    lamp        = item_values(scene, "Lamp", lamp_properties)
    undo_before = undo_entries(editor)
    scene.play(4)

    for name, drag in (("Shelf", {"translation": [0.5, 0.0, 0.5]}), ("Floor", {"rotation_axis": [0.0, 1.0, 0.0], "rotation_angle_deg": 20.0}), ("Lamp", {"translation": [1.0, 0.0, 0.0]})):
        scene.call("select_items", paths=[name])
        refusal = editor.refusal("drag_selection", {**drag, "frames": 4, "release": False})
        held    = editor.refusal("drag_selection", {"action": "release"}) is None
        check(f"gate: a drag of {name} does not start during a play", (PROVOKED in str(refusal)) and not held and (scene.transforms((name,))[name] == start[name]), f"{refusal}")

    editor.call("set_window_visibility", {"title": "Properties", "visible": True, "focus": True})
    editor.wait_frames(8)
    for label in ("Range", "Flux (lm)"):  # a stored value, and a computed one that writes the intensity
        dragged = drag_property_row(editor, label)
        check(f"gate: a drag of the Properties row {label} during a play leaves the value as it was",
              dragged and (item_values(scene, "Lamp", lamp_properties) == lamp), f"{lamp} -> {item_values(scene, 'Lamp', lamp_properties)}")

    # A key command and a menu command.
    scene.call("select_items", paths=["Shelf"])
    center = [item for item in editor.call("get_imgui_items", {"window": window, "visible_only": False, "limit": 400})["items"] if item.get("height", 0) > 500]
    editor.call("imgui_hover", {"window": window, "id": center[0]["id"]})
    editor.wait_frames(3)
    log_start = len(editor.read_log())
    editor.call("key_press", {"key": "delete"})
    editor.wait_frames(4)
    log = editor.read_log()[log_start:]
    check("gate: the Delete key during a play deletes nothing and logs the refusal",
          (editor.refusal("get_node_details", {"scene_name": scene.name, "node_name": "Shelf"}) is None) and (PROVOKED in log), log[-200:])
    editor.call("key_press", {"key": "z", "modifiers": ["ctrl"]})
    editor.wait_frames(4)
    check("gate: none of these edits is on the undo stack", undo_entries(editor) == undo_before, f"{undo_entries(editor)[len(undo_before):]}")
    check("gate: the scene still plays", play_state(scene) == "playing")
    scene.stop("revert")
    check("gate: after the revert every node, the light too, is where it was", scene.transforms(NODES + ("Shelf", "Floor", "Lamp")) == start)

    # The same edits run in the stopped scene.
    scene.call("select_items", paths=["Lamp"])
    editor.wait_frames(8)
    for label, name in (("Range", "range"), ("Flux (lm)", "intensity")):
        depth = len(undo_entries(editor))
        drag_property_row(editor, label)
        editor.wait_idle()
        check(f"gate: the same drag of {label} is recorded once no scene plays",
              (item_values(scene, "Lamp", (name,)) != {name: lamp[name]}) and (len(undo_entries(editor)) == depth + 1), f"{undo_entries(editor)[len(undo_before):]}")
    depth = len(undo_entries(editor))
    editor.call("drag_selection", {"translation": [1.0, 0.0, 0.0], "frames": 4})
    check("gate: the same drag of Lamp moves it once no scene plays", (scene.transforms(("Lamp",))["Lamp"] != start["Lamp"]) and (len(undo_entries(editor)) == depth + 1))
    editor.close(scene.name)


def join_slider(editor, scene):
    """Bob on a slider along X, held by the world; turning is locked, which Box3D represents as Jolt does."""
    scene.call("create_physics_joint_settings", name="Slider", limits=[
        {"linear_axes": [True, False, False], "min": -2.0, "max": 2.0}, {"linear_axes": [False, True, True], "min": 0.0, "max": 0.0},
        {"angular_axes": [True, True, True], "min": 0.0, "max": 0.0}])
    editor.wait_idle()
    scene.call("create_joint", node_name="Bob", settings_name="Slider")
    editor.wait_idle()


def check_gate_jointed_drag(editor):
    scene = Scene(editor)
    scene.shape("Bob", [0.4, 0.4, 0.4], [6.0, 3.0, 0.0], "dynamic")
    join_slider(editor, scene)
    start   = scene.transforms(("Bob",))
    entries = undo_entries(editor)
    scene.play(4)
    scene.call("select_items", paths=["Bob"])
    reply = editor.call("drag_selection", {"translation": [1.0, 0.0, 0.0], "frames": 30})
    moved = scene.details("Bob")["world_transform"]["translation"]
    check("gate: a drag of a jointed body during a play pulls it and records nothing",
          reply["released"] and (abs(moved[0] - start["Bob"][2]["translation"][0]) > 0.05) and (undo_entries(editor) == entries), f"{start['Bob'][2]['translation']} -> {moved}")
    stopped = scene.stop("keep")
    kept = scene.transforms(("Bob",))
    check("gate: what the drag did is in the play's kept entry", (len(undo_entries(editor)) == len(entries) + 1) and (kept != start), f"{stopped}")
    editor.call("undo")
    check("gate: the undo of the kept entry takes the drag back", scene.transforms(("Bob",)) == start)
    editor.close(scene.name)


def check_gate_held_work(editor, work):
    """Work that waits for the play's end: the geometry graph a simulated node drives, a terrain solve, a status job."""
    scene = Scene(editor)
    scene.call("create_graph_mesh", name="Follower")
    ids = {}
    for kind in ("mesh_box", "transform_from_node", "output"):
        ids[kind] = editor.call("geometry_graph_add_node", {"type": kind})["id"]
    editor.call("geometry_graph_set_parameter", {"node_id": ids["transform_from_node"], "parameters": {"transform_node": "Box", "space": 1}})
    for source, sink in (("mesh_box", "transform_from_node"), ("transform_from_node", "output")):
        editor.call("geometry_graph_connect", {"source_node_id": ids[source], "sink_node_id": ids[sink]})
    scene.call("create_node", name="Bound")
    editor.wait_idle()
    scene.call("set_node_graph_mesh", node_name="Bound", graph_mesh="Follower")
    editor.call("get_geometry_graph")
    editor.wait_idle()

    def graph_products():
        held = editor.call("get_geometry_graph")["evaluation_held"]
        return held, scene.details("Bound")["subtree_world_aabb"]

    scene.call("terrain_create", name="Ground", region_size=64, position=[100.0, 0.0, 100.0])
    editor.wait_idle()
    scene.call("terrain_generate_texture_coordinates", terrain_name="Ground", method="area_transport", hold=True)
    before = graph_products()
    entries = undo_entries(editor)
    path = os.path.join(work, "other.glb")
    other = create_scene(editor)
    scene.play(12)
    scene.call("terrain_release_texture_coordinates_hold", terrain_name="Ground")
    deadline = time.monotonic() + 120.0
    while (editor.call("get_async_status")["held_operations"] == 0) and (time.monotonic() < deadline):
        pass
    held = graph_products()
    status = editor.call("get_async_status")
    check("gate: the geometry graph of a simulated node is not evaluated during the play",
          (before[0] is False) and (held[0] is True) and (held[1:] == before[1:]) and (before[1] is not None), f"{before} -> {held}")
    check("gate: a terrain solve that ends during the play is held, and nothing else keeps the editor from idle",
          (status["held_operations"] == 1) and (status["queued_operations"] == 0) and status["idle"] and (undo_entries(editor) == entries), f"{status}")
    refusal = editor.refusal("physics_play", {"scene_name": other})
    check("gate: another scene plays beside the held operation", refusal is None, f"{refusal}")
    editor.call("physics_stop", {"scene_name": other, "result": "revert"})
    check("gate: the end of that play leaves the operation held while the first one goes on", editor.call("get_async_status")["held_operations"] == 1)
    refusal = editor.refusal("save_scene", {"scene_name": other, "path": path})
    check("gate: a save of another scene is refused during the play and writes no file", (PROVOKED in str(refusal)) and not os.path.exists(path), f"{refusal}")
    scene.stop("revert")
    editor.wait_idle()
    reverted = graph_products()
    check("gate: after the revert the terrain solve is applied as its own entry", len(undo_entries(editor)) == len(entries) + 1, f"{undo_entries(editor)[len(entries):]}")
    check("gate: after a revert the graph evaluates to what it was", reverted == before)
    scene.play(12)
    scene.stop("keep")
    editor.wait_idle()
    kept = graph_products()
    check("gate: after a keep the graph follows the node to where the play left it", (kept[0] is False) and (kept[1:] != before[1:]), f"{before} -> {kept}")
    editor.save(other, path)
    check("gate: the other scene saves after the play", os.path.exists(path))
    editor.close(other)
    editor.close(scene.name)


def check_gate_two_scenes(editor):
    first, second = Scene(editor), Scene(editor)
    start = (first.transforms(), second.transforms())
    entries = undo_entries(editor)
    for ends_first, ends_last in ((first, second), (second, first)):
        ends_first.play()
        ends_last.play(12)
        ends_first.stop("keep")
        now = undo_entries(editor)[len(entries):]
        check("gate: a play kept while another scene still plays is one 'Physics play' entry",
              (len(now) == 1) and ("Physics play" in now[0]) and (play_state(ends_last) == "playing") and (ends_first.bodies_rest_at_nodes() == []), f"{now}")
        ends_last.stop("revert")
        check("gate: the other play reverts and records nothing", len(undo_entries(editor)) == len(entries) + 1)
        editor.call("undo")
        check("gate: after the undo both scenes are as before", (first.transforms(), second.transforms()) == start)
    for ends_first, ends_last in ((first, second), (second, first)):
        ends_first.play()
        ends_last.play(12)
        ends_first.stop("revert")
        check("gate: a play reverted while another scene still plays records nothing",
              (undo_entries(editor) == entries) and (play_state(ends_last) == "playing"))
        ends_last.stop("revert")
        check("gate: after both reverts both scenes are as before", (first.transforms(), second.transforms()) == start)
    editor.close(first.name)
    editor.close(second.name)


def run_gate(editor, work):
    log_start = len(editor.read_log())
    check_gate_edits(editor)
    check_gate_jointed_drag(editor)
    check_gate_held_work(editor, work)
    check_gate_two_scenes(editor)
    log = editor.read_log()[log_start:]
    lines = [line for line in log.splitlines()
             if (("] [W] [" in line) or ("] [E] [" in line)) and (PROVOKED not in line) and ("Used fallback smooth normal" not in line)]
    check("gate: the group logs no warning or error but the refusals", lines == [], "; ".join(lines[:3])[:400])


def notice_texts(editor, text=PROVOKED):
    """The status bar's refusal of the last action."""
    items = editor.call("get_imgui_items", {"limit": 5000})["items"]
    return [item["label"] for item in items if ("StatusBar" in item.get("window", "")) and (text in item.get("label", ""))]


def tooltip_texts(editor, text):
    items = editor.call("get_imgui_items", {"label_contains": text, "limit": 100})["items"]
    return [item["label"] for item in items if item.get("window", "").startswith("##Tooltip_")]


def wait_tooltip(editor, window, item_id, text):
    """Hovers the item and waits for the tooltip that holds the text; the tooltip comes after ImGui's hover delay."""
    editor.call("imgui_hover", {"window": window, "id": item_id})
    texts    = []
    deadline = time.monotonic() + 30.0
    while (not texts) and (time.monotonic() < deadline):
        editor.wait_frames(2)
        texts = tooltip_texts(editor, text)
    return texts


def window_items(editor, window, **filters):
    return editor.call("get_imgui_items", {"window": window, "visible_only": False, "limit": 2000, **filters})["items"]


def hierarchy_row(editor, name):
    """The Hierarchy row that names the item."""
    def names():
        # A closed scene's window stays listed, inactive.
        windows = [w for w in editor.call("get_imgui_windows")["windows"] if w["name"].startswith("Scene Hierarchy") and w["active"]]
        return [w["name"] for w in sorted(windows, key=lambda w: w["hidden"])]

    def find(window):
        rows = [item for item in window_items(editor, window, label_contains=name) if (item.get("label") == name) and item["status"]["visible"]]
        return (window, rows[0]) if rows else (None, None)
    for window in names():
        found = find(window)
        if found[0] is not None:
            return found
        # A group that ran before may have left another hierarchy in front.
        editor.call("set_window_visibility", {"title": window, "visible": True, "focus": True})
        editor.wait_frames(6)
        found = find(window)
        if found[0] is not None:
            return found
    return None, None


def click_at(editor, item, button="left"):
    editor.call("mouse_click", {"x": item["center_x"], "y": item["center_y"], "button": button})
    editor.wait_frames(4)


def popup_items(editor, prefix):
    items = editor.call("get_imgui_items", {"limit": 400, "label_contains": prefix})["items"]
    return [item for item in items if item.get("window", "").startswith("##Popup") and item.get("label", "").startswith(prefix)]


def check_affordances_gizmo(editor, scene, viewport, stopped_check):
    """A gizmo drag of a plain node: refused with the notice during the play, recorded after it."""
    import level_tools_verify as ltv  # noqa: E402
    start   = scene.transforms(("Shelf",))
    entries = undo_entries(editor)
    log_start = len(editor.read_log())
    ltv.gizmo_drag(editor, viewport, ltv.TRANSLATE_X, [1.0, 0.0, 0.0])
    editor.wait_frames(4)
    log = editor.read_log()[log_start:]
    if stopped_check:
        moved = scene.transforms(("Shelf",)) != start
        check("affordances: the same gizmo drag moves the node and is recorded once no scene plays", moved and (len(undo_entries(editor)) == len(entries) + 1), f"{undo_entries(editor)[len(entries):]}")
        return
    check("affordances: a gizmo drag of a plain node during a play moves nothing and records nothing",
          (scene.transforms(("Shelf",)) == start) and (undo_entries(editor) == entries), f"{scene.transforms(('Shelf',))['Shelf']}")
    check("affordances: the gizmo drag's refusal is logged and in the status bar", (PROVOKED in log) and (len(notice_texts(editor)) == 1), f"{notice_texts(editor)}")
    editor.call("mouse_click", {"x": viewport["x"] + 10.0, "y": viewport["y"] + 10.0})
    editor.wait_frames(4)
    check("affordances: the next press clears the status bar's refusal", notice_texts(editor) == [], f"{notice_texts(editor)}")
    # A controller button, the press of a session without mouse and keyboard: it lets the next refusal log again.
    ltv.gizmo_drag(editor, viewport, ltv.TRANSLATE_X, [1.0, 0.0, 0.0])
    noticed = notice_texts(editor)
    editor.call("inject_input_events", {"events": [{"type": "controller_button", "controller": 0, "button": 0, "value": True, "frame": 0}]})
    editor.wait_frames(4)
    check("affordances: a controller button press clears the status bar's refusal", (len(noticed) == 1) and (notice_texts(editor) == []), f"{noticed} {notice_texts(editor)}")


def check_affordances_properties(editor, scene, stopped_check):
    scene.call("select_items", paths=["Lamp"])
    editor.call("set_window_visibility", {"title": "Properties", "visible": True, "focus": True})
    editor.wait_frames(8)
    before = item_values(scene, "Lamp", ("range", "intensity"))
    entries = undo_entries(editor)
    if stopped_check:
        rows = [item for item in window_items(editor, "Properties") if item.get("label", "").lstrip("* ") == "Range"]
        check("affordances: the Properties row is drawn enabled once no scene plays", bool(rows) and not any(row["status"]["disabled"] for row in rows))
        drag_property_row(editor, "Range")
        editor.wait_idle()
        check("affordances: the Properties row edits once no scene plays", (item_values(scene, "Lamp", ("range",)) != {"range": before["range"]}) and (len(undo_entries(editor)) == len(entries) + 1))
        return
    rows = [item for item in window_items(editor, "Properties") if item.get("label", "").lstrip("* ") == "Range"]
    check("affordances: the Properties rows are drawn disabled during a play", bool(rows) and all(row["status"]["disabled"] for row in rows), f"{[row['status'] for row in rows]}")
    texts = wait_tooltip(editor, "Properties", rows[0]["id"], "the scene is playing")
    check("affordances: a Properties row's tooltip is the refusal", bool(texts), f"{texts}")
    drag_property_row(editor, "Range")
    check("affordances: a drag of the disabled row changes nothing", (item_values(scene, "Lamp", ("range", "intensity")) == before) and (undo_entries(editor) == entries))


def check_affordances_hierarchy(editor, scene, stopped_check):
    window, shelf = hierarchy_row(editor, "Shelf")
    if shelf is None:
        raise RuntimeError("no Hierarchy row for Shelf")
    parent  = scene.details("Shelf")["parent"]
    entries = undo_entries(editor)
    click_at(editor, shelf, "right")
    entries_in_menu = {name: popup_items(editor, name) for name in ("Delete", "Cut", "Duplicate", "Paste")}
    disabled = {name: bool(found) and found[0]["status"]["disabled"] for name, found in entries_in_menu.items()}
    if stopped_check:
        check("affordances: the Hierarchy's Delete, Cut and Duplicate are enabled once no scene plays", all(entries_in_menu[name] and not disabled[name] for name in ("Delete", "Cut", "Duplicate")), f"{disabled}")
        editor.call("key_press", {"key": "escape"})
        editor.wait_frames(3)
        return
    check("affordances: the Hierarchy's Delete, Cut, Duplicate and Paste entries are drawn disabled during a play", all(disabled.values()), f"{disabled}")
    texts = wait_tooltip(editor, entries_in_menu["Delete"][0]["window"], entries_in_menu["Delete"][0]["id"], "the scene is playing")
    check("affordances: the Delete entry's tooltip is the refusal", bool(texts), f"{texts}")
    editor.call("key_press", {"key": "escape"})
    editor.wait_frames(3)
    # A drag of the row onto Floor.
    window, shelf = hierarchy_row(editor, "Shelf")
    _, floor = hierarchy_row(editor, "Floor")
    editor.call("mouse_drag", {"from": [shelf["center_x"], shelf["center_y"]], "to": [floor["center_x"], floor["center_y"]], "frames": 10})
    editor.wait_frames(6)
    check("affordances: a Hierarchy drag during a play reparents nothing and names the refusal in the status bar",
          (scene.details("Shelf")["parent"] == parent) and (undo_entries(editor) == entries) and (len(notice_texts(editor)) == 1), f"{scene.details('Shelf')['parent']} {notice_texts(editor)}")


def check_affordances_undo_key(editor, window):
    entries = undo_entries(editor)
    center  = [item for item in window_items(editor, window) if item.get("height", 0) > 500]
    editor.call("imgui_hover", {"window": window, "id": center[0]["id"]})
    editor.wait_frames(3)
    editor.call("key_press", {"key": "z", "modifiers": ["ctrl"]})
    editor.wait_frames(4)
    check("affordances: the Undo key during a play undoes nothing and names the refusal in the status bar",
          (undo_entries(editor) == entries) and (len(notice_texts(editor)) == 1) and ("Undo" in notice_texts(editor)[0]), f"{notice_texts(editor)}")


# Per window: controls that edit a scene, and controls of the window's own state that stay enabled.
WINDOW_CONTROLS = (
    ("Operations", ("Delete", "Undo", "Redo", "Platonic Solids"), ("Fetch Bistro Scene",)),
    ("Create",     ("Xform",),                                    ("Preview Shape", "Preview Ideal Shape", "Box")),
    ("Lightmap",   ("Cell size (m)", "Start"),                    ("Show tile bounds", "Chart gutter (texels)")),
    ("LOD",        ("Generate for scene",),                       ("Levels", "Ratio")),
    ("Level Kit",  ("Module", "Group Selected"),                  ("Snap To Module", "Support Report")),
)


def named_item(items, label):
    found = ([item for item in items if item.get("label", "") == label] or
             [item for item in items if item.get("label", "").split("##")[0] == label])
    return found[0] if found else None


def check_affordances_windows(editor, stopped_check):
    """The windows' controls that edit are disabled during a play, the others are not."""
    for title, edits, others in WINDOW_CONTROLS:
        editor.call("set_window_visibility", {"title": title, "visible": True, "focus": True})
        editor.wait_frames(8)
        items    = window_items(editor, title)
        statuses = {label: (named_item(items, label) or {}).get("status", {}).get("disabled") for label in edits + others}
        if stopped_check:
            # Delete, Undo and Redo follow the selection and the history.
            enabled = [label for label in (edits[-1],) + others]
            check(f"affordances: {title} window's {', '.join(enabled)} are enabled once no scene plays", all(statuses[label] is False for label in enabled), f"{statuses}")
            continue
        check(f"affordances: {title} window's {', '.join(edits)} are drawn disabled during a play", all(statuses[label] is True for label in edits), f"{statuses}")
        check(f"affordances: {title} window's {', '.join(others)} stay enabled during a play", all(statuses[label] is False for label in others), f"{statuses}")
        item = named_item(items, edits[-1])
        if item is not None:
            editor.call("imgui_scroll_to_item", {"window": title, "id": item["id"], "align": "center"})
        texts = wait_tooltip(editor, title, item["id"], "the scene is playing") if item else []
        check(f"affordances: {title} window's {edits[-1]} carries the refusal as its tooltip", bool(texts), f"{texts}")


def filtered_operation_height(editor):
    """Where the Operations window draws the only operation its filter leaves, below its empty sections."""
    item = named_item(window_items(editor, "Operations"), "Make Raytrace")
    top  = named_item(window_items(editor, "Operations"), "Filter")
    return (item["y"] - top["y"]) if item and top else None


def animation_keys(scene):
    """Per channel of the scene's animation: its key count and the time range."""
    animation = scene.call("get_scene_animations")["animations"][0]
    return [channel["keyframes"] for channel in animation["channels"]], animation["start_time"], animation["end_time"]


def make_animation(editor, scene):
    """A translation clip of Shelf with keys at 0 s and 1 s, shown in the Animation window."""
    scene.call("animation_create_key", items=["Shelf"], properties=["translation"], time=0.0)
    editor.wait_idle()
    scene.call("set_node_transform", node_name="Shelf", translation=[5.0, 1.0, -3.0])
    editor.wait_idle()
    scene.call("animation_create_key", items=["Shelf"], properties=["translation"], time=1.0)
    editor.wait_idle()


def last_key_point(editor, scene):
    """The window point of the X key at 1 s; the window frames all of the translation channel's curves."""
    animation = scene.call("get_scene_animations")["animations"][0]
    channel   = [c["index"] for c in animation["channels"] if c["path"] == "Translation"][0]
    scene.call("set_animation_target", animation=animation["name"], visible_channels=[channel])
    editor.call("set_window_visibility", {"title": "Animation", "visible": True, "focus": True})
    editor.wait_frames(8)
    items  = editor.call("get_imgui_items", {"limit": 5000, "visible_only": False})["items"]
    canvas = max((item for item in items if "curve_pane" in item.get("window", "")), key=lambda item: item["width"] * item["height"])
    # Times 0 - 1 with a margin of 5 %, values -3 - 5 with one of 10 %, under a ruler of 22 pixels.
    return (canvas["x"] + (canvas["width"] * (1.05 / 1.1)), canvas["y"] + canvas["height"] - ((canvas["height"] - 22.0) * (8.8 / 9.6)))


def check_affordances_animation_press(editor, scene):
    """During the play: a click selects the key, a drag of it is refused and keeps the selection."""
    keys   = animation_keys(scene)
    entries = undo_entries(editor)
    x, y   = last_key_point(editor, scene)
    editor.call("mouse_click", {"x": x, "y": y})
    editor.wait_frames(4)
    check("affordances: a click on a key of the Animation window during a play is no refused edit", notice_texts(editor) == [], f"{notice_texts(editor)}")
    log_start = len(editor.read_log())
    editor.call("mouse_drag", {"from": [x, y], "to": [x - 80.0, y + 30.0], "frames": 10})
    editor.wait_frames(4)
    log = editor.read_log()[log_start:]
    check("affordances: a drag of the key during a play moves nothing and names the refusal once",
          (animation_keys(scene) == keys) and (undo_entries(editor) == entries) and (len(notice_texts(editor)) == 1) and (log.count(f"Key drag of '{scene.name}' {PROVOKED}") == 1), f"{keys} -> {animation_keys(scene)}, {notice_texts(editor)}")


def check_affordances_animation_selection(editor, scene):
    """After the stop: the key pressed during the play is still the selected one, and its drag moves it."""
    scene.call("select_items", paths=["Shelf"])
    x, y    = last_key_point(editor, scene)
    keys    = animation_keys(scene)
    entries = undo_entries(editor)
    editor.call("set_window_visibility", {"title": "Properties", "visible": True, "focus": True})
    editor.wait_frames(4)
    editor.call("mouse_wheel", {"x": x - 40.0, "y": y + 60.0, "dy": 0.0})  # the pointer over the canvas, no press
    editor.call("key_press", {"key": "delete"})
    editor.wait_idle()
    deleted = animation_keys(scene)
    shelf = next((node for node in scene.call("get_scene_nodes")["nodes"] if node["name"] == "Shelf"), None)
    check("affordances: deleting an Animation key leaves Shelf selected", shelf is not None and scene.details("Shelf")["selected"])
    check("affordances: the key clicked and dragged during the play is the selected one after it", (sum(deleted[0]) == sum(keys[0]) - 1) and (len(undo_entries(editor)) == len(entries) + 1), f"{keys} -> {deleted}")
    if undo_entries(editor) != entries:
        editor.call("undo")
        editor.wait_idle()
    x, y = last_key_point(editor, scene)
    editor.call("mouse_drag", {"from": [x, y], "to": [x - 80.0, y + 30.0], "frames": 10})
    editor.wait_idle()
    check("affordances: the same drag moves the key once no scene plays", (animation_keys(scene) != keys) and (len(undo_entries(editor)) == len(entries) + 1), f"{keys} -> {animation_keys(scene)}")


def check_affordances_pull(editor):
    """The gizmo pull of a jointed body works during a play and records nothing."""
    import curve_verify as cv  # noqa: E402
    import level_tools_verify as ltv  # noqa: E402
    scene = Scene(editor)
    scene.shape("Bob", [0.4, 0.4, 0.4], [6.0, 3.0, 0.0], "dynamic")
    join_slider(editor, scene)
    viewport = cv.frame_camera(editor, scene.name, [8.0, 5.0, 8.0], [6.0, 3.0, 0.0], [[4.5, 3.0, 0.0], [7.5, 3.0, 0.0], [6.0, 4.5, 0.0]])
    scene.call("select_items", paths=["Bob"])
    cv.choose_move_tool(editor, viewport)
    start   = scene.transforms(("Bob",))
    entries = undo_entries(editor)
    scene.play(4)
    ltv.gizmo_drag(editor, viewport, ltv.TRANSLATE_X, [1.0, 0.0, 0.0])
    moved = scene.details("Bob")["world_transform"]["translation"]
    check("affordances: a gizmo drag of a jointed body during a play pulls it and records nothing",
          (abs(moved[0] - start["Bob"][2]["translation"][0]) > 0.05) and (undo_entries(editor) == entries) and (notice_texts(editor) == []), f"{start['Bob'][2]['translation']} -> {moved} {notice_texts(editor)}")
    scene.stop("revert")
    editor.close(scene.name)


def run_affordances(editor, work, screenshot_dir):
    import curve_verify as cv  # noqa: E402
    log_start = len(editor.read_log())
    scene = Scene(editor)
    scene.call("create_light", name="Lamp", type="point", position=[0.0, 5.0, 0.0])
    editor.wait_idle()
    viewport = cv.frame_camera(editor, scene.name, [8.0, 5.0, 8.0], [4.0, 1.0, -3.0], [[2.5, 1.0, -3.0], [5.5, 1.0, -3.0], [4.0, 2.5, -3.0]])
    window   = show_viewport(editor, scene.name)
    viewport = cv.viewport_of(editor, scene.name)
    scene.call("select_items", paths=["Shelf"])
    make_animation(editor, scene)
    show_viewport(editor, scene.name)
    cv.choose_move_tool(editor, viewport)
    set_operations_filter(editor, "Make Raytrace")
    filtered = filtered_operation_height(editor)
    show_viewport(editor, scene.name)
    start = scene.transforms(NODES + ("Shelf", "Floor", "Lamp"))
    scene.play(4)
    check_affordances_gizmo(editor, scene, viewport, False)
    check_affordances_properties(editor, scene, False)
    check_affordances_hierarchy(editor, scene, False)
    check_affordances_undo_key(editor, window)
    editor.call("set_window_visibility", {"title": "Operations", "visible": True, "focus": True})
    editor.wait_frames(8)
    check("affordances: the blocks whose controls the Operations filter hides take no space during a play",
          (filtered is not None) and (filtered_operation_height(editor) == filtered), f"{filtered} -> {filtered_operation_height(editor)}")
    set_operations_filter(editor, "")
    check_affordances_windows(editor, False)
    check_affordances_animation_press(editor, scene)
    if screenshot_dir:
        scene.call("select_items", paths=["Lamp"])
        editor.wait_frames(8)
        editor.call("capture_screenshot", {"path": os.path.join(screenshot_dir, "affordances_playing.png")})
    noticed = notice_texts(editor)
    scene.stop("revert")
    editor.wait_frames(3)
    check("affordances: the end of the last play clears the status bar's refusal", (len(noticed) == 1) and (notice_texts(editor) == []), f"{noticed} {notice_texts(editor)}")
    check_affordances_animation_selection(editor, scene)
    scene.call("select_items", paths=["Shelf"])  # Group Selected is enabled with a selection
    check_affordances_windows(editor, True)
    check("affordances: after the revert every node is where it was", scene.transforms(NODES + ("Shelf", "Floor", "Lamp")) == start)
    scene.call("select_items", paths=["Shelf"])
    show_viewport(editor, scene.name)
    cv.choose_move_tool(editor, cv.viewport_of(editor, scene.name))
    check_affordances_gizmo(editor, scene, cv.viewport_of(editor, scene.name), True)
    check_affordances_properties(editor, scene, True)
    check_affordances_hierarchy(editor, scene, True)
    editor.close(scene.name)
    check_affordances_pull(editor)
    log = editor.read_log()[log_start:]
    lines = [line for line in log.splitlines()
             if (("] [W] [" in line) or ("] [E] [" in line)) and (PROVOKED not in line) and ("Used fallback smooth normal" not in line)
             and ("Background apply took" not in line)]  # the main-thread time of the Level Kit window's thumbnails depends on the machine's load
    check("affordances: the group logs no warning or error but the refusals", lines == [], "; ".join(lines[:3])[:400])


def motion_mode(scene, name):
    properties = scene.call("get_item_properties", item_name=name)["properties"]
    return {entry["name"]: entry["value"] for entry in properties}.get("Node_physics.motion_mode")


def exclusivity_state(scene, names):
    """What a refused edit leaves as it was."""
    return (scene.transforms(names), {name: motion_mode(scene, name) for name in names}, scene.call("get_scene_animations"), undo_entries(scene.editor))


def press_insert_key(editor, scene, name):
    """Selects the node and presses "+ Key"; the labels of the popup a refusal opens."""
    scene.call("select_items", paths=[name])
    editor.call("set_window_visibility", {"title": "Animation", "visible": True, "focus": True})
    editor.wait_frames(8)
    editor.call("imgui_click", {"window": "Animation", "label": "+ Key"})
    editor.wait_frames(4)
    return [item["label"] for item in editor.call("get_imgui_items", {"limit": 5000})["items"] if item.get("window", "").startswith("##Popup")]


def press_popup_button(editor, label):
    item = popup_items(editor, label)[0]
    click_at(editor, item)
    editor.wait_idle()


def check_exclusivity_insert_key(editor, screenshot_dir):
    scene   = Scene(editor)
    names   = NODES + ("Shelf", "Floor")
    start   = exclusivity_state(scene, names)
    refusal = "'Box' has a rigid body; remove the body to key it"

    labels = press_insert_key(editor, scene, "Box")
    check("exclusivity: + Key on a body keys nothing, makes no animation and offers the removal",
          (exclusivity_state(scene, names) == start) and ("Remove Body and Insert Key" in labels) and ("Cancel" in labels), f"{labels}")
    check("exclusivity: the refusal is in the status bar", len(notice_texts(editor, refusal)) == 1, f"{notice_texts(editor, 'rigid body')}")
    if screenshot_dir:
        editor.call("capture_screenshot", {"path": os.path.join(screenshot_dir, "exclusivity_insert_key.png")})
    press_popup_button(editor, "Cancel")
    check("exclusivity: Cancel changes nothing and the press clears the status bar", (exclusivity_state(scene, names) == start) and (notice_texts(editor, refusal) == []))

    press_insert_key(editor, scene, "Box")
    press_popup_button(editor, "Remove Body and Insert Key")
    keyed      = exclusivity_state(scene, names)
    animations = keyed[2]["animations"]
    check("exclusivity: Remove Body and Insert Key removes the body and keys the node in one entry",
          (motion_mode(scene, "Box") in (None, "None")) and (len(animations) == 1) and (len(animations[0]["channels"]) == 3)
          and (keyed[0] == start[0]) and (len(keyed[3]) == len(start[3]) + 1), f"{motion_mode(scene, 'Box')} {animations} {keyed[3][len(start[3]):]}")
    editor.call("undo")
    editor.wait_idle()
    check("exclusivity: its undo brings the body back and leaves no key", exclusivity_state(scene, names) == start, f"{motion_mode(scene, 'Box')}")
    check("exclusivity: the body is at rest at its node", scene.bodies_rest_at_nodes() == [], f"{scene.bodies_rest_at_nodes()}")
    editor.call("redo")
    editor.wait_idle()
    check("exclusivity: the redo gives the keyed node again", exclusivity_state(scene, names) == keyed)
    editor.call("undo")
    editor.wait_idle()

    # The chain: a node with a body, a plain one and another body below it.
    labels = press_insert_key(editor, scene, "Chain Top")
    check("exclusivity: + Key above a second body offers the removal of both", "Remove 2 Bodies and Insert Key" in labels, f"{labels}")
    press_popup_button(editor, "Remove 2 Bodies and Insert Key")
    modes = [motion_mode(scene, name) for name in ("Chain Top", "Chain Bottom")]
    check("exclusivity: both bodies are gone in one entry", all(mode in (None, "None") for mode in modes) and (len(undo_entries(editor)) == len(start[3]) + 1), f"{modes}")
    editor.call("undo")
    editor.wait_idle()
    check("exclusivity: its undo gives both back", exclusivity_state(scene, names) == start)

    scene.call("set_item_property", item_name="Shelf", property="Character.kind", value="bot")
    editor.wait_idle()
    labels = press_insert_key(editor, scene, "Shelf")
    check("exclusivity: + Key on a character offers no removal", (len(notice_texts(editor, "'Shelf' is a character")) == 1) and ("Cancel" in labels) and not any("Insert Key" in label for label in labels), f"{labels}")
    press_popup_button(editor, "Cancel")
    editor.close(scene.name)


def check_exclusivity_edits(editor):
    """Edits of the user interface that would bring a body to a keyed node: each drops its operation."""
    scene = Scene(editor)
    scene.call("animation_create_key", items=["Shelf"], properties=["translation"], time=0.0)
    editor.wait_idle()
    names = NODES + ("Shelf",)
    start = exclusivity_state(scene, names)
    window, box = hierarchy_row(editor, "Box")
    shelf = named_item(window_items(editor, window), "Shelf")
    editor.call("mouse_drag", {"from": [box["center_x"], box["center_y"]], "to": [shelf["center_x"], shelf["center_y"]], "frames": 10})
    editor.wait_frames(6)
    moves = "'Box' has a rigid body and 'Animation' moves 'Shelf'; 'Box' cannot go below 'Shelf'"
    check("exclusivity: a Hierarchy drag of a body under a keyed node moves nothing and names the refusal",
          (exclusivity_state(scene, names) == start) and (len(notice_texts(editor, moves)) == 1), f"{scene.details('Box')['parent']} {notice_texts(editor, 'rigid body')}")

    scene.call("create_shape", shape="box", name="Plate", position=[6.0, 1.0, 0.0], motion_mode="none")
    scene.call("level_place_pieces", pieces=[{"shape": "nature.grass_tuft", "position": [0.0, 0.0, 8.0], "name": "Tuft"}])
    editor.wait_idle()
    for name in ("Plate", "Tuft"):
        scene.call("animation_create_key", items=[name], properties=["translation"], time=0.0)
        editor.wait_idle()
    names += ("Plate", "Tuft")
    start = exclusivity_state(scene, names)
    # A geometry graph whose baked output has a body gives it to the node that is bound to it, in the write itself.
    scene.call("create_graph_mesh", name="Solid")
    ids = {kind: editor.call("geometry_graph_add_node", {"type": kind})["id"] for kind in ("mesh_box", "output")}
    editor.call("geometry_graph_connect", {"source_node_id": ids["mesh_box"], "sink_node_id": ids["output"]})
    editor.call("geometry_graph_set_parameter", {"node_id": ids["output"], "parameters": {"physics": True}})
    scene.call("create_node", name="Bound", position=[-6.0, 1.0, 0.0])
    editor.wait_idle()
    scene.call("set_node_graph_mesh", node_name="Bound", graph_mesh="Solid")
    editor.call("get_geometry_graph")
    editor.wait_idle()
    start = exclusivity_state(scene, names)
    scene.call("set_item_property", item_name="Shelf", property="Geometry_graph_mesh.graph_mesh", value="Solid")
    editor.wait_frames(8)
    bound = "'Shelf' is animated by 'Animation'; remove its channels to give 'Shelf' a rigid body"
    check("exclusivity: the binding of a graph with a body to a keyed node is taken back and names the refusal",
          (motion_mode(scene, "Bound") == "Static") and (exclusivity_state(scene, names) == start) and (len(notice_texts(editor, bound)) == 1),
          f"{motion_mode(scene, 'Bound')} {motion_mode(scene, 'Shelf')} {notice_texts(editor, 'rigid body')} {undo_entries(editor)[len(start[3]):]}")

    # The merged node takes the sources' bodies as one; the last item is the one that stays.
    scene.call("select_items", paths=["Box", "Plate"])
    editor.wait_frames(4)
    scene.call("Geometry.Merge")
    editor.wait_idle()
    merged = "'Plate' is animated by 'Animation'; remove its channels to give 'Plate' a rigid body"
    check("exclusivity: Merge of a body onto a keyed mesh merges nothing and names the refusal",
          (exclusivity_state(scene, names) == start) and (len(notice_texts(editor, merged)) == 1), f"{notice_texts(editor, 'rigid body')} {undo_entries(editor)[len(start[3]):]}")

    refusal = scene.refusal("level_replace_pieces", node_ids=[scene.details("Tuft")["id"]], shape="nature.rock")
    check("exclusivity: Replace of a keyed kit piece without a body by a shape with one is refused whole",
          ("'Tuft' is animated by 'Animation'" in str(refusal)) and (exclusivity_state(scene, names) == start), f"{refusal}")
    editor.close(scene.name)


def check_exclusivity_file(editor, work):
    """A file with a body and a channel on one node, as another program writes it: nothing is dropped."""
    scene = Scene(editor)
    scene.call("animation_create_key", items=["Shelf"], properties=["translation"], time=0.0)
    editor.wait_idle()
    path = os.path.join(work, "conflict.gltf")
    editor.save(scene.name, path)
    start = scene.transforms(("Box",))
    editor.close(scene.name)
    with open(path, "r", encoding="utf-8") as file:
        document = json.load(file)
    index = [node.get("name") for node in document["nodes"]].index("Box")
    document["animations"][0]["channels"][0]["target"]["node"] = index
    with open(path, "w", encoding="utf-8") as file:
        json.dump(document, file)

    def targets():
        return [channel["target"] for channel in scene.call("get_scene_animations")["animations"][0]["channels"]]

    scene.name = editor.load(path)
    check("exclusivity: a file with a body and a channel on one node loads whole",
          (motion_mode(scene, "Box") == "Dynamic") and (targets() == ["Box"]) and (scene.transforms(("Box",)) == start), f"{motion_mode(scene, 'Box')} {targets()}")
    scene.call("reparent_item", item_name="Box", parent_name="Shelf")
    editor.wait_idle()
    check("exclusivity: a move that adds no animated node above the body runs", scene.details("Box")["parent"] == "Shelf")
    refusal = scene.refusal("animation_create_key", items=["Box"])
    check("exclusivity: a key on it is refused", "'Box' has a rigid body" in str(refusal), f"{refusal}")
    editor.close(scene.name)


def write_conflict_file(directory):
    """A foreign glTF, written here: "Hit" has a dynamic body and a translation channel, "Carrier" a translation channel above the static body of
    "Load"; "Clip" holds both."""
    values = [0.0, 1.0] + [1.0, 2.0, 3.0] + [4.0, 6.0, 3.5]
    with open(os.path.join(directory, "both.bin"), "wb") as file:
        file.write(struct.pack(f"<{len(values)}f", *values))
    body = {"collider": {"geometry": {"shape": 0}}}
    document = {
        "asset": {"version": "2.0"},
        "extensionsUsed": ["KHR_implicit_shapes", "KHR_physics_rigid_bodies"],
        "extensions": {"KHR_implicit_shapes": {"shapes": [{"type": "box", "box": {"size": [1.0, 1.0, 1.0]}}]}},
        "scene": 0,
        "scenes": [{"nodes": [0, 1]}],
        "nodes": [
            {"name": "Hit", "translation": [0.1, 2.3, -0.7], "extensions": {"KHR_physics_rigid_bodies": {**body, "motion": {"mass": 2.5}}}},
            {"name": "Carrier", "translation": [5.0, 1.0, 0.3], "children": [2]},
            {"name": "Load", "translation": [0.0, 1.1, 0.0], "extensions": {"KHR_physics_rigid_bodies": body}},
        ],
        "buffers": [{"uri": "both.bin", "byteLength": 4 * len(values)}],
        "bufferViews": [{"buffer": 0, "byteLength": 4 * len(values)}],
        "accessors": [{"bufferView": 0, "componentType": 5126, "count": 2, "type": "SCALAR", "min": [0.0], "max": [1.0]},
                      {"bufferView": 0, "byteOffset": 8, "componentType": 5126, "count": 2, "type": "VEC3"}],
        "animations": [{"name": "Clip", "samplers": [{"input": 0, "output": 1}] * 2,
                        "channels": [{"sampler": index, "target": {"node": index, "path": "translation"}} for index in (0, 1)]}],
    }
    path = os.path.join(directory, "both.gltf")
    with open(path, "w", encoding="utf-8") as file:
        json.dump(document, file)
    return path


def conflict_warnings(editor, log_start):
    """The log's lines that report a conflict, without their prefix."""
    return [line[line.index("'"):] for line in editor.read_log()[log_start:].splitlines()
            if ("] [W] [" in line) and ("animated by" in line or "moved by" in line)]


def conflict_texts(scene):
    return [conflict["text"] for conflict in scene.call("get_physics_play_state")["conflicts"]]


class Loaded_scene(Scene):
    """A scene that a file brought."""

    def __init__(self, editor, name):
        self.editor = editor
        self.name = name


HIT_TEXT  = "'Hit' has a rigid body and is animated by 'Clip'"
LOAD_TEXT = "'Load' has a rigid body and is below 'Carrier', which is moved by 'Clip'"
REFUSED_2 = "2 nodes are both animated and physics-bound; resolve them under Conflicts in the Physics window"
REFUSED_1 = "1 node is both animated and physics-bound; resolve it under Conflicts in the Physics window"


def hover_viewport(editor, window):
    center = [item for item in window_items(editor, window) if item.get("height", 0) > 500]
    editor.call("imgui_hover", {"window": window, "id": center[0]["id"]})
    editor.wait_frames(4)


def show_physics_window(editor, window):
    """The Physics window, showing the scene of the viewport the pointer was in last, tall enough for every row of the list."""
    hover_viewport(editor, window)
    editor.call("set_window_visibility", {"title": "Physics", "visible": True, "focus": True})
    editor.wait_frames(6)

    def rectangle():
        found = [w for w in editor.call("get_imgui_windows")["windows"] if w["name"].startswith("Physics") and ("/" not in w["name"])][0]
        return found["x"], found["y"], found["width"], found["height"]
    x, y, width, height = rectangle()
    if height < 300:
        editor.call("mouse_drag", {"from": [x + (0.5 * width), y - 2], "to": [x + (0.5 * width), y - 402], "frames": 10})
        editor.wait_frames(6)
    if rectangle()[3] < 300:
        raise RuntimeError(f"the Physics window did not grow: {rectangle()}")


def check_conflicts_window(editor, work, screenshot_dir):
    """A foreign file opened as a scene: the report, the Play control and the Physics window's list with its two buttons."""
    log_start = len(editor.read_log())
    scene = Loaded_scene(editor, editor.open_foreign(write_conflict_file(work)))
    editor.wait_frames(4)
    name  = scene.name
    check("conflicts: the open logs one warning per node", conflict_warnings(editor, log_start) == [f"'{name}': {HIT_TEXT}", f"'{name}': {LOAD_TEXT}"],
          f"{conflict_warnings(editor, log_start)}")
    check("conflicts: the status bar has one line with the count", notice_texts(editor, "does not play") == [f"'{name}' does not play: {REFUSED_2}"],
          f"{notice_texts(editor, 'play')}")
    check("conflicts: the play state lists both", conflict_texts(scene) == [HIT_TEXT, LOAD_TEXT], f"{conflict_texts(scene)}")

    window = show_viewport(editor, name)
    play   = toolbar_item(editor, window, "##physics_play")
    check("conflicts: Play is disabled with the refusal as its tooltip", play["status"]["disabled"] and (wait_tooltip(editor, window, play["id"], REFUSED_2) == [REFUSED_2]), f"{play}")

    show_physics_window(editor, window)
    names = ("Hit", "Carrier", "Load")
    start = exclusivity_state(scene, names)

    def buttons(label):
        return [item for item in window_items(editor, "Physics") if item.get("label") == label]

    def rows():
        return [item["label"] for item in window_items(editor, "Physics") if "has a rigid body" in item.get("label", "")]

    def press(label, row):
        editor.call("imgui_click", {"window": "Physics", "id": buttons(label)[row]["id"]})
        editor.wait_idle()
        editor.wait_frames(3)

    check("conflicts: the Physics window lists both with the two buttons each", (rows() == [HIT_TEXT, LOAD_TEXT]) and (len(buttons("Remove Body")) == 2) and (len(buttons("Remove Channels")) == 2),
          f"{rows()}")
    if screenshot_dir:
        editor.call("capture_screenshot", {"path": os.path.join(screenshot_dir, "conflicts.png")})

    log_start = len(editor.read_log())
    press("Remove Channels", 0)
    removed = exclusivity_state(scene, names)
    targets = [channel["target"] for channel in removed[2]["animations"][0]["channels"]]
    check("conflicts: Remove Channels takes the node's channel in one entry and its row out of the list",
          (targets == ["Carrier"]) and (removed[:2] == start[:2]) and (len(removed[3]) == len(start[3]) + 1) and (rows() == [LOAD_TEXT]), f"{targets} {rows()}")
    press("Remove Body", 0)
    check("conflicts: Remove Body takes the other body, and the list is gone", (motion_mode(scene, "Load") in (None, "None")) and (rows() == []) and (conflict_texts(scene) == []), f"{rows()}")
    check("conflicts: a resolution reports nothing", conflict_warnings(editor, log_start) == [])
    check("conflicts: Play is enabled again", not toolbar_item(editor, window, "##physics_play")["status"]["disabled"])
    for _ in range(2):
        editor.call("undo")
        editor.wait_idle()
    editor.wait_frames(3)
    check("conflicts: two undos bring both back as they were", (exclusivity_state(scene, names) == start) and (rows() == [HIT_TEXT, LOAD_TEXT]), f"{rows()}")
    check("conflicts: Play is disabled again", toolbar_item(editor, window, "##physics_play")["status"]["disabled"])

    # Renamed, the row follows.
    scene.call("set_item_property", item_name="Carrier", property="name", value="Crane")
    editor.wait_idle()
    editor.wait_frames(3)
    check("conflicts: the rows show the present names", rows() == [HIT_TEXT, LOAD_TEXT.replace("Carrier", "Crane")], f"{rows()}")
    editor.call("undo")
    editor.wait_idle()

    # Another scene's play: the buttons edit, so they are disabled like every edit.
    other = Scene(editor)
    other.play(2)
    show_physics_window(editor, show_viewport(editor, name))
    disabled = buttons("Remove Body") + buttons("Remove Channels")
    check("conflicts: while another scene plays the buttons are disabled", (len(disabled) == 4) and all(item["status"]["disabled"] for item in disabled), f"{[item['status'] for item in disabled]}")
    other.stop("revert")
    editor.close(other.name)
    return scene


def check_conflicts_playback_and_ends(editor, work, scene):
    """The stopped scene's animation plays over the conflicts; a save writes both sides; a close has nothing to wait for."""
    names = ("Hit", "Carrier", "Load")
    start = scene.transforms(names)
    scene.call("animation_playback", animation="Clip", action="play")
    editor.wait_frames(20)
    scene.call("animation_playback", animation="Clip", action="pause")
    editor.wait_frames(3)
    shown   = scene.transforms(names)
    strayed = scene.bodies_rest_at_nodes(("Hit", "Load"))
    check("conflicts: the animation plays and the bodies follow",
          (shown["Hit"] != start["Hit"]) and (shown["Load"][2] != start["Load"][2]) and (strayed == []), f"{strayed}")
    editor.call("animation_playback", {"action": "stop"})
    editor.wait_frames(3)
    check("conflicts: its stop leaves the authored transforms and the bodies at their nodes",
          (scene.transforms(names) == start) and (scene.bodies_rest_at_nodes(("Hit", "Load")) == []), f"{scene.bodies_rest_at_nodes(('Hit', 'Load'))}")
    refusal = scene.refusal("physics_stop", result="revert")
    check("conflicts: physics_stop finds no play", "is not playing" in str(refusal), f"{refusal}")

    path = os.path.join(work, "both_saved.gltf")
    editor.save(scene.name, path)
    editor.close(scene.name)
    with open(path, "r", encoding="utf-8") as file:
        document = json.load(file)
    nodes    = {node.get("name"): node for node in document["nodes"]}
    channels = [(document["nodes"][channel["target"]["node"]]["name"], channel["target"]["path"]) for channel in document["animations"][0]["channels"]]
    check("conflicts: the save writes both sides", channels == [("Hit", "translation"), ("Carrier", "translation")]
          and all("KHR_physics_rigid_bodies" in nodes[name].get("extensions", {}) for name in ("Hit", "Load"))
          and all(abs(a - b) < 1e-6 for a, b in zip(nodes["Hit"]["translation"], [0.1, 2.3, -0.7])), f"{channels}")
    log_start = len(editor.read_log())
    loaded = Loaded_scene(editor, editor.load(path))
    editor.wait_frames(3)
    check("conflicts: the saved scene opens with the same report", (conflict_texts(loaded) == [HIT_TEXT, LOAD_TEXT]) and (len(conflict_warnings(editor, log_start)) == 2)
          and (len(notice_texts(editor, "does not play")) == 1), f"{conflict_texts(loaded)} {conflict_warnings(editor, log_start)}")
    editor.close(loaded.name)


def check_conflicts_prefab(editor, work):
    """A body inside a prefab instance: reported when the prefab's reload brings it, removed only through the animation's side."""
    path   = os.path.join(work, "part.gltf")
    prefab = Scene(editor)
    prefab.call("delete_nodes", names=["Floor", "Chain Top", "Shelf"])
    editor.wait_idle()
    prefab.call("create_shape", shape="box", size=[0.5, 0.5, 0.5], position=[2.0, 3.0, 0.0], motion_mode="none", name="Plain")
    editor.wait_idle()
    prefab.call("delete_nodes", names=["Box"])
    editor.wait_idle()
    editor.save(prefab.name, path)
    prefab.call("create_physics_body", node_name="Plain", motion_mode="static", shape="box")
    editor.wait_idle()
    with_body = os.path.join(work, "part_with_body.gltf")
    editor.save(prefab.name, with_body)
    editor.close(prefab.name)

    scene = Scene(editor)
    scene.call("instantiate_prefab", path=path, position=[0.0, 2.0, 5.0])
    editor.wait_idle()
    part     = [node for node in scene.call("get_scene_nodes")["nodes"] if node["name"] == "Plain"][0]
    carrier  = scene.call("get_node_details", node_id=part["id"])["parent"]
    while "part" not in carrier.lower():
        carrier = scene.details(carrier)["parent"]
    scene.call("animation_create_key", items=[carrier], properties=["translation"], time=0.0)
    editor.wait_idle()
    check("conflicts: an instance without a body is in none", conflict_texts(scene) == [], f"{conflict_texts(scene)}")

    for source in (with_body, os.path.splitext(with_body)[0] + ".bin"):
        if os.path.exists(source):
            shutil.copyfile(source, source.replace("part_with_body", "part"))
    with open(path, "r", encoding="utf-8") as file:
        text = file.read()
    with open(path, "w", encoding="utf-8") as file:
        file.write(text.replace("part_with_body", "part"))
    log_start = len(editor.read_log())
    editor.call("reload_prefab", {"path": path})
    editor.wait_idle()
    editor.wait_frames(3)
    conflicts = scene.call("get_physics_play_state")["conflicts"]
    expected  = f"'Plain' has a rigid body and is below '{carrier}', which is moved by 'Animation'"
    check("conflicts: the reload of the prefab reports the body it brought", ([conflict["text"] for conflict in conflicts] == [expected])
          and (conflict_warnings(editor, log_start) == [f"'{scene.name}': {expected}"]) and (len(notice_texts(editor, REFUSED_1)) == 1), f"{conflicts}")
    refusal = scene.refusal("resolve_physics_conflict", node_id=conflicts[0]["node_id"], remove="physics")
    check("conflicts: a body of a prefab instance is removed in its file", ("'Plain' is a part of the prefab instance" in str(refusal)) and ("part.gltf" in str(refusal))
          and (str(conflicts[0]["remove_physics_refusal"]) in str(refusal)), f"{refusal}")
    scene.call("resolve_physics_conflict", node_id=conflicts[0]["node_id"], remove="channels")
    editor.wait_idle()
    check("conflicts: the instance's channels can be removed, and the scene plays", (conflict_texts(scene) == []) and (scene.play(2)["state"] == "playing"), f"{conflict_texts(scene)}")
    scene.stop("revert")
    editor.close(scene.name)


def run_exclusivity(editor, work, screenshot_dir):
    log_start = len(editor.read_log())
    check_exclusivity_insert_key(editor, screenshot_dir)
    check_exclusivity_edits(editor)
    check_exclusivity_file(editor, work)
    scene = check_conflicts_window(editor, work, screenshot_dir)
    check_conflicts_playback_and_ends(editor, work, scene)
    check_conflicts_prefab(editor, work)
    log = editor.read_log()[log_start:]
    expected = ("rigid body", "is a character", "Used fallback smooth normal", "Background apply took")
    lines = [line for line in log.splitlines() if (("] [W] [" in line) or ("] [E] [" in line)) and not any(text in line for text in expected)]
    check("exclusivity: the group logs no warning or error but the refusals", lines == [], "; ".join(lines[:3])[:400])


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--editor", default=None)
    parser.add_argument("--cwd", default=None, help="the editor's working directory (config/, res/, logs/); the repository root by default")
    parser.add_argument("--only-default", action="store_true", help="run only the default group")
    parser.add_argument("--only-ends", action="store_true", help="run only the ends group")
    parser.add_argument("--only-bodies", action="store_true", help="run only the bodies group")
    parser.add_argument("--only-controls", action="store_true", help="run only the controls group")
    parser.add_argument("--only-gate", action="store_true", help="run only the gate group")
    parser.add_argument("--only-affordances", action="store_true", help="run only the affordances group")
    parser.add_argument("--only-exclusivity", action="store_true", help="run only the exclusivity group")
    parser.add_argument("--screenshot-dir", default=None, help="where the controls group writes its screenshots")
    args = parser.parse_args()

    work = os.path.realpath(tempfile.mkdtemp(prefix="physics_play_verify_"))
    editor = None
    try:
        editor = Editor(args.editor or editor_build.default_editor(), workdir=args.cwd)
        run_all = not (args.only_default or args.only_ends or args.only_bodies or args.only_controls or args.only_gate or args.only_affordances or args.only_exclusivity)
        if run_all or args.only_default:
            run_default(editor, work)
        if run_all or args.only_ends:
            run_ends(editor, work)
        if run_all or args.only_bodies:
            run_bodies(editor, work)
        if run_all or args.only_controls:
            run_controls(editor, work, args.screenshot_dir)
        if run_all or args.only_gate:
            run_gate(editor, work)
        if run_all or args.only_affordances:
            run_affordances(editor, work, args.screenshot_dir)
        if run_all or args.only_exclusivity:
            run_exclusivity(editor, work, args.screenshot_dir)
    finally:
        if editor is not None:
            editor.stop()
        shutil.rmtree(work, ignore_errors=True)

    failed = [label for label, ok in RESULTS if not ok]
    print(f"{len(RESULTS) - len(failed)} / {len(RESULTS)} checks passed", flush=True)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
