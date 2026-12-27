#!/usr/bin/env python3
"""Shader variant paths: headless checks of doc/plans/shader_variant_fast_start_design.md D22.2.

    py -3 scripts/shader_variant_verify.py [--editor <path>] [--no-validation]
        [--only-images] [--only-switch] [--only-edit] [--only-reload] [--only-failure]

Without an --only-* flag every group runs. Each group (the failure group: each half) launches its own headless
editor with the deterministic clock and the default layout, from its own scratch directory
logs/shader_variant_verify/<name>/ (config/ from HEAD, res/ linked, spirv_cache/ and pipeline_cache/ empty), and
stops it by its pid. The Vulkan validation layer is on unless --no-validation, and a validation message fails the
group. One PASS / FAIL line per check, exit code 1 when any check fails.

  --only-images   renders test scenes with generic_only and with specialized_only through render_scene_image and
                  compares the 8-bit images within 4/256 per channel; every Shader_debug mode; every value of every
                  run-time axis of get_shader_variants must have been drawn.
  --only-switch   cold caches, generic_then_specialized: the queue drains, every entry is published; each path set
                  over MCP has its counts and one image.
  --only-edit     a material edit that changes a key builds no generic shader: a key under a built generic shader is
                  built in the background, any other is built specialized in the edit frame; the new entry is
                  published after the drain.
  --only-reload   an edit of standard.frag reloads the generic shaders, marks the specialized variants stale and
                  rebuilds them.
  --only-failure  a scratch copy of the shaders with an error under one specialized axis value, then one under
                  ERHE_GENERIC.
"""

from __future__ import annotations

import argparse
import io
import json
import math
import os
import re
import shutil
import subprocess
import sys
import tarfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import editor_build  # noqa: E402
import prepared_asset_verify as pav  # noqa: E402
import shader_start_bench as bench  # noqa: E402
from erhe_mcp import wait_for_save  # noqa: E402
from prepared_asset_verify import Editor, check  # noqa: E402

from PIL import Image, ImageChops  # noqa: E402

REPO_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT_DIR   = os.path.join(REPO_ROOT, "logs", "shader_variant_verify")

TOLERANCE      = 4    # per channel, 8-bit (requirements R4)
CALL_TIMEOUT_S = 900.0
WAIT_TIMEOUT_S = 900.0
ALL_ENTRIES    = 1000000
DEFAULT_SCENE  = "Default Scene"
IMAGE_SIZE     = (480, 320)

GENERIC_ONLY     = "generic_only"
SPECIALIZED_ONLY = "specialized_only"
GENERIC_THEN     = "generic_then_specialized"

# erhe::primitive::Texgen_mode by its property names, the brushed metal material's default (Uv 1) last.
BRUSHED_TEXGEN_MODES = ["Uv 0", "Uv 2", "World XY", "World XZ", "World YZ", "Node XY", "Node XZ", "Node YZ", "Tangent",
                        "Terrain UV", "Uv 1"]

# The values of the sparse enumerated axes (design D2.1); every other enumerated axis has 0 .. value_count - 1.
SPARSE_AXIS_VALUES = {"SHADOW_FILTER": {0, 2, 4, 6}, "SHADOW_DEPTH_BITS": {0, 16, 24, 32}}
if sys.platform == "darwin":
    SPARSE_AXIS_VALUES["SHADOW_DEPTH_BITS"] = {0, 16, 32}  # Apple GPUs have no 24-bit depth format

LOG_SYNC_BUILD        = "new specialized variant (entries now"
LOG_BACKGROUND_BUILD  = "new specialized variant (key "
LOG_GENERIC_BUILD     = "compiling new generic variant"
LOG_DRAINED           = "Shader variants: queue drained"
LOG_STALE             = re.compile(r"sources changed, (\d+) specialized variants stale")
LOG_RELOAD_OK         = "Shader program reload OK"
LOG_SHADOW_DEPTH      = re.compile(r"requested depth bits = (\d+) -> format = \w+, ERHE_SHADOW_DEPTH_BITS = (\d+)")
LOG_SPECIALIZED_ERROR = "specialized variant failed to build"
LOG_GENERIC_ERROR     = "generic variant failed to build"

DEFAULT_CAMERA   = {"eye": [0.0, 2.5, 6.0], "target": [0.0, 0.4, 0.0], "fov_y_degrees": 45.0, "near": 0.1, "far": 100.0}
# erhe::primitive::Material_blending_mode values.
BLENDING_ALPHA_BLEND = 1
BLENDING_MULTIPLY    = 2
BLENDING_SCREEN_DOOR = 5
BLENDING_ALPHA_TEST  = 6

MATERIALS_CAMERA = {"eye": [0.0, 6.0, 9.0], "target": [0.0, 0.3, 0.0], "fov_y_degrees": 45.0, "near": 0.1, "far": 100.0}
TERRAIN_CAMERA   = {"eye": [132.0, 26.0, 90.0], "target": [132.0, -8.0, 32.0], "fov_y_degrees": 45.0, "near": 0.5,
                    "far": 500.0, "shadow_range": 80.0}
WIND_CAMERA      = {"eye": [0.0, 4.0, 14.0], "target": [0.0, 2.0, 0.0], "fov_y_degrees": 45.0, "near": 0.1, "far": 100.0}


# --- Editor session -----------------------------------------------------------------------------------

def prepare_work_directory(name, path, *, copy_shaders=False, shader_monitor=False, validation=True):
    """logs/shader_variant_verify/<name>/: config/ as committed, res/, no caches, path in the editor settings."""
    work = os.path.join(OUT_DIR, name)
    res = os.path.join(work, "res")
    # rmtree() does not follow links, so the clone's res/ stays.
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(os.path.join(work, "logs"))
    archive = subprocess.run(["git", "archive", "HEAD", "config"], cwd=REPO_ROOT, check=True, capture_output=True)
    with tarfile.open(fileobj=io.BytesIO(archive.stdout)) as tar:
        if hasattr(tarfile, "data_filter"):
            tar.extractall(work, filter="data")
        else:
            tar.extractall(work)  # an older Python; the archive is git's own
    source = os.path.join(REPO_ROOT, "res")
    if copy_shaders:
        os.mkdir(res)
        for entry in os.listdir(source):
            if entry == "shaders":
                shutil.copytree(os.path.join(source, entry), os.path.join(res, entry))
            else:
                editor_build.link(os.path.join(source, entry), os.path.join(res, entry))
    else:
        editor_build.link(source, res)

    def edit(file_name, function):
        file_path = os.path.join(work, "config", "editor", file_name)
        with open(file_path, encoding="utf-8") as handle:
            data = json.load(handle)
        function(data)
        with open(file_path, "w", encoding="utf-8") as handle:
            json.dump(data, handle, indent=4)

    def edit_settings(data):
        data["_version"] = max(data.get("_version", 0), bench.editor_settings_version())
        data["shader_variant_path"] = path

    def edit_graphics(data):
        data["shader_monitor_enabled"] = shader_monitor
        data["vulkan"]["vulkan_validation_layers"] = validation

    edit("editor_settings.json", edit_settings)
    edit("erhe_graphics.json", edit_graphics)
    return work


