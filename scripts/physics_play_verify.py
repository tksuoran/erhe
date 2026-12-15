#!/usr/bin/env python3
"""Verify the physics play of a scene (doc/editor/physics.md "Play").

Launches a headless editor through prepared_asset_verify.Editor (deterministic clock, default layout, stopped by its
own pid) and checks over MCP. Every wait reads a reply; nothing sleeps. Transforms are compared as the exact values of
their floats.

- ends: a scene with a static floor, a dynamic box over it and a body - plain node - body chain, its simulation setting
  off. A revert gives every node back bit for bit and leaves the undo stack, the prepared status and the assets' dirty
  flags as they were; a body asleep before a play falls in it, in the
  first play and in the next one after a revert; a keep records one
  "Physics play" entry whose undo and redo give both states exactly with the bodies at rest at their nodes; a save is
  refused during a play; a node reparented or deleted during a play, for both ends; a held physics_drag ends with the
  play and stays held when a second start is refused; a scene closed while it plays, with a player and without one, ends
  its play in the close and leaves nothing behind.

- controls: the viewport toolbar's Play, Stop and Revert clicked through imgui_click, Ctrl+F6 and Ctrl+Shift+F6 pressed
  over the viewport (Ctrl+F6 starts no game play), the state read through get_physics_play_state and the undo stack, the
  Physics window's controls, the status bar's text of a playing and a stopped scene, and the disabled Play of a scene
  without a physics world with its refusal as the tooltip. --screenshot-dir adds screenshots for a person to look at.

Usage: python3 scripts/physics_play_verify.py [--editor <binary>] [--cwd <working directory>] [--only-ends] [--only-controls]
       [--screenshot-dir <directory>]
"""

import argparse
import json
import os
import shutil
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import editor_build  # noqa: E402
from prepared_asset_verify import RESULTS, Editor, check  # noqa: E402

NODES  = ("Box", "Chain Top", "Chain Link", "Chain Bottom")
BODIES = ("Box", "Chain Top", "Chain Bottom")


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
        self.call("toggle_physics", enabled=False)
        self.shape("Floor", [20.0, 1.0, 20.0], [0.0, -0.5, 0.0], "static")
        self.shape("Box", [0.5, 0.5, 0.5], [2.0, 1.1, 0.4], "dynamic")
        self.shape("Chain Top", [0.5, 0.5, 0.5], [-2.0, 2.0, 0.0], "dynamic")
        self.call("create_node", name="Chain Link", parent_node_name="Chain Top", position=[-0.5, 2.0, 0.0])
        editor.wait_idle()
        self.call("set_node_transform", node_name="Chain Link", rotation_xyzw=[0.0, 0.3826834, 0.0, 0.9238795])
        self.shape("Chain Bottom", [0.5, 0.5, 0.5], [0.5, 2.3, 0.0], "dynamic", parent_node_name="Chain Link")
        # A holder elsewhere, for the edits during a play.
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
    editor.wait_frames(64)  # the scene-close watchdog reports 60 idle frames after the close
    log   = editor.read_log()[start:]
    ended = log.find(f"play of '{name}' abandoned after")
    check(f"{label} ends its play in the close", 0 <= ended < log.find(f"Closed scene '{name}'"), f"at {ended}")
    check(f"{label} is released", "scene-close leak" not in log)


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
    job = editor.client.save("save_scene", {"scene_name": scene.name, "path": path})
    check("ends: a save during the play is refused and writes no file",
          (job.get("state") == "failed") and ("the scene is playing" in job.get("error", "")) and not os.path.exists(path), f"{job.get('error')}")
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

    # Edits during a play (until the gate refuses them).
    scene.play(12)
    scene.call("reparent_item", item_name="Box", parent_name="Shelf")
    scene.call("delete_nodes", names=["Chain Bottom"])
    editor.wait_idle()
    scene.stop("revert")
    box_now = scene.details("Box")["world_transform"]["translation"]
    check("ends: a revert puts a node reparented during the play at its place before it",
          max(abs(a - b) for a, b in zip(box_now, start["Box"][2]["translation"])) < 1e-4, f"{box_now}")
    editor.call("undo")
    editor.wait_idle()
    check("ends: a revert and an undo give a node deleted during the play back bit for bit", scene.transforms(("Chain Bottom",))["Chain Bottom"] == start["Chain Bottom"])
    editor.call("undo")
    editor.wait_idle()

    depth = len(editor.call("get_undo_redo_stack")["undo"])
    scene.play(12)
    scene.call("reparent_item", item_name="Box", parent_name="Shelf")
    editor.wait_idle()
    stopped = scene.stop("keep")
    entries = [str(entry) for entry in editor.call("get_undo_redo_stack")["undo"][depth:]]
    check("ends: a keep leaves a node reparented during the play to the entry of its reparent",
          (len(entries) == 2) and (stopped["changed_node_count"] == 2) and ("Physics play" in entries[1]), f"{stopped} {entries}")
    editor.call("undo", {"count": 2})
    editor.wait_idle()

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
    provoked = "refused: the scene is playing; stop or revert the play first"
    lines = [line for line in log[log_start:].splitlines()
             if (("] [W] [" in line) or ("] [E] [" in line)) and (provoked not in line) and ("Used fallback smooth normal" not in line)]
    check("ends: the group logs no warning or error", lines == [], "; ".join(lines[:3])[:400])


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
    check("controls: the Physics window shows Play", len(play) == 1, f"{[item.get('label') for item in window_items][:8]}")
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

    log = editor.read_log()[log_start:]
    lines = [line for line in log.splitlines() if (("] [W] [" in line) or ("] [E] [" in line)) and ("Used fallback smooth normal" not in line) and ("no bearer token" not in line)]
    check("controls: the group logs no warning or error", lines == [], "; ".join(lines[:3])[:400])


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--editor", default=None)
    parser.add_argument("--cwd", default=None, help="the editor's working directory (config/, res/, logs/); the repository root by default")
    parser.add_argument("--only-ends", action="store_true", help="run only the ends group")
    parser.add_argument("--only-controls", action="store_true", help="run only the controls group")
    parser.add_argument("--screenshot-dir", default=None, help="where the controls group writes its screenshots")
    args = parser.parse_args()

    work = os.path.realpath(tempfile.mkdtemp(prefix="physics_play_verify_"))
    editor = None
    try:
        editor = Editor(args.editor or editor_build.default_editor(), workdir=args.cwd)
        if not args.only_controls:
            run_ends(editor, work)
        if not args.only_ends:
            run_controls(editor, work, args.screenshot_dir)
    finally:
        if editor is not None:
            editor.stop()
        shutil.rmtree(work, ignore_errors=True)

    failed = [label for label, ok in RESULTS if not ok]
    print(f"{len(RESULTS) - len(failed)} / {len(RESULTS)} checks passed", flush=True)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
