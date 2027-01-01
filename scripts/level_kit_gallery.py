#!/usr/bin/env python3
"""Build a gallery of every level kit shape in a running editor, and save it.

Usage:
    python3 scripts/level_kit_gallery.py [--port N] [--save <scene path>] [--images <directory>] [--shapes <ids>]

Creates a new scene in the editor that answers on the MCP port (default 3743),
places every shape that level_get_kits lists at its default values, one row
per kit along +X (rows toward -Z, 1.5 m between pieces, 3 m between rows),
each piece named by its shape id, adds a directional light "Gallery sun"
tilted down about 60 degrees, and saves the scene to the given path
(default res/editor/scenes/level_kit_gallery.glb, which becomes the scene's
source). The pieces keep their palette materials.

--images <directory> then writes gallery_<shape id>.png there for every shape,
or for the shapes --shapes names (shape ids and id prefixes with commas
between them): the piece in its row from the front, a little from the right
and above, with its neighbours at the sides. The images are rendered with an
ambient light that the saved scene does not have.
"""

import argparse
import json
import math
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mcp_call import rpc  # noqa: E402

PIECE_GAP = 1.5
ROW_GAP   = 3.0

IMAGE_SIZE      = (1600, 900)
IMAGE_FOV_Y     = 35.0                # degrees
IMAGE_DIRECTION = (0.35, 0.5, 1.0)    # from the piece to the camera
IMAGE_MARGIN    = 1.25                # of the distance at which the bounds fill the image
IMAGE_AMBIENT   = [0.25, 0.27, 0.3]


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


def render_images(call, scene, directory, prefixes):
    """An image of each piece whose shape id starts with one of the prefixes; the paths."""
    os.makedirs(directory, exist_ok=True)
    call("set_scene_settings", {"scene_name": scene, "ambient_light": IMAGE_AMBIENT})
    length = math.sqrt(sum(v * v for v in IMAGE_DIRECTION))
    paths = []
    for piece in call("level_get_pieces", {"scene_name": scene})["pieces"]:
        if not any(piece["shape"].startswith(prefix) for prefix in prefixes):
            continue
        low, high = piece["world_aabb"]["min"], piece["world_aabb"]["max"]
        center = [(a + b) / 2.0 for a, b in zip(low, high)]
        radius = 0.5 * math.sqrt(sum((b - a) ** 2 for a, b in zip(low, high)))
        distance = IMAGE_MARGIN * radius / math.sin(math.radians(IMAGE_FOV_Y) / 2.0)
        eye = [center[i] + IMAGE_DIRECTION[i] / length * distance for i in range(3)]
        path = os.path.abspath(os.path.join(directory, f"gallery_{piece['shape']}.png"))
        call("render_scene_image", {"scene": scene, "width": IMAGE_SIZE[0], "height": IMAGE_SIZE[1], "output": "png", "path": path,
                                    "camera": {"eye": eye, "target": center, "fov_y_degrees": IMAGE_FOV_Y, "near": 0.05, "far": distance + 200.0,
                                               "shadow_range": max(22.0, 2.0 * distance)}})
        paths.append(path)
    return paths


def main():
    parser = argparse.ArgumentParser(description="Build and save a gallery of every level kit shape")
    parser.add_argument("--port", type=int, default=3743, help="MCP port of the running editor")
    parser.add_argument("--save", default="res/editor/scenes/level_kit_gallery.glb", help="scene path to save to")
    parser.add_argument("--images", default="", help="directory for an image of each shape in the gallery (default: no images)")
    parser.add_argument("--shapes", default="", help="with --images: only these shape ids and id prefixes, with commas between them")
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
    status = None
    while (job is not None) and (time.time() < deadline):
        status = call("get_save_status", {"job_id": job})
        if status.get("state") not in ("pending", "running"):
            print(f"save {status.get('state')}: {args.save} ({status.get('file_bytes')} bytes)", flush=True)
            break
    else:
        raise RuntimeError("the save did not finish")
    if args.images:
        prefixes = [prefix for prefix in args.shapes.split(",") if prefix] or [""]
        for path in render_images(call, scene, args.images, prefixes):
            print(f"image {path}", flush=True)
    return 0 if status.get("saved") else 1


if __name__ == "__main__":
    sys.exit(main())
