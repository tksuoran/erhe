#!/usr/bin/env python3
"""Editor start, drain and frame times around shader variant builds
(doc/plans/shader_variant_fast_start_design.md D21.1, D21.3).

    python3 scripts/shader_start_bench.py --editor <tree>/bin/editor [--rounds 5] [--case both|cold|warm]
        [--until start|drain|rest] [--scene <file>|default ...] [--edit [--edits <list>]] [--path <path>]
        [--draw-lists on|off] [--set [file:]key=value ...] [--env NAME=VALUE ...] [--phases] [--validation]
        [--vk-driver-files <icd.json>] [--vk-layers-disable <filter>]
    python3 scripts/shader_start_bench.py --quick --editor <a> [--editor <b>] [--b-set [file:]key=value ...]
        [--env-b NAME=VALUE ...] [--scene <file>|default ...]
    python3 scripts/shader_start_bench.py --editor <tree>/bin/editor --key-census [--scene <file>]

The editor runs --headless from logs/shader_start_bench/work/ (work_a/ and work_b/ for two editors; each its
own config/ copy from the editor's tree, logs/, spirv_cache/ and pipeline_cache/; the tree's res/ linked), so
the caches and settings of the clone stay as they are. The editor's tree is the nearest parent of the executable
with config/editor/ and src/editor/. It runs on the wall clock: wall time is what is measured, so
ERHE_DETERMINISTIC_CLOCK is removed from its environment.

Cases. cold: no spirv_cache/ or pipeline_cache/, and the driver's own disk cache off through both
__GL_SHADER_DISK_CACHE=0 (NVIDIA) and MESA_SHADER_CACHE_DISABLE=true (Mesa); AMD's driver has no such switch, so
AMD_SHADER_DISK_CACHE_PATH gives it an empty <work>/driver_cache/ in each run; on macOS the system's Metal shader cache
of the bench's own bundle identifier removed. warm: one priming run per editor
waits until every background work owner is idle (the statistics jobs store into spirv_cache/ too) and its
caches are kept in <work>/primed/; each measured run starts with hard links of them, driver cache on, so every
warm run starts from the same complete caches whatever the run before it wrote or left unfinished.

--until says what a measured run waits for before the editor exits through request_exit: start (the start
time below, the builds logged by then and the frame times up to the start), drain (also the drain and the frame
times up to it; DRAIN_IGNORED_OWNERS are not waited for) or rest (default: also every owner idle and the
--rest-frames window). --scene may be given more than once (default the default scene; "default" names it).

Two editors (--editor twice, or --editor-b; or one editor with --env-b or --b-set, which make editor B the
same executable with that environment or those settings): each round runs both, A first in even rounds and
B first in odd ones, and a comparison table prints, per scene, case and time, both medians (min-max) and B - A.
--until-separated [THRESHOLD_S] stops after 3 rounds once each compared time is decided (min-max ranges apart,
or medians closer than THRESHOLD_S), else after a later round that decides it or after --max-rounds.
--set / --b-set write [file:]dotted.key=value into the side's config/ copy (file relative to config/, default
editor/editor_settings.json; value JSON, else a string), after --path and the other options; --env / --env-b
add to the side's environment. --phases prints, for the first run of each case and editor, the startup phase
lines of its log up to the start (init, shader program builds, prewarm, first frames, pipeline batches, scene
load stages) with their time; every JSON holds them under "phases". --quick is --until start, --case cold
unless given, --rounds 3, --until-separated with two editors, and --phases.

Per run: the start time (end of tick 12; with --scene, of the 12th tick from the first of the loaded,
idle scene), the drain time (first get_async_status reply that reads idle with no background work outside
DRAIN_IGNORED_OWNERS, three frames in a row; the JSON holds, per background work owner, the first reply that
shows it busy and its drain, DRAIN_IGNORED_OWNERS included), the "Startup builds:" line (with --scene the
"Session builds:" line the editor logs at exit, which holds the scene's builds), main_ms / render_ms
over the ticks up to the drain (the JSON also over the ticks from the start to the drain, "after_start")
and over --rest-frames ticks at rest, which start once every owner is idle,
the GPU timers over those ticks and, with --edit, main_ms / render_ms / duration_ms over --edit-frames ticks
after each edit of --edits (a comma separated subset of EDITS, made in that order; default material,preset,shader):
material sets a material unlit, preset changes the shadow filter, texture assigns a content library texture to an
empty slot of a material (a scene without textures imports TEXTURE_SOURCE first), light adds an unshadowed point
light and removes it, cluster crosses the automatic clustered light shading threshold of 16 lights and back, and
shader appends a line to standard.frag (--edit turns the shader monitor on for the run). Each edit waits for the
drain first; its window also counts the variant builds and the pipeline batches the log records, and a second
table prints one line per edit with its longest tick against the R18 budget (10 ms over the rest median tick).
--path sets shader_variant_path (specialized_only, generic_then_specialized: the default and the editor's, generic_only) in the run's
editor_settings.json copy, and --draw-lists sets use_draw_lists there (on: the draw-list renderer, off: the bucket
path); the copy's _version, and that of its threading section, is raised to the editor's, which reads a field only
from a file of the field's version or later (--set raises no other _version). --edit needs --until rest.
--build-count, --switch-limit and --background-threads set threading.shader_variant_build_count,
shader_variant_switch_limit and background_thread_count there.
--validation sets vulkan_validation_layers in the run's config/ copy (the layer must be installed and found by
the loader); its messages land in the editor log, and its cost is in every time measured.
Writes one JSON and the editor log per run to logs/shader_start_bench/ and prints one table line per case and
editor (median and min-max over the runs, with the wall time of a run) and the wall time of the invocation.

--key-census makes one cold run with erhe.scene_renderer.startup at trace level and prints, from the
"Shader_variant_cache miss key" blocks, how many distinct keys remain with the varying axes and each
candidate axis, or each conversion group of the requirements ("Conversion group order"), removed from the key.
"""

from __future__ import annotations

import argparse
import datetime
import json
import os
import platform
import plistlib
import re
import shutil
import signal
import statistics
import subprocess
import sys
import time

# Per-program SPIR-V statistics jobs: analysis, not startup work; their own drain stays in owner_drain_s.
DRAIN_IGNORED_OWNERS = {"shader_session_programs"}

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import editor_build  # noqa: E402
from erhe_mcp import McpClient  # noqa: E402

REPO_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT_DIR   = os.path.join(REPO_ROOT, "logs", "shader_start_bench")
WORK_DIR  = os.path.join(OUT_DIR, "work")  # of the side that runs; use_side() sets it
LOG_FILE  = os.path.join("logs", "log.txt")
CACHES    = ("spirv_cache", "pipeline_cache")

DRIVER_CACHE_SWITCHES = {"__GL_SHADER_DISK_CACHE": "0", "MESA_SHADER_CACHE_DISABLE": "true"}
AMD_CACHE_PATH = "AMD_SHADER_DISK_CACHE_PATH"

PATHS = ("specialized_only", "generic_then_specialized", "generic_only")

TRACE_LOGGER = "erhe.scene_renderer.startup"

