#!/usr/bin/env python3
"""lock_edit of a file seals the item it is on, for every kind of item (doc/erhe/item.md "Locks of a loaded tree").

For each source and each format (.gltf, .usda) a scene gets the content of the source, every item is locked, and the
scene is saved and opened again:

  open    an item that comes back locked is sealed and refuses an edit; the kinds in KINDS keep their lock; the
          save names each item whose lock the file does not hold
  flag    an item that comes back locked has the other flag of the user that it was given (OTHER_FLAG)
  value   an item that comes back locked has the property values that the same item has when it was saved unlocked
  again   a second save of the opened scene has the same flags (.gltf)
  plain   a glTF export for other programs has the same extensions with and without the locks (.gltf)
  import  the locked file imported into the scene that is open: the scene's items stay sealed, and the imported ones are;
          undo takes the imported ones away and redo brings them back sealed

    py -3 scripts/lock_edit_verify.py [--editor <path>] [--only-gltf] [--only-usda]

Launches a headless editor of its own. One PASS/FAIL line per check; exit code 1 when any check fails.
"""

import argparse
import json
import os
import shutil
import sys
import tempfile

import editor_build
import prepared_asset_verify as pav
from erhe_mcp import print_skips, skip
from prepared_asset_verify import Editor, check

DATA    = os.path.join(pav.REPO_ROOT, "src", "erhe", "usd", "test", "data")
SOURCES = ("made", "camera_exposure", "textured", "physics", "brushes", "styles", "time_samples", "skinning", "texture_graph",
           "geometry_graph", "references", "point_instancer")

# The kinds whose lock the format keeps, in the scenes of SOURCES.
KINDS = {
    ".gltf": {"Xform", "Mesh", "Camera", "Light", "Scope", "Typed", "Joint", "Material", "Texture", "Style", "Brush", "Physics_material", "Collision_filter",
              "Physics_joint_settings", "Animation", "Animation_sequence", "Skin", "Graph_texture", "Graph_mesh"},
    ".usda": {"Xform", "Xformable", "Mesh", "Camera", "Light", "Scope", "Typed", "Point_instancer", "Material", "Style", "Brush", "Physics_material",
              "Collision_filter", "Physics_joint_settings", "Animation_sequence"},
}

# Set on every item beside its lock.
OTHER_FLAG = "lock_viewport_selection"

# Items of the scenes that the save does not name by the name they have when the file is opened.
NAMED_OTHERWISE = {
    "Camera",          # the editor's default camera, made again
    "Texture Graph",   # what a graph makes
    "Hinge_settings",  # the joint 'Swing' of physics.usda takes the name of its settings
    "Widget",          # the second arc of MultiRef in references.usda, which is named by its carrier
}

RIGGED_FIGURE = os.path.join(pav.REPO_ROOT, "res", "editor", "assets", "RiggedFigure", "RiggedFigure.glb")


# Made again by the editor and no content of the scene: the default camera, a window's material, the drawing of a bone.
def is_made_again(item):
    return (item["name"] in ("Rendertarget Node", "Rendertarget_Node")) or item["name"].startswith("bone proxy") or item.get("session_only", False)


def create_scene(editor):
    before = set(editor.scene_names())
    editor.call("create_scene")
    editor.wait_idle()
    return sorted(set(editor.scene_names()) - before)[0]


def make_items(editor, scene):
    """The kinds that no source file has."""
    editor.call("create_light", {"scene_name": scene, "name": "Lamp", "type": "point", "intensity": 3.0, "position": [0.0, 3.0, 0.0]})
    editor.call("create_scope", {"scene_name": scene, "path": "Folder"})
    editor.call("create_material", {"scene_name": scene, "name": "Paint", "base_color": [1.0, 0.0, 0.0], "roughness": 0.5, "metallic": 0.0})
    editor.wait_idle()
    editor.call("create_shape", {"scene_name": scene, "shape": "box", "name": "Box", "size": [1.0, 1.0, 1.0], "position": [0.0, 1.0, 0.0], "motion_mode": "static",
                                 "material_name": "Paint"})
    editor.call("create_style", {"scene_name": scene, "name": "Look"})
    editor.call("create_physics_material", {"scene_name": scene, "name": "Ice"})
    editor.call("create_collision_filter", {"scene_name": scene, "name": "Players"})
    editor.call("create_physics_joint_settings", {"scene_name": scene, "name": "Hinge"})
    editor.call("sequence_edit", {"scene_name": scene, "action": "create_sequence", "name": "Cut"})
    editor.call("level_place_pieces", {"scene_name": scene, "pieces": [{"shape": "nature.tree", "name": "Tree", "position": [4.0, 0.0, 0.0]}]})
    editor.wait_idle()


