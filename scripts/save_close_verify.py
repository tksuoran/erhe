#!/usr/bin/env python3
"""Close and Exit with Save, when the save leaves something out (doc/editor/operations.md "Unsaved changes").

In the groups close and exit the save's part that fails is the terrain container beside the scene file, each checked
with a container of another scene (the store is refused) and with a read-only one (the store fails):

  close  Close, then Save: the scene stays with its stroke and its unsaved mark, and the status bar has the reason; an
         undo to the state before the edit does not take the mark away; Don't Save closes; once the cause is gone,
         Close asks again, Save closes the scene, and the file opens with the stroke
  exit   the same with File > Exit and a second changed scene: Save All keeps the editor and both scenes; once the
         cause is gone, Exit asks again, Save ends the editor with exit code 0, and both files open with their edits
  shape  the part that fails is the file of a kit shape whose graph has unsaved edits, read-only here: Close, then Exit,
         keep the scene and the edits with the reason in the status bar; once the file can be written, each asks again,
         Save writes the graph and goes on, and the scene opens with the piece as it was edited
  usd    a USD scene with curves, which its file cannot hold: a plain save warns and asks nothing; Close and Exit ask
         after their save, Exit once for all scenes; Keep Open keeps the scenes, the other answer goes on; the question
         comes too for a scene that is saved and unchanged, and after Don't Save; a long list is shortened; a USD scene
         that loses nothing, or that is only opened, closes and exits without the question; locks and other flags of
         the user come back, on an item of the scene and in an instance

    py -3 scripts/save_close_verify.py [--editor <path>] [--only-close] [--only-exit] [--only-shape] [--only-usd]

Launches headless editors of its own. One PASS/FAIL line per check; exit code 1 when any check fails.
"""

import argparse
import os
import shutil
import stat
import sys
import tempfile
import time

import editor_build
import kit_shape_files_verify as shape_files
import kit_shape_graph_verify as shapes
import prepared_asset_verify as pav
import terrain_verify as terrain
from erhe_mcp import print_skips, skip
from prepared_asset_verify import Editor, check
from verify_window_layout import Window_layout

CLOSE_TITLE = "Save changes before closing?"
EXIT_TITLE  = "Save changes before exiting?"
CLOSE_LOST  = "Close without what the file cannot hold?"
EXIT_LOST   = "Exit without what the files cannot hold?"
CUBE        = os.path.join(pav.REPO_ROOT, "src", "erhe", "usd", "test", "data", "cube.usda")
TERRAIN     = dict(terrain.TERRAIN_ARGS, sample_spacing=2.0, region_size=128, region_count=[1, 1], position=[0.0, 0.0, 0.0])


def launch(args, workdir=None, windows=()):
    editor = Editor(args.editor, workdir)
    Window_layout(editor).set(["Scene Hierarchy", *windows])
    for scene in editor.scene_names():  # a scene without a file would be saved into res/ by Save All
        editor.close(scene)
    return editor


def list_scene(editor, scene):
    return next((entry for entry in editor.call("list_scenes")["scenes"] if entry["name"] == scene), None)


def is_asked(editor, title):
    return any((window.get("name") == title) and window.get("active") for window in editor.call("get_imgui_windows")["windows"])


def ask_close(editor, scene):
    hierarchy = next(window["name"] for window in editor.call("get_imgui_windows")["windows"]
                     if window["name"].startswith("Scene Hierarchy") and window.get("active"))
    editor.call("imgui_scroll_to_item", {"window": hierarchy, "label": scene})
    editor.call("imgui_click", {"window": hierarchy, "label": scene, "button": "right"})
    popup = next(item["window"] for item in editor.call("get_imgui_items")["items"]
                 if (item.get("label") == "Close") and item.get("window", "").startswith("##Popup"))
    editor.call("imgui_click", {"window": popup, "label": "Close"})
    editor.wait_frames(6)
    return is_asked(editor, CLOSE_TITLE)


