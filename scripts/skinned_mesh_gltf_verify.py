#!/usr/bin/env python3
"""Skinned USD content in a glTF scene: import, save, close and reopen (doc/erhe/gltf.md "Skins on export").

The meshes come from src/erhe/usd/test/data/skinning.usda in three forms: `polygons` as the file is, which the importer
keeps as a Geometry, `cage` with subdivisionScheme catmullClark, which it keeps as a triangle soup, and `bare`, with a
second mesh that names the skeleton without joint influences, which is no skinned mesh. The pose is edited after the
import, so it is neither the bind pose nor the rest pose of the file.

  save    a .gltf and a .glb scene for each form: the save succeeds, the file skins every vertex to where UsdSkel puts it
          (computed here from the file's JOINTS_n / WEIGHTS_n / inverseBindMatrices), and the reopened scene has the same
          joints, inverse bind matrices, influences, posed bounds and picture; a second save has the same skin
  export  each form opened as a USD scene and exported with export_gltf
  loss    a skin with a deleted joint, which no file can hold: the rest is saved, the save names what is lost, Close asks
  failed  a save that fails (the .bin, then the .gltf, cannot be replaced): both files stay byte for byte, the scene keeps its
          edit and its unsaved mark, the reason is in the status bar, and Close with Save keeps the scene; once the
          files can be replaced, the save succeeds

    py -3 scripts/skinned_mesh_gltf_verify.py [--editor <path>] [--only-save] [--only-export] [--only-loss] [--only-failed]

Launches headless editors of its own. One PASS/FAIL line per check; exit code 1 when any check fails.
"""

import argparse
import base64
import contextlib
import json
import math
import os
import re
import shutil
import struct
import sys
import tempfile

import editor_build
import prepared_asset_verify as pav
import save_close_verify as close
from PIL import Image, ImageChops
from erhe_mcp import print_skips, skip
from prepared_asset_verify import check

USD_DATA = os.path.join(pav.REPO_ROOT, "src", "erhe", "usd", "test", "data")
SKINNING = os.path.join(USD_DATA, "skinning.usda")
EPSILON  = 1.0e-4

# skinning.usda, row by row of its arrays.
POINTS     = [(-1.0, 0.0, 0.0), (1.0, 0.0, 0.0), (1.0, 4.0, 0.0), (-1.0, 4.0, 0.0)]
INFLUENCES = [{0: 1.0}, {0: 0.75, 1: 0.25}, {1: 0.75, 0: 0.25}, {1: 1.0}]
TIP_BIND   = (0.0, 4.0, 0.0)
GEOM_BIND  = (0.0, 0.0, 1.0)
# The edited pose.
SKELETON_POSITION = (0.5, 0.0, 0.0)
TIP_POSITION      = (1.0, 3.0, 0.0)
TIP_ANGLE         = math.radians(30.0)


def write_text(path, text):
    with open(path, "w", encoding="utf-8") as handle:
        handle.write(text)
    return path


def make_forms(directory):
    text   = close.read_text(SKINNING)
    begin  = text.index('        def Mesh "body"')
    end    = text.index("    }\n}\n", begin)
    body   = text[begin:end]
    # A second mesh that names the skeleton and says nothing of its joints.
    bare   = re.sub(r" *(int|float)\[\] primvars:skel:.*?\n +\)\n", "", body, flags=re.DOTALL).replace('"body"', '"bare"')
    cage   = text.replace('subdivisionScheme = "none"', 'subdivisionScheme = "catmullClark"')
    assert (cage != text) and ("skel:joint" not in bare) and (bare.count("\n") == body.count("\n") - 8)
    return {
        "polygons": write_text(os.path.join(directory, "polygons.usda"), text),
        "cage":     write_text(os.path.join(directory, "cage.usda"), cage),
        "bare":     write_text(os.path.join(directory, "bare.usda"), text[:end] + bare + text[end:]),
    }


# Column-major 4 x 4 matrices, as glTF has them.

def multiply(a, b):
    return [sum(a[(k * 4) + row] * b[(column * 4) + k] for k in range(4)) for column in range(4) for row in range(4)]


def transform_point(m, p):
    return tuple((m[row] * p[0]) + (m[4 + row] * p[1]) + (m[8 + row] * p[2]) + m[12 + row] for row in range(3))


def translation(t):
    return [1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, t[0], t[1], t[2], 1.0]


