#!/usr/bin/env python3
"""Verification of the demonstration graphs (res/editor/graphs/demo/*.json, doc/editor/geometry_nodes.md "Demonstration graphs")
over MCP, in one headless editor.

For each file:

  1  scripts/graph_demo_author.py gives the bytes of the file (--skip-author leaves this out)
  2  a `group` node with the path of the file loads it, in a scene of its own with a ground and a light. Each mesh output gets
     a Graph Mesh with such a node, an Output node with a material and a scene node that shows it, as an Output node publishes
     one mesh
  3  for each case of the demonstration (graph_demo_authors/<name>.py, DEMO): the values of the outputs, the fields of the mesh
     reports, and the warnings of every node of the graph and of the groups in it, which are the ones the case names and no other
  4  an image of each case (render_scene_image): logs/graph_demos/<name>.png for the first, <name>.<case>.png for the others,
     below the working directory of the editor

A file without an entry in graph_demo_authors, or an entry without its file, fails.

Usage: python3 scripts/graph_demos_verify.py [name ...] [--skip-author] [--editor PATH] [--cwd DIR]
Exit code 0 = pass.
"""

import argparse
import filecmp
import math
import os
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import editor_build  # noqa: E402
import graph_demo_author  # noqa: E402
import prepared_asset_verify as pav  # noqa: E402
from graph_demo_authors import DEMOS  # noqa: E402
from prepared_asset_verify import check  # noqa: E402

DEMO_PATH = "res/editor/graphs/demo"  # as a user types it: relative to the working directory, or to the resource root
IMAGE_SIZE = (1280, 720)
TOLERANCE = 1.0e-4
SUN_TURN, SUN_PITCH = -115.0, -128.0  # degrees about Y, then about X
GROUND_COLOR = [0.30, 0.32, 0.35]
OTHER_MATERIAL = {"base_color": [0.7, 0.7, 0.7]}  # of a mesh output the demonstration names no material for


def rotation(axis, degrees):
    half = math.radians(degrees) / 2.0
    return [axis[0] * math.sin(half), axis[1] * math.sin(half), axis[2] * math.sin(half), math.cos(half)]


def multiplied(a, b):
    ax, ay, az, aw = a
    bx, by, bz, bw = b
    return [aw * bx + ax * bw + ay * bz - az * by, aw * by - ax * bz + ay * bw + az * bx, aw * bz + ax * by - ay * bx + az * bw, aw * bw - ax * bx - ay * by - az * bz]


def is_equal(value, expected):
    """A number within TOLERANCE, a list by its entries with None for one that is not compared, anything else exactly."""
    if isinstance(expected, (list, tuple)):
        return isinstance(value, list) and len(value) == len(expected) and all(e is None or is_equal(v, e) for v, e in zip(value, expected))
    if isinstance(expected, bool) or not isinstance(expected, (int, float)):
        return value == expected
    return isinstance(value, (int, float)) and not isinstance(value, bool) and abs(value - expected) <= TOLERANCE