# The candidate run-time axes of requirements M1, by the conversion group (requirements "Conversion group order").
CONVERSION_GROUPS = {
    "14 environment": [
        "LIGHT_COUNT_DIRECTIONAL_SHADOWMAPPED", "LIGHT_COUNT_DIRECTIONAL_NOT_SHADOWMAPPED",
        "LIGHT_COUNT_SPOT_SHADOWMAPPED", "LIGHT_COUNT_SPOT_NOT_SHADOWMAPPED", "LIGHT_COUNT_POINT_SHADOWMAPPED",
        "LIGHT_COUNT_POINT_NOT_SHADOWMAPPED", "LIGHT_SHADING_CLUSTERED", "SHADOW_FILTER", "SHADOW_BIAS",
        "SHADOW_TECHNIQUE", "SHADOW_DEPTH_BITS", "USE_SHADOW_TINT", "USE_DDGI", "USE_LIGHTMAP", "SOLID_WIREFRAME"],
    "15 material model": [
        "BXDF_MODEL", "MATERIAL_BLENDING_MODE", "USE_CIRCULAR_BRUSHED_METAL", "CIRCULAR_BRUSHED_METAL_TEXGEN_MODE",
        "SPECULAR_ANTI_ALIASING"],
    "16 mesh": ["WORLD_SPACE_VERTICES", "USE_WIND"],
    "17 material textures": [
        "USE_BASE_COLOR_TEXTURE", "USE_METALLIC_ROUGHNESS_TEXTURE", "USE_NORMAL_TEXTURE", "USE_OCCLUSION_TEXTURE",
        "USE_EMISSION_TEXTURE", "BASE_COLOR_TEXGEN_MODE", "METALLIC_ROUGHNESS_TEXGEN_MODE", "NORMAL_TEXGEN_MODE",
        "OCCLUSION_TEXGEN_MODE", "EMISSIVE_TEXGEN_MODE", "IDENTITY_TEXTURE_TRANSFORM", "NORMAL_TEXTURE_ENCODING"],
    "18 material surface": [
        "USE_DETAIL_BLEND", "USE_DETAIL_BLEND_TEXTURE", "USE_DETAIL_BLEND_NOISE", "DETAIL_BLEND_TEXGEN_MODE",
        "DETAIL_BLEND_NOISE_SPACE", "USE_LAYER_MATERIALS", "USE_LAYER_HEIGHT_BLEND", "USE_LAYER_WETNESS",
        "USE_MACRO_VARIATION"],
}
# A candidate of M1 that no group of the plan converts.
UNGROUPED_CANDIDATES = ["FLAT_DRAW_COLOR"]

VARYING_PREFIX = "USE_VERTEX_VARYING_"


class Side:
    """One editor of the run: its executable, the tree its config/ and res/ come from, the environment it gets on
    top of the measurement environment, and its own working directory (so each keeps its own caches)."""

    def __init__(self, label, editor, environment, settings, work_dir):
        self.label = label
        self.settings = settings  # (config file, dotted key, value) of --set / --b-set
        self.editor = os.path.abspath(editor if os.path.isabs(editor) else os.path.join(REPO_ROOT, editor))
        self.root = tree_root(self.editor)
        self.environment = environment
        self.work_dir = work_dir
        self.bundle_identifier = "test.erhe.shader_start_bench" + re.sub(r"[^A-Za-z0-9]", "-", f".{label}" if label else "")


def tree_root(editor):
    """The clone or worktree the editor was built from: the nearest parent with config/editor/ and src/editor/."""
    directory = os.path.dirname(editor)
    while True:
        if os.path.isdir(os.path.join(directory, "config", "editor")) and os.path.isdir(os.path.join(directory, "src", "editor")):
            return directory
        parent = os.path.dirname(directory)
        if parent == directory:
            return REPO_ROOT
        directory = parent


SIDE = None  # the Side that runs; use_side() sets it


def use_side(side):
    global SIDE, WORK_DIR
    SIDE = side
    WORK_DIR = side.work_dir


def source_root():
    """The tree of the side that runs; the clone for a caller that runs no side (shader_variant_verify.py)."""
    return SIDE.root if SIDE is not None else REPO_ROOT


def read_text(path):
    try:
        with open(path, "r", encoding="utf-8", errors="replace") as handle:
            return handle.read()
    except OSError:
        return ""


# --- The system's Metal shader cache (macOS) ----------------------------------------------------------

def metal_cache_directory():
    """The system's shader cache of the side's bundle identifier; None outside macOS."""
    if sys.platform != "darwin":
        return None
    root = subprocess.run(["getconf", "DARWIN_USER_CACHE_DIR"], check=True, capture_output=True, text=True).stdout.strip()
    return os.path.join(root, SIDE.bundle_identifier)


def executable_to_launch():
    """The side's editor; on macOS a hard link of it in a bundle of the bench's own identifier, because the system
    keys its Metal shader cache by it and programs without a bundle share one cache."""
    if sys.platform != "darwin":
        return SIDE.editor
    contents = os.path.join(WORK_DIR, "bench.app", "Contents")
    shutil.rmtree(os.path.dirname(contents), ignore_errors=True)
    binaries = os.path.join(contents, "MacOS")
    os.makedirs(binaries)
    source = os.path.dirname(SIDE.editor)
    for name in [os.path.basename(SIDE.editor), *(n for n in os.listdir(source) if n.endswith(".dylib"))]:
        os.link(os.path.realpath(os.path.join(source, name)), os.path.join(binaries, name))
    with open(os.path.join(contents, "Info.plist"), "wb") as handle:
        plistlib.dump({"CFBundleExecutable": os.path.basename(SIDE.editor), "CFBundleIdentifier": SIDE.bundle_identifier,
                       "CFBundlePackageType": "APPL", "LSUIElement": True}, handle)
    return os.path.join(binaries, os.path.basename(SIDE.editor))


# --- The scratch working directory --------------------------------------------------------------------

def prepare_work_directory(args, *, clear_caches):
    """A fresh config/ copy and logs/ for each run; the two cache directories stay unless cleared."""
    os.makedirs(os.path.join(WORK_DIR, "logs"), exist_ok=True)
    config = os.path.join(WORK_DIR, "config")
    shutil.rmtree(config, ignore_errors=True)
    shutil.copytree(os.path.join(SIDE.root, "config"), config)
    if clear_caches:
        for name in CACHES:
            shutil.rmtree(os.path.join(WORK_DIR, name), ignore_errors=True)
        metal_cache = metal_cache_directory()
        if metal_cache is not None and os.path.isdir(metal_cache):
            shutil.rmtree(metal_cache)
    prepare_resources(copy_shaders=args.edit)


def snapshot_caches():
    """Keeps the primed caches in <work>/primed/; restore_caches() gives each warm run that same state."""
    primed = os.path.join(WORK_DIR, "primed")
    shutil.rmtree(primed, ignore_errors=True)
    for name in CACHES:
        if os.path.isdir(os.path.join(WORK_DIR, name)):
            shutil.copytree(os.path.join(WORK_DIR, name), os.path.join(primed, name))


def restore_caches():
    """Hard links of the primed files: the editor replaces a cache file by renaming a new one over it
    (erhe::file::write_file_via_temp), so a run never changes the snapshot's files."""
    for name in CACHES:
        shutil.rmtree(os.path.join(WORK_DIR, name), ignore_errors=True)
        primed = os.path.join(WORK_DIR, "primed", name)
        if os.path.isdir(primed):
            shutil.copytree(primed, os.path.join(WORK_DIR, name), copy_function=os.link)


def prepare_resources(*, copy_shaders):
    """res/ is a link to the tree's; --edit writes a shader, so then res/ holds its own copy of shaders/."""
    res = os.path.join(WORK_DIR, "res")
    source = os.path.join(SIDE.root, "res")
    if editor_build.is_link(res):
        os.remove(res)
    elif os.path.isdir(res):
        for name in os.listdir(res):
            child = os.path.join(res, name)
            if editor_build.is_link(child) or os.path.isfile(child):
                os.remove(child)
            else:
                shutil.rmtree(child)
        os.rmdir(res)
    if not copy_shaders:
        editor_build.link(source, res)
        return
    os.mkdir(res)
    for name in os.listdir(source):
        if name == "shaders":
            shutil.copytree(os.path.join(source, name), os.path.join(res, name))
        else:
            editor_build.link(os.path.join(source, name), os.path.join(res, name))


