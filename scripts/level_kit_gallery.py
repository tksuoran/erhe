#!/usr/bin/env python3
"""Build a gallery of every level kit shape in a running editor, and save it.

Usage:
    python3 scripts/level_kit_gallery.py [--port N] [--save <scene path>]

Creates a new scene in the editor that answers on the MCP port (default 3743),
places every shape that level_get_kits lists at its default values, one row
per kit along +X (rows toward -Z, 1.5 m between pieces, 3 m between rows),
each piece named by its shape id, adds a directional light "Gallery sun"
tilted down about 60 degrees, and saves the scene to the given path
(default res/editor/scenes/level_kit_gallery.glb, which becomes the scene's
source). The pieces keep their palette materials.
"""

import argparse
import json
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mcp_call import rpc  # noqa: E402

PIECE_GAP = 1.5
ROW_GAP   = 3.0


def make_caller(port):
    def call(name, args=None):
        reply = rpc(port, "tools/call", {"name": name, "arguments": args or {}})
        if "error" in reply:
            raise RuntimeError(f"{name}: {reply['error']}")
        result = reply["result"]
        text = result["content"][0]["text"]
        if result.get("isError"):
            raise RuntimeError(f"{name}: {text[:500]}")
        try:
            return json.loads(text)
        except json.JSONDecodeError:
            return text
    return call


def scene_names(call):
    return [s["name"] if isinstance(s, dict) else s for s in call("list_scenes").get("scenes", [])]


def main():
    parser = argparse.ArgumentParser(description="Build and save a gallery of every level kit shape")
    parser.add_argument("--port", type=int, default=3743, help="MCP port of the running editor")
    parser.add_argument("--save", default="res/editor/scenes/level_kit_gallery.glb", help="scene path to save to")
    args = parser.parse_args()
    call = make_caller(args.port)

    before = set(scene_names(call))
    call("create_scene")
    # The creation completes on a later frame; wait for list_scenes to report it.
    deadline = time.time() + 30.0
    scene = None
    while (scene is None) and (time.time() < deadline):
        new = [name for name in scene_names(call) if name not in before]
        scene = new[0] if new else None
    if scene is None:
        raise RuntimeError("the new scene did not appear in list_scenes")
    print(f"scene {scene}", flush=True)

    by_kit = {}
    for shape in call("level_get_kits", {"scene_name": scene})["shapes"]:
        by_kit.setdefault(shape["kit"], []).append(shape)

    z = 0.0
    total = 0
    for kit, shapes in by_kit.items():
        x = 0.0
        depth = 0.0
        pieces = []
        for shape in shapes:
            bounds = shape["default_bounds"]
            size_x = bounds["max"][0] - bounds["min"][0]
            size_z = bounds["max"][2] - bounds["min"][2]
            # The bounds' minimum x and maximum z at the running corner, so neighbours never overlap.
            pieces.append({"shape": shape["id"], "position": [x - bounds["min"][0], 0.0, z - bounds["max"][2]], "name": shape["id"]})
            x += size_x + PIECE_GAP
            depth = max(depth, size_z)
        call("level_place_pieces", {"scene_name": scene, "pieces": pieces})
        print(f"{kit}: {len(pieces)} pieces, row {x:.1f} m wide", flush=True)
        total += len(pieces)
        z -= depth + ROW_GAP
    print(f"placed {total}", flush=True)

    sun = call("create_light", {"scene_name": scene, "type": "directional", "name": "Gallery sun", "intensity": 3.0, "position": [0.0, 20.0, 10.0]})
    call("set_node_transform", {"scene_name": scene, "node_id": sun["node_id"], "translation": [0.0, 20.0, 10.0], "rotation_xyzw": [-0.45, 0.2, 0.09, 0.866]})

    saved = call("save_scene", {"scene_name": scene, "path": args.save, "set_as_source": True})
    job = saved.get("job_id")
    deadline = time.time() + 120.0
    while (job is not None) and (time.time() < deadline):
        status = call("get_save_status", {"job_id": job})
        if status.get("state") not in ("pending", "running"):
            print(f"save {status.get('state')}: {args.save} ({status.get('file_bytes')} bytes)", flush=True)
            return 0 if status.get("saved") else 1
    raise RuntimeError("the save did not finish")


if __name__ == "__main__":
    sys.exit(main())
