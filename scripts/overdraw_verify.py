"""Numeric verification of the viewport overdraw counting
(doc/plans/overdraw_visualization.md "Verification").

Launches a headless editor, or drives the one on --port, over MCP
(doc/agents/editor_runs.md): creates a new
scene, points its camera down -Z and stacks N full-screen rectangles facing
it, then reads get_overdraw_stats with the overdraw visualization in both
counting modes, for each material blending mode and on the bucket path and
the draw-list path (culling classification cpu and gpu). Every pixel of the
viewport is covered by every rectangle, so the histogram has one bin. Mode
shaded:

- alpha_test: N per pixel in any draw order (a discarding variant keeps
  the late depth test and counts every rasterized fragment);
- opaque at N distinct depths: 1 per pixel created near first, N created
  far first (early depth test; the passes draw in creation order);
- alpha_blend at N distinct depths: between 1 and N per pixel, the same
  count everywhere (the translucent passes depth-test and write depth like
  the opaque ones).

Mode rasterized: N per pixel in every case (every rasterized fragment
counts, whatever the depth test does).

These run with occlusion culling off. With it on (draw lists, gpu
classification), the rectangles behind the nearest one are culled, so the
distinct-depth opaque stacks count 1 per pixel in both modes, the rasterized
count included: what occlusion culling removes.
- opaque coplanar: 1 per pixel (only the first draw passes the depth test).

Each measurement is repeated through render_scene_image output "overdraw"
(O6) from the scene camera at the viewport's size: the image has the
requested size and its statistics equal the viewport's.

When shader analytics are loaded (the editor's background analysis, or
--shader-analytics), the alpha_test stack is counted in the cost mode
(doc/plans/shader_cost.md B2) for every metric load_shader_analytics lists:
no variant lacks analytics, the stack weighs more than 0 (0 in the texture
metrics: its unlit material samples none), and render_scene_image
overdraw_mode "cost" reports the same max weight, covered pixels and max
value as the viewport.

Then turns the mode off and checks the statistics are released.

Usage: python3 scripts/overdraw_verify.py [--count N] [--editor PATH | --port N]
Exit code 0 = pass.
"""

import argparse
import os
import struct
import sys
import time

from erhe_mcp import check_refused, check_true, report, skip
from mcp_viewport_isolation import isolate_viewport
from prepared_asset_verify import add_editor_arguments, editor_client


def create_scene(client, timeout_s=10.0):
    """A new scene's name, or None when it did not appear."""
    before = {s["name"] for s in client.call("list_scenes")["scenes"]}
    client.call("create_scene")
    deadline = time.monotonic() + timeout_s
    while time.monotonic() < deadline:
        added = [s["name"] for s in client.call("list_scenes")["scenes"] if s["name"] not in before]
        if added:
            return added[0]
    return None


def wait_for_stats(client, viewport, min_frame_index, timeout_s=20.0):
    deadline = time.time() + timeout_s
    stats = {}
    while time.time() < deadline:
        stats = client.call("get_overdraw_stats", {"viewport": viewport})
        if stats.get("valid") and (stats.get("frame_index", 0) > min_frame_index) and (stats.get("counted_mode") == stats.get("mode")):
            return stats
    raise RuntimeError(f"no overdraw statistics newer than frame {min_frame_index}: {stats}")


def settled_stats(client, viewport):
    """Statistics of a frame that counted the current scene state: waits for
    two retired frames after the call (edits reach the frame prepared after
    them)."""
    first = wait_for_stats(client, viewport, 0)
    second = wait_for_stats(client, viewport, first["frame_index"] + 4)
    return wait_for_stats(client, viewport, second["frame_index"])


def single_bin(stats):
    """The count every pixel has, or None when the counts differ. With MSAA
    the pixels on the shared diagonal of a rectangle's two triangles run
    the shader once per triangle, so up to one row's worth of pixels (the
    diagonal crosses each row once) may count more."""
    histogram = stats["histogram"]
    total     = stats["width"] * stats["height"]
    count     = max(range(len(histogram)), key=lambda c: histogram[c])
    if (total - histogram[count]) > stats["height"]:
        return None
    return count