def edit_json(relative_path, edit):
    path = os.path.join(WORK_DIR, relative_path)
    with open(path, encoding="utf-8") as handle:
        data = json.load(handle)
    edit(data)
    with open(path, "w", encoding="utf-8") as handle:
        json.dump(data, handle, indent=4)


def editor_settings_version():
    """The struct version of Editor_settings_config: the editor reads a field only from a file of its version or later."""
    path = os.path.join(source_root(), "src", "editor", "config", "definitions", "editor_settings_config.py")
    match = re.search(r"version=(\d+)", read_text(path))
    if match is None:
        raise RuntimeError(f"no version in {path}")
    return int(match.group(1))


def threading_config_version():
    path = os.path.join(source_root(), "src", "editor", "config", "definitions", "threading_config.py")
    match = re.search(r"version=(\d+)", read_text(path))
    if match is None:
        raise RuntimeError(f"no version in {path}")
    return int(match.group(1))


def configure(args, *, trace_keys):
    def edit_settings(d):
        d["_version"] = max(d.get("_version", 0), editor_settings_version())
        d["shader_variant_path"] = args.path
        if args.draw_lists is not None:
            d["use_draw_lists"] = (args.draw_lists == "on")
        threading = d.setdefault("threading", {})
        threading["_version"] = max(threading.get("_version", 0), threading_config_version())
        if args.build_count is not None:
            threading["shader_variant_build_count"] = args.build_count
        if args.switch_limit is not None:
            threading["shader_variant_switch_limit"] = args.switch_limit
        if args.background_threads is not None:
            threading["background_thread_count"] = args.background_threads
    edit_json(os.path.join("config", "editor", "editor_settings.json"), edit_settings)
    if args.edit:
        edit_json(os.path.join("config", "editor", "erhe_graphics.json"), lambda d: d.update(shader_monitor_enabled=True))
    if args.validation:
        edit_json(os.path.join("config", "editor", "erhe_graphics.json"), lambda d: d["vulkan"].update(vulkan_validation_layers=True))
    for file, key, value in SIDE.settings:
        def set_value(d, key=key, value=value):
            *parents, leaf = key.split(".")
            for name in parents:
                d = d.setdefault(name, {})
            d[leaf] = value
        edit_json(os.path.join("config", file), set_value)
    if trace_keys:
        edit_json(os.path.join("config", "editor", "logging.json"), lambda d: d["loggers"].update({TRACE_LOGGER: "trace"}))
    if args.scene:
        script = {"commands": [{"name": "scene.load_scene", "args": {"path": os.path.abspath(args.scene)}}]}
        with open(os.path.join(WORK_DIR, "config", "editor", "commands_bench_scene.json"), "w", encoding="utf-8") as handle:
            json.dump(script, handle)


def make_environment(args, case):
    env = editor_build.measurement_environment()
    env["ERHE_LOG_FILE"] = LOG_FILE
    env["ERHE_DEFAULT_LAYOUT"] = "1"
    env["ERHE_AUTOMATED_TEST"] = "1"
    env["ERHE_DISABLE_POWER_SAVE"] = "1"
    env["ERHE_FRAME_PACING_ENFORCE"] = "0"
    env.pop("ERHE_DETERMINISTIC_CLOCK", None)  # wall clock: wall time is measured
    env.pop(AMD_CACHE_PATH, None)
    if case == "cold":
        driver_cache = os.path.join(WORK_DIR, "driver_cache")
        shutil.rmtree(driver_cache, ignore_errors=True)
        os.makedirs(driver_cache)
        env[AMD_CACHE_PATH] = driver_cache
    for name, value in DRIVER_CACHE_SWITCHES.items():
        env.pop(name, None)
        if case == "cold":
            env[name] = value
    if args.vk_driver_files:
        env["VK_DRIVER_FILES"] = args.vk_driver_files
    if args.vk_layers_disable:
        env["VK_LOADER_LAYERS_DISABLE"] = args.vk_layers_disable
    env.update(SIDE.environment)
    return env


# --- One editor run -----------------------------------------------------------------------------------

class Editor_run:
    """The editor this script launched; stopped by its own pid."""

    def __init__(self, args, env):
        extra = ["--commands", "config/editor/commands_bench_scene.json"] if args.scene else []
        self.timeout = args.timeout
        self.launched = time.monotonic()
        self.wall_s = None
        self.process, port = editor_build.launch_editor(
            executable_to_launch(), extra, working_directory=WORK_DIR, environment=env, timeout_s=args.timeout,
            mode_arguments=["--headless"], user_directory=WORK_DIR)
        self.client = McpClient(port)
        self.ticks = {}  # tick -> dict of the get_frame_ticks columns
        self.latest_tick = 0
        self.now_s = 0.0
        self.owner_drain_s = {}  # background work owner -> process time of its first frame without work
        self.owner_busy_s = {}  # background work owner -> process time of the first reply that shows it busy
        self.exit = None

    def call(self, tool, arguments=None):
        return self.client.call(tool, arguments or {})

    def collect(self):
        """One get_frame_ticks call (one frame): adds the ticks since the previous call."""
        deadline = time.monotonic() + self.timeout
        while True:
            try:
                reply = self.call("get_frame_ticks", {"after_tick": self.latest_tick, "max_count": 8192})
                break
            except RuntimeError as error:
                # One frame may outlast the server's request timeout (a hot reload rebuilds every variant in it).
                if ("Request timed out" not in str(error)) or (time.monotonic() > deadline):
                    raise
        if reply["oldest_tick"] > self.latest_tick + 1:
            raise RuntimeError("frame tick history overran")
        for values in reply["ticks"]:
            row = dict(zip(reply["columns"], values))
            self.ticks[row["tick"]] = row
        self.latest_tick = max(self.latest_tick, reply["latest_tick"])
        self.now_s = reply["now_s"]

    def wait_drained(self):
        """Returns (tick, process time) of the first of three consecutive idle frames with no background work
        outside DRAIN_IGNORED_OWNERS."""
        deadline = time.monotonic() + self.timeout
        streak = 0
        first = (0, 0.0)
        while True:
            status = self.call("get_async_status")
            self.collect()
            for owner, counts in status.get("background", {}).items():
                if any(counts.values()):
                    self.owner_drain_s.pop(owner, None)
                    self.owner_busy_s.setdefault(owner, self.now_s)
                else:
                    self.owner_drain_s.setdefault(owner, self.now_s)
            busy = [owner for owner, counts in status.get("background", {}).items()
                    if any(counts.values()) and (owner not in DRAIN_IGNORED_OWNERS)]
            if status.get("idle", False) and not busy:
                if streak == 0:
                    first = (self.latest_tick, self.now_s)
                streak += 1
                if streak >= 3:
                    return first
            else:
                streak = 0
            if time.monotonic() > deadline:
                raise RuntimeError("the editor did not become idle")

    def wait_all_drained(self):
        """Polls until every background work owner, DRAIN_IGNORED_OWNERS included, is idle, so owner_drain_s
        holds the drain of each; the rest window then starts with no background work."""
        deadline = time.monotonic() + self.timeout
        while True:
            status = self.call("get_async_status")
            self.collect()
            busy = False
            for owner, counts in status.get("background", {}).items():
                if any(counts.values()):
                    self.owner_drain_s.pop(owner, None)
                    self.owner_busy_s.setdefault(owner, self.now_s)
                    busy = True
                else:
                    self.owner_drain_s.setdefault(owner, self.now_s)
            if not busy:
                return
            if time.monotonic() > deadline:
                raise RuntimeError("the background work owners did not become idle")

    def collect_until(self, tick):
        deadline = time.monotonic() + self.timeout
        while self.latest_tick < tick:
            self.collect()
            if time.monotonic() > deadline:
                raise RuntimeError(f"tick {tick} was not reached")

    def wait_log_count(self, marker, count):
        def reached():
            self.collect()  # one frame per read
            return read_text(os.path.join(WORK_DIR, LOG_FILE)).count(marker) >= count
        editor_build.wait_for_process_condition(self.process, reached, self.timeout, f"{marker!r} in the log")

    def frame_times(self, first, last):
        result = {"first_tick": first, "last_tick": last}
        rows = [self.ticks[t] for t in range(first, last + 1) if t in self.ticks]
        for column in ("main_ms", "render_ms", "duration_ms"):
            values = [row[column] for row in rows]
            result[column] = {"median": statistics.median(values), "max": max(values)} if values else None
        return result

    def stop(self):
        self.wall_s = None
        try:
            self.stop_process()
        finally:
            self.wall_s = time.monotonic() - self.launched

    def stop_process(self):
        if self.process.poll() is not None:
            self.exit = self.exit or f"exited {self.process.returncode}"
            return
        try:
            self.call("request_exit")
        except Exception:  # noqa: BLE001 - the editor may already be gone; the pid decides below
            pass
        try:
            self.process.wait(180)
            self.exit = f"exited {self.process.returncode}"
        except subprocess.TimeoutExpired:
            self.exit = "stopped by signal"
            self.process.send_signal(signal.SIGTERM)
            try:
                self.process.wait(60)
            except subprocess.TimeoutExpired:
                self.process.kill()
                self.process.wait()