def ask_exit(editor):
    editor.call("imgui_click", {"window": "##MainMenuBar", "label": "File"})
    editor.call("imgui_click", {"window": "File###Menu_00", "label": "Exit"})
    editor.wait_frames(6)
    return is_asked(editor, EXIT_TITLE)


def wait_saves(editor):
    """Returns once no scene save runs; the editor refuses tools until then."""
    deadline = time.monotonic() + 120.0
    while time.monotonic() < deadline:
        editor.wait_frames(6)
        try:
            editor.call("get_imgui_items")
            return
        except RuntimeError as error:
            if "a scene save is in progress" not in str(error):
                raise
    raise RuntimeError("the scene save did not end")


def answer(editor, title, label):
    editor.call("imgui_click", {"window": title, "label": label})
    wait_saves(editor)
    editor.wait_idle()


def save_and_exit(editor):
    """Exit, then Save, where nothing holds it; (the question came, the exit code)."""
    asked = ask_exit(editor)
    label = next(item["label"] for item in editor.call("get_imgui_items")["items"]
                 if (item.get("window") == EXIT_TITLE) and item.get("label") in ("Save", "Save All"))
    editor.call("imgui_click", {"window": EXIT_TITLE, "label": label})
    code = editor.process.wait(120.0)
    editor.is_over = True
    return asked, code


def is_shown(editor, text):
    return any(text in str(item.get("label", "")) for item in editor.call("get_imgui_items")["items"])


def is_shown_in(editor, window, text):
    return any((item.get("window") == window) and (text in str(item.get("label", ""))) for item in editor.call("get_imgui_items")["items"])


def terrain_hash(editor, scene):
    return editor.call("terrain_get", {"scene_name": scene, "terrain_name": terrain.TERRAIN_NAME}).get("hash")


def make_scene(editor, path):
    """A scene with a terrain that lives in `path`, then a stroke that no file has; (scene, the hash with the stroke)."""
    scene = terrain.create_scene(editor)
    terrain.create_terrain(editor, scene, TERRAIN)
    save_in(editor, scene, path)
    terrain.stroke(editor, scene, terrain.TERRAIN_NAME, "raise", [[100.0, 100.0]], radius=20.0, strength=5.0, time_step=0.5)
    return scene, terrain_hash(editor, scene)


def save_in(editor, scene, path):
    job = editor.client.save("save_scene", {"scene_name": scene, "path": path, "set_as_source": True})
    if job.get("state") != "done":
        raise RuntimeError(f"save_scene {path}: {job}")
    return job


class Refused:
    """Another scene's container stands in the place of the scene's; the scene's own comes back at the end."""
    name = "refused"

    def __init__(self, container, foreign):
        self.container = container
        self.kept      = container + ".kept"
        os.replace(container, self.kept)
        shutil.copyfile(foreign, container)

    def end(self):
        os.replace(self.kept, self.container)


class Failed:
    """The container is read-only."""
    name = "failed"

    def __init__(self, container, _foreign):
        self.container = container
        os.chmod(container, stat.S_IREAD)

    def end(self):
        os.chmod(self.container, stat.S_IREAD | stat.S_IWRITE)


def make_foreign(editor, directory):
    path = os.path.join(directory, "foreign.glb")
    scene, _ = make_scene(editor, path)
    editor.close(scene)
    return terrain.container_of(path)


def reopened_hash(editor, path):
    scene = editor.load(path)
    value = terrain_hash(editor, scene)
    editor.close(scene)
    return value


