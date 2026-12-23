#!/usr/bin/env python3
"""Comprehensive procedural texture graph smoke test.

Drives the in-editor MCP server (headless build: Vulkan, Metal or Metal 4) through the whole
texture graph feature: every node type constructs with the expected pins and
default parameters, parameter sweeps round-trip with undo/redo, out-of-range
parameter abuse never crashes, connect/disconnect obey the pin rules (any
two of f / rgb / rgba link with a hidden conversion; self links and cycles
are rejected), undo/redo of add + connect +
parameter edits, and - the core "it actually renders" proof - export_png of a
uniform node whose center pixel must match the set color, a perlin node whose
output must vary, and the Output node's baked subtree. Graphs only live in the
content library (no window scratch, no graph files): every block starts by
creating + selecting a fresh Graph_texture asset (fresh_graph()); persistence
is scene save/load, covered by section_graph_texture_asset. Prints a
structured PASS/FAIL report and exits non-zero on any failure.

Launches its own headless editor through prepared_asset_verify.Editor
(--editor <path>; doc/testing.md "Verify scripts") and stops it by pid. With
--port <n> it drives an editor someone else launched instead (nothing is
launched or stopped). Waits read editor frames (the wait_frames tool), never
wall time. The "all node types" checks compare with
texture_graph_list_node_types; NODE_SPECS holds only the default-parameter
rows of the nodes listed there.
--cwd selects the editor working directory and --jobs runs section groups side by side.
--only <name>[,<name>...] runs the named sections (section_ prefix optional). Texture
graph evaluation is synchronous (doc/editor/texture_graph.md decision 8), so a
get_texture_graph after a mutation reads settled state with no async barrier.
"""

import argparse
import contextlib
import json
import math
import os
import re
import pathlib
import sqlite3
import struct
import sys
import time
import urllib.request
import zlib

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import editor_build  # noqa: E402
import verify_jobs  # noqa: E402
from erhe_mcp import McpClient, wait_for_save  # noqa: E402
from prepared_asset_verify import REPO_ROOT, Editor, png_bytes  # noqa: E402
from verify_window_layout import Window_layout  # noqa: E402

DEFAULT_EDITOR = editor_build.default_editor()
PORT = 3743
LOG_PATH = pathlib.Path(editor_build.log_path())
TMP_DIR = pathlib.Path(REPO_ROOT) / "logs" / "texgraph_smoke"
CLIENT = None
WINDOW_LAYOUT = None
RESULTS = []


# ------------------------------------------------------------------ transport

def rpc(method, params, timeout=180):
    body = json.dumps({"jsonrpc": "2.0", "id": 1, "method": method, "params": params}).encode("utf-8")
    request = urllib.request.Request(f"http://127.0.0.1:{PORT}/mcp", data=body, headers=CLIENT.headers)
    with urllib.request.urlopen(request, timeout=timeout) as response:
        return json.loads(response.read().decode("utf-8"))


def call_once(tool, args=None, timeout=180):
    payload = rpc("tools/call", {"name": tool, "arguments": args or {}}, timeout=timeout)
    if "error" in payload:
        raise RuntimeError(f"{tool}: {payload['error']}")
    result = payload.get("result", {})
    content = result.get("content")
    text = content[0]["text"] if (isinstance(content, list) and content and "text" in content[0]) else ""
    if result.get("isError", False):
        raise RuntimeError(f"{tool}: {text}")
    try:
        return json.loads(text)
    except (json.JSONDecodeError, TypeError):
        return text


def wait_frames(frames=1):
    """Yield for editor frames; a busy server just ends the yield early."""
    try:
        call_once("wait_frames", {"frames": frames})
    except RuntimeError as error:
        if not is_busy_error(error):
            raise


def is_busy_error(error):
    text = str(error)
    return ("Request timed out" in text) or ("Server busy" in text)


# Texture graph evaluation is cheap (string composition) and synchronous, but
# export_png submits a GPU mini-frame and waits idle; keep the geometry test's
# busy-tolerant wrappers so a slow frame never turns into a spurious failure.
def call(tool, args=None, timeout=180, deadline_s=300):
    deadline = time.time() + deadline_s
    while True:
        try:
            return call_once(tool, args, timeout=timeout)
        except RuntimeError as error:
            if not is_busy_error(error) or (time.time() > deadline):
                raise
            wait_frames(10)


def mutate(tool, args=None, deadline_s=300):
    try:
        return call_once(tool, args)
    except RuntimeError as error:
        if not is_busy_error(error):
            raise
        print(f"  (server busy on {tool}; waiting)")
        deadline = time.time() + deadline_s
        while True:
            try:
                call_once("get_undo_redo_stack")
                return None
            except RuntimeError as poll_error:
                if not is_busy_error(poll_error) or (time.time() > deadline):
                    raise
                wait_frames(10)


def call_expect_error(tool, args=None):
    """Return the error text of an expected rejection, or None on success."""
    try:
        call(tool, args)
        return None
    except RuntimeError as error:
        return str(error)


# ------------------------------------------------------------------ reporting

def check(section, name, condition, detail=""):
    RESULTS.append((section, name, bool(condition), detail))
    status = "PASS" if condition else "FAIL"
    print(f"[{status}] {section}: {name}" + (f" -- {detail}" if detail and not condition else ""))
    return bool(condition)


def approx(a, b, tol=1e-3):
    try:
        return abs(float(a) - float(b)) <= tol
    except (TypeError, ValueError):
        return False


def approx_list(a, b, tol=1e-3):
    if not isinstance(a, list) or not isinstance(b, list) or (len(a) != len(b)):
        return False
    return all(approx(x, y, tol) for x, y in zip(a, b))


# ---------------------------------------------------------------- graph helpers

def add_node(type_name):
    return call("texture_graph_add_node", {"type": type_name})


def connect(src, sslot, dst, dslot):
    return mutate("texture_graph_connect", {
        "source_node_id": src, "source_slot": sslot, "sink_node_id": dst, "sink_slot": dslot})


def connect_expect_error(src, sslot, dst, dslot):
    return call_expect_error("texture_graph_connect", {
        "source_node_id": src, "source_slot": sslot, "sink_node_id": dst, "sink_slot": dslot})


def disconnect(src, sslot, dst, dslot):
    return mutate("texture_graph_disconnect", {
        "source_node_id": src, "source_slot": sslot, "sink_node_id": dst, "sink_slot": dslot})


def set_param(node_id, parameters):
    return mutate("texture_graph_set_parameter", {"node_id": node_id, "parameters": parameters})


def get_graph():
    return call("get_texture_graph")


_scene_name_cache = None
_fresh_count = 0


def _get_scene_name():
    global _scene_name_cache
    if _scene_name_cache is None:
        _scene_name_cache = call("list_scenes")["scenes"][0]["name"]
    return _scene_name_cache


_graph_window_visible = True


def show_graph_window(visible):
    """The sections that read a node's own texture need the window: a graph no window shows
    releases them (doc/editor/graph_texture.md "Residency"). fresh_graph() shows it again,
    since the viewport of a loaded scene covers its dock tab."""
    global _graph_window_visible
    _graph_window_visible = visible
    set_visibility = WINDOW_LAYOUT.call if WINDOW_LAYOUT is not None else call
    set_visibility("set_window_visibility", {"title": "Texture Graph", "visible": visible, "focus": visible})
    wait_frames(3)


def fresh_graph():
    """Start the next block on a new, empty Graph_texture asset (created in
    the content library and auto-selected; the window and the texture_graph_*
    tools target the selected asset). Graphs only live in the content library
    - there is no window scratch graph and no clear/load tool."""
    global _fresh_count
    taken = {g["name"] for g in call("get_graph_textures").get("graph_textures", [])}
    _fresh_count += 1
    while f"Smoke {_fresh_count}" in taken:  # an earlier run against the same editor
        _fresh_count += 1
    mutate("create_graph_texture", {"name": f"Smoke {_fresh_count}", "scene_name": _get_scene_name()})
    show_graph_window(_graph_window_visible)


def node_by_id(graph, node_id):
    for node in graph["nodes"]:
        if node["id"] == node_id:
            return node
    return None


def params_of(node_id):
    node = node_by_id(get_graph(), node_id)
    return node["parameters"] if node else None


def value_types(pins):
    return [pin["value_type"] for pin in pins]


def undo(n=1):
    for _ in range(n):
        mutate("undo")


def redo(n=1):
    for _ in range(n):
        mutate("redo")


def undo_depth():
    stack = call("get_undo_redo_stack")
    return len(stack.get("undo", []))


def read_glb_json(path):
    """Parse the JSON chunk of a .glb file."""
    blob = pathlib.Path(path).read_bytes()
    if blob[0:4] != b"glTF":
        raise RuntimeError(f"not a GLB file: {path}")
    offset = 12
    while offset + 8 <= len(blob):
        chunk_length = int.from_bytes(blob[offset:offset + 4], "little")
        chunk_type   = blob[offset + 4:offset + 8]
        if chunk_type == b"JSON":
            return json.loads(blob[offset + 8:offset + 8 + chunk_length].decode("utf-8"))
        offset += 8 + chunk_length
    raise RuntimeError(f"no JSON chunk in GLB: {path}")


def close_scene_and_wait(scene_name, timeout_s=600.0):
    """close_scene is queued; poll list_scenes until the scene is gone, so a
    later section sees only the scenes it created."""
    mutate("close_scene", {"scene_name": scene_name})
    deadline = time.monotonic() + timeout_s
    while time.monotonic() < deadline:
        scenes = call("list_scenes").get("scenes", [])
        if not any(s.get("name") == scene_name for s in scenes):
            return True
        wait_frames(1)
    return False


def wait_for_scene(scene_name, timeout_s=600.0):
    """load_scene is a background job; poll list_scenes until the scene appears."""
    deadline = time.monotonic() + timeout_s
    while time.monotonic() < deadline:
        scenes = call("list_scenes").get("scenes", [])
        if any(s.get("name") == scene_name for s in scenes):
            if WINDOW_LAYOUT is not None:
                WINDOW_LAYOUT.close_floating()
            return True
        wait_frames(1)
    return False


# ------------------------------------------------------------------ PNG decode

def decode_png(path):
    """Minimal pure-Python PNG decoder (8-bit, color types 2/RGB and 6/RGBA);
    returns (width, height, channels, bytearray of raw pixels row-major)."""
    data = pathlib.Path(path).read_bytes()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("not a PNG file")
    pos = 8
    width = height = bit_depth = color_type = None
    idat = bytearray()
    while pos + 8 <= len(data):
        length = struct.unpack(">I", data[pos:pos + 4])[0]
        ctype = data[pos + 4:pos + 8]
        chunk = data[pos + 8:pos + 8 + length]
        pos += 12 + length  # 4 length + 4 type + data + 4 crc
        if ctype == b"IHDR":
            width, height, bit_depth, color_type = struct.unpack(">IIBB", chunk[:10])
        elif ctype == b"IDAT":
            idat += chunk
        elif ctype == b"IEND":
            break
    if bit_depth != 8:
        raise ValueError(f"unsupported bit depth {bit_depth}")
    channels = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[color_type]
    raw = zlib.decompress(bytes(idat))
    stride = width * channels
    out = bytearray(height * stride)
    prev = bytearray(stride)
    p = 0
    for y in range(height):
        filter_type = raw[p]
        p += 1
        line = bytearray(raw[p:p + stride])
        p += stride
        if filter_type == 1:  # Sub
            for i in range(stride):
                a = line[i - channels] if i >= channels else 0
                line[i] = (line[i] + a) & 0xFF
        elif filter_type == 2:  # Up
            for i in range(stride):
                line[i] = (line[i] + prev[i]) & 0xFF
        elif filter_type == 3:  # Average
            for i in range(stride):
                a = line[i - channels] if i >= channels else 0
                line[i] = (line[i] + ((a + prev[i]) >> 1)) & 0xFF
        elif filter_type == 4:  # Paeth
            for i in range(stride):
                a = line[i - channels] if i >= channels else 0
                b = prev[i]
                c = prev[i - channels] if i >= channels else 0
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                line[i] = (line[i] + pr) & 0xFF
        elif filter_type != 0:
            raise ValueError(f"unsupported filter type {filter_type}")
        out[y * stride:(y + 1) * stride] = line
        prev = line
    return width, height, channels, out


def pixel(width, channels, buf, x, y):
    base = (y * width + x) * channels
    return [buf[base + c] for c in range(channels)]


def export_png(node_id, path, size=16, output_slot=0):
    return call("texture_graph_export_png",
                {"node_id": node_id, "path": str(path), "width": size, "height": size, "output_slot": output_slot})


# ------------------------------------------------------------------ node specs

# name -> (input value_types, output value_types, expected default params subset)
NODE_SPECS = {
    "uniform":             ([],                      ["rgba"], {"color": [0.8, 0.8, 0.8, 1.0]}),
    "perlin":              ([],                      ["f"],    {"scale_x": 4.0, "scale_y": 4.0, "iterations": 3.0, "persistence": 0.5}),
    "voronoi":             ([],                      ["f", "f", "fill"], {"scale_x": 4.0, "randomness": 0.85}),
    "bricks":              (["f", "f", "f"],         ["f", "fill", "fill"], {"pattern": 0, "rows": 6.0, "columns": 3.0}),
    "shape":               (["f", "f"],              ["f"],    {"shape": 1, "sides": 6.0, "radius": 0.85, "edge": 0.1}),
    "fbm":                 (["f"],                   ["f"],    {"noise": 9, "scale_x": 2.0, "iterations": 5.0, "persistence": 0.5}),
    "noise":               (["f"],                   ["f"],    {"size": 4, "density": 0.5}),
    "color_noise":         ([],                      ["rgb"],  {"size": 4}),
    "gradient":            ([],                      ["rgba"], {"repeat": 1.0, "rotate": 0.0, "mirror": False, "gradient": "GRADIENT"}),
    "circular_gradient":   ([],                      ["rgba"], {"repeat": 1.0, "mirror": False, "gradient": "GRADIENT"}),
    "radial_gradient":     ([],                      ["rgba"], {"repeat": 1.0, "mirror": False, "gradient": "GRADIENT"}),
    "spiral_gradient":     ([],                      ["rgba"], {"amount": 1.0, "perspective": 0.3, "use_perspective": True, "mirror": False, "gradient": "GRADIENT"}),
    "multigradient":       (["rgb"],                 ["f"],    {"count": 10.0}),
    "sine_wave":           ([],                      ["f"],    {"amplitude": 0.5, "frequency": 1.0, "phase": 0.0}),
    "truchet":             ([],                      ["f"],    {"shape": 0, "size": 4.0}),
    "weave":               (["f"],                   ["f", "f", "f"], {"columns": 4.0, "rows": 4.0, "width_x": 0.9, "width_y": 0.9, "stitch": 1.0}),
    "blend":               (["rgba", "rgba", "f"],   ["rgba"], {"blend_type1": 0, "amount1": 0.5}),
    "colorize":            (["f"],                   ["rgba"], {"gradient": "GRADIENT"}),
    "curve":               (["rgba"],                ["rgba"], {"curve": "CURVE"}),
    "transform":           (["rgba", "f", "f", "f", "f", "f"], ["rgba"], {"scale_x": 1.0, "scale_y": 1.0, "mode": 0}),
    "brightness_contrast": (["rgba"],                ["rgba"], {"brightness": 0.0, "contrast": 1.0}),
    "normal_map":          (["f"],                   ["rgb"],  {}),
    "gaussian_blur":       (["rgba", "f"],           ["rgba"], {}),
    "math":                (["f", "f"],              ["f"],    {"op": 0, "default_in1": 0.0, "default_in2": 0.0, "clamp": False}),
    "invert":              (["rgba"],                ["rgba"], {}),
    "quantize":            (["rgba"],                ["rgba"], {"steps": 4.0}),
    "adjust_hsv":          (["rgba"],                ["rgba"], {"hue": 0.0, "saturation": 1.0, "value": 1.0}),
    "remap":               (["f"],                   ["f"],    {"min": 0.0, "max": 1.0, "step": 0.0}),
    "combine":             (["f", "f", "f", "f"],    ["rgba"], {}),
    "decompose":           (["rgba"],                ["f", "f", "f", "f"], {}),
    "swap_channels":       (["rgba"],                ["rgba"], {"out_r": 2, "out_g": 4, "out_b": 6, "out_a": 8}),
    "reroute":             (["rgba"],                ["rgba"], {}),
    "voronoi_triangle":    ([],                      ["f", "f", "rgb", "rgb", "rgb"], {"scale_x": 4.0, "randomness": 0.85}),
    "wavelet_noise":       ([],                      ["f"],    {"type": 0, "scale_x": 1.0, "iterations": 3.0}),
    "noise_anisotropic":   ([],                      ["f"],    {"scale_x": 4.0, "scale_y": 256.0, "smoothness": 1.0}),
    "noise_white":         ([],                      ["f"],    {"size": 11}),
    "perlin_color":        ([],                      ["rgb"],  {"scale_x": 4.0, "iterations": 3.0, "persistence": 0.5}),
    "shard_fbm":           (["f", "f"],              ["f"],    {"sharp": 0.7, "sx": 7.0, "sy": 7.0, "iter": 4.0}),
    "uniform_greyscale":   ([],                      ["f"],    {"color": 0.5}),
    "uniform_rgb":         ([],                      ["rgb"],  {"color": [0.8, 0.8, 0.8, 1.0]}),
    "uniform_sdf2d":       ([],                      ["sdf2d"], {"distance": 0.0}),
    "uniform_fill":        ([],                      ["fill"], {"x": 0.0, "y": 0.0, "width": 1.0, "height": 1.0}),
    "greyscale":           (["rgba"],                ["f"],    {"mode": 2}),
    "tones":               (["rgba"],                ["rgba"], {"in_min": [0.0, 0.0, 0.0, 0.0], "in_max": [1.0, 1.0, 1.0, 1.0]}),
    "tones_map":           (["rgba"],                ["rgba"], {"in_min": 0.0, "in_max": 1.0, "out_min": 0.0, "out_max": 1.0}),
    "tones_range":         (["f"],                   ["f"],    {"value": 0.5, "width": 0.25, "contrast": 0.5, "invert": False}),
    "tones_step":          (["rgba"],                ["rgba"], {"value": 0.5, "width": 1.0, "invert": False}),
    "tonality":            (["f"],                   ["f"],    {"curve": "CURVE"}),
    "convert_colorspace":  (["rgba"],                ["rgba"], {"direction": 0, "colorspace": 1}),
    "colormap":            (["f", "rgba"],           ["rgba"], {"direction": 0, "offset": 0.5}),
    "palettize":           (["rgba", "rgba"],        ["rgba"], {"size": 8.0}),
    "default_color":       (["rgba"],                ["rgba"], {"default": [1.0, 1.0, 1.0, 1.0]}),
    "compare":             (["rgba", "rgba"],        ["f"],    {}),
    "ensure_greyscale":    (["rgb"],                 ["f"],    {}),
    "ensure_rgba":         (["f"],                   ["rgba"], {}),
    "rotate":              (["rgba"],                ["rgba"], {"cx": 0.0, "cy": 0.0, "rotate": 0.0}),
    "scale":               (["rgba"],                ["rgba"], {"scale_x": 1.0, "scale_y": 1.0}),
    "shear":               (["rgba"],                ["rgba"], {"direction": 1, "amount": 0.0, "center": 0.0}),
    "skew":                (["rgba"],                ["rgba"], {"direction": 0, "amount": 0.0}),
    "mirror":              (["rgba"],                ["rgba"], {"direction": 0, "offset": 0.0, "flip_sides": False}),
    "repeat":              (["rgba"],                ["rgba"], {}),
    "swirl":               (["rgba"],                ["rgba"], {"angle": 0.0, "radius": 0.5, "tile": False}),
    "spherize":            (["rgba"],                ["rgba", "f", "f"], {"r": 0.9, "a": 1.0}),
    "magnify":             (["rgba", "f"],           ["rgba"], {"scale": 1.0}),
    "kaleidoscope":        (["rgba"],                ["rgba"], {"count": 5.0, "offset": 0.0, "variations": False}),
    "warp":                (["rgba", "f", "f"],      ["rgba"], {"mode": 0, "amount": 0.0, "eps": 0.05}),
    "directional_warp":    (["rgba", "f", "f"],      ["rgba"], {"angle": 0.0, "strength": 0.1}),
    "refract":             (["rgba", "f"],           ["rgba"], {"refract": 1.0}),
    "switch":              (["rgba"]*4,              ["rgba"], {"source": 0}),
    "switch_grayscale":    (["f"]*4,                 ["f"],    {"source": 0}),
    "switch_rgb":          (["rgb"]*4,               ["rgb"],  {"source": 0}),
    "pattern":             ([],                      ["f"],    {"mix": 0, "x_wave": 0, "x_scale": 4.0, "y_wave": 0, "y_scale": 4.0}),
    "beehive":             ([],                      ["f", "fill"], {"sx": 4.0, "sy": 4.0}),
    "cairo":               ([],                      ["f", "fill"], {"sx": 4.0, "sy": 4.0, "angle": 30.0, "round": 0.5}),
    "arc_pavement":        ([],                      ["f", "rgb", "rgb"], {"repeat": 2.0, "rows": 8.0, "bricks": 8.0, "mortar": 0.1, "bevel": 0.1}),
    "iching":              ([],                      ["f"],    {"columns": 4.0, "rows": 4.0}),
    "runes":               ([],                      ["f"],    {"columns": 4.0, "rows": 4.0}),
    "roman_numerals":      (["f", "f"],              ["f"],    {"w": 0.5, "h": 0.75, "r": 0.05, "n": 5.0, "bevel": 0.1, "s": 0.0, "a": 0.5}),
    "seven_segment":       (["f", "f"],              ["f"],    {"st": 0.3, "sl": 0.9, "n": 8.0, "digits": 1.0, "s": 1.0, "bevel": 0.0, "spacing": 0.1}),
    "scratches":           ([],                      ["f"],    {"length": 0.25, "width": 0.4, "layers": 5.0, "waviness": 0.3, "angle": 0.0, "randomness": 0.3}),
    "profile":             (["f"],                   ["f"],    {"style": 0, "gradient": "GRADIENT", "width": 0.05}),
    "japanese_glyphs":     (["f"],                   ["f"],    {"sys": 0, "char": 1.0, "scale": 1.0, "rad": 0.025, "gs": 1.0, "bevel": 0.01}),
    "buffer":              (["f", "rgb", "rgba"],    ["f", "rgb", "rgba"], {"size": 512, "size_mode": "relative", "size_scale": 1.0, "pause": False, "format": "float16", "filter": "linear", "mipmap": False}),
    "output":              (["f", "rgb", "rgba"],    [],       {"name": "Texture Graph", "size": 1024, "assign": False}),
    "material_output":     (["rgba", "rgb", "f", "rgba", "f", "rgba", "rgb", "rgba", "f", "rgba", "rgb", "rgba"],
                            [],       {"name": "Material", "size": 1024, "assign": True}),
}


# ---------------------------------------------------------------- sections

def listed_node_types():
    """The node types of texture_graph_list_node_types (descriptor and bespoke)."""
    return {t["type"] for t in call("texture_graph_list_node_types")["types"]}


def palette_node_types():
    """The listed node types the palette offers ("Add all" adds one of each); hidden companions are not among them."""
    return {t["type"] for t in call("texture_graph_list_node_types")["types"] if t.get("palette") == "visible"}


def section_every_node_type():
    S = "node-types"
    listed = listed_node_types()
    unlisted = sorted(set(NODE_SPECS) - listed)
    check(S, "every NODE_SPECS row is a listed node type", not unlisted, f"unlisted={unlisted}")
    fresh_graph()
    ids = {}
    for type_name, (in_types, out_types, defaults) in NODE_SPECS.items():
        result = add_node(type_name)
        node_id = result.get("id") if isinstance(result, dict) else None
        ids[type_name] = node_id
        check(S, f"{type_name} add returns an id", node_id is not None, f"result={result}")

    graph = get_graph()
    check(S, f"all {len(NODE_SPECS)} NODE_SPECS node types present in graph", len(graph["nodes"]) == len(NODE_SPECS),
          f"count={len(graph['nodes'])}")

    for type_name, (in_types, out_types, defaults) in NODE_SPECS.items():
        node_id = ids[type_name]
        if node_id is None:
            continue
        node = node_by_id(graph, node_id)
        if node is None:
            check(S, f"{type_name} appears in graph", False)
            continue
        check(S, f"{type_name} factory type label", node["type"] == type_name, f"type={node['type']}")
        check(S, f"{type_name} input pin value types", value_types(node["inputs"]) == in_types,
              f"got={value_types(node['inputs'])} expected={in_types}")
        check(S, f"{type_name} output pin value types", value_types(node["outputs"]) == out_types,
              f"got={value_types(node['outputs'])} expected={out_types}")
        params = node["parameters"]
        ok = True
        for key, expected in defaults.items():
            actual = params.get(key)
            if expected == "GRADIENT":
                good = isinstance(actual, dict) and isinstance(actual.get("stops"), list) and (len(actual["stops"]) >= 1)
            elif expected == "CURVE":
                good = isinstance(actual, list) and (len(actual) >= 2)
            elif isinstance(expected, list):
                good = approx_list(actual, expected)
            elif isinstance(expected, bool):
                good = (actual == expected)
            elif isinstance(expected, (int, float)):
                good = approx(actual, expected)
            else:
                good = (actual == expected)
            ok = ok and good
        check(S, f"{type_name} default parameters", ok, f"params={params} expected~{defaults}")

    fresh_graph()
    check(S, "fresh asset starts empty", len(get_graph()["nodes"]) == 0)


def section_parameter_sweeps():
    """Set parameters, read them back via get_texture_graph, and exercise
    undo/redo of each gesture (mirrors the geometry sweep)."""
    S = "param-sweep"

    def sweep(node_id, params_a, params_b, label):
        set_param(node_id, params_a)
        state_a = params_of(node_id)
        set_param(node_id, params_b)
        state_b = params_of(node_id)
        # b applied?
        applied = True
        for key, value in params_b.items():
            got = state_b.get(key)
            if isinstance(value, list):
                applied = applied and approx_list(got, value)
            elif isinstance(value, bool):
                applied = applied and (got == value)
            else:
                applied = applied and approx(got, value)
        undo(1)
        state_after_undo = params_of(node_id)
        redo(1)
        state_after_redo = params_of(node_id)
        # undo returns to a-state, redo back to b-state (compare full dicts)
        round_trip = (state_after_undo == state_a) and (state_after_redo == state_b)
        check(S, f"{label} set+undo/redo", applied and round_trip,
              f"a={state_a} b={state_b} undo={state_after_undo} redo={state_after_redo}")

    fresh_graph()
    uni = add_node("uniform")["id"]
    sweep(uni, {"color": [0.1, 0.2, 0.3, 1.0]}, {"color": [0.9, 0.5, 0.25, 1.0]}, "uniform color")

    perlin = add_node("perlin")["id"]
    sweep(perlin, {"scale_x": 2.0, "scale_y": 2.0, "iterations": 1.0},
                  {"scale_x": 8.0, "scale_y": 6.0, "iterations": 5.0}, "perlin scale/iterations")

    vor = add_node("voronoi")["id"]
    sweep(vor, {"scale_x": 3.0, "randomness": 0.2}, {"scale_x": 10.0, "randomness": 0.9}, "voronoi scale/randomness")

    bricks = add_node("bricks")["id"]
    sweep(bricks, {"columns": 2.0, "rows": 3.0}, {"columns": 8.0, "rows": 12.0}, "bricks columns/rows")

    shape = add_node("shape")["id"]
    sweep(shape, {"shape": 0, "sides": 3.0}, {"shape": 2, "sides": 8.0}, "shape enum/sides")

    blend = add_node("blend")["id"]
    sweep(blend, {"blend_type1": 0, "amount1": 0.25}, {"blend_type1": 5, "amount1": 0.75}, "blend type/amount")

    # Gradient (colorize) and curve control-point data do not fit the scalar
    # sweep() helper; round-trip them with dedicated structural checks.
    colorize = add_node("colorize")["id"]
    grad_a = {"interpolation": 1, "stops": [
        {"pos": 0.0, "color": [0.0, 0.0, 0.0, 1.0]},
        {"pos": 1.0, "color": [1.0, 0.0, 0.0, 1.0]}]}
    grad_b = {"interpolation": 2, "stops": [
        {"pos": 0.0, "color": [0.0, 0.0, 1.0, 1.0]},
        {"pos": 0.5, "color": [0.0, 1.0, 0.0, 1.0]},
        {"pos": 1.0, "color": [1.0, 1.0, 0.0, 1.0]}]}
    set_param(colorize, {"gradient": grad_a})
    ga = params_of(colorize)["gradient"]
    set_param(colorize, {"gradient": grad_b})
    gb = params_of(colorize)["gradient"]
    applied = (len(gb["stops"]) == 3) and (gb["interpolation"] == 2) and approx_list(gb["stops"][1]["color"], [0.0, 1.0, 0.0, 1.0])
    undo(1)
    g_undo = params_of(colorize)["gradient"]
    redo(1)
    g_redo = params_of(colorize)["gradient"]
    round_trip = (len(g_undo["stops"]) == 2) and (g_undo["interpolation"] == 1) and (len(g_redo["stops"]) == 3)
    check(S, "colorize gradient set+undo/redo", applied and round_trip,
          f"a={ga} b={gb} undo={g_undo} redo={g_redo}")

    curve = add_node("curve")["id"]
    curve_a = [{"x": 0.0, "y": 0.0, "l": 0.0, "r": 0.0}, {"x": 1.0, "y": 1.0, "l": 0.0, "r": 0.0}]
    curve_b = [{"x": 0.0, "y": 1.0, "l": 0.0, "r": 0.0}, {"x": 0.5, "y": 0.2, "l": 0.0, "r": 0.0}, {"x": 1.0, "y": 0.0, "l": 0.0, "r": 0.0}]
    set_param(curve, {"curve": curve_a})
    ca = params_of(curve)["curve"]
    set_param(curve, {"curve": curve_b})
    cb = params_of(curve)["curve"]
    applied = (len(cb) == 3) and approx(cb[0]["y"], 1.0) and approx(cb[2]["y"], 0.0)
    undo(1)
    c_undo = params_of(curve)["curve"]
    redo(1)
    c_redo = params_of(curve)["curve"]
    round_trip = (len(c_undo) == 2) and (len(c_redo) == 3)
    check(S, "curve points set+undo/redo", applied and round_trip,
          f"a={ca} b={cb} undo={c_undo} redo={c_redo}")

    tr = add_node("transform")["id"]
    sweep(tr, {"translate_x": 0.0, "rotate": 0.0, "scale_x": 1.0, "mode": 0},
              {"translate_x": 0.3, "rotate": 90.0, "scale_x": 2.0, "mode": 1}, "transform trs")

    bc = add_node("brightness_contrast")["id"]
    sweep(bc, {"brightness": -0.5, "contrast": 0.5}, {"brightness": 0.5, "contrast": 1.8}, "brightness/contrast")

    nm = add_node("normal_map")["id"]
    sweep(nm, {"strength": 0.2, "size": 8}, {"strength": 1.5, "size": 10}, "normal_map strength/size")


def section_parameter_abuse():
    """Out-of-range / degenerate values must not crash the editor; the graph
    stays queryable and the value round-trips (set_parameter does not clamp -
    the descriptor min/max only constrain the widget)."""
    S = "param-abuse"
    fresh_graph()

    perlin = add_node("perlin")["id"]
    set_param(perlin, {"scale_x": -4.0, "iterations": 0.0})
    p = params_of(perlin)
    check(S, "perlin negative scale accepted, no crash", approx(p.get("scale_x"), -4.0), f"params={p}")

    bricks = add_node("bricks")["id"]
    set_param(bricks, {"pattern": 99})  # enum index beyond range
    p = params_of(bricks)
    check(S, "bricks enum index 99 accepted, no crash", p.get("pattern") == 99, f"params={p}")

    shape = add_node("shape")["id"]
    set_param(shape, {"shape": 42, "sides": 0.0})
    p = params_of(shape)
    check(S, "shape enum 42 + sides 0 accepted, no crash", p.get("shape") == 42, f"params={p}")

    uni = add_node("uniform")["id"]
    set_param(uni, {"color": [-1.0, 5.0, 0.5, 1.0]})  # out of [0,1]
    p = params_of(uni)
    check(S, "uniform out-of-range color accepted", approx_list(p.get("color"), [-1.0, 5.0, 0.5, 1.0]), f"params={p}")

    ed = add_node("edge_detect")["id"]
    set_param(ed, {"size": 0})  # size exponent 0 -> 1px kernel
    p = params_of(ed)
    check(S, "edge_detect size exponent 0 accepted", p.get("size") == 0, f"params={p}")

    out = add_node("output")["id"]
    set_param(out, {"size": 0})  # not one of 256/512/1024/2048 -> keeps previous
    p = params_of(out)
    check(S, "output size 0 handled (keeps a valid size)", p.get("size") in (256, 512, 1024, 2048), f"params={p}")

    check(S, "editor alive + graph queryable after abuse", len(get_graph()["nodes"]) == 6)


def section_connect_rules():
    """Pin rules: valid chain connects, disconnect removes, and self /
    2-node / 3-node cycles are all rejected with no link created and no undo
    entry. Cross-type links are section_implicit_conversions."""
    S = "connect"
    fresh_graph()
    perlin = add_node("perlin")["id"]        # out f (key grayscale)
    colorize = add_node("colorize")["id"]     # in f, out rgba
    output = add_node("output")["id"]         # in f/rgb/rgba (slots 0/1/2)

    # Valid chain: perlin.f -> colorize.f ; colorize.rgba -> output.rgba (slot 2)
    connect(perlin, 0, colorize, 0)
    connect(colorize, 0, output, 2)
    links = get_graph()["links"]
    check(S, "valid chain creates two links", len(links) == 2, f"links={links}")
    has_pc = any(l["source_node_id"] == perlin and l["sink_node_id"] == colorize for l in links)
    has_co = any(l["source_node_id"] == colorize and l["sink_node_id"] == output and l["sink_slot"] == 2 for l in links)
    check(S, "perlin->colorize link present", has_pc)
    check(S, "colorize->output(rgba slot) link present", has_co)

    # Disconnect one link.
    disconnect(perlin, 0, colorize, 0)
    links = get_graph()["links"]
    check(S, "disconnect removes exactly one link", len(links) == 1, f"links={links}")

    # Fan out: one perlin feeds colorize.f AND normal_map.f (both grayscale).
    fresh_graph()
    perlin = add_node("perlin")["id"]
    colorize = add_node("colorize")["id"]
    nm = add_node("normal_map")["id"]
    connect(perlin, 0, colorize, 0)
    connect(perlin, 0, nm, 0)
    links = get_graph()["links"]
    fan = sum(1 for l in links if l["source_node_id"] == perlin)
    check(S, "generator fans out to two filters", fan == 2, f"links={links}")

    # Rejections.
    fresh_graph()
    tr_a = add_node("transform")["id"]        # in rgba, out rgba
    tr_b = add_node("transform")["id"]
    tr_c = add_node("transform")["id"]
    connect(tr_a, 0, tr_b, 0)                 # valid A->B
    connect(tr_b, 0, tr_c, 0)                 # valid B->C
    links_before = len(get_graph()["links"])
    depth_before = undo_depth()

    err = connect_expect_error(tr_a, 0, tr_a, 0)     # self link
    check(S, "self connect rejected", err is not None, f"err={err}")
    err = connect_expect_error(tr_b, 0, tr_a, 0)     # 2-node cycle B->A
    check(S, "two-node cycle rejected", err is not None, f"err={err}")
    err = connect_expect_error(tr_c, 0, tr_a, 0)     # 3-node cycle C->A
    check(S, "three-node cycle rejected", err is not None, f"err={err}")

    links_after = len(get_graph()["links"])
    check(S, "rejected connects create no links", links_after == links_before,
          f"before={links_before} after={links_after}")
    check(S, "rejected connects add no undo entries", undo_depth() == depth_before,
          f"before={depth_before} after={undo_depth()}")

    # Cross-slot links: a type that does not convert (sdf2d, fill) to a
    # different slot kind is refused by Graph::connect (is_link_compatible).
    fresh_graph()
    circle  = add_node("sdcircle")["id"]       # out sdf2d
    bricks  = add_node("bricks")["id"]         # out f, fill, fill
    colorize = add_node("colorize")["id"]      # in f
    translate = add_node("sdtranslate")["id"]  # in sdf2d
    perlin  = add_node("perlin")["id"]         # out f
    output  = add_node("output")["id"]         # in f/rgb/rgba
    links_before = len(get_graph()["links"])
    depth_before = undo_depth()
    err = connect_expect_error(circle, 0, colorize, 0)    # sdf2d -> f
    check(S, "sdf2d -> f rejected", err is not None, f"err={err}")
    err = connect_expect_error(bricks, 1, output, 1)      # fill -> rgb
    check(S, "fill -> rgb rejected", err is not None, f"err={err}")
    err = connect_expect_error(perlin, 0, translate, 0)   # f -> sdf2d
    check(S, "f -> sdf2d rejected", err is not None, f"err={err}")
    check(S, "cross-slot rejects create no links and no undo entries",
          (len(get_graph()["links"]) == links_before) and (undo_depth() == depth_before),
          f"links={len(get_graph()['links'])} depth={undo_depth()}")

    # A saved file holding a cross-slot link: the link is refused at load.
    fresh_graph()
    perlin  = add_node("perlin")["id"]
    colorize = add_node("colorize")["id"]
    output  = add_node("output")["id"]
    circle  = add_node("sdcircle")["id"]
    connect(perlin, 0, colorize, 0)
    connect(colorize, 0, output, 2)
    scene_name = _get_scene_name()
    graph_name = get_graph().get("graph_texture_name")
    TMP_DIR.mkdir(parents=True, exist_ok=True)
    saved_path = TMP_DIR / "cross_slot_saved.glb"
    wait_for_save(call, mutate("save_scene", {"scene_name": scene_name, "path": str(saved_path)}))
    document = read_glb_json(saved_path)
    graphs = document.get("extensions", {}).get("ERHE_node_graphs", {}).get("graph_textures", [])
    saved_graph = next((g for g in graphs if g.get("name") == graph_name), {}).get("graph", {})
    types = [n.get("type") for n in saved_graph.get("nodes", [])]
    if ("sdcircle" in types) and ("output" in types):
        saved_graph.setdefault("links", []).append({
            "source_node": types.index("sdcircle"), "source_slot": 0,
            "sink_node": types.index("output"), "sink_slot": 0})
        bad_path = TMP_DIR / "cross_slot_bad.glb"
        bad_path.write_bytes(saved_path.read_bytes())
        write_glb_json(bad_path, document)
        mutate("load_scene", {"path": str(bad_path)})
        check(S, "a file holding a cross-slot link loads", wait_for_scene("cross_slot_bad"))
        loaded = call("get_graph_textures", {"scene_name": "cross_slot_bad"})["graph_textures"]
        # The glTF graph load validates every link before it builds anything, so
        # one incompatible link leaves the asset empty (read_graph_asset_json).
        check(S, "the cross-slot file's graph is refused whole",
              any(g["name"] == graph_name for g in loaded) and all(g.get("node_count") == 0 for g in loaded if g["name"] == graph_name),
              f"loaded={loaded}")
        check(S, "the loaded scene closes", close_scene_and_wait("cross_slot_bad"))
    else:
        check(S, "saved graph holds the nodes", False, f"types={types}")