def png_size(path):
    with open(path, "rb") as handle:
        header = handle.read(24)
    return struct.unpack(">II", header[16:24])


def scene_image_stats(client, scene, mode, width, height, extra=None):
    """render_scene_image output overdraw from the scene camera (O6)."""
    path = os.path.join("logs", "overdraw_verify_scene_image.png")
    reply = client.call("render_scene_image", dict({
        "scene": scene, "camera_node": "Camera", "width": width, "height": height,
        "output": "overdraw", "overdraw_mode": mode, "path": path
    }, **(extra or {})))
    return reply, png_size(path)


def wait_for_analysis(client, timeout_s=300.0):
    """The loaded analytics once the background analysis is idle; None when there are none."""
    deadline = time.time() + timeout_s
    while time.time() < deadline:
        analytics = client.call("load_shader_analytics", {})
        service = analytics.get("service") or {}
        if (not service) or ((service.get("queued") == 0) and (service.get("running") == 0)):
            return analytics if analytics.get("loaded") else None
        client.call("wait_frames", {"frames": 1})
    raise RuntimeError("the background shader analysis did not finish")


def check_cost_mode(client, scene, viewport, n):
    """The cost mode of the viewport and of render_scene_image, per metric."""
    analytics = wait_for_analysis(client)
    if analytics is None:
        skip("cost mode", "no shader analytics loaded")
        return
    for metric in analytics["metrics"]:
        name = metric["metric"]
        result = client.call("set_overdraw_visualization", {"viewport": viewport, "mode": "cost", "metric": name})
        check_true(f"set_overdraw_visualization cost {name}", (result.get("mode") == "cost") and (result.get("metric") == name), str(result))
        stats = settled_stats(client, viewport)
        weight = stats["max_weight"]
        # The stack's unlit material samples no texture: its texture metrics weigh 0.
        samples_textures = any(word in name for word in ("texture", "samples"))
        check_true(
            f"cost {name}: no variant lacks analytics and the stack weighs {'0' if samples_textures else 'more than 0'}",
            (stats.get("missing_variants") == 0) and ((weight == 0) if samples_textures else (weight > 0)),
            str(stats)
        )
        reply, size = scene_image_stats(client, scene, "cost", stats["width"], stats["height"], {"metric": name})
        image_stats = reply.get("overdraw_statistics", {})
        check_true(
            f"cost {name}: render_scene_image matches the viewport",
            (size == (stats["width"], stats["height"])) and image_stats.get("valid") and
            (image_stats.get("counted_mode") == "cost") and (image_stats.get("metric") == name) and
            (image_stats.get("max_weight") == weight) and (image_stats.get("covered_pixels") == stats["covered_pixels"]) and
            (image_stats.get("max_value") == stats["max_value"]) and (reply.get("metric") == name),
            f"image {image_stats}, reply metric {reply.get('metric')} max_value {reply.get('max_value')}, viewport {stats}"
        )
        print(f"cost {name:28} max weight {weight} ({stats['max_value']} {metric['title']}) covered {stats['covered_pixels']}")
    # max_value sets the white point in metric units: 100 weight units.
    first = analytics["metrics"][0]
    max_value = 100.0 * first["weight_scale"]
    reply, _ = scene_image_stats(client, scene, "cost", 64, 64, {"metric": first["metric"], "max_value": max_value})
    check_true("render_scene_image cost max_value", (reply.get("max_count") == 100) and (abs(reply.get("max_value", 0.0) - max_value) < 1.0e-9), str(reply))