def run_close(args, directory):
    editor  = launch(args)
    foreign = make_foreign(editor, directory)
    for cause_class in (Refused, Failed):
        path = os.path.join(directory, f"close_{cause_class.name}.glb")
        scene, edited = make_scene(editor, path)
        cause = cause_class(terrain.container_of(path), foreign)
        asked = ask_close(editor, scene)
        answer(editor, CLOSE_TITLE, "Save")
        shown = is_shown(editor, "The terrains are not saved")
        entry = list_scene(editor, scene)
        check(f"close: a {cause.name} terrain store keeps the scene, its stroke and its unsaved mark, and the status bar has the reason",
              asked and (entry is not None) and entry["unsaved_changes"] and (terrain_hash(editor, scene) == edited) and shown,
              f"asked {asked}, scene {entry}, reason shown {shown}")
        if entry is None:
            cause.end()
            print(f"the file has {'the stroke' if reopened_hash(editor, path) == edited else 'no stroke: the edit is lost'}", flush=True)
            continue
        editor.call("undo")
        editor.wait_idle()
        check(f"close: an undo after the {cause.name} store does not make the scene unchanged: its file has the later state",
              list_scene(editor, scene)["unsaved_changes"])
        editor.call("redo")
        editor.wait_idle()
        cause.end()
        asked = ask_close(editor, scene)
        answer(editor, CLOSE_TITLE, "Save")
        closed = list_scene(editor, scene) is None
        check(f"close: once the cause of the {cause.name} store is gone, Close asks again, Save closes the scene and the file has the stroke",
              asked and closed and (reopened_hash(editor, path) == edited), f"asked {asked}, closed {closed}")

    path = os.path.join(directory, "discard.glb")
    scene, edited = make_scene(editor, path)
    cause = Refused(terrain.container_of(path), foreign)
    job = save_in(editor, scene, path)
    entry = list_scene(editor, scene)
    check("close: a plain Save Scene whose terrain store is refused is done, names the edits it left out and leaves the unsaved mark",
          bool(job.get("unsaved_edits")) and entry["unsaved_changes"], f"{job.get('unsaved_edits')}; {entry}")
    ask_close(editor, scene)
    answer(editor, CLOSE_TITLE, "Don't Save")
    check("close: Don't Save closes the scene all the same", list_scene(editor, scene) is None)
    cause.end()
    editor.stop()


def run_exit(args, directory):
    for cause_class in (Refused, Failed):
        editor  = launch(args)
        subdirectory = os.path.join(directory, cause_class.name)
        os.makedirs(subdirectory)
        foreign = make_foreign(editor, subdirectory)
        paths   = [os.path.join(subdirectory, f"exit_{name}.glb") for name in ("first", "bad", "last")]
        made    = [make_scene(editor, path) for path in paths]
        cause   = cause_class(terrain.container_of(paths[1]), foreign)
        asked   = ask_exit(editor)
        editor.call("imgui_click", {"window": EXIT_TITLE, "label": "Save All"})
        alive = True
        try:
            for _ in range(5):  # the scenes are saved one after the other
                wait_saves(editor)
                editor.wait_idle()
        except (OSError, RuntimeError, ValueError):
            alive = False
            editor.process.wait(120.0)
            editor.is_over = True
        kept  = alive and all((list_scene(editor, scene) is not None) and (terrain_hash(editor, scene) == edited) for scene, edited in made)
        entry = list_scene(editor, made[1][0]) if alive else None
        shown = alive and is_shown(editor, "The terrains are not saved")
        check(f"exit: Save All with one {cause.name} terrain store keeps the editor, every scene and stroke, the unsaved mark and the reason in the status bar",
              asked and kept and entry["unsaved_changes"] and shown, f"asked {asked}, alive {alive}, kept {kept}, {entry}, reason shown {shown}")
        cause.end()
        if alive:
            asked, code = save_and_exit(editor)
            check(f"exit: once the cause of the {cause.name} store is gone, Exit asks again and Save ends the editor with exit code 0",
                  asked and (code == 0), f"asked {asked}, exit code {code}")
        editor = launch(args)
        hashes = [reopened_hash(editor, path) for path in paths]
        check(f"exit: every file has its stroke after the {cause.name} store", hashes == [edited for _, edited in made], f"{hashes}")
        editor.stop()


def read_text(path):
    with open(path, encoding="utf-8") as handle:
        return handle.read()