# --- What --edit does ---------------------------------------------------------------------------------

# In the order a run makes them; the shader edit rebuilds every variant, so it comes last.
EDITS = ("material", "preset", "texture", "light", "cluster", "shader")
DEFAULT_EDITS = "material,preset,shader"
TEXTURE_SOURCE = os.path.join(REPO_ROOT, "res", "editor", "assets", "SM_Deccer_Cubes_Textured.glb")
TEXTURE_SLOTS = ("emissive", "occlusion", "normal", "metallic_roughness", "base_color")
BENCH_LIGHT = "shader_start_bench light"
AUTOMATIC_CLUSTERED_LIGHT_COUNT = 16  # erhe::scene_renderer::automatic_clustered_light_count
PIPELINE_BATCH = re.compile(r"(\d+) render pipeline\(s\) of a frame created (?:in turn|together) in ([\d.]+) ms")


def count_misses():
    return read_text(os.path.join(WORK_DIR, LOG_FILE)).count("Shader_variant_cache miss:")


def log_size():
    return len(read_text(os.path.join(WORK_DIR, LOG_FILE)))


def log_builds(first):
    """The builds the log records from offset `first` on."""
    log = read_text(os.path.join(WORK_DIR, LOG_FILE))[first:]
    batches = [(int(count), float(ms)) for count, ms in PIPELINE_BATCH.findall(log)]
    return {
        "specialized_builds": log.count("compiling new specialized variant"),
        "generic_builds":     log.count("compiling new generic variant"),
        "pipeline_batches":   batches,
    }


def measure_window(editor, args, action, name):
    """Frame times of --edit-frames ticks from the tick that runs `action`, and the builds the log has for them."""
    editor.wait_drained()
    editor.collect()
    first = editor.latest_tick + 1
    first_log = log_size()
    action()
    editor.collect_until(editor.latest_tick + args.edit_frames)
    return dict(editor.frame_times(first, editor.latest_tick), name=name, **log_builds(first_log))


def first_scene(editor):
    return editor.call("list_scenes")["scenes"][0]["name"]


def edit_material(editor, args):
    """Sets materials to unlit, one by one, until one makes the cache build a new variant."""
    for scene in editor.call("list_scenes")["scenes"]:
        materials = editor.call("get_scene_materials", {"scene_name": scene["name"]})["materials"]
        for material in materials:
            misses = count_misses()
            window = measure_window(editor, args, lambda: editor.call(
                "edit_material", {"scene_name": scene["name"], "material_name": material["name"], "bxdf_model": "unlit"}),
                "material edit")
            new_variants = count_misses() - misses
            if new_variants > 0:
                return [dict(window, material=material["name"], new_variants=new_variants)]
    raise RuntimeError("--edit: no material edit changed a shader key")


def change_preset(editor, args):
    current = editor.call("set_graphics_preset")["shadow_filter"]
    wanted = "hard" if current != "hard" else "pcf_2x2"
    misses = count_misses()
    window = measure_window(editor, args, lambda: editor.call("set_graphics_preset", {"shadow_filter": wanted}),
                            "preset change")
    return [dict(window, shadow_filter=wanted, new_variants=count_misses() - misses)]


def assign_texture(editor, args):
    """Assigns a content library texture to an empty slot of a material, slot by slot and material by material,
    until one makes the cache build a new variant. A scene without textures imports TEXTURE_SOURCE first."""
    scene = first_scene(editor)
    materials = editor.call("get_scene_materials", {"scene_name": scene})["materials"]
    textures = editor.call("get_scene_textures", {"scene_name": scene})["textures"]
    if not textures:
        editor.call("import_gltf", {"scene_name": scene, "path": TEXTURE_SOURCE})
        editor.wait_drained()
        textures = editor.call("get_scene_textures", {"scene_name": scene})["textures"]
        if not textures:
            raise RuntimeError(f"--edit texture: {TEXTURE_SOURCE} added no texture")
    texture = textures[0]["id"]
    for material in reversed(materials):  # those of the scene before the import; the material edit takes the first
        for slot in TEXTURE_SLOTS:
            misses = count_misses()
            window = measure_window(editor, args, lambda: editor.call("edit_material", {
                "scene_name": scene, "material_id": material["id"],
                "texture_samplers": {slot: {"texture": texture}}}), "texture assign")
            new_variants = count_misses() - misses
            if new_variants > 0:
                return [dict(window, material=material["name"], slot=slot, new_variants=new_variants)]
    raise RuntimeError("--edit texture: no texture assignment changed a shader key")


def light_shading(editor):
    """The light shading mode of each rendered view (loops or clustered)."""
    stats = editor.call("get_light_cluster_stats")
    return sorted({view.get("light_shading", "?") for view in stats.get("views", [])})


