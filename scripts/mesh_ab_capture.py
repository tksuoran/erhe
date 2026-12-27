#!/usr/bin/env python3
"""Deterministic image of a scene with the mesh optimizer on or off (doc/erhe/meshoptimizer_integration.md "How to verify").

    python3 scripts/mesh_ab_capture.py <off|on> <out.png> [--scene <file>] [--editor <path>]
                                       [--exposure <float>] [--camera-node <name>]

Each call launches one headless editor in a run directory of its own under
logs/mesh_ab/ (config/ copied with optimize_meshes set, so the working copy's
config/ is untouched), opens the scene, turns DDGI off and pauses the clock,
and renders the scene offscreen (render_scene_image: no editor UI) from a 3/4
view of the whole scene, or through an authored camera with --camera-node.

Capture a same-setting pair first and confirm it is identical before believing
an A/B number, use the same editor for both sides, and LOOK at the image: a
saturated image equals another saturated one. The saturated share of the
pixels is printed; Bistro needs --exposure 0.001.
"""

import argparse
import math
import os
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(REPO, "scripts"))
import editor_build  # noqa: E402
import render_thread_bench as rtb  # noqa: E402
from prepared_asset_verify import Editor  # noqa: E402

DEFAULT_SCENE = "res/editor/assets/ABeautifulGame.glb"
WIDTH, HEIGHT = 1600, 900


def whole_scene_camera(editor, scene):
    """A fixed 3/4 view of the union of the top nodes' bounds."""
    bounds = []
    for node in editor.call("get_scene_nodes", {"scene_name": scene})["nodes"]:
        if node.get("parent") == "root":
            aabb = editor.call("get_node_details", {"scene_name": scene, "node_id": node["id"]}).get("subtree_world_aabb")
            if aabb:
                bounds.append(aabb)
    if not bounds:
        raise RuntimeError(f"{scene} has no meshes to frame")
    low  = [min(aabb["min"][i] for aabb in bounds) for i in range(3)]
    high = [max(aabb["max"][i] for aabb in bounds) for i in range(3)]
    center   = [0.5 * (low[i] + high[i]) for i in range(3)]
    diagonal = math.dist(low, high)
    eye = [center[0] + 0.55 * diagonal, center[1] + 0.45 * diagonal, center[2] + 0.55 * diagonal]
    return {"eye": eye, "target": center, "near": max(0.001 * diagonal, 0.01), "far": 8.0 * diagonal}


def saturated_percent(path):
    import numpy as np
    from PIL import Image
    return 100.0 * float((np.asarray(Image.open(path).convert("RGB")) >= 254).all(axis=2).mean())


def capture(out_path, mesh_memory, scene_path=DEFAULT_SCENE, editor_exe=None, exposure=1.0, camera_node=None, inspect=None):
    """One editor launch with mesh_memory (a dict over mesh_memory.json); inspect(editor, scene) runs after the image."""
    root = os.path.join(REPO, "logs", "mesh_ab")
    os.makedirs(root, exist_ok=True)
    overrides = [f"mesh_memory.json:{key}={str(value).lower()}" for key, value in mesh_memory.items()]
    run_dir = rtb.make_run_dir(
        argparse.Namespace(overrides=overrides, viewport_size=""), rtb.Path(root), os.path.splitext(os.path.basename(out_path))[0], []
    )
    editor = Editor(editor_exe or editor_build.default_editor(), str(run_dir))
    try:
        scene = editor.open_foreign(scene_path)
        editor.call("set_ddgi", {"enabled": False})
        editor.call("advance_time", {"mode": "paused"})
        editor.wait_frames(8)
        request = {"scene": scene, "width": WIDTH, "height": HEIGHT, "output": "png", "path": os.path.abspath(out_path)}
        if camera_node:
            request["camera_node"] = camera_node
        else:
            request["camera"] = dict(whole_scene_camera(editor, scene), exposure=exposure)
        editor.call("render_scene_image", request, timeout_s=300.0)
        print(f"{out_path}: {', '.join(overrides)}; {saturated_percent(out_path):.1f} % saturated")
        return inspect(editor, scene) if inspect else None
    finally:
        editor.stop_or_raise()


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("mode", choices=("off", "on"), help="optimize_meshes")
    parser.add_argument("out", help="image to write")
    parser.add_argument("--scene", default=DEFAULT_SCENE)
    parser.add_argument("--editor", default=editor_build.default_editor())
    parser.add_argument("--exposure", type=float, default=1.0, help="of the 3/4 view; an authored camera has its own")
    parser.add_argument("--camera-node", default=None, help="render through this camera of the scene")
    args = parser.parse_args()
    capture(args.out, {"optimize_meshes": args.mode == "on"}, args.scene, args.editor, args.exposure, args.camera_node)


if __name__ == "__main__":
    main()
