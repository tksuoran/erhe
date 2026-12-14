#!/usr/bin/env python3
"""Verify that geometry edits keep the mesh node's place in the hierarchy.

doc/editor/operations.md "Primitive swaps keep the node in place": the
operations that swap a mesh's primitives (Mesh_operation,
Set_geometry_attribute, Move_mesh_vertices, Fork_geometry, Merge) leave the
Scene Hierarchy's sibling order as it was, on execute and on undo. Separate
(Separate_selection_operation) inserts its new node right after the original
and undo takes it out again.

Launches a headless editor (ERHE_AI_DRIVER=1), creates three boxes and after
every operation and every undo compares the get_scene_nodes order against the
baseline.

Usage:
    py -3 scripts/geometry_edit_node_order_verify.py [--editor <path to editor.exe>]

Exit code 0 when every check passes.
"""

import argparse
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from erhe_mcp import check_true, report  # noqa: E402
from prepared_asset_verify import add_editor_arguments, editor_client  # noqa: E402

BOXES = ["order_a", "order_b", "order_c"]


class Editor:
    def __init__(self, client, scene):
        self.c = client
        self.scene = scene

    def call(self, tool, args=None):
        return self.c.call(tool, args or {})

    def advance(self, frames=3):
        for _ in range(frames):
            self.call("advance_time", {"seconds": 0.016})

    def wait_idle(self, timeout=60.0):
        """Returns once no geometry operation runs or waits to apply."""
        deadline = time.monotonic() + timeout
        while not self.call("get_async_status")["idle"]:
            if time.monotonic() > deadline:
                raise RuntimeError("the editor does not become idle")

    def order(self):
        """(parent id, name) of every node, in scene tree walk order."""
        nodes = self.call("get_scene_nodes", {"scene_name": self.scene})["nodes"]
        return [(node.get("parent_id"), node["name"]) for node in nodes]

    def top_undo(self):
        undo = self.call("get_undo_redo_stack")["undo"]
        return undo[-1]["description"] if undo else ""

    def undo(self):
        self.call("undo", {})
        self.advance(3)

    def select(self, names):
        self.call("select_items", {"scene_name": self.scene, "paths": names})
        self.advance(3)


def check_order(e, label, expected):
    actual = e.order()
    detail = "" if actual == expected else f"expected {[n for _, n in expected]}, got {[n for _, n in actual]}"
    check_true(label, actual == expected, detail)


def check_operation(e, label, baseline, run):
    """Run one edit, then its undo; the order must match the baseline after each."""
    run()
    e.wait_idle()
    e.advance(3)
    check_order(e, f"{label}: order kept ({e.top_undo()})", baseline)
    e.undo()
    check_order(e, f"{label}: order kept after undo", baseline)