def edit_shape(editor, factor):
    """The graph of the piece's shape makes it `factor` times as wide; the file does not have that yet."""
    editor.call("level_edit_kit_shape", {"shape": shapes.SHAPE})
    editor.wait_idle()
    session = shapes.Shape_session(editor)
    session.set_width_factor(factor)
    editor.wait_idle()
    return session


def piece_width(editor, scene):
    return round(shapes.width_of(shape_files.pieces_of(editor, scene)["block"]), 3)


def run_shape(args, directory):
    workdir, kit_shapes = shapes.make_workdir(directory, "shape")
    file_path = os.path.join(kit_shapes, f"{shapes.SHAPE}.json")
    path      = os.path.join(directory, "shape.glb")
    editor    = launch(args, workdir, ["Geometry Graph"])
    scene     = shapes.make_scene(editor, [{"shape": shapes.SHAPE, "name": "block", "position": [0.0, 0.0, 0.0]}])
    width     = piece_width(editor, scene)
    save_in(editor, scene, path)
    for name, title, ask in (("Close", CLOSE_TITLE, lambda: ask_close(editor, scene)), ("Exit", EXIT_TITLE, lambda: ask_exit(editor))):
        factor  = 2.0 if name == "Close" else 3.0
        session = edit_shape(editor, factor)
        before  = read_text(file_path)
        os.chmod(file_path, stat.S_IREAD)
        asked = ask()
        answer(editor, title, "Save")
        entry = list_scene(editor, scene)
        shown = is_shown(editor, "stays open") and is_shown(editor, shapes.SHAPE)
        level = session.graph().get("level") or []
        check(f"shape: {name} with Save keeps the scene, its unsaved mark and the graph's edits when the shape's file cannot be written, and says why",
              asked and (entry is not None) and entry["unsaved_changes"] and shown and bool(level) and level[0]["unsaved_edits"]
              and (read_text(file_path) == before) and (piece_width(editor, scene) == round(factor * width, 3)),
              f"asked {asked}, {entry}, reason shown {shown}, level {level}")
        os.chmod(file_path, stat.S_IREAD | stat.S_IWRITE)
        if name == "Close":
            asked = ask()
            answer(editor, title, "Save")
            ended = list_scene(editor, scene) is None
        else:
            asked, code = save_and_exit(editor)
            ended  = code == 0
            editor = launch(args, workdir, ["Geometry Graph"])
        scene = editor.load(path)
        check(f"shape: once the file can be written, {name} asks again, Save writes the graph and goes on, and the scene opens with the edited piece",
              asked and ended and (read_text(file_path) != before) and (piece_width(editor, scene) == round(factor * width, 3)),
              f"asked {asked}, ended {ended}, width {piece_width(editor, scene)}, unedited {width}")
    editor.stop()


def open_cube(editor, directory, name):
    path = os.path.join(directory, f"{name}.usda")
    shutil.copyfile(CUBE, path)
    return editor.load(path)


def move_cube(editor, scene, distance):
    """An edit that a USD file holds."""
    editor.call("set_node_transform", {"scene_name": scene, "node_name": "cube", "space": "local", "translation": [distance, 0.0, 0.0]})
    editor.wait_idle()


def add_curve(editor, scene, name):
    """An edit that a USD file does not hold."""
    points = [{"position": [x, 0.0, 0.0], "in": [0.0, 0.0, 0.0], "out": [0.0, 0.0, 0.0], "kind": "corner"} for x in (0.0, 1.0)]
    editor.call("create_curve", {"scene_name": scene, "name": name, "points": points})
    editor.wait_idle()


def curve_count(editor, scene):
    return editor.call("get_curves", {"scene_name": scene})["count"]


def wait_question(editor, title):
    """The question `title` came after the saves; False when they ended without it."""
    deadline = time.monotonic() + 120.0
    while time.monotonic() < deadline:
        wait_saves(editor)
        if is_asked(editor, title):
            return True
        if not any(is_changed(editor, scene) for scene in editor.scene_names()):
            editor.wait_frames(6)
            return is_asked(editor, title)
    return False