class Demo_scene:
    """A scene that shows one demonstration graph: a Graph Mesh with an instance of the file for each of its mesh outputs."""

    def __init__(self, editor, name, demo):
        self.editor, self.name, self.demo = editor, name, demo
        editor.call("create_scene")
        editor.wait_idle()
        self.scene = editor.scene_names()[-1]
        self.instances = {}  # mesh output: (Graph Mesh, its group node)
        self.make_stage()
        first = self.add_instance(f"{name} values")
        self.values_graph, self.values_node = f"{name} values", first["id"]
        self.group = first["group"]
        check(f"{name}: the file loads", not self.group["failed"] and self.group["error"] is None and self.group["outdated"] is None, str(self.group["error"]))
        self.outputs = [output["name"] for output in self.group["interface"]["outputs"]]
        self.mesh_outputs = [output["name"] for output in self.group["interface"]["outputs"] if output["type"] == "geometry"]
        check(f"{name}: the file has a mesh output", len(self.mesh_outputs) > 0, str(self.outputs))
        for output in self.mesh_outputs:
            self.show(output)

    def make_stage(self):
        editor, scene = self.editor, self.scene
        editor.call("set_scene_settings", {"scene_name": scene, "ambient_light": [0.22, 0.24, 0.28]})
        editor.call("create_material", {"scene_name": scene, "name": "ground", "base_color": GROUND_COLOR, "roughness": 0.9})
        editor.wait_idle()
        editor.call("create_shape", {"scene_name": scene, "shape": "box", "name": "ground", "size": [24.0, 0.2, 24.0], "position": [0.0, -0.1, 0.0],
                                     "motion_mode": "none", "material_name": "ground"})
        editor.call("create_light", {"scene_name": scene, "type": "directional", "name": "sun", "position": [0.0, 12.0, 0.0], "intensity": 3.0, "color": [1.0, 0.97, 0.9]})
        editor.wait_idle()
        sun = multiplied(rotation((0.0, 1.0, 0.0), SUN_TURN), rotation((1.0, 0.0, 0.0), SUN_PITCH))
        editor.call("set_node_transform", {"scene_name": scene, "node_name": "sun", "rotation_xyzw": sun})

    def add_instance(self, graph_mesh):
        """A Graph Mesh with a group node of the file, which is returned as get_geometry_graph gives it."""
        editor = self.editor
        editor.call("create_graph_mesh", {"scene_name": self.scene, "name": graph_mesh})
        node = editor.call("geometry_graph_add_node", {"type": "group"})["id"]
        editor.call("geometry_graph_set_parameter", {"node_id": node, "parameters": {"path": f"{DEMO_PATH}/{self.name}.json"}})
        return self.node(node)

    def node(self, node_id, mesh_report=False):
        return next(node for node in self.editor.call("get_geometry_graph", {"mesh_report": mesh_report})["nodes"] if node["id"] == node_id)

    def target(self, graph_mesh):
        self.editor.call("set_geometry_graph_target", {"graph_mesh": graph_mesh, "scene_name": self.scene})

    def show(self, output):
        """The mesh output through an Output node of a Graph Mesh of its own, on a scene node."""
        editor, graph_mesh = self.editor, f"{self.name} {output}"
        group = self.add_instance(graph_mesh)["id"]
        editor.call("create_material", {"scene_name": self.scene, "name": output, "roughness": 0.6, **self.demo.materials.get(output, OTHER_MATERIAL)})
        editor.wait_idle()
        published = editor.call("geometry_graph_add_node", {"type": "output"})["id"]
        editor.call("geometry_graph_set_parameter", {"node_id": published, "parameters": {"name": output, "material": output}})
        editor.call("geometry_graph_connect", {"source_node_id": group, "source_slot": self.outputs.index(output), "sink_node_id": published, "sink_slot": 0})
        editor.call("create_node", {"scene_name": self.scene, "name": output})
        editor.wait_idle()
        editor.call("set_node_graph_mesh", {"scene_name": self.scene, "node_name": output, "graph_mesh": graph_mesh})
        warnings = self.node(published).get("warnings", []) + self.node(group).get("warnings", [])
        check(f"{self.name}: output '{output}' is published without a warning", warnings == [], str(warnings))
        self.instances[output] = (graph_mesh, group)

    def set_values(self, values):
        for graph_mesh, node in [(self.values_graph, self.values_node), *self.instances.values()]:
            self.target(graph_mesh)
            self.editor.call("geometry_graph_set_parameter", {"node_id": node, "parameters": {"values": values}})
        self.target(self.values_graph)

    def warnings(self):
        """(node name, text) of every warning in the values graph, with the nodes of its groups at every depth."""
        self.target(self.values_graph)
        found = []

        def collect(path):
            for node in self.editor.call("get_geometry_graph")["nodes"]:
                found.extend((" / ".join([*path, node["name"]]), warning) for warning in node.get("warnings", []))
                if "group" in node:
                    self.editor.call("geometry_graph_group", {"action": "enter", "node_id": node["id"]})
                    collect([*path, node["name"]])
                    self.editor.call("geometry_graph_group", {"action": "leave"})

        collect([])
        return found

    def check_case(self, case, image):
        name, editor = self.name, self.editor
        label = f"{name}, {case.label}"
        self.set_values(case.values)
        node = self.node(self.values_node, mesh_report=True)
        payloads = dict(zip(self.outputs, node["output_payloads"]))
        for output, expected in case.outputs.items():
            value = payloads.get(output, {}).get("value")
            check(f"{label}: '{output}' is {expected}", is_equal(value, expected), str(value))
        for output, fields in case.reports.items():
            report = payloads.get(output, {}).get("mesh_report", {})
            for field, expected in fields.items():
                check(f"{label}: the report of '{output}' has {field} {expected}", is_equal(report.get(field), expected), str(report.get(field)))
        for output in self.mesh_outputs:
            facets = payloads[output].get("facet_count", 0)
            if output in case.empty:
                check(f"{label}: '{output}' has no facets, as the case means it", facets == 0, str(facets))
            else:
                check(f"{label}: '{output}' has facets", facets > 0, str(facets))
        # Inside the groups a warning has the names of the groups before it; a case names the node alone.
        warnings = sorted((path.split(" / ")[-1], text) for path, text in self.warnings())
        check(f"{label}: the warnings are the intended ones", warnings == sorted(case.warnings), str(warnings))
        editor.wait_idle()
        for output, (graph_mesh, _) in self.instances.items():
            self.target(graph_mesh)
            editor.call("get_geometry_graph")  # until the mesh of this case is published
        editor.wait_idle()
        camera = {"eye": self.demo.eye, "target": self.demo.target, "fov_y_degrees": 35.0, "near": 0.05, "far": 100.0}
        reply = editor.call("render_scene_image", {"scene": self.scene, "camera": camera, "width": IMAGE_SIZE[0], "height": IMAGE_SIZE[1], "output": "png", "path": image})
        check(f"{label}: an image is saved", os.path.isfile(image) and os.path.getsize(image) > 0 and reply.get("width") == IMAGE_SIZE[0], image)

    def close(self):
        self.editor.call("set_geometry_graph_target", {"graph_mesh": ""})
        self.editor.close(self.scene)