def trs_matrix(t, q, s):
    x, y, z, w = q
    return [
        (1.0 - 2.0 * (y * y + z * z)) * s[0], 2.0 * (x * y + z * w) * s[0], 2.0 * (x * z - y * w) * s[0], 0.0,
        2.0 * (x * y - z * w) * s[1], (1.0 - 2.0 * (x * x + z * z)) * s[1], 2.0 * (y * z + x * w) * s[1], 0.0,
        2.0 * (x * z + y * w) * s[2], 2.0 * (y * z - x * w) * s[2], (1.0 - 2.0 * (x * x + y * y)) * s[2], 0.0,
        t[0], t[1], t[2], 1.0,
    ]


def tip_rotation():
    return [0.0, 0.0, math.sin(TIP_ANGLE / 2.0), math.cos(TIP_ANGLE / 2.0)]


def expected_points():
    """UsdSkel's skinned points of the edited pose, one per USD point."""
    skeleton = translation(SKELETON_POSITION)
    joints   = [skeleton, multiply(skeleton, trs_matrix(TIP_POSITION, tip_rotation(), (1.0, 1.0, 1.0)))]
    unbind   = [translation(GEOM_BIND), translation([g - b for g, b in zip(GEOM_BIND, TIP_BIND)])]
    return [skin_point(point, influences.items(), joints, unbind) for point, influences in zip(POINTS, INFLUENCES)]


def skin_point(point, influences, joints, inverse_binds):
    total = [0.0, 0.0, 0.0]
    for joint, weight in influences:
        moved = transform_point(multiply(joints[joint], inverse_binds[joint]), point)
        total = [t + (weight * m) for t, m in zip(total, moved)]
    return tuple(total)


def is_near(a, b, epsilon=EPSILON):
    return len(a) == len(b) and all(abs(x - y) <= epsilon for x, y in zip(a, b))


class Gltf_file:
    """A .gltf with its .bin, or a .glb; read by the glTF rules alone."""
    FORMATS = {5120: "b", 5121: "B", 5122: "h", 5123: "H", 5125: "I", 5126: "f"}
    COUNTS  = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}

    def __init__(self, path):
        with open(path, "rb") as handle:
            data = handle.read()
        if data[:4] == b"glTF":
            json_length   = struct.unpack_from("<I", data, 12)[0]
            self.document = json.loads(data[20:20 + json_length].decode("utf-8"))
            self.binary   = data[20 + json_length + 8:]
        else:
            self.document = json.loads(data.decode("utf-8"))
            with open(os.path.join(os.path.dirname(path), self.document["buffers"][0]["uri"]), "rb") as handle:
                self.binary = handle.read()

    def accessor(self, index):
        accessor = self.document["accessors"][index]
        view     = self.document["bufferViews"][accessor["bufferView"]]
        kind     = self.FORMATS[accessor["componentType"]]
        count    = self.COUNTS[accessor["type"]]
        stride   = view.get("byteStride", struct.calcsize(kind) * count)
        begin    = view.get("byteOffset", 0) + accessor.get("byteOffset", 0)
        return [struct.unpack_from(f"<{count}{kind}", self.binary, begin + (i * stride)) for i in range(accessor["count"])]

    def world_matrices(self):
        nodes  = self.document["nodes"]
        result = {}

        def visit(index, parent):
            node  = nodes[index]
            local = node.get("matrix") or trs_matrix(
                node.get("translation", (0.0, 0.0, 0.0)), node.get("rotation", (0.0, 0.0, 0.0, 1.0)), node.get("scale", (1.0, 1.0, 1.0)))
            result[index] = multiply(parent, local)
            for child in node.get("children", []):
                visit(child, result[index])

        for root in self.document["scenes"][0]["nodes"]:
            visit(root, translation((0.0, 0.0, 0.0)))
        return result

    def node(self, name):
        return next(node for node in self.document["nodes"] if node.get("name") == name)

    def skin(self, name):
        """(joint names, inverse bind matrices, [(position, {joint: weight}, skinned position)]) of a mesh node."""
        node       = self.node(name)
        skin       = self.document["skins"][node["skin"]]
        worlds     = self.world_matrices()
        joints     = [worlds[joint] for joint in skin["joints"]]
        inverse    = self.accessor(skin["inverseBindMatrices"])
        attributes = self.document["meshes"][node["mesh"]]["primitives"][0]["attributes"]
        positions  = self.accessor(attributes["POSITION"])
        merged     = [{} for _ in positions]
        for level in range(2):
            if f"JOINTS_{level}" not in attributes:
                break
            for influences, indices, weights in zip(merged, self.accessor(attributes[f"JOINTS_{level}"]), self.accessor(attributes[f"WEIGHTS_{level}"])):
                for joint, weight in zip(indices, weights):
                    if weight > 0.0:
                        influences[joint] = influences.get(joint, 0.0) + weight
        vertices = [(position, influences, skin_point(position, influences.items(), joints, inverse)) for position, influences in zip(positions, merged)]
        return [self.document["nodes"][joint]["name"] for joint in skin["joints"]], inverse, vertices