def make_content(editor, source, extension, directory):
    if extension == ".usda":
        path = os.path.join(directory, f"{source}.usda")
        if source == "made":
            with open(path, "w", encoding="utf-8") as handle:
                handle.write('#usda 1.0\n\ndef Xform "Level"\n{\n}\n')
        scene = editor.load(path)
    else:
        scene = create_scene(editor)
        if source == "skinning":  # a skin of a USD file does not go into a glTF file
            editor.call("import_gltf", {"scene_name": scene, "path": RIGGED_FIGURE})
        elif source == "textured":  # nor a texture that a USD file names, which is no library item
            texture_directory = os.path.join(directory, "small")
            os.makedirs(texture_directory, exist_ok=True)
            editor.call("import_gltf", {"scene_name": scene, "path": pav.write_small_scene(texture_directory)})
        elif source != "made":
            editor.call("import_usd", {"scene_name": scene, "path": os.path.join(directory, f"{source}.usda")})
    editor.wait_idle()
    if source == "made":
        make_items(editor, scene)
    return scene


def list_items(editor, scene):
    """{(path, how many of that path came before): item}"""
    nodes = editor.call("get_scene_nodes", {"scene_name": scene})["nodes"]
    by_id = {node["id"]: node for node in nodes}

    def is_below_made_again(node):
        parent = by_id.get(node.get("parent_id"))
        return (parent is not None) and (is_made_again(parent) or is_below_made_again(parent))

    def path_of(node):
        parent = by_id.get(node.get("parent_id"))
        return (path_of(parent) + "/" if parent else "") + node["name"]

    result = {}
    for node in nodes:
        if is_made_again(node) or is_below_made_again(node):
            continue
        path, index = path_of(node), 0
        while (path, index) in result:
            index += 1
        result[(path, index)] = node
    return result


def read_item(editor, scene, item):
    reply  = editor.call("get_item_properties", {"scene_name": scene, "item_id": item["id"]})
    values = {entry["name"]: entry.get("value") for entry in reply["properties"]}
    return reply["item"]["sealed"], values


def scene_item(editor, scene):
    return next(entry for entry in editor.call("list_scenes")["scenes"] if entry["name"] == scene)


def is_refused(editor, scene, item):
    message = editor.refusal("set_item_property", {"scene_name": scene, "item_id": item["id"], "property": "visible", "value": False})
    return (message is not None) and ("sealed" in message)


def find_open_items(editor, scene, items):
    """The items that have lock_edit and take an edit, or have a seal that does not agree with their lock_edit."""
    result = []
    for (path, _), item in items.items():
        sealed, values = read_item(editor, scene, item)
        locked = is_set(values["lock_edit"])
        if (sealed != locked) or (locked and not is_refused(editor, scene, item)):
            result.append(f"{path} ({item['type']}, lock_edit {locked}, sealed {sealed})")
    return result


def is_set(value):
    return value in (True, "true")


def read_flags(path):
    """Every list of flags in a .gltf, in the order of the file."""
    result = []

    def visit(value):
        if isinstance(value, dict):
            for key, member in value.items():
                if key in ("flags", "mesh_flags", "user_flags", "collision_filter_user_flags"):
                    result.append((key, member))
                else:
                    visit(member)
        elif isinstance(value, list):
            for member in value:
                visit(member)

    with open(path, encoding="utf-8") as handle:
        visit(json.load(handle))
    return result


def export_plain(editor, scene, path):
    editor.call("export_gltf", {"scene_name": scene, "path": path, "binary": False})
    with open(path, encoding="utf-8") as handle:
        text = handle.read()
    return sorted(json.loads(text).get("extensionsUsed", [])), "user_flags" in text


def save(editor, scene, path):
    job = editor.client.save("save_scene", {"scene_name": scene, "path": path})
    if job.get("state") != "done":
        raise RuntimeError(f"save_scene {path}: {job}")
    return job.get("lost_content") or []


