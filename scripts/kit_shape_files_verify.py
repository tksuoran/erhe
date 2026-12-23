#!/usr/bin/env python3
"""Verification of the kit shapes that are files (doc/plans/level_kit_graph_shapes.md D6) over MCP.

Each headless editor runs in a working directory whose res/editor/kit_shapes holds the fixtures of
src/editor/geometry_graph/test/kit_shapes, changed between the launches:

  1  the fixture shape beside a truncated file: the catalog, the thumbnails, placed pieces, a save
  2  the fixture's file truncated: the saved pieces load with their record and mesh, name the reason, and save unchanged
  3  the file fixed and basic.block as a file too: the pieces follow the kit again; a file block against the code block

Usage: python3 scripts/kit_shape_files_verify.py [--editor PATH] [--cwd DIR]
Exit code 0 = pass.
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
import prepared_asset_verify as pav  # noqa: E402
from prepared_asset_verify import check  # noqa: E402

REPO_ROOT = pav.REPO_ROOT
FIXTURES = os.path.join(REPO_ROOT, "src", "editor", "geometry_graph", "test", "kit_shapes")
FIXTURE = "basic.fixture_block"
TRUNCATED = "basic.fixture_truncated"
PIECES = [
    {"shape": FIXTURE, "name": "wide", "position": [0.0, 0.0, 0.0], "parameters": {"width": 2.25}},
    {"shape": FIXTURE, "name": "tall", "position": [4.0, 0.0, 0.0], "parameters": {"height": 1.5}},
    {"shape": "basic.block", "name": "code", "position": [8.0, 0.0, 0.0], "parameters": {"width": 1.25}},
]


def make_workdir(work):
    """A working directory with its own res/editor/kit_shapes; the rest of res/ is the repository's. Returns it and that directory."""
    workdir = pav.make_workdir(work, "run")
    res = os.path.join(workdir, "res")
    os.unlink(res)  # the link to the repository's
    for directory, excluded in (("", "editor"), ("editor", "kit_shapes")):
        os.makedirs(os.path.join(res, directory), exist_ok=True)
        for name in os.listdir(os.path.join(REPO_ROOT, "res", directory)):
            if name != excluded:
                os.symlink(os.path.join(REPO_ROOT, "res", directory, name), os.path.join(res, directory, name))
    kit_shapes = os.path.join(res, "editor", "kit_shapes")
    os.makedirs(kit_shapes)
    return workdir, kit_shapes


def pieces_of(editor, scene):
    return {piece["name"]: piece for piece in editor.call("level_get_pieces", {"scene_name": scene})["pieces"]}


def call_error(editor, tool, arguments):
    try:
        editor.call(tool, arguments)
    except RuntimeError as error:
        return str(error)
    return ""


def saved_records(path):
    """The kit piece properties of each node of a saved scene, by name."""
    with open(path, encoding="utf-8") as file:
        document = json.load(file)
    records = {}
    for node in document["nodes"]:
        erhe_node = node.get("extensions", {}).get("ERHE_node", {})
        for key in ("properties", "mesh_properties"):
            record = {name: value for name, value in erhe_node.get(key, {}).items() if name.startswith("Kit_piece.")}
            if record:
                records[node["name"]] = record
    return records


def wait_thumbnails(editor, timeout=120.0):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        reply = editor.call("level_get_kit_thumbnails")
        if reply["queued_count"] + reply["building_count"] == 0:
            return reply
        editor.wait_frames()
    raise RuntimeError("the thumbnails did not finish")


def file_errors(editor):
    return [line for line in editor.read_log().splitlines() if "Kit shape file '" in line]


def window_labels(editor, scene):
    """The labels in the Level Kit window, shown beside the viewport of the scene, which it acts on once the pointer was there."""
    title = next(view for view in editor.call("get_viewports")["viewports"] if view["scene"] == scene)["title"]
    editor.call("set_window_layout", {"placements": [{"window": title}, {"window": "Level Kit", "target": title, "direction": "left", "fraction": 0.4}]})
    editor.wait_frames(3)
    view = next(view for view in editor.call("get_viewports")["viewports"] if view["scene"] == scene)
    editor.call("mouse_wheel", {"x": view["x"] + 0.5 * view["width"], "y": view["y"] + 0.5 * view["height"], "dy": 0.0})
    editor.wait_frames(3)
    items = editor.call("get_imgui_items", {"window": "Level Kit", "limit": 1000, "visible_only": False})["items"]
    return {item.get("display_label") or "" for item in items}


