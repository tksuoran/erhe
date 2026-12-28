#!/usr/bin/env python3
"""Close and Exit with Save hold when the save leaves edits of the user out (doc/editor/operations.md "Unsaved changes").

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

    py -3 scripts/save_close_verify.py [--editor <path>] [--only-close] [--only-exit] [--only-shape]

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
from prepared_asset_verify import Editor, check
from verify_window_layout import Window_layout

CLOSE_TITLE = "Save changes before closing?"
EXIT_TITLE  = "Save changes before exiting?"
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


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--editor", default=editor_build.default_editor(), help="headless editor to launch")
    parser.add_argument("--only-close", action="store_true")
    parser.add_argument("--only-exit", action="store_true")
    parser.add_argument("--only-shape", action="store_true")
    args = parser.parse_args()
    groups = {"close": run_close, "exit": run_exit, "shape": run_shape}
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
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