def check_file(label, path):
    gltf_file = Gltf_file(path)
    for mesh in gltf_file.document["meshes"]:
        for primitive in mesh["primitives"]:
            kinds = [gltf_file.document["accessors"][index]["componentType"] for name, index in primitive["attributes"].items() if name.startswith("JOINTS_")]
            if any(kind not in (5121, 5123) for kind in kinds) or (not kinds and (mesh["name"] == "body")):
                check(f"{label}: every skinned mesh has joints of 8 or 16 bits", False, f"{mesh['name']}: {kinds}")
                return
    names, _, vertices = gltf_file.skin("body")
    expected = expected_points()
    wrong    = []
    seen     = set()
    for position, influences, skinned in vertices:
        point = next((i for i, p in enumerate(POINTS) if is_near(p, position)), None)
        seen.add(point)
        if point is None or not is_near(skinned, expected[point]) or (influences.keys() != INFLUENCES[point].keys()) \
           or any(abs(influences[joint] - weight) > EPSILON for joint, weight in INFLUENCES[point].items()):
            wrong.append((position, influences, skinned))
    check(f"{label}: the file has the joints and weights of the USD file and skins every vertex to where UsdSkel puts it",
          (names == ["Root", "Tip"]) and (seen == set(range(len(POINTS)))) and not wrong, f"joints {names}, wrong {wrong}, expected {expected}")


def details(editor, scene, name):
    return editor.call("get_node_details", {"scene_name": scene, "node_name": name})


def numbers(value):
    """The numbers of a reply in a fixed order."""
    if isinstance(value, dict):
        return [number for key in sorted(value) for number in numbers(value[key])]
    if isinstance(value, list):
        return [number for entry in value for number in numbers(entry)]
    return [float(value)] if isinstance(value, (int, float)) and not isinstance(value, bool) else []


def skinned_state(editor, scene):
    mesh = details(editor, scene, "body")["mesh"]
    if not mesh["skinned"]:
        return {"skinned": False}
    joints = mesh["joints"]
    state  = {
        "skinned":  True,
        "joints":   [joint["node_name"] for joint in joints],
        "skeleton": mesh.get("skeleton_node_name"),
        "inverse":  [number for joint in joints for number in joint["inverse_bind_matrix"]],
        "worlds":   [number for joint in joints for number in numbers({
            key: value for key, value in details(editor, scene, joint["node_name"]).items() if key.startswith("world")})],
        "bounds":   numbers(mesh["world_aabb"]),
    }
    state["vertices"] = gpu_vertices(editor, scene)
    return state


def gpu_vertices(editor, scene):
    """The position, joints and weights of the vertices that are drawn, as numbers in a fixed order."""
    target = {"scene_name": scene, "node_name": "body"}
    values = []
    for index, stream in enumerate(editor.call("get_mesh_buffer_info", target)["vertex_streams"]):
        formats = {"format_32_vec3_float": "<3f", "format_8_vec4_uint": "<4B", "format_8_vec4_unorm": "<4B"}
        wanted  = [entry for usage in ("position", "joint_indices", "joint_weights") for entry in stream["attributes"]
                   if (entry["usage"] == usage) and (entry["usage_index"] == 0)]
        if not wanted:
            continue
        reply = editor.call("get_mesh_buffer_data", {**target, "buffer": "vertex", "stream": index})
        data  = base64.b64decode(reply["data"])
        rows  = [tuple(float(v) for entry in wanted for v in struct.unpack_from(formats[entry["format"]], data, begin + entry["offset"]))
                 for begin in range(0, len(data), reply["element_size"])]
        # The importer and the glTF load build the soup with another count of equal vertices and of unweighted facet centers.
        values.append(sorted({row for row in rows if (len(wanted) < 3) or any(row[-4:])}))
    return [number for rows in values for row in rows for number in row]