def close(a, b):
    return all(abs(x - y) < 1e-4 for x, y in zip(a, b))


def run_with_fixture(editor, scene_path):
    editor.call("create_scene")
    editor.wait_idle()
    scene = editor.scene_names()[-1]
    catalog = editor.call("level_get_kits", {"scene_name": scene})
    shapes = {shape["id"]: shape for shape in catalog["shapes"]}
    check("the catalog has the fixture's shape with its file, a C++ shape without one",
          shapes[FIXTURE]["file"] == f"res/editor/kit_shapes/{FIXTURE}.json" and shapes["basic.block"]["file"] == "", json.dumps(shapes.get(FIXTURE, {}).get("file")))
    failed = {entry["id"]: entry for entry in catalog["failed_shapes"]}
    check("the catalog lists the truncated file as a failed shape with its reason, and as no shape",
          list(failed) == [TRUNCATED] and "is not valid JSON" in failed[TRUNCATED]["failure"] and TRUNCATED not in shapes, json.dumps(catalog["failed_shapes"]))
    errors = file_errors(editor)
    check("the log has one error line for it", len(errors) == 1 and TRUNCATED in errors[0], "\n".join(errors))
    error = call_error(editor, "level_get_kits", {"scene_name": scene, "shapes": [TRUNCATED]})
    check("asking the catalog for the failed shape names the reason", "is not valid JSON" in error, error)

    requested = editor.call("level_get_kit_thumbnails", {"request_all": True, "scene_name": scene})
    thumbnails = wait_thumbnails(editor)
    entry = next(entry for entry in thumbnails["shapes"] if entry["id"] == FIXTURE)
    check("every shape has a thumbnail, the fixture's too",
          thumbnails["current_count"] == thumbnails["shape_count"] == len(catalog["shapes"]) and entry["has_image"], json.dumps({"requested": requested["requested_count"], "current": thumbnails["current_count"], "fixture": entry}))

    labels = window_labels(editor, scene)
    check("the Level Kit window lists the fixture as a shape and has a section of failed ones",
          "Fixture Block" in labels and "Failed Shapes" in labels, json.dumps(sorted(labels)[:40]))
    error = call_error(editor, "level_place_pieces", {"scene_name": scene, "pieces": [{"shape": TRUNCATED, "position": [0, 0, 0]}]})
    check("a failed shape is not placed", TRUNCATED in error, error)
    editor.call("level_place_pieces", {"scene_name": scene, "pieces": PIECES})
    editor.wait_idle()
    placed = pieces_of(editor, scene)
    check("the placed pieces follow the kit and have the sizes given",
          all(piece["follows_kit"] for piece in placed.values()) and close(placed["wide"]["world_aabb"]["min"], [-1.125, 0.0, -0.5]) and close(placed["wide"]["world_aabb"]["max"], [1.125, 1.0, 0.5]),
          json.dumps({name: [piece["problem"], piece["world_aabb"]] for name, piece in placed.items()}))
    editor.save(scene, scene_path)
    return placed


def run_with_broken_file(editor, scene_path, second_path, placed):
    scene = editor.load(scene_path)
    loaded = pieces_of(editor, scene)
    problems = {name: loaded[name]["problem"] for name in ("wide", "tall")}
    check("the pieces of the failed shape load and name the reason", all("is not valid JSON" in problem for problem in problems.values()), json.dumps(problems))
    check("they keep their record and their mesh",
          all(loaded[name]["parameters_text"] == placed[name]["parameters_text"] and loaded[name]["shape"] == FIXTURE and
              close(loaded[name]["world_aabb"]["max"], placed[name]["world_aabb"]["max"]) for name in problems), json.dumps(loaded["wide"]["world_aabb"]))
    check("the other piece follows its kit", loaded["code"]["follows_kit"], loaded["code"]["problem"])
    error = call_error(editor, "level_set_piece_parameters", {"scene_name": scene, "node_id": loaded["wide"]["id"], "parameters": {"width": 1.0}})
    check("a parameter edit of such a piece is refused", FIXTURE in error, error)
    # A changed scene, so that the save writes it.
    editor.call("level_place_pieces", {"scene_name": scene, "pieces": [{"shape": "basic.block", "name": "added", "position": [12.0, 0.0, 0.0]}]})
    editor.wait_idle()
    editor.save(scene, second_path)
    first, second = saved_records(scene_path), saved_records(second_path)
    check("a save keeps their records unchanged", all(first[name] == second[name] and first[name] for name in problems), json.dumps([first.get("wide"), second.get("wide")]))