def launch(args, work):
    # The default start edit (lod_enabled off) enters no Color_pass_environment field, so it keeps the walk needs
    # (design D16.4): the switch group checks that the builds the walk queued finish.
    return Editor(args.editor, work)


class Session:
    def __init__(self, args, name, path, **prepare):
        self.name = name
        self.validation = not args.no_validation
        self.work = prepare_work_directory(name, path, validation=self.validation, **prepare)
        self.e = launch(args, self.work)

    def stop(self):
        self.e.stop()
        log = self.e.read_log()
        if self.validation:
            messages = [line for line in log.splitlines() if ("VUID-" in line) or ("Validation Error" in line)]
            check(f"{self.name}: no Vulkan validation message", not messages, "; ".join(messages[:3])[:600])

    def call(self, tool, arguments=None):
        """An editor frame may outlast the server's request timeout here: a change to the lights or materials compiles a
        generic shader per key in it, and a hot reload every one. A call that reads or sets a state is asked again;
        one that creates or changes content is made once, and the next call waits until its frames are done."""
        repeatable = tool.startswith(("get_", "set_")) or tool in ("wait_frames", "render_scene_image")
        deadline = time.monotonic() + WAIT_TIMEOUT_S
        while True:
            try:
                result = self.e.call(tool, arguments, timeout_s=CALL_TIMEOUT_S)
                break
            except RuntimeError as error:
                if ("Request timed out" not in str(error)) or not repeatable or (time.monotonic() > deadline):
                    raise
        if not repeatable:
            self.wait_frames(2)
        return result

    def wait_frames(self, frames):
        self.call("wait_frames", {"frames": frames})

    def log(self):
        return self.e.read_log()

    def wait_until(self, condition, what):
        """Each reading of the condition takes a frame at least (an MCP call), so this is no busy loop."""
        deadline = time.monotonic() + WAIT_TIMEOUT_S
        while True:
            result = condition()
            if result:
                return result
            if time.monotonic() > deadline:
                raise RuntimeError(f"timed out waiting for {what}")
            self.wait_frames(1)

    def wait_idle(self):
        """Editor.wait_idle()'s condition, read through call()."""
        streak = 0
        deadline = time.monotonic() + WAIT_TIMEOUT_S
        while streak < 3:
            status = self.call("get_async_status")
            settled = status.get("idle", False) and all(
                status.get(field, 0) == 0 for field in ("pending_scene_commits", "queued_operations", "asset_loads"))
            streak = (streak + 1) if settled else 0
            if time.monotonic() > deadline:
                raise RuntimeError("editor not idle")

    def variants(self, describe=False):
        return self.call("get_shader_variants", {"limit": ALL_ENTRIES, "describe": describe})

    def wait_variants_rest(self):
        """Returns once the shader_variants owner reads at rest in three consecutive frames. Other owners (per program
        statistics jobs) stay busy for minutes and are not waited for."""
        deadline = time.monotonic() + WAIT_TIMEOUT_S
        streak = 0
        while streak < 3:
            status = self.call("get_async_status")
            counts = status.get("background", {}).get("shader_variants")
            if counts is None:
                raise RuntimeError("get_async_status has no shader_variants owner")
            streak = (streak + 1) if not any(counts.values()) else 0
            if time.monotonic() > deadline:
                raise RuntimeError("the shader_variants queue did not drain")

    def set_path(self, path):
        self.call("set_graphics_settings", {"shader_variant_path": path})
        # Applied by the frame boundary step of a later frame.
        self.wait_until(lambda: self.variants()["shader_variant_path"] == path, f"path {path}")

    def render(self, scene, camera, label, shader_debug=0, mesh_form=None, solid_wireframe=False):
        path = os.path.join(self.work, "logs", "images", f"{label}.png")
        arguments = {"scene": scene, "camera": camera, "width": IMAGE_SIZE[0], "height": IMAGE_SIZE[1], "output": "png",
                     "msaa_samples": 0, "path": path, "shader_debug": shader_debug}
        if mesh_form is not None:
            arguments["mesh_form"] = mesh_form
        if solid_wireframe:
            arguments["solid_wireframe"] = True
        self.call("render_scene_image", arguments)
        return Image.open(path).convert("RGB")

    def open_variants_scene(self):
        return self.e.open_foreign(write_source_scene(os.path.join(self.work, "logs")))


def difference(a, b):
    """(largest per channel difference, count of pixels above the tolerance)."""
    bands = ImageChops.difference(a, b).split()
    largest = max(band.getextrema()[1] for band in bands)
    over = bands[0]
    for band in bands[1:]:
        over = ImageChops.lighter(over, band)
    return largest, sum(over.histogram()[TOLERANCE + 1:])


def is_blank(image):
    return all(low == high for low, high in image.getextrema())


def parse_describe(text):
    values = {}
    for line in text.splitlines():
        if match := re.fullmatch(r"ERHE_(\w+) = (\d+)", line):
            values[match.group(1)] = int(match.group(2))
        elif match := re.fullmatch(r"// ERHE_(\w+) is not defined", line):
            values[match.group(1)] = 0
    return values


def entries_by_hash(variants):
    return {entry["key_hash"]: entry for entry in variants["entries"]}


# --- Test content -------------------------------------------------------------------------------------

def texture_rows(function):
    """Rows of flat RGBA bytes, as pav.png_bytes() takes them."""
    return [[channel for x in range(16) for channel in function(x, y)] for y in range(16)]


