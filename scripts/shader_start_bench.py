#!/usr/bin/env python3
"""Editor start, drain and frame times around shader variant builds
(doc/plans/shader_variant_fast_start_design.md D21.1, D21.3).

    python3 scripts/shader_start_bench.py --editor <tree>/bin/editor [--runs 5] [--case both|cold|warm]
        [--scene <file>] [--edit] [--path <path>] [--draw-lists on|off] [--validation] [--vk-driver-files <icd.json>]
        [--vk-layers-disable <filter>]
    python3 scripts/shader_start_bench.py --editor <tree>/bin/editor --key-census [--scene <file>]

The editor runs --headless from logs/shader_start_bench/work/ (its own config/ copy, logs/, spirv_cache/
and pipeline_cache/; res/ linked), so the caches and settings of the clone stay as they are. It runs on the
wall clock: wall time is what is measured, so ERHE_DETERMINISTIC_CLOCK is removed from its environment.

Cases. cold: no spirv_cache/ or pipeline_cache/, and the driver's own disk cache off through both
__GL_SHADER_DISK_CACHE=0 (NVIDIA) and MESA_SHADER_CACHE_DISABLE=true (Mesa). warm: one priming run waits
for the drain, then each measured run starts with the caches the run before it left, driver cache on.

Per run: the start time (end of tick 12; with --scene, of the 12th tick from the first of the loaded,
idle scene), the drain time (first get_async_status reply that reads idle with no background work outside
DRAIN_IGNORED_OWNERS, three frames in a row; the JSON holds, per background work owner, the first reply that
shows it busy and its drain, DRAIN_IGNORED_OWNERS included), the "Startup builds:" line (with --scene the
"Session builds:" line the editor logs at exit, which holds the scene's builds), main_ms / render_ms
over the ticks up to the drain (the JSON also over the ticks from the start to the drain, "after_start")
and over --rest-frames ticks at rest, which start once every owner is idle,
the GPU timers over those ticks and, with --edit, main_ms / render_ms over --edit-frames ticks after a
material edit, a graphics preset change and a shader file edit (--edit turns the shader monitor on for the run).
--path sets shader_variant_path (specialized_only, generic_then_specialized, generic_only) in the run's
editor_settings.json copy, and --draw-lists sets use_draw_lists there (on: the draw-list renderer, off: the bucket
path); the copy's
_version is raised to the editor's, which reads a field only from a file of the field's version or later.
--build-count, --switch-limit and --background-threads set threading.shader_variant_build_count,
shader_variant_switch_limit and background_thread_count there.
--validation sets vulkan_validation_layers in the run's config/ copy (the layer must be installed and found by
the loader); its messages land in the editor log, and its cost is in every time measured.
Writes one JSON and the editor log per run to logs/shader_start_bench/ and prints one table line per case
(median and min-max over the runs).

--key-census makes one cold run with erhe.scene_renderer.startup at trace level and prints, from the
"Shader_variant_cache miss key" blocks, how many distinct keys remain with the varying axes and each
candidate axis, or each conversion group of the implementation plan, removed from the key.
"""

from __future__ import annotations

import argparse
import datetime
import json
import os
import platform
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
WORK_DIR  = os.path.join(OUT_DIR, "work")
LOG_FILE  = os.path.join("logs", "log.txt")
CACHES    = ("spirv_cache", "pipeline_cache")

DRIVER_CACHE_SWITCHES = {"__GL_SHADER_DISK_CACHE": "0", "MESA_SHADER_CACHE_DISABLE": "true"}

PATHS = ("specialized_only", "generic_then_specialized", "generic_only")

TRACE_LOGGER = "erhe.scene_renderer.startup"

# The candidate run-time axes of requirements M1, by the conversion group (implementation plan steps 14 - 18).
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


def read_text(path):
    try:
        with open(path, "r", encoding="utf-8", errors="replace") as handle:
            return handle.read()
    except OSError:
        return ""


# --- The scratch working directory --------------------------------------------------------------------

def prepare_work_directory(args, *, clear_caches):
    """A fresh config/ copy and logs/ for each run; the two cache directories stay unless cleared."""
    os.makedirs(os.path.join(WORK_DIR, "logs"), exist_ok=True)
    config = os.path.join(WORK_DIR, "config")
    shutil.rmtree(config, ignore_errors=True)
    shutil.copytree(os.path.join(REPO_ROOT, "config"), config)
    if clear_caches:
        for name in CACHES:
            shutil.rmtree(os.path.join(WORK_DIR, name), ignore_errors=True)
    prepare_resources(copy_shaders=args.edit)


def prepare_resources(*, copy_shaders):
    """res/ is a link to the clone's; --edit writes a shader, so then res/ holds its own copy of shaders/."""
    res = os.path.join(WORK_DIR, "res")
    source = os.path.join(REPO_ROOT, "res")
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
    path = os.path.join(REPO_ROOT, "src", "editor", "config", "definitions", "editor_settings_config.py")
    match = re.search(r"version=(\d+)", read_text(path))
    if match is None:
        raise RuntimeError(f"no version in {path}")
    return int(match.group(1))