def export_center(node_id, name):
    """Exports node_id at 16x16 and returns its center pixel as 0..255 ints."""
    path = TMP_DIR / f"{name}.png"
    export_png(node_id, path, size=16)
    w, _h, ch, buf = decode_png(path)
    return pixel(w, ch, buf, 8, 8)


def check_pixel(section, name, actual, expected_unit):
    expected = [round(c * 255) for c in expected_unit]
    match = all(abs(actual[i] - expected[i]) <= 3 for i in range(4))
    check(section, name, match, f"pixel={actual} expected={expected}")


def section_implicit_conversions():
    """f / rgb / rgba links in every direction: accepted with no extra node in
    the graph, converted at the sink input (-> f takes the channel average, -> rgb drops
    alpha, f -> color duplicates, -> rgba sets alpha one), undoable, and the
    links survive a scene save / load."""
    S = "implicit-conversions"
    TMP_DIR.mkdir(parents=True, exist_ok=True)
    color = [0.8, 0.3, 0.1, 0.5]

    fresh_graph()
    uni = add_node("uniform")["id"]                # out rgba
    set_param(uni, {"color": color})
    to_rgba = add_node("ensure_rgba")["id"]        # in f,   out rgba
    to_f = add_node("ensure_greyscale")["id"]      # in rgb, out f (average)
    gray = add_node("uniform_greyscale")["id"]     # out f
    set_param(gray, {"color": 0.25})
    tr = add_node("transform")["id"]               # in rgba, out rgba
    depth = undo_depth()
    connect(uni, 0, to_rgba, 0)                    # rgba -> f
    connect(uni, 0, to_f, 0)                       # rgba -> rgb
    connect(gray, 0, tr, 0)                        # f -> rgba
    graph = get_graph()
    check(S, "cross-type links are created", len(graph["links"]) == 3, f"links={graph['links']}")
    check(S, "no hidden node shows in the graph", len(graph["nodes"]) == 5, f"nodes={len(graph['nodes'])}")
    check(S, "each cross-type connect is one undo entry", undo_depth() == depth + 3,
          f"before={depth} after={undo_depth()}")

    check_pixel(S, "rgba -> f takes the channel average", export_center(to_rgba, "conv_rgba_to_f"), [0.4, 0.4, 0.4, 1.0])
    average = (0.8 + 0.3 + 0.1) / 3.0
    check_pixel(S, "rgba -> rgb keeps the color channels", export_center(to_f, "conv_rgba_to_rgb"),
                [average, average, average, 1.0])
    check_pixel(S, "f -> rgba duplicates and sets alpha one", export_center(tr, "conv_f_to_rgba"),
                [0.25, 0.25, 0.25, 1.0])

    undo(1)
    check(S, "undo removes the cross-type link", len(get_graph()["links"]) == 2)
    redo(1)
    check(S, "redo restores the cross-type link", len(get_graph()["links"]) == 3)

    # Sinks that render their input directly convert to the pin's type.
    def output_pixel(slot, name):
        fresh_graph()
        source = add_node("uniform")["id"]
        set_param(source, {"color": color})
        output = add_node("output")["id"]           # in f / rgb / rgba (slots 0 / 1 / 2)
        connect(source, 0, output, slot)
        return export_center(output, name)
    check_pixel(S, "output f pin takes the channel average", output_pixel(0, "conv_output_f"), [0.4, 0.4, 0.4, 1.0])
    check_pixel(S, "output rgb pin drops alpha", output_pixel(1, "conv_output_rgb"), [0.8, 0.3, 0.1, 1.0])

    # Scene save / load keeps a graph whose only link is cross-type.
    scene_name = _get_scene_name()
    taken = {g["name"] for g in call("get_graph_textures").get("graph_textures", [])}
    run = next(n for n in range(1, 1000) if f"Conversion Asset {n}" not in taken)
    asset_name = f"Conversion Asset {run}"
    mutate("create_graph_texture", {"name": asset_name, "scene_name": scene_name})
    source = add_node("uniform")["id"]
    set_param(source, {"color": color})
    output = add_node("output")["id"]
    connect(source, 0, output, 0)                   # rgba -> f
    scene_path = TMP_DIR / f"conversion_roundtrip_{run}.glb"
    wait_for_save(call, mutate("save_scene", {"scene_name": scene_name, "path": str(scene_path)}))
    check(S, "save wrote the scene file", scene_path.is_file(), detail=str(scene_path))
    before = len([g for g in call("get_graph_textures")["graph_textures"] if g["name"] == asset_name])
    mutate("load_scene", {"path": str(scene_path)})
    check(S, "loaded scene appears in list_scenes", wait_for_scene(f"conversion_roundtrip_{run}"))

    def reloaded_assets():
        after = [g for g in call("get_graph_textures")["graph_textures"] if g["name"] == asset_name]
        return len(after) == before + 1 and all(g.get("has_output") for g in after), after
    ok, after = wait_until(reloaded_assets)  # the loaded graph bakes in the frames after the load
    check(S, "reloaded asset keeps the cross-type link and bakes", ok, detail=str(after))
    check(S, "loaded scene closes", close_scene_and_wait(f"conversion_roundtrip_{run}"))


def section_undo_redo():
    S = "undo-redo"
    fresh_graph()
    depth0 = undo_depth()

    # Add a node.
    perlin = add_node("perlin")["id"]
    check(S, "add grows undo stack", undo_depth() == depth0 + 1, f"depth={undo_depth()}")
    undo(1)
    check(S, "undo removes the added node", len(get_graph()["nodes"]) == 0)
    redo(1)
    check(S, "redo restores the added node", len(get_graph()["nodes"]) == 1)

    # Connect.
    colorize = add_node("colorize")["id"]
    connect(perlin, 0, colorize, 0)
    check(S, "connect present", len(get_graph()["links"]) == 1)
    undo(1)
    check(S, "undo removes the link", len(get_graph()["links"]) == 0)
    redo(1)
    check(S, "redo restores the link", len(get_graph()["links"]) == 1)

    # Parameter change.
    set_param(perlin, {"scale_x": 16.0})
    check(S, "param applied", approx(params_of(perlin).get("scale_x"), 16.0))
    undo(1)
    check(S, "undo reverts the parameter", approx(params_of(perlin).get("scale_x"), 4.0),
          f"scale_x={params_of(perlin).get('scale_x')}")
    redo(1)
    check(S, "redo reapplies the parameter", approx(params_of(perlin).get("scale_x"), 16.0))


def wait_layout():
    """Until the automatic layout that the edits asked for is applied and framed; the window must be drawn."""
    for _ in range(900):
        if not get_graph()["layout_pending"]:
            return True
        wait_frames(1)
    return False


def section_link_routing():
    """The bends of a wire through copy, paste, undo and redo, and a new link that must not take over those of a deleted one."""
    S = "link-routing"
    fresh_graph()
    perlin = add_node("perlin")["id"]
    colorize = add_node("colorize")["id"]
    connect(perlin, 0, colorize, 0)
    check(S, "the layout of the scripted graph is over", wait_layout())
    for node_id, x in ((perlin, 0), (colorize, 600)):
        mutate("texture_graph_set_node_layout", {"node_id": node_id, "position": [x, 0]})

    def wires():
        """By sink: where its source and it are, and the bends."""
        graph = get_graph()
        return {link["sink_node_id"]: (node_by_id(graph, link["source_node_id"])["position"], node_by_id(graph, link["sink_node_id"])["position"], link.get("mid_points"))
                for link in graph["links"]}

    # A double click on the wire adds a bend. The wire is in the gap between the nodes, at the height of a pin.
    call("texture_graph_set_view", {"zoom": 1.0})
    wait_frames(10)
    items = [item for item in call("get_imgui_items", {"window": "Texture Graph", "limit": 2000})["items"] if item["width"] < 400]
    xs = sorted({item["center_x"] for item in items})
    left, right = max(zip(xs, xs[1:]), key=lambda pair: pair[1] - pair[0])
    top, bottom = min(item["y"] for item in items), max(item["y"] + item["height"] for item in items)
    y = top - 40
    while (wires()[colorize][2] is None) and (y < bottom):
        call("mouse_click", {"x": 0.5 * (left + right), "y": y, "double": True})
        wait_frames(3)
        y += 5
    bends = wires()[colorize][2]
    if not check(S, "a double click bends the wire", bends is not None and len(bends) == 1, f"{bends}, x {left}..{right}, y {top}..{bottom}"):
        return

    call("texture_graph_clipboard", {"action": "copy", "node_ids": [perlin, colorize]})
    pasted = call("texture_graph_clipboard", {"action": "paste", "position": [100, 900]})["node_ids"]
    wait_frames(3)
    after_paste = wires()
    copy = after_paste[pasted[1]]
    moved = [[bend[0] + 100, bend[1] + 900] for bend in bends]
    check(S, "a paste has the wire, moved with the nodes", copy[0] == [100, 900] and copy[1] == [700, 900] and copy[2] is not None and len(copy[2]) == 1
          and all(approx(a, b, 0.01) for a, b in zip(copy[2][0], moved[0])), f"{copy}, {moved}")
    set_param(pasted[0], {"scale_x": 16.0})
    undo()
    check(S, "undo of a later edit keeps it", wires() == after_paste, str(wires()))
    undo()
    check(S, "undo takes the paste back", len(get_graph()["nodes"]) == 2 and list(wires()) == [colorize])
    redo()
    wait_frames(3)
    check(S, "redo brings it with the wire", wires() == after_paste, f"{wires()}, {after_paste}")
    undo()

    # The canvas knows a link by its address, which a new link may reuse.
    other = add_node("invert")["id"]
    wait_layout()
    routed = wires()[colorize][2]
    foreign, lost = [], []
    for _ in range(8):
        disconnect(perlin, 0, colorize, 0)
        connect(perlin, 0, other, 0)
        wait_frames(3)
        foreign.append(wires()[other][2])
        undo(2)
        wait_frames(3)
        lost.append(wires()[colorize][2])
    check(S, "a new link has no bends of a deleted one", foreign == [None] * 8, str(foreign))
    check(S, "undo gives the deleted link its bends back", routed is not None and lost == [routed] * 8, f"{lost}, {routed}")


def section_render_export():
    """Core proof: composed shaders actually render to pixels."""
    S = "render"
    TMP_DIR.mkdir(parents=True, exist_ok=True)
    fresh_graph()

    # Uniform color -> exact center pixel (linear UNORM RGBA8, no sRGB).
    uni = add_node("uniform")["id"]
    color = [0.2, 0.6, 0.9, 1.0]
    set_param(uni, {"color": color})
    uni_png = TMP_DIR / "uniform.png"
    result = export_png(uni, uni_png, size=16)
    check(S, "uniform export returns path+dims",
          isinstance(result, dict) and result.get("width") == 16 and result.get("height") == 16,
          f"result={result}")
    check(S, "uniform PNG file exists and is non-empty", uni_png.is_file() and uni_png.stat().st_size > 0)
    w, h, ch, buf = decode_png(uni_png)
    check(S, "uniform PNG decodes to 16x16 RGBA", (w, h, ch) == (16, 16, 4), f"got=({w},{h},{ch})")
    cx = pixel(w, ch, buf, 8, 8)
    expected = [round(c * 255) for c in color]
    match = all(abs(cx[i] - expected[i]) <= 3 for i in range(4))
    check(S, "uniform center pixel matches set color (+/-3)", match, f"pixel={cx} expected={expected}")
    # Flatness: min == max per channel across the image.
    flat = True
    for c in range(3):
        vals = [buf[(i * ch) + c] for i in range(w * h)]
        if max(vals) - min(vals) > 3:
            flat = False
    check(S, "uniform image is a flat color", flat)

    # Perlin -> output must VARY (min != max across samples).
    perlin = add_node("perlin")["id"]
    set_param(perlin, {"scale_x": 6.0, "scale_y": 6.0, "iterations": 4.0})
    perlin_png = TMP_DIR / "perlin.png"
    export_png(perlin, perlin_png, size=64)
    w, h, ch, buf = decode_png(perlin_png)
    reds = [buf[(i * ch)] for i in range(w * h)]
    varies = (max(reds) - min(reds)) > 16
    check(S, "perlin output varies (not flat)", varies, f"min={min(reds)} max={max(reds)}")

    # Output node bakes the connected subtree: perlin -> colorize -> output.
    fresh_graph()
    perlin = add_node("perlin")["id"]
    colorize = add_node("colorize")["id"]
    output = add_node("output")["id"]
    set_param(colorize, {"gradient": {"interpolation": 1, "stops": [
        {"pos": 0.0, "color": [0.0, 0.0, 0.2, 1.0]},
        {"pos": 1.0, "color": [1.0, 0.4, 0.0, 1.0]}]}})
    connect(perlin, 0, colorize, 0)
    connect(colorize, 0, output, 2)
    out_png = TMP_DIR / "output_baked.png"
    result = export_png(output, out_png, size=64)
    check(S, "output-node export returns dims",
          isinstance(result, dict) and result.get("width") == 64, f"result={result}")
    check(S, "output baked PNG exists", out_png.is_file() and out_png.stat().st_size > 0)
    w, h, ch, buf = decode_png(out_png)
    # colorize output varies and is colored (R channel != B channel somewhere).
    reds = [buf[(i * ch)] for i in range(w * h)]
    varies = (max(reds) - min(reds)) > 8
    check(S, "output baked result varies (colorized noise)", varies, f"min={min(reds)} max={max(reds)}")

    # The requested size is the written size, also when it is not square.
    wide_png = TMP_DIR / "output_wide.png"
    wide = call("texture_graph_export_png", {"node_id": output, "path": str(wide_png), "width": 48, "height": 20})
    wide_w, wide_h, _, _ = decode_png(wide_png)
    check(S, "non-square export reports and writes the requested size",
          isinstance(wide, dict) and (wide.get("width"), wide.get("height")) == (48, 20) and (wide_w, wide_h) == (48, 20),
          f"result={wide} png={wide_w}x{wide_h}")
    for bad_args, label in (({}, "missing width / height"), ({"size": 16}, "legacy size"), ({"width": 0, "height": 16}, "width 0")):
        err = call_expect_error("texture_graph_export_png", dict({"node_id": output, "path": str(TMP_DIR / "refused.png")}, **bad_args))
        check(S, f"export refuses {label}", (err is not None) and ("width" in str(err)), f"err={err}")

    # Export of an unconnected Output node must error (nothing composable).
    fresh_graph()
    lonely = add_node("output")["id"]
    err = call_expect_error("texture_graph_export_png",
                            {"node_id": lonely, "path": str(TMP_DIR / "lonely.png"), "width": 8, "height": 8})
    check(S, "export of unconnected output errors cleanly", err is not None, f"err={err}")