TEXTURES = {
    "base":      lambda x, y: (230, 200, 40, 255) if ((x // 4 + y // 4) % 2) == 0 else (40, 60, 160, 160),
    "orm":       lambda x, y: (255, 40 + 12 * x, 16 * y, 255),
    "normal":    lambda x, y: (128 + int(60 * math.sin(x)), 128 + int(60 * math.sin(y)), 230, 255),
    "occlusion": lambda x, y: (120 + 8 * y, 255, 255, 255),
    "emissive":  lambda x, y: (0, 16 * x, 0, 255) if (x % 4) == 0 else (0, 0, 0, 255)
}


def write_source_scene(directory):
    """variants.gltf: one box whose material samples every texture, which puts them in the content library."""
    builder = pav.Gltf_builder()
    names = list(TEXTURES)
    for name in names:
        with open(os.path.join(directory, f"{name}.png"), "wb") as handle:
            handle.write(pav.png_bytes(16, 16, texture_rows(TEXTURES[name])))
    slot = {name: {"index": index} for index, name in enumerate(names)}
    document = {
        "asset": {"version": "2.0", "generator": "shader_variant_verify.py"},
        "scene": 0, "scenes": [{"nodes": [0]}],
        "nodes": [{"name": "Source Box", "mesh": 0, "translation": [-6.0, 0.5, 0.0]}],
        "meshes": [{"name": "box", "primitives": [builder.primitive(pav.make_box(0.5, 0.5, 0.5), 0)]}],
        "materials": [{"name": "Source", "normalTexture": slot["normal"], "occlusionTexture": slot["occlusion"],
                       "emissiveTexture": slot["emissive"], "emissiveFactor": [1.0, 1.0, 1.0],
                       "pbrMetallicRoughness": {"baseColorTexture": slot["base"], "metallicRoughnessTexture": slot["orm"]}}],
        "textures": [{"source": index, "sampler": 0} for index in range(len(names))],
        "samplers": [{"magFilter": 9729, "minFilter": 9987, "wrapS": 10497, "wrapT": 10497}],
        "images": [{"uri": f"{name}.png", "name": name} for name in names],
        "accessors": builder.accessors, "bufferViews": builder.views
    }
    binary = builder.padded_binary()
    document["buffers"] = [{"uri": "variants.bin", "byteLength": len(binary)}]
    with open(os.path.join(directory, "variants.bin"), "wb") as handle:
        handle.write(binary)
    path = os.path.join(directory, "variants.gltf")
    with open(path, "w", encoding="utf-8") as handle:
        json.dump(document, handle)
    return path


def material_list(textures):
    """(name, material fields): the material axes of requirements M1."""
    def slots(**overrides):
        result = {}
        for slot, name in (("base_color", "base"), ("metallic_roughness", "orm"), ("normal", "normal"),
                           ("occlusion", "occlusion"), ("emissive", "emissive")):
            result[slot] = dict({"texture": textures[name], "wrap": "repeat"}, **overrides)
        return result

    materials = []
    for bxdf in ("unlit", "isotropic_brdf", "anisotropic_brdf", "anisotropic_slope", "anisotropic_engine_ready", "leaf"):
        materials.append((f"Bxdf {bxdf}", {"bxdf_model": bxdf, "base_color": [0.8, 0.4, 0.2], "roughness": [0.2, 0.6],
                                           "metallic": 0.5}))
    for blending in ("alpha_blend", "multiply", "add", "subtract", "screen_door", "alpha_test"):
        materials.append((f"Blending {blending}", {"blending_mode": blending, "base_color": [0.3, 0.7, 0.5],
                                                   "opacity": 0.6, "alpha_cutoff": 0.5, "texture_samplers":
                                                   {"base_color": {"texture": textures["base"], "wrap": "repeat"}}}))
    materials.append(("Brushed", {"bxdf_model": "anisotropic_brdf", "use_circular_brushed_metal": True,
                                  "use_aniso_control": True, "metallic": 1.0, "roughness": [0.15, 0.5]}))
    materials.append(("Textured", {"texture_samplers": slots(), "emissive": [1.0, 1.0, 1.0]}))
    materials.append(("Textured Transform", {"texture_samplers": slots(scale=[2.0, 3.0], offset=[0.25, 0.1], rotation=0.4),
                                             "emissive": [1.0, 1.0, 1.0]}))
    materials.append(("Texgen World", {"texture_samplers": slots(texgen_mode=4), "emissive": [1.0, 1.0, 1.0]}))
    materials.append(("Texgen Node", {"texture_samplers": slots(texgen_mode=7), "emissive": [1.0, 1.0, 1.0]}))
    for space in ("world", "node"):
        materials.append((f"Detail {space}", {
            "detail_blend": True, "detail_blend_noise_amount": 0.5, "detail_blend_noise_scale": 4.0,
            "detail_blend_noise_space": space, "texture_samplers": {
                "base_color": {"texture": textures["base"], "wrap": "repeat"},
                # the node space material's detail texture uses a texgen mode (4: world_xz)
                "detail_blend": {"texture": textures["orm"], "wrap": "repeat", "texgen_mode": 4 if space == "node" else 0}}}))
    return materials


def build_materials_scene(s):
    """The imported texture scene with a ground, a box or sphere per material, and every light type."""
    scene = s.open_variants_scene()
    s.wait_idle()
    listed = [texture["name"] for texture in s.call("get_scene_textures", {"scene_name": scene})["textures"]]
    textures = {}
    for name in TEXTURES:
        matches = [candidate for candidate in listed if name in candidate]
        if not matches:
            raise RuntimeError(f"no texture '{name}' in the imported scene: {listed}")
        textures[name] = matches[0]
    lights = [
        ("Sun", "directional", True, [3.0, 8.0, 4.0], 2.0), ("Fill", "directional", False, [-3.0, 8.0, 4.0], 0.5),
        ("Spot A", "spot", True, [-4.0, 4.0, 1.0], 80.0), ("Spot B", "spot", True, [4.0, 4.0, 1.0], 80.0),
        ("Spot C", "spot", False, [0.0, 4.0, 3.0], 40.0), ("Spot D", "spot", False, [0.0, 4.0, -3.0], 40.0),
        ("Point A", "point", True, [-2.0, 2.5, 2.0], 20.0), ("Point B", "point", True, [2.0, 2.5, 2.0], 20.0),
        ("Point C", "point", False, [-2.0, 2.5, -2.0], 15.0), ("Point D", "point", False, [2.0, 2.5, -2.0], 15.0)
    ]
    for name, kind, shadow, position, intensity in lights:
        s.call("create_light", {"scene_name": scene, "name": name, "type": kind, "cast_shadow": shadow,
                                "position": position, "intensity": intensity})
    s.wait_idle()
    # Directional and spot lights shine along their local -Z: pitched down.
    for name, kind, _shadow, _position, _intensity in lights:
        if kind != "point":
            half = math.radians(-70.0) * 0.5
            s.call("set_node_transform", {"scene_name": scene, "node_name": name,
                                          "rotation_xyzw": [math.sin(half), 0.0, 0.0, math.cos(half)]})
    s.wait_idle()
    materials = material_list(textures)
    for name, fields in materials:
        s.call("create_material", dict(fields, scene_name=scene, name=name))
    s.call("create_material", {"scene_name": scene, "name": "Ground", "base_color": [0.6, 0.6, 0.55], "roughness": 0.9})
    s.wait_idle()
    # A two channel normal map encoding, a property edit_material has no field for.
    s.call("set_item_property", {"scene_name": scene, "item_name": "Textured Transform", "property": "normalmap_encoding",
                                 "value": "Right Handed X+Y (RG)"})
    s.wait_idle()
    s.call("create_shape", {"scene_name": scene, "shape": "box", "name": "Floor", "size": [16.0, 0.2, 10.0],
                            "position": [0.0, -0.1, 0.0], "motion_mode": "none", "material_name": "Ground"})
    for index, (name, _fields) in enumerate(materials):
        column, row = index % 6, index // 6
        position = [(column - 2.5) * 1.6, 0.6, (row - 1.5) * 1.8]
        shape = {"scene_name": scene, "name": f"Object {name}", "position": position, "motion_mode": "none",
                 "material_name": name}
        if (index % 2) == 0:
            shape.update(shape="box", size=[1.0, 1.0, 1.0])
        else:
            shape.update(shape="uv_sphere", radius=0.55, slice_count=24, stack_count=16)
        s.call("create_shape", shape)
    s.wait_idle()
    return scene


def build_terrain_scene(s, scene_of_textures):
    """A small noise terrain with layer materials, macro variation and wetness; in the materials scene."""
    s.call("terrain_create", {"scene_name": scene_of_textures, "name": "Terrain", "position": [100.0, -10.0, 0.0],
                              "region_size": 64, "region_min": [0, 0], "region_count": [1, 1],
                              "fill": {"kind": "noise", "amplitude": 8.0, "feature_size": 40.0}})
    for name, color in (("Layer Flat", [0.3, 0.6, 0.2]), ("Layer Steep", [0.5, 0.4, 0.3])):
        s.call("create_material", {"scene_name": scene_of_textures, "name": name, "base_color": color, "roughness": 0.8})
    s.wait_idle()
    s.call("terrain_set_palette", {"scene_name": scene_of_textures, "terrain_name": "Terrain",
                                   "entries": ["Layer Flat", "Layer Steep"], "rule": {"flat": 0, "steep": 1}})
    height_map = next(t["name"] for t in s.call("get_scene_textures", {"scene_name": scene_of_textures})["textures"]
                      if "orm" in t["name"])
    s.call("terrain_set_surface", {"scene_name": scene_of_textures, "terrain_name": "Terrain", "macro_variation": True,
                                   "height_map": height_map, "height_blend": True})
    s.wait_idle()
    s.call("terrain_stroke", {"scene_name": scene_of_textures, "terrain_name": "Terrain", "operation": "wet",
                              "points": [[132.0, 40.0]], "radius": 16.0})
    s.wait_idle()


def build_wind_scene(s):
    before = set(s.e.scene_names())
    s.call("create_scene")
    scene = s.wait_until(lambda: next(iter(sorted(set(s.e.scene_names()) - before)), None), "the new scene")
    s.wait_idle()
    s.call("create_light", {"scene_name": scene, "name": "Sun", "type": "directional", "intensity": 3.0,
                            "position": [0.0, 10.0, 8.0]})
    s.wait_idle()
    s.call("level_place_pieces", {"scene_name": scene, "pieces": [
        {"shape": "nature.tree", "position": [-3.0, 0.0, 0.0]}, {"shape": "nature.grass_tuft", "position": [1.0, 0.0, 2.0]},
        {"shape": "nature.rock", "position": [3.0, 0.0, 0.0]}]})
    s.call("set_scene_settings", {"scene_name": scene, "merge": True, "settings": {
        "_version": 5, "wind": {"_version": 2, "enabled": True, "direction_deg": 0.0, "speed": 8.0, "turbulence": 3.0,
                                "gust_strength": 0.0, "gust_size": 20.0}}})
    s.wait_idle()
    # The wind time moves by advance_time alone, so the two renders of a comparison see one pose.
    s.call("advance_time", {"seconds": 1.3})
    s.wait_until(lambda: s.call("advance_time", {}).get("pending_seconds", 0.0) <= 0.0, "the wind time step")
    return scene


# --- --only-images ------------------------------------------------------------------------------------

class Image_checks:
    def __init__(self, s):
        self.s = s
        self.drawn_values = {}  # axis name -> set of values a render drew
        self.largest = {}       # scene -> largest difference of its renders

    def record_drawn(self, entries):
        for entry in entries:
            for name, value in parse_describe(entry["describe"]).items():
                self.drawn_values.setdefault(name, set()).add(value)

    def used_frames(self):
        return {entry["key_hash"]: entry["used_frame"] for entry in self.s.variants()["entries"]}

    def drawn_since(self, before):
        """The entries a draw or resolution stamped since the used_frames() snapshot before."""
        return [entry for entry in self.s.variants(describe=True)["entries"]
                if (entry["used_frame"] is not None) and (entry["used_frame"] != before.get(entry["key_hash"]))]

    def generic_render(self, label, render):
        """Runs render on generic_only; returns its result and the entries it drew. Coverage counts the entries
        drawn through their generic shader alone (the viewports are hidden, so nothing else stamps meanwhile)."""
        s = self.s
        s.set_path(GENERIC_ONLY)
        before = self.used_frames()
        result = render()
        drawn = self.drawn_since(before)
        generic = [e for e in drawn if (e["generic_key_hash"] is not None) and (e["path"] == "generic")]
        other = [e for e in drawn if (e["generic_key_hash"] is not None) and (e["path"] != "generic")]
        if other:
            check(f"{label}: generic_only draws the generic shaders", False,
                  f"{len(other)} of {len(drawn)} drawn entries on another path")
        self.record_drawn(generic)
        return result, generic

    def compare(self, scene, camera, label, expected_debug=None, generic_expected=True, **render_arguments):
        # Generic first: an entry that specialized_only creates has no generic shader for later renders.
        s = self.s
        generic_image, drawn = self.generic_render(
            f"images {label}", lambda: s.render(scene, camera, f"{label}_generic", **render_arguments))
        keys = {e["key_hash"] for e in drawn}
        if generic_expected and not keys:
            check(f"images {label}: generic_only draws the generic shaders", False, "no entry drawn generic")
        if expected_debug is not None:
            values = {parse_describe(e["describe"]).get("SHADER_DEBUG") for e in drawn}
            check(f"images {label}: a key with SHADER_DEBUG = {expected_debug} is drawn", expected_debug in values)

        s.set_path(SPECIALIZED_ONLY)
        specialized_image = s.render(scene, camera, f"{label}_specialized", **render_arguments)
        # specialized_only stamps no need, so the keys of the generic render are read back.
        entries = entries_by_hash(s.variants())
        other = [key for key in keys if entries[key]["path"] != "specialized"]
        if other:
            check(f"images {label}: specialized_only draws the specialized shaders", False,
                  f"{len(other)} of {len(keys)} entries on another path")
        s.set_path(GENERIC_ONLY)

        largest, over = difference(generic_image, specialized_image)
        self.largest[scene] = max(self.largest.get(scene, 0), largest)
        check(f"images {label}: generic and specialized within {TOLERANCE}/256", largest <= TOLERANCE,
              f"largest difference {largest}, {over} pixels above")
        if expected_debug is None:
            check(f"images {label}: the image is not blank", not is_blank(specialized_image))
        return drawn

    def compare_ids(self, scene, camera, label):
        """The id pass (get_visible_entries) of both paths: every primitive's pixel count is the same."""
        s = self.s
        arguments = {"scene_name": scene, "position": camera["eye"], "target": camera["target"],
                     "fov_y_degrees": camera["fov_y_degrees"], "near": camera["near"], "far": camera["far"],
                     "width": IMAGE_SIZE[0], "height": IMAGE_SIZE[1]}
        generic, drawn = self.generic_render(f"ids {label}", lambda: s.call("get_visible_entries", arguments))
        s.set_path(SPECIALIZED_ONLY)
        specialized = s.call("get_visible_entries", arguments)
        s.set_path(GENERIC_ONLY)

        def counts(reply):
            return {(e["node_name"], e["primitive_index"]): e["pixels"] for e in reply["entries"]}
        generic_counts, specialized_counts = counts(generic), counts(specialized)
        differing = sorted(key for key in set(generic_counts) | set(specialized_counts)
                           if generic_counts.get(key) != specialized_counts.get(key))
        check(f"ids {label}: generic and specialized id passes cover the same pixels", not differing,
              "; ".join(f"{name}[{index}]: {generic_counts.get((name, index))} / {specialized_counts.get((name, index))}"
                        for name, index in differing[:8]))
        return drawn


def drawn_modes(drawn, variant):
    """The MATERIAL_BLENDING_MODE values of the drawn entries whose key sets the bool axis variant."""
    modes = set()
    for entry in drawn:
        values = parse_describe(entry["describe"])
        if values.get(variant) == 1:
            modes.add(values.get("MATERIAL_BLENDING_MODE"))
    return modes


def check_drawn_modes(label, drawn, variant, wanted):
    """The generic render drew a key of variant for every blending mode of wanted (Material_blending_mode values)."""
    missing = set(wanted) - drawn_modes(drawn, variant)
    check(f"{label}: {variant} drawn generic for blending modes {sorted(wanted)}", not missing,
          f"modes {sorted(missing)} not drawn")


def preset_variants():
    """(label, set_graphics_preset fields): the environment axes of requirements M1."""
    variants = [(f"filter_{name}", {"shadow_filter": name}) for name in ("hard", "pcf_2x2", "pcf_4x4", "pcf_6x6")]
    variants += [(f"bias_{name}", {"shadow_bias": name}) for name in ("slope_scaled", "receiver_plane", "normal_offset")]
    variants += [("technique_distance", {"shadow_technique": "distance"}), ("technique_depth", {"shadow_technique": "depth"}),
                 ("depth_16", {"shadow_depth_bits": 16}), ("depth_32", {"shadow_depth_bits": 32}),
                 ("shadow_tint", {"shadow_tint": True}), ("no_shadows", {"shadow_enable": False}),
                 ("clustered", {"light_shading": "clustered"}), ("aa_off", {"specular_anti_aliasing": "off"}),
                 ("aa_finite", {"specular_anti_aliasing": "finite_difference"}), ("flat_color", {"flat_draw_color": True})]
    counts = ("directional_shadow_light_count", "directional_unshadowed_light_count", "spot_shadow_light_count",
              "spot_unshadowed_light_count", "point_shadow_light_count", "point_unshadowed_light_count")
    for limit in (0, 1, 8):
        variants.append((f"lights_{limit}", {name: limit for name in counts}))
    return variants


def substituted_depth_bits(log):
    """The shadow depth bit counts the device has no format for: every logged request for one got another."""
    given = {}
    for requested, axis_value in LOG_SHADOW_DEPTH.findall(log):
        given.setdefault(int(requested), set()).add(int(axis_value))
    return {requested for requested, values in given.items() if requested not in values}


def check_axis_coverage(checks, axes, log):
    unavailable = {"SHADOW_DEPTH_BITS": substituted_depth_bits(log)}
    if unavailable["SHADOW_DEPTH_BITS"]:
        print(f"  no shadow depth format on this device, not required: {sorted(unavailable['SHADOW_DEPTH_BITS'])} bits")
    run_time = [axis for axis in axes if axis["class"] != "compile_time"]
    missing = []
    for axis in run_time:
        seen = checks.drawn_values.get(axis["name"], set())
        if axis["type"] == "bool":
            wanted = {0, 1} - seen
        elif axis["value_count"] == 0:  # a count axis: 0, 1 and more than 1
            wanted = {0, 1} - seen
            if not any(value > 1 for value in seen):
                wanted.add(">1")
        else:
            wanted = SPARSE_AXIS_VALUES.get(axis["name"], set(range(axis["value_count"]))) - seen
            wanted -= unavailable.get(axis["name"], set())
        if wanted:
            missing.append(f"{axis['name']}: {sorted(wanted, key=str)}")
    check(f"images: every value of the {len(run_time)} run-time axes is drawn", not missing, "; ".join(missing))
    # For Part C: the candidate axes of requirements M1 that the scenes hold at one value.
    candidates = [axis for group in bench.CONVERSION_GROUPS.values() for axis in group] + bench.UNGROUPED_CANDIDATES
    single = [name for name in candidates if len(checks.drawn_values.get(name, set())) < 2]
    print(f"  candidate axes drawn with fewer than 2 values: {', '.join(single) if single else 'none'}")


def group_images(args):
    print("\n== --only-images: generic_only against specialized_only ==")
    s = Session(args, "images", GENERIC_ONLY)
    try:
        s.call("advance_time", {"mode": "manual"})
        s.wait_idle()
        # Hidden viewports stamp no entry: a render's coverage is its own draws.
        for viewport in s.call("get_viewports")["viewports"]:
            if viewport["kind"] == "window":
                s.call("set_window_visibility", {"title": viewport["title"], "visible": False})
        s.wait_idle()
        checks = Image_checks(s)
        checks.compare(DEFAULT_SCENE, DEFAULT_CAMERA, "default")

        # The indirect diffuse producers tick while one scene alone is open.
        s.call("set_indirect_diffuse", {"source": "ddgi"})
        s.call("set_ddgi", {"enabled": True})
        s.wait_until(lambda: s.call("set_ddgi", {}).get("active", False), "the DDGI probe volume")
        s.wait_frames(120)
        # Hysteresis 1 freezes the probe atlases, so both renders sample one field.
        s.call("set_ddgi", {"hysteresis": 1.0})
        s.wait_frames(4)
        checks.compare(DEFAULT_SCENE, DEFAULT_CAMERA, "ddgi")
        s.call("set_indirect_diffuse", {"source": "ambient"})

        materials = build_materials_scene(s)
        checks.compare(materials, MATERIALS_CAMERA, "materials")
        # The id pass of the alpha-tested materials discards with the mode their records name.
        id_drawn = checks.compare_ids(materials, MATERIALS_CAMERA, "materials")
        check_drawn_modes("ids materials", id_drawn, "VARIANT_ID_RENDER", {BLENDING_SCREEN_DOOR, BLENDING_ALPHA_TEST})
        # SOLID_WIREFRAME: the solid wireframe style over the fill of the shapes.
        checks.compare(materials, MATERIALS_CAMERA, "solid_wireframe", solid_wireframe=True)

        current = s.call("set_graphics_preset", {})
        for label, fields in preset_variants():
            s.call("set_graphics_preset", fields)
            s.wait_idle()
            # A flat draw color variant has no generic shader (Shader_variant_cache::uses_generic_locked()).
            drawn = checks.compare(materials, MATERIALS_CAMERA, label, generic_expected="flat_draw_color" not in fields)
            if label == "shadow_tint":
                # The tint map of the blended casters, read by the lit color the image compares.
                check_drawn_modes(f"images {label}", drawn, "VARIANT_SHADOW_TINT",
                                  {BLENDING_ALPHA_BLEND, BLENDING_MULTIPLY, BLENDING_SCREEN_DOOR, BLENDING_ALPHA_TEST})
            restore = {name: current[name] for name in fields if name in current}
            missing = sorted(set(fields) - set(restore))
            if missing:
                raise RuntimeError(f"set_graphics_preset reports no {missing} to restore")
            s.call("set_graphics_preset", restore)
            s.wait_idle()

        # Every texgen mode of the circular brushed metal block, a material edit; the list ends at the default.
        for mode in BRUSHED_TEXGEN_MODES:
            s.call("set_item_property", {"scene_name": materials, "item_name": "Brushed",
                                         "property": "circular_brushed_metal_texgen_mode", "value": mode})
            s.wait_idle()
            checks.compare(materials, MATERIALS_CAMERA, "brushed_" + mode.lower().replace(" ", "_"))

        axes = s.variants()["axes"]
        debug_modes = next(axis["value_count"] for axis in axes if axis["name"] == "SHADER_DEBUG")
        for mode in range(1, debug_modes):
            checks.compare(materials, MATERIALS_CAMERA, f"debug_{mode:02d}", expected_debug=mode, shader_debug=mode)

        # The bake needs the scene's export settings.
        s.call("set_scene_settings", {"scene_name": materials, "merge": True,
                                      "settings": {"_version": 3, "export_settings": {}}})
        s.wait_idle()
        job = wait_for_save(s.call, s.call("bake_world_space_meshes", {"scene_name": materials}), WAIT_TIMEOUT_S)
        if job.get("state") != "done":
            raise RuntimeError(f"bake_world_space_meshes: {job}")
        s.wait_idle()
        state = s.call("get_world_space_meshes", {"scene_name": materials})
        check("images: the World-space meshes are baked",
              (state.get("missing_count") == 0) and (state.get("valid_count", 0) > 0), str(state)[:300])
        checks.compare(materials, MATERIALS_CAMERA, "world_space", mesh_form="world_space")

        build_terrain_scene(s, materials)
        checks.compare(materials, TERRAIN_CAMERA, "terrain")

        wind = build_wind_scene(s)
        checks.compare(wind, WIND_CAMERA, "wind")


        nodes = s.call("get_scene_nodes", {"scene_name": materials})["nodes"]
        for node in nodes:
            if node.get("name", "").startswith("Object "):
                s.call("set_item_property", {"item_id": node["id"], "property": "lightmapped", "value": "true"})
        s.wait_idle()
        s.call("set_active_scene", {"scene_name": materials})  # the lightmap bake tools work on it
        s.call("lightmap_set_render", {"enabled": True})
        s.call("lightmap_prepare_tiles", {"scene_name": materials})
        s.wait_until(lambda: not s.call("get_async_status").get("lightmap_prepare", {}).get("in_flight", True),
                     "the lightmap prepare")
        s.wait_idle()
        s.call("lightmap_bake_gbuffer", {})
        s.call("lightmap_bake_direct", {"scene_name": materials})
        s.wait_idle()
        checks.compare(materials, MATERIALS_CAMERA, "lightmap")
        s.call("lightmap_set_render", {"enabled": False})

        check_axis_coverage(checks, axes, s.log())
        check("images: every generic shader built", LOG_GENERIC_ERROR not in s.log())
        for scene, largest in checks.largest.items():
            print(f"  largest difference in {scene}: {largest}")
    finally:
        s.stop()


# --- --only-switch ------------------------------------------------------------------------------------

def group_switch(args):
    print("\n== --only-switch: cold drain and path switches ==")
    s = Session(args, "switch", GENERIC_THEN)
    try:
        s.wait_idle()
        s.wait_variants_rest()
        variants = s.variants()
        entries = variants["entries"]
        with_generic = [e for e in entries if e["generic_key_hash"] is not None]
        check("switch: the editor started on generic_then_specialized with entries",
              (variants["shader_variant_path"] == GENERIC_THEN) and bool(with_generic), f"{len(with_generic)} entries")
        unpublished = [e["state"] for e in entries if e["state"] != "published"]
        check("switch: every entry is published after the drain", not unpublished, f"{len(unpublished)} of {len(entries)}: "
              f"{sorted(set(unpublished))}")
        check("switch: no build failed", variants["counts"]["failed"] == 0, str(variants["counts"]))
        check("switch: the log has the drain summary", LOG_DRAINED in s.log())

        images = {}
        for path in (GENERIC_ONLY, SPECIALIZED_ONLY, GENERIC_THEN):
            s.set_path(path)
            s.wait_variants_rest()
            variants = s.variants()
            counts = variants["counts"]
            total = variants["entry_count"]
            generic = sum(1 for e in variants["entries"] if e["generic_key_hash"] is not None)
            if path == GENERIC_ONLY:
                ok = (counts["published"] == total - generic) and (counts["stand_in"] == generic) and (counts["built"] == generic)
            else:
                ok = (counts["published"] == total) and (counts["stand_in"] == 0) and (counts["built"] == 0)
            ok = ok and (counts["queued"] == 0) and (counts["building"] == 0) and (counts["failed"] == 0)
            check(f"switch: counts on {path}", ok, f"{counts}, {total} entries, {generic} with a generic shader")
            images[path] = s.render(DEFAULT_SCENE, DEFAULT_CAMERA, path)
        for path in (GENERIC_ONLY, GENERIC_THEN):
            largest, over = difference(images[path], images[SPECIALIZED_ONLY])
            check(f"switch: the image on {path} is that of specialized_only within {TOLERANCE}/256",
                  (largest <= TOLERANCE) and not is_blank(images[path]), f"largest difference {largest}, {over} pixels above")
    finally:
        s.stop()


# --- --only-edit --------------------------------------------------------------------------------------

def edit_until_new_key(s):
    """Sets the materials of the default scene to unlit, one by one, until one makes a new entry.
    Returns (material, new key hashes, log offset before that edit)."""
    materials = s.call("get_scene_materials", {"scene_name": DEFAULT_SCENE})["materials"]
    for material in materials:
        before = set(entries_by_hash(s.variants()))
        offset = len(s.log())
        s.call("edit_material", {"scene_name": DEFAULT_SCENE, "material_name": material["name"], "bxdf_model": "unlit"})
        s.wait_idle()
        s.wait_frames(4)  # the frames that draw the edited material
        new = set(entries_by_hash(s.variants())) - before
        if new:
            return material["name"], new, offset
    return None, set(), 0


def group_edit(args):
    print("\n== --only-edit: a material edit builds no generic shader ==")
    s = Session(args, "edit", GENERIC_THEN)
    try:
        s.wait_idle()
        s.wait_variants_rest()
        material, new, offset = edit_until_new_key(s)
        check("edit: a material edit makes a new key", bool(new), f"material {material}, {len(new)} new")
        if not new:
            return
        s.wait_variants_rest()
        text = s.log()[offset:]
        entries = entries_by_hash(s.variants())
        check("edit: no generic shader is built", LOG_GENERIC_BUILD not in text)
        # A key under a built generic shader has a stand-in; any other has no generic shader (Edit frames).
        background = [key for key in new if entries[key]["generic_key_hash"] is not None]
        missing = [key for key in background if f"{LOG_BACKGROUND_BUILD}{key})" not in text]
        check("edit: each new key with a stand-in is built in the background", not missing, str(missing))
        synchronous = len(new) - len(background)
        check("edit: each new key without a stand-in is built in the edit frame",
              text.count(LOG_SYNC_BUILD) == synchronous, f"{text.count(LOG_SYNC_BUILD)} built, {synchronous} expected")
        states = {key: (entries[key]["state"], entries[key]["path"]) for key in new}
        check("edit: each new entry is published after the drain",
              all(value == ("published", "specialized") for value in states.values()), str(states))
    finally:
        s.stop()


# --- --only-reload ------------------------------------------------------------------------------------

def append_to_shader(s, text):
    with open(os.path.join(s.work, "res", "shaders", "standard.frag"), "a", encoding="utf-8") as handle:
        handle.write(text)


def group_reload(args):
    print("\n== --only-reload: hot reload of standard.frag ==")
    s = Session(args, "reload", GENERIC_THEN, copy_shaders=True, shader_monitor=True)
    try:
        s.wait_idle()
        s.wait_variants_rest()
        variants = s.variants()
        published = [e["key_hash"] for e in variants["entries"] if (e["state"] == "published") and e["generic_key_hash"]]
        generics = sum(1 for g in variants["generics"] if g["built"])
        check("reload: published entries and built generic shaders before the edit", bool(published) and generics > 0,
              f"{len(published)} entries, {generics} generic shaders")
        before = s.render(DEFAULT_SCENE, DEFAULT_CAMERA, "before")
        offset = len(s.log())
        append_to_shader(s, "\n// shader_variant_verify edit\n")

        def stale_count():
            return sum(int(match.group(1)) for match in LOG_STALE.finditer(s.log()[offset:]))

        s.wait_until(lambda: stale_count() >= len(published), "the stale mark of every published entry")
        s.wait_variants_rest()
        text = s.log()[offset:]
        check("reload: every published entry is marked stale once", stale_count() == len(published),
              f"{stale_count()} stale, {len(published)} published")
        check("reload: the generic shaders reload", text.count(LOG_RELOAD_OK) >= generics,
              f"{text.count(LOG_RELOAD_OK)} reloads, {generics} generic shaders")
        missing = [key for key in published if f"{LOG_BACKGROUND_BUILD}{key})" not in text]
        check("reload: every stale entry is queued and built again", not missing, f"{len(missing)} missing")
        entries = entries_by_hash(s.variants())
        check("reload: every entry is published after the drain",
              all(entries[key]["state"] == "published" for key in published))
        largest, over = difference(before, s.render(DEFAULT_SCENE, DEFAULT_CAMERA, "after"))
        check(f"reload: the image after the reload is the one before within {TOLERANCE}/256", largest <= TOLERANCE,
              f"largest difference {largest}, {over} pixels above")
    finally:
        s.stop()


# --- --only-failure -----------------------------------------------------------------------------------

# Bxdf_model::unlit is 0: a value of one compile-time axis, specialized variants alone.
SPECIALIZED_FAILURE = ("\n#if !defined(ERHE_GENERIC) && (ERHE_BXDF_MODEL == 0)\n"
                       "#error shader_variant_verify specialized failure\n#endif\n")
GENERIC_FAILURE = "\n#if defined(ERHE_GENERIC)\n#error shader_variant_verify generic failure\n#endif\n"


def failure_specialized(args):
    s = Session(args, "failure_specialized", GENERIC_THEN, copy_shaders=True, shader_monitor=True)
    try:
        s.wait_idle()
        s.wait_variants_rest()
        shader = os.path.join(s.work, "res", "shaders", "standard.frag")
        with open(shader, encoding="utf-8") as handle:
            original = handle.read()
        # The edit below changes a key to the failing value; the reload that injects the error settles first.
        offset = len(s.log())
        append_to_shader(s, SPECIALIZED_FAILURE)
        s.wait_until(lambda: LOG_STALE.search(s.log()[offset:]), "the reload with the injected error")
        s.wait_variants_rest()
        offset = len(s.log())
        material, new, _ = edit_until_new_key(s)
        s.wait_variants_rest()
        entries = entries_by_hash(s.variants())
        failed = {key: entry for key, entry in entries.items() if entry["state"] == "failed"}
        check("failure: the specialized variant of the edited material fails", bool(new & set(failed)),
              f"material {material}, {len(new)} new, {len(failed)} failed")
        check("failure: a failed entry keeps drawing its generic shader",
              bool(failed) and all(entry["path"] == "generic" for entry in failed.values()),
              str(sorted({entry['path'] for entry in failed.values()})))
        warnings = s.log().count(LOG_SPECIALIZED_ERROR)
        s.wait_frames(30)
        check("failure: one warning per failed entry, and no retry", warnings == len(failed)
              and s.log().count(LOG_SPECIALIZED_ERROR) == warnings, f"{warnings} warnings, {len(failed)} failed")
        check("failure: the image draws", not is_blank(s.render(DEFAULT_SCENE, DEFAULT_CAMERA, "failed")))

        offset = len(s.log())
        with open(shader, "w", encoding="utf-8") as handle:
            handle.write(original)
        s.wait_until(lambda: LOG_STALE.search(s.log()[offset:]), "the reload without the error")
        s.wait_variants_rest()
        entries = entries_by_hash(s.variants())
        states = sorted({entries[key]["state"] for key in failed})
        check("failure: the hot reload queues the failed entries again and they publish", states == ["published"], str(states))
    finally:
        s.stop()


def failure_generic(args):
    # The error is in the shaders before the start: the generic shaders of the prewarm walk fail.
    name = "failure_generic"
    work = prepare_work_directory(name, GENERIC_THEN, copy_shaders=True, validation=not args.no_validation)
    with open(os.path.join(work, "res", "shaders", "standard.frag"), "a", encoding="utf-8") as handle:
        handle.write(GENERIC_FAILURE)
    s = Session.__new__(Session)
    s.name = name
    s.validation = not args.no_validation
    s.work = work
    s.e = launch(args, work)
    try:
        s.wait_idle()
        s.wait_variants_rest()
        variants = s.variants()
        failed_generics = [g for g in variants["generics"] if not g["built"]]
        check("failure: the generic shaders fail to build", bool(failed_generics),
              f"{len(failed_generics)} of {len(variants['generics'])}")
        errors = s.log().count(LOG_GENERIC_ERROR)
        check("failure: one error line per failed generic shader", errors == len(failed_generics),
              f"{errors} lines, {len(failed_generics)} failed")
        entries = [e for e in variants["entries"] if e["generic_key_hash"] in {g["key_hash"] for g in failed_generics}]
        states = sorted({(e["state"], e["path"]) for e in entries})
        check("failure: their specialized variants are built and replace the error shader",
              states == [("published", "specialized")], str(states))
        check("failure: the image draws", not is_blank(s.render(DEFAULT_SCENE, DEFAULT_CAMERA, "generic_failed")))
    finally:
        s.stop()


def group_failure(args):
    print("\n== --only-failure: shaders with an injected error ==")
    for half in (failure_specialized, failure_generic):
        try:
            half(args)
        except Exception as error:  # noqa: BLE001 - an editor that ends on one half leaves the other to run
            check(f"failure: {half.__name__} runs to its end", False, f"{type(error).__name__}: {error}"[:600])


# --- Main ---------------------------------------------------------------------------------------------

GROUPS = (("images", group_images), ("switch", group_switch), ("edit", group_edit), ("reload", group_reload),
          ("failure", group_failure))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--editor", default=editor_build.default_editor(), help="editor executable")
    parser.add_argument("--no-validation", action="store_true", help="run without the Vulkan validation layer")
    for name, _run in GROUPS:
        parser.add_argument(f"--only-{name}", action="store_true", help=f"run only the {name} group")
    args = parser.parse_args()
    args.editor = args.editor if os.path.isabs(args.editor) else os.path.join(REPO_ROOT, args.editor)
    selected = [g for g in GROUPS if getattr(args, f"only_{g[0]}")] or GROUPS
    # The RenderDoc capture layer keeps the validation layer off (doc/agents/debugging.md).
    os.environ.setdefault("VK_LOADER_LAYERS_DISABLE", "VK_LAYER_RENDERDOC_Capture")

    for name, run in selected:
        start = time.monotonic()
        try:
            run(args)
        except Exception as error:  # noqa: BLE001 - one group's failure leaves the others to run
            check(f"{name}: the group runs to its end", False, f"{type(error).__name__}: {error}"[:600])
        print(f"  {name}: {time.monotonic() - start:.0f} s")
    failed = [label for label, ok in pav.RESULTS if not ok]
    print(f"\n{len(pav.RESULTS) - len(failed)}/{len(pav.RESULTS)} checks passed")
    for label in failed:
        print(f"  FAILED: {label}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