def add_light(editor, scene, index):
    editor.call("create_light", {
        "scene_name": scene, "name": f"{BENCH_LIGHT} {index}", "type": "point", "cast_shadow": False,
        "intensity": 0.5, "range": 25.0, "position": [(index % 5) - 2.0, 3.0, (index // 5) - 2.0]})


def change_lights(editor, args):
    """Adds an unshadowed point light (a light count axis changes) and removes it again."""
    scene = first_scene(editor)
    misses = count_misses()
    added = measure_window(editor, args, lambda: add_light(editor, scene, 0), "light add")
    added.update(new_variants=count_misses() - misses, light_shading=light_shading(editor))
    misses = count_misses()
    removed = measure_window(editor, args, lambda: editor.call(
        "delete_nodes", {"scene_name": scene, "names": [f"{BENCH_LIGHT} 0"]}), "light remove")
    removed.update(new_variants=count_misses() - misses, light_shading=light_shading(editor))
    return [added, removed]


def cross_cluster_threshold(editor, args):
    """Crosses the automatic clustered light shading threshold and back. A scene at or below it gets unshadowed
    point lights up to it (unmeasured), then one more (measured) and loses that one again; a scene above it
    loses the lights above it in one deletion (measured) and gets one light back."""
    scene = first_scene(editor)
    lights = editor.call("get_scene_lights", {"scene_name": scene})["lights"]
    active = [light for light in lights if light.get("shaded", True)]
    if len(active) <= AUTOMATIC_CLUSTERED_LIGHT_COUNT:
        for index in range(1, AUTOMATIC_CLUSTERED_LIGHT_COUNT - len(active) + 1):
            add_light(editor, scene, index)
            editor.collect()
        last = AUTOMATIC_CLUSTERED_LIGHT_COUNT - len(active) + 1
        cross = lambda: add_light(editor, scene, last)  # noqa: E731
        back  = lambda: editor.call("delete_nodes", {"scene_name": scene, "names": [f"{BENCH_LIGHT} {last}"]})  # noqa: E731
        names = ("cluster up", "cluster down")
    else:
        surplus = [light["node"] for light in active[AUTOMATIC_CLUSTERED_LIGHT_COUNT:]]
        cross = lambda: editor.call("delete_nodes", {"scene_name": scene, "names": surplus})  # noqa: E731
        back  = lambda: add_light(editor, scene, 99)  # noqa: E731
        names = ("cluster down", "cluster up")
    windows = []
    for name, action in zip(names, (cross, back)):
        misses = count_misses()
        window = measure_window(editor, args, action, name)
        window.update(new_variants=count_misses() - misses, light_shading=light_shading(editor),
                      light_count=len(editor.call("get_scene_lights", {"scene_name": scene})["lights"]))
        windows.append(window)
    return windows


def edit_shader(editor, args):
    path = os.path.join(WORK_DIR, "res", "shaders", "standard.frag")
    marker = "Shader program reload OK"
    before = read_text(os.path.join(WORK_DIR, LOG_FILE)).count(marker)

    def action():
        with open(path, "a", encoding="utf-8") as handle:
            handle.write("\n// shader_start_bench edit\n")  # a new source, so the reload compiles
        editor.wait_log_count(marker, before + 1)

    window = measure_window(editor, args, action, "shader edit")
    return [dict(window, reloads=read_text(os.path.join(WORK_DIR, LOG_FILE)).count(marker) - before)]


EDIT_FUNCTIONS = {
    "material": edit_material, "preset": change_preset, "texture": assign_texture,
    "light": change_lights, "cluster": cross_cluster_threshold, "shader": edit_shader,
}


# --- Measuring ----------------------------------------------------------------------------------------

# Log lines that mark a startup phase or report its duration; log_phases() lists them with their time.
PHASE_LINES = re.compile(
    r"Kit shape files: \d+|Init: run_startup_script$|Init: Prewarming shader variants"
    r"|\] prewarm |Init: editor ready|Main loop: completed frame (?:1|2|12)$|programs: \d+ builds done|Library shader variants:"
    r"|render pipeline\(s\) of a (?:frame|draw) created|queued async load|async parse_gltf|\] Open '.*editor asset"
    r"|build_imported_buffer_meshes|async load '.*' resident|finalize_imported_meshes|Scene loaded:"
    r"|Startup builds:|Session builds:")
LOG_LINE = re.compile(r"^\[(\d\d):(\d\d):(\d\d\.\d+)\] \[\w\] \[([^\]]+)\] (.*)$")


def log_phases(log):
    """[ms after the first log line, logger, message] of each PHASE_LINES line."""
    phases = []
    first_s = None
    for line in log.splitlines():
        match = LOG_LINE.match(line)
        if match is None:
            continue
        hours, minutes, seconds, logger, message = match.groups()
        time_s = (int(hours) * 3600) + (int(minutes) * 60) + float(seconds)
        if first_s is None:
            first_s = time_s
        if PHASE_LINES.search(f"] {message}"):
            phases.append([round((time_s - first_s) * 1000.0, 1), logger, message])
    return phases


def print_phases(result):
    """The phase lines of one run up to its start (and the builds line), with the time since the line before."""
    print(f"\nphases: {result['scene']} {result['case']} {result['side'] or ''} (start {result['start_s']:.3f} s; "
          "ms after the first log line, ms since the line before)".replace("  ", " "))
    previous_ms = 0.0
    for time_ms, logger, message in result["phases"]:
        builds = message.startswith(("Startup builds:", "Session builds:"))
        if (time_ms > (result["start_s"] * 1000.0) + 100.0) and not builds:
            continue
        print(f"  {time_ms:8.1f} {time_ms - previous_ms:+8.1f}  [{logger}] {message[:170]}")
        previous_ms = time_ms


def parse_startup_builds(log, label="Startup builds"):
    match = re.search(
        label + r": SPIR-V compiles (\d+) \(([\d.]+) ms\), SPIR-V cache hits (\d+) \(([\d.]+) ms\), "
        r"shader objects (\d+) \(([\d.]+) ms\), render pipelines (\d+) \(([\d.]+) ms\), "
        r"compute pipelines (\d+) \(([\d.]+) ms\), prewarm_all ([\d.]+) ms", log)
    if match is None:
        raise RuntimeError(f"no '{label}:' line in the log")
    v = match.groups()
    return {
        "spirv_compiles":   int(v[0]), "spirv_compile_ms":   float(v[1]),
        "spirv_cache_hits": int(v[2]), "spirv_cache_hit_ms": float(v[3]),
        "shader_objects":   int(v[4]), "shader_object_ms":   float(v[5]),
        "render_pipelines": int(v[6]), "render_pipeline_ms": float(v[7]),
        "compute_pipelines": int(v[8]), "compute_pipeline_ms": float(v[9]),
        "prewarm_all_ms":   float(v[10]),
    }


def log_value(log, name):
    match = re.search(rf"\]\s+{name}\s*=\s*(.+)", log)
    return match.group(1).strip() if match else "unknown"


def cpu_name():
    if sys.platform == "darwin":
        return subprocess.run(["sysctl", "-n", "machdep.cpu.brand_string"], check=True, capture_output=True, text=True).stdout.strip()
    match = re.search(r"model name\s*:\s*(.+)", read_text("/proc/cpuinfo"))
    return match.group(1).strip() if match else (platform.processor() or platform.machine())


def scene_name(args):
    return os.path.splitext(os.path.basename(args.scene))[0] if args.scene else "default"


def start_time(editor, args, drain_tick):
    if not args.scene:
        editor.collect_until(12)
        return editor.ticks[12]["end_s"], 12
    first_idle = drain_tick
    while (first_idle - 1) in editor.ticks and editor.ticks[first_idle - 1]["scene_idle"] == 1:
        first_idle -= 1
    editor.collect_until(first_idle + 11)
    return editor.ticks[first_idle + 11]["end_s"], first_idle + 11


def start_time_without_drain(editor, args):
    """start_time() of --until start: with --scene, the first idle tick after a tick of the load in flight."""
    if not args.scene:
        return start_time(editor, args, 12)
    deadline = time.monotonic() + editor.timeout
    loading_seen = False
    tick = 1
    while True:
        while tick <= editor.latest_tick:
            if tick in editor.ticks:
                if editor.ticks[tick]["scene_idle"] == 0:
                    loading_seen = True
                elif loading_seen:
                    editor.collect_until(tick + 11)
                    return editor.ticks[tick + 11]["end_s"], tick + 11
            tick += 1
        if time.monotonic() > deadline:
            raise RuntimeError("the scene did not load")
        editor.collect()


def measure_run(args, case):
    """One measured editor run, up to --until."""
    env = make_environment(args, case)
    prepare_work_directory(args, clear_caches=(case == "cold"))
    if case == "warm":
        restore_caches()
    configure(args, trace_keys=False)
    editor = Editor_run(args, env)
    result = {
        "case":          case,
        "scene":         scene_name(args),
        "side":          SIDE.label,
        "until":         args.until,
        "path":          next((value for file, key, value in SIDE.settings if key == "shader_variant_path"), args.path),
        "build_count":   args.build_count,
        "switch_limit":  args.switch_limit,
        "background_threads": args.background_threads,
        "draw_lists":    args.draw_lists,
    }
    try:
        if args.until == "start":
            start_s, start_tick = start_time_without_drain(editor, args)
            result.update(start_s=start_s, start_tick=start_tick, startup=editor.frame_times(1, start_tick))
        else:
            drain_tick, drain_s = editor.wait_drained()
            start_s, start_tick = start_time(editor, args, drain_tick)
            result.update(
                start_s=start_s, start_tick=start_tick, drain_s=drain_s, drain_tick=drain_tick,
                startup=editor.frame_times(1, drain_tick),
                # R18: the frames between the start and the drain.
                after_start=editor.frame_times(start_tick + 1, drain_tick) if drain_tick > start_tick else None)
        if args.until == "rest":
            editor.wait_all_drained()
            rest_first = editor.latest_tick + 1
            samples = {}
            for _ in range(args.rest_frames):
                for timer in editor.call("get_gpu_timers")["timers"]:
                    samples.setdefault(timer["label"], []).append(timer["ms"])
            editor.collect()
            result.update(
                rest=editor.frame_times(rest_first, editor.latest_tick),
                gpu_median_ms={label: statistics.median(values) for label, values in samples.items()})
        result.update(owner_drain_s=dict(editor.owner_drain_s), owner_busy_s=dict(editor.owner_busy_s))
        if args.edit:
            result["edits"] = []
            for edit in args.edit_list:
                result["edits"] += EDIT_FUNCTIONS[edit](editor, args)
    finally:
        editor.stop()
    log = read_text(os.path.join(WORK_DIR, LOG_FILE))
    # With --scene the scene loads after frame 12: its builds are in the line the editor logs at exit
    # (with --until start or drain, those up to the exit).
    result["builds"] = parse_startup_builds(log, "Session builds" if args.scene else "Startup builds")
    result["builds_at_frame_12"] = parse_startup_builds(log)
    if sys.platform == "darwin" and "Metal GPU family" in log:
        result["machine"] = cpu_name()  # the GPU is named by the chip, the driver by the OS build
        result["driver"] = f"macOS {platform.mac_ver()[0]}"
    else:
        result["machine"] = f"{cpu_name()} / {log_value(log, 'Device name')}"
        result["driver"] = f"{log_value(log, 'Driver name')} {log_value(log, 'Driver info')}"
    result["driver_cache_switches"] = {name: env[name] for name in DRIVER_CACHE_SWITCHES if name in env}
    if sys.platform == "darwin" and case == "cold":
        result["driver_cache_switches"] = {"Metal shader cache": "removed"}
    result["editor"] = os.path.relpath(SIDE.editor, REPO_ROOT)
    result["environment"] = dict(SIDE.environment)
    result["settings"] = [f"{file}:{key}={json.dumps(value)}" for file, key, value in SIDE.settings]
    result["phases"] = log_phases(log)
    result["exit"] = editor.exit
    result["wall_s"] = editor.wall_s
    return result, log


def prime_warm(args):
    """A run that waits for every owner to drain and exits, leaving complete caches; snapshot_caches() keeps them.
    Returns the run's wall time."""
    env = make_environment(args, "warm")
    prepare_work_directory(args, clear_caches=True)
    configure(args, trace_keys=False)
    editor = Editor_run(args, env)
    try:
        editor.wait_drained()
        editor.wait_all_drained()  # the statistics jobs store into spirv_cache/ too
    finally:
        editor.stop()
    if editor.exit != "exited 0":
        raise RuntimeError(f"the priming run of the warm case ({SIDE.label}): {editor.exit}")
    snapshot_caches()
    return editor.wall_s


def write_result(result, log, index):
    os.makedirs(OUT_DIR, exist_ok=True)
    stamp = datetime.datetime.now().strftime("%Y%m%d_%H%M%S")
    side = f"_{result['side']}" if result["side"] else ""
    stem = os.path.join(OUT_DIR, f"{stamp}_{result['scene']}_{result['case']}{side}_{index}")
    with open(stem + ".json", "w", encoding="utf-8") as handle:
        json.dump(result, handle, indent=2)
        handle.write("\n")
    with open(stem + ".log", "w", encoding="utf-8") as handle:
        handle.write(log)
    print(f"written: {os.path.relpath(stem, REPO_ROOT)}.json (start {result['start_s']:.3f} s, "
          f"run {result['wall_s']:.1f} s)", flush=True)


def spread(results, get):
    values = [get(r) for r in results]
    return f"{statistics.median(values):.2f} ({min(values):.2f}-{max(values):.2f})"


def table_line(results):
    first = results[0]
    switches = " ".join(f"{k}={v}" for k, v in first["driver_cache_switches"].items()) or "driver cache on"

    def times(window):
        if first.get(window) is None:
            return "- | -"
        return (f"{spread(results, lambda r: r[window]['main_ms']['median'])} / "
                f"{spread(results, lambda r: r[window]['main_ms']['max'])} | "
                f"{spread(results, lambda r: r[window]['render_ms']['median'])} / "
                f"{spread(results, lambda r: r[window]['render_ms']['max'])}")

    def gpu(select):
        return statistics.median(sum(ms for label, ms in r["gpu_median_ms"].items() if select(label)) for r in results)

    def builds(count, ms):
        return (f"{statistics.median(r['builds'][count] for r in results):g} "
                f"({statistics.median(r['builds'][ms] for r in results):.0f} ms)")

    cells = [
        first["machine"], first["driver"], switches, first["case"], first["scene"], first["path"],
        first["side"] or "-", first["until"], str(len(results)),
        spread(results, lambda r: r["start_s"]),
        spread(results, lambda r: r["drain_s"]) if "drain_s" in first else "-",
        times("startup"), times("rest"),
        (f"{gpu(lambda label: label == 'Viewport window'):.3f} / {gpu(lambda label: label.startswith('Shadow ')):.3f}"
         if "gpu_median_ms" in first else "-"),
        builds("spirv_compiles", "spirv_compile_ms"), builds("spirv_cache_hits", "spirv_cache_hit_ms"),
        builds("shader_objects", "shader_object_ms"), builds("render_pipelines", "render_pipeline_ms"),
        builds("compute_pipelines", "compute_pipeline_ms"),
        f"{statistics.median(r['builds']['prewarm_all_ms'] for r in results):.0f}",
        spread(results, lambda r: r["wall_s"]),
    ]
    return "| " + " | ".join(cells) + " |"


def table_header():
    cells = ["machine", "driver", "driver cache", "case", "scene", "path", "editor", "until", "runs", "start s", "drain s",
             "to drain: main ms med / max", "to drain: render ms med / max",
             "rest: main ms med / max", "rest: render ms med / max", "GPU ms viewport / shadows",
             "SPIR-V compiles", "SPIR-V cache hits", "shader objects", "render pipelines", "compute pipelines", "prewarm_all ms",
             "run wall s"]
    return "| " + " | ".join(cells) + " |\n|" + "---|" * len(cells)


def compared_metrics(args):
    return ["start_s"] + ([] if args.until == "start" else ["drain_s"])


def separated(values_a, values_b, threshold_s):
    """Decided: the min-max ranges do not overlap, or the medians differ by less than threshold_s."""
    apart = (max(values_a) < min(values_b)) or (max(values_b) < min(values_a))
    return apart or (abs(statistics.median(values_b) - statistics.median(values_a)) < threshold_s)


def comparison_lines(results_a, results_b, args):
    """One line per measured time of a case: both editors' median (min-max) and the difference B - A."""
    lines = []
    first = results_a[0]
    for metric in compared_metrics(args):
        values_a = [r[metric] for r in results_a]
        values_b = [r[metric] for r in results_b]
        difference = statistics.median(values_b) - statistics.median(values_a)
        if (max(values_a) < min(values_b)) or (max(values_b) < min(values_a)):
            verdict = "ranges apart"
        elif abs(difference) < (args.until_separated or 0.0):
            verdict = "under threshold"
        else:
            verdict = "overlap"
        lines.append("| " + " | ".join([
            first["scene"], first["case"],
            first["path"] if first["path"] == results_b[0]["path"] else f"{first['path']} / {results_b[0]['path']}",
            metric, str(len(values_a)),
            spread(results_a, lambda r, m=metric: r[m]), spread(results_b, lambda r, m=metric: r[m]),
            f"{difference:+.3f}", f"{100.0 * difference / statistics.median(values_a):+.1f} %", verdict]) + " |")
    return lines


def comparison_header(args):
    cells = ["scene", "case", "path", "time", "rounds", f"{args.label_a} (A) s", f"{args.label_b} (B) s", "B - A s", "B - A",
             f"decided (threshold {args.until_separated or 0.0:g} s)"]
    return "| " + " | ".join(cells) + " |\n|" + "---|" * len(cells)


def edit_table_lines(results):
    """One line per edit window: its longest tick (duration_ms, which also holds work outside main_ms and
    render_ms, such as a shader reload) against the R18 budget of 10 ms over the rest median tick."""
    first = results[0]
    lines = []
    for index, window in enumerate(first.get("edits", [])):
        windows = [r["edits"][index] for r in results]
        over = [w["duration_ms"]["max"] - r["rest"]["duration_ms"]["median"] for w, r in zip(windows, results)]
        batches = " + ".join(f"{count} in {ms:.0f} ms" for count, ms in window["pipeline_batches"]) or "-"
        cells = [
            first["case"], first["scene"], first["path"], window["name"],
            spread(results, lambda r, i=index: r["edits"][i]["duration_ms"]["max"]),
            spread(results, lambda r, i=index: r["edits"][i]["main_ms"]["max"]),
            spread(results, lambda r, i=index: r["edits"][i]["render_ms"]["max"]),
            f"{statistics.median(over):.1f}", "yes" if max(over) <= 10.0 else "no",
            f"{statistics.median(w['specialized_builds'] for w in windows):g}",
            f"{statistics.median(w['generic_builds'] for w in windows):g}",
            batches, " ".join(window.get("light_shading", [])) or "-",
        ]
        lines.append("| " + " | ".join(cells) + " |")
    return lines


def edit_table_header():
    cells = ["case", "scene", "path", "edit", "longest tick ms", "main ms max", "render ms max",
             "over rest median ms", "R18", "specialized builds", "generic builds", "pipeline batches (first run)",
             "light shading"]
    return "| " + " | ".join(cells) + " |\n|" + "---|" * len(cells)


# --- Key census ---------------------------------------------------------------------------------------

def parse_miss_keys(log):
    """One dict (axis name -> value) per "Shader_variant_cache miss key" block of a trace level log."""
    keys = []
    lines = log.splitlines()
    for index, line in enumerate(lines):
        if not line.rstrip().endswith("Shader_variant_cache miss key:"):
            continue
        key = {}
        for body in lines[index + 1:]:
            if match := re.fullmatch(r"ERHE_(\w+) = (\d+)", body):
                key[match.group(1)] = int(match.group(2))
            elif match := re.fullmatch(r"// ERHE_(\w+) is not defined", body):
                key[match.group(1)] = 0
            elif match := re.fullmatch(r"blending_mode = (.+)", body):
                key["blending_mode"] = match.group(1)
            else:
                break
        keys.append(key)
    return keys


def count_distinct(keys, removed):
    removed = set(removed)
    if "MATERIAL_BLENDING_MODE" in removed:
        removed.add("blending_mode")  # the key's other copy of it (design D3.1)
    return len({
        tuple(sorted((name, str(value)) for name, value in key.items()
                     if (name not in removed) and not name.startswith(VARYING_PREFIX)))
        for key in keys
    })


def print_census(keys, args):
    candidates = [axis for axes in CONVERSION_GROUPS.values() for axis in axes] + UNGROUPED_CANDIDATES
    known = set().union(*keys)
    unknown = [axis for axis in candidates if axis not in known]
    if unknown:
        raise RuntimeError(f"candidate axes that no miss key names (renamed?): {unknown}")
    distinct = len({tuple(sorted((k, str(v)) for k, v in key.items())) for key in keys})
    base = count_distinct(keys, [])
    print(f"\nKey census, scene {scene_name(args)}: {len(keys)} misses, {distinct} distinct keys, "
          f"{base} without the varying axes ({VARYING_PREFIX}*)\n")
    print("| removed with the varying axes | distinct keys | reduction |\n|---|---|---|")
    for name, axes in CONVERSION_GROUPS.items():
        count = count_distinct(keys, axes)
        print(f"| group {name} | {count} | {base - count} |")
    count = count_distinct(keys, candidates)
    print(f"| every candidate axis | {count} | {base - count} |")
    print("\n| candidate axis | group | values seen | distinct keys | reduction |\n|---|---|---|---|---|")
    for name, axes in list(CONVERSION_GROUPS.items()) + [("-", UNGROUPED_CANDIDATES)]:
        for axis in axes:
            count = count_distinct(keys, [axis])
            values = sorted({key.get(axis, 0) for key in keys})
            print(f"| {axis} | {name.split()[0]} | {' '.join(str(v) for v in values)} | {count} | {base - count} |")


def run_census(args):
    use_side(args.sides[0])
    env = make_environment(args, "cold")
    prepare_work_directory(args, clear_caches=True)
    configure(args, trace_keys=True)
    editor = Editor_run(args, env)
    try:
        editor.wait_drained()
    finally:
        editor.stop()
    log = read_text(os.path.join(WORK_DIR, LOG_FILE))
    keys = parse_miss_keys(log)
    if not keys:
        raise RuntimeError("no 'Shader_variant_cache miss key' block in the log")
    os.makedirs(OUT_DIR, exist_ok=True)
    stem = os.path.join(OUT_DIR, f"{datetime.datetime.now().strftime('%Y%m%d_%H%M%S')}_{scene_name(args)}_census")
    with open(stem + ".json", "w", encoding="utf-8") as handle:
        json.dump({"scene": scene_name(args), "path": args.path, "keys": keys}, handle, indent=2)
    with open(stem + ".log", "w", encoding="utf-8") as handle:
        handle.write(log)
    print(f"written: {os.path.relpath(stem, REPO_ROOT)}.json")
    print_census(keys, args)


MIN_SEPARATED_ROUNDS = 3
DEFAULT_SEPARATION_S = 0.05


def parse_environment(parser, values):
    environment = {}
    for value in values:
        name, equals, setting = value.partition("=")
        if not equals or not name:
            parser.error(f"--env / --env-b takes NAME=VALUE, not {value!r}")
        environment[name] = setting
    return environment


def parse_settings(parser, values):
    """[file:]dotted.key=value: file is relative to config/ (default editor/editor_settings.json), value JSON or a string."""
    settings = []
    for value in values:
        target, equals, text = value.partition("=")
        if not equals or not target:
            parser.error(f"--set / --b-set takes [file:]key=value, not {value!r}")
        file, colon, key = target.rpartition(":")
        try:
            parsed = json.loads(text)
        except json.JSONDecodeError:
            parsed = text
        settings.append((file if colon else os.path.join("editor", "editor_settings.json"), key, parsed))
    return settings


def make_sides(parser, args):
    editors = list(args.editor)
    if args.editor_b is not None:
        editors.append(args.editor_b)
    if len(editors) > 2:
        parser.error("at most two editors (--editor twice, or --editor and --editor-b)")
    if (len(editors) == 1) and (args.env_b or args.b_set):
        editors.append(editors[0])  # A/B of one editor in two environments or settings
    env_a = parse_environment(parser, args.env)
    set_a = parse_settings(parser, args.set)
    if len(editors) == 1:
        return [Side("", editors[0], env_a, set_a, WORK_DIR)]
    env_b = parse_environment(parser, args.env_b)
    set_b = parse_settings(parser, args.b_set)
    return [Side(args.label_a, editors[0], env_a, set_a, os.path.join(OUT_DIR, "work_a")),
            Side(args.label_b, editors[1], env_b, set_b, os.path.join(OUT_DIR, "work_b"))]


def rounds_done(args, sides, results, rounds):
    if len(sides) == 1 or args.until_separated is None:
        return rounds >= args.rounds
    if rounds < MIN_SEPARATED_ROUNDS:
        return False
    a, b = (results[side.label] for side in sides)
    decided = all(separated([r[m] for r in a], [r[m] for r in b], args.until_separated) for m in compared_metrics(args))
    return decided or (rounds >= args.max_rounds)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--editor", required=True, action="append",
                        help="editor executable (relative to the repo root or absolute); twice for an A/B comparison")
    parser.add_argument("--editor-b", default=None, help="the second editor of an A/B comparison")
    parser.add_argument("--env", action="append", default=[], metavar="NAME=VALUE", help="environment of editor A")
    parser.add_argument("--env-b", action="append", default=[], metavar="NAME=VALUE",
                        help="environment of editor B (alone: B is editor A with this environment)")
    parser.add_argument("--set", action="append", default=[], metavar="[FILE:]KEY=VALUE",
                        help="a setting of editor A's config/ copy: FILE relative to config/ (default editor/editor_settings.json), "
                             "KEY dotted, VALUE JSON or a string")
    parser.add_argument("--b-set", action="append", default=[], metavar="[FILE:]KEY=VALUE",
                        help="a setting of editor B (alone: B is editor A with these settings)")
    parser.add_argument("--quick", action="store_true",
                        help=f"--until start, --case cold unless given, --rounds {MIN_SEPARATED_ROUNDS}, --until-separated "
                             "with two editors, --phases")
    parser.add_argument("--phases", action="store_true",
                        help="print the startup phases of the first run of each case and editor from its log")
    parser.add_argument("--label-a", default="A", help="name of editor A in the tables and file names")
    parser.add_argument("--label-b", default="B", help="name of editor B in the tables and file names")
    parser.add_argument("--rounds", "--runs", dest="rounds", type=int, default=None,
                        help="measured runs per case and editor (A/B: rounds, each one run of each editor; default 5)")
    parser.add_argument("--until", choices=("start", "drain", "rest"), default=None,
                        help="what a measured run waits for before the editor exits (default: rest)")
    parser.add_argument("--until-separated", type=float, nargs="?", const=DEFAULT_SEPARATION_S, default=None, metavar="THRESHOLD_S",
                        help=f"A/B: stop after {MIN_SEPARATED_ROUNDS} rounds or later once every time compared is decided "
                             f"(ranges apart, or medians closer than THRESHOLD_S; default {DEFAULT_SEPARATION_S:g})")
    parser.add_argument("--max-rounds", type=int, default=7, help="the last round of --until-separated")
    parser.add_argument("--case", choices=("both", "cold", "warm"), default=None, help="default: both (--quick: cold)")
    parser.add_argument("--scene", action="append", default=None,
                        help="scene file a startup script opens, or 'default' for the default scene (repeatable; default: the default scene)")
    parser.add_argument("--edit", action="store_true", help="also measure the frames after the edits of --edits")
    parser.add_argument("--edits", default=DEFAULT_EDITS,
                        help=f"comma separated edits of --edit, made in the order {','.join(EDITS)} (default: {DEFAULT_EDITS})")
    parser.add_argument("--key-census", action="store_true", help="print the shader key census of one cold run")
    parser.add_argument("--rest-frames", type=int, default=300, help="frames at rest after the drain")
    parser.add_argument("--edit-frames", type=int, default=60, help="frames measured after each edit")
    parser.add_argument("--path", choices=PATHS, default="generic_then_specialized", help="the editor's shader_variant_path (default: the editor default)")
    parser.add_argument("--draw-lists", choices=("on", "off"), default=None,
                        help="use_draw_lists: render through the draw lists or the bucket path (default: as config/ has it)")
    parser.add_argument("--build-count", type=int, default=None,
                        help="threading.shader_variant_build_count (default: as config/ has it)")
    parser.add_argument("--switch-limit", type=int, default=None,
                        help="threading.shader_variant_switch_limit (default: as config/ has it)")
    parser.add_argument("--background-threads", type=int, default=None,
                        help="threading.background_thread_count (default: as config/ has it)")
    parser.add_argument("--validation", action="store_true", help="enable the Vulkan validation layer in the run's config")
    parser.add_argument("--vk-driver-files", default=None, help="VK_DRIVER_FILES of the editor")
    parser.add_argument("--vk-layers-disable", default=None, help="VK_LOADER_LAYERS_DISABLE of the editor")
    parser.add_argument("--timeout", type=float, default=900.0, help="seconds to wait for startup and for the drain")
    args = parser.parse_args()
    args.scenes = [None if scene == "default" else scene for scene in (args.scene or ["default"])]
    for scene in args.scenes:
        if scene and not os.path.isfile(scene):
            parser.error(f"no scene file {scene}")
    args.scene = args.scenes[0]
    args.sides = make_sides(parser, args)
    if args.quick:
        args.until = args.until or "start"
        args.case = args.case or "cold"
        args.rounds = args.rounds or MIN_SEPARATED_ROUNDS
        args.phases = True
        if (len(args.sides) == 2) and (args.until_separated is None):
            args.until_separated = DEFAULT_SEPARATION_S
    args.until = args.until or "rest"
    args.case = args.case or "both"
    args.rounds = args.rounds or 5
    if args.edit and args.until != "rest":
        parser.error("--edit needs --until rest")
    if (args.until_separated is not None) and len(args.sides) != 2:
        parser.error("--until-separated compares two editors")
    chosen = [edit.strip() for edit in args.edits.split(",") if edit.strip()]
    if unknown := [edit for edit in chosen if edit not in EDITS]:
        parser.error(f"unknown edits {unknown}; known: {','.join(EDITS)}")
    args.edit_list = [edit for edit in EDITS if edit in chosen]

    if args.key_census:
        args.edit = False
        run_census(args)
        return 0

    invocation_started = time.monotonic()
    sides = args.sides
    lines = []
    edit_lines = []
    comparisons = []
    for scene in args.scenes:
        args.scene = scene
        for case in (("cold", "warm") if args.case == "both" else (args.case,)):
            if case == "warm":
                for side in sides:
                    use_side(side)
                    print(f"primed: {scene_name(args)} {side.label or 'warm'} in {prime_warm(args):.1f} s", flush=True)
            results = {side.label: [] for side in sides}
            rounds = 0
            while not rounds_done(args, sides, results, rounds):
                for side in (sides if (rounds % 2) == 0 else list(reversed(sides))):
                    use_side(side)
                    result, log = measure_run(args, case)
                    write_result(result, log, rounds)
                    if result["exit"] != "exited 0":
                        raise RuntimeError(f"measured run {side.label} {case}: {result['exit']}")
                    results[side.label].append(result)
                    if args.phases and (rounds == 0):
                        print_phases(result)
                rounds += 1
            for side in sides:
                lines.append(table_line(results[side.label]))
                edit_lines += edit_table_lines(results[side.label])
            if len(sides) == 2:
                comparisons += comparison_lines(results[sides[0].label], results[sides[1].label], args)
    print()
    print(table_header())
    print("\n".join(lines), flush=True)
    if edit_lines:
        print()
        print(edit_table_header())
        print("\n".join(edit_lines), flush=True)
    if comparisons:
        print()
        for side in sides:
            environment = " ".join(f"{k}={v}" for k, v in side.environment.items())
            settings = " ".join(f"{file}:{key}={json.dumps(value)}" for file, key, value in side.settings)
            print(f"{side.label}: {os.path.relpath(side.editor, REPO_ROOT)} {environment} {settings}".rstrip())
        print()
        print(comparison_header(args))
        print("\n".join(comparisons), flush=True)
    print(f"\ninvocation: {time.monotonic() - invocation_started:.0f} s", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