def section_gradient_curve():
    """Gradient (colorize) and curve nodes render their control-point functions:
    the colorize maps its default $uv.x ramp through a blue->red gradient, and
    the curve node inverts a grayscale ramp - both proven by exported pixels."""
    S = "gradient-curve"
    TMP_DIR.mkdir(parents=True, exist_ok=True)
    fresh_graph()

    # Colorize with default $uv.x input -> blue@0 -> red@1 horizontal ramp.
    colorize = add_node("colorize")["id"]
    set_param(colorize, {"gradient": {"interpolation": 1, "stops": [
        {"pos": 0.0, "color": [0.0, 0.0, 1.0, 1.0]},
        {"pos": 1.0, "color": [1.0, 0.0, 0.0, 1.0]}]}})
    grad_png = TMP_DIR / "gradient_colorize.png"
    result = export_png(colorize, grad_png, size=32)
    check(S, "gradient colorize export returns dims",
          isinstance(result, dict) and result.get("width") == 32, f"result={result}")
    w, h, ch, buf = decode_png(grad_png)
    left  = pixel(w, ch, buf, 1,     h // 2)
    right = pixel(w, ch, buf, w - 2, h // 2)
    check(S, "gradient left edge is bluish", left[2] > left[0] + 20, f"left={left}")
    check(S, "gradient right edge is reddish", right[0] > right[2] + 20, f"right={right}")
    reds = [buf[(i * ch)] for i in range(w * h)]
    check(S, "gradient output varies across the ramp", (max(reds) - min(reds)) > 40,
          f"min={min(reds)} max={max(reds)}")
    g = params_of(colorize)["gradient"]
    check(S, "gradient round-trips 2 stops + interpolation", isinstance(g, dict) and len(g["stops"]) == 2 and g["interpolation"] == 1, f"g={g}")

    # Curve node inverting its default grayscale $uv.x ramp -> left bright, right dark.
    fresh_graph()
    curve = add_node("curve")["id"]
    set_param(curve, {"curve": [
        {"x": 0.0, "y": 1.0, "l": 0.0, "r": 0.0},
        {"x": 1.0, "y": 0.0, "l": 0.0, "r": 0.0}]})
    curve_png = TMP_DIR / "curve_invert.png"
    export_png(curve, curve_png, size=32)
    w, h, ch, buf = decode_png(curve_png)
    left  = pixel(w, ch, buf, 1,     h // 2)
    right = pixel(w, ch, buf, w - 2, h // 2)
    check(S, "inverting curve makes left brighter than right", left[0] > right[0] + 40,
          f"left={left} right={right}")
    c = params_of(curve)["curve"]
    check(S, "curve round-trips 2 points", isinstance(c, list) and len(c) == 2, f"c={c}")


def section_output_node():
    """Output node: name/size params, generator connect, assign-to-material
    path (no crash / no visual assert headlessly)."""
    S = "output-node"
    fresh_graph()
    uni = add_node("uniform")["id"]
    output = add_node("output")["id"]
    set_param(uni, {"color": [0.3, 0.7, 0.2, 1.0]})
    set_param(output, {"name": "Base Color Tex", "size": 512})
    connect(uni, 0, output, 2)
    p = params_of(output)
    check(S, "output name + size round-trip", p.get("name") == "Base Color Tex" and p.get("size") == 512, f"params={p}")

    # Force a bake so the texture registers in the content library.
    export_png(output, TMP_DIR / "out_named.png", size=64)

    # The scene queries are addressed by scene name; use the first scene.
    scenes = call("list_scenes")
    scene_name = ""
    if isinstance(scenes, dict) and scenes.get("scenes"):
        scene_name = scenes["scenes"][0].get("name", "")
    elif isinstance(scenes, list) and scenes:
        scene_name = scenes[0].get("name", "")

    # The registered texture should surface in get_scene_textures by name.
    textures = call("get_scene_textures", {"scene_name": scene_name})
    tex_names = []
    if isinstance(textures, dict):
        for entry in textures.get("textures", []):
            tex_names.append(entry.get("name", ""))
    elif isinstance(textures, list):
        tex_names = [t.get("name", "") for t in textures if isinstance(t, dict)]
    # Registration happens during a rendered frame (render_products); it may lag
    # a headless MCP-only export. Treat presence as a bonus, absence as non-fatal.
    print(f"  (scene textures: {tex_names})")

    # Exercise the assign-to-material path: turn it on and set a material by
    # name if any exist; assert the tool calls succeed and the flag round-trips.
    mats = call("get_scene_materials", {"scene_name": scene_name})
    mat_names = []
    if isinstance(mats, dict):
        mat_names = [m.get("name", "") for m in mats.get("materials", [])]
    elif isinstance(mats, list):
        mat_names = [m.get("name", "") for m in mats if isinstance(m, dict)]
    args = {"assign": True}
    if mat_names:
        args["material"] = mat_names[0]
    set_param(output, args)
    p = params_of(output)
    check(S, "assign-to-material flag set without crash", p.get("assign") is True, f"params={p}")
    export_png(output, TMP_DIR / "out_assigned.png", size=32)
    check(S, "editor alive after assign path", len(get_graph()["nodes"]) == 2)


def section_multi_output_decompose():
    """Decompose is the editor's first multi-output filter node. Feed it a
    uniform whose channels differ, assert it exposes 4 grayscale outputs, and
    export each output slot to prove the composer selects the matching channel;
    then route one output onward through the Output node."""
    S = "multi-output"
    TMP_DIR.mkdir(parents=True, exist_ok=True)
    fresh_graph()

    color = [0.2, 0.4, 0.6, 1.0]
    uni = add_node("uniform")["id"]
    set_param(uni, {"color": color})
    dec = add_node("decompose")["id"]
    connect(uni, 0, dec, 0)  # uniform.rgba -> decompose.i

    graph = get_graph()
    node = node_by_id(graph, dec)
    check(S, "decompose exposes 4 grayscale outputs",
          node is not None and value_types(node["outputs"]) == ["f", "f", "f", "f"],
          f"outputs={value_types(node['outputs']) if node else None}")
    check(S, "decompose composable once fed", node is not None and node.get("composable") is True,
          f"composable={node.get('composable') if node else None}")

    # Each output slot must isolate a channel of the uniform color.
    for slot, channel_value, chan_name in ((0, color[0], "R"), (1, color[1], "G"),
                                           (2, color[2], "B"), (3, color[3], "A")):
        png = TMP_DIR / f"decompose_{chan_name}.png"
        export_png(dec, png, size=8, output_slot=slot)
        w, h, ch, buf = decode_png(png)
        cx = pixel(w, ch, buf, w // 2, h // 2)
        expected = round(channel_value * 255)
        # grayscale output is broadcast to RGB; compare the red channel.
        check(S, f"decompose slot {slot} ({chan_name}) center ~= channel value",
              abs(cx[0] - expected) <= 4, f"pixel={cx} expected~{expected}")

    # Route the Blue channel onward: decompose.B (slot 2) -> output.f (slot 0).
    output = add_node("output")["id"]
    connect(dec, 2, output, 0)
    out_png = TMP_DIR / "decompose_routed.png"
    result = export_png(output, out_png, size=16)
    check(S, "routed decompose output exports", isinstance(result, dict) and result.get("width") == 16,
          f"result={result}")
    w, h, ch, buf = decode_png(out_png)
    cx = pixel(w, ch, buf, w // 2, h // 2)
    check(S, "routed Blue channel bakes ~0.6 gray", abs(cx[0] - round(color[2] * 255)) <= 6,
          f"pixel={cx}")


def section_noise_variants():
    """Noise variants: generators with no inputs.

    A generator that compiles but produces a constant is broken in a way an
    export-succeeded check cannot see, so each is asserted to actually vary.
    voronoi_triangle is additionally checked on every one of its five outputs,
    since a wrong swizzle in any of them still compiles.
    """
    S = "noise-variants"
    TMP_DIR.mkdir(parents=True, exist_ok=True)

    def spread(node_id, name, output_slot=0, size=64):
        path = TMP_DIR / f"noise_{name}_{output_slot}.png"
        result = export_png(node_id, path, size=size, output_slot=output_slot)
        if not (isinstance(result, dict) and result.get("width") == size):
            return None
        w, h, ch, buf = decode_png(path)
        reds = [buf[(i * ch)] for i in range(w * h)]
        return max(reds) - min(reds)

    for type_name in ["wavelet_noise", "noise_anisotropic", "noise_white", "perlin_color"]:
        fresh_graph()
        node_id = add_node(type_name)["id"]
        delta = spread(node_id, type_name)
        check(S, f"{type_name} renders and varies", (delta is not None) and (delta > 16),
              f"max-min={delta}")

    # shard_fbm has two map inputs that default to their matching parameters, so
    # it must render standalone as well as driven.
    fresh_graph()
    shard = add_node("shard_fbm")["id"]
    delta = spread(shard, "shard_fbm_standalone")
    check(S, "shard_fbm renders and varies with both inputs unconnected",
          (delta is not None) and (delta > 16), f"max-min={delta}")
    perlin = add_node("perlin")["id"]
    connect(perlin, 0, shard, 0)
    connect(perlin, 0, shard, 1)
    delta = spread(shard, "shard_fbm_driven")
    check(S, "shard_fbm renders and varies when driven by a height map",
          (delta is not None) and (delta > 16), f"max-min={delta}")

    # Every voronoi_triangle output must render (a bad swizzle still compiles).
    fresh_graph()
    tri = add_node("voronoi_triangle")["id"]
    graph = get_graph()
    node = node_by_id(graph, tri)
    check(S, "voronoi_triangle exposes 5 outputs", len(node["outputs"]) == 5,
          f"count={len(node['outputs'])}")
    for slot in range(len(node["outputs"])):
        delta = spread(tri, "voronoi_triangle", output_slot=slot)
        check(S, f"voronoi_triangle output {slot} renders and varies",
              (delta is not None) and (delta > 8), f"max-min={delta}")

    # Coexistence: the renamed globals (shard_hash, tri_*) must not collide with
    # each other or with the existing voronoi / perlin nodes in one shader.
    fresh_graph()
    blend = add_node("blend")["id"]
    left = add_node("colorize")["id"]
    right = add_node("colorize")["id"]
    wavelet = add_node("wavelet_noise")["id"]
    shard = add_node("shard_fbm")["id"]
    voronoi = add_node("voronoi")["id"]
    perlin = add_node("perlin")["id"]
    tri = add_node("voronoi_triangle")["id"]
    connect(wavelet, 0, left, 0)
    connect(shard, 0, right, 0)
    connect(left, 0, blend, 0)
    connect(right, 0, blend, 1)
    connect(voronoi, 0, shard, 0)
    connect(perlin, 0, shard, 1)
    connect(tri, 0, left, 0)
    all_png = TMP_DIR / "noise_all_chained.png"
    result = export_png(blend, all_png, size=64)
    check(S, "new noise nodes coexist with voronoi/perlin in ONE shader",
          isinstance(result, dict) and result.get("width") == 64, f"result={result}")


def section_deterministic_patterns():
    """Deterministic patterns.

    These are pure uv -> value generators, so most of them can be asserted on a
    computed result rather than on "something rendered":

    - pattern is checked against its own definition. Every waveform is swept and
      only "constant" is allowed to be flat; the sawtooth-times-constant case
      must reproduce a left-to-right ramp, which pins down that the two enums
      substitute into the right argument slots (a swapped pair still compiles).
    - profile with the default black-to-white gradient in Fill style must get
      brighter towards the right, because the filled area under the profile
      grows with the gradient.
    - the glyph nodes are checked to CHANGE with the parameter that selects what
      is drawn (roman_numerals I vs XL, seven_segment 8 vs 1, japanese_glyphs
      hiragana vs katakana). A node stuck on one glyph renders and varies just
      as convincingly as a correct one.
    - the rest are asserted to vary, since a generator that compiles to a
      constant is broken in a way an export-succeeded check cannot see.

    The final block chains all eleven into ONE shader: globals deduplicate by
    exact string match, so a symbol clash between two of them (or with an older
    node) only fails to link when they share a graph.
    """
    S = "patterns"
    TMP_DIR.mkdir(parents=True, exist_ok=True)

    def image(node_id, name, output_slot=0, size=64):
        path = TMP_DIR / f"pattern_{name}_{output_slot}.png"
        result = export_png(node_id, path, size=size, output_slot=output_slot)
        if not (isinstance(result, dict) and result.get("width") == size):
            return None
        w, h, ch, buf = decode_png(path)
        return [buf[i * ch] for i in range(w * h)], w, h

    def spread(node_id, name, output_slot=0, size=64):
        got = image(node_id, name, output_slot, size)
        if got is None:
            return None
        reds, _, _ = got
        return max(reds) - min(reds)

    # -- pattern: swept against its own waveform definitions -----------------
    fresh_graph()
    pattern = add_node("pattern")["id"]
    # y = constant, mix = multiply, so the output is exactly wave_<x_wave>(x).
    set_param(pattern, {"mix": 0, "y_wave": 4, "x_scale": 1.0, "y_scale": 1.0})
    waves = ["sine", "triangle", "square", "sawtooth", "constant", "bounce"]
    for index, wave in enumerate(waves):
        set_param(pattern, {"x_wave": index})
        delta = spread(pattern, f"wave_{wave}")
        if wave == "constant":
            check(S, "pattern constant waveform is flat", delta == 0, f"max-min={delta}")
        else:
            check(S, f"pattern {wave} waveform varies", (delta is not None) and (delta > 16),
                  f"max-min={delta}")

    set_param(pattern, {"x_wave": 3})  # sawtooth(x) over one repeat = a ramp in x
    got = image(pattern, "ramp")
    if got is None:
        check(S, "pattern sawtooth exports", False)
    else:
        reds, w, h = got
        row = [reds[(h // 2) * w + x] for x in range(w)]
        monotone = all(row[x] <= row[x + 1] for x in range(w - 1))
        check(S, "pattern sawtooth is a left-to-right ramp",
              monotone and (row[0] < 32) and (row[-1] > 200),
              f"first={row[0]} last={row[-1]} monotone={monotone}")

    # Pins down the uv.y <-> image row mapping. A composed texture must store
    # its own shader uv space the right way up: row 0 is uv.y = 0, so sampling
    # the result at v reproduces the shader's uv.y = v. The texgen fullscreen
    # triangle used to derive uv straight from the NDC position, which hardcodes
    # the bottom_left (OpenGL) texture origin - on Vulkan / Metal that stored
    # every image mirrored, and a seven_segment 2 read as a 5. These nodes are
    # the first whose output is legible enough to make that obvious.
    set_param(pattern, {"mix": 0, "x_wave": 4, "x_scale": 1.0, "y_wave": 3, "y_scale": 1.0})
    got = image(pattern, "orientation", size=8)
    if got is None:
        check(S, "pattern y-ramp exports", False)
    else:
        reds, w, h = got
        column = [reds[y * w] for y in range(h)]
        check(S, "exported row 0 is uv.y ~ 0 (image stored the right way up)",
              (column[0] < 48) and (column[-1] > 200) and
              all(column[y] <= column[y + 1] for y in range(h - 1)),
              f"column={column}")

    # The same image through a Buffer node must come out identical. The buffer
    # render and the downstream sample of it share the uv mapping, so this held
    # before the orientation fix as well - it is asserted so a future change to
    # one side of that pair cannot silently mirror buffered subtrees.
    buffered = add_node("buffer")["id"]
    connect(pattern, 0, buffered, 0)
    got_buffered = image(buffered, "orientation_buffered", size=8)
    if (got is None) or (got_buffered is None):
        check(S, "buffered y-ramp exports", False)
    else:
        direct_column   = [got[0][y * got[1]] for y in range(got[2])]
        buffered_column = [got_buffered[0][y * got_buffered[1]] for y in range(got_buffered[2])]
        check(S, "a Buffer node preserves orientation", direct_column == buffered_column,
              f"direct={direct_column} buffered={buffered_column}")

    for combine in range(6):  # every mix_* combiner must compile and render
        set_param(pattern, {"mix": combine, "x_wave": 0, "y_wave": 0, "x_scale": 4.0, "y_scale": 4.0})
        delta = spread(pattern, f"mix_{combine}")
        check(S, f"pattern combiner {combine} renders and varies",
              (delta is not None) and (delta > 8), f"max-min={delta}")

    # -- generators asserted to vary -----------------------------------------
    for type_name in ["cairo", "iching", "runes", "scratches"]:
        fresh_graph()
        node_id = add_node(type_name)["id"]
        delta = spread(node_id, type_name)
        check(S, f"{type_name} renders and varies", (delta is not None) and (delta > 16),
              f"max-min={delta}")

    # -- multi-output generators: every output separately --------------------
    for type_name, output_count in [("beehive", 2), ("arc_pavement", 3)]:
        fresh_graph()
        node_id = add_node(type_name)["id"]
        node = node_by_id(get_graph(), node_id)
        check(S, f"{type_name} exposes {output_count} outputs", len(node["outputs"]) == output_count,
              f"count={len(node['outputs'])}")
        for slot in range(len(node["outputs"])):
            delta = spread(node_id, type_name, output_slot=slot)
            check(S, f"{type_name} output {slot} renders and varies",
                  (delta is not None) and (delta > 8), f"max-min={delta}")

    # -- profile: brighter to the right under a black-to-white gradient ------
    fresh_graph()
    profile = add_node("profile")["id"]
    set_param(profile, {"style": 1})  # Fill
    got = image(profile, "profile_fill")
    if got is None:
        check(S, "profile exports", False)
    else:
        reds, w, h = got
        left = sum(reds[y * w + 0] for y in range(h)) / h
        right = sum(reds[y * w + (w - 1)] for y in range(h)) / h
        check(S, "profile fill grows with the gradient", right > left + 32,
              f"left_mean={left:.1f} right_mean={right:.1f}")
    set_param(profile, {"style": 0})  # Curve
    delta = spread(profile, "profile_curve")
    check(S, "profile curve style renders and varies", (delta is not None) and (delta > 16),
          f"max-min={delta}")

    # -- glyph nodes: the drawn glyph must follow its selector ---------------
    def differs(node_id, name, first, second, threshold=64):
        set_param(node_id, first)
        a = image(node_id, f"{name}_a")
        set_param(node_id, second)
        b = image(node_id, f"{name}_b")
        if (a is None) or (b is None):
            return None
        return sum(abs(x - y) for x, y in zip(a[0], b[0])) / len(a[0])

    fresh_graph()
    roman = add_node("roman_numerals")["id"]
    delta = spread(roman, "roman_default")
    check(S, "roman_numerals renders and varies", (delta is not None) and (delta > 16),
          f"max-min={delta}")
    diff = differs(roman, "roman", {"n": 1.0}, {"n": 40.0})
    check(S, "roman_numerals I and XL draw different glyphs", (diff is not None) and (diff > 2.0),
          f"mean-abs-diff={diff}")

    fresh_graph()
    seven = add_node("seven_segment")["id"]
    delta = spread(seven, "seven_default")
    check(S, "seven_segment renders and varies", (delta is not None) and (delta > 16),
          f"max-min={delta}")
    diff = differs(seven, "seven", {"n": 8.0}, {"n": 1.0})
    check(S, "seven_segment 8 and 1 light different segments", (diff is not None) and (diff > 2.0),
          f"mean-abs-diff={diff}")

    fresh_graph()
    glyphs = add_node("japanese_glyphs")["id"]
    delta = spread(glyphs, "glyphs_default")
    check(S, "japanese_glyphs renders and varies", (delta is not None) and (delta > 16),
          f"max-min={delta}")
    diff = differs(glyphs, "glyphs_sys", {"sys": 0}, {"sys": 1})
    check(S, "japanese_glyphs hiragana and katakana differ", (diff is not None) and (diff > 2.0),
          f"mean-abs-diff={diff}")
    diff = differs(glyphs, "glyphs_char", {"sys": 1, "char": 1.0}, {"sys": 1, "char": 30.0})
    check(S, "japanese_glyphs draws the selected character", (diff is not None) and (diff > 2.0),
          f"mean-abs-diff={diff}")
    set_param(glyphs, {"sys": 0, "char": 1.0, "gs": 4.0})  # grid mode takes a different branch
    delta = spread(glyphs, "glyphs_grid")
    check(S, "japanese_glyphs grid mode renders and varies", (delta is not None) and (delta > 16),
          f"max-min={delta}")

    # -- all eleven in ONE shader: the globals-dedup / symbol-clash check ----
    fresh_graph()
    blend = add_node("blend")["id"]
    left_mix = add_node("colorize")["id"]
    right_mix = add_node("colorize")["id"]
    connect(left_mix, 0, blend, 0)
    connect(right_mix, 0, blend, 1)
    family = ["pattern", "beehive", "cairo", "arc_pavement", "iching", "runes",
              "roman_numerals", "seven_segment", "scratches", "profile", "japanese_glyphs"]
    for index, type_name in enumerate(family):
        node_id = add_node(type_name)["id"]
        connect(node_id, 0, left_mix if (index % 2 == 0) else right_mix, 0)
    # The existing generators share the shader too: pattern's wave_*, runes' and
    # roman_numerals' inlined sdLine, and japanese_glyphs' jg_* must not collide
    # with voronoi / perlin / voronoi_triangle / shard_fbm.
    for type_name in ["voronoi", "perlin", "voronoi_triangle", "shard_fbm"]:
        node_id = add_node(type_name)["id"]
        connect(node_id, 0, left_mix, 0)
    chained = TMP_DIR / "pattern_all_chained.png"
    result = export_png(blend, chained, size=64)
    check(S, "all deterministic pattern nodes coexist in ONE shader",
          isinstance(result, dict) and result.get("width") == 64, f"result={result}")


def section_add_all():
    """"Add all": one node of every palette type, grid-laid, one undo step.

    Same path as the canvas background context menu item. The node count is
    asserted against texture_graph_list_node_types, so a node type missing
    from the palette (or the list) fails here rather than silently drifting. The undo /
    redo assertions are the point of the compound operation: backing the batch
    out must take ONE undo, not one per node.
    """
    S = "add-all"
    fresh_graph()
    check(S, "graph starts empty", len(get_graph()["nodes"]) == 0)

    result = call("texture_graph_add_all")
    listed = palette_node_types()
    expected = len(listed)
    check(S, f"add_all reports {expected} nodes added",
          isinstance(result, dict) and (result.get("added") == expected),
          f"result={result} expected={expected}")
    check(S, "every palette type is on the canvas", len(get_graph()["nodes"]) == expected,
          f"count={len(get_graph()['nodes'])}")

    types_present = {node["type"] for node in get_graph()["nodes"]}
    missing = sorted(listed - types_present)
    extra   = sorted(types_present - listed)
    check(S, "canvas node types match the node type list exactly", (not missing) and (not extra),
          f"missing={missing} extra={extra}")

    undo_before = undo_depth()
    undo()
    check(S, "one undo removes the whole batch", len(get_graph()["nodes"]) == 0,
          f"count={len(get_graph()['nodes'])}")
    check(S, "undo stack shrank by exactly one entry", undo_depth() == (undo_before - 1),
          f"before={undo_before} after={undo_depth()}")
    redo()
    check(S, "one redo restores the whole batch", len(get_graph()["nodes"]) == expected,
          f"count={len(get_graph()['nodes'])}")

    # Called twice it must add a second full set, not a partial one - the batch
    # builds its nodes up front and commits them in one operation, so a bug
    # there would show as a short second batch.
    result = call("texture_graph_add_all")
    check(S, "a second add_all adds the full set again",
          isinstance(result, dict) and (result.get("added") == expected), f"result={result}")
    check(S, "canvas now holds two of every type", len(get_graph()["nodes"]) == (2 * expected),
          f"count={len(get_graph()['nodes'])}")
    undo()
    check(S, "and one undo backs the second batch out", len(get_graph()["nodes"]) == expected,
          f"count={len(get_graph()['nodes'])}")


def section_color_tone():
    """Color / tone filters.

    These nodes have exactly predictable outputs, so the assertions are on
    computed values rather than on "something rendered": a known luminosity, a
    colorspace round trip returning its source color, a self-comparison being
    zero. Anything weaker would pass on a node that compiles but computes the
    wrong thing.
    """
    S = "color"
    TMP_DIR.mkdir(parents=True, exist_ok=True)

    def center_px(node_id, name, size=16):
        path = TMP_DIR / f"color_{name}.png"
        export_png(node_id, path, size=size)
        w, h, ch, buf = decode_png(path)
        base = (((h // 2) * w) + (w // 2)) * ch
        return [buf[base + i] for i in range(4)]

    # greyscale / Luminosity is 0.21r + 0.72g + 0.07b; for (0.2, 0.6, 0.9) that
    # is 0.537 -> 137.
    fresh_graph()
    uni = add_node("uniform")["id"]
    grey = add_node("greyscale")["id"]
    set_param(uni, {"color": [0.2, 0.6, 0.9, 1.0]})
    set_param(grey, {"mode": 2})
    connect(uni, 0, grey, 0)
    px = center_px(grey, "greyscale_luminosity")
    check(S, "greyscale/Luminosity computes 0.21r+0.72g+0.07b", abs(px[0] - 137) <= 3,
          f"got={px[0]} expected~137")

    # Each colorspace must round trip: RGB -> X -> RGB returns the source color.
    for space_index, space in ((1, "hsv"), (2, "yuv")):
        fresh_graph()
        uni = add_node("uniform")["id"]
        fwd = add_node("convert_colorspace")["id"]
        back = add_node("convert_colorspace")["id"]
        set_param(uni, {"color": [0.2, 0.6, 0.9, 1.0]})
        set_param(fwd, {"direction": 0, "colorspace": space_index})
        set_param(back, {"direction": 1, "colorspace": space_index})
        connect(uni, 0, fwd, 0)
        connect(fwd, 0, back, 0)
        px = center_px(back, f"{space}_roundtrip")
        expected = [51, 153, 230]
        ok = all(abs(px[i] - expected[i]) <= 4 for i in range(3))
        check(S, f"convert_colorspace RGB->{space.upper()}->RGB round trips", ok,
              f"got={px[:3]} expected~{expected}")

    # compare() of an input with itself is zero everywhere.
    fresh_graph()
    uni = add_node("uniform")["id"]
    cmp_node = add_node("compare")["id"]
    set_param(uni, {"color": [0.3, 0.4, 0.5, 1.0]})
    connect(uni, 0, cmp_node, 0)
    connect(uni, 0, cmp_node, 1)
    px = center_px(cmp_node, "compare_identical")
    check(S, "compare of identical inputs is zero", px[0] <= 2, f"got={px[0]}")

    # ensure_rgba turns 0.5 grey into opaque mid grey.
    fresh_graph()
    ugrey = add_node("uniform_greyscale")["id"]
    to_rgba = add_node("ensure_rgba")["id"]
    connect(ugrey, 0, to_rgba, 0)
    px = center_px(to_rgba, "ensure_rgba")
    check(S, "ensure_rgba(0.5) is opaque mid grey", abs(px[0] - 128) <= 3 and px[3] > 250, f"got={px}")

    # default_color supplies its color while the input is unconnected.
    fresh_graph()
    dcol = add_node("default_color")["id"]
    set_param(dcol, {"default": [1.0, 0.0, 0.0, 1.0]})
    px = center_px(dcol, "default_color")
    check(S, "default_color renders its color when unconnected", px[0] > 250 and px[1] < 8, f"got={px[:3]}")

    # colormap looks its (grayscale) input up in the second input: feeding a
    # ramp through a ramp colormap must reproduce the ramp exactly.
    fresh_graph()
    ramp_src = add_node("gradient")["id"]
    to_f = add_node("greyscale")["id"]
    ramp_map = add_node("gradient")["id"]
    cmap = add_node("colormap")["id"]
    connect(ramp_src, 0, to_f, 0)
    connect(to_f, 0, cmap, 0)
    connect(ramp_map, 0, cmap, 1)
    src_path = TMP_DIR / "color_colormap_src.png"
    out_path = TMP_DIR / "color_colormap_out.png"
    export_png(to_f, src_path, size=64)
    export_png(cmap, out_path, size=64)
    w, h, ch, src_buf = decode_png(src_path)
    _, _, _, out_buf = decode_png(out_path)
    row = h // 2
    src_row = [src_buf[((row * w) + x) * ch] for x in range(w)]
    out_row = [out_buf[((row * w) + x) * ch] for x in range(w)]
    check(S, "colormap(ramp, ramp) reproduces the ramp",
          all(abs(src_row[i] - out_row[i]) <= 6 for i in range(w)),
          f"src={src_row[:3]}..{src_row[-3:]} out={out_row[:3]}..{out_row[-3:]}")

    # The "$(name_uv)_$invert" idiom (a boolean selecting a local BY NAME) must
    # actually toggle: inverted output is the complement of the plain one.
    fresh_graph()
    uni = add_node("uniform")["id"]
    step_plain = add_node("tones_step")["id"]
    set_param(uni, {"color": [0.75, 0.75, 0.75, 1.0]})
    connect(uni, 0, step_plain, 0)
    px_plain = center_px(step_plain, "tones_step_plain")
    set_param(step_plain, {"invert": True})
    px_inv = center_px(step_plain, "tones_step_inverted")
    check(S, "tones_step invert selects the complementary local",
          abs((255 - px_plain[0]) - px_inv[0]) <= 3, f"plain={px_plain[0]} inverted={px_inv[0]}")

    # Coexistence: every color/tone node in one composed shader (globals are
    # deduplicated by exact string, see section_transform).
    fresh_graph()
    bricks = add_node("bricks")["id"]
    colorize = add_node("colorize")["id"]
    connect(bricks, 0, colorize, 0)
    chain = ["tones", "tones_map", "tones_step", "convert_colorspace", "default_color"]
    prev = colorize
    for type_name in chain:
        node_id = add_node(type_name)["id"]
        connect(prev, 0, node_id, 0)
        prev = node_id
    grey2 = add_node("greyscale")["id"]
    connect(prev, 0, grey2, 0)
    for type_name in ["tones_range", "tonality"]:
        node_id = add_node(type_name)["id"]
        connect(grey2, 0, node_id, 0)
        grey2 = node_id
    final = add_node("ensure_rgba")["id"]
    connect(grey2, 0, final, 0)
    pal = add_node("palettize")["id"]
    connect(final, 0, pal, 0)
    connect(colorize, 0, pal, 1)
    all_png = TMP_DIR / "color_all_chained.png"
    result = export_png(pal, all_png, size=64)
    check(S, "all color/tone nodes compose+compile in ONE shader",
          isinstance(result, dict) and result.get("width") == 64, f"result={result}")


def section_transform():
    """Transform / UV warp family: nodes that resample the input at a rewritten
    coordinate.

    Two things are worth asserting beyond "the node exists". First, that the
    coordinate rewrite is actually applied - checked on a horizontal ramp,
    where the expected pixel mapping is exact. Second, that all of these nodes
    can coexist in ONE composed shader: each carries its own GLSL global, and
    erhe deduplicates globals by exact string match, so a helper embedded in
    two different globals would be emitted twice and fail to link - a failure
    that only appears when both nodes are in one graph and that the standalone
    descriptor self-check cannot see.
    """
    S = "transform"
    TMP_DIR.mkdir(parents=True, exist_ok=True)

    def ramp_row(node_id, name, size=64):
        """Export a node and return the middle row of its red channel."""
        path = TMP_DIR / f"transform_{name}.png"
        export_png(node_id, path, size=size)
        w, h, ch, buf = decode_png(path)
        row = h // 2
        return [buf[((row * w) + x) * ch] for x in range(w)]

    # A horizontal black->white ramp: the source for the exact-mapping checks.
    fresh_graph()
    src = add_node("gradient")["id"]
    base = ramp_row(src, "ramp_source")
    check(S, "gradient source is a rising ramp", base[0] < 16 and base[-1] > 239 and base[0] < base[-1],
          f"first={base[0]} last={base[-1]}")

    # mirror (horizontal, offset 0) maps x -> abs(x-0.5)+0.5, so the row must be
    # symmetric about the center and brightest at BOTH edges.
    fresh_graph()
    grad = add_node("gradient")["id"]
    mir = add_node("mirror")["id"]
    connect(grad, 0, mir, 0)
    row = ramp_row(mir, "mirror")
    n = len(row)
    symmetric = all(abs(row[i] - row[n - 1 - i]) <= 4 for i in range(n // 2))
    check(S, "mirror output is symmetric about the center", symmetric,
          f"left={row[:4]} right={row[-4:]}")
    check(S, "mirror is brightest at both edges, darkest at the center",
          row[0] > 239 and row[-1] > 239 and row[n // 2] < row[0] - 64,
          f"edges=({row[0]},{row[-1]}) center={row[n // 2]}")

    # repeat wraps the coordinate: scaling x2 then repeating yields two ramps
    # across the row, so the row must fall at least once (a reset).
    fresh_graph()
    grad = add_node("gradient")["id"]
    sc = add_node("scale")["id"]
    rep = add_node("repeat")["id"]
    set_param(sc, {"scale_x": 0.5, "scale_y": 1.0})
    connect(grad, 0, sc, 0)
    connect(sc, 0, rep, 0)
    row = ramp_row(rep, "repeat")
    resets = sum(1 for i in range(1, len(row)) if row[i] + 32 < row[i - 1])
    check(S, "repeat wraps the coordinate (ramp restarts)", resets >= 1, f"resets={resets}")

    # The coexistence / global-collision regression: every transform node in one
    # chain, composed into a single shader.
    fresh_graph()
    bricks = add_node("bricks")["id"]
    colorize = add_node("colorize")["id"]
    perlin = add_node("perlin")["id"]
    connect(bricks, 0, colorize, 0)
    gray_inputs = {"warp": [1, 2], "magnify": [1], "refract": [1], "directional_warp": [1, 2]}
    chain = ["rotate", "scale", "shear", "skew", "mirror", "repeat", "swirl", "spherize",
             "magnify", "kaleidoscope", "warp", "directional_warp", "refract"]
    prev = colorize
    for type_name in chain:
        node_id = add_node(type_name)["id"]
        connect(prev, 0, node_id, 0)
        for slot in gray_inputs.get(type_name, []):
            connect(perlin, 0, node_id, slot)
        prev = node_id
    all_png = TMP_DIR / "transform_all_chained.png"
    result = export_png(prev, all_png, size=64)
    check(S, f"all {len(chain)} transform nodes compose+compile in ONE shader",
          isinstance(result, dict) and result.get("width") == 64, f"result={result}")
    w, h, ch, buf = decode_png(all_png)
    reds = [buf[(i * ch)] for i in range(w * h)]
    check(S, "the chained result renders actual content (not flat)",
          (max(reds) - min(reds)) > 16, f"min={min(reds)} max={max(reds)}")


def section_switch():
    """Switch selects a branch at COMPOSE time (Material Maker gen_switch.gd).

    The point of the node is that the unselected branch contributes nothing to
    the shader, so the assertions are on rendered pixels per selection rather
    than on the node merely existing.
    """
    S = "switch"
    TMP_DIR.mkdir(parents=True, exist_ok=True)
    fresh_graph()

    sw = add_node("switch")["id"]
    red = add_node("uniform")["id"]
    blue = add_node("uniform")["id"]
    set_param(red,  {"color": [1.0, 0.0, 0.0, 1.0]})
    set_param(blue, {"color": [0.0, 0.0, 1.0, 1.0]})
    connect(red, 0, sw, 0)
    connect(blue, 0, sw, 1)

    def center(selection, name):
        set_param(sw, {"source": selection})
        path = TMP_DIR / f"switch_{name}.png"
        export_png(sw, path, size=16)
        w, h, ch, buf = decode_png(path)
        return pixel(w, ch, buf, 8, 8)

    px1 = center(0, "in1_red")
    check(S, "source=0 selects in1 (red)", px1[0] > 200 and px1[2] < 55, f"pixel={px1}")
    px2 = center(1, "in2_blue")
    check(S, "source=1 selects in2 (blue)", px2[2] > 200 and px2[0] < 55, f"pixel={px2}")
    check(S, "changing source changes the rendered result", px1 != px2, f"{px1} vs {px2}")

    # An unconnected selection falls back to the input default (opaque black)
    # rather than erroring or keeping the previous branch.
    px3 = center(2, "in3_unconnected")
    check(S, "source=2 (unconnected) renders the default, opaque black",
          all(v < 12 for v in px3[:3]) and px3[3] > 200, f"pixel={px3}")

    # A grayscale generator links to the rgba switch (implicit f -> rgba)
    # and to switch_grayscale.
    fresh_graph()
    sw_rgba = add_node("switch")["id"]
    sw_gray = add_node("switch_grayscale")["id"]
    perlin = add_node("perlin")["id"]
    check(S, "grayscale source accepted by the rgba switch (implicit conversion)",
          connect(perlin, 0, sw_rgba, 0) is not None)
    check(S, "grayscale source accepted by switch_grayscale",
          connect(perlin, 0, sw_gray, 0) is not None)

    # switch_rgb likewise takes rgb sources (color_noise is rgb).
    fresh_graph()
    sw_rgb = add_node("switch_rgb")["id"]
    cnoise = add_node("color_noise")["id"]
    check(S, "rgb source accepted by switch_rgb", connect(cnoise, 0, sw_rgb, 0) is not None)


def section_new_filters():
    """A few Phase 4b filters proven end-to-end: invert flips a color, the math
    op enum switches behavior (A*0 -> flat black), and remap collapses a varying
    input to a constant. Each exercises a distinct substitution path (rgba
    expression, enum-as-code-fragment, inline code + float uniforms)."""
    S = "new-filters"
    TMP_DIR.mkdir(parents=True, exist_ok=True)

    # invert: uniform color -> invert -> center pixel is 1 - color (RGB).
    fresh_graph()
    color = [0.2, 0.6, 0.9, 1.0]
    uni = add_node("uniform")["id"]
    set_param(uni, {"color": color})
    inv = add_node("invert")["id"]
    connect(uni, 0, inv, 0)
    inv_png = TMP_DIR / "invert.png"
    export_png(inv, inv_png, size=16)
    w, h, ch, buf = decode_png(inv_png)
    cx = pixel(w, ch, buf, 8, 8)
    expected = [round((1.0 - color[i]) * 255) for i in range(3)] + [round(color[3] * 255)]
    match = all(abs(cx[i] - expected[i]) <= 4 for i in range(4))
    check(S, "invert flips RGB and keeps A", match, f"pixel={cx} expected={expected}")

    # math: perlin -> math.in1 with op A*B and default B = 0 -> flat black.
    fresh_graph()
    perlin = add_node("perlin")["id"]
    set_param(perlin, {"scale_x": 6.0, "scale_y": 6.0, "iterations": 4.0})
    math = add_node("math")["id"]
    connect(perlin, 0, math, 0)
    set_param(math, {"op": 2, "default_in2": 0.0})  # op index 2 == A*B
    math_png = TMP_DIR / "math_mul0.png"
    export_png(math, math_png, size=32)
    w, h, ch, buf = decode_png(math_png)
    reds = [buf[(i * ch)] for i in range(w * h)]
    check(S, "math A*0 renders flat black", max(reds) <= 4, f"min={min(reds)} max={max(reds)}")

    # remap: perlin -> remap with min==max collapses the varying input to a
    # constant (min + in*(max-min) - mod(...) == min when max==min).
    fresh_graph()
    perlin = add_node("perlin")["id"]
    set_param(perlin, {"scale_x": 6.0, "scale_y": 6.0, "iterations": 4.0})
    remap = add_node("remap")["id"]
    connect(perlin, 0, remap, 0)
    set_param(remap, {"min": 0.3, "max": 0.3, "step": 0.0})
    remap_png = TMP_DIR / "remap_const.png"
    export_png(remap, remap_png, size=32)
    w, h, ch, buf = decode_png(remap_png)
    reds = [buf[(i * ch)] for i in range(w * h)]
    flat = (max(reds) - min(reds)) <= 4
    near = abs((sum(reds) / len(reds)) - round(0.3 * 255)) <= 8
    check(S, "remap min==max collapses to constant ~0.3", flat and near,
          f"min={min(reds)} max={max(reds)} mean={sum(reds) / len(reds):.1f}")


def section_nonfinite_mask():
    """Positive and negative control of export_png's count_nonfinite.

    The node verify script requires nonfinite_texels == 0 for every node; this
    shows the count sees a NaN and an infinity when there is one. The operands
    are uniforms, so the compiler cannot fold the result. exp(200) overflows
    without a division; sqrt(-1) is undefined in GLSL and proves nothing."""
    S = "nonfinite"
    TMP_DIR.mkdir(parents=True, exist_ok=True)
    fresh_graph()
    math_node = add_node("math")["id"]

    def count(name, parameters):
        set_param(math_node, parameters)
        result = call("texture_graph_export_png", {
            "node_id": math_node, "path": str(TMP_DIR / f"nonfinite_{name}.png"),
            "width": 16, "height": 16, "output_slot": 0, "count_nonfinite": True})
        return result.get("nonfinite_texels") if isinstance(result, dict) else None

    texels = 16 * 16
    got = count("zero_div_zero", {"op": 3, "default_in1": 0.0, "default_in2": 0.0, "clamp": False})
    check(S, "0/0 is NaN in every texel", got == texels, f"nonfinite_texels={got}")
    got = count("exp_overflow", {"op": 31, "default_in1": 200.0, "default_in2": 0.0, "clamp": False})
    check(S, "exp(200) is infinite in every texel", got == texels, f"nonfinite_texels={got}")
    got = count("finite", {"op": 3, "default_in1": 0.5, "default_in2": 0.25, "clamp": False})
    check(S, "0.5/0.25 is finite in every texel", got == 0, f"nonfinite_texels={got}")


def local_row_variation(w, h, ch, buf, channel=0):
    """Sum of absolute horizontal neighbor differences on one channel - a proxy
    for local high-frequency content (blur lowers it)."""
    total = 0
    for y in range(h):
        row = y * w
        for x in range(w - 1):
            a = buf[(row + x) * ch + channel]
            b = buf[(row + x + 1) * ch + channel]
            total += abs(a - b)
    return total


def section_buffer():
    """Phase 5 buffer node: an explicit render-to-texture cut point. A buffer
    renders its input subtree once into a real texture; downstream nodes sample
    that texture instead of re-inlining the subtree. Proven by (a) a buffer
    faithfully reproducing a flat input color when sampled through a reroute, and
    (b) one buffer feeding two consumers that both read the same result."""
    S = "buffer"
    TMP_DIR.mkdir(parents=True, exist_ok=True)
    fresh_graph()

    # uniform -> buffer -> reroute : the reroute samples the buffer's texture
    # (the compose DAG cuts at the buffer), so its export must match the uniform.
    uni = add_node("uniform")["id"]
    buf = add_node("buffer")["id"]
    rer = add_node("reroute")["id"]
    color = [0.3, 0.55, 0.8, 1.0]
    set_param(uni, {"color": color})
    check(S, "uniform -> buffer connects", connect(uni, 0, buf, 2))       # rgba -> rgba input
    check(S, "buffer -> reroute connects", connect(buf, 2, rer, 0))       # rgba output -> reroute
    get_graph()

    rer_png = TMP_DIR / "buffer_reroute.png"
    result = export_png(rer, rer_png, size=16)
    check(S, "reroute-over-buffer export returns dims",
          isinstance(result, dict) and result.get("width") == 16, f"result={result}")
    w, h, ch, rbuf = decode_png(rer_png)
    rc = pixel(w, ch, rbuf, 8, 8)
    expected = [round(c * 255) for c in color]
    match = all(abs(rc[i] - expected[i]) <= 5 for i in range(4))
    check(S, "buffer faithfully reproduces its input color (sampled downstream)", match,
          f"pixel={rc} expected={expected}")

    # One buffer feeding two consumers: both reroutes must read the same texture.
    rer2 = add_node("reroute")["id"]
    check(S, "buffer -> second reroute connects", connect(buf, 2, rer2, 0))
    get_graph()
    rer2_png = TMP_DIR / "buffer_reroute2.png"
    export_png(rer2, rer2_png, size=16)
    _, _, _, rbuf2 = decode_png(rer2_png)
    c2 = pixel(w, ch, rbuf2, 8, 8)
    same = all(abs(c2[i] - rc[i]) <= 2 for i in range(4))
    check(S, "buffer feeding two consumers yields the same result", same, f"a={rc} b={c2}")

    # A buffer with no source holds transparent black (Material Maker's gen_buffer renders its default shader).
    fresh_graph()
    lonely_buf = add_node("buffer")["id"]
    lonely_rer = add_node("reroute")["id"]
    connect(lonely_buf, 2, lonely_rer, 0)
    get_graph()
    lonely_png = TMP_DIR / "buffer_lonely.png"
    result = export_png(lonely_rer, lonely_png, size=8)
    check(S, "export of reroute over an unfed buffer succeeds", isinstance(result, dict) and result.get("width") == 8, f"result={result}")
    lw, lh, lch, lbuf = decode_png(lonely_png)
    check(S, "an unfed buffer is transparent black", all(lbuf[i] == 0 for i in range(lw * lh * lch)), f"first={list(lbuf[:8])}")



def section_many_samplers():
    """One composition sampling 18 distinct buffers: more samplers than
    Metal's 16 direct [[sampler(N)]] slots (doc/erhe/metal_backend.md
    "Two Sampler Binding Paths"). The program must compile and render."""
    S = "many-samplers"
    TMP_DIR.mkdir(parents=True, exist_ok=True)
    fresh_graph()
    count = 18
    value = 0.05
    uni = add_node("uniform")["id"]
    set_param(uni, {"color": [value, value, value, 1.0]})
    buffers = []
    for _ in range(count):
        buf = add_node("buffer")["id"]
        connect(uni, 0, buf, 2)
        buffers.append(buf)
    # A chain of A+B math nodes inlines into one program that samples every buffer.
    total = buffers[0]
    for buf in buffers[1:]:
        add = add_node("math")["id"]
        set_param(add, {"op": 0, "clamp": False})
        connect(total, 0, add, 0)
        connect(buf, 0, add, 1)
        total = add
    get_graph()
    png = TMP_DIR / "many_samplers.png"
    result = export_png(total, png, size=16)
    check(S, f"sum of {count} buffers exports", isinstance(result, dict) and result.get("width") == 16, f"result={result}")
    w, h, ch, pbuf = decode_png(png)
    red = pixel(w, ch, pbuf, 8, 8)[0]
    expected = round(count * value * 255)
    check(S, f"sum of {count} buffers reads {count} x {value}", abs(red - expected) <= 8, f"red={red} expected={expected}")
    check(S, "editor still answers after the render", isinstance(get_graph(), dict))


def section_iterate_unsourced_init():
    """An iteration zone whose init is unlinked and whose loop is the begin itself:
    the unsourced init renders transparent black and the loop copies it, so the result is all zero."""
    S = "iterate_unsourced_init"
    TMP_DIR.mkdir(parents=True, exist_ok=True)
    fresh_graph()
    end = add_node("iterate")["id"]
    begin = params_of(end)["zone"]
    check(S, "the zone has a begin", isinstance(begin, int) and begin != end, f"zone={begin}")
    check(S, "begin -> end loop connects", connect(begin, 0, end, 1))
    get_graph()
    png = TMP_DIR / "iterate_unsourced_init.png"
    result = export_png(end, png, size=8)
    check(S, "export of the end succeeds", isinstance(result, dict) and result.get("width") == 8, f"result={result}")
    w, h, ch, buf = decode_png(png)
    check(S, "an unsourced init iterates to transparent black", ch == 4 and all(buf[i] == 0 for i in range(w * h * ch)), f"channels={ch} first={list(buf[:8])}")

def write_glb_json(path, document):
    """Replace the JSON chunk of a .glb file, keeping its other chunks."""
    blob = pathlib.Path(path).read_bytes()
    text = json.dumps(document).encode("utf-8")
    text += b" " * ((4 - (len(text) % 4)) % 4)
    chunks = []
    offset = 12
    while offset + 8 <= len(blob):
        chunk_length = int.from_bytes(blob[offset:offset + 4], "little")
        chunk_type   = blob[offset + 4:offset + 8]
        data = text if chunk_type == b"JSON" else blob[offset + 8:offset + 8 + chunk_length]
        chunks.append(len(data).to_bytes(4, "little") + chunk_type + data)
        offset += 8 + chunk_length
    body = b"".join(chunks)
    header = blob[0:8] + (12 + len(body)).to_bytes(4, "little")
    pathlib.Path(path).write_bytes(header + body)


def saved_buffer_parameters(document, graph_name):
    """Parameters of every buffer node of the named graph texture in a saved scene."""
    graphs = document.get("extensions", {}).get("ERHE_node_graphs", {}).get("graph_textures", [])
    graph = next((g for g in graphs if g.get("name") == graph_name), {})
    return [n.get("parameters", {}) for n in graph.get("graph", {}).get("nodes", []) if n.get("type") == "buffer"]


def section_buffer_format():
    """Buffer options (format, filter, mipmap). perlin -> math (A*4) -> buffer ->
    math (A*0.25) exports the perlin back from a float buffer and at most 0.25
    from an 8-bit one, which clamps at 1. A +2048 / -2048 pair tells 16-bit from
    32-bit float: a half float has no fraction left at 2048. Nearest filtering
    shows as pixel pairs of a 2x magnification; mipmaps lower the aliasing of a
    16x minification. A saved buffer without the format key loads as 8-bit."""
    S = "buffer-format"
    TMP_DIR.mkdir(parents=True, exist_ok=True)
    fresh_graph()
    graph_name = get_graph().get("graph_texture_name")

    perlin = add_node("perlin")["id"]
    up     = add_node("math")["id"]
    buf    = add_node("buffer")["id"]
    down   = add_node("math")["id"]
    set_param(perlin, {"scale_x": 6.0, "scale_y": 6.0, "iterations": 3.0})
    check(S, "perlin -> math connects",  connect(perlin, 0, up, 0))
    check(S, "math -> buffer connects",  connect(up, 0, buf, 0))
    check(S, "buffer -> math connects",  connect(buf, 0, down, 0))
    params = params_of(buf)
    check(S, "a new buffer is 16-bit float, linear, no mipmaps",
          (params.get("format") == "float16") and (params.get("filter") == "linear") and (params.get("mipmap") is False),
          f"params={params}")

    def chain(up_op, up_b, down_op, down_b):
        set_param(up,   {"op": up_op,   "default_in2": up_b,   "clamp": False})
        set_param(down, {"op": down_op, "default_in2": down_b, "clamp": False})

    def reds_of(node_id, name, size=32):
        wait_frames(3)  # the edited buffer re-renders in the next editor frame
        path = TMP_DIR / f"buffer_format_{name}.png"
        export_png(node_id, path, size=size)
        w, h, ch, data = decode_png(path)
        return [data[i * ch] for i in range(w * h)], w, h, ch, data

    def mean_abs_diff(a, b):
        return sum(abs(x - y) for x, y in zip(a, b)) / max(1, len(a))

    direct, _, _, _, _ = reds_of(perlin, "direct")
    check(S, "the perlin reaches above 0.5", max(direct) > 128, f"max={max(direct)}")

    set_param(buf, {"size": 512})  # the buffer has no output to take a size from
    chain(2, 4.0, 2, 0.25)  # A*4 then A*0.25
    for fmt in ["unorm8", "float16", "float32"]:
        set_param(buf, {"format": fmt})
        reds, _, _, _, _ = reds_of(down, f"scale_{fmt}")
        if fmt == "unorm8":
            check(S, "an 8-bit buffer clamps 4*perlin at 1 (output <= 0.25)", max(reds) <= 66, f"max={max(reds)}")
        else:
            diff = mean_abs_diff(reds, direct)
            check(S, f"a {fmt} buffer keeps 4*perlin (output == perlin)", (diff <= 3.0) and (max(reds) > 128),
                  f"mean_abs_diff={diff:.2f} max={max(reds)}")

    chain(0, 2048.0, 1, 2048.0)  # A+2048 then A-2048
    for fmt in ["float16", "float32"]:
        set_param(buf, {"format": fmt})
        reds, _, _, _, _ = reds_of(down, f"offset_{fmt}")
        if fmt == "float16":
            check(S, "a 16-bit float buffer loses perlin+2048 to the half float step", max(reds) <= 2, f"max={max(reds)}")
        else:
            diff = mean_abs_diff(reds, direct)
            check(S, "a 32-bit float buffer keeps perlin+2048", diff <= 3.0, f"mean_abs_diff={diff:.2f}")

    # Undo / redo of a buffer option, as of any node parameter.
    undo()
    check(S, "undo restores the previous format", params_of(buf).get("format") == "float16", f"params={params_of(buf)}")
    redo()
    check(S, "redo applies the format again", params_of(buf).get("format") == "float32", f"params={params_of(buf)}")

    # Filter: a 128 buffer exported at 256 - nearest repeats each texel in a pixel pair.
    chain(2, 1.0, 2, 1.0)
    set_param(buf, {"size": 128})
    def pair_equal_fraction(name):
        _, w, h, ch, data = reds_of(down, name, size=256)
        pairs = [(data[(y * w + 2 * k) * ch], data[(y * w + 2 * k + 1) * ch]) for y in range(h) for k in range(w // 2)]
        return sum(1 for a, b in pairs if a == b) / len(pairs)
    linear_equal = pair_equal_fraction("filter_linear")
    set_param(buf, {"filter": "nearest"})
    nearest_equal = pair_equal_fraction("filter_nearest")
    check(S, "nearest filtering repeats each texel in a 2x magnification",
          (nearest_equal >= 0.98) and (linear_equal < 0.8), f"nearest={nearest_equal:.3f} linear={linear_equal:.3f}")

    # Mipmap: a 512 buffer of fine noise exported at 32 aliases without mip levels.
    set_param(buf, {"size": 512, "filter": "linear"})
    set_param(perlin, {"scale_x": 96.0, "scale_y": 96.0, "iterations": 3.0})
    _, w, h, ch, data = reds_of(down, "mipmap_off")
    without_mips = local_row_variation(w, h, ch, data)
    set_param(buf, {"mipmap": True})
    _, w, h, ch, data = reds_of(down, "mipmap_on")
    with_mips = local_row_variation(w, h, ch, data)
    check(S, "mipmaps lower the aliasing of a 16x minification", with_mips < (without_mips * 0.6),
          f"with={with_mips} without={without_mips}")

    # Save, drop the format key (a buffer saved before it existed), load: 8-bit.
    scene_name = _get_scene_name()
    saved_path = TMP_DIR / "buffer_format_saved.glb"
    wait_for_save(call, mutate("save_scene", {"scene_name": scene_name, "path": str(saved_path)}))
    document = read_glb_json(saved_path)
    saved = saved_buffer_parameters(document, graph_name)
    check(S, "the scene file stores the buffer options",
          (len(saved) == 1) and (saved[0].get("format") == "float32") and (saved[0].get("filter") == "linear") and (saved[0].get("mipmap") is True),
          f"saved={saved}")
    for params in saved:
        params.pop("format", None)
    legacy_path = TMP_DIR / "buffer_format_legacy.glb"
    legacy_path.write_bytes(saved_path.read_bytes())
    write_glb_json(legacy_path, document)
    mutate("load_scene", {"path": str(legacy_path)})
    check(S, "the scene without the format key loads", wait_for_scene("buffer_format_legacy"))
    resaved_path = TMP_DIR / "buffer_format_resaved.glb"
    wait_for_save(call, mutate("save_scene", {"scene_name": "buffer_format_legacy", "path": str(resaved_path)}))
    resaved = saved_buffer_parameters(read_glb_json(resaved_path), graph_name)
    check(S, "a saved buffer without the format key reads as 8-bit",
          (len(resaved) == 1) and (resaved[0].get("format") == "unorm8") and (resaved[0].get("mipmap") is True),
          f"resaved={resaved}")
    check(S, "the loaded scene closes", close_scene_and_wait("buffer_format_legacy"))


def section_blur():
    """Buffer-dependent filter: the library group gaussian_blur multiply-samples
    its input. Fed through a buffer it becomes cheap texture taps. Proven by the
    blurred noise having markedly less local (neighbor) variation than the
    unblurred noise at the same resolution."""
    S = "blur"
    TMP_DIR.mkdir(parents=True, exist_ok=True)
    fresh_graph()

    # perlin -> buffer -> gaussian_blur (a library group) ; also export the raw perlin for comparison.
    perlin = add_node("perlin")["id"]
    buf    = add_node("buffer")["id"]
    blur   = add_node("gaussian_blur")["id"]
    set_param(perlin, {"scale_x": 8.0, "scale_y": 8.0, "iterations": 4.0})
    set_param(blur,   {"param0": 7, "param1": 4.8})
    check(S, "perlin -> buffer connects", connect(perlin, 0, buf, 0))     # f -> f input
    check(S, "buffer -> blur connects",   connect(buf, 2, blur, 0))       # rgba output -> group rgba input
    get_graph()

    size = 64
    blur_png  = TMP_DIR / "blur_blurred.png"
    noise_png = TMP_DIR / "blur_noise.png"
    result = export_png(blur, blur_png, size=size)
    check(S, "blur export returns dims", isinstance(result, dict) and result.get("width") == size, f"result={result}")
    export_png(perlin, noise_png, size=size)

    wb, hb, chb, bbuf = decode_png(blur_png)
    wn, hn, chn, nbuf = decode_png(noise_png)
    blurred_var = local_row_variation(wb, hb, chb, bbuf)
    noise_var   = local_row_variation(wn, hn, chn, nbuf)
    check(S, "blurred result varies less locally than the unblurred noise",
          blurred_var < (noise_var * 0.6),
          f"blurred_var={blurred_var} noise_var={noise_var}")
    # The blur output is not a flat constant (it still contains the low frequencies).
    reds = [bbuf[(i * chb)] for i in range(wb * hb)]
    check(S, "blurred result is not flat", (max(reds) - min(reds)) > 4, f"min={min(reds)} max={max(reds)}")


def section_reseed():
    """Reseed: changing a seeded generator's seed uniform changes its output
    pattern (the mechanism behind the per-node Reseed button and 'Reseed all')."""
    S = "reseed"
    TMP_DIR.mkdir(parents=True, exist_ok=True)
    fresh_graph()

    perlin = add_node("perlin")["id"]
    set_param(perlin, {"scale_x": 6.0, "scale_y": 6.0, "seed": 0.0})
    a_png = TMP_DIR / "reseed_a.png"
    export_png(perlin, a_png, size=48)
    set_param(perlin, {"seed": 137.5})
    b_png = TMP_DIR / "reseed_b.png"
    export_png(perlin, b_png, size=48)

    wa, ha, cha, abuf = decode_png(a_png)
    wb, hb, chb, bbuf = decode_png(b_png)
    changed = sum(1 for i in range(wa * ha) if abs(abuf[i * cha] - bbuf[i * chb]) > 8)
    check(S, "reseed changes the seeded generator's output pixels", changed > (wa * ha) // 10,
          f"changed={changed} of {wa * ha}")


def section_material_output():
    """PBR Material Output node (Phase 6): bake connected channels to textures,
    pack occlusion/roughness/metallic into one glTF ORM texture, assemble an
    erhe material, and export channels to PNG. Verifies the material actually
    references the baked textures (get_material_details) and that the ORM packing
    matches how standard.frag samples (R=occlusion, G=roughness, B=metallic)."""
    S = "material-output"
    TMP_DIR.mkdir(parents=True, exist_ok=True)

    scenes = call("list_scenes")
    scene_name = ""
    if isinstance(scenes, dict) and scenes.get("scenes"):
        scene_name = scenes["scenes"][0].get("name", "")
    elif isinstance(scenes, list) and scenes:
        scene_name = scenes[0].get("name", "")

    mats = call("get_scene_materials", {"scene_name": scene_name})
    mat_names = []
    if isinstance(mats, dict):
        mat_names = [m.get("name", "") for m in mats.get("materials", [])]
    elif isinstance(mats, list):
        mat_names = [m.get("name", "") for m in mats if isinstance(m, dict)]
    check(S, "scene has at least one material to assign", len(mat_names) > 0, f"mats={mat_names}")
    target_material = mat_names[0] if mat_names else ""

    # --- Assembly + assignment: perlin->colorize->albedo, shape->roughness,
    #     bricks->metallic, voronoi->occlusion, perlin->normal_map->normal.
    fresh_graph()
    mat = add_node("material_output")["id"]
    perlin = add_node("perlin")["id"]
    colorize = add_node("colorize")["id"]
    set_param(colorize, {"gradient": {"interpolation": 1, "stops": [
        {"pos": 0.0, "color": [0.1, 0.1, 0.4, 1.0]},
        {"pos": 1.0, "color": [0.9, 0.5, 0.1, 1.0]}]}})
    connect(perlin, 0, colorize, 0)
    connect(colorize, 0, mat, 0)          # albedo rgba pin (slot 0)
    shape = add_node("shape")["id"]
    connect(shape, 0, mat, 4)             # roughness f pin (slot 4)
    bricks = add_node("bricks")["id"]
    connect(bricks, 0, mat, 2)            # metallic f pin (slot 2)
    voronoi = add_node("voronoi")["id"]
    connect(voronoi, 0, mat, 8)           # occlusion f pin (slot 8)
    perlin2 = add_node("perlin")["id"]
    nmap = add_node("normal_map")["id"]
    connect(perlin2, 0, nmap, 0)
    connect(nmap, 0, mat, 6)              # normal rgb pin (slot 6)

    set_param(mat, {"name": "Smoke PBR Mat", "size": 256, "assign": True, "material": target_material})
    p = params_of(mat)
    check(S, "material-output params round-trip",
          p.get("name") == "Smoke PBR Mat" and p.get("size") == 256 and p.get("assign") is True and p.get("material") == target_material,
          f"params={p}")

    mip = params_of(mat).get("mip_filter", {})
    check(S, "mip_filter defaults: lanczos color and normal, box data",
          [mip.get(c, {}).get("filter") for c in ("color", "normal", "data")] == ["lanczos", "lanczos", "box"], f"mip_filter={mip}")
    set_param(mat, {"mip_filter": {"color": {"filter": "kaiser", "lobes": 2.5, "kaiser_alpha": 5.25}, "data": {"filter": "mitchell"}}})
    mip = params_of(mat).get("mip_filter", {})
    check(S, "mip_filter set reads back",
          mip.get("color") == {"filter": "kaiser", "lobes": 2.5, "kaiser_alpha": 5.25} and mip.get("data", {}).get("filter") == "mitchell"
          and mip.get("normal", {}).get("filter") == "lanczos", f"mip_filter={mip}")
    set_param(mat, {"mip_filter": {"normal": {"filter": "lanczos", "lobes": 9.0, "kaiser_alpha": 0.5}}})
    mip = params_of(mat).get("mip_filter", {})
    check(S, "mip_filter out-of-range values are clamped, absent keys kept",
          mip.get("normal", {}).get("lobes") == 4.0 and mip.get("normal", {}).get("kaiser_alpha") == 2.0 and mip.get("color", {}).get("filter") == "kaiser",
          f"mip_filter={mip}")

    check(S, "normal_variance_roughness defaults to 1", params_of(mat).get("normal_variance_roughness") == 1.0, str(params_of(mat)))
    set_param(mat, {"normal_variance_roughness": 0.333})
    check(S, "normal_variance_roughness is rounded to 0.01", approx(params_of(mat).get("normal_variance_roughness"), 0.33, 1e-5), str(params_of(mat)))
    set_param(mat, {"normal_variance_roughness": 9.0})
    check(S, "normal_variance_roughness is clamped to 2", params_of(mat).get("normal_variance_roughness") == 2.0, str(params_of(mat)))
    undo()
    check(S, "its undo brings the former value back", approx(params_of(mat).get("normal_variance_roughness"), 0.33, 1e-5), str(params_of(mat)))

    # render_products bakes + assigns on a frame tick once every channel's program is built
    # (compiles run off the main thread; get_async_status counts them as texture_programs).
    def texture_slots():
        d = call("get_material_details", {"scene_name": scene_name, "material_name": target_material})
        return d.get("texture_samplers", {}) if isinstance(d, dict) else {}
    deadline = time.time() + 20
    ts = {}
    while time.time() < deadline:
        compiling = call("get_async_status").get("texture_programs", 0)
        ts = texture_slots()  # after the status: a program taken in between has rendered by now
        if (ts.get("base_color", {}).get("texture_id") is not None) and (compiling == 0):
            break
        wait_frames(30)

    def has_tex(name):
        return ts.get(name, {}).get("texture_id") is not None
    check(S, "albedo baked into base_color slot", has_tex("base_color"), f"base_color={ts.get('base_color')}")
    check(S, "normal baked into normal slot", has_tex("normal"), f"normal={ts.get('normal')}")
    check(S, "ORM baked into metallic_roughness slot", has_tex("metallic_roughness"), f"mr={ts.get('metallic_roughness')}")
    check(S, "occlusion baked into occlusion slot", has_tex("occlusion"), f"occ={ts.get('occlusion')}")
    check(S, "emissive slot stays empty (unconnected)", not has_tex("emissive"), f"emis={ts.get('emissive')}")
    check(S, "occlusion + metallic_roughness share the packed ORM texture",
          ts.get("metallic_roughness", {}).get("texture_id") == ts.get("occlusion", {}).get("texture_id"),
          f"mr={ts.get('metallic_roughness', {}).get('texture_id')} occ={ts.get('occlusion', {}).get('texture_id')}")

    md = call("get_material_details", {"scene_name": scene_name, "material_name": target_material})
    check(S, "metallic scalar driven to 1.0 (texture .b drives)", approx(md.get("metallic"), 1.0), f"metallic={md.get('metallic')}")
    check(S, "roughness scalar driven to 1.0 (texture .g drives)", approx_list(md.get("roughness"), [1.0, 1.0]), f"roughness={md.get('roughness')}")

    textures = call("get_scene_textures", {"scene_name": scene_name})
    tex_names = [t.get("name", "") for t in textures.get("textures", [])] if isinstance(textures, dict) else []
    for suffix in ("Albedo", "Normal", "ORM"):
        check(S, f"content library registers 'Smoke PBR Mat {suffix}'", f"Smoke PBR Mat {suffix}" in tex_names, f"names={tex_names}")

    # --- Channel PNG export.
    export = call("texture_graph_export_material", {"node_id": mat, "dir": str(TMP_DIR / "material"), "width": 16, "height": 16})
    files = export.get("files", []) if isinstance(export, dict) else []
    have = " ".join(files)
    check(S, "export writes albedo + normal + metallic_roughness + occlusion PNGs",
          all(s in have for s in ("_albedo.png", "_normal.png", "_metallic_roughness.png", "_occlusion.png")),
          f"files={files}")
    check(S, "export skips the unconnected emissive channel", "_emissive.png" not in have, f"files={files}")

    # --- ORM packing pixel check: deterministic gray sources -> R=occ,G=rough,B=metal.
    fresh_graph()
    mat2 = add_node("material_output")["id"]

    def gray_uniform(v):
        node_id = add_node("uniform")["id"]
        set_param(node_id, {"color": [v, v, v, 1.0]})
        return node_id
    connect(gray_uniform(0.25), 0, mat2, 9)  # occlusion rgba pin -> luminance 0.25
    connect(gray_uniform(0.50), 0, mat2, 5)  # roughness rgba pin -> luminance 0.50
    connect(gray_uniform(0.75), 0, mat2, 3)  # metallic  rgba pin -> luminance 0.75
    set_param(mat2, {"name": "ORM Pack", "size": 16, "assign": False})
    export2 = call("texture_graph_export_material", {"node_id": mat2, "dir": str(TMP_DIR / "orm"), "width": 16, "height": 16})
    files2 = export2.get("files", []) if isinstance(export2, dict) else []
    orm_png = next((f for f in files2 if f.endswith("_metallic_roughness.png")), None)
    check(S, "ORM export produced a metallic_roughness PNG", orm_png is not None, f"files={files2}")
    if orm_png:
        w, h, ch, buf = decode_png(pathlib.Path(orm_png))
        cx = pixel(w, ch, buf, w // 2, h // 2)
        expected = [round(0.25 * 255), round(0.5 * 255), round(0.75 * 255)]
        match = all(abs(cx[i] - expected[i]) <= 4 for i in range(3))
        check(S, "ORM packing R=occlusion G=roughness B=metallic", match, f"pixel={cx} expected~{expected}")

    # --- Buffers behind channels and the normal encoding: a flat height through the normal_map
    #     group (its inner buffer on) exports the flat tangent-space normal (128, 128, 255); the
    #     base color samples a buffer node.
    fresh_graph()
    mat3 = add_node("material_output")["id"]
    flat = add_node("uniform_greyscale")["id"]
    set_param(flat, {"color": 0.5})
    nmap3 = add_node("normal_map")["id"]
    connect(flat, 0, nmap3, 0)
    connect(nmap3, 0, mat3, 6)            # normal rgb pin
    base = add_node("uniform")["id"]
    set_param(base, {"color": [0.2, 0.6, 0.4, 1.0]})
    buf = add_node("buffer")["id"]
    connect(base, 0, buf, 2)              # buffer rgba input
    connect(buf, 2, mat3, 0)              # buffer rgba output -> albedo rgba pin
    set_param(mat3, {"name": "Buffer Mat", "size": 256, "assign": False})
    export3 = None
    last_error = None
    try:
        export3 = call("texture_graph_export_material", {"node_id": mat3, "dir": str(TMP_DIR / "buffered"), "width": 16, "height": 16})
    except RuntimeError as error:
        last_error = error
    files3 = export3.get("files", []) if isinstance(export3, dict) else []
    check(S, "export of channels with buffers behind them succeeds", bool(files3), f"error={last_error}")
    normal_png = next((f for f in files3 if f.endswith("_normal.png")), None)
    albedo_png = next((f for f in files3 if f.endswith("_albedo.png")), None)
    if normal_png:
        w, h, ch, buf_px = decode_png(pathlib.Path(normal_png))
        cx = pixel(w, ch, buf_px, w // 2, h // 2)
        check(S, "flat height -> normal_map -> material normal is (128, 128, 255)",
              all(abs(cx[i] - [128, 128, 255][i]) <= 1 for i in range(3)), f"pixel={cx}")
    if albedo_png:
        w, h, ch, buf_px = decode_png(pathlib.Path(albedo_png))
        cx = pixel(w, ch, buf_px, w // 2, h // 2)
        expected = [round(0.2 * 255), round(0.6 * 255), round(0.4 * 255)]
        check(S, "albedo sampled through a buffer", all(abs(cx[i] - expected[i]) <= 3 for i in range(3)),
              f"pixel={cx} expected~{expected}")

    fresh_graph()
    check(S, "editor alive after material output section", len(get_graph()["nodes"]) == 0)


def section_graph_texture_asset():
    """Graph Texture as a content-library asset: create + select, edit the
    selected asset, bind a material slot to it, and round-trip both the asset and
    the binding through save_scene / load_scene (ERHE_node_graphs extension)."""
    S = "graph-texture-asset"

    scenes = call("list_scenes")["scenes"]
    if not scenes:
        check(S, "a scene exists", False)
        return
    scene_name = scenes[0]["name"]

    created = mutate("create_graph_texture", {"name": "Smoke Asset", "scene_name": scene_name})
    check(S, "create_graph_texture created + returned id", bool(created) and created.get("created") and created.get("id"),
          detail=str(created))

    # Issue #252: create_graph_texture points the Texture Graph window at the
    # new asset (its target), no longer via the global selection.
    graph = get_graph()
    check(S, "new Graph Texture is the window target", graph.get("graph_texture_name") == "Smoke Asset",
          detail=str(graph.get("graph_texture_name")))

    listed = call("get_graph_textures", {"scene_name": scene_name})["graph_textures"]
    check(S, "get_graph_textures lists the asset", any(g["name"] == "Smoke Asset" for g in listed), detail=str(listed))

    # Edit the SELECTED asset: nodes must land in it, not a global graph.
    uniform = add_node("uniform")
    set_param(uniform["id"], {"color": [0.2, 0.6, 0.9, 1.0]})
    output = add_node("output")
    connect(uniform["id"], 0, output["id"], 2)

    graph = get_graph()
    check(S, "get_texture_graph targets the selected asset", graph.get("graph_texture_name") == "Smoke Asset",
          detail=str(graph.get("graph_texture_name")))
    check(S, "nodes land in the selected asset", len(graph["nodes"]) == 2, detail=str(len(graph["nodes"])))

    def smoke_asset():
        listed = call("get_graph_textures", {"scene_name": scene_name})["graph_textures"]
        return next((g for g in listed if g["name"] == "Smoke Asset"), {})

    # The bake waits for its program, which a worker builds.
    def baked():
        asset = smoke_asset()
        return asset.get("has_output") is True, asset

    _done, asset = wait_until(baked)
    check(S, "asset bakes an output after connect", bool(asset) and asset.get("has_output") is True, detail=str(asset))

    # Bind a material's base_color to the asset (the material -> graph back-ref).
    # The material must be one a mesh actually uses: glTF scene save exports
    # only mesh-referenced materials and drops graph bindings of unexported
    # materials (with a warning), so binding an unused library material would
    # not round-trip. Find a used material via a mesh node's details.
    material_name = ""
    nodes = call("get_scene_nodes", {"scene_name": scene_name}).get("nodes", [])
    for node in nodes:
        if node.get("type") != "Mesh":
            continue
        node_details = call("get_node_details", {"scene_name": scene_name, "node_name": node["name"]})
        mesh = node_details.get("mesh") or {}
        for name in mesh.get("materials", []):
            if name and name != "(none)":
                material_name = name
                break
        if material_name:
            break
    check(S, "a mesh-used material exists to bind", bool(material_name), detail=material_name)
    if not material_name:
        return
    bound = mutate("set_material_texture_source",
                   {"material_name": material_name, "slot": "base_color", "graph_texture": "Smoke Asset", "scene_name": scene_name})
    check(S, "set_material_texture_source bound", bool(bound) and bound.get("bound"), detail=str(bound))

    details = call("get_material_details", {"scene_name": scene_name, "material_name": material_name})
    src_name = details.get("texture_samplers", {}).get("base_color", {}).get("graph_texture_name")
    check(S, "material base_color reports the graph source", src_name == "Smoke Asset", detail=str(src_name))

    # Persist and inspect the saved scene file (the graph assets and material
    # bindings ride in the root-level ERHE_node_graphs extension), then reload.
    TMP_DIR.mkdir(parents=True, exist_ok=True)
    scene_path = TMP_DIR / "asset_roundtrip.glb"
    wait_for_save(call, mutate("save_scene", {"scene_name": scene_name, "path": str(scene_path)}))
    check(S, "save wrote the scene file", scene_path.is_file(), detail=str(scene_path))
    if scene_path.is_file():
        scene_doc = read_glb_json(scene_path)
        node_graphs = scene_doc.get("extensions", {}).get("ERHE_node_graphs", {})
        gts = node_graphs.get("graph_textures", [])
        saved_asset = next((g for g in gts if g.get("name") == "Smoke Asset"), None)
        check(S, "scene file persists the Graph Texture asset", bool(saved_asset) and bool(saved_asset.get("graph")),
              detail=str(saved_asset)[:120])
        # material_bindings reference the material by its glTF material index.
        gltf_materials = scene_doc.get("materials", [])
        def bound_material_name(binding):
            index = binding.get("material", -1)
            return gltf_materials[index].get("name") if 0 <= index < len(gltf_materials) else None
        bindings = node_graphs.get("material_bindings", [])
        saved_binding = next((b for b in bindings if bound_material_name(b) == material_name
                              and b.get("slot") == "base_color" and b.get("graph_texture") == "Smoke Asset"), None)
        check(S, "scene file persists the material -> graph binding", bool(saved_binding), detail=str(bindings)[:160])

    before = len([g for g in call("get_graph_textures")["graph_textures"] if g["name"] == "Smoke Asset"])
    queued = mutate("load_scene", {"path": str(scene_path)})
    check(S, "load_scene queued the load", bool(queued) and queued.get("queued"), detail=str(queued))
    check(S, "loaded scene appears in list_scenes", wait_for_scene("asset_roundtrip"))
    def reloaded():
        listed = [g for g in call("get_graph_textures")["graph_textures"] if g["name"] == "Smoke Asset"]
        return len(listed) >= 1 and all(g.get("has_output") for g in listed), listed

    baked, after = wait_until(reloaded)
    check(S, "reloaded scene reconstructs the asset", len(after) >= before + 1, detail=f"{before}->{len(after)}")
    check(S, "reloaded asset bakes an output", baked, detail=str(after))
    check(S, "loaded scene closes", close_scene_and_wait("asset_roundtrip"))


def section_usd_output_pin_names():
    """A link from the second or third output of a node that repeats a pin name
    (weave: f, f, f) survives a USD save / load: the file names the source pin
    by its index (outputs:f_2), and the reload lands the link on that output."""
    global _scene_name_cache
    S = "usd-pin-names"
    # A USD save needs a USD-backed scene: open a small usda and put the graph in it.
    source = pathlib.Path(REPO_ROOT) / "src" / "erhe" / "usd" / "test" / "data" / "cube.usda"
    try:
        probe = json.dumps(call_once("describe_usd_file", {"path": str(source)}))
    except RuntimeError as error:
        probe = str(error)
    if "USD support not built" in probe:
        print(f"[SKIP] {S}: the editor is built without USD (ERHE_USD_LIBRARY=none)", flush=True)
        return
    mutate("load_scene", {"path": str(source)})
    scene_name = source.stem
    if not wait_for_scene(scene_name):
        check(S, "cube.usda opens", False, str(source))
        return
    previous_scene = _scene_name_cache
    _scene_name_cache = scene_name
    fresh_graph()
    weave = add_node("weave")["id"]
    colorize = add_node("colorize")["id"]
    output = add_node("output")["id"]
    connect(weave, 2, colorize, 0)
    connect(colorize, 0, output, 2)
    TMP_DIR.mkdir(parents=True, exist_ok=True)
    first = TMP_DIR / "usd_pin_names.usda"
    wait_for_save(call, mutate("save_scene", {"scene_name": scene_name, "path": str(first)}))
    check(S, "save wrote the usda", first.is_file(), str(first))
    if not first.is_file():
        _scene_name_cache = previous_scene
        return
    text = first.read_text(encoding="utf-8")
    check(S, "the weave outputs are written by index", all(f"outputs:f_{i}" in text for i in (0, 1, 2)), "no outputs:f_<i>")
    check(S, "the link names output 2", ".outputs:f_2>" in text, "no .outputs:f_2> connection")
    mutate("load_scene", {"path": str(first)})
    check(S, "the usda loads", wait_for_scene(first.stem))
    second = TMP_DIR / "usd_pin_names_2.usda"
    wait_for_save(call, mutate("save_scene", {"scene_name": first.stem, "path": str(second)}))
    again = second.read_text(encoding="utf-8") if second.is_file() else ""
    check(S, "the reloaded link is still on output 2",
          (text.count(".outputs:f_2>") == 1) and (again.count(".outputs:f_2>") == 1) and (again.count(".outputs:f_0>") == 0),
          "resaved file lost the f_2 connection")
    _scene_name_cache = previous_scene
    check(S, "the scenes close", close_scene_and_wait(first.stem) and close_scene_and_wait(scene_name))


def write_group_asset(path, inputs, outputs):
    """A path group asset: group inputs -> buffer -> invert -> group outputs (all rgba unless typed)."""
    nodes = []
    links = []
    for order, (name, type_name) in enumerate(inputs):
        nodes.append({"type": "group_input", "parameters": {"name": name, "type": type_name, "order": order}})
    buffer_index = len(nodes)
    nodes.append({"type": "buffer", "parameters": {"size": 128, "format": "unorm8", "filter": "linear", "mipmap": False, "pause": False}})
    invert_index = len(nodes)
    nodes.append({"type": "invert", "parameters": {}})
    if inputs:
        links.append({"source_node": 0, "source_slot": 0, "sink_node": buffer_index, "sink_slot": 2})
    links.append({"source_node": buffer_index, "source_slot": 2, "sink_node": invert_index, "sink_slot": 0})
    for order, (name, type_name) in enumerate(outputs):
        links.append({"source_node": invert_index, "source_slot": 0, "sink_node": len(nodes), "sink_slot": 0})
        nodes.append({"type": "group_output", "parameters": {"name": name, "type": type_name, "order": order}})
    pathlib.Path(path).write_text(json.dumps({"version": 1, "nodes": nodes, "links": links}, indent=1), encoding="utf-8")


def saved_graph(document, graph_name):
    graphs = document.get("extensions", {}).get("ERHE_node_graphs", {}).get("graph_textures", [])
    return next((g.get("graph", {}) for g in graphs if g.get("name") == graph_name), {})


def group_entry(node_id):
    node = node_by_id(get_graph(), node_id)
    return (node or {}).get("group", {})


def reload_group_asset(path):
    """Open the asset file and save it to the same path: every group node using it loads it again."""
    mutate("texture_graph_group_asset", {"action": "open", "path": str(path)})
    mutate("texture_graph_group_asset", {"action": "save", "path": str(path)})
    mutate("texture_graph_group_asset", {"action": "close"})


def log_count(text):
    return LOG_PATH.read_text(encoding="utf-8", errors="replace").count(text) if LOG_PATH.is_file() else 0


def section_group_robustness():
    """Groups whose asset changes under a saved graph or an undo record (K3a):
    a scene whose group asset lost a pin, and one with an unknown library type,
    load with the saved pins and links and save back unchanged; undo of a
    disconnect refuses a pin that a reload retyped; a reload composes the same
    shaders (no new program); removing a buffer and a group releases their
    targets and undo renders them again; a group parameter or configuration
    that names a node's 'arity' is refused."""
    global _scene_name_cache
    S = "group-robustness"
    TMP_DIR.mkdir(parents=True, exist_ok=True)
    asset = TMP_DIR / "robust_group.json"
    scene_name = _get_scene_name()

    # Saved interface vs a changed asset, and a missing library type.
    write_group_asset(asset, [("in", "rgba")], [("out", "rgba")])
    fresh_graph()
    graph_name = get_graph().get("graph_texture_name")
    uni   = add_node("uniform")["id"]
    group = add_node("group")["id"]
    rer   = add_node("reroute")["id"]
    set_param(group, {"path": str(asset)})
    check(S, "the group loads its asset", group_entry(group).get("state") == "loaded", str(group_entry(group)))
    check(S, "uniform -> group connects", connect(uni, 0, group, 0))
    check(S, "group -> reroute connects", connect(group, 0, rer, 0))
    first = TMP_DIR / "robust_first.glb"
    wait_for_save(call, mutate("save_scene", {"scene_name": scene_name, "path": str(first)}))
    document = read_glb_json(first)
    graphs = document["extensions"]["ERHE_node_graphs"]["graph_textures"]
    saved = next(g for g in graphs if g.get("name") == graph_name)
    missing = {"type": "no_such_library_group", "parameters": {"interface": {"inputs": [{"name": "input", "type": "rgba"}], "outputs": [{"name": "port0", "type": "f"}]}, "amount": 0.25}, "x": 0.0, "y": 0.0}
    saved["graph"]["nodes"].append(missing)
    missing_index = len(saved["graph"]["nodes"]) - 1
    saved["graph"]["links"].append({"source_node": 0, "source_slot": 0, "sink_node": missing_index, "sink_slot": 0})
    write_glb_json(first, document)
    original = json.loads(json.dumps(saved["graph"]))

    write_group_asset(asset, [], [("result", "f")])  # the asset loses its input and retypes its output
    mutate("load_scene", {"path": str(first)})
    check(S, "the scene with a changed group asset loads", wait_for_scene(first.stem))
    _scene_name_cache = first.stem
    mutate("set_texture_graph_target", {"graph_texture": graph_name, "scene_name": first.stem})
    loaded = get_graph()
    groups = [n for n in loaded.get("nodes", []) if n.get("group")]
    check(S, "the graph keeps every node", len(loaded.get("nodes", [])) == len(original["nodes"]), f"{len(loaded.get('nodes', []))} vs {len(original['nodes'])}")
    check(S, "the graph keeps every link", len(loaded.get("links", [])) == len(original["links"]), f"{len(loaded.get('links', []))} vs {len(original['links'])}")
    check(S, "both groups are failed with a reason",
          (len(groups) == 2) and all((g["group"].get("state") == "failed") and g["group"].get("error") for g in groups), str([g.get("group") for g in groups]))
    second = TMP_DIR / "robust_second.glb"
    wait_for_save(call, mutate("save_scene", {"scene_name": first.stem, "path": str(second)}))
    resaved = saved_graph(read_glb_json(second), graph_name)
    check(S, "the graph saves back unchanged", resaved.get("nodes") == original["nodes"] and resaved.get("links") == original["links"],
          f"nodes {resaved.get('nodes')} vs {original['nodes']}")
    _scene_name_cache = scene_name
    check(S, "the loaded scene closes", close_scene_and_wait(first.stem))

    # A group parameter cannot target a node's arity: a set would rebuild the pins of a linked node.
    for kind, parameter in (
        ("target", {"name": "layers", "label": "Layers", "targets": [{"node": 1, "parameter": "arity"}]}),
        ("configuration", {"name": "layers", "label": "Layers", "default": 0,
                           "configurations": [{"label": "three", "values": [{"node": 1, "parameter": "arity", "value": 3}]}]}),
    ):
        arity_asset = TMP_DIR / f"arity_{kind}_group.json"
        nodes = [
            {"type": "uniform", "parameters": {"color": [0.2, 0.4, 0.6, 1.0]}},
            {"type": "blend", "parameters": {"arity": 2}},
            {"type": "group_output", "parameters": {"name": "out", "type": "rgba", "order": 0}},
        ]
        links = [
            {"source_node": 0, "source_slot": 0, "sink_node": 1, "sink_slot": 0},
            {"source_node": 1, "source_slot": 0, "sink_node": 2, "sink_slot": 0},
        ]
        arity_asset.write_text(json.dumps({"version": 1, "nodes": nodes, "links": links, "parameters": [parameter]}, indent=1), encoding="utf-8")
        fresh_graph()
        group = add_node("group")["id"]
        error = call_expect_error("texture_graph_set_parameter", {"node_id": group, "parameters": {"path": str(arity_asset)}})
        entry = group_entry(group)
        refused = ("'arity'" in (error or "")) or ((entry.get("state") == "failed") and ("'arity'" in entry.get("error", "")))
        check(S, f"a group asset whose {kind} names 'arity' is refused", refused, f"error={error} entry={entry}")

    # Undo of a disconnect after a reload retyped the pin.
    write_group_asset(asset, [("in", "rgba")], [("out", "rgba")])
    fresh_graph()
    graph_name = get_graph().get("graph_texture_name")
    uni   = add_node("uniform")["id"]
    group = add_node("group")["id"]
    set_param(group, {"path": str(asset)})
    connect(uni, 0, group, 0)
    disconnect(uni, 0, group, 0)
    write_group_asset(asset, [("in", "f")], [("out", "rgba")])
    reload_group_asset(asset)
    mutate("set_texture_graph_target", {"graph_texture": graph_name, "scene_name": scene_name})
    pins = node_by_id(get_graph(), group)["inputs"]
    check(S, "the reload retyped the group input", value_types(pins) == ["f"], str(pins))
    undo()
    links = get_graph().get("links", [])
    check(S, "undo does not connect the retyped pin", not links, str(links))

    # A reload composes the same shaders: no new program.
    write_group_asset(asset, [("in", "rgba")], [("out", "rgba")])
    fresh_graph()
    graph_name = get_graph().get("graph_texture_name")
    uni   = add_node("uniform")["id"]
    group = add_node("group")["id"]
    set_param(group, {"path": str(asset)})
    connect(uni, 0, group, 0)
    export_png(group, TMP_DIR / "robust_reload_a.png", size=16)
    before = log_count("'texture_graph_fragment'")
    reload_group_asset(asset)
    mutate("set_texture_graph_target", {"graph_texture": graph_name, "scene_name": scene_name})
    export_png(group, TMP_DIR / "robust_reload_b.png", size=16)
    wait_frames(3)
    after = log_count("'texture_graph_fragment'")
    check(S, "a reload creates no shader program", after == before, f"{after - before} new program log lines")

    # Removing a buffer and a group releases their targets; undo renders them again.
    released = "released its target"
    count = log_count(released)
    buf = add_node("buffer")["id"]
    connect(uni, 0, buf, 2)
    export_png(buf, TMP_DIR / "robust_buffer.png", size=16)
    wait_frames(3)
    mutate("texture_graph_remove_node", {"node_id": buf})
    mutate("texture_graph_remove_node", {"node_id": group})
    check(S, "removing a buffer and a group releases both targets", log_count(released) >= count + 2, f"{log_count(released) - count} released")
    undo(2)
    wait_frames(3)
    node = node_by_id(get_graph(), buf)
    check(S, "undo renders the buffer again", bool(node) and bool(node.get("sampled_texture")), str(node)[:200])
    result = export_png(group, TMP_DIR / "robust_group_undo.png", size=16)
    check(S, "undo renders the group's inner buffer again", isinstance(result, dict) and result.get("width") == 16, str(result))


def section_lattice_bounds():
    """A lattice is 1 - 8 points per axis (K4a): a larger size is refused and nothing changes."""
    S = "lattice-bounds"
    fresh_graph()
    distort = add_node("distort")["id"]
    before = (params_of(distort) or {}).get("lattice")
    def grid(nx, ny):
        return {"size": [nx, ny], "points": [{"x": x / nx, "y": y / ny} for y in range(ny + 1) for x in range(nx + 1)]}
    for nx, ny in ((9, 1), (1, 9), (65536, 65536), (0, 2)):
        value = grid(nx, ny) if 0 < (nx * ny) <= 100 else {"size": [nx, ny], "points": []}
        error = call_expect_error("texture_graph_set_parameter", {"node_id": distort, "parameters": {"lattice": value}})
        check(S, f"a {nx} x {ny} lattice is refused", (error is not None) and ("'size'" in error), str(error))
    check(S, "a refused lattice leaves the parameter", (params_of(distort) or {}).get("lattice") == before)
    set_param(distort, {"lattice": grid(8, 8)})
    after = (params_of(distort) or {}).get("lattice") or {}
    check(S, "an 8 x 8 lattice is taken", after.get("size") == [8, 8], str(after.get("size")))


def wait_programs_idle(timeout_s=600.0):
    """Frames until no compile job is pending and no iteration run continues
    (get_async_status texture_programs, texture_iteration_runs)."""
    deadline = time.monotonic() + timeout_s
    while time.monotonic() < deadline:
        status = call("get_async_status")
        if (status.get("texture_programs", 0) == 0) and (status.get("texture_iteration_runs", 0) == 0):
            return True
        wait_frames(1)
    return False


def settle(frames=4):
    """Frames for renders that a render requested, then for the compiles they started."""
    for _ in range(3):
        wait_frames(frames)
        wait_programs_idle()
    wait_frames(frames)


def center_rgb(node_id, name, output_slot=0):
    path = TMP_DIR / name
    export_png(node_id, path, size=8, output_slot=output_slot)
    w, h, ch, buf = decode_png(path)
    return pixel(w, ch, buf, w // 2, h // 2)[:3]


def rgb_near(actual, expected_unit, tol=3):
    expected = [round(c * 255) for c in expected_unit[:3]]
    return all(abs(actual[i] - expected[i]) <= tol for i in range(3)), expected


def section_program_supersede():
    """A drag of a point list makes a new program each frame (K4a): a node's newer
    program supersedes its job that has not started, so at most the job in flight
    and the latest one are pending, and the latest one is the one built."""
    S = "program-supersede"
    TMP_DIR.mkdir(parents=True, exist_ok=True)
    fresh_graph()
    poly = add_node("sdpolygon")["id"]
    settle()
    nonce = (time.time_ns() % 1000003) / 2.0e7  # points no earlier run compiled (no shader cache hit)
    peak = 0
    edits = 40
    last = None
    for i in range(edits):
        t = nonce + (i * 0.005)
        last = [{"x": 0.15 + t, "y": 0.2}, {"x": 0.4, "y": 0.75 + (t * 0.25)}, {"x": 0.8, "y": 0.35}]
        set_param(poly, {"polygon": last})
        wait_frames(1)
        peak = max(peak, call("get_async_status").get("texture_programs", 0))
    print(f"  peak texture_programs over {edits} edits: {peak}")
    check(S, f"{edits} point edits in successive frames keep at most 2 compile jobs", peak <= 2, f"peak={peak}")
    check(S, "the compile jobs drain", wait_programs_idle())
    params = params_of(poly) or {}
    check(S, "the node holds the last points", approx_list([p["x"] for p in params.get("polygon", [])], [p["x"] for p in last]), str(params.get("polygon")))


def write_zone_group_asset(path):
    """A group whose iteration zone's begin feeds the group output: exposed color -> init, begin -> loop and output."""
    nodes = [
        {"type": "uniform", "parameters": {"color": [0.2, 0.4, 0.6, 1.0]}},
        {"type": "iterate_begin", "parameters": {"zone": 7}},
        {"type": "iterate_end", "parameters": {"zone": 7, "size": 128, "iterations": 1, "shrink": False, "format": "unorm8", "filter": "linear", "mipmap": False}},
        {"type": "group_output", "parameters": {"name": "out", "type": "rgba", "order": 0}},
    ]
    links = [
        {"source_node": 0, "source_slot": 0, "sink_node": 2, "sink_slot": 0},
        {"source_node": 1, "source_slot": 0, "sink_node": 2, "sink_slot": 1},
        {"source_node": 1, "source_slot": 0, "sink_node": 3, "sink_slot": 0},
    ]
    parameters = [{"name": "color", "label": "Color", "targets": [{"node": 0, "parameter": "color"}]}]
    pathlib.Path(path).write_text(json.dumps({"version": 1, "nodes": nodes, "links": links, "parameters": parameters}, indent=1), encoding="utf-8")


def section_iterate_group_boundary():
    """The image an iteration zone leaves in its begin reaches the consumers across a
    group boundary (K4a): a top-level begin feeding a group's inner buffer, and a
    begin inside a group feeding a buffer behind the group."""
    S = "iterate-group-boundary"
    TMP_DIR.mkdir(parents=True, exist_ok=True)
    c0 = [0.2, 0.4, 0.6, 1.0]
    c1 = [0.7, 0.1, 0.3, 1.0]

    # A top-level begin -> group (input -> buffer -> invert -> output).
    asset = TMP_DIR / "zone_feeds_group.json"
    write_group_asset(asset, [("in", "rgba")], [("out", "rgba")])
    fresh_graph()
    uni = add_node("uniform")["id"]
    set_param(uni, {"color": c0})
    end = add_node("iterate")["id"]
    begin = params_of(end)["zone"]
    set_param(end, {"iterations": 1, "size": 128, "format": "unorm8"})
    connect(uni, 0, end, 0)
    connect(begin, 0, end, 1)
    group = add_node("group")["id"]
    set_param(group, {"path": str(asset)})
    check(S, "begin -> group connects", connect(begin, 0, group, 0))
    ok, expected = rgb_near(center_rgb(group, "zgb_a0.png"), [1.0 - c for c in c0[:3]])
    check(S, "the group's inner buffer holds the begin's first image", ok, f"expected~{expected}")
    set_param(uni, {"color": c1})
    actual = center_rgb(group, "zgb_a1.png")
    ok, expected = rgb_near(actual, [1.0 - c for c in c1[:3]])
    check(S, "the group's inner buffer re-renders from the begin's new image", ok, f"pixel={actual} expected~{expected}")

    # A begin inside a group -> group output -> top-level buffer -> reroute.
    asset2 = TMP_DIR / "zone_in_group.json"
    write_zone_group_asset(asset2)
    fresh_graph()
    group2 = add_node("group")["id"]
    set_param(group2, {"path": str(asset2)})
    check(S, "the zone group loads", group_entry(group2).get("state") == "loaded", str(group_entry(group2)))
    buf = add_node("buffer")["id"]
    rer = add_node("reroute")["id"]
    check(S, "group -> buffer connects", connect(group2, 0, buf, 2))
    connect(buf, 2, rer, 0)
    set_param(group2, {"color": c0})
    ok, expected = rgb_near(center_rgb(rer, "zgb_b0.png"), c0)
    check(S, "the buffer behind the group holds the inner begin's first image", ok, f"expected~{expected}")
    set_param(group2, {"color": c1})
    actual = center_rgb(rer, "zgb_b1.png")
    ok, expected = rgb_near(actual, c1)
    check(S, "the buffer behind the group re-renders from the inner begin's new image", ok, f"pixel={actual} expected~{expected}")


def zone_run(node_id):
    """The iteration_run entry and the sampled texture width of an iterate_end in the node listing."""
    node = node_by_id(get_graph(), node_id) or {}
    return node.get("iteration_run", {}), node.get("sampled_texture", {}).get("width")


def section_iterate_across_frames():
    """An iteration zone runs its iterations across frames (K7): a 256 x 50 zone completes
    in its dirty frame, a 512 x 50 zone over several, meanwhile its consumers keep the last
    completed result and get_async_status counts the run; an edit mid-run restarts it from
    init, and the export waits for the final result."""
    S = "iterate-across-frames"
    TMP_DIR.mkdir(parents=True, exist_ok=True)
    c0 = [0.2, 0.3, 0.1, 1.0]
    c1 = [0.4, 0.1, 0.25, 1.0]
    step = 0.01
    iterations = 50
    fresh_graph()
    uni = add_node("uniform")["id"]
    set_param(uni, {"color": c0})
    end = add_node("iterate")["id"]
    begin = params_of(end)["zone"]
    add = add_node("brightness_contrast")["id"]
    set_param(add, {"brightness": step, "contrast": 1.0})
    connect(uni, 0, end, 0)
    connect(begin, 0, add, 0)
    connect(add, 0, end, 1)
    set_param(end, {"iterations": iterations, "size": 256, "format": "float32"})
    settle()
    run, width = zone_run(end)
    print(f"  256 x {iterations}: {run}")
    check(S, "a 256 x 50 zone completes in one render", run.get("runs_completed", 0) >= 1 and run.get("last_run_renders") == 1 and not run.get("active"), str(run))
    ok, expected = rgb_near(center_rgb(end, "iaf_256.png"), [c + (step * iterations) for c in c0[:3]])
    check(S, "the 256 x 50 result has every iteration", ok, f"expected~{expected}")

    # Precondition: the texel budget gives a 512 x 50 run about 15 renders, which outlasts the few
    # frames of the polls and the batch below; a run that completes first fails at once.
    completed_before = run.get("runs_completed", 0)
    set_param(end, {"size": 512})
    observed = None
    deadline = time.monotonic() + 600.0
    while time.monotonic() < deadline:
        run, _ = zone_run(end)
        if run.get("runs_completed", 0) > completed_before:
            break
        if run.get("active") and run.get("next_iteration", 0) >= 3:
            observed = run
            break
        wait_frames(1)
    check(S, "a 512 x 50 run is observed in progress (it must outlast two round trips)", observed is not None, f"run completed or not observed: {run}")
    if observed is None:
        return
    # One frame: the state mid-run, then an edit upstream of the zone.
    reply = rpc("tools/call", {"name": "batch", "arguments": {"calls": [
        {"tool": "get_texture_graph", "arguments": {}},
        {"tool": "get_async_status", "arguments": {}},
        {"tool": "texture_graph_set_parameter", "arguments": {"node_id": uni, "parameters": {"color": c1}}},
    ]}})
    text = reply.get("result", {}).get("content", [{}])[0].get("text", "")
    results = json.loads(text).get("results", [])
    graph = results[0].get("result", {}) if len(results) > 0 else {}
    status = results[1].get("result", {}) if len(results) > 1 else {}
    mid_node = node_by_id(graph, end) or {}
    mid = mid_node.get("iteration_run", {})
    mid_width = mid_node.get("sampled_texture", {}).get("width")
    print(f"  mid-run: {mid} sampled width={mid_width} async={status}")
    check(S, "mid-run the zone is active", mid.get("active") is True, str(mid))
    check(S, "mid-run consumers sample the last completed (256) result", mid_width == 256, f"width={mid_width}")
    check(S, "mid-run get_async_status counts the run and is not idle",
          status.get("texture_iteration_runs", 0) >= 1 and status.get("idle") is False, str(status))
    check(S, "the edit in the batch applied", len(results) > 2 and results[2].get("ok", False), str(results[2:]))

    actual = center_rgb(end, "iaf_512.png")
    ok, expected = rgb_near(actual, [c + (step * iterations) for c in c1[:3]])
    check(S, "the export waits for the restarted run's final result", ok, f"pixel={actual} expected~{expected}")
    run, width = zone_run(end)
    print(f"  after: {run} sampled width={width}")
    check(S, "the edit abandoned the run and started one new run",
          run.get("runs_started") == mid.get("runs_started", -10) + 1 and run.get("runs_completed") == mid.get("runs_completed", -10) + 1, f"mid={mid} after={run}")
    check(S, "the restarted 512 x 50 run took several renders", (run.get("last_run_renders") or 0) > 1 and not run.get("active"), str(run))
    check(S, "consumers sample the 512 result", width == 512, f"width={width}")
    settle()
    check(S, "a completed run leaves get_async_status idle", call("get_async_status").get("texture_iteration_runs", -1) == 0)
    run2, _ = zone_run(end)
    check(S, "a steady graph starts no run", run2.get("runs_started") == run.get("runs_started"), f"before={run} after={run2}")


def section_iterate_chained_zones():
    """Zone A feeds zone B's init, both span frames and B outlasts A (K7): one upstream edit
    restarts both, and A's completion restarts B, so B's result is built from A's new result."""
    S = "iterate-chained-zones"
    TMP_DIR.mkdir(parents=True, exist_ok=True)
    c0 = [0.2, 0.3, 0.1, 1.0]
    c1 = [0.4, 0.1, 0.25, 1.0]
    step_a, iterations_a = 0.01, 20
    step_b, iterations_b = 0.002, 50
    fresh_graph()
    uni = add_node("uniform")["id"]
    set_param(uni, {"color": c0})
    zones = []
    for step, iterations, source in ((step_a, iterations_a, uni), (step_b, iterations_b, None)):
        end = add_node("iterate")["id"]
        begin = params_of(end)["zone"]
        add = add_node("brightness_contrast")["id"]
        set_param(add, {"brightness": step, "contrast": 1.0})
        connect(source if source is not None else zones[-1], 0, end, 0)
        connect(begin, 0, add, 0)
        connect(add, 0, end, 1)
        set_param(end, {"iterations": iterations, "size": 512, "format": "float32"})
        zones.append(end)
    end_a, end_b = zones
    total = (step_a * iterations_a) + (step_b * iterations_b)
    ok, expected = rgb_near(center_rgb(end_b, "icz_0.png"), [c + total for c in c0[:3]])
    check(S, "B holds A's result plus B's iterations", ok, f"expected~{expected}")
    run_b, _ = zone_run(end_b)
    run_a, _ = zone_run(end_a)
    # A render holds as many iterations as the texel budget allows, so B outlasts A by renders, not by
    # one render per iteration.
    check(S, "B spans frames and outlasts A",
          (run_b.get("last_run_renders") or 0) > 1 and (run_b.get("last_run_renders") or 0) > (run_a.get("last_run_renders") or 0),
          f"B={run_b} A={run_a}")
    set_param(uni, {"color": c1})
    actual = center_rgb(end_b, "icz_1.png")
    ok, expected = rgb_near(actual, [c + total for c in c1[:3]])
    check(S, "after one upstream edit B's export is built from A's new result", ok, f"pixel={actual} expected~{expected}")


def section_iterate_nested_bypass():
    """A zone nested in an outer zone's loop, whose loop node also feeds the outer loop past
    the inner end (K7a): the inner zone's whole run inside an outer step must not restart the
    outer run, so the outer run completes in its expected renders and then stays steady."""
    S = "iterate-nested-bypass"
    TMP_DIR.mkdir(parents=True, exist_ok=True)
    c0 = [0.2, 0.3, 0.1, 1.0]
    step, inner_iterations, outer_iterations = 0.02, 5, 3
    fresh_graph()
    uni = add_node("uniform")["id"]
    set_param(uni, {"color": c0})
    outer = add_node("iterate")["id"]
    outer_begin = params_of(outer)["zone"]
    inner = add_node("iterate")["id"]
    inner_begin = params_of(inner)["zone"]
    add = add_node("brightness_contrast")["id"]
    set_param(add, {"brightness": step, "contrast": 1.0})
    mix = add_node("blend")["id"]
    set_param(mix, {"blend_type1": 0, "amount1": 0.0})  # reads the bypass, outputs the inner end
    connect(uni, 0, outer, 0)
    connect(outer_begin, 0, inner, 0)
    connect(inner_begin, 0, add, 0)
    connect(add, 0, inner, 1)
    connect(inner, 0, mix, 0)
    connect(add, 0, mix, 1)
    connect(mix, 0, outer, 1)
    set_param(inner, {"iterations": inner_iterations, "size": 256, "format": "float32"})
    settle()
    before, _ = zone_run(outer)
    set_param(outer, {"iterations": outer_iterations, "size": 512, "format": "float32"})
    restarted = False
    run = before
    deadline = time.monotonic() + 600.0
    while time.monotonic() < deadline:
        run, _ = zone_run(outer)
        if run.get("runs_started", 0) > before.get("runs_started", 0) + 1:
            restarted = True
            break
        if not run.get("active") and run.get("runs_completed", 0) > before.get("runs_completed", 0):
            break
        wait_frames(1)
    print(f"  outer before={before} after={run}")
    check(S, "the nested zone does not restart the outer run", not restarted, f"before={before} after={run}")
    if restarted:
        return
    # The inner zone's iterations ride inside the outer ones: they add no render of their own, so the
    # outer run takes at most its init plus one render per outer iteration.
    check(S, "the outer run completes in init plus at most one render per outer iteration",
          (run.get("last_run_renders") or 0) >= 1 and (run.get("last_run_renders") or 0) <= (outer_iterations + 1) and not run.get("active"), str(run))
    actual = center_rgb(outer, "inb.png")
    ok, expected = rgb_near(actual, [c + (step * inner_iterations * outer_iterations) for c in c0[:3]])
    check(S, "the outer export answers with every nested iteration", ok, f"pixel={actual} expected~{expected}")
    settle()
    after, _ = zone_run(outer)
    check(S, "a steady graph starts no further outer run", after.get("runs_started") == run.get("runs_started"), f"run={run} after={after}")


def write_buffer_group_asset(path):
    """A group: exposed color -> uniform -> buffer -> group output."""
    nodes = [
        {"type": "uniform", "parameters": {"color": [0.2, 0.4, 0.6, 1.0]}},
        {"type": "buffer", "parameters": {"size": 128, "format": "unorm8", "filter": "linear", "mipmap": False, "pause": False}},
        {"type": "group_output", "parameters": {"name": "out", "type": "rgba", "order": 0}},
    ]
    links = [
        {"source_node": 0, "source_slot": 0, "sink_node": 1, "sink_slot": 2},
        {"source_node": 1, "source_slot": 2, "sink_node": 2, "sink_slot": 0},
    ]
    parameters = [{"name": "color", "label": "Color", "targets": [{"node": 0, "parameter": "color"}]}]
    pathlib.Path(path).write_text(json.dumps({"version": 1, "nodes": nodes, "links": links, "parameters": parameters}, indent=1), encoding="utf-8")


def batch_export_center(set_args, tool, export_args, png_path):
    """One frame: a parameter edit and an export. Returns (pixel, error): an export that
    waits for the edit's render reports that it cannot wait inside a batch."""
    reply = rpc("tools/call", {"name": "batch", "arguments": {"calls": [
        {"tool": "texture_graph_set_parameter", "arguments": set_args},
        {"tool": tool, "arguments": export_args},
    ]}})
    text = reply.get("result", {}).get("content", [{}])[0].get("text", "")
    try:
        results = json.loads(text).get("results", [])
    except (json.JSONDecodeError, AttributeError):
        return None, text
    if len(results) < 2:
        return None, text
    if not results[1].get("ok", False):
        return None, json.dumps(results[1].get("result"))
    w, h, ch, buf = decode_png(pathlib.Path(png_path))
    return pixel(w, ch, buf, w // 2, h // 2)[:3], None


def section_export_pending_render():
    """An export never reads a sampled buffer whose render an edit requested (K4a):
    a group parameter edit and an export in one frame either wait or show the edit."""
    S = "export-pending-render"
    TMP_DIR.mkdir(parents=True, exist_ok=True)
    c0 = [0.2, 0.4, 0.6, 1.0]
    c1 = [0.7, 0.1, 0.3, 1.0]
    c2 = [0.5, 0.9, 0.1, 1.0]
    asset = TMP_DIR / "buffer_group.json"
    write_buffer_group_asset(asset)
    fresh_graph()
    group = add_node("group")["id"]
    set_param(group, {"path": str(asset)})
    check(S, "the buffer group loads", group_entry(group).get("state") == "loaded", str(group_entry(group)))
    set_param(group, {"color": c0})
    ok, expected = rgb_near(center_rgb(group, "epr_0.png"), c0)
    check(S, "the group exports its inner buffer", ok, f"expected~{expected}")

    png = TMP_DIR / "epr_batch.png"
    actual, error = batch_export_center(
        {"node_id": group, "parameters": {"color": c1}},
        "texture_graph_export_png",
        {"node_id": group, "path": str(png), "width": 8, "height": 8},
        png
    )
    print(f"  batched export: pixel={actual} error={error}")
    stale_free = (error is not None and "later frame" in error) or (actual is not None and rgb_near(actual, c1)[0])
    check(S, "an export in the frame of a group edit waits or shows the edit", stale_free, f"pixel={actual} error={error}")
    set_param(group, {"color": c2})
    actual = center_rgb(group, "epr_2.png")
    ok, expected = rgb_near(actual, c2)
    check(S, "an export right after a group edit shows the edit", ok, f"pixel={actual} expected~{expected}")

    mat = add_node("material_output")["id"]
    connect(group, 0, mat, 0)
    set_param(mat, {"name": "Pending Mat", "size": 64, "assign": False})
    settle()
    mat_dir = TMP_DIR / "pending_material"
    actual, error = batch_export_center(
        {"node_id": group, "parameters": {"color": c0}},
        "texture_graph_export_material",
        {"node_id": mat, "dir": str(mat_dir), "width": 8, "height": 8},
        mat_dir / "Pending Mat_albedo.png"
    )
    print(f"  batched material export: pixel={actual} error={error}")
    stale_free = (error is not None and "later frame" in error) or (actual is not None and rgb_near(actual, c0)[0])
    check(S, "a material export in the frame of a group edit waits or shows the edit", stale_free, f"pixel={actual} error={error}")


def graph_memory():
    """The get_texture_graph_memory entry of the graph the tools target."""
    name = get_graph()["graph_texture_name"]
    return next((g for g in call("get_texture_graph_memory")["graphs"] if g["graph_texture"] == name), {})


def wait_memory(predicate, timeout_s=120.0):
    """Frames until the target graph's bake is done and its memory entry satisfies predicate."""
    deadline = time.monotonic() + timeout_s
    entry = {}
    while time.monotonic() < deadline:
        entry = graph_memory()
        if not entry.get("bake_pending", True) and predicate(entry):
            return True, entry
        wait_frames(1)
    return False, entry


def section_residency():
    """A graph no window shows holds its final bakes alone once its bake is done; a shown one
    keeps every node's texture (doc/editor/graph_texture.md "Residency")."""
    S = "residency"
    TMP_DIR.mkdir(parents=True, exist_ok=True)
    c0 = [0.2, 0.4, 0.6, 1.0]
    c1 = [0.7, 0.1, 0.3, 1.0]
    asset = TMP_DIR / "buffer_group.json"
    write_buffer_group_asset(asset)
    baked_alone = lambda m: m.get("final_count", 0) == 1 and m.get("intermediate_count", -1) == 0
    try:
        show_graph_window(False)
        fresh_graph()
        uni = add_node("uniform")["id"]
        buf = add_node("buffer")["id"]
        out = add_node("output")["id"]
        set_param(uni, {"color": c0})
        set_param(buf, {"size": 256})
        connect(uni, 0, buf, 2)
        connect(buf, 2, out, 2)
        ok, entry = wait_memory(baked_alone)
        check(S, "hidden: a buffer graph holds its bake alone", ok and not entry["shown"], str(entry))
        color = center_rgb(buf, "res_buffer.png")
        ok, expected = rgb_near(color, c0)
        check(S, "hidden: a released buffer renders again for an export", ok, f"pixel={color} expected~{expected}")
        ok, entry = wait_memory(baked_alone)
        check(S, "hidden: the export's textures are released after it", ok, str(entry))

        show_graph_window(True)
        ok, entry = wait_memory(lambda m: m.get("intermediate_count", 0) >= 2)
        check(S, "shown: the nodes hold their textures", ok and entry["shown"], str(entry))
        show_graph_window(False)
        ok, entry = wait_memory(baked_alone)
        check(S, "hiding the window releases them", ok and not entry["shown"], str(entry))

        fresh_graph()
        group = add_node("group")["id"]
        set_param(group, {"path": str(asset)})
        out = add_node("output")["id"]
        connect(group, 0, out, 2)
        ok, entry = wait_memory(baked_alone)
        check(S, "hidden: a group's inner buffer is released", ok, str(entry))
        set_param(group, {"color": c1})
        color = center_rgb(out, "res_group.png")
        ok, expected = rgb_near(color, c1)
        check(S, "hidden: an edit of the group reaches the output", ok, f"pixel={color} expected~{expected}")
        ok, entry = wait_memory(baked_alone)
        check(S, "hidden: the edit's bake releases again", ok, str(entry))

        fresh_graph()
        uni = add_node("uniform")["id"]
        zone = add_node("iterate")["id"]
        begin = params_of(zone)["zone"]
        step = add_node("brightness_contrast")["id"]
        out = add_node("output")["id"]
        set_param(uni, {"color": [0.1, 0.1, 0.1, 1.0]})
        set_param(step, {"brightness": 0.01, "contrast": 1.0})
        connect(uni, 0, zone, 0)
        connect(begin, 0, step, 0)
        connect(step, 0, zone, 1)
        set_param(zone, {"iterations": 20, "size": 512, "format": "float32"})
        connect(zone, 0, out, 2)
        ok, entry = wait_memory(baked_alone)
        run, _ = zone_run(zone)
        check(S, "hidden: an iteration run that spans frames completes, then is released",
              ok and run.get("last_run_renders", 0) > 1 and not run.get("active"), f"run={run} entry={entry}")
        color = center_rgb(out, "res_zone.png")
        ok, expected = rgb_near(color, [0.3, 0.3, 0.3])
        check(S, "hidden: the output shows every iteration", ok, f"pixel={color} expected~{expected}")
    finally:
        show_graph_window(True)


# ------------------------------------------------------------------ preview textures

PREVIEW_ZOOMS = [0.3 * ((8.0 / 0.3) ** (i / 12)) for i in range(13)]
PREVIEW_SWEEP = PREVIEW_ZOOMS + PREVIEW_ZOOMS[-2::-1]
PREVIEW_LIMIT = 2048


def preview_state():
    """(whole memory reply, entry of the target graph) of get_texture_graph_memory."""
    memory = call("get_texture_graph_memory")
    name = get_graph()["graph_texture_name"]
    return memory, next(g for g in memory["graphs"] if g["graph_texture"] == name)


def preview_settle(timeout_s=120.0):
    """Frames until every preview has the texture it asked for and no program compiles, then a few more."""
    deadline = time.monotonic() + timeout_s
    while True:
        memory, entry = preview_state()
        previews = entry["previews"]
        if previews and all(p["texture_size"] == p["requested_size"] for p in previews) and (call("get_async_status").get("texture_programs", 0) == 0):
            break
        if time.monotonic() > deadline:
            check("preview_textures", "previews settle", False, str(previews[:3]))
            break
        wait_frames(1)
    wait_frames(6)
    return preview_state()


def preview_zoom(zoom):
    call("texture_graph_set_view", {"zoom": zoom})
    wait_frames(2)
    return preview_settle()


def stretched_previews(previews):
    return [p for p in previews if p["visible"] and (p["displayed_size"] > p["texture_size"]) and (p["texture_size"] < PREVIEW_LIMIT)]


def section_preview_textures():
    """The preview textures of a shown graph (doc/editor/texture_graph.md "Preview textures")."""
    S = "preview_textures"
    WINDOW_LAYOUT.set(["Texture Graph"], column_fraction=0.5)
    try:
        show_graph_window(True)
        fresh_graph()
        types = ["uniform", "perlin", "voronoi", "bricks", "gradient", "shape", "invert", "color_noise", "uniform_sdf2d"]
        ids = [add_node(t)["id"] for t in types]
        connect(ids[4], 0, ids[6], 0)
        wait_frames(5)
        for k, node_id in enumerate(ids):
            call("texture_graph_set_node_layout", {"node_id": node_id, "position": [(k % 3) * 330, (k // 3) * 620]})
        memory, entry = preview_settle()
        check(S, "every node has a preview", len(entry["previews"]) == len(ids), str(len(entry["previews"])))

        created = []
        for sweep in (1, 2):
            before = preview_state()[0]["preview_pool"]["created_count"]
            worst, off, over = [], [], []
            for zoom in PREVIEW_SWEEP:
                memory, entry = preview_zoom(zoom)
                pool = memory["preview_pool"]
                worst += stretched_previews(entry["previews"])
                off += [p for p in entry["previews"] if (not p["visible"]) and (p["texture_size"] > 256)]
                over += [pool] if pool["free_bytes"] > pool["free_byte_limit"] else []
            created.append(preview_state()[0]["preview_pool"]["created_count"] - before)
            check(S, f"sweep {sweep}: once settled no visible preview is stretched", not worst, str(worst[:2]))
            check(S, f"sweep {sweep}: off-screen previews are 256 or less", not off, str(off[:2]))
            check(S, f"sweep {sweep}: free bytes stay within the limit", not over, str(over[:1]))
        check(S, "the second sweep creates no texture", created[1] == 0, f"created per sweep {created}")

        memory, entry = preview_zoom(1.0)
        wait_frames(2)
        first = preview_state()[0]
        wait_frames(60)
        second = preview_state()[0]
        check(S, "60 idle frames create, free and render nothing",
              (first["preview_pool"] == second["preview_pool"]) and (first["render_count"] == second["render_count"]),
              f"{first['preview_pool']} renders {first['render_count']} -> {second['render_count']}")

        show_graph_window(False)
        deadline = time.monotonic() + 60.0
        pool = preview_state()[0]["preview_pool"]
        while ((pool["used_count"] != 0) or (pool["free_count"] != 0)) and (time.monotonic() < deadline):
            wait_frames(1)
            pool = preview_state()[0]["preview_pool"]
        check(S, "hiding the window empties the pool", (pool["used_count"] == 0) and (pool["free_bytes"] == 0), str(pool))
        show_graph_window(True)
        memory, entry = preview_settle()
        check(S, "showing it again brings every preview back", (len(entry["previews"]) == len(ids)) and not stretched_previews(entry["previews"]), f"{len(entry['previews'])} {memory['preview_pool']}")

        # An sRGB image: the node samples a full size copy of it, which a resize of the preview leaves alone.
        TMP_DIR.mkdir(parents=True, exist_ok=True)
        scene = _get_scene_name()
        mutate("import_gltf", {"scene_name": scene, "path": str(write_image_scene(TMP_DIR, {"preview_image": (200, 120, 30, 255)}))})
        listed, names = wait_until(lambda: (lambda n: ("preview_image" in n, n))({x["name"] for x in call("get_scene_textures", {"scene_name": scene})["textures"]}))
        check(S, "the image is imported", listed, str(names))
        fresh_graph()
        image = add_node("image")["id"]
        set_param(image, {"texture": "preview_image"})
        call("texture_graph_set_node_layout", {"node_id": image, "position": [0, 0]})
        before, entry = preview_zoom(1.0)
        old_size = entry["previews"][0]["texture_size"]
        after, entry = preview_zoom(4.0)
        check(S, "an image node's resize renders its preview alone",
              (entry["previews"][0]["texture_size"] > old_size) and (after["render_count"] == before["render_count"] + 1),
              f"{old_size} -> {entry['previews'][0]['texture_size']}, renders {before['render_count']} -> {after['render_count']}")
    finally:
        WINDOW_LAYOUT.set(["Texture Graph"])


def section_bake_schedule():
    """A chain of buffers of a hidden graph bakes in the memory of two of them, reused down the chain, and shows
    the source's color (doc/editor/graph_texture.md "Bake schedule")."""
    S = "bake-schedule"
    TMP_DIR.mkdir(parents=True, exist_ok=True)
    count = 8
    color = [0.3, 0.6, 0.2, 1.0]
    try:
        show_graph_window(False)
        fresh_graph()
        source = add_node("uniform")["id"]
        set_param(source, {"color": color})
        out = add_node("output")["id"]
        set_param(out, {"size": 256})
        slot = 0
        for _ in range(count):
            buffer = add_node("buffer")["id"]
            set_param(buffer, {"size": 1024, "format": "float16"})
            connect(source, slot, buffer, 2)
            source, slot = buffer, 2
        name = get_graph()["graph_texture_name"]
        log_start = LOG_PATH.stat().st_size
        call("texture_graph_bake_profile", {"action": "start"})
        connect(source, slot, out, 2)
        ok, entry = wait_memory(lambda m: m.get("final_count", 0) == 1 and m.get("intermediate_count", -1) == 0)
        check(S, "the chain bakes", ok, str(entry))
        profile = call("texture_graph_bake_profile", {"action": "stop"})
        frames = profile["frames"]
        check(S, "the bake profile has every pass of the bake",
              sum(f["pass_count"] for f in frames if f["state"] == "render" and f["graph"] == name) == count + 1, str(frames)[:600])
        check(S, "the frames of the bake profile leave no gap",
              all(a["end_us"] == b["begin_us"] for a, b in zip(frames, frames[1:])), str(frames)[:600])
        with open(LOG_PATH, "rb") as handle:
            handle.seek(log_start)
            text = handle.read().decode("utf-8", errors="replace")
        plans = re.findall(rf"'{re.escape(name)}': bake of (\d+) passes, \d+ textures of (\d+) MiB, peak (\d+) MiB", text)
        # A 1024 x 1024 rgba float16 buffer has 8 MiB.
        check(S, "its peak is two buffers, not all of them",
              bool(plans) and (int(plans[-1][0]) == count + 1) and (int(plans[-1][1]) >= 8 * count) and (int(plans[-1][2]) == 16), str(plans))
        pixel = center_rgb(out, "bake_schedule.png")
        ok, expected = rgb_near(pixel, color)
        check(S, "the last buffer shows the source's color", ok, f"pixel={pixel} expected~{expected}")
    finally:
        show_graph_window(True)


def section_evaluation():
    """Multi Warp's heightmap: rendered to a texture once (faster) or computed at every read (exact), by the scene's
    choice or the node's own (doc/editor/texture_graph.md "Faster and exact evaluation")."""
    S = "evaluation"
    TMP_DIR.mkdir(parents=True, exist_ok=True)
    scene = _get_scene_name()

    def set_scene(value):
        mutate("set_scene_settings", {"scene_name": scene, "merge": True, "settings": {"_version": 10, "graph_evaluation": value}})

    def settle_bake(change):
        """The passes the bake after change renders, and its image."""
        call("texture_graph_bake_profile", {"action": "start"})
        change()
        wait_frames(2)
        ok, entry = wait_memory(lambda m: m.get("final_count", 0) == 1 and m.get("intermediate_count", -1) == 0)
        frames = call("texture_graph_bake_profile", {"action": "stop"})["frames"]
        check(S, "the graph bakes", ok, str(entry))
        path = TMP_DIR / "evaluation.png"
        export_png(out, path, size=256)
        return sum(f["pass_count"] for f in frames if f["state"] == "render"), path.read_bytes()

    try:
        show_graph_window(False)
        fresh_graph()
        check(S, "a scene evaluates faster by default", (call("get_scene_settings", {"scene_name": scene}).get("settings") or {}).get("graph_evaluation", "faster") == "faster")
        shape  = add_node("shape")["id"]
        height = add_node("perlin")["id"]
        set_param(height, {"scale_x": 32.0, "scale_y": 32.0, "iterations": 6.0})
        warp = add_node("multi_warp2")["id"]
        set_param(warp, {"param0": 8, "param1": 2.0, "param2": 4.0})
        out = add_node("output")["id"]
        set_param(out, {"size": 256})
        connect(shape, 0, warp, 0)
        connect(height, 0, warp, 1)
        check(S, "a node follows the scene by default", node_by_id(get_graph(), warp)["parameters"].get("evaluation") == 0)
        faster_passes, faster = settle_bake(lambda: connect(warp, 0, out, 2))
        exact_passes, exact = settle_bake(lambda: set_scene("exact"))
        check(S, "exact renders one texture less", exact_passes == faster_passes - 1, f"{exact_passes} and {faster_passes} passes")
        check(S, "the choice changes the image", exact != faster)

        _, image = settle_bake(lambda: set_param(warp, {"evaluation": 1}))
        check(S, "a faster node in an exact scene", image == faster)
        _, image = settle_bake(lambda: (set_scene("faster"), set_param(warp, {"evaluation": 2})))
        check(S, "an exact node in a faster scene", image == exact)
        call("texture_graph_bake_profile", {"action": "start"})
        set_scene("exact")
        wait_frames(5)
        frames = call("texture_graph_bake_profile", {"action": "stop"})["frames"]
        check(S, "the scene's choice bakes no graph whose nodes choose", all(f["pass_count"] == 0 for f in frames), str(frames)[:400])

        # A heightmap that is a texture already is read as it is.
        buffer = add_node("buffer")["id"]
        set_param(buffer, {"size": 256, "format": "float32"})
        connect(height, 0, buffer, 0)
        settle_bake(lambda: disconnect(height, 0, warp, 1))
        exact_passes, exact = settle_bake(lambda: connect(buffer, 0, warp, 1))
        passes, image = settle_bake(lambda: set_param(warp, {"evaluation": 1}))
        check(S, "a texture is not buffered again", passes == exact_passes and image == exact, f"{passes} and {exact_passes} passes")
    finally:
        call("texture_graph_bake_profile", {"action": "stop"})
        set_scene("faster")
        show_graph_window(True)


def bake_keys(graph_name=None, scene_name=None):
    """{(node id, channel): key} of a graph, by default the one the tools target."""
    name = graph_name or get_graph()["graph_texture_name"]
    for g in call("get_texture_graph_memory", {"bake_keys": True})["graphs"]:
        if g["graph_texture"] == name and g["scene"] == (scene_name or _get_scene_name()):
            return {(k["node_id"], k["channel"]): k["key"] for k in g["bake_keys"]}
    return {}


def write_image_scene(directory, images):
    """images.gltf: a material per image (name -> RGBA color), each a 8 x 8 PNG file."""
    for name, color in images.items():
        (directory / f"{name}.png").write_bytes(png_bytes(8, 8, [list(color) * 8] * 8))
    names = list(images)
    document = {
        "asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [{"name": "image holder"}],
        "images": [{"name": n, "uri": f"{n}.png"} for n in names],
        "textures": [{"name": n, "source": i} for i, n in enumerate(names)],
        "materials": [{"name": f"material {n}", "pbrMetallicRoughness": {"baseColorTexture": {"index": i}}} for i, n in enumerate(names)],
    }
    path = directory / "images.gltf"
    path.write_text(json.dumps(document), encoding="utf-8")
    return path


def section_bake_key():
    """The key of a bake (doc/editor/graph_texture.md "Bake keys") follows what decides its pixels:
    parameters, links, the graph's time, a group asset's content, an image's content, a zone and the
    function of an SDF Render node; not a node's place, name or id, nor a node that is not upstream."""
    S = "bake-key"
    TMP_DIR.mkdir(parents=True, exist_ok=True)
    scene = _get_scene_name()

    def changes(name, expected, edit):
        before = bake_keys()
        edit()
        after = bake_keys()
        ok = bool(before) and bool(after) and all(after.values()) and ((before != after) if expected else (before == after))
        check(S, f"{name} {'changes' if expected else 'keeps'} the key", ok, f"{before} -> {after}")
        return before

    # uniform -> buffer -> perlin-free chain -> output, with a node that is not upstream.
    fresh_graph()
    uni = add_node("uniform")["id"]
    buf = add_node("buffer")["id"]
    inv = add_node("brightness_contrast")["id"]
    out = add_node("output")["id"]
    other = add_node("uniform")["id"]
    set_param(uni, {"color": [0.2, 0.4, 0.6, 1.0]})
    check(S, "an unconnected output has no bake", bake_keys() == {}, str(bake_keys()))
    connect(uni, 0, buf, 2)
    connect(buf, 2, inv, 0)
    connect(inv, 0, out, 2)
    first = changes("an edit upstream of a buffer", True, lambda: set_param(uni, {"color": [0.3, 0.4, 0.6, 1.0]}))
    undo()
    check(S, "its undo brings the key back", bake_keys() == first, str(bake_keys()))
    changes("the buffer's size", True, lambda: set_param(buf, {"size": 128}))
    changes("the buffer's format", True, lambda: set_param(buf, {"format": "float32"}))
    changes("the output's size", True, lambda: set_param(out, {"size": 512}))
    changes("an edit of a node that is not upstream", False, lambda: set_param(other, {"color": [0.9, 0.1, 0.1, 1.0]}))
    changes("a node's place", False, lambda: mutate("texture_graph_set_node_layout", {"node_id": inv, "position": [900.0, 300.0]}))
    changes("a node's name", False, lambda: mutate("set_item_property", {"item_id": inv, "property": "name", "value": "Renamed"}))
    check(S, "the node has its new name", "Renamed" in str(node_by_id(get_graph(), inv)), str(node_by_id(get_graph(), inv))[:300])
    changes("a link", True, lambda: connect(other, 0, inv, 0))
    changes("the window hidden, its textures released", False, lambda: (show_graph_window(False), settle()))
    show_graph_window(True)

    # The time, for a graph that reads it and for one that does not.
    graph_name = get_graph()["graph_texture_name"]
    graph_id = next(g["id"] for g in call("get_graph_textures")["graph_textures"] if g["name"] == graph_name)
    changes("the time of a graph that does not read it", False, lambda: mutate("set_item_property", {"item_id": graph_id, "property": "time", "value": "1.5"}))

    fixture = pathlib.Path(REPO_ROOT) / "src" / "editor" / "texture_graph" / "test" / "fixtures" / "zone_time.ptex"
    mutate("texture_graph_import_material_maker", {"path": str(fixture), "scene_name": scene, "material": "create", "name": "Bake Key Time"})
    call("set_texture_graph_target", {"graph_texture": "Bake Key Time", "scene_name": scene})
    graph_id = next(g["id"] for g in call("get_graph_textures")["graph_textures"] if g["name"] == "Bake Key Time")
    changes("the time of a graph that reads it", True, lambda: mutate("set_item_property", {"item_id": graph_id, "property": "time", "value": "0.5"}))

    # A group asset's content.
    asset = TMP_DIR / "bake_key_group.json"
    write_buffer_group_asset(asset)
    fresh_graph()
    group = add_node("group")["id"]
    set_param(group, {"path": str(asset)})
    out = add_node("output")["id"]
    connect(group, 0, out, 2)

    def edit_asset():
        asset.write_text(asset.read_text(encoding="utf-8").replace('"unorm8"', '"float16"'), encoding="utf-8")
        reload_group_asset(asset)
        settle()
        call("set_texture_graph_target", {"graph_texture": group_graph, "scene_name": scene})

    group_graph = get_graph()["graph_texture_name"]
    changes("the content of a group asset", True, edit_asset)
    changes("an exposed parameter of a group", True, lambda: set_param(group, {"color": [0.7, 0.1, 0.3, 1.0]}))

    # An image's content: two equal images, and one that differs.
    images = {"bake_key_a": (10, 200, 30, 255), "bake_key_b": (10, 200, 30, 255), "bake_key_c": (200, 20, 30, 255)}
    mutate("import_gltf", {"scene_name": scene, "path": str(write_image_scene(TMP_DIR, images))})
    def imported():
        names = {t["name"] for t in call("get_scene_textures", {"scene_name": scene})["textures"]}
        return names >= set(images), names

    listed, names = wait_until(imported)
    check(S, "the images are imported", listed, str(names))
    fresh_graph()
    image = add_node("image")["id"]
    out = add_node("output")["id"]
    set_param(image, {"texture": "bake_key_a"})
    connect(image, 0, out, 2)
    changes("an image with the same content", False, lambda: set_param(image, {"texture": "bake_key_b"}))
    changes("an image with other content", True, lambda: set_param(image, {"texture": "bake_key_c"}))

    # An iteration zone: its begin read inside and outside the loop, and a chain of zones.
    fresh_graph()
    uni = add_node("uniform")["id"]
    source = uni
    for _ in range(12):  # the walk visits each zone once, not twice per zone after it
        end = add_node("iterate")["id"]
        begin = params_of(end)["zone"]
        step = add_node("brightness_contrast")["id"]
        connect(source, 0, end, 0)
        connect(begin, 0, step, 0)
        connect(step, 0, end, 1)
        set_param(end, {"iterations": 2, "size": 128})
        source = end
    out = add_node("output")["id"]
    connect(end, 0, out, 2)
    changes("a zone's iteration count", True, lambda: set_param(end, {"iterations": 3}))
    changes("a node in a zone's loop", True, lambda: set_param(step, {"brightness": 0.1}))
    changes("the init of the first of twelve zones", True, lambda: set_param(uni, {"color": [0.5, 0.1, 0.1, 1.0]}))
    end_key = bake_keys()
    connect(begin, 0, out, 2)
    check(S, "a zone's begin and end differ", all(bake_keys().values()) and bake_keys() != end_key, f"{end_key} -> {bake_keys()}")
    connect(begin, 0, end, 0)
    check(S, "a zone whose init reads its begin has no key", list(bake_keys().values()) == [None], str(bake_keys()))

    # Two equal graphs in one editor, with a Material output node; then both after a save and a load.
    keys = []
    names = []
    for _ in range(2):
        fresh_graph()
        perlin = add_node("perlin")["id"]
        buf = add_node("buffer")["id"]
        normal = add_node("normal_map")["id"]
        mat = add_node("material_output")["id"]
        connect(perlin, 0, buf, 0)
        connect(buf, 0, normal, 0)
        connect(perlin, 0, mat, 4)
        connect(normal, 0, mat, 6)
        set_param(mat, {"size": 256})
        keys.append({channel: key for (_, channel), key in bake_keys().items()})
        names.append(get_graph()["graph_texture_name"])
    check(S, "a Material output node has a key per bake", set(keys[0]) == {"normal", "orm"} and all(keys[0].values()) and keys[0]["normal"] != keys[0]["orm"], str(keys[0]))
    check(S, "two equal graphs have equal keys", keys[0] == keys[1], str(keys))
    check_names = names + [group_graph]
    settle()
    saved = {n: sorted(bake_keys(n, scene).values()) for n in check_names}
    path = TMP_DIR / "bake_key_roundtrip.glb"
    wait_for_save(call, mutate("save_scene", {"scene_name": scene, "path": str(path)}))
    mutate("load_scene", {"path": str(path)})
    check(S, "the saved scene loads", wait_for_scene("bake_key_roundtrip"))
    loaded = {n: sorted(bake_keys(n, "bake_key_roundtrip").values()) for n in check_names}
    check(S, "a loaded graph has the keys it was saved with", saved == loaded and all(saved.values()), f"{saved} -> {loaded}")
    settle()
    baked = {n: sorted(bake_keys(n, "bake_key_roundtrip").values()) for n in check_names}
    check(S, "its bake keeps them", baked == saved, f"{saved} -> {baked}")
    check(S, "the loaded scene closes", close_scene_and_wait("bake_key_roundtrip"))


def section_stored_bakes():
    """The editor asset of a scene holds its graphs' bakes (doc/editor/graph_texture.md "Stored bakes"):
    a save stores them, a load shows them and renders no graph target, with the pixels of the load that
    baked them; an edit bakes and the next save stores that; a bake the store lacks is baked and stored."""
    S = "stored-bakes"
    TMP_DIR.mkdir(parents=True, exist_ok=True)
    scene_name = _get_scene_name()
    name = f"stored_bakes_{os.getpid()}"
    path = TMP_DIR / f"{name}.glb"
    asset_path = TMP_DIR / f"{name}.erhe_editor"
    graph_name = f"Stored Bakes {os.getpid()}"
    original_material, mesh_node = mesh_used_material(scene_name)
    show_graph_window(False)

    def settled():
        status = call("get_async_status")
        return status["idle"], status

    def keys_in_store():
        """Keys of the graph_bake items (Item_kind 16)."""
        with contextlib.closing(sqlite3.connect(f"file:{asset_path}?mode=ro", uri=True)) as connection:
            return {row[0].hex() for row in connection.execute("SELECT key FROM item WHERE kind = 16")}

    def load():
        """Loads the saved scene and waits for its bakes: (log text of the load, memory entry, render)."""
        log_start = LOG_PATH.stat().st_size
        mutate("load_scene", {"path": str(path)})
        check(S, "the scene loads", wait_for_scene(name))
        wait_until(settled)
        wait_frames(5)
        done, _ = wait_until(settled)
        check(S, "the load settles", done)
        with open(LOG_PATH, "rb") as handle:
            handle.seek(log_start)
            text = handle.read().decode("utf-8", errors="replace")
        graphs = {g["graph_texture"]: g for g in call("get_texture_graph_memory", {"bake_keys": True})["graphs"] if g["scene"] == name}
        image = TMP_DIR / f"{name}.png"
        call("render_scene_image", {"scene": name, "camera": camera, "width": 320, "height": 240, "output": "png", "path": str(image)})
        return text, graphs.get(graph_name, {}), image.read_bytes()

    from_store = f"Texture graph '{graph_name}': the bakes of 1 output node(s) are from the editor asset"
    aabb = call("get_node_details", {"scene_name": scene_name, "node_name": mesh_node}).get("subtree_world_aabb") or {}
    low, high = aabb.get("min", [-0.5] * 3), aabb.get("max", [0.5] * 3)
    center = [(low[i] + high[i]) * 0.5 for i in range(3)]
    extent = max(high[i] - low[i] for i in range(3))
    camera = {"eye": [center[0] + 0.6 * extent, center[1] + 0.5 * extent, center[2] + extent], "target": center, "fov_y_degrees": 50}

    mutate("create_graph_texture", {"name": graph_name, "scene_name": scene_name})
    perlin = add_node("perlin")["id"]
    buf = add_node("buffer")["id"]
    normal = add_node("normal_map")["id"]
    mat = add_node("material_output")["id"]
    connect(perlin, 0, buf, 0)
    connect(buf, 0, normal, 0)
    connect(buf, 2, mat, 0)
    connect(normal, 0, mat, 6)
    connect(perlin, 0, mat, 4)
    set_param(mat, {"name": "Stored Mat", "size": 256, "assign": True, "material": original_material})
    try:
        wait_until(settled)
        wait_for_save(call, mutate("save_scene", {"scene_name": scene_name, "path": str(path)}))
        stored, _ = wait_until(settled)
        saved_keys = keys_in_store()
        # Three bakes, and their compressed versions: base color, normal, metallic-roughness (and occlusion's when bound).
        check(S, "a save stores the bakes", stored and asset_path.is_file() and len(saved_keys) >= 3, f"{len(saved_keys)} items")

        text, entry, first = load()
        check(S, "a load takes every bake from the store", from_store in text, text[-600:])
        check(S, "the loaded graph holds its three bakes", entry.get("bake_pending") is False and entry.get("final_count", 0) >= 3, str(entry))
        check(S, "that load stores nothing", keys_in_store() == saved_keys and "Mat Albedo' stored under" not in text)
        check(S, "the loaded scene closes", close_scene_and_wait(name))

        # Without the items the load bakes and stores them again, with the same pixels.
        with contextlib.closing(sqlite3.connect(asset_path)) as connection:
            connection.execute("DELETE FROM item_payload WHERE id IN (SELECT id FROM item WHERE kind = 16)")
            connection.execute("DELETE FROM item WHERE kind = 16")
            connection.commit()
        text, entry, baked = load()
        check(S, "a load without the items bakes", from_store not in text and entry.get("final_count", 0) >= 3, str(entry))
        check(S, "and stores them", keys_in_store() == saved_keys, f"{len(saved_keys)} -> {len(keys_in_store())} items")
        check(S, "a stored bake renders as the baked one", first == baked, f"{len(first)} / {len(baked)} bytes")

        # An edit bakes; the next save stores it and the load after it shows it.
        mutate("set_texture_graph_target", {"graph_texture": graph_name, "scene_name": name})
        loaded_perlin = next(n["id"] for n in get_graph()["nodes"] if n.get("type") == "perlin")
        before_edit = keys_in_store()
        mutate("texture_graph_set_parameter", {"node_id": loaded_perlin, "parameters": {"scale_x": 11.0}})
        wait_until(settled)
        check(S, "an edit stores nothing", keys_in_store() == before_edit)
        wait_for_save(call, mutate("save_scene", {"scene_name": name, "path": str(path)}))
        wait_until(settled)
        check(S, "the save after the edit stores its bakes", len(keys_in_store()) > len(before_edit), f"{len(before_edit)} -> {len(keys_in_store())}")
        check(S, "the edited scene closes", close_scene_and_wait(name))
        text, entry, edited = load()
        check(S, "the load after it takes the edit's bakes from the store", from_store in text, text[-600:])
        check(S, "they are the edit's", edited != baked)
        check(S, "the edited copy closes", close_scene_and_wait(name))

        # A damaged item is not shown: the graph bakes.
        with contextlib.closing(sqlite3.connect(asset_path)) as connection:
            connection.execute("UPDATE item_payload SET payload = zeroblob(length(payload)) WHERE id IN (SELECT id FROM item WHERE kind = 16)")
            connection.commit()
        text, entry, after_damage = load()
        check(S, "a damaged item is refused and the graph bakes", "cannot be read; it is removed and made again" in text and from_store not in text, text[-600:])
        check(S, "with the edit's pixels", after_damage == edited)
        check(S, "the damaged copy closes", close_scene_and_wait(name))
        text, entry, repaired = load()
        check(S, "the load after it finds the bakes stored again", from_store in text and repaired == edited, text[-600:])
        check(S, "the last copy closes", close_scene_and_wait(name))
    finally:
        call("set_texture_graph_target", {"graph_texture": graph_name, "scene_name": scene_name})
        mutate("texture_graph_remove_node", {"node_id": mat})
        show_graph_window(True)


def set_bake_format(scene_name, value):
    """The scene's Texture Graph Bakes property (Scene_settings.graph_bake_format)."""
    mutate("set_scene_settings", {"scene_name": scene_name, "merge": True, "settings": {"_version": 8, "graph_bake_format": value}})


def set_bake_family(scene_name, value):
    """The scene's Compressed Bake Family property (Scene_settings.graph_bake_block_family)."""
    mutate("set_scene_settings", {"scene_name": scene_name, "merge": True, "settings": {"_version": 8, "graph_bake_block_family": value}})


def set_bake_encoder(scene_name, value):
    """The scene's Compressed Bake Encoder property (Scene_settings.graph_bake_encoder)."""
    mutate("set_scene_settings", {"scene_name": scene_name, "merge": True, "settings": {"_version": 9, "graph_bake_encoder": value}})


def encoder_of(choice):
    """What encodes an opaque bake under choice: the CPU where the backend has no GPU block encoder."""
    return "gpu" if choice == "gpu" and call("get_texture_graph_memory")["gpu_block_encoder"] else "cpu"


def compression_sources(text, name=""):
    """What the compressed bakes a log text installs came from, sorted: 'stored', or the encoder that ran."""
    return sorted(line.rstrip().rsplit(", ", 1)[1].rstrip(")") for line in text.splitlines()
                  if f"Texture graph compression: '{name}" in line and " as format_" in line)


def sampled_families():
    """The block families the device samples; the first is the one automatic takes."""
    return call("get_texture_graph_memory")["sampled_block_families"]


def section_bake_format():
    """One version of each bake is on the GPU (doc/editor/graph_texture.md "Bake format"): the scene's
    property switches it without a bake, a shown graph is uncompressed, an edit's uncompressed bake
    leaves the GPU when a save has stored it, and what reads a released bake gets it back. The scene's
    Compressed Bake Family switches the block formats, each family with its own stored blocks."""
    S = "bake-format"
    TMP_DIR.mkdir(parents=True, exist_ok=True)
    scene_name = _get_scene_name()
    name = f"bake_format_{os.getpid()}"
    path = TMP_DIR / f"{name}.glb"
    asset_path = TMP_DIR / f"{name}.erhe_editor"
    graph_name = f"Bake Format {os.getpid()}"
    original_material, mesh_node = mesh_used_material(scene_name)
    show_graph_window(False)

    def settled():
        status = call("get_async_status")
        return status["idle"], status

    def settle_bakes():
        """Idle in five frames in a row: an edit is evaluated the frame after its operation."""
        idle = 0
        for _ in range(6000):
            idle = idle + 1 if settled()[0] else 0
            if idle == 5:
                return True
            wait_frames(1)
        return False

    def entry(scene):
        check(S, "the bakes settle", settle_bakes())
        return next((g for g in call("get_texture_graph_memory")["graphs"] if g["scene"] == scene and g["graph_texture"] == graph_name), {})

    def log_mark():
        return LOG_PATH.stat().st_size

    def log_since(start):
        with open(LOG_PATH, "rb") as handle:
            handle.seek(start)
            return handle.read().decode("utf-8", errors="replace")


    def load(scene, scene_path):
        mutate("load_scene", {"path": str(scene_path)})
        check(S, f"{scene} loads", wait_for_scene(scene))
        return entry(scene)

    def material(scene, material_name=None):
        return call("get_material_details", {"scene_name": scene, "material_name": material_name or original_material})

    families = sampled_families()
    check(S, "the device samples a block family", bool(families))
    if not families:
        return

    def policy_of(family):
        return {slot: COMPRESSION_POLICY[family][slot] for slot in ("base_color", "normal", "metallic_roughness")}

    def count_encoded(text):
        """(blocks from the store, encoded blocks) of a log text."""
        sources = compression_sources(text)
        return sources.count("stored"), len(sources) - sources.count("stored")

    def slots_of(scene):
        samplers = material(scene).get("texture_samplers", {})
        return {slot: samplers.get(slot, {}).get("texture_format") for slot in ("base_color", "normal", "metallic_roughness")}

    layout_keys = ("normalmap_encoding", "metallic_channel", "roughness_channel", "occlusion_channel")

    def layout_of(scene):
        details = material(scene)
        return {key: details.get(key) for key in layout_keys}

    aabb = call("get_node_details", {"scene_name": scene_name, "node_name": mesh_node}).get("subtree_world_aabb") or {}
    low, high = aabb.get("min", [-0.5] * 3), aabb.get("max", [0.5] * 3)
    center = [(low[i] + high[i]) * 0.5 for i in range(3)]
    extent = max(high[i] - low[i] for i in range(3))
    camera = {"eye": [center[0] + 0.6 * extent, center[1] + 0.5 * extent, center[2] + extent], "target": center, "fov_y_degrees": 50}

    def render(scene, label):
        image = TMP_DIR / f"{name}_{label}.png"
        call("render_scene_image", {"scene": scene, "camera": camera, "width": 320, "height": 240, "output": "png", "path": str(image)})
        return image

    def alone(e):
        return e.get("bake_pending") is False and e.get("intermediate_count") == 0 and e.get("final_count", 0) >= 3

    def set_target(scene):
        mutate("set_texture_graph_target", {"graph_texture": graph_name, "scene_name": scene})

    def bake_serial(scene):
        """Grows at each render of the graph's bakes."""
        set_target(scene)
        return next(n["bake_serial"] for n in get_graph()["nodes"] if n.get("type") == "material_output")

    def target_node(node_type):
        return next(n["id"] for n in get_graph()["nodes"] if n.get("type") == node_type)

    def damage_uncompressed():
        """Zeroes the uncompressed graph_bake items (Item_kind 16)."""
        with contextlib.closing(sqlite3.connect(asset_path)) as connection:
            connection.execute("UPDATE item_payload SET payload = zeroblob(length(payload)) WHERE id IN "
                               "(SELECT id FROM item WHERE kind = 16 AND meta LIKE '%format_8_vec4%')")
            count = connection.total_changes
            connection.commit()
        return count

    mutate("create_graph_texture", {"name": graph_name, "scene_name": scene_name})
    perlin = add_node("perlin")["id"]
    buf = add_node("buffer")["id"]
    normal = add_node("normal_map")["id"]
    mat = add_node("material_output")["id"]
    connect(perlin, 0, buf, 0)
    connect(buf, 0, normal, 0)
    connect(buf, 2, mat, 0)
    connect(normal, 0, mat, 6)
    connect(perlin, 0, mat, 4)
    set_param(mat, {"name": "Format Mat", "size": 256, "assign": True, "material": original_material})
    copy_name = f"{name}_copy"
    try:
        settle_bakes()
        wait_for_save(call, mutate("save_scene", {"scene_name": scene_name, "path": str(path)}))
        settle_bakes()
        plain = load(name, path)
        check(S, "a scene's bakes are uncompressed by default", alone(plain) and plain.get("compressed") is False, str(plain))
        plain_slots, plain_layout, plain_image = slots_of(name), layout_of(name), render(name, "plain")

        check(S, "automatic is BC where the device samples it", plain.get("block_family") == families[0], f"{plain} {families}")
        layouts = []
        serial = bake_serial(name)
        for family in families:
            set_bake_family(name, family)
            start = log_mark()
            set_bake_format(name, "native_compressed")
            packed = entry(name)
            check(S, f"{family}: only the compressed bakes are on the GPU", alone(packed) and packed.get("compressed") is True and
                  packed["final_bytes"] * 3 < plain["final_bytes"], f"{plain} -> {packed}")
            check(S, f"{family}: the slots have the family's formats", packed.get("block_family") == family and slots_of(name) == policy_of(family), f"{packed} {slots_of(name)}")
            check(S, f"{family}: without a bake", bake_serial(name) == serial)
            if family == families[0]:
                stored, encoded = count_encoded(log_since(start))
                check(S, f"{family}: every compressed bake is from the editor asset", stored >= 3 and encoded == 0 and "stored under" not in log_since(start))
            difference = mean_abs_rgb_difference(plain_image, render(name, f"packed_{family}"))
            check(S, f"{family}: the render matches", difference is not None and difference <= COMPRESSION_RENDER_THRESHOLD, f"mean abs difference={difference}")
            layouts.append(layout_of(name))

            set_bake_format(name, "uncompressed")
            back = entry(name)
            check(S, f"{family}, uncompressed again: the same bytes", alone(back) and back.get("compressed") is False and back["final_bytes"] == plain["final_bytes"], str(back))
            check(S, f"{family}, uncompressed again: without a bake", bake_serial(name) == serial)
            check(S, f"{family}, uncompressed again: the slots, the layout and the pixels of before", slots_of(name) == plain_slots and layout_of(name) == plain_layout and
                  render(name, "back").read_bytes() == plain_image.read_bytes())
        check(S, "the material layout is the same in every family", all(layout == layouts[0] for layout in layouts), str(layouts))
        mutate("set_scene_settings", {"scene_name": name, "merge": True, "settings": {"_version": 7, "cache_limit_pc_mib": 2048}})
        kept = call("get_scene_settings", {"scene_name": name})
        check(S, "a merge of an older version keeps the family", f'"graph_bake_block_family": "{families[-1]}"' in json.dumps(kept), json.dumps(kept)[:400])
        set_bake_encoder(name, "cpu")
        mutate("set_scene_settings", {"scene_name": name, "merge": True, "settings": {"_version": 8, "graph_bake_block_family": "automatic"}})
        check(S, "a merge of an older version keeps the encoder", entry(name).get("bake_encoder") == "cpu")
        set_bake_encoder(name, "gpu")
        packed_slots = policy_of(families[0])

        # The window shows the graph uncompressed.
        set_bake_format(name, "native_compressed")
        entry(name)
        set_target(name)
        show_graph_window(True)
        shown = entry(name)
        check(S, "a shown graph is uncompressed", shown.get("shown") is True and shown.get("compressed") is False and slots_of(name) == plain_slots, str(shown))
        show_graph_window(False)
        hidden = entry(name)
        check(S, "hidden, it takes the compressed bakes again", alone(hidden) and hidden.get("compressed") is True and slots_of(name) == packed_slots, str(hidden))

        # A save to another file stores the released bakes there.
        copy_path = TMP_DIR / f"{copy_name}.glb"
        wait_for_save(call, mutate("save_scene", {"scene_name": name, "path": str(copy_path)}))
        settle_bakes()

        def keys_of(asset):
            with contextlib.closing(sqlite3.connect(f"file:{asset}?mode=ro", uri=True)) as connection:
                return {row[0].hex() for row in connection.execute("SELECT key FROM item WHERE kind = 16")}
        check(S, "a save to another file stores the released bakes", keys_of(TMP_DIR / f"{copy_name}.erhe_editor") == keys_of(asset_path))

        # Another material: the former one gets the uncompressed bakes and its layout back.
        mat_node = target_node("material_output")
        set_param(mat_node, {"material": "Bake Format No Material"})
        entry(name)
        check(S, "a change of the material restores the former one", slots_of(name) == plain_slots and layout_of(name) == plain_layout,
              f"{slots_of(name)} {layout_of(name)}")
        set_param(mat_node, {"material": original_material})
        again = entry(name)
        check(S, "and the change back compresses", again.get("compressed") is True and slots_of(name) == packed_slots, str(again))

        # An edit bakes; its uncompressed bakes stay until a save stored them.
        set_param(target_node("perlin"), {"scale_x": 11.0})
        edited = entry(name)
        check(S, "an edit's bakes are compressed, the unstored uncompressed ones stay", edited.get("compressed") is True and edited.get("intermediate_count") == 3, str(edited))
        wait_for_save(call, mutate("save_scene", {"scene_name": name, "path": str(path)}))
        saved = entry(name)
        check(S, "the save releases them", alone(saved) and saved.get("compressed") is True, str(saved))
        edited_image = render(name, "edited")
        check(S, "the edited scene closes", close_scene_and_wait(name))

        start = log_mark()
        loaded = load(name, path)
        check(S, "a load keeps the format and shows compressed bakes alone", alone(loaded) and loaded.get("compressed") is True, str(loaded))
        check(S, "it uploads no uncompressed bake and compresses none", "Texture graph compression:" not in log_since(start) and
              f"Texture graph '{graph_name}': the bakes of 1 output node(s) are from the editor asset" in log_since(start))
        check(S, "with the pixels of before the load", render(name, "loaded").read_bytes() == edited_image.read_bytes())

        # A choice the device lacks is the family it samples.
        for family in [family for family in COMPRESSION_POLICY if family not in families]:
            set_bake_family(name, family)
            lacking = entry(name)
            check(S, f"{family}, which the device lacks, is {families[0]}", lacking.get("block_family") == families[0] and slots_of(name) == packed_slots, str(lacking))
        # The family switch of a compressed scene: a save stores the new family beside the former one.
        if len(families) > 1:
            first, other = families[:2]
            first_layout = layout_of(name)

            def switch(label, family, from_store):
                serial = bake_serial(name)
                start = log_mark()
                set_bake_family(name, family)
                switched = entry(name)
                stored, encoded = count_encoded(log_since(start))
                check(S, f"{label}: the slots have its formats, alone on the GPU, without a bake", alone(switched) and switched.get("compressed") is True and
                      slots_of(name) == policy_of(family) and bake_serial(name) == serial, f"{switched} {slots_of(name)}")
                check(S, f"{label}: the material layout stays", layout_of(name) == first_layout, f"{first_layout} {layout_of(name)}")
                check(S, f"{label}: " + ("every block is stored" if from_store else "the blocks are encoded"),
                      (encoded == 0 and stored >= 3) if from_store else (stored == 0 and encoded >= 3), f"stored {stored} encoded {encoded}")

            before_switch = keys_of(asset_path)
            switch(f"switch to {other}", other, False)
            difference = mean_abs_rgb_difference(edited_image, render(name, "switched"))
            check(S, f"switch to {other}: the render matches", difference is not None and difference <= COMPRESSION_RENDER_THRESHOLD, f"mean abs difference={difference}")
            wait_for_save(call, mutate("save_scene", {"scene_name": name, "path": str(path)}))
            entry(name)
            check(S, f"a save adds the {other} blocks", keys_of(asset_path) > before_switch and len(keys_of(asset_path)) >= len(before_switch) + 3,
                  f"{len(before_switch)} -> {len(keys_of(asset_path))}")
            switch(f"switch back to {first}", first, True)
            check(S, f"switch back to {first}: the pixels of before", render(name, "switched_back").read_bytes() == edited_image.read_bytes())
            switch(f"second switch to {other}", other, True)
            check(S, "the switched scene closes", close_scene_and_wait(name))
            start = log_mark()
            loaded = load(name, path)
            check(S, f"a load takes the {other} blocks of the saved choice", alone(loaded) and loaded.get("block_family") == other and slots_of(name) == policy_of(other) and
                  "Texture graph compression:" not in log_since(start), f"{loaded} {slots_of(name)}")
        set_bake_family(name, "automatic")
        entry(name)
        check(S, "automatic again", slots_of(name) == packed_slots, str(slots_of(name)))

        # The encoder switch: the items of both choices lie side by side, and the other choice encodes once.
        check(S, "the encoder is gpu by default", entry(name).get("bake_encoder") == "gpu")
        gpu_image, gpu_layout = render(name, "encoder_gpu"), layout_of(name)

        def switch_encoder(label, choice, source):
            serial = bake_serial(name)
            start = log_mark()
            set_bake_encoder(name, choice)
            switched = entry(name)
            sources = compression_sources(log_since(start))
            check(S, f"{label}: the formats and the material layout stay, alone on the GPU, without a bake", alone(switched) and switched.get("compressed") is True and
                  switched.get("bake_encoder") == choice and slots_of(name) == packed_slots and layout_of(name) == gpu_layout and bake_serial(name) == serial, f"{switched} {slots_of(name)}")
            check(S, f"{label}: every compressed bake is from: {source}", len(sources) >= 3 and set(sources) == {source}, str(sources))

        gpu_keys = keys_of(asset_path)
        switch_encoder("encoder cpu", "cpu", "cpu")
        cpu_image = render(name, "encoder_cpu")
        difference = mean_abs_rgb_difference(edited_image, cpu_image)
        check(S, "encoder cpu: the render matches", difference is not None and difference <= COMPRESSION_RENDER_THRESHOLD, f"mean abs difference={difference}")
        wait_for_save(call, mutate("save_scene", {"scene_name": name, "path": str(path)}))
        entry(name)
        check(S, "a save adds the cpu blocks beside the gpu ones", keys_of(asset_path) > gpu_keys and len(keys_of(asset_path)) >= len(gpu_keys) + 3,
              f"{len(gpu_keys)} -> {len(keys_of(asset_path))}")
        switch_encoder("encoder gpu again", "gpu", "stored")
        check(S, "encoder gpu again: the pixels of before", render(name, "encoder_gpu_again").read_bytes() == gpu_image.read_bytes())
        switch_encoder("encoder cpu again", "cpu", "stored")
        check(S, "the cpu scene closes", close_scene_and_wait(name))
        start = log_mark()
        loaded = load(name, path)
        check(S, "a load keeps the encoder and takes its blocks", alone(loaded) and loaded.get("bake_encoder") == "cpu" and slots_of(name) == packed_slots and
              "Texture graph compression:" not in log_since(start) and "encoded as" not in log_since(start), str(loaded))
        check(S, "with the pixels of the cpu blocks", render(name, "encoder_cpu_loaded").read_bytes() == cpu_image.read_bytes())
        # The store task encodes with the choice too: the bakes of an uncompressed scene.
        set_bake_format(name, "uncompressed")
        entry(name)
        set_target(name)
        set_param(target_node("perlin"), {"scale_x": 12.0})
        entry(name)
        for choice in ("cpu", "gpu"):
            set_bake_encoder(name, choice)
            start = log_mark()
            wait_for_save(call, mutate("save_scene", {"scene_name": name, "path": str(path)}))
            entry(name)
            lines = [line.rstrip() for line in log_since(start).splitlines() if "Texture graph bake '" in line and "' encoded as " in line]
            check(S, f"a save of an uncompressed {choice} scene encodes with {encoder_of(choice)}", len(lines) >= 3 and all(line.endswith(f", {encoder_of(choice)})") for line in lines), str(lines))
        edited_image = render(name, "encoder_edited")
        set_bake_format(name, "native_compressed")
        entry(name)

        # The uncompressed items are gone: the switch bakes.
        check(S, "the uncompressed items are damaged", damage_uncompressed() > 0)
        serial = bake_serial(name)
        set_bake_format(name, "uncompressed")
        rebaked = entry(name)
        check(S, "a switch without a readable stored bake bakes it", bake_serial(name) > serial and alone(rebaked) and rebaked.get("compressed") is False and slots_of(name) == plain_slots, str(rebaked))
        difference = mean_abs_rgb_difference(edited_image, render(name, "rebaked"))
        check(S, "with the edit's pixels", difference is not None and difference <= COMPRESSION_RENDER_THRESHOLD, f"mean abs difference={difference}")
        if len(families) > 1:
            wait_for_save(call, mutate("save_scene", {"scene_name": name, "path": str(path)}))
            entry(name)
            set_bake_format(name, "native_compressed")
            released = entry(name)
            check(S, "the bakes are stored again", alone(released) and released.get("compressed") is True, str(released))
            check(S, "the uncompressed items are damaged again", damage_uncompressed() > 0)
            serial = bake_serial(name)
            set_bake_family(name, families[1])
            switched = entry(name)
            check(S, "a family switch without a readable stored bake bakes it", bake_serial(name) > serial and switched.get("compressed") is True and
                  slots_of(name) == policy_of(families[1]), f"{switched} {slots_of(name)}")
        check(S, "the last copy closes", close_scene_and_wait(name))
    finally:
        call("set_texture_graph_target", {"graph_texture": graph_name, "scene_name": scene_name})
        mutate("texture_graph_remove_node", {"node_id": mat})
        show_graph_window(True)


SDF_RENDER_MESH = "SDF Render Mesh"
SDF_LOOP_MATERIAL = "SDF Loop Material"
SDF_RENAMED_MESH = "SDF Renamed Mesh"


def sdf_render_entry(node_id):
    node = node_by_id(get_graph(), node_id)
    return (node or {}).get("sdf_render", {})


def geometry(tool, args):
    return call(tool, args)


def graph_mesh_entry(scene):
    for entry in call("get_graph_meshes", {"scene_name": scene}).get("graph_meshes", []):
        if entry["name"] == SDF_RENDER_MESH:
            return entry
    return None


def graph_mesh_publications(scene):
    entry = graph_mesh_entry(scene)
    return None if (entry is None) else {output["name"] for output in entry.get("sdf_function_outputs", [])}


def wait_publication(scene, condition, timeout_s=120.0):
    """Frames until the Graph Mesh's published names meet the condition (None: no Graph Mesh)."""
    call("get_geometry_graph", timeout=600)  # the evaluation barrier
    deadline = time.monotonic() + timeout_s
    names = graph_mesh_publications(scene)
    while not condition(names) and (time.monotonic() < deadline):
        wait_frames(1)
        names = graph_mesh_publications(scene)
    return names


def wait_sdf_render(node_id, condition, timeout_s=120.0):
    """Frames until the node's sdf_render entry meets the condition; the message reaches it a frame after the publication."""
    deadline = time.monotonic() + timeout_s
    entry = sdf_render_entry(node_id)
    while not condition(entry) and (time.monotonic() < deadline):
        wait_frames(1)
        entry = sdf_render_entry(node_id)
    settle()
    return sdf_render_entry(node_id)


def gray_image(node_id, name, size=64, output_slot=0):
    path = TMP_DIR / name
    export_png(node_id, path, size=size, output_slot=output_slot)
    return decode_png(path)


def sdf_render_center(node_id, name):
    w, h, ch, buf = gray_image(node_id, name, size=8)
    return pixel(w, ch, buf, w // 2, h // 2)[0]


def program_count():
    return get_graph().get("program_count", -1)


def section_sdf_render():
    """sdf_render renders a function a Graph Mesh publishes (doc/editor/texture_graph.md "SDF render node"):
    the height of a sphere against its analytic value, a float edit in the geometry graph changes the image
    with no new program, a topology edit re-emits, two functions in one program, removal and undo of the
    node and of the Graph Mesh, a rename to the wanted name, and a scene close that leaves nothing alive,
    also with a Graph Mesh -> material -> Graph Texture -> sdf_render -> Graph Mesh loop."""
    S = "sdf-render"
    TMP_DIR.mkdir(parents=True, exist_ok=True)
    before = {scene["name"] for scene in call("list_scenes")["scenes"]}
    mutate("create_scene")
    deadline = time.monotonic() + 300.0
    scene = None
    while (scene is None) and (time.monotonic() < deadline):
        added = [s["name"] for s in call("list_scenes")["scenes"] if s["name"] not in before]
        scene = added[0] if added else None
        if scene is None:
            wait_frames(1)
    check(S, "create_scene opens a scene", scene is not None)
    if scene is None:
        return

    # The node first: the Graph Mesh arrives after it and resolves through the message.
    mutate("create_graph_texture", {"name": "SDF Render Texture", "scene_name": scene})
    render = add_node("sdf_render")
    r1 = render["id"]
    check(S, "sdf_render: no input, outputs f, rgb, f",
          (value_types(render["inputs"]) == []) and (value_types(render["outputs"]) == ["f", "rgb", "f"]), str(render))
    check(S, "a palette node flips v", params_of(r1).get("flip_v") is True, str(params_of(r1)))
    set_param(r1, {"graph_mesh": SDF_RENDER_MESH, "output": "shape"})
    entry = sdf_render_entry(r1)
    check(S, "before the Graph Mesh exists the node is missing", entry.get("state") == "missing", str(entry))

    mutate("create_graph_mesh", {"name": SDF_RENDER_MESH, "scene_name": scene})
    call("set_geometry_graph_target", {"graph_mesh": SDF_RENDER_MESH, "scene_name": scene})
    sphere = geometry("geometry_graph_add_node", {"type": "sdf3d_sphere"})["id"]
    out1 = geometry("geometry_graph_add_node", {"type": "sdf_function_output"})["id"]
    geometry("geometry_graph_set_parameter", {"node_id": out1, "parameters": {"name": "shape"}})
    geometry("geometry_graph_connect", {"source_node_id": sphere, "source_slot": 0, "sink_node_id": out1, "sink_slot": 0})
    names = wait_publication(scene, lambda n: (n is not None) and ("shape" in n))
    check(S, "the Graph Mesh publishes 'shape'", (names is not None) and ("shape" in names), str(names))
    call("set_texture_graph_target", {"graph_texture": "SDF Render Texture", "scene_name": scene})
    entry = wait_sdf_render(r1, lambda e: e.get("state") == "rendering")
    check(S, "the Graph Mesh that arrives later resolves through the message", (entry.get("state") == "rendering") and entry.get("graph_mesh_resolved"), str(entry))

    # Height: a sphere of radius 0.4 at the origin seen from z = 1: sqrt(r^2 - x^2 - y^2).
    size = 64
    w, h, ch, buf = gray_image(r1, "sdf_render_height.png", size=size)
    worst = 0
    for (px, py) in ((32, 32), (40, 32), (32, 20), (44, 44), (20, 40), (2, 2), (60, 33)):
        x = ((px + 0.5) / size) - 0.5
        y = ((py + 0.5) / size) - 0.5
        expected = math.sqrt(max(0.0, (0.4 * 0.4) - (x * x) - (y * y)))
        actual = pixel(w, ch, buf, px, py)[0]
        error = abs(actual - (expected * 255.0))
        worst = max(worst, error)
        if error > 3.0:
            print(f"  height at ({px}, {py}): {actual} expected {expected * 255.0:.1f}")
    check(S, "the sphere's height matches sqrt(r^2 - x^2 - y^2) within 3/255", worst <= 3.0, f"worst={worst:.1f}")
    export_png(r1, TMP_DIR / "sdf_render_normal.png", size=256, output_slot=1)
    nw, nh, nch, nbuf = gray_image(r1, "sdf_render_normal_64.png", size=size, output_slot=1)
    center_normal = pixel(nw, nch, nbuf, 32, 32)[:3]
    check(S, "the normal at the sphere's top is Material Maker's (0.5, 0.5, 0)",
          all(abs(center_normal[i] - [128, 128, 0][i]) <= 6 for i in range(3)), f"normal={center_normal}")

    settle()
    count_before = program_count()
    hash_before = sdf_render_entry(r1).get("source_hash")
    geometry("geometry_graph_set_parameter", {"node_id": sphere, "parameters": {"r": 0.3}})
    call("get_geometry_graph", timeout=600)
    deadline = time.monotonic() + 120.0
    # The center texel of an 8 x 8 export is at x = y = 1/16.
    sphere_center = 255.0 * math.sqrt((0.3 * 0.3) - (2.0 * (1.0 / 16.0) ** 2))
    center = sdf_render_center(r1, "sdf_render_r03.png")
    while (abs(center - sphere_center) > 3) and (time.monotonic() < deadline):
        wait_frames(1)
        center = sdf_render_center(r1, "sdf_render_r03.png")
    settle()
    check(S, "a radius edit in the geometry graph changes the height (radius 0.3)", abs(center - sphere_center) <= 3, f"center={center} expected={sphere_center:.1f}")
    entry = sdf_render_entry(r1)
    check(S, "a radius edit keeps the emitted source", entry.get("source_hash") == hash_before, f"{hash_before} -> {entry.get('source_hash')}")
    check(S, "a radius edit compiles no new program", program_count() == count_before, f"{count_before} -> {program_count()}")

    box = geometry("geometry_graph_add_node", {"type": "sdf3d_box"})["id"]
    geometry("geometry_graph_disconnect", {"source_node_id": sphere, "source_slot": 0, "sink_node_id": out1, "sink_slot": 0})
    geometry("geometry_graph_connect", {"source_node_id": box, "source_slot": 0, "sink_node_id": out1, "sink_slot": 0})
    call("get_geometry_graph", timeout=600)
    entry = wait_sdf_render(r1, lambda e: (e.get("state") == "rendering") and (e.get("source_hash") != hash_before))
    check(S, "a topology edit re-emits the source", (entry.get("state") == "rendering") and (entry.get("source_hash") != hash_before), str(entry))
    center = sdf_render_center(r1, "sdf_render_box.png")
    check(S, "the box's height is its size z (0.25)", abs(center - 64) <= 3, f"center={center}")
    check(S, "a topology edit compiles a new program", program_count() > count_before, f"{count_before} -> {program_count()}")

    # Two functions in one program: the sphere under 'shape2' plus the box, summed.
    out2 = geometry("geometry_graph_add_node", {"type": "sdf_function_output"})["id"]
    geometry("geometry_graph_set_parameter", {"node_id": out2, "parameters": {"name": "shape2"}})
    geometry("geometry_graph_connect", {"source_node_id": sphere, "source_slot": 0, "sink_node_id": out2, "sink_slot": 0})
    wait_publication(scene, lambda n: (n is not None) and ("shape2" in n))
    r2 = add_node("sdf_render")["id"]
    set_param(r2, {"graph_mesh": SDF_RENDER_MESH, "output": "shape2"})
    add = add_node("math")["id"]
    connect(r1, 0, add, 0)
    connect(r2, 0, add, 1)
    entry2 = wait_sdf_render(r2, lambda e: e.get("state") == "rendering")
    check(S, "the second node renders its function", entry2.get("state") == "rendering", str(entry2))
    add_node_json = node_by_id(get_graph(), add)
    check(S, "a program with two functions composes", (add_node_json or {}).get("composable") is True, str(add_node_json))
    center = sdf_render_center(add, "sdf_render_sum.png")
    check(S, "the sum of the box's and the sphere's heights", abs(center - (64.0 + sphere_center)) <= 4, f"center={center} expected={64.0 + sphere_center:.1f}")

    remove_error = None
    try:
        mutate("texture_graph_remove_node", {"node_id": r2})
    except RuntimeError as error:
        remove_error = str(error)
    check(S, "the second node is removed", remove_error is None, str(remove_error))
    undo()
    entry2 = wait_sdf_render(r2, lambda e: e.get("state") == "rendering")
    check(S, "undoing the node's removal renders its function again", entry2.get("state") == "rendering", str(entry2))

    mutate("delete_nodes", {"scene_name": scene, "names": [SDF_RENDER_MESH]})
    wait_publication(scene, lambda n: n is None)
    entry = wait_sdf_render(r1, lambda e: e.get("state") == "missing")
    check(S, "deleting the Graph Mesh drops it from the node", (entry.get("state") == "missing") and not entry.get("graph_mesh_resolved"), str(entry))
    error = call_expect_error("texture_graph_export_png", {"node_id": r1, "path": str(TMP_DIR / "sdf_render_none.png"), "width": 8, "height": 8})
    check(S, "a node without its Graph Mesh has no composable output", error is not None, str(error))
    check(S, "the node keeps the Graph Mesh's name", params_of(r1).get("graph_mesh") == SDF_RENDER_MESH, str(params_of(r1)))
    undo()
    wait_publication(scene, lambda n: (n is not None) and ("shape" in n))
    entry = wait_sdf_render(r1, lambda e: e.get("state") == "rendering")
    check(S, "undoing the deletion resolves the Graph Mesh again", (entry.get("state") == "rendering") and entry.get("graph_mesh_resolved"), str(entry))
    center = sdf_render_center(r1, "sdf_render_undo.png")
    check(S, "after the undo the box renders again", abs(center - 64) <= 3, f"center={center}")

    # A Graph Mesh renamed to the name a node waits for resolves with no publication change; the held one follows.
    r3 = add_node("sdf_render")["id"]
    set_param(r3, {"graph_mesh": SDF_RENAMED_MESH, "output": "shape"})
    entry3 = wait_sdf_render(r3, lambda e: e.get("state") == "missing")
    check(S, "a node waiting for another name is missing", entry3.get("state") == "missing", str(entry3))
    mesh_id = (graph_mesh_entry(scene) or {}).get("id")
    mutate("set_item_property", {"scene_name": scene, "item_id": mesh_id, "property": "name", "value": SDF_RENAMED_MESH})
    entry3 = wait_sdf_render(r3, lambda e: e.get("state") == "rendering")
    check(S, "renaming the Graph Mesh to the wanted name resolves the waiting node", entry3.get("state") == "rendering", str(entry3))
    check(S, "the node holding the Graph Mesh follows the rename", params_of(r1).get("graph_mesh") == SDF_RENAMED_MESH, str(params_of(r1)))
    mutate("set_item_property", {"scene_name": scene, "item_id": mesh_id, "property": "name", "value": SDF_RENDER_MESH})
    wait_frames(2)
    check(S, "renamed back, the nodes follow", (params_of(r1).get("graph_mesh") == SDF_RENDER_MESH) and (params_of(r3).get("graph_mesh") == SDF_RENDER_MESH),
          f"{params_of(r1)} {params_of(r3)}")

    # A Graph Mesh -> material -> Graph Texture -> sdf_render -> Graph Mesh loop: the close below frees it.
    mutate("create_material", {"scene_name": scene, "name": SDF_LOOP_MATERIAL})
    bound = mutate("set_material_texture_source",
                   {"material_name": SDF_LOOP_MATERIAL, "slot": "base_color", "graph_texture": "SDF Render Texture", "scene_name": scene})
    check(S, "the loop material samples the SDF Render Texture", bool(bound) and bound.get("bound"), str(bound))
    call("set_geometry_graph_target", {"graph_mesh": SDF_RENDER_MESH, "scene_name": scene})
    loop_box = geometry("geometry_graph_add_node", {"type": "mesh_box"})["id"]
    loop_output = geometry("geometry_graph_add_node", {"type": "output"})["id"]
    geometry("geometry_graph_set_parameter", {"node_id": loop_output, "parameters": {"material": SDF_LOOP_MATERIAL}})
    geometry("geometry_graph_connect", {"source_node_id": loop_box, "source_slot": 0, "sink_node_id": loop_output, "sink_slot": 0})
    call("get_geometry_graph", timeout=600)
    deadline = time.monotonic() + 120.0
    baked = graph_mesh_entry(scene)
    while ((baked or {}).get("baked_material") != SDF_LOOP_MATERIAL) and (time.monotonic() < deadline):
        wait_frames(1)
        baked = graph_mesh_entry(scene)
    check(S, "the Graph Mesh bakes with the loop material", (baked or {}).get("baked_material") == SDF_LOOP_MATERIAL, str(baked))
    call("set_texture_graph_target", {"graph_texture": "SDF Render Texture", "scene_name": scene})
    entry = wait_sdf_render(r1, lambda e: (e.get("state") == "rendering") and e.get("graph_mesh_resolved"))
    check(S, "the node in the loop holds the Graph Mesh", (entry.get("state") == "rendering") and entry.get("graph_mesh_resolved"), str(entry))

    leaks_before = log_count("scene-close leak")
    released_before = log_count("tracked items of closed scene")
    check(S, "close_scene closes the scene", close_scene_and_wait(scene))
    deadline = time.monotonic() + 120.0
    while (log_count("tracked items of closed scene") == released_before) and (log_count("scene-close leak") == leaks_before) and (time.monotonic() < deadline):
        wait_frames(10)
    leak_lines = [line for line in LOG_PATH.read_text(encoding="utf-8", errors="replace").splitlines() if "scene-close leak" in line]
    new_leaks = leak_lines[leaks_before:]
    check(S, "the loop's Graph Mesh and Graph Texture do not survive the close",
          not any(("Graph_mesh" in line) or ("Graph_texture" in line) for line in new_leaks), "\n".join(new_leaks[-5:]))
    check(S, "the scene close leaves no item alive", log_count("scene-close leak") == leaks_before, "\n".join(leak_lines[-5:]))
    check(S, "the leak watchdog reports all released", log_count("tracked items of closed scene") > released_before)


def section_generic_arity():
    """Ports that grow (doc/editor/texture_graph.md): a blend at 3 layers renders as three chained
    blends of 1 layer; an arity edit drops the links of the dropped pins and keeps the others, its
    undo restores the links and the dropped parameter values, its redo drops them again; the arity is
    no parameter edit; a save and load keeps the arity, the parameters and the links."""
    global _scene_name_cache
    S = "generic-arity"
    types = {t["type"]: t for t in call("texture_graph_list_node_types")["types"]}
    check(S, "blend lists its largest arity", types.get("blend", {}).get("max_arity") == 15, str(types.get("blend", {}).get("max_arity")))
    check(S, "a node without ports that grow lists none", "max_arity" not in types.get("perlin", {"max_arity": 0}))

    fresh_graph()
    graph_name = call("get_texture_graph").get("graph_texture_name")
    colors = [[0.2, 0.4, 0.6, 1.0], [0.9, 0.1, 0.1, 1.0], [0.1, 0.9, 0.1, 1.0], [0.1, 0.1, 0.9, 1.0]]
    uniforms = []
    for color in colors:
        uniform = add_node("uniform")["id"]
        set_param(uniform, {"color": color})
        uniforms.append(uniform)
    layered = add_node("blend")
    check(S, "a new blend has arity 1", (layered.get("arity") == 1) and (layered.get("max_arity") == 15) and (len(layered["inputs"]) == 3), str(layered.get("arity")))
    layered = layered["id"]
    grown = call("texture_graph_set_arity", {"node_id": layered, "arity": 3})
    check(S, "arity 3 gives b and three l, a pairs",
          [pin.get("name") for pin in grown["inputs"]] == ["b", "l1", "a1", "l2", "a2", "l3", "a3"], str([pin.get("name") for pin in grown["inputs"]]))
    check(S, "arity 3 gives three parameter sets", all(f"amount{i}" in grown["parameters"] for i in (1, 2, 3)) and (grown["parameters"].get("arity") == 3),
          str(grown["parameters"]))
    set_param(layered, {"blend_type2": 2, "amount3": 0.75})
    connect(uniforms[0], 0, layered, 0)
    connect(uniforms[1], 0, layered, 1)
    connect(uniforms[2], 0, layered, 3)
    connect(uniforms[3], 0, layered, 5)
    downstream = add_node("invert")["id"]
    connect(layered, 0, downstream, 0)

    # The same blend as three chained one-layer blends.
    chain = []
    previous = uniforms[0]
    for index, parameters in enumerate(({}, {"blend_type1": 2}, {"amount1": 0.75})):
        node = add_node("blend")["id"]
        if parameters:
            set_param(node, parameters)
        connect(previous, 0, node, 0)
        connect(uniforms[index + 1], 0, node, 1)
        chain.append(node)
        previous = node
    layered_pixel = export_center(layered, "generic_arity_layered")
    chained_pixel = export_center(chain[-1], "generic_arity_chained")
    check(S, "blend at 3 layers renders as three chained blends",
          all(abs(a - b) <= 1 for a, b in zip(layered_pixel, chained_pixel)), f"layered={layered_pixel} chained={chained_pixel}")
    check(S, "the blend differs from its background", layered_pixel != export_center(uniforms[0], "generic_arity_background"), str(layered_pixel))

    def node_links(node_id):
        return sorted((link["source_node_id"], link["source_slot"], link["sink_node_id"], link["sink_slot"])
                      for link in get_graph()["links"] if node_id in (link["source_node_id"], link["sink_node_id"]))

    links_at_3 = node_links(layered)
    refused = call_expect_error("texture_graph_set_parameter", {"node_id": layered, "parameters": {"arity": 2}})
    check(S, "the arity is no parameter edit", (refused is not None) and ("texture_graph_set_arity" in refused), str(refused))
    depth = undo_depth()
    shrunk = call("texture_graph_set_arity", {"node_id": layered, "arity": 2})
    check(S, "the arity edit is one undo step", undo_depth() == depth + 1, f"{depth} -> {undo_depth()}")
    check(S, "arity 2 drops l3 and a3", [pin.get("name") for pin in shrunk["inputs"]] == ["b", "l1", "a1", "l2", "a2"], str(shrunk["inputs"]))
    check(S, "arity 2 drops the parameters of index 3", "amount3" not in shrunk["parameters"], str(shrunk["parameters"]))
    expected_at_2 = sorted(link for link in links_at_3 if link != (uniforms[3], 0, layered, 5))
    check(S, "arity 2 drops the link of l3 and keeps the others", node_links(layered) == expected_at_2, f"{node_links(layered)} expected {expected_at_2}")
    undo()
    restored = node_by_id(get_graph(), layered)
    check(S, "undo restores arity 3", (restored or {}).get("arity") == 3, str((restored or {}).get("arity")))
    check(S, "undo restores the link of l3", node_links(layered) == links_at_3, f"{node_links(layered)} expected {links_at_3}")
    check(S, "undo restores the dropped parameter value", approx((restored or {}).get("parameters", {}).get("amount3", 0.0), 0.75),
          str((restored or {}).get("parameters")))
    redo()
    check(S, "redo drops the link of l3 again", node_links(layered) == expected_at_2, f"{node_links(layered)} expected {expected_at_2}")
    undo()
    check(S, "a second undo restores the links again", node_links(layered) == links_at_3, str(node_links(layered)))
    check(S, "an arity above the largest is refused", call_expect_error("texture_graph_set_arity", {"node_id": layered, "arity": 16}) is not None)
    check(S, "a node without ports that grow refuses an arity", call_expect_error("texture_graph_set_arity", {"node_id": downstream, "arity": 2}) is not None)

    # Save and load: the arity is in the node's parameters, absent at arity 1.
    scene_name = _get_scene_name()
    TMP_DIR.mkdir(parents=True, exist_ok=True)
    scene_path = TMP_DIR / "generic_arity.glb"
    wait_for_save(call, mutate("save_scene", {"scene_name": scene_name, "path": str(scene_path)}))
    check(S, "save wrote the scene file", scene_path.is_file(), str(scene_path))
    if not scene_path.is_file():
        return
    saved = next((g for g in read_glb_json(scene_path).get("extensions", {}).get("ERHE_node_graphs", {}).get("graph_textures", [])
                  if g.get("name") == graph_name), None)
    saved_nodes = (saved or {}).get("graph", {}).get("nodes", [])
    saved_blends = [node for node in saved_nodes if node.get("type") == "blend"]
    check(S, "the file writes arity 3 for the layered blend and no arity at arity 1",
          sorted(node.get("parameters", {}).get("arity", 1) for node in saved_blends) == [1, 1, 1, 3]
          and sum(1 for node in saved_blends if "arity" in node.get("parameters", {})) == 1, str([n.get("parameters") for n in saved_blends]))
    mutate("load_scene", {"path": str(scene_path)})
    check(S, "the scene loads", wait_for_scene("generic_arity"))
    call("set_texture_graph_target", {"graph_texture": graph_name, "scene_name": "generic_arity"})
    loaded = get_graph()
    loaded_layered = next((node for node in loaded["nodes"] if (node.get("type") == "blend") and (node.get("arity") == 3)), None)
    check(S, "the loaded blend has arity 3", loaded_layered is not None, str([n.get("arity") for n in loaded["nodes"]]))
    if loaded_layered is not None:
        loaded_links = [link for link in loaded["links"] if link["sink_node_id"] == loaded_layered["id"]]
        check(S, "the loaded blend keeps its four input links", sorted(link["sink_slot"] for link in loaded_links) == [0, 1, 3, 5], str(loaded_links))
        check(S, "the loaded blend keeps its parameters",
              (loaded_layered["parameters"].get("blend_type2") == 2) and approx(loaded_layered["parameters"].get("amount3", 0.0), 0.75),
              str(loaded_layered["parameters"]))
        check(S, "the loaded blend renders as before",
              all(abs(a - b) <= 1 for a, b in zip(export_center(loaded_layered["id"], "generic_arity_loaded"), layered_pixel)))
    check(S, "the loaded scene closes", close_scene_and_wait("generic_arity"))
    call("set_texture_graph_target", {"graph_texture": graph_name, "scene_name": scene_name})


# The block format of each material slot per block family: decision D2 of
# doc/plans/mango_texture_compression.md (doc/editor/graph_texture.md "Compressed bakes").
COMPRESSION_POLICY = {
    "bc": {
        "base_color": "format_bc7_srgb", "emissive": "format_bc7_srgb", "normal": "format_bc5_unorm",
        "metallic_roughness": "format_bc5_unorm", "occlusion": "format_bc4_unorm",
    },
    "astc_4x4": {
        "base_color": "format_astc_4x4_srgb", "emissive": "format_astc_4x4_srgb", "normal": "format_astc_4x4_unorm",
        "metallic_roughness": "format_astc_4x4_unorm", "occlusion": "format_astc_4x4_unorm",
    },
}
UNCOMPRESSED_FORMAT = "format_8_vec4_unorm"
# The uncompressed bake of a color slot stores the sRGB-encoded graph values in an sRGB format
# (doc/editor/texture_graph.md "Color encoding").
UNCOMPRESSED_COLOR_FORMAT = "format_8_vec4_srgb"
# Mean absolute RGB difference (0..255) a compressed render may have against the uncompressed one.
COMPRESSION_RENDER_THRESHOLD = 3.0


def wait_until(probe, timeout_s=60.0):
    """Loop on probe() -> (done, value), one editor frame per attempt, until done or timeout."""
    deadline = time.monotonic() + timeout_s
    done, value = probe()
    while not done and time.monotonic() < deadline:
        call("wait_frames", {"frames": 1})
        done, value = probe()
    return done, value


def mesh_used_material(scene_name):
    """(material name, mesh node name) of a material a mesh of the scene uses; ("", "") when none."""
    for node in call("get_scene_nodes", {"scene_name": scene_name}).get("nodes", []):
        if node.get("type") != "Mesh":
            continue
        details = call("get_node_details", {"scene_name": scene_name, "node_name": node["name"]})
        for name in (details.get("mesh") or {}).get("materials", []):
            if name and name != "(none)":
                return name, node["name"]
    return "", ""


def mean_abs_rgb_difference(path_a, path_b):
    wa, ha, ca, buf_a = decode_png(pathlib.Path(path_a))
    wb, hb, cb, buf_b = decode_png(pathlib.Path(path_b))
    if (wa, ha) != (wb, hb):
        return None
    total = 0
    for y in range(ha):
        for x in range(wa):
            pa = pixel(wa, ca, buf_a, x, y)
            pb = pixel(wb, cb, buf_b, x, y)
            total += abs(pa[0] - pb[0]) + abs(pa[1] - pb[1]) + abs(pa[2] - pb[2])
    return total / float(wa * ha * 3)


def section_compression():
    """Bake compression (doc/editor/graph_texture.md "Compressed bakes"): compress_graph_texture and
    the scene's native_compressed bake format, in each block family the device samples, bind block-compressed bakes in the policy's formats with the material's normal map
    encoding and channels set for them, the render matches the uncompressed one within a threshold,
    and the next edit bakes uncompressed again with the material's settings restored."""
    S = "compression"
    TMP_DIR.mkdir(parents=True, exist_ok=True)
    families = sampled_families()
    check(S, "the device samples a block family", bool(families))
    if not families:
        return
    scene_name = _get_scene_name()
    suffix = os.getpid()  # names unique to this run: scenes of earlier loads keep theirs

    def open_scenes():
        return [s.get("name") for s in call("list_scenes").get("scenes", [])]

    original_material_name, mesh_node = mesh_used_material(scene_name)
    check(S, "a mesh-used material exists", bool(original_material_name), original_material_name)
    if not original_material_name:
        return
    # A material key resolves to the first scene that names it, and scenes earlier sections
    # loaded (also closed ones the asset manager pins) carry copies of this scene's materials.
    material_name = f"Compression Smoke Material {suffix}"
    material_id = call("get_material_details", {"scene_name": scene_name, "material_name": original_material_name}).get("id")
    mutate("set_item_property", {"item_id": material_id, "property": "name", "value": material_name})
    renamed, _ = wait_until(lambda: (any(m.get("name") == material_name for m in call("get_scene_materials", {"scene_name": scene_name}).get("materials", [])), None))
    check(S, "the material takes a name unique to this run", renamed, material_name)
    if not renamed:
        return
    # Frame the mesh so its textured surface fills most of the image.
    aabb = call("get_node_details", {"scene_name": scene_name, "node_name": mesh_node}).get("subtree_world_aabb") or {}
    low  = aabb.get("min", [-0.5, -0.5, -0.5])
    high = aabb.get("max", [0.5, 0.5, 0.5])
    center = [(low[i] + high[i]) * 0.5 for i in range(3)]
    extent = max(high[i] - low[i] for i in range(3))
    camera = {"eye": [center[0] + 0.6 * extent, center[1] + 0.5 * extent, center[2] + 1.0 * extent], "target": center, "fov_y_degrees": 50}

    graph_name = f"Compression Smoke {suffix}"
    mutate("create_graph_texture", {"name": graph_name, "scene_name": scene_name})
    mat = add_node("material_output")["id"]
    perlin = add_node("perlin")["id"]
    colorize = add_node("colorize")["id"]
    set_param(colorize, {"gradient": {"interpolation": 1, "stops": [
        {"pos": 0.0, "color": [0.1, 0.2, 0.5, 1.0]},
        {"pos": 1.0, "color": [0.9, 0.6, 0.2, 1.0]}]}})
    connect(perlin, 0, colorize, 0)
    connect(colorize, 0, mat, 0)          # albedo
    connect(add_node("shape")["id"], 0, mat, 4)    # roughness
    connect(add_node("bricks")["id"], 0, mat, 2)   # metallic
    connect(add_node("voronoi")["id"], 0, mat, 8)  # occlusion
    perlin2 = add_node("perlin")["id"]
    nmap = add_node("normal_map")["id"]
    connect(perlin2, 0, nmap, 0)
    connect(nmap, 0, mat, 6)              # normal
    material_parameters = {"name": "Compression Mat", "size": 256, "assign": True, "material": material_name}
    set_param(mat, material_parameters)
    # Before the first compression: an edit of the settings leaves compression, which would decompress
    # the material mid-flight and is not what this section tests.
    mip_color = {"filter": "kaiser", "lobes": 2.5, "kaiser_alpha": 5.25}
    set_param(mat, {"mip_filter": {"color": mip_color}, "normal_variance_roughness": 0.75})

    slots = ("base_color", "normal", "metallic_roughness", "occlusion")

    def details(scene):
        return call("get_material_details", {"scene_name": scene, "material_name": material_name})

    def formats(scene):
        samplers = details(scene).get("texture_samplers", {})
        return {slot: samplers.get(slot, {}).get("texture_format") for slot in slots}

    def wait_formats(scene, expected):
        return wait_until(lambda: (lambda f: (f == expected, f))(formats(scene)))

    def bound_names(scene):
        samplers = details(scene).get("texture_samplers", {})
        return {slot: samplers.get(slot, {}).get("texture_name") for slot in slots}

    # This graph's bakes, not those of another graph bound to the same material earlier.
    own_bakes = {"base_color": "Compression Mat Albedo", "normal": "Compression Mat Normal",
                 "metallic_roughness": "Compression Mat ORM", "occlusion": "Compression Mat ORM"}
    ok, seen = wait_until(lambda: (lambda n: (n == own_bakes, n))(bound_names(scene_name)))
    check(S, "the material slots hold this graph's bakes", ok, f"names={seen}")
    uncompressed = {slot: (UNCOMPRESSED_COLOR_FORMAT if slot in ("base_color", "emissive") else UNCOMPRESSED_FORMAT) for slot in slots}
    ok, seen = wait_formats(scene_name, uncompressed)
    check(S, "edit bakes are uncompressed", ok, f"formats={seen}")
    before = details(scene_name)
    layout_keys = ("normalmap_encoding", "metallic_channel", "roughness_channel", "occlusion_channel")
    original_layout = {key: before.get(key) for key in layout_keys}

    def render(scene, name):
        path = TMP_DIR / f"compression_{name}.png"
        call("render_scene_image", {"scene": scene, "camera": camera, "width": 256, "height": 256, "path": str(path)})
        return path

    def check_render(name, reference, image):
        difference = mean_abs_rgb_difference(reference, image)
        check(S, f"{name}: render matches the uncompressed render", (difference is not None) and (difference <= COMPRESSION_RENDER_THRESHOLD),
              f"mean abs difference={difference} threshold={COMPRESSION_RENDER_THRESHOLD}")
        print(f"  {name}: mean abs RGB difference {difference}")

    def check_compressed(name, scene, family):
        expected = {slot: COMPRESSION_POLICY.get(family, {}).get(slot) for slot in slots}
        ok, seen = wait_formats(scene, expected)
        check(S, f"{name}: each slot has the policy's block format", ok, f"family={family} formats={seen} expected={expected}")
        d = details(scene)
        check(S, f"{name}: normal map encoding reads X/Y from R/G", "(RG)" in str(d.get("normalmap_encoding")), str(d.get("normalmap_encoding")))
        check(S, f"{name}: metallic in R, roughness in G", (d.get("metallic_channel") == "r") and (d.get("roughness_channel") == "g"),
              f"metallic={d.get('metallic_channel')} roughness={d.get('roughness_channel')}")

    def edit_and_check_uncompressed(name, scene):
        set_param(mat_id[0], material_parameters)  # same values: an edit bake of the same image
        ok, seen = wait_formats(scene, uncompressed)
        check(S, f"{name}: the edit bake is uncompressed", ok, f"formats={seen}")
        d = details(scene)
        restored = {key: d.get(key) for key in layout_keys}
        check(S, f"{name}: the edit restores encoding and channels", restored == original_layout, f"restored={restored} original={original_layout}")

    def check_independent_slots(scene, family):
        """Two Output graphs compress two slots of one material: an edit of one restores only the
        settings of its own slot, and binding a compressed graph to another slot kind drops its compression."""
        fix_material = f"Compression Fix Material {suffix}"
        mutate("create_material", {"scene_name": scene, "name": fix_material})

        def make_graph(name, slot, color):
            mutate("create_graph_texture", {"name": name, "scene_name": scene})
            mutate("set_texture_graph_target", {"graph_texture": name, "scene_name": scene})
            uniform = add_node("uniform")["id"]
            output  = add_node("output")["id"]
            set_param(uniform, {"color": color})
            set_param(output, {"name": f"{name} Bake", "size": 256})
            connect(uniform, 0, output, 2)
            mutate("set_material_texture_source", {"material_name": fix_material, "slot": slot, "graph_texture": name, "scene_name": scene})
            return uniform

        def fix_details():
            return call("get_material_details", {"scene_name": scene, "material_name": fix_material})

        def fix_format(slot):
            return fix_details().get("texture_samplers", {}).get(slot, {}).get("texture_format")

        normal_graph = f"Compression Fix Normal {suffix}"
        orm_graph    = f"Compression Fix ORM {suffix}"
        normal_uniform = make_graph(normal_graph, "normal", [0.5, 0.5, 1.0, 1.0])
        make_graph(orm_graph, "metallic_roughness", [0.2, 0.6, 0.9, 1.0])
        ok, _ = wait_until(lambda: (fix_format("normal") == UNCOMPRESSED_FORMAT and fix_format("metallic_roughness") == UNCOMPRESSED_FORMAT, None))
        check(S, "two Output graphs bake into the fix material's normal and metallic-roughness slots", ok)
        before = fix_details()
        original = {key: before.get(key) for key in layout_keys}
        call("compress_graph_texture", {"graph_texture": normal_graph, "scene_name": scene})
        orm_reply = call("compress_graph_texture", {"graph_texture": orm_graph, "scene_name": scene})
        expected = COMPRESSION_POLICY.get(family, {})
        ok, seen = wait_until(lambda: (lambda f: (f == (expected.get("normal"), expected.get("metallic_roughness")), f))((fix_format("normal"), fix_format("metallic_roughness"))))
        check(S, "both Output graphs compressed", ok, f"formats={seen}")

        outputs = [n["id"] for n in get_graph()["nodes"] if n.get("type") == "output"]  # the ORM graph is the target
        check(S, "an Output node has no normal variance parameter", len(outputs) == 1 and "normal_variance_roughness" not in params_of(outputs[0]), str(outputs))
        levels = [texture_level(scene, orm_reply, "metallic_roughness", level) for level in (0, 1, 2)]
        check(S, "an Output graph bound to the metallic-roughness slot has equal levels", levels[0][0] == levels[1][0] == levels[2][0], str([entry[0] for entry in levels]))

        mutate("set_texture_graph_target", {"graph_texture": normal_graph, "scene_name": scene})
        set_param(normal_uniform, {"color": [0.5, 0.5, 1.0, 1.0]})
        ok, seen = wait_until(lambda: (fix_format("normal") == UNCOMPRESSED_FORMAT, fix_format("normal")))
        check(S, "the normal graph's edit bakes uncompressed", ok, f"format={seen}")
        d = fix_details()
        check(S, "the normal graph's edit restores the normal map encoding only (metallic R, roughness G stay)",
              (d.get("normalmap_encoding") == original["normalmap_encoding"]) and (d.get("metallic_channel") == "r") and (d.get("roughness_channel") == "g") and
              (fix_format("metallic_roughness") == expected.get("metallic_roughness")),
              f"encoding={d.get('normalmap_encoding')} metallic={d.get('metallic_channel')} roughness={d.get('roughness_channel')} orm={fix_format('metallic_roughness')}")

        mutate("set_material_texture_source", {"material_name": fix_material, "slot": "base_color", "graph_texture": orm_graph, "scene_name": scene})
        ok, seen = wait_until(lambda: (fix_format("metallic_roughness") == UNCOMPRESSED_FORMAT, fix_format("metallic_roughness")))
        check(S, "binding the compressed graph to another slot kind drops its compression", ok, f"format={seen}")
        d = fix_details()
        check(S, "the dropped compression restores metallic and roughness channels",
              (d.get("metallic_channel") == original["metallic_channel"]) and (d.get("roughness_channel") == original["roughness_channel"]),
              f"metallic={d.get('metallic_channel')} roughness={d.get('roughness_channel')} original={original}")

    def wait_baked(scene, name):
        """Until every bake of the graph is done, the metallic-roughness one of a linked normal included."""
        def probe():
            entry = next((g for g in call("get_texture_graph_memory")["graphs"] if g["graph_texture"] == name and g["scene"] == scene), {})
            return entry.get("bake_pending") is False, entry
        return wait_until(probe)

    def texture_level(scene, reply, slot, level):
        """Mean (R, G) and the byte image of a level of the 256 texture a compress_graph_texture reply names
        for slot: an Image node samples it, and an export of (256 >> level) texels reads that level texel by texel."""
        target = get_graph()["graph_texture_name"]
        name = next(entry["texture"] for entry in reply["compressed"] if entry["slot"] == slot)
        ids = [entry["id"] for entry in call("get_scene_textures", {"scene_name": scene})["textures"] if entry["name"] == name]
        if len(ids) != 1:
            raise RuntimeError(f"{len(ids)} textures are named '{name}'")
        mutate("set_item_property", {"item_id": ids[0], "property": "show_in_ui", "value": "true"})  # an Image node takes a listed texture
        reader = f"Compression Level Reader {suffix}"
        if not any(g["name"] == reader for g in call("get_graph_textures", {"scene_name": scene})["graph_textures"]):
            mutate("create_graph_texture", {"name": reader, "scene_name": scene})
        mutate("set_texture_graph_target", {"graph_texture": reader, "scene_name": scene})
        image = add_node("image")["id"]
        set_param(image, {"texture": name})
        path = TMP_DIR / "compression_level.png"
        export_png(image, path, 256 >> level)
        w, h, ch, buf = decode_png(path)
        mutate("texture_graph_remove_node", {"node_id": image})
        mutate("set_texture_graph_target", {"graph_texture": target, "scene_name": scene})
        pixels = [pixel(w, ch, buf, x, y) for y in range(h) for x in range(w)]
        return tuple(sum(p[c] for p in pixels) / len(pixels) for c in (0, 1)), bytes(buf)

    def check_roughness_widening(scene, family):
        """The spread of the normals widens the roughness of the compressed metallic-roughness levels
        (doc/editor/graph_texture.md "Compressed bakes"), also where no
        metallic-roughness channel is linked."""
        S = f"compression {family}"
        wide_material = f"Compression Wide Material {family} {suffix}"
        wide_graph    = f"Compression Wide {family} {suffix}"
        wide_name     = f"Wide Mat {family}"
        mutate("create_material", {"scene_name": scene, "name": wide_material})
        mutate("create_graph_texture", {"name": wide_graph, "scene_name": scene})
        noise  = add_node("perlin")["id"]
        flat   = add_node("uniform_greyscale")["id"]
        normal = add_node("normal_map")["id"]
        rough  = add_node("uniform_greyscale")["id"]
        node   = add_node("material_output")["id"]
        set_param(noise, {"scale_x": 32.0, "scale_y": 32.0, "iterations": 3.0})
        set_param(flat,  {"color": 0.5})
        set_param(rough, {"color": 0.3})
        connect(noise, 0, normal, 0)
        connect(normal, 0, node, 6)
        connect(rough, 0, node, 4)
        set_param(node, {"name": wide_name, "size": 256, "assign": True, "material": wide_material})

        def wide():
            d = call("get_material_details", {"scene_name": scene, "material_name": wide_material})
            samplers = d.get("texture_samplers", {})
            return {"format": samplers.get("metallic_roughness", {}).get("texture_format"),
                    "occlusion": samplers.get("occlusion", {}).get("texture_format"),
                    "metallic": d.get("metallic"), "roughness": d.get("roughness")}

        def levels(name):
            """Compresses the graph once it has baked: the metallic-roughness levels 0 and 2."""
            ok, entry = wait_baked(scene, wide_graph)
            check(S, f"{name}: the graph bakes uncompressed", ok and wide()["format"] == UNCOMPRESSED_FORMAT, f"{entry} {wide()}")
            reply = call("compress_graph_texture", {"graph_texture": wide_graph, "scene_name": scene})
            check(S, f"{name}: the metallic-roughness slot is compressed", wide()["format"] == COMPRESSION_POLICY.get(family, {}).get("metallic_roughness"), str(reply))
            result = [texture_level(scene, reply, "metallic_roughness", level) for level in (0, 2)]
            print(f"  {name}: mean (metallic, roughness) level 0 {result[0][0]} level 2 {result[1][0]}")
            return result

        default = levels("noise normal")
        check(S, "noise normal: level 2 is rougher than level 0", default[1][0][1] > default[0][0][1] + 3.0, f"{default[0][0]} {default[1][0]}")
        check(S, "noise normal: level 0 holds the linked roughness", abs(default[0][0][1] - (0.3 * 255)) <= 2.0, str(default[0][0]))
        check(S, "noise normal: metallic is the same in both levels", default[0][0][0] == default[1][0][0], f"{default[0][0]} {default[1][0]}")
        set_param(node, {"normal_scale": 0.25})
        weaker = levels("normal scale 0.25")
        check(S, "a smaller normal scale widens less", weaker[1][0][1] < default[1][0][1], f"{weaker[1][0]} {default[1][0]}")
        set_param(node, {"normal_scale": 1.0, "normal_variance_roughness": 0.0})
        off = levels("strength 0")
        check(S, "strength 0: level 2 equals level 0", off[0][0] == off[1][0], f"{off[0][0]} {off[1][0]}")
        check(S, "level 0 does not depend on the strength", off[0][1] == default[0][1])
        set_param(node, {"normal_variance_roughness": 1.0})
        again = levels("strength 1 again")
        check(S, "strength 1 again: the levels of before", again[0][1] == default[0][1] and again[1][1] == default[1][1])
        disconnect(noise, 0, normal, 0)
        connect(flat, 0, normal, 0)
        even = levels("flat normal")
        check(S, "a flat normal changes no level", even[0][0] == even[1][0], f"{even[0][0]} {even[1][0]}")
        disconnect(flat, 0, normal, 0)
        connect(noise, 0, normal, 0)

        # The bake holds the node's roughness factor, so a factor below 1 does not cap the widening.
        def check_factor(name, roughness):
            set_param(node, {"normal_variance_roughness": 0.0})
            plain = levels(f"{name}, strength 0")
            plain_factor = wide()["roughness"][0]
            set_param(node, {"normal_variance_roughness": 1.0})
            widened = levels(name)
            factor = wide()["roughness"][0]
            check(S, f"{name}: the factor is on the material at strength 0 and in the bake at 1",
                  approx(plain_factor, params_of(node)["roughness"]) and approx(factor, 1.0), f"{plain_factor} {factor}")
            check(S, f"{name}: level 0 times the factor is the roughness without widening",
                  abs(widened[0][0][1] * factor - plain[0][0][1] * plain_factor) <= 1.0 and abs(widened[0][0][1] - roughness * 255) <= 1.0,
                  f"{widened[0][0]} * {factor}, {plain[0][0]} * {plain_factor}")
            check(S, f"{name}: level 2 is rougher than the factor alone allows", widened[1][0][1] > roughness * 255 + 10.0, f"{widened[0][0]} {widened[1][0]}")

        set_param(rough, {"color": 1.0})
        set_param(node, {"roughness": 0.5})
        check_factor("linked roughness 1, factor 0.5", 0.5)
        disconnect(rough, 0, node, 4)
        connect(rough, 0, node, 2)  # metallic
        set_param(node, {"roughness": 0.3})
        check_factor("metallic alone, factor 0.3", 0.3)
        exported = call("texture_graph_export_material", {"node_id": node, "dir": str(TMP_DIR / "wide"), "width": 16, "height": 16})
        w, _, ch, buf = decode_png(pathlib.Path(next(f for f in exported["files"] if f.endswith("_metallic_roughness.png"))))
        check(S, "a channel export keeps the unscaled roughness", pixel(w, ch, buf, 8, 8)[1] == 255, str(pixel(w, ch, buf, 8, 8)))
        set_param(node, {"assign": False})
        wait_baked(scene, wide_graph)
        seen = wide()
        check(S, "assign off: the material keeps its bake, with the factor of that bake", seen["format"] == UNCOMPRESSED_FORMAT and approx(seen["roughness"][0], 0.3), str(seen))
        set_param(node, {"assign": True, "roughness": 1.0})
        disconnect(rough, 0, node, 2)
        connect(rough, 0, node, 4)
        set_param(rough, {"color": 0.3})

        # No metallic-roughness channel is linked: a bake of the roughness the material has without one.
        def state(name, expected_format, metallic, roughness):
            wait_baked(scene, wide_graph)
            seen = wide()
            check(S, f"{name}", seen["format"] == expected_format and seen["occlusion"] is None and approx(seen["metallic"], metallic) and
                  approx_list(seen["roughness"], [roughness, roughness]), str(seen))

        disconnect(rough, 0, node, 4)
        state("the normal alone binds a metallic-roughness bake", UNCOMPRESSED_FORMAT, 0.0, 1.0)
        alone = levels("normal alone")
        check(S, "normal alone: level 0 is metallic 1 and roughness 0.5", abs(alone[0][0][0] - 255) <= 1.0 and abs(alone[0][0][1] - 127.5) <= 1.0, str(alone[0][0]))
        check(S, "normal alone: level 2 is rougher than level 0", alone[1][0][1] > alone[0][0][1] + 3.0, f"{alone[0][0]} {alone[1][0]}")
        set_param(node, {"normal_variance_roughness": 0.0})
        state("strength 0 unbinds it and restores metallic and roughness", None, 0.0, 0.5)
        undo()
        state("the undo of strength 0 binds it", UNCOMPRESSED_FORMAT, 0.0, 1.0)
        check(S, "the normal alone has an ORM bake", {channel for _, channel in bake_keys(wide_graph, scene)} == {"normal", "orm"}, str(bake_keys(wide_graph, scene)))
        set_param(node, {"assign": False})
        state("assign off drops the bake of the normal alone", None, 0.0, 0.5)
        check(S, "assign off: no ORM bake", {channel for _, channel in bake_keys(wide_graph, scene)} == {"normal"}, str(bake_keys(wide_graph, scene)))
        set_param(node, {"assign": True})
        state("assign on bakes it", UNCOMPRESSED_FORMAT, 0.0, 1.0)
        connect(rough, 0, node, 4)
        state("a linked roughness is scaled by the node's factors", UNCOMPRESSED_FORMAT, 1.0, 1.0)
        disconnect(rough, 0, node, 4)
        disconnect(normal, 0, node, 6)
        state("without the normal link there is no bake", None, 0.0, 0.5)
        undo()
        state("the undo of the normal's unlink binds it", UNCOMPRESSED_FORMAT, 0.0, 1.0)

    def check_refused_normal_bake(scene, family):
        """A normal bake whose B is 0 (Z decodes to -1) is not three-channel and cannot be filtered
        as unit vectors: the slot stays uncompressed, the report names it and the log has the
        error line once (doc/editor/graph_texture.md "The normal slot")."""
        refuse_material = f"Compression Refuse Material {suffix}"
        mutate("create_material", {"scene_name": scene, "name": refuse_material})
        refuse_graph = f"Compression Refuse {suffix}"
        mutate("create_graph_texture", {"name": refuse_graph, "scene_name": scene})
        mutate("set_texture_graph_target", {"graph_texture": refuse_graph, "scene_name": scene})
        refuse_mat = add_node("material_output")["id"]
        albedo  = add_node("uniform")["id"]
        flat_xy = add_node("uniform")["id"]
        set_param(albedo,  {"color": [0.4, 0.5, 0.6, 1.0]})
        # The normal pin's convention is B = 0 for a flat normal (material_normal_convert): B = 1
        # is a conventional normal map image fed straight in, and bakes with B = 0, Z = -1.
        set_param(flat_xy, {"color": [0.5, 0.5, 1.0, 1.0]})
        connect(albedo,  0, refuse_mat, 0)
        connect(flat_xy, 0, refuse_mat, 6)
        set_param(refuse_mat, {"name": f"Refuse Mat {suffix}", "size": 256, "assign": True, "material": refuse_material})

        def refuse_formats():
            samplers = call("get_material_details", {"scene_name": scene, "material_name": refuse_material}).get("texture_samplers", {})
            return (samplers.get("base_color", {}).get("texture_format"), samplers.get("normal", {}).get("texture_format"))

        ok, seen = wait_until(lambda: (lambda f: (f == (UNCOMPRESSED_COLOR_FORMAT, UNCOMPRESSED_FORMAT), f))(refuse_formats()))
        check(S, "the refused graph bakes base color and normal uncompressed", ok and wait_baked(scene, refuse_graph)[0], f"formats={seen}")
        log_start = LOG_PATH.stat().st_size if LOG_PATH.is_file() else 0
        reply = call("compress_graph_texture", {"graph_texture": refuse_graph, "scene_name": scene})
        refused = reply.get("refused", []) if isinstance(reply, dict) else []
        check(S, "the report names the refused normal slot", [entry.get("slot") for entry in refused] == ["normal"], str(reply))
        check(S, "the refusal reason names the three-channel normal bake",
              bool(refused) and ("three-channel normal bake" in str(refused[0].get("reason"))), str(refused))
        expected = (COMPRESSION_POLICY.get(family, {}).get("base_color"), UNCOMPRESSED_FORMAT)
        ok, seen = wait_until(lambda: (lambda f: (f == expected, f))(refuse_formats()))
        check(S, "the refused normal slot stays uncompressed while base color compresses", ok, f"formats={seen} expected={expected}")
        with open(LOG_PATH, "rb") as handle:
            handle.seek(log_start)
            log_text = handle.read().decode("utf-8", errors="replace")
        count = log_text.count("is not a three-channel normal bake")
        check(S, "the log has the refusal error line once", count == 1, f"count={count}")

    def check_refused_export(scene, node_id):
        """An Export under graph_textures prepare whose normal bake is refused reports the error,
        writes that slot empty and finishes the rest (the user's ruling of 2026-12-13)."""
        graph = get_graph()
        link = next((entry for entry in graph.get("links", [])
                     if (entry.get("sink_node_id") == node_id) and (entry.get("sink_slot") == 6)), None)
        check(S, "export: the node's normal pin is linked", link is not None, str(graph.get("links"))[:300])
        if link is None:
            return
        disconnect(link["source_node_id"], link["source_slot"], node_id, 6)
        bad_normal = add_node("uniform")["id"]
        set_param(bad_normal, {"color": [0.5, 0.5, 1.0, 1.0]})  # B = 1 in, B = 0 baked: not XYZ
        connect(bad_normal, 0, node_id, 6)
        ok, seen = wait_until(lambda: (lambda n: (n is not None, n))(
            call("get_material_details", {"scene_name": scene, "material_name": material_name})
            .get("texture_samplers", {}).get("normal", {}).get("texture_name")))
        check(S, "export: the refused normal bake is bound to the material", ok, f"name={seen}")
        mutate("set_scene_settings", {"scene_name": scene, "merge": True,
                                      "settings": {"_version": 3, "export_settings": {"graph_textures": "prepare"}}})
        log_start = LOG_PATH.stat().st_size if LOG_PATH.is_file() else 0
        job = call("prepare_scene", {"scene_name": scene, "target": "pc"}).get("job_id")
        ok, status = wait_until(lambda: (lambda st: (st.get("state") in ("done", "failed"), st))(
            call("get_save_status", {"job_id": job})), timeout_s=900.0)
        check(S, "export: an Export with a refused normal bake finishes", ok and (status.get("state") == "done"), str(status)[:400])
        with open(LOG_PATH, "rb") as handle:
            handle.seek(log_start)
            log_lines = handle.read().decode("utf-8", errors="replace").splitlines()
        refusals = [line for line in log_lines if ("not a three-channel normal bake" in line) and ("is written empty" in line)]
        check(S, "export: the refused normal slot is reported once and written empty", len(refusals) == 1, str(refusals)[:400])
        summary = [line for line in log_lines if "graph_textures prepare:" in line]
        check(S, "export: the summary writes one slot empty and keys the others",
              bool(summary) and ("1 slot(s) written empty" in summary[-1]) and ("Texture item key(s)" in summary[-1]),
              summary[-1].strip() if summary else "no graph_textures line")

    def encodes():
        """Graphs whose compressed bakes are being encoded."""
        return call("get_async_status")["texture_encodes"]

    def wait_encoding():
        return wait_until(lambda: (lambda n: (n > 0, n))(encodes()))[0]

    def wait_idle():
        """Idle in five frames in a row: an edit is evaluated the frame after its operation."""
        seen = [0]

        def probe():
            status = call("get_async_status")
            seen[0] = seen[0] + 1 if status["idle"] else 0
            return seen[0] == 5, status
        return wait_until(probe, timeout_s=300.0)

    def check_encode_jobs(scene, family):
        """A format update encodes on workers (doc/editor/graph_texture.md "Encode jobs"): frames go on and the
        material keeps its uncompressed bakes meanwhile, each slot is encoded once, and what changes under a running encode wins."""
        S = f"compression {family} jobs"
        jobs_material = f"Compression Jobs Material {suffix}"
        jobs_graph    = f"Compression Jobs {suffix}"
        jobs_name     = f"Jobs Mat {suffix}"
        mutate("create_material", {"scene_name": scene, "name": jobs_material})
        mutate("create_graph_texture", {"name": jobs_graph, "scene_name": scene})
        noise  = add_node("perlin")["id"]
        normal = add_node("normal_map")["id"]
        node   = add_node("material_output")["id"]
        connect(noise, 0, normal, 0)
        connect(noise, 0, node, 0)
        connect(normal, 0, node, 6)
        set_param(node, {"name": jobs_name, "size": 1024, "assign": True, "material": jobs_material})

        job_slots = ("base_color", "normal", "metallic_roughness")

        def seen():
            samplers = call("get_material_details", {"scene_name": scene, "material_name": jobs_material}).get("texture_samplers", {})
            return {slot: samplers.get(slot, {}).get("texture_format") for slot in job_slots}

        plain  = {slot: uncompressed[slot] for slot in job_slots}
        packed = {slot: COMPRESSION_POLICY[family][slot] for slot in job_slots}

        def serial():
            return next(n["bake_serial"] for n in get_graph()["nodes"] if n["id"] == node)

        def log_text(start):
            with open(LOG_PATH, "rb") as handle:
                handle.seek(start)
                return handle.read().decode("utf-8", errors="replace")

        def count_installed(start):
            return sum(1 for line in log_text(start).splitlines() if f"compression: '{jobs_name} " in line and " as format_" in line)

        def compress_again():
            """Uncompressed and idle, then native_compressed with an encode seen in flight."""
            set_bake_format(scene, "uncompressed")
            ok, status = wait_idle()
            check(S, "idle and uncompressed before the encode", ok and status["texture_encodes"] == 0 and seen() == plain, f"{status} {seen()}")
            set_bake_format(scene, "native_compressed")
            check(S, "get_async_status counts the graph that encodes", wait_encoding())

        set_bake_family(scene, family)
        window_visible = _graph_window_visible
        show_graph_window(False)  # a shown graph stays uncompressed
        wait_baked(scene, jobs_graph)
        ok, _ = wait_until(lambda: (seen() == plain, None))
        check(S, "the 1024 bakes are uncompressed", ok, str(seen()))
        wait_idle()

        # Frames go on, and the slots change together.
        log_start = LOG_PATH.stat().st_size
        baked = serial()
        compress_again()
        first = call("get_frame_ticks", {"max_count": 1})
        states = []
        while True:
            status = call("get_async_status")
            if status["texture_encodes"] == 0:
                break
            states.append((status["idle"], seen()))
            wait_frames(1)
        last = call("get_frame_ticks", {"after_tick": first["latest_tick"]})
        frames = last["latest_tick"] - first["latest_tick"]
        print(f"  {family}: {frames} frames while a 1024 graph encoded, {last['now_s'] - first['now_s']:.2f} s, longest ticks {[(tick[0] - first['latest_tick'], round(tick[2], 1)) for tick in sorted(last['ticks'], key=lambda tick: -tick[2])[:4]]}")
        check(S, "the frame counter advances while the bakes encode", frames >= 10 and len(states) >= 2, f"frames={frames} polls={len(states)}")
        check(S, "the editor is not idle while the bakes encode", all(not idle for idle, _ in states))
        mixed = [state for _, state in states if state not in (plain, packed)]
        check(S, "the slots keep the uncompressed bakes, then change together", not mixed and states[0][1] == plain, str(mixed[:2]))
        ok, _ = wait_idle()
        check(S, "the encoded blocks are bound without a bake", ok and seen() == packed and serial() == baked, f"{seen()} {baked} -> {serial()}")
        check(S, "each slot is encoded once", count_installed(log_start) == len(job_slots), str(count_installed(log_start)))

        # A repeated format update queues nothing; the command takes the jobs that run.
        compress_again()
        log_start = LOG_PATH.stat().st_size
        set_bake_family(scene, family)
        reply = call("compress_graph_texture", {"graph_texture": jobs_graph, "scene_name": scene})
        check(S, "the command waits for the jobs in flight", sorted(entry["slot"] for entry in reply.get("compressed", [])) == sorted(job_slots) and seen() == packed, str(reply))
        wait_idle()
        check(S, "the command and the format update encode each slot once", count_installed(log_start) == len(job_slots), str(count_installed(log_start)))

        # An edit: the blocks of the former bake are dropped.
        compress_again()
        baked = serial()
        log_start = LOG_PATH.stat().st_size
        set_param(noise, {"scale_x": 7.0})
        ok, _ = wait_idle()
        check(S, "an edit during an encode: the new bake is compressed", ok and serial() > baked and seen() == packed, f"{baked} -> {serial()} {seen()}")
        check(S, "an edit during an encode: the former blocks are dropped", count_installed(log_start) == len(job_slots), str(count_installed(log_start)))

        # The property back to uncompressed.
        compress_again()
        log_start = LOG_PATH.stat().st_size
        set_bake_format(scene, "uncompressed")
        ok, _ = wait_idle()
        check(S, "uncompressed during an encode: the blocks are dropped", ok and seen() == plain and count_installed(log_start) == 0, str(seen()))

        # Another family.
        for other in [other for other in families if other != family]:
            compress_again()
            log_start = LOG_PATH.stat().st_size
            set_bake_family(scene, other)
            ok, _ = wait_idle()
            check(S, f"{other} during an encode: the slots take its formats alone", ok and seen() == {slot: COMPRESSION_POLICY[other][slot] for slot in job_slots} and
                  count_installed(log_start) == len(job_slots), str(seen()))
            set_bake_family(scene, family)

        # The other encoder.
        compress_again()
        log_start = LOG_PATH.stat().st_size
        set_bake_encoder(scene, "cpu")
        ok, _ = wait_idle()
        sources = compression_sources(log_text(log_start), jobs_name)
        check(S, "encoder cpu during an encode: the slots take its blocks alone", ok and seen() == packed and sources == ["cpu"] * len(job_slots), f"{seen()} {sources}")
        reply = call("compress_graph_texture", {"graph_texture": jobs_graph, "scene_name": scene})
        check(S, "the command's reply names the encoder choice", reply.get("encoder") == "cpu", str(reply))
        set_bake_encoder(scene, "gpu")

        # The node removed and restored; the graph deleted and restored.
        compress_again()
        mutate("texture_graph_remove_node", {"node_id": node})
        ok, _ = wait_idle()
        check(S, "a node removed during an encode leaves the slots empty", ok and not any(seen().values()), str(seen()))
        undo()
        ok, _ = wait_idle()
        check(S, "the undo of the removal compresses its bakes", ok and seen() == packed, str(seen()))
        compress_again()
        graph_id = next(g["id"] for g in call("get_graph_textures", {"scene_name": scene})["graph_textures"] if g["name"] == jobs_graph)
        mutate("select_items", {"ids": [graph_id], "scene_name": scene})
        mutate("delete_selected_scene_items", {"scene_name": scene})
        ok, _ = wait_idle()
        check(S, "a graph deleted during an encode leaves the editor idle", ok and seen() != packed, str(seen()))
        undo()
        ok, _ = wait_idle()
        check(S, "the undo of the delete compresses its bakes", ok and seen() == packed, str(seen()))

        mutate("set_texture_graph_target", {"graph_texture": jobs_graph, "scene_name": scene})
        set_bake_format(scene, "uncompressed")
        set_bake_family(scene, "automatic")
        mutate("texture_graph_remove_node", {"node_id": node})
        wait_idle()
        show_graph_window(window_visible)

    mat_id = [mat]
    loaded_scene = f"compression_roundtrip_{suffix}"
    try:
        reference = render(scene_name, "reference")

        # --- The MCP command.
        for family in families:
            set_bake_family(scene_name, family)
            reply = call("compress_graph_texture", {"graph_texture": graph_name, "scene_name": scene_name})
            compressed_slots = sorted(entry.get("slot") for entry in reply.get("compressed", []))
            check(S, f"{family}: compress_graph_texture compressed the four bound slots", compressed_slots == sorted(slots) and reply.get("family") == family, str(reply))
            check_compressed(f"{family} command", scene_name, family)
            check_render(f"{family} command", reference, render(scene_name, f"command_{family}"))
            # The encoder that ran, by the choice; a switch encodes the command's compression again.
            for choice in ("cpu", "gpu"):
                log_start = LOG_PATH.stat().st_size
                set_bake_encoder(scene_name, choice)
                wait_idle()
                with open(LOG_PATH, "rb") as handle:
                    handle.seek(log_start)
                    sources = compression_sources(handle.read().decode("utf-8", errors="replace"), "Compression Mat ")
                check(S, f"{family} command, encoder {choice}: each slot is encoded by {encoder_of(choice)}", sources == [encoder_of(choice)] * len(slots), str(sources))
                check_compressed(f"{family} command, encoder {choice}", scene_name, family)
            # The graph the command compressed stays compressed through a switch of the family.
            for other in [other for other in families if other != family]:
                set_bake_family(scene_name, other)
                check_compressed(f"{family} command, switched to {other}", scene_name, other)

            # Changing the node's material while compressed gives the old material its uncompressed bakes back.
            set_param(mat_id[0], {"material": f"Compression Missing Material {suffix}"})
            ok, seen = wait_formats(scene_name, uncompressed)
            check(S, f"{family}, material change: the old material gets its uncompressed bakes back", ok, f"formats={seen}")
            d = details(scene_name)
            restored = {key: d.get(key) for key in layout_keys}
            check(S, f"{family}, material change: the old material's encoding and channels are restored", restored == original_layout, f"restored={restored} original={original_layout}")
            set_param(mat_id[0], material_parameters)
            ok, seen = wait_until(lambda: (lambda n: (n == own_bakes, n))(bound_names(scene_name)))
            check(S, f"{family}, material change back: the slots hold this graph's bakes", ok, f"names={seen}")
            edit_and_check_uncompressed(f"{family} command", scene_name)

            set_bake_family(scene_name, family)
            check_roughness_widening(scene_name, family)
            mutate("set_texture_graph_target", {"graph_texture": graph_name, "scene_name": scene_name})

        # What does not depend on the family.
        set_bake_family(scene_name, "automatic")
        family = families[0]
        check_independent_slots(scene_name, family)
        check_refused_normal_bake(scene_name, family)
        check_encode_jobs(scene_name, families[-1])  # ASTC where the device samples it: the slowest encoder
        mutate("set_texture_graph_target", {"graph_texture": graph_name, "scene_name": scene_name})

        # --- A scene load.
        scene_path = TMP_DIR / f"{loaded_scene}.glb"
        saved = wait_for_save(call, mutate("save_scene", {"scene_name": scene_name, "path": str(scene_path)}))
        check(S, "save wrote the scene file", scene_path.is_file(), str(saved))
        if not scene_path.is_file():
            return
        mutate("load_scene", {"path": str(scene_path)})
        loaded, _ = wait_until(lambda: (any(s.get("name") == loaded_scene for s in call("list_scenes").get("scenes", [])), None))
        check(S, "loaded scene appears", loaded)
        if not loaded:
            return
        # The source scene stays open: the copy binds in the scene it is loaded into, not the one it was saved from.
        saved_graph = next((g["graph"] for g in read_glb_json(scene_path).get("extensions", {}).get("ERHE_node_graphs", {}).get("graph_textures", [])
                            if g.get("name") == graph_name), {})
        saved_scene = [n.get("parameters", {}).get("scene") for n in saved_graph.get("nodes", []) if n.get("type") == "material_output"]
        check(S, "save writes the hosting scene as an empty scene name", saved_scene == [""], str(saved_scene))
        ok, seen = wait_until(lambda: (lambda n: (all(n.values()), n))(bound_names(loaded_scene)))
        check(S, "load: the loaded copy binds its bakes to the loaded scene's material", ok, f"names={seen}")
        ok, seen = wait_formats(loaded_scene, uncompressed)
        check(S, "load: the bakes are uncompressed, the scene's default", ok, f"formats={seen}")
        mutate("set_texture_graph_target", {"graph_texture": graph_name, "scene_name": loaded_scene})
        loaded_mat = next((n["id"] for n in get_graph()["nodes"] if n.get("type") == "material_output"), None)
        check(S, "loaded graph has its material output node", loaded_mat is not None)
        if loaded_mat is None:
            return
        mat_id[0] = loaded_mat
        loaded_mip = params_of(loaded_mat).get("mip_filter", {})
        check(S, "load: the mip filter survives save and load", loaded_mip.get("color") == mip_color, f"mip_filter={loaded_mip}")
        check(S, "load: the normal variance strength survives save and load", params_of(loaded_mat).get("normal_variance_roughness") == 0.75, str(params_of(loaded_mat)))
        # Native compression applies while the loaded graph is hidden.
        show_graph_window(False)
        for family in families:
            set_bake_family(loaded_scene, family)
            set_bake_format(loaded_scene, "native_compressed")
            check_compressed(f"{family} load", loaded_scene, family)
            loaded_compressed = render(loaded_scene, f"load_compressed_{family}")
            # A scene in native_compressed compresses an edit's bake again at once, so the edit starts from
            # the command's compression in an uncompressed scene, which lasts until the next bake.
            set_bake_format(loaded_scene, "uncompressed")
            ok, seen = wait_formats(loaded_scene, uncompressed)
            check(S, f"{family} load: the scene's property restores the uncompressed bakes", ok, f"formats={seen}")
            call("compress_graph_texture", {"graph_texture": graph_name, "scene_name": loaded_scene})
            check_compressed(f"{family} load command", loaded_scene, family)
            edit_and_check_uncompressed(f"{family} load", loaded_scene)
            check_render(f"{family} load", render(loaded_scene, "load_uncompressed"), loaded_compressed)
        set_bake_family(loaded_scene, "automatic")
        check_refused_export(loaded_scene, loaded_mat)

        # A scene closed while its bakes encode.
        show_graph_window(False)
        set_param(loaded_mat, {"size": 1024})
        set_bake_family(loaded_scene, families[-1])
        wait_idle()
        set_bake_format(loaded_scene, "native_compressed")
        check(S, "close: the loaded scene encodes", wait_encoding())
        mutate("close_scene", {"scene_name": loaded_scene})
        ok, status = wait_idle()
        check(S, "close: a scene closed during an encode leaves the editor idle", ok and loaded_scene not in open_scenes(), str(status))
    finally:
        set_bake_family(scene_name, "automatic")
        # Unbind the original scene's material, so a later run or section binds it alone.
        mutate("set_texture_graph_target", {"graph_texture": graph_name, "scene_name": scene_name})
        mutate("texture_graph_remove_node", {"node_id": mat})
        mutate("set_item_property", {"item_id": material_id, "property": "name", "value": original_material_name})
        if loaded_scene in open_scenes():
            mutate("close_scene", {"scene_name": loaded_scene})


def section_target_size():
    """Buffer and iteration end sizes (doc/editor/texture_graph.md "Buffer node"): a relative
    target is its scale times its largest consumer, 128 - 2048, 128 without a consumer; an
    absolute one keeps its size. Each check reads the reported target_size and, where the
    node has one, the width of the sampled texture."""
    S = "target_size"
    TMP_DIR.mkdir(parents=True, exist_ok=True)

    def sizes(node_id):
        settle()
        node = node_by_id(get_graph(), node_id) or {}
        return (node.get("target_size"), (node.get("sampled_texture") or {}).get("width"))

    def square(value):
        return (value, value)

    def inner(node_id):
        settle()
        return sorted((tuple(entry["path"]), entry["target_size"]) for entry in group_entry(node_id).get("inner_targets", []))

    def loaded_buffers():
        """Ids of the targeted graph's buffers, upstream one first (node ids may differ after a load)."""
        settle()
        found = [n for n in get_graph()["nodes"] if n["type"] == "buffer"]
        found.sort(key=lambda n: n["parameters"].get("size_mode") != "relative")
        return [n["id"] for n in found]

    def expect(name, actual, expected):
        check(S, name, actual == expected, f"actual={actual} expected={expected}")

    def asset(path, buffer_parameters=None, nested=None, extra_output=False):
        """group input -> (buffer | nested group) -> group output; the inner output is a node of the asset."""
        nodes = [{"type": "group_input", "parameters": {"name": "in", "type": "rgba", "order": 0}},
                 ({"type": "group", "parameters": {"path": str(nested)}} if nested else {"type": "buffer", "parameters": dict(buffer_parameters or {})}),
                 {"type": "group_output", "parameters": {"name": "out", "type": "rgba", "order": 0}}]
        slot = 0 if nested else 2
        links = [{"source_node": 0, "source_slot": 0, "sink_node": 1, "sink_slot": slot},
                 {"source_node": 1, "source_slot": slot, "sink_node": 2, "sink_slot": 0}]
        if extra_output:
            nodes.append({"type": "output", "parameters": {"size": 2048}})
            links.append({"source_node": 1, "source_slot": slot, "sink_node": 3, "sink_slot": 2})
        pathlib.Path(path).write_text(json.dumps({"version": 1, "nodes": nodes, "links": links}), encoding="utf-8")

    # A buffer behind an output.
    fresh_graph()
    uni = add_node("uniform")["id"]
    buf = add_node("buffer")["id"]
    out = add_node("output")["id"]
    connect(uni, 0, buf, 2)
    expect("a buffer without a consumer is 128", sizes(buf), square(128))
    connect(buf, 2, out, 2)
    expect("a new buffer is relative 1.0 of the default 1024 output", sizes(buf), square(1024))
    params = params_of(buf)
    check(S, "a new buffer reports relative 1.0", (params.get("size_mode") == "relative") and (params.get("size_scale") == 1.0), f"params={params}")
    set_param(out, {"size": 256})
    expect("a 256 output gives a 256 buffer", sizes(buf), square(256))
    set_param(buf, {"size_scale": 2.0})
    expect("scale 2.0 gives 512", sizes(buf), square(512))
    set_param(buf, {"size_scale": 0.25})
    expect("scale 0.25 clamps to 128", sizes(buf), square(128))
    set_param(buf, {"size_scale": 1.0})
    set_param(out, {"size": 1024})
    expect("growing the output to 1024 resizes the buffer", sizes(buf), square(1024))
    set_param(out, {"size": 2048})
    set_param(buf, {"size_scale": 2.0})
    expect("scale 2.0 behind a 2048 output stays 2048", sizes(buf), square(2048))

    # Absolute and relative modes.
    set_param(buf, {"size_scale": 1.0, "size": 512})
    check(S, "setting only size makes the buffer absolute", params_of(buf).get("size_mode") == "absolute", f"params={params_of(buf)}")
    set_param(out, {"size": 256})
    expect("an absolute buffer keeps its size when the output changes", sizes(buf), square(512))
    set_param(buf, {"pause": True})
    check(S, "setting only pause keeps the mode", params_of(buf).get("size_mode") == "absolute")
    set_param(buf, {"pause": False, "size_mode": "relative"})
    expect("size_mode relative makes it follow again", sizes(buf), square(256))
    set_param(buf, {"pause": True})
    check(S, "setting only pause keeps the relative mode", params_of(buf).get("size_mode") == "relative")
    set_param(buf, {"pause": False})

    # Several consumers.
    out2 = add_node("output")["id"]
    set_param(out2, {"size": 1024})
    connect(buf, 2, out2, 2)
    expect("two outputs give the larger", sizes(buf), square(1024))
    disconnect(buf, 2, out2, 2)
    expect("removing the larger one's link gives the smaller", sizes(buf), square(256))
    undo()
    expect("undo of that restores the larger", sizes(buf), square(1024))

    # A chain of relative buffers.
    fresh_graph()
    uni = add_node("uniform")["id"]
    first = add_node("buffer")["id"]
    second = add_node("buffer")["id"]
    out = add_node("output")["id"]
    set_param(out, {"size": 1024})
    connect(uni, 0, first, 2)
    connect(first, 2, second, 2)
    connect(second, 2, out, 2)
    set_param(first, {"size_scale": 0.5})
    set_param(second, {"size_scale": 0.5})
    expect("a chain of two 0.5 buffers: the last", sizes(second), square(512))
    expect("a chain of two 0.5 buffers: the first", sizes(first), square(256))

    # An iteration zone and a buffer inside its loop.
    fresh_graph()
    uni = add_node("uniform")["id"]
    end = add_node("iterate")["id"]
    begin = params_of(end)["zone"]
    inside = add_node("buffer")["id"]
    out = add_node("output")["id"]
    set_param(out, {"size": 256})
    connect(uni, 0, end, 0)
    connect(begin, 0, inside, 2)
    connect(inside, 2, end, 1)
    connect(end, 0, out, 2)
    set_param(inside, {"size_scale": 0.5})
    expect("an iteration zone follows its output", sizes(end), square(256))
    expect("a relative buffer inside the loop follows the zone", sizes(inside), square(128))
    set_param(out, {"size": 1024})
    expect("the zone grows with its output", sizes(end), square(1024))
    expect("the buffer inside the loop grows with the zone", sizes(inside), square(512))

    # Groups.
    inner_asset = TMP_DIR / "target_size_inner.json"
    outer_asset = TMP_DIR / "target_size_outer.json"
    relative = {"size": 512, "size_mode": "relative", "size_scale": 0.5}
    asset(inner_asset, relative)
    fresh_graph()
    uni = add_node("uniform")["id"]
    group = add_node("group")["id"]
    out = add_node("output")["id"]
    set_param(out, {"size": 1024})
    set_param(group, {"path": str(inner_asset)})
    connect(uni, 0, group, 0)
    connect(group, 0, out, 2)
    expect("a buffer inside a group follows the output outside", inner(group), [((1,), 512)])
    set_param(out, {"size": 512})
    expect("... and its resizes", inner(group), [((1,), 256)])
    # Two instances of one group asset behind different outputs.
    group2 = add_node("group")["id"]
    out2 = add_node("output")["id"]
    set_param(out2, {"size": 2048})
    set_param(group2, {"path": str(inner_asset)})
    connect(uni, 0, group2, 0)
    connect(group2, 0, out2, 2)
    expect("two instances behind different outputs: the first", inner(group), [((1,), 256)])
    expect("two instances behind different outputs: the second", inner(group2), [((1,), 1024)])

    # A group inside a group, and an output inside a group, which is no consumer.
    asset(outer_asset, nested=inner_asset)
    group3 = add_node("group")["id"]
    set_param(group3, {"path": str(outer_asset)})
    connect(uni, 0, group3, 0)
    disconnect(group2, 0, out2, 2)
    connect(group3, 0, out2, 2)
    expect("a buffer two groups deep follows the output outside", inner(group3), [((1, 1), 1024)])
    asset(outer_asset, relative, extra_output=True)
    reload_group_asset(outer_asset)
    set_param(out2, {"size": 512})
    expect("a 2048 output inside the group does not count", inner(group3), [((1,), 256)])

    # A buffer feeding a group whose inner consumer is an absolute buffer.
    asset(inner_asset, {"size": 256})
    reload_group_asset(inner_asset)
    fresh_graph()
    uni = add_node("uniform")["id"]
    feeder = add_node("buffer")["id"]
    group = add_node("group")["id"]
    out = add_node("output")["id"]
    set_param(out, {"size": 2048})
    set_param(group, {"path": str(inner_asset)})
    connect(uni, 0, feeder, 2)
    connect(feeder, 2, group, 0)
    connect(group, 0, out, 2)
    expect("a buffer feeding a group follows the absolute inner buffer", sizes(feeder), square(256))
    expect("the absolute inner buffer keeps its size", inner(group), [((1,), 256)])

    # Saving and loading.
    fresh_graph()
    graph_name = get_graph()["graph_texture_name"]
    uni = add_node("uniform")["id"]
    rel = add_node("buffer")["id"]
    absolute = add_node("buffer")["id"]
    out = add_node("output")["id"]
    set_param(out, {"size": 256})
    set_param(rel, {"size_scale": 2.0})
    set_param(absolute, {"size": 1024})
    connect(uni, 0, rel, 2)
    connect(rel, 2, absolute, 2)
    connect(absolute, 2, out, 2)
    expect("before saving: the relative buffer is 2.0 of the absolute 1024", sizes(rel), square(2048))
    scene_name = _get_scene_name()
    saved_path = TMP_DIR / "target_size_saved.glb"
    wait_for_save(call, mutate("save_scene", {"scene_name": scene_name, "path": str(saved_path)}))
    document = read_glb_json(saved_path)
    nodes = saved_graph(document, graph_name).get("nodes", [])
    buffers = [n["parameters"] for n in nodes if n["type"] == "buffer"]
    modes = sorted((p.get("size_mode"), p.get("size_scale"), p.get("size")) for p in buffers)
    expect("the scene file stores mode, scale and size", modes, [("absolute", 1.0, 1024), ("relative", 2.0, 512)])
    legacy_document = json.loads(json.dumps(document))
    for n in saved_graph(legacy_document, graph_name).get("nodes", []):
        if n["type"] == "buffer":
            n["parameters"].pop("size_mode", None)
            n["parameters"].pop("size_scale", None)
            n["parameters"]["size"] = 2048
    legacy_path = TMP_DIR / "target_size_legacy.glb"
    legacy_path.write_bytes(saved_path.read_bytes())
    write_glb_json(legacy_path, legacy_document)
    keys = bake_keys(graph_name, scene_name)
    mutate("load_scene", {"path": str(saved_path)})
    check(S, "the saved scene loads", wait_for_scene("target_size_saved"))
    check(S, "the loaded graph bakes under the same keys", sorted(map(str, bake_keys(graph_name, "target_size_saved").values())) == sorted(map(str, keys.values())),
          f"keys={keys}")
    mutate("set_texture_graph_target", {"graph_texture": graph_name, "scene_name": "target_size_saved"})
    loaded_rel, loaded_abs = loaded_buffers()
    # The loaded scene shows no graph window, so only the reported target_size is read.
    expect("the loaded relative buffer keeps its resolved size", sizes(loaded_rel)[0], 2048)
    expect("the loaded absolute buffer keeps its size", sizes(loaded_abs)[0], 1024)
    mutate("set_texture_graph_target", {"graph_texture": graph_name, "scene_name": scene_name})
    resaved_path = TMP_DIR / "target_size_resaved.glb"
    wait_for_save(call, mutate("save_scene", {"scene_name": "target_size_saved", "path": str(resaved_path)}))
    resaved = sorted((p.get("size_mode"), p.get("size_scale"), p.get("size")) for p in
                     [n["parameters"] for n in saved_graph(read_glb_json(resaved_path), graph_name).get("nodes", []) if n["type"] == "buffer"])
    expect("a loaded scene saves the same mode, scale and size", resaved, modes)
    check(S, "the loaded scene closes", close_scene_and_wait("target_size_saved"))
    mutate("load_scene", {"path": str(legacy_path)})
    check(S, "the scene without size_mode loads", wait_for_scene("target_size_legacy"))
    relegacy = sorted((p.get("size_mode"), p.get("size")) for p in
                      [n["parameters"] for n in saved_graph(read_glb_json(legacy_path), graph_name).get("nodes", []) if n["type"] == "buffer"])
    expect("the edited file has only size", relegacy, [(None, 2048), (None, 2048)])
    mutate("set_texture_graph_target", {"graph_texture": graph_name, "scene_name": "target_size_legacy"})
    first_buffer, second_buffer = loaded_buffers()
    expect("the buffers with only size render at that size: first", sizes(first_buffer)[0], 2048)
    expect("the buffers with only size render at that size: second", sizes(second_buffer)[0], 2048)
    mutate("set_texture_graph_target", {"graph_texture": graph_name, "scene_name": scene_name})
    resaved_path = TMP_DIR / "target_size_legacy_resaved.glb"
    wait_for_save(call, mutate("save_scene", {"scene_name": "target_size_legacy", "path": str(resaved_path)}))
    legacy_saved = [(p.get("size_mode"), p.get("size")) for p in
                    [n["parameters"] for n in saved_graph(read_glb_json(resaved_path), graph_name).get("nodes", []) if n["type"] == "buffer"]]
    expect("a buffer with only size loads absolute at that size", legacy_saved, [("absolute", 2048), ("absolute", 2048)])
    check(S, "the legacy scene closes", close_scene_and_wait("target_size_legacy"))


def main():
    sections = [
        section_every_node_type,
        section_parameter_sweeps,
        section_parameter_abuse,
        section_connect_rules,
        section_implicit_conversions,
        section_undo_redo,
        section_link_routing,
        section_render_export,
        section_nonfinite_mask,
        section_gradient_curve,
        section_multi_output_decompose,
        section_new_filters,
        section_noise_variants,
        section_deterministic_patterns,
        section_add_all,
        section_color_tone,
        section_transform,
        section_switch,
        section_buffer,
        section_buffer_format,
        section_target_size,
        section_many_samplers,
        section_iterate_unsourced_init,
        section_blur,
        section_reseed,
        section_output_node,
        section_material_output,
        section_graph_texture_asset,
        section_usd_output_pin_names,
        section_group_robustness,
        section_lattice_bounds,
        section_program_supersede,
        section_iterate_group_boundary,
        section_iterate_across_frames,
        section_iterate_chained_zones,
        section_iterate_nested_bypass,
        section_export_pending_render,
        section_residency,
        section_preview_textures,
        section_bake_schedule,
        section_evaluation,
        section_bake_key,
        section_stored_bakes,
        section_bake_format,
        section_sdf_render,
        section_generic_arity,
        section_compression,
    ]
    parser = argparse.ArgumentParser(description="Texture graph smoke test")
    parser.add_argument("--editor", default=DEFAULT_EDITOR, help="headless editor to launch (default as texture_graph_node_verify.py)")
    parser.add_argument("--port", type=int, default=0, help="drive an editor someone else launched on this port; none is launched or stopped")
    parser.add_argument("--only", default="", help="comma separated section names")
    verify_jobs.add_arguments(parser)
    args = parser.parse_args()
    if (args.port != 0) and (args.jobs > 1):
        parser.error("--jobs needs a separate editor for each job; omit --port")
    if args.only:
        wanted = {name if name.startswith("section_") else f"section_{name}" for name in args.only.split(",")}
        unknown = wanted - {section.__name__ for section in sections}
        if unknown:
            print(f"unknown sections: {sorted(unknown)}")
            return 2
        sections = [section for section in sections if section.__name__ in wanted]
    groups = [(section.__name__.removeprefix("section_"), section) for section in sections]
    if verify_jobs.is_parent(args) and (len(groups) > 1):
        args.jobs = min(args.jobs, len(groups))
        return verify_jobs.run_jobs(args, "texture_graph_smoke")
    groups = verify_jobs.select_groups(args, groups)

    global PORT, CLIENT, LOG_PATH, TMP_DIR, WINDOW_LAYOUT
    working_directory = pathlib.Path(args.cwd).resolve() if args.cwd is not None else pathlib.Path(REPO_ROOT)
    LOG_PATH = pathlib.Path(editor_build.log_path(working_directory))
    TMP_DIR = working_directory / "logs" / "texgraph_smoke"
    editor = None
    if args.port != 0:
        PORT = args.port
        CLIENT = McpClient(PORT)
    else:
        editor = Editor(args.editor, working_directory)
        CLIENT = editor.client
        PORT = int(CLIENT.url.rsplit(":", 1)[1].split("/")[0])
    try:
        if editor is not None:
            WINDOW_LAYOUT = Window_layout(editor)
            WINDOW_LAYOUT.set(["Texture Graph"])

        def run_section(name, section):
            print(f"\n=== {name} ===")
            try:
                section()
            except Exception as error:  # keep sweeping; report the wreck
                check(name, "section completed without exception", False, repr(error))

        verify_jobs.run_groups("texture_graph_smoke", groups, run_section, working_directory)
        if verify_jobs.is_last_job(args):
            try:
                fresh_graph()
                get_graph()
                call("capture_screenshot", {"path": "logs/texgraph_smoke_final.png"})
            except RuntimeError as error:
                print(f"  (final screenshot skipped: {error})")

    finally:
        WINDOW_LAYOUT = None
        if editor is not None:
            editor.stop()

    print("\n===== SUMMARY =====")
    failed = [r for r in RESULTS if not r[2]]
    print(f"total={len(RESULTS)} pass={len(RESULTS) - len(failed)} fail={len(failed)}")
    for section, name, _, detail in failed:
        print(f"  FAIL {section}: {name} -- {detail}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