def is_changed(editor, scene):
    entry = list_scene(editor, scene)
    return (entry is not None) and entry["unsaved_changes"]


def is_set(editor, scene, item, name):
    listed = editor.call("get_item_properties", {"scene_name": scene, "item_name": item})["properties"]
    return next(entry["value"] for entry in listed if entry["name"].split(".")[-1] == name) in (True, "true")


INSTANCE_TARGET = """#usda 1.0
(
    defaultPrim = "Widget"
)

def Xform "Widget"
{
    def Xform "arm"
    {
        def Mesh "plate"
        {
            uniform token subdivisionScheme = "none"
            int[] faceVertexCounts = [4]
            int[] faceVertexIndices = [0, 1, 2, 3]
            point3f[] points = [(-1, 0, -1), (1, 0, -1), (1, 0, 1), (-1, 0, 1)]
            custom bool erhe:Item_base:lock_edit = 1
        }
    }

    def Xform "leg"
    {
        custom bool erhe:Item_base:lock_edit = 1
    }
}
"""

INSTANCE_SCENE = """#usda 1.0
(
    defaultPrim = "Carrier"
)

def Xform "Carrier" (
    references = @./instance_target.usda@
)
{
    over "arm"
    {
        over "plate"
        {
            custom bool erhe:Mesh:shadow_cast = 0
        }
    }
}
"""


def run_usd_instance_flags(editor, directory):
    """The flags of the content of an instance: the template's, and those of the instance on an `over`."""
    with open(os.path.join(directory, "instance_target.usda"), "w", encoding="utf-8") as handle:
        handle.write(INSTANCE_TARGET)
    path = os.path.join(directory, "instance.usda")
    with open(path, "w", encoding="utf-8") as handle:
        handle.write(INSTANCE_SCENE)
    scene = editor.load(path)
    editor.wait_idle()

    def set_value(item, name, value):
        editor.call("set_item_property", {"scene_name": scene, "item_name": item, "property": name, "value": value})
        editor.wait_idle()

    def is_refused(item):
        return editor.refusal("set_item_property", {"scene_name": scene, "item_name": item, "property": "lock_scale_y", "value": True}) is not None

    check("usd: an item that the template locks is locked in the instance and has the value of the instance's file",
          is_set(editor, scene, "plate", "lock_edit") and is_refused("plate") and not is_set(editor, scene, "plate", "shadow_cast"))
    set_value("leg", "lock_edit", False)
    set_value("arm", "lock_rotation_x", True)
    editor.call("set_node_transform", {"scene_name": scene, "node_name": "arm", "space": "local", "translation": [1.0, 2.0, 3.0]})
    set_value("arm", "lock_edit", True)
    lost = save_in(editor, scene, path).get("lost_content") or []
    editor.close(scene)
    scene = editor.load(path)
    editor.wait_idle()
    node  = next(node for node in editor.call("get_scene_nodes", {"scene_name": scene})["nodes"] if node["name"] == "arm")
    moved = node.get("position") or node.get("translation") or node
    check("usd: a lock set and a lock taken back in an instance come back, with the transform of the locked item",
          not lost and is_set(editor, scene, "arm", "lock_edit") and is_refused("arm") and is_set(editor, scene, "arm", "lock_rotation_x")
          and not is_set(editor, scene, "leg", "lock_edit") and is_set(editor, scene, "plate", "lock_edit")
          and (moved == [1.0, 2.0, 3.0]), f"lost {lost}, arm at {moved}")
    set_value("Widget", "lock_rotation_x", True)
    lost = save_in(editor, scene, path).get("lost_content") or []
    check("usd: a lock of the instance's own target, which is one prim with the carrier, is lost",
          (len(lost) == 1) and ("'Widget'" in lost[0]) and ("lock_rotation_x" in lost[0]), str(lost))
    editor.close(scene)