def threading_config_version():
    path = os.path.join(REPO_ROOT, "src", "editor", "config", "definitions", "threading_config.py")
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
    for name, value in DRIVER_CACHE_SWITCHES.items():
        env.pop(name, None)
        if case == "cold":
            env[name] = value
    if args.vk_driver_files:
        env["VK_DRIVER_FILES"] = args.vk_driver_files
    if args.vk_layers_disable:
        env["VK_LOADER_LAYERS_DISABLE"] = args.vk_layers_disable
    return env


# --- One editor run -----------------------------------------------------------------------------------

class Editor_run:
    """The editor this script launched; stopped by its own pid."""

    def __init__(self, args, env):
        extra = ["--commands", "config/editor/commands_bench_scene.json"] if args.scene else []
        self.timeout = args.timeout
        self.process, port = editor_build.launch_editor(
            args.editor, extra, working_directory=WORK_DIR, environment=env, timeout_s=args.timeout,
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

def count_misses():
    return read_text(os.path.join(WORK_DIR, LOG_FILE)).count("Shader_variant_cache miss:")


def measure_window(editor, args, action):
    """Frame times of --edit-frames ticks from the tick that runs `action`."""
    editor.collect()
    first = editor.latest_tick + 1
    action()
    editor.collect_until(editor.latest_tick + args.edit_frames)
    return editor.frame_times(first, editor.latest_tick)


def edit_material(editor, args):
    """Sets materials to unlit, one by one, until one makes the cache build a new variant."""
    for scene in editor.call("list_scenes")["scenes"]:
        materials = editor.call("get_scene_materials", {"scene_name": scene["name"]})["materials"]
        for material in materials:
            misses = count_misses()
            window = measure_window(editor, args, lambda: editor.call(
                "edit_material", {"scene_name": scene["name"], "material_name": material["name"], "bxdf_model": "unlit"}))
            new_variants = count_misses() - misses
            if new_variants > 0:
                return dict(window, material=material["name"], new_variants=new_variants)
    raise RuntimeError("--edit: no material edit changed a shader key")


def change_preset(editor, args):
    current = editor.call("set_graphics_preset")["shadow_filter"]
    wanted = "hard" if current != "hard" else "pcf_2x2"
    misses = count_misses()
    window = measure_window(editor, args, lambda: editor.call("set_graphics_preset", {"shadow_filter": wanted}))
    return dict(window, shadow_filter=wanted, new_variants=count_misses() - misses)


def edit_shader(editor, args):
    path = os.path.join(WORK_DIR, "res", "shaders", "standard.frag")
    marker = "Shader program reload OK"
    before = read_text(os.path.join(WORK_DIR, LOG_FILE)).count(marker)

    def action():
        with open(path, "a", encoding="utf-8") as handle:
            handle.write("\n// shader_start_bench edit\n")  # a new source, so the reload compiles
        editor.wait_log_count(marker, before + 1)

    window = measure_window(editor, args, action)
    return dict(window, reloads=read_text(os.path.join(WORK_DIR, LOG_FILE)).count(marker) - before)


# --- Measuring ----------------------------------------------------------------------------------------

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


def measure_run(args, case):
    """One measured editor run."""
    env = make_environment(args, case)
    prepare_work_directory(args, clear_caches=(case == "cold"))
    configure(args, trace_keys=False)
    editor = Editor_run(args, env)
    try:
        drain_tick, drain_s = editor.wait_drained()
        start_s, start_tick = start_time(editor, args, drain_tick)
        editor.wait_all_drained()
        rest_first = editor.latest_tick + 1
        samples = {}
        for _ in range(args.rest_frames):
            for timer in editor.call("get_gpu_timers")["timers"]:
                samples.setdefault(timer["label"], []).append(timer["ms"])
        editor.collect()
        result = {
            "case":          case,
            "scene":         scene_name(args),
            "path":          args.path,
            "build_count":   args.build_count,
            "switch_limit":  args.switch_limit,
            "background_threads": args.background_threads,
            "draw_lists":    args.draw_lists,
            "start_s":       start_s,
            "start_tick":    start_tick,
            "drain_s":       drain_s,
            "drain_tick":    drain_tick,
            "owner_drain_s": dict(editor.owner_drain_s),
            "owner_busy_s":  dict(editor.owner_busy_s),
            "startup":       editor.frame_times(1, drain_tick),
            # R18: the frames between the start and the drain.
            "after_start":   editor.frame_times(start_tick + 1, drain_tick) if drain_tick > start_tick else None,
            "rest":          editor.frame_times(rest_first, editor.latest_tick),
            "gpu_median_ms": {label: statistics.median(values) for label, values in samples.items()},
        }
        if args.edit:
            result["edit_material"] = edit_material(editor, args)
            result["change_preset"] = change_preset(editor, args)
            result["edit_shader"]   = edit_shader(editor, args)
    finally:
        editor.stop()
    log = read_text(os.path.join(WORK_DIR, LOG_FILE))
    # With --scene the scene loads after frame 12: its builds are in the line the editor logs at exit.
    result["builds"] = parse_startup_builds(log, "Session builds" if args.scene else "Startup builds")
    result["builds_at_frame_12"] = parse_startup_builds(log)
    result["machine"] = f"{cpu_name()} / {log_value(log, 'Device name')}"
    result["driver"] = f"{log_value(log, 'Driver name')} {log_value(log, 'Driver info')}"
    result["driver_cache_switches"] = {name: env[name] for name in DRIVER_CACHE_SWITCHES if name in env}
    result["editor"] = os.path.relpath(editor_path(args), REPO_ROOT)
    result["exit"] = editor.exit
    return result, log


def prime_warm(args):
    """A run that waits for the drain and exits, leaving its caches."""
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
        raise RuntimeError(f"the priming run of the warm case: {editor.exit}")


def editor_path(args):
    return args.editor if os.path.isabs(args.editor) else os.path.join(REPO_ROOT, args.editor)


def write_result(result, log, index):
    os.makedirs(OUT_DIR, exist_ok=True)
    stamp = datetime.datetime.now().strftime("%Y%m%d_%H%M%S")
    stem = os.path.join(OUT_DIR, f"{stamp}_{result['scene']}_{result['case']}_{index}")
    with open(stem + ".json", "w", encoding="utf-8") as handle:
        json.dump(result, handle, indent=2)
        handle.write("\n")
    with open(stem + ".log", "w", encoding="utf-8") as handle:
        handle.write(log)
    print(f"written: {os.path.relpath(stem, REPO_ROOT)}.json", flush=True)


def spread(results, get):
    values = [get(r) for r in results]
    return f"{statistics.median(values):.2f} ({min(values):.2f}-{max(values):.2f})"


def table_line(results):
    first = results[0]
    switches = " ".join(f"{k}={v}" for k, v in first["driver_cache_switches"].items()) or "driver cache on"

    def times(window):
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
        first["machine"], first["driver"], switches, first["case"], first["scene"], first["path"], str(len(results)),
        spread(results, lambda r: r["start_s"]), spread(results, lambda r: r["drain_s"]),
        times("startup"), times("rest"),
        f"{gpu(lambda label: label == 'Viewport window'):.3f} / {gpu(lambda label: label.startswith('Shadow ')):.3f}",
        builds("spirv_compiles", "spirv_compile_ms"), builds("spirv_cache_hits", "spirv_cache_hit_ms"),
        builds("shader_objects", "shader_object_ms"), builds("render_pipelines", "render_pipeline_ms"),
        builds("compute_pipelines", "compute_pipeline_ms"),
        f"{statistics.median(r['builds']['prewarm_all_ms'] for r in results):.0f}",
    ]
    if "edit_material" in first:
        for window in ("edit_material", "change_preset", "edit_shader"):
            # duration_ms too: a shader reload runs on the main thread outside the main_ms and render_ms terms.
            cells += [times(window), spread(results, lambda r: r[window]["duration_ms"]["max"])]
    return "| " + " | ".join(cells) + " |"