def differences(before, after):
    result = []
    for key in sorted(set(before) | set(after)):
        a, b = before.get(key), after.get(key)
        same = is_near(a, b) if isinstance(a, list) and isinstance(b, list) and a and isinstance(a[0], float) else a == b
        if not same:
            result.append(f"{key}: {a} -> {b}")
    return result


def set_pose(editor, scene):
    editor.call("set_node_transform", {"scene_name": scene, "node_name": "skel", "space": "local", "translation": list(SKELETON_POSITION)})
    editor.call("set_node_transform", {"scene_name": scene, "node_name": "Tip", "space": "local", "translation": list(TIP_POSITION), "rotation_xyzw": tip_rotation()})
    editor.wait_idle()


def import_usd(editor, scene, path):
    editor.call("import_usd", {"scene_name": scene, "path": path})
    editor.wait_idle()


def new_scene(editor):
    before = set(editor.scene_names())
    editor.call("create_scene", {})
    editor.wait_idle()
    return next(name for name in editor.scene_names() if name not in before)


def save(editor, scene, path):
    return editor.client.save("save_scene", {"scene_name": scene, "path": path, "set_as_source": True})


def picture(editor, scene, path):
    camera = {"eye": [0.5, 3.0, 9.0], "target": [0.5, 2.5, 0.0], "fov_y_degrees": 50.0, "near": 0.05, "far": 200.0}
    editor.call("render_scene_image", {"scene": scene, "camera": camera, "width": 480, "height": 270, "output": "png", "path": path})


def picture_difference(before, after):
    """(pixels whose brightness differs by more than 8, pixels of the white mesh in the first picture)"""
    a, b = (Image.open(path).convert("L") for path in (before, after))
    return sum(value > 8 for value in ImageChops.difference(a, b).tobytes()), sum(value > 200 for value in a.tobytes())


def file_bytes(paths):
    result = []
    for path in paths:
        with open(path, "rb") as handle:
            result.append(handle.read())
    return result


def run_save(args, directory):
    editor = close.launch(args)
    forms  = make_forms(directory)
    for form, extension in (("polygons", ".gltf"), ("polygons", ".glb"), ("cage", ".gltf"), ("cage", ".glb"), ("bare", ".gltf"), ("bare", ".glb")):
        label = f"save: {form}{extension}"
        path  = os.path.join(directory, form + extension)
        scene = new_scene(editor)
        save(editor, scene, path)
        import_usd(editor, scene, forms[form])
        set_pose(editor, scene)
        before = skinned_state(editor, scene)
        images = [os.path.join(pav.REPO_ROOT, "logs", f"skinned_{form}_{extension[1:]}_{tag}.png") for tag in ("before", "after")]
        picture(editor, scene, images[0])
        job = save(editor, scene, path)
        is_saved = check(f"{label}: the scene with the imported mesh is saved and loses nothing",
                         (job["state"] == "done") and ("lost_content" not in job) and not close.list_scene(editor, scene)["unsaved_changes"],
                         f"{job['state']}: {job.get('error')} {job.get('lost_content')}")
        editor.close(scene)
        if not is_saved:
            continue
        check_file(label, path)
        scene = editor.load(path)
        after = skinned_state(editor, scene)
        check(f"{label}: reopened, it has the same joints, inverse bind matrices, pose, vertices and bounds",
              before["skinned"] and not differences(before, after), "; ".join(differences(before, after)))
        picture(editor, scene, images[1])
        changed, drawn = picture_difference(*images)
        check(f"{label}: the picture is the same but for pixels of the outline", (changed < drawn / 200) and (drawn > 1000), f"{changed} pixels differ, the mesh has {drawn}, {images}")
        again = os.path.join(directory, f"{form}_again{extension}")
        job   = save(editor, scene, again)
        same  = (job["state"] == "done") and (Gltf_file(again).skin("body") == Gltf_file(path).skin("body"))
        check(f"{label}: saved again, the file has the same skin", same, f"{job['state']}: {job.get('error')}")
        editor.close(scene)
    editor.stop()


def run_export(args, directory):
    editor = close.launch(args)
    for form, path in make_forms(directory).items():
        scene = editor.load(path)
        set_pose(editor, scene)
        for extension in (".gltf", ".glb"):
            target = os.path.join(directory, f"export_{form}{extension}")
            error  = editor.refusal("export_gltf", {"scene_name": scene, "path": target, "binary": extension == ".glb"})
            if check(f"export: {form}{extension}: the USD scene is exported", not error, str(error)):
                check_file(f"export: {form}{extension}", target)
        editor.close(scene)
    editor.stop()