def run_usd_settings(editor, directory):
    """Settings that a USD file holds (locks and other flags of the user) or not (properties that name another object)."""
    grid = "res/editor/assets/textures/grid.png"
    path = os.path.join(directory, "textured.usda")
    text = read_text(os.path.join(os.path.dirname(CUBE), "textured.usda"))
    with open(path, "w", encoding="utf-8") as handle:
        handle.write(text.replace(f"@../../../../../{grid}@", "@./grid.png@"))
    shutil.copyfile(os.path.join(pav.REPO_ROOT, grid), os.path.join(directory, "grid.png"))
    scene = editor.load(path)
    editor.wait_idle()
    mesh     = "quad"
    material = "Gridded"

    def set_value(item, name, value):
        editor.call("set_item_property", {"scene_name": scene, "item_name": item, "property": name, "value": value})
        editor.wait_idle()

    def save():
        return save_in(editor, scene, path).get("lost_content") or []

    set_value(mesh, "lock_scale_x", True)
    set_value(mesh, "lock_scale_x", False)
    set_value(mesh, "show_debug_visualizations", True)
    lost = save()
    check("usd: a lock taken back and a flag that the editor sets by itself lose nothing", not lost, str(lost))
    set_value(mesh, "lock_rotation_x", True)
    set_value(mesh, "lock_edit", True)
    lost = save()
    editor.close(scene)
    scene = editor.load(path)
    editor.wait_idle()
    entry = list_scene(editor, scene)
    undo  = editor.call("get_undo_redo_stack").get("undo")
    check("usd: the locks of an item come back, and the opened scene has no change and no undo step",
          not lost and is_set(editor, scene, mesh, "lock_rotation_x") and is_set(editor, scene, mesh, "lock_edit")
          and not is_set(editor, scene, mesh, "lock_scale_x") and not entry["unsaved_changes"] and not undo, f"lost {lost}, {entry}, undo {undo}")
    refusal = editor.refusal("set_item_property", {"scene_name": scene, "item_name": mesh, "property": "lock_scale_x", "value": True})
    check("usd: the item that the file locks refuses an edit", (refusal is not None) and ("lock_edit" in refusal), str(refusal))
    set_value(mesh, "lock_edit", False)
    set_value(mesh, "lock_rotation_x", False)
    editor.call("create_bone", {"scene_name": scene, "name": "pole"})
    editor.wait_idle()
    set_value("pole", "Ik.pole_target", mesh)
    lost = save()
    text = read_text(path)
    check("usd: the pole target of a bone is lost, its mark is not, and a lock taken back is out of the file",
          (len(lost) == 1) and ("'pole'" in lost[0]) and ("written: Ik.pole_target (" in lost[0]) and ("erhe:Xformable:bone = 1" in text)
          and (":lock_" not in text), str(lost))
    texture  = editor.call("get_item_properties", {"scene_name": scene, "item_name": material})["properties"]
    texture  = next(entry["value"] for entry in texture if entry["name"] == "base_color_texture")
    set_value(material, "detail_blend_texture", texture)
    lost = [entry for entry in save() if f"'{material}'" in entry]
    check("usd: the material's texture without a USD slot is lost, the ones in its network are not",
          (len(lost) == 1) and ("detail_blend_texture" in lost[0]) and ("base_color_texture" not in lost[0]), str(lost))
    editor.close(scene)