def run_source(editor, source, extension, directory, kinds):
    label = f"{extension} {source}"
    scene = make_content(editor, source, extension, directory)
    open_path   = os.path.join(directory, f"{source}_open{extension}")
    locked_path = os.path.join(directory, f"{source}_locked{extension}")
    lost = [entry for entry in save(editor, scene, open_path) if "settings a glTF file cannot hold" in entry]
    check(f"{label}: a save without locks reports none", not lost, str(lost))
    made = list_items(editor, scene)
    plain_path = os.path.join(directory, f"{source}_plain{extension}")
    if extension == ".gltf":
        plain_open = export_plain(editor, scene, plain_path)
    flagged = 0
    for item in made.values():
        flagged += (editor.refusal("set_item_property", {"scene_name": scene, "item_id": item["id"], "property": OTHER_FLAG, "value": True}) is None)
    editor.call("lock_items", {"scene_name": scene, "ids": [item["id"] for item in made.values()]})
    if extension == ".gltf":
        editor.call("set_item_property", {"scene_name": scene, "item_id": scene_item(editor, scene)["id"], "property": "lock_edit", "value": True})
    editor.wait_idle()
    if extension == ".gltf":
        plain_locked = export_plain(editor, scene, plain_path)
        check(f"{label}: a plain export has the same extensions with and without the locks", (plain_locked == plain_open) and not plain_locked[1], f"{plain_open} / {plain_locked}")
    lost = save(editor, scene, locked_path)
    names = {item["name"] for item in made.values()}
    editor.close(scene)

    scene = editor.load(open_path)
    editor.wait_idle()
    expected = {key: read_item(editor, scene, item)[1] for key, item in list_items(editor, scene).items()}
    editor.close(scene)

    scene = editor.load(locked_path)
    editor.wait_idle()
    unsaved = scene_item(editor, scene)["unsaved_changes"]
    if extension == ".gltf":
        sealed, values = read_item(editor, scene, scene_item(editor, scene))
        check(f"{label}: the scene item is sealed", sealed and is_set(values["lock_edit"]))
    items   = list_items(editor, scene)
    wide_open, bare, changed, unflagged = find_open_items(editor, scene, items), [], [], []
    for key, item in items.items():
        _, values = read_item(editor, scene, item)
        if is_set(values["lock_edit"]):
            kinds.setdefault(item["type"], 0)
            kinds[item["type"]] += 1
            if not is_set(values.get(OTHER_FLAG)):
                unflagged.append(f"{key[0]} ({item['type']})")
        else:
            bare.append((key[0], item))
        for name, value in expected.get(key, {}).items():
            if (name not in ("lock_edit", OTHER_FLAG, "composition_arcs")) and (values.get(name) != value):
                changed.append(f"{key[0]}.{name}: {value} / {values.get(name)}")
    check(f"{label}: each locked item of the opened scene is sealed and refuses an edit", bool(items) and not wide_open and not unsaved, f"{len(items)} items, unsaved {unsaved}, {wide_open}")
    check(f"{label}: a locked item has the values of an unlocked one", not changed, str(changed[:10]))
    check(f"{label}: a locked item has its {OTHER_FLAG} too", (flagged > 0) and not unflagged, f"{flagged} items got it, without it: {unflagged}")
    print(f"  {label}: without their lock: {sorted({item['type'] for _, item in bare})}", flush=True)
    if extension == ".gltf":  # by its place, without the import root: what a load adds, such as the materials of an instance, has the name of another item
        places = {path for path, _ in made} | {path.partition("/")[2] for path, _ in made}
        bare   = [item for path, item in bare if path in places]
    else:
        bare   = [item for _, item in bare]
    silent = [item["name"] for item in bare if (item["name"] in names - NAMED_OTHERWISE) and not any(f"'{item['name']}'" in entry for entry in lost)]
    check(f"{label}: the save names each item whose lock the file does not hold", not silent, f"{silent}, lost {lost}")
    if extension == ".gltf":
        again_path = os.path.join(directory, f"{source}_again{extension}")
        save(editor, scene, again_path)
        first, again = read_flags(locked_path), read_flags(again_path)
        check(f"{label}: a second save has the same flags", bool(first) and (first == again), f"{len(first)} lists, then {len(again)}: {[pair for pair in zip(first, again) if pair[0] != pair[1]][:3]}")

    tool = "import_usd" if extension == ".usda" else "import_gltf"
    editor.call(tool, {"scene_name": scene, "path": locked_path})
    editor.wait_idle()
    after     = list_items(editor, scene)
    wide_open = find_open_items(editor, scene, after)
    check(f"{label}: an import of the locked file leaves the scene's items sealed and seals its own", (len(after) > len(items)) and not wide_open, f"{len(items)} items, then {len(after)}, {wide_open}")
    editor.call("undo")
    editor.wait_idle()
    undone = list_items(editor, scene)
    editor.call("redo")
    editor.wait_idle()
    redone    = list_items(editor, scene)
    wide_open = find_open_items(editor, scene, redone)
    check(f"{label}: undo of the import takes its items away and redo brings them back sealed", (undone.keys() == items.keys()) and (redone.keys() == after.keys()) and not wide_open,
          f"{len(items)}, {len(after)}, {len(undone)}, {len(redone)} items, {wide_open}")
    editor.close(scene)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--editor", default=editor_build.default_editor(), help="editor binary (relative to the repository root or absolute)")
    parser.add_argument("--only-gltf", action="store_true", help="run the .gltf scenes alone")
    parser.add_argument("--only-usda", action="store_true", help="run the .usda scenes alone")
    args = parser.parse_args()

    directory = os.path.realpath(tempfile.mkdtemp(prefix="lock_edit_verify_"))
    editor    = Editor(args.editor)
    try:
        shutil.copytree(DATA, directory, dirs_exist_ok=True)
        if "USD support not built" in (editor.refusal("describe_usd_file", {"path": os.path.join(DATA, "cube.usda")}) or ""):
            skip("lock_edit", "this editor is built without USD (ERHE_USD_LIBRARY=none), and the sources are USD files")
        else:
            for extension in (".gltf", ".usda"):
                if (args.only_gltf and (extension != ".gltf")) or (args.only_usda and (extension != ".usda")):
                    continue
                kinds = {}
                for source in SOURCES:
                    try:
                        run_source(editor, source, extension, directory, kinds)
                    except RuntimeError as error:
                        check(f"{extension} {source}: runs to its end", False, str(error)[:400])
                        for scene in editor.scene_names():
                            editor.close(scene)
                missing = sorted(KINDS[extension] - set(kinds))
                check(f"{extension}: each kind of item keeps its lock that did so before", not missing, f"missing {missing}, locked items {kinds}")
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