def run_loss(args, directory):
    editor = close.launch(args)
    path   = os.path.join(directory, "loss.gltf")
    scene  = new_scene(editor)
    import_usd(editor, scene, make_forms(directory)["polygons"])
    editor.call("delete_nodes", {"scene_name": scene, "names": ["Tip"]})
    editor.wait_idle()
    job  = save(editor, scene, path)
    lost = job.get("lost_content") or []
    check("loss: a skin whose joint was deleted is not written, the save is done and names the skin and the joint",
          (job["state"] == "done") and (len(lost) == 1) and ("'skel'" in lost[0]) and ("'Tip'" in lost[0]) and (lost[0] in job.get("warning", "")), str(job))
    if job["state"] == "done":
        node = Gltf_file(path).node("body")
        check("loss: the mesh itself is in the file", ("mesh" in node) and ("skin" not in node), str(node))
        close.ask_close(editor, scene)
        check("loss: Close asks before the skin is lost", close.is_asked(editor, close.CLOSE_LOST) and close.is_shown_in(editor, close.CLOSE_LOST, "'Tip'"))
        close.answer(editor, close.CLOSE_LOST, "Close Anyway")
    editor.stop()


@contextlib.contextmanager
def unwritable(path):
    """Nothing can replace the file: another program has it open (Windows), or its directory is read-only."""
    if os.name == "nt":
        with open(path, "rb"):
            yield
        return
    directory = os.path.dirname(path)
    os.chmod(directory, 0o500)
    try:
        yield
    finally:
        os.chmod(directory, 0o700)


def run_failed(args, directory):
    editor = close.launch(args)
    path   = os.path.join(directory, "failed.gltf")
    files  = [path, os.path.join(directory, "failed.bin")]
    scene  = new_scene(editor)
    save(editor, scene, path)
    import_usd(editor, scene, make_forms(directory)["polygons"])
    names = sorted(os.listdir(directory))
    for blocked in reversed(files):
        label  = f"failed: with the {os.path.splitext(blocked)[1]} held"
        before = file_bytes(files)
        with unwritable(blocked):
            job   = save(editor, scene, path)
            entry = close.list_scene(editor, scene)
            check(f"{label}, the save fails and says so", (job["state"] == "failed") and bool(job.get("error")) and close.is_shown(editor, job["error"]), str(job))
            check(f"{label}, both files stay byte for byte and nothing is left beside them",
                  (file_bytes(files) == before) and (sorted(os.listdir(directory)) == names), str(sorted(os.listdir(directory))))
            asked = close.ask_close(editor, scene)
            if asked:
                close.answer(editor, close.CLOSE_TITLE, "Save")
            kept = close.list_scene(editor, scene)
            check(f"{label}, the scene keeps its edit and its unsaved mark, also through Close with Save",
                  entry["unsaved_changes"] and asked and (kept is not None) and kept["unsaved_changes"] and skinned_state(editor, scene)["skinned"]
                  and (file_bytes(files) == before), f"{entry}, asked {asked}, {kept}")
    job = save(editor, scene, path)
    check("failed: once the files can be replaced, the save succeeds and clears the unsaved mark",
          (job["state"] == "done") and not close.list_scene(editor, scene)["unsaved_changes"], str(job))
    editor.stop()


def main():
    groups = {"save": run_save, "export": run_export, "loss": run_loss, "failed": run_failed}
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--editor", default=editor_build.default_editor(), help="headless editor to launch")
    for name in groups:
        parser.add_argument(f"--only-{name}", action="store_true")
    args      = parser.parse_args()
    chosen    = [name for name in groups if getattr(args, f"only_{name}")] or list(groups)
    directory = os.path.realpath(tempfile.mkdtemp(prefix="skinned_mesh_gltf_verify_"))
    try:
        editor   = close.launch(args)
        has_usd  = "USD support not built" not in (editor.refusal("describe_usd_file", {"path": SKINNING}) or "")
        editor.stop()
        for name in chosen:
            if not has_usd:
                skip(name, "this editor is built without USD (ERHE_USD_LIBRARY=none)")
                continue
            subdirectory = os.path.join(directory, name)
            os.makedirs(subdirectory)
            try:
                groups[name](args, subdirectory)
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