def run(editor, names, workdir, with_author):
    image_directory = os.path.join(workdir, "logs", "graph_demos")
    os.makedirs(image_directory, exist_ok=True)
    directory = os.path.join(pav.REPO_ROOT, DEMO_PATH)
    files = sorted(os.path.splitext(file)[0] for file in os.listdir(directory) if file.endswith(".json"))
    check("every file has its entry in graph_demo_authors, and every entry its file", files == sorted(DEMOS), f"files {files}, entries {sorted(DEMOS)}")
    with tempfile.TemporaryDirectory() as folder:
        for name in names:
            if with_author:
                made = os.path.join(folder, f"{name}.json")
                graph_demo_author.write(editor, name, made)
                check(f"{name}: the file is what scripts/graph_demo_author.py gives", filecmp.cmp(made, os.path.join(directory, f"{name}.json"), shallow=False))
            demo = DEMOS[name]
            scene = Demo_scene(editor, name, demo)
            for index, case in enumerate(demo.cases):
                scene.check_case(case, os.path.join(image_directory, f"{name}.png" if index == 0 else f"{name}.{case.label}.png"))
            scene.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("names", nargs="*", metavar="name", help="the demonstration graphs to check (default: all)")
    parser.add_argument("--skip-author", action="store_true", help="do not compare the files with what scripts/graph_demo_author.py gives")
    parser.add_argument("--editor", default=editor_build.default_editor(), help="editor binary (relative to the repository root or absolute)")
    parser.add_argument("--cwd", default=pav.REPO_ROOT, help="working directory of the editor: its config/, res/ and logs/")
    args = parser.parse_args()
    unknown = sorted(set(args.names) - set(DEMOS))
    if unknown:
        parser.error(f"no demonstration graph {', '.join(unknown)}; there are {', '.join(sorted(DEMOS))}")
    exe = args.editor if os.path.isabs(args.editor) else os.path.join(pav.REPO_ROOT, args.editor)
    start = time.monotonic()
    try:
        run(pav.Editor(exe, args.cwd), args.names or sorted(DEMOS), os.path.abspath(args.cwd), not args.skip_author)
    except Exception as error:  # noqa: BLE001 - a failed step is a failed check
        check("run completed without an error", False, f"{type(error).__name__}: {error}")
    finally:
        for launched in pav.LAUNCHED:
            launched.stop()
    failed = [label for label, ok in pav.RESULTS if not ok]
    print(f"\n{len(pav.RESULTS) - len(failed)}/{len(pav.RESULTS)} checks passed, {len(failed)} failed in {time.monotonic() - start:.0f} s")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