def run(client, n) -> int:
    scene = create_scene(client)
    check_true("scene created", scene is not None)
    if scene is None:
        return report()

    target = isolate_viewport(client.call, scene_name=scene)
    viewport = target["title"]

    # The camera at z = 10 looking down -Z (identity rotation).
    client.call("set_node_transform", {"scene_name": scene, "node_name": "Camera", "translation": [0.0, 0.0, 10.0], "rotation_xyzw": [0.0, 0.0, 0.0, 1.0]})

    materials = {
        "opaque":      {"blending_mode": "opaque"},
        "alpha_test":  {"blending_mode": "alpha_test", "alpha_cutoff": 0.5, "opacity": 1.0},
        "alpha_blend": {"blending_mode": "alpha_blend", "opacity": 0.5},
    }
    for name, fields in materials.items():
        client.call("create_material", {"scene_name": scene, "name": f"overdraw_{name}", "base_color": [0.5, 0.5, 0.5], "bxdf_model": "unlit", **fields})

    def make_stack(material, depths):
        names = []
        for i, z in enumerate(depths):
            node_name = f"overdraw_{material}_{i}"
            client.call("create_shape", {
                "scene_name":    scene,
                "shape":         "rectangle",
                "name":          node_name,
                "front_face":    True,
                "back_face":     False,
                "material_name": f"overdraw_{material}",
                "motion_mode":   "none",
                "position":      [0.0, 0.0, z],
                "scale":         [200.0, 200.0, 1.0]
            })
            names.append(node_name)
        return names

    def remove(names):
        client.call("delete_nodes", {"scene_name": scene, "names": names})

    configurations = [
        ("bucket",          {"draw_lists": False, "classification": "cpu", "occlusion": False}),
        ("draw lists cpu",  {"draw_lists": True,  "classification": "cpu", "occlusion": False}),
        ("draw lists gpu",  {"draw_lists": True,  "classification": "gpu", "occlusion": False}),
    ]
    occlusion_configuration = ("occlusion", {"draw_lists": True, "classification": "gpu", "occlusion": True})

    distinct = [-float(i) for i in range(n)]
    far_first = list(reversed(distinct))
    coplanar = [0.0] * n
    any_order = lambda c: 1 <= c <= n
    exactly_n = lambda c: c == n
    exactly_1 = lambda c: c == 1
    # (name, material, depths, {mode: (accept, expected)}, occlusion culled)
    cases = [
        ("alpha_test distinct",  "alpha_test",  distinct,  {"shaded": (exactly_n, f"== {n}"),      "rasterized": (exactly_n, f"== {n}")}, False),
        ("alpha_blend distinct", "alpha_blend", distinct,  {"shaded": (any_order, f"in 1..{n}"),   "rasterized": (exactly_n, f"== {n}")}, False),
        ("opaque near first",    "opaque",      distinct,  {"shaded": (exactly_1, "== 1"),         "rasterized": (exactly_n, f"== {n}")}, True),
        ("opaque far first",     "opaque",      far_first, {"shaded": (exactly_n, f"== {n}"),      "rasterized": (exactly_n, f"== {n}")}, True),
        ("opaque coplanar",      "opaque",      coplanar,  {"shaded": (exactly_1, "== 1"),         "rasterized": (exactly_n, f"== {n}")}, False),
    ]
    for case_name, material, depths, expectations, occlusion_culled in cases:
        names = make_stack(material, depths)
        for mode, (accept, expected) in expectations.items():
            result = client.call("set_overdraw_visualization", {"viewport": viewport, "mode": mode})
            check_true(f"set_overdraw_visualization {mode}", result.get("mode") == mode, str(result))
            runs = [(configuration_name, configuration, accept, expected) for configuration_name, configuration in configurations]
            if occlusion_culled:
                runs.append((occlusion_configuration[0], occlusion_configuration[1], exactly_1, "== 1"))
            for configuration_name, configuration, accept, expected in runs:
                client.call("set_draw_lists_enabled", {"enabled": configuration["draw_lists"]})
                client.call("set_culling_classification", {"mode": configuration["classification"]})
                client.call("set_occlusion_culling", {"enabled": configuration["occlusion"]})
                stats = settled_stats(client, viewport)
                count = single_bin(stats)
                check_true(
                    f"{case_name} / {mode} / {configuration_name}: every pixel counts {expected}",
                    (count is not None) and accept(count),
                    f"count {count}, max {stats['max_count']}, covered {stats['covered_pixels']} of {stats['width']}x{stats['height']}, "
                    f"histogram head {stats['histogram'][:n + 2]}"
                )
                print(f"{case_name:22} {mode:10} {configuration_name:16} count {count} invocations {stats['invocations_total']}")
                reply, size = scene_image_stats(client, scene, mode, stats["width"], stats["height"])
                image_stats = reply.get("overdraw_statistics", {})
                if configuration["occlusion"]:
                    # A capture renders one frame and has no previous frame's
                    # occlusion test, so it culls nothing: the counts without
                    # occlusion culling.
                    image_accept, image_expected = expectations[mode]
                    image_count = single_bin(image_stats) if image_stats.get("valid") else None
                    matches = (image_count is not None) and image_accept(image_count)
                    label = f"counts {image_expected} (no occlusion culling in a one-frame capture)"
                else:
                    matches = image_stats.get("histogram") == stats["histogram"]
                    label = "matches the viewport"
                check_true(
                    f"{case_name} / {mode} / {configuration_name}: render_scene_image overdraw {label}",
                    (size == (stats["width"], stats["height"])) and image_stats.get("valid") and
                    (image_stats.get("counted_mode") == mode) and matches,
                    f"png {size}, image invocations {image_stats.get('invocations_total')} vs viewport {stats['invocations_total']}, "
                    f"image histogram head {image_stats.get('histogram', [])[:n + 2]}"
                )
        remove(names)

    client.call("set_draw_lists_enabled", {"enabled": True})
    client.call("set_culling_classification", {"mode": "gpu"})
    client.call("set_occlusion_culling", {"enabled": False})
    names = make_stack("alpha_test", distinct)
    check_cost_mode(client, scene, viewport, n)
    remove(names)

    has_analytics = client.call("load_shader_analytics", {}).get("loaded")
    no_analytics  = "mode cost needs shader analytics"
    for bad_args, label, reason in (
        ({"output": "overdraw", "overdraw_mode": "bogus"}, "an unknown overdraw_mode", "'overdraw_mode' must be"),
        ({"output": "overdraw", "shader_debug": 37}, "shader_debug", "'shader_debug' must be 0"),
        ({"output": "png", "overdraw_mode": "shaded"}, "overdraw_mode without output overdraw", "apply to output \"overdraw\" only"),
        ({"output": "overdraw", "overdraw_mode": "shaded", "metric": "mali_cycles"}, "metric without overdraw_mode cost", "apply to overdraw_mode \"cost\" only"),
        ({"output": "overdraw", "overdraw_mode": "cost", "metric": "bogus"}, "an unknown metric", "is not a shader cost metric" if has_analytics else no_analytics),
        ({"output": "overdraw", "overdraw_mode": "cost", "max_value": 10.0, "max_count": 10}, "max_value with max_count", "not both" if has_analytics else no_analytics),
    ):
        arguments = dict({"scene": scene, "camera_node": "Camera", "width": 64, "height": 64}, **bad_args)
        check_refused(f"render_scene_image refuses {label}", lambda: client.call("render_scene_image", arguments), reason)

    client.call("set_overdraw_visualization", {"viewport": viewport, "mode": "off"})
    deadline = time.monotonic() + 10.0
    while True:
        stats = client.call("get_overdraw_stats", {"viewport": viewport})
        if (stats.get("valid") is False) or (time.monotonic() > deadline):
            break
    check_true("mode off releases the statistics", (stats.get("mode") == "off") and (stats.get("valid") is False), str(stats))

    client.call("set_draw_lists_enabled", {"enabled": True})
    return report()


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--count", type=int, default=4, help="rectangles per stack")
    add_editor_arguments(parser)
    args = parser.parse_args()
    with editor_client(args) as client:
        return run(client, args.count)


if __name__ == "__main__":
    sys.exit(main())