def table_header(edit):
    cells = ["machine", "driver", "driver cache", "case", "scene", "path", "runs", "start s", "drain s",
             "to drain: main ms med / max", "to drain: render ms med / max",
             "rest: main ms med / max", "rest: render ms med / max", "GPU ms viewport / shadows",
             "SPIR-V compiles", "SPIR-V cache hits", "shader objects", "render pipelines", "compute pipelines", "prewarm_all ms"]
    if edit:
        for name in ("material edit", "preset change", "shader edit"):
            cells += [f"{name}: main ms med / max", f"{name}: render ms med / max", f"{name}: longest tick ms"]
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


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--editor", required=True, help="editor executable (relative to the repo root or absolute)")
    parser.add_argument("--runs", type=int, default=5, help="measured runs per case")
    parser.add_argument("--case", choices=("both", "cold", "warm"), default="both")
    parser.add_argument("--scene", default=None, help="scene file a startup script opens (default: the default scene)")
    parser.add_argument("--edit", action="store_true", help="also measure a material edit, a preset change and a shader edit")
    parser.add_argument("--key-census", action="store_true", help="print the shader key census of one cold run")
    parser.add_argument("--rest-frames", type=int, default=300, help="frames at rest after the drain")
    parser.add_argument("--edit-frames", type=int, default=60, help="frames measured after each edit")
    parser.add_argument("--path", choices=PATHS, default="specialized_only", help="the editor's shader_variant_path")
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
    if args.scene and not os.path.isfile(args.scene):
        parser.error(f"no scene file {args.scene}")

    if args.key_census:
        args.edit = False
        run_census(args)
        return 0

    lines = []
    for case in (("cold", "warm") if args.case == "both" else (args.case,)):
        if case == "warm":
            prime_warm(args)
        results = []
        for index in range(args.runs):
            result, log = measure_run(args, case)
            write_result(result, log, index)
            results.append(result)
        lines.append(table_line(results))
    print()
    print(table_header(args.edit))
    print("\n".join(lines), flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