def run_with_fixed_file(editor, scene_path, placed):
    scene = editor.load(scene_path)
    loaded = pieces_of(editor, scene)
    check("with the file fixed the pieces follow the kit again, at their values",
          all(loaded[name]["follows_kit"] and loaded[name]["parameters"] == placed[name]["parameters"] for name in ("wide", "tall")), json.dumps(loaded["wide"]["problem"]))
    editor.call("level_set_piece_parameters", {"scene_name": scene, "node_id": loaded["wide"]["id"], "parameters": {"width": 3.0}})
    editor.wait_idle()
    changed = pieces_of(editor, scene)["wide"]
    check("a parameter edit works", close(changed["world_aabb"]["max"], [1.5, 1.0, 0.5]), json.dumps(changed["world_aabb"]))

    block = next(shape for shape in editor.call("level_get_kits", {"scene_name": scene, "shapes": ["basic.block"]})["shapes"])
    check("basic.block is the file's, one shape", block["file"].endswith("/basic.block.json") and block["replaces_code_shape"], json.dumps([block["file"], block["replaces_code_shape"]]))
    check("a piece placed as the code block has the file block's shape at the same record",
          loaded["code"]["follows_kit"] and loaded["code"]["parameters_text"] == placed["code"]["parameters_text"] and close(loaded["code"]["world_aabb"]["max"], placed["code"]["world_aabb"]["max"]),
          json.dumps([loaded["code"]["problem"], loaded["code"]["parameters_text"]]))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--editor", default=editor_build.default_editor(), help="editor binary (relative to the repository root or absolute)")
    parser.add_argument("--cwd", help="the directory the working directory is made in; default: a temporary one")
    args = parser.parse_args()
    exe = args.editor if os.path.isabs(args.editor) else os.path.join(REPO_ROOT, args.editor)
    if args.cwd:
        os.makedirs(args.cwd, exist_ok=True)
    work = os.path.realpath(tempfile.mkdtemp(prefix="kit_shape_files_verify_", dir=args.cwd))
    start = time.monotonic()
    try:
        workdir, kit_shapes = make_workdir(work)
        first_path, second_path = os.path.join(work, "first.gltf"), os.path.join(work, "second.gltf")
        fixture = os.path.join(kit_shapes, f"{FIXTURE}.json")
        shutil.copy(os.path.join(FIXTURES, f"{FIXTURE}.json"), fixture)
        shutil.copy(os.path.join(FIXTURES, f"{TRUNCATED}.json"), kit_shapes)
        editor = pav.Editor(exe, workdir)
        placed = run_with_fixture(editor, first_path)
        editor.stop()
        check("the first editor ended without an error", editor.process.returncode == 0, str(editor.process.returncode))

        shutil.copy(os.path.join(FIXTURES, f"{TRUNCATED}.json"), fixture)
        editor = pav.Editor(exe, workdir)
        run_with_broken_file(editor, first_path, second_path, placed)
        editor.stop()

        shutil.copy(os.path.join(FIXTURES, f"{FIXTURE}.json"), fixture)
        with open(fixture, encoding="utf-8") as source, open(os.path.join(kit_shapes, "basic.block.json"), "w", encoding="utf-8") as target:
            target.write(source.read().replace(FIXTURE, "basic.block"))
        editor = pav.Editor(exe, workdir)
        run_with_fixed_file(editor, second_path, placed)
        editor.stop()
    except Exception as error:  # noqa: BLE001 - a failed step is a failed check
        check("run completed without an error", False, f"{type(error).__name__}: {error}")
    finally:
        for launched in pav.LAUNCHED:
            launched.stop()
        shutil.rmtree(work, ignore_errors=True)
    failed = [label for label, ok in pav.RESULTS if not ok]
    print(f"\n{len(pav.RESULTS) - len(failed)}/{len(pav.RESULTS)} checks passed, {len(failed)} failed in {time.monotonic() - start:.0f} s")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