def run_usd(args, directory):
    editor = launch(args)
    if "USD support not built" in (editor.refusal("describe_usd_file", {"path": CUBE}) or ""):
        editor.stop()
        skip("usd", "this editor is built without USD (ERHE_USD_LIBRARY=none)")
        return

    scene = open_cube(editor, directory, "whole")
    move_cube(editor, scene, 1.0)
    job   = save_in(editor, scene, os.path.join(directory, "whole.usda"))
    move_cube(editor, scene, 2.0)
    asked = ask_close(editor, scene)
    answer(editor, CLOSE_TITLE, "Save")
    check("usd: a scene that loses nothing closes after Save without a second question",
          asked and ("lost_content" not in job) and not is_asked(editor, CLOSE_LOST) and (list_scene(editor, scene) is None),
          f"asked {asked}, lost {job.get('lost_content')}, {list_scene(editor, scene)}")

    scene = open_cube(editor, directory, "opened")
    asked = ask_close(editor, scene)
    editor.wait_idle()
    check("usd: a scene that was only opened closes without a question",
          not asked and not is_asked(editor, CLOSE_LOST) and (list_scene(editor, scene) is None), f"asked {asked}")

    scene = open_cube(editor, directory, "curve")
    add_curve(editor, scene, "Rail")
    job = save_in(editor, scene, os.path.join(directory, "curve.usda"))
    editor.wait_frames(6)
    lost = job.get("lost_content") or []
    check("usd: a plain save warns of the curve, asks nothing and keeps the scene",
          (len(lost) == 1) and ("Rail" in lost[0]) and (lost[0] in job.get("warning", "")) and not is_asked(editor, CLOSE_LOST)
          and not is_asked(editor, EXIT_LOST) and (list_scene(editor, scene) is not None), str(job))
    changed = ask_close(editor, scene)
    asked   = is_asked(editor, CLOSE_LOST)
    check("usd: Close of the saved, unchanged scene asks about the curve and offers no save", asked and not changed, f"asked {asked}, changed {changed}")
    answer(editor, CLOSE_LOST, "Keep Open")
    move_cube(editor, scene, 1.0)
    ask_close(editor, scene)
    answer(editor, CLOSE_TITLE, "Save")
    asked = is_asked(editor, CLOSE_LOST)
    named = is_shown_in(editor, CLOSE_LOST, "'Rail'")
    check("usd: Close with Save asks once more and names the curve", asked and named, f"asked {asked}, named {named}")
    answer(editor, CLOSE_LOST, "Keep Open")
    entry = list_scene(editor, scene)
    check("usd: Keep Open keeps the scene with its curve; it is saved, so it has no unsaved mark",
          (entry is not None) and not entry["unsaved_changes"] and (curve_count(editor, scene) == 1), str(entry))
    ask_close(editor, scene)
    asked = is_asked(editor, CLOSE_LOST)
    answer(editor, CLOSE_LOST, "Keep Open")
    move_cube(editor, scene, 2.0)
    ask_close(editor, scene)
    answer(editor, CLOSE_TITLE, "Don't Save")
    discarded = is_asked(editor, CLOSE_LOST)
    answer(editor, CLOSE_LOST, "Keep Open")
    check("usd: after Keep Open, Close asks again, also after Don't Save", asked and discarded, f"unchanged {asked}, Don't Save {discarded}")

    for index in range(12):
        add_curve(editor, scene, f"Rail_{index}_" + 200 * "x")
    ask_close(editor, scene)
    answer(editor, CLOSE_TITLE, "Save")
    more    = is_shown_in(editor, CLOSE_LOST, "and 5 more")
    window  = next(window for window in editor.call("get_imgui_windows")["windows"] if window.get("name") == CLOSE_LOST)
    items   = [item.get("label") for item in editor.call("get_imgui_items")["items"] if item.get("window") == CLOSE_LOST]
    answer(editor, CLOSE_LOST, "Close Anyway")
    check("usd: 13 lost curves make a list of 8 with the number of the others, and Close Anyway closes the scene",
          more and (window["y"] > 0) and (list_scene(editor, scene) is None), f"shortened {more}, {window}, items {items}")

    scene = open_cube(editor, directory, "mcp")
    add_curve(editor, scene, "Rail")
    save_in(editor, scene, os.path.join(directory, "mcp.usda"))
    editor.close(scene)
    check("usd: MCP close_scene closes a scene that loses a curve without a question",
          (list_scene(editor, scene) is None) and not is_asked(editor, CLOSE_LOST))

    run_usd_settings(editor, directory)
    run_usd_instance_flags(editor, directory)

    scenes = [open_cube(editor, directory, name) for name in ("exit_curve", "exit_whole", "exit_other")]
    add_curve(editor, scenes[0], "First")
    add_curve(editor, scenes[2], "Second")
    move_cube(editor, scenes[1], 3.0)
    asked = ask_exit(editor)
    editor.call("imgui_click", {"window": EXIT_TITLE, "label": "Save All"})
    again = wait_question(editor, EXIT_LOST)
    named = [is_shown_in(editor, EXIT_LOST, f"'{scene}'") for scene in scenes]
    saved = not any(is_changed(editor, scene) for scene in scenes)
    check("usd: Exit asks once after all saves and names the two scenes that lose a curve, not the third",
          asked and again and saved and (named == [True, False, True]),
          f"asked {asked}, again {again}, saved {saved}, named {named}")
    answer(editor, EXIT_LOST, "Keep Open")
    check("usd: Keep Open keeps the editor and every scene",
          [curve_count(editor, scene) for scene in scenes] == [1, 0, 1] and not is_asked(editor, EXIT_TITLE))
    move_cube(editor, scenes[0], 4.0)
    ask_exit(editor)
    editor.call("imgui_click", {"window": EXIT_TITLE, "label": "Save All"})
    again = wait_question(editor, EXIT_LOST)
    editor.call("imgui_click", {"window": EXIT_LOST, "label": "Exit Anyway"})
    code = editor.process.wait(120.0)
    editor.is_over = True
    check("usd: Exit asks again after the next change, and Exit Anyway ends the editor with exit code 0", again and (code == 0), f"asked {again}, exit code {code}")

    editor = launch(args)
    move_cube(editor, open_cube(editor, directory, "exit_alone"), 1.0)
    asked, code = save_and_exit(editor)
    check("usd: Exit with a scene that loses nothing ends the editor after Save without a second question", asked and (code == 0), f"asked {asked}, exit code {code}")

    editor = launch(args)
    scene  = open_cube(editor, directory, "exit_saved")
    add_curve(editor, scene, "Rail")
    save_in(editor, scene, os.path.join(directory, "exit_saved.usda"))
    changed = ask_exit(editor)
    asked   = is_asked(editor, EXIT_LOST)
    answer(editor, EXIT_LOST, "Keep Open")
    editor.call("request_exit")
    code = editor.process.wait(120.0)
    editor.is_over = True
    check("usd: Exit asks for a saved, unchanged scene; MCP request_exit ends the editor without a question",
          asked and not changed and (code == 0), f"asked {asked}, changed {changed}, exit code {code}")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--editor", default=editor_build.default_editor(), help="headless editor to launch")
    parser.add_argument("--only-close", action="store_true")
    parser.add_argument("--only-exit", action="store_true")
    parser.add_argument("--only-shape", action="store_true")
    parser.add_argument("--only-usd", action="store_true")
    args = parser.parse_args()
    groups = {"close": run_close, "exit": run_exit, "shape": run_shape, "usd": run_usd}
    chosen = [name for name in groups if getattr(args, f"only_{name}")] or list(groups)
    directory = os.path.realpath(tempfile.mkdtemp(prefix="save_close_verify_"))
    try:
        for name in chosen:
            try:
                groups[name](args, directory)
            except Exception as error:  # noqa: BLE001 - a failed step is a failed check
                check(f"the group {name} completed without an error", False, f"{type(error).__name__}: {error}")
    finally:
        for launched in pav.LAUNCHED:
            launched.stop()
        shutil.rmtree(directory, ignore_errors=True)
    failed = [label for label, ok in pav.RESULTS if not ok]
    print(f"\n{len(pav.RESULTS) - len(failed)}/{len(pav.RESULTS)} checks passed, {len(failed)} failed")
    print_skips()
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