def run_checks(e):
    for name in BOXES:
        e.call("create_shape", {"scene_name": e.scene, "shape": "box", "name": name})
    e.advance(3)
    baseline = e.order()
    check_true("Boxes created", all(any(n == name for _, n in baseline) for name in BOXES))

    middle = BOXES[1]

    check_operation(e, "Catmull-Clark (Mesh_operation)", baseline,
                    lambda: e.call("catmull_clark", {"scene_name": e.scene, "node_name": middle}))

    check_operation(e, "Corner color (Set_geometry_attribute_operation)", baseline,
                    lambda: e.call("set_mesh_attribute_values", {
                        "scene_name": e.scene, "node_name": middle, "attribute": "corner_color_0",
                        "elements": [0, 1, 2, 3], "value": [1.0, 0.0, 0.0, 1.0]}))

    check_operation(e, "Vertex position cell edit", baseline,
                    lambda: e.call("set_mesh_attribute_values", {
                        "scene_name": e.scene, "node_name": middle, "attribute": "position",
                        "elements": [0], "value": [0.75, 0.5, 0.5]}))

    def move_vertices():
        e.call("select_mesh_components", {"scene_name": e.scene, "node_name": middle, "mode": "vertex", "vertices": [0, 1]})
        e.advance(3)
        e.call("transform_selection", {"translation": [0.0, 0.25, 0.0]})

    check_operation(e, "Vertex selection transform (Mesh_component_transform)", baseline, move_vertices)
    e.call("clear_mesh_component_selection", {})
    e.call("set_mesh_component_mode", {"mode": "object"})
    e.advance(3)

    # A pasted copy shares the Geometry, so a vertex move on it forks first.
    e.call("clipboard_copy_nodes", {"scene_name": e.scene, "node_ids": [
        node["id"] for node in e.call("get_scene_nodes", {"scene_name": e.scene})["nodes"] if node["name"] == middle
    ]})
    e.select([BOXES[0]])
    e.call("clipboard_paste", {"scene_name": e.scene})
    e.advance(5)
    shared_baseline = e.order()
    pasted = [name for _, name in shared_baseline if name not in {n for _, n in baseline}]
    check_true("Paste created one copy", len(pasted) == 1, f"new nodes {pasted}")
    if len(pasted) == 1:
        def fork_move():
            e.call("select_mesh_components", {"scene_name": e.scene, "node_name": pasted[0], "mode": "vertex", "vertices": [0]})
            e.advance(3)
            e.call("transform_selection", {"translation": [0.0, 0.25, 0.0]})

        check_operation(e, "Vertex selection transform on shared geometry (fork)", shared_baseline, fork_move)
        e.call("clear_mesh_component_selection", {})
        e.call("set_mesh_component_mode", {"mode": "object"})
        e.advance(3)
    e.undo()  # the paste
    check_order(e, "Paste undone", baseline)

    # Merge the outer two boxes: the middle one stays between the positions
    # the merged sources held.
    e.call("set_window_visibility", {"title": "Operations", "visible": True, "focus": True})
    e.advance(3)
    e.select([BOXES[0], BOXES[2]])
    # The Components section is tall enough to push the later sections below
    # the window's visible area (items there are not submitted); collapse it
    # for the click and open it again after.
    e.call("imgui_click", {"window": "Operations", "label": "Components"})
    e.advance(3)
    e.call("imgui_click", {"window": "Operations", "label": "Merge"})
    e.advance(5)
    e.call("imgui_click", {"window": "Operations", "label": "Components"})
    e.advance(3)
    merged = e.order()
    remaining = [entry for entry in merged if entry[1] in BOXES]
    check_true(f"Merge removed one source ({e.top_undo()})", len(remaining) == 2, f"{remaining}")
    kept = [entry for entry in baseline if entry in merged] == merged
    check_true("Merge keeps the survivor's place", kept,
               "" if kept else f"baseline {[n for _, n in baseline]}, merged {[n for _, n in merged]}")
    e.undo()
    check_order(e, "Merge undo restores the sources at their places", baseline)

    # Separate one face of the middle box: the new node goes right after it,
    # under the same parent; undo takes it out.
    e.select([])
    e.call("select_mesh_components", {"scene_name": e.scene, "node_name": middle, "mode": "face", "facets": [0]})
    e.advance(3)
    result = e.call("separate_mesh_selection", {})
    e.advance(5)
    new_name = result.get("node_name", "")
    middle_entry = next(entry for entry in baseline if entry[1] == middle)
    expected = list(baseline)
    expected.insert(baseline.index(middle_entry) + 1, (middle_entry[0], new_name))
    check_order(e, f"Separate inserts '{new_name}' right after the original ({e.top_undo()})", expected)
    e.undo()
    check_order(e, "Separate undo removes the new node", baseline)
    e.call("clear_mesh_component_selection", {})
    e.call("set_mesh_component_mode", {"mode": "object"})
    e.advance(3)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    add_editor_arguments(parser)
    args = parser.parse_args()
    with editor_client(args) as client:
        scene = client.call("list_scenes")["scenes"][0]["name"]
        run_checks(Editor(client, scene))
    return report()


if __name__ == "__main__":
    sys.exit(main())
