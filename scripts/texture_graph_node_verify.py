#!/usr/bin/env python3
"""Per-node checks of the texture graph node types (doc/editor/texture_graph.md
"Verification Strategy", decision D20 of doc/plans/texture_graph.md).

Launches its own headless editor through prepared_asset_verify.Editor
(doc/testing.md "Verify scripts"), lists the node types with
texture_graph_list_node_types and checks every descriptor node, or those of
--only-stem / --only-nodes:

0. source: each standard source (STANDARD_SOURCES) spans the value range and
   varies, so the filters linked to it in check 2 have something to act on;
1. default: the node alone, each output exported at 64 x 64: the export
   succeeds, no value is NaN or infinite (the export's nonfinite_texels),
   and the image is not one constant unless the node is in CONSTANT_OK;
2. connected: every input linked to the standard source of its type: the
   export succeeds and at least one output differs from check 1 exactly
   when the node is not in CONNECTED_SAME_OK;
3. sweep: from the connected state, each enum value and each state of each
   bool, one at a time: the export of every output succeeds;
4. seed: a seeded node gives a different image after a reseed, unless it is
   in RESEED_SAME_OK;
5. reference: mean and standard deviation per channel of the check 1 and the
   check 2 images against scripts/texture_graph_reference/<stem>.json
   (tolerance 0.05), and for an unseeded node the 4 x 4 block averages
   (tolerance 0.08). --record writes the entries of the nodes it ran into
   those files instead.

--sheet writes logs/texture_graph_nodes/<stem>.png, per node output the
check 1 render and the check 2 render side by side at 128 x 128, and
<stem>.txt naming the node, output and state of each cell. One line is
printed per failed check, then the summary
"nodes=<n> checks=<n> pass=<n> fail=<n>".
"""

import argparse
import json
import math
import os
import shutil
import struct
import sys
import tempfile
import time
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from prepared_asset_verify import REPO_ROOT, Editor  # noqa: E402

DEFAULT_EDITOR = "build_vs2026_vulkan_headless/bin/Debug/editor.exe" if sys.platform == "win32" else "build_ninja_linux_vulkan_headless/bin/editor"
REFERENCE_DIR  = os.path.join(REPO_ROOT, "scripts", "texture_graph_reference")
SHEET_DIR      = os.path.join(REPO_ROOT, "logs", "texture_graph_nodes")
CHECK_SIZE     = 64
SWEEP_SIZE     = 16
SHEET_SIZE     = 128
SHEET_COLUMNS  = 8
BLOCKS         = 4
STAT_TOLERANCE  = 0.05
BLOCK_TOLERANCE = 0.08
RESEED_VALUE   = 0.5
EXPORT_TIMEOUT = 300.0

REFERENCE_FORMAT = 2

# Input value type -> (source node type, output value type, parameters) linked
# to it by check 2. One octave at scale 16 spans nearly the full range and has
# gradients steep enough for edge_detect's 0.4 threshold; check 0 tests both.
NOISE_SOURCE = {"scale_x": 16.0, "scale_y": 16.0, "iterations": 1.0, "persistence": 0.5, "seed": 0.0}
STANDARD_SOURCES = {
    "f":     ("perlin",       "f",     NOISE_SOURCE),
    "rgb":   ("perlin_color", "rgb",   NOISE_SOURCE),
    "rgba":  ("perlin_color", "rgb",   NOISE_SOURCE),
    "sdf2d": ("sdcircle",     "sdf2d", {}),
    "fill":  ("bricks",       "fill",  {}),
}
# Check 0: the first channel of a standard source's 64 x 64 export.
SOURCE_MIN_AT_MOST  = 0.1
SOURCE_MAX_AT_LEAST = 0.9
SOURCE_STD_AT_LEAST = 0.15
# At least this fraction of texels steps by more than SOURCE_EDGE_STEP to the
# next texel (a gradient near 10 per uv unit, the order edge_detect needs).
SOURCE_EDGE_STEP     = 0.15
SOURCE_EDGE_FRACTION = 0.1

# Outputs that are one constant when the node stands alone with its default
# parameters and unconnected inputs: "<type>" (every output) or "<type>:<slot>".
CONSTANT_OK = {
    "uniform",            # a single color by definition
    "uniform_greyscale",  # a single value by definition
    # Every input defaults to a constant expression.
    "brightness_contrast", "normal_map", "math", "invert", "shear", "tones_map", "tones_step",
    "convert_colorspace", "default_color", "compare", "combine", "decompose", "swap_channels",
    "switch", "switch_grayscale", "switch_rgb",
    "math_v3", "smooth_minmax", "set_alpha", "color_conversion", "normal_map_convert", "pixelize",
    "color_pick", "normal_blend2", "randomize", "pack_1x32_to_2x16", "pack_2x16_to_1x32",
    "pack_2x32_to_4x16", "pack_4x16_to_2x32",
    "edge_detect", "edge_detect_1", "edge_detect_2", "edge_detect_3", "sharpen", "make_tileable",
    "supersample", "normal2height_simple", "height_to_angle", "height_to_offset", "crop",
    "tile2x2",
}

# Nodes whose outputs stay the same with every input linked to its standard source.
CONNECTED_SAME_OK = {
    "compare",         # both inputs get the same source, and the node measures their difference
    "roman_numerals",  # bevel_map scales Bevel, whose default is 0
    "seven_segment",   # bevel_map scales Bevel, whose default is 0
    "sixteen_segment", # bevel_map scales Bevel, whose default is 0
    "mesh",            # the default Shape 1 (instance block) does not read the input
}

# Seeded nodes whose seed does not reach the image.
# kaleidoscope: the seed feeds only the variation of its input, and the
# unconnected default ignores the variation.
RESEED_SAME_OK = {"kaleidoscope"}


class Results:
    def __init__(self):
        self.checks = 0
        self.failed = 0

    def record(self, node_type, number, failures):
        self.checks += 1
        if failures:
            self.failed += 1
            text = " ".join("; ".join(failures).split())
            print(f"FAIL {node_type} check {number}: {text}", flush=True)


# --- PNG -----------------------------------------------------------------------

def decode_png(path):
    """8-bit RGB / RGBA PNG -> (width, height, list of RGBA rows as bytes)."""
    with open(path, "rb") as file:
        data = file.read()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError(f"not a PNG file: {path}")
    position = 8
    width = height = bit_depth = color_type = None
    idat = bytearray()
    while position + 8 <= len(data):
        length = struct.unpack(">I", data[position:position + 4])[0]
        kind   = data[position + 4:position + 8]
        chunk  = data[position + 8:position + 8 + length]
        position += 12 + length
        if kind == b"IHDR":
            width, height, bit_depth, color_type = struct.unpack(">IIBB", chunk[:10])
        elif kind == b"IDAT":
            idat += chunk
        elif kind == b"IEND":
            break
    if (bit_depth != 8) or (color_type not in (2, 6)):
        raise ValueError(f"unsupported PNG format (depth {bit_depth}, color type {color_type})")
    channels = 4 if (color_type == 6) else 3
    raw      = zlib.decompress(bytes(idat))
    stride   = width * channels
    rows     = []
    previous = bytearray(stride)
    offset   = 0
    for _ in range(height):
        filter_type = raw[offset]
        line = bytearray(raw[offset + 1:offset + 1 + stride])
        offset += 1 + stride
        for i in range(stride):
            left  = line[i - channels] if (i >= channels) else 0
            up    = previous[i]
            if filter_type == 1:
                line[i] = (line[i] + left) & 0xFF
            elif filter_type == 2:
                line[i] = (line[i] + up) & 0xFF
            elif filter_type == 3:
                line[i] = (line[i] + ((left + up) >> 1)) & 0xFF
            elif filter_type == 4:
                upper_left = previous[i - channels] if (i >= channels) else 0
                pa = abs(up - upper_left)
                pb = abs(left - upper_left)
                pc = abs(left + up - (2 * upper_left))
                predictor = left if ((pa <= pb) and (pa <= pc)) else (up if (pb <= pc) else upper_left)
                line[i] = (line[i] + predictor) & 0xFF
            elif filter_type != 0:
                raise ValueError(f"unsupported PNG filter {filter_type}")
        previous = line
        if channels == 3:
            rgba = bytearray()
            for x in range(width):
                rgba += line[(x * 3):(x * 3) + 3] + b"\xff"
            line = rgba
        rows.append(bytes(line))
    return width, height, rows


def encode_png(path, width, height, rows):
    def chunk(kind, payload):
        body = kind + payload
        return struct.pack(">I", len(payload)) + body + struct.pack(">I", zlib.crc32(body) & 0xFFFFFFFF)
    raw = b"".join(b"\x00" + row for row in rows)
    data = (b"\x89PNG\r\n\x1a\n" +
            chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(raw, 6)) +
            chunk(b"IEND", b""))
    with open(path, "wb") as file:
        file.write(data)


# --- Image statistics ---------------------------------------------------------

def image_stats(width, height, rows):
    """Mean and standard deviation per channel, and BLOCKS x BLOCKS block averages, in [0, 1]."""
    count = width * height
    sums  = [0.0] * 4
    sq    = [0.0] * 4
    block_w = width // BLOCKS
    block_h = height // BLOCKS
    blocks = [[[0.0] * 4 for _ in range(BLOCKS)] for _ in range(BLOCKS)]
    for y, row in enumerate(rows):
        by = min(y // block_h, BLOCKS - 1)
        for x in range(width):
            bx = min(x // block_w, BLOCKS - 1)
            base = x * 4
            for c in range(4):
                value = row[base + c] / 255.0
                sums[c] += value
                sq[c]   += value * value
                blocks[by][bx][c] += value
    mean = [s / count for s in sums]
    std  = [math.sqrt(max(0.0, (q / count) - (m * m))) for q, m in zip(sq, mean)]
    per_block = block_w * block_h
    block_means = [[[round(v / per_block, 4) for v in cell] for cell in row] for row in blocks]
    return {
        "mean":   [round(v, 4) for v in mean],
        "std":    [round(v, 4) for v in std],
        "blocks": block_means,
    }


def is_constant(rows):
    first = rows[0][0:4]
    return all(row == first * (len(row) // 4) for row in rows)


# --- Editor driving -------------------------------------------------------------

class Session:
    def __init__(self, editor, work_dir, types, results):
        self.editor   = editor
        self.work_dir = work_dir
        self.types    = {t["type"]: t for t in types}
        self.results  = results
        self.counter  = 0
        self.sources  = {}

    def call(self, tool, arguments=None, timeout_s=10.0):
        return self.editor.call(tool, arguments, timeout_s)

    def try_call(self, tool, arguments=None, timeout_s=10.0):
        """(payload, None) on success, (None, error text) on an error result."""
        try:
            return self.call(tool, arguments, timeout_s), None
        except RuntimeError as error:
            return None, str(error)

    def export(self, node_id, slot, size, count_nonfinite=False):
        """(width, height, rows, reply) or an error text."""
        self.counter += 1
        path = os.path.join(self.work_dir, f"export_{self.counter}.png")
        arguments = {"node_id": node_id, "output_slot": slot, "path": path, "width": size, "height": size}
        if count_nonfinite:
            arguments["count_nonfinite"] = True
        reply, error = self.try_call("texture_graph_export_png", arguments, EXPORT_TIMEOUT)
        if error is not None:
            return error
        width, height, rows = decode_png(path)
        os.remove(path)
        return width, height, rows, reply

    def add(self, node_type):
        return self.call("texture_graph_add_node", {"type": node_type})["id"]

    def source(self, value_type):
        """(node id, output slot) of the standard source of value_type, or an error text."""
        if value_type not in STANDARD_SOURCES:
            return f"no standard source for type {value_type}"
        node_type, output_type, parameters = STANDARD_SOURCES[value_type]
        if node_type not in self.sources:
            self.sources[node_type] = self.make_source(node_type, output_type, parameters)
        return self.sources[node_type]

    def make_source(self, node_type, output_type, parameters):
        info = self.types.get(node_type)
        if info is None:
            return f"standard source {node_type} is not a node type of this build"
        slots = [i for i, output in enumerate(info["outputs"]) if output["type"] == output_type]
        if not slots:
            return f"standard source {node_type} has no {output_type} output"
        node_id = self.add(node_type)
        if parameters:
            _, error = self.set_parameters(node_id, parameters)
            if error is not None:
                return f"standard source {node_type}: {error}"
        failures = check_source(self, node_id, slots[0], output_type)
        self.results.record(f"{node_type} (standard source)", 0, failures)
        if failures:
            return f"standard source {node_type} failed check 0"
        return node_id, slots[0]

    def set_parameters(self, node_id, parameters):
        return self.try_call("texture_graph_set_parameter", {"node_id": node_id, "parameters": parameters})


def check_source(session, node_id, slot, output_type):
    """Check 0: the source spans the range, varies and has steep steps for edge filters."""
    if output_type not in ("f", "rgb", "rgba"):
        return []  # sdf2d / fill hold distances and fill data, not a displayable range
    exported = session.export(node_id, slot, CHECK_SIZE)
    if isinstance(exported, str):
        return [exported]
    width, height, rows = exported[0], exported[1], exported[2]
    values = [[row[x * 4] / 255.0 for x in range(width)] for row in rows]
    flat = [v for line in values for v in line]
    mean = sum(flat) / len(flat)
    std = math.sqrt(max(0.0, (sum(v * v for v in flat) / len(flat)) - (mean * mean)))
    steep = 0
    for y in range(height):
        for x in range(width):
            here = values[y][x]
            step = max(abs(values[y][(x + 1) % width] - here), abs(values[(y + 1) % height][x] - here))
            if step > SOURCE_EDGE_STEP:
                steep += 1
    failures = []
    if min(flat) > SOURCE_MIN_AT_MOST:
        failures.append(f"minimum {min(flat):.3f} above {SOURCE_MIN_AT_MOST}")
    if max(flat) < SOURCE_MAX_AT_LEAST:
        failures.append(f"maximum {max(flat):.3f} below {SOURCE_MAX_AT_LEAST}")
    if std < SOURCE_STD_AT_LEAST:
        failures.append(f"standard deviation {std:.3f} below {SOURCE_STD_AT_LEAST}")
    if (steep / len(flat)) < SOURCE_EDGE_FRACTION:
        failures.append(f"{steep} texels step over {SOURCE_EDGE_STEP}, fewer than {SOURCE_EDGE_FRACTION:.0%}")
    return failures


def new_scene(editor):
    before = set(editor.scene_names())
    editor.call("create_scene")
    deadline = time.monotonic() + 300.0
    while time.monotonic() < deadline:
        added = [name for name in editor.scene_names() if name not in before]
        if added:
            editor.wait_idle()
            return added[0]
    raise RuntimeError("create_scene: no new scene")


def parameter_default(parameter):
    return parameter.get("default")


def sweep_values(parameter):
    """(value, label) for each enum value and each bool state."""
    if parameter["kind"] == "enum":
        return [(index, f"{parameter['name']}={label}") for index, label in enumerate(parameter["enum_labels"])]
    if parameter["kind"] == "bool":
        return [(state, f"{parameter['name']}={'true' if state else 'false'}") for state in (False, True)]
    return []


# --- Checks ----------------------------------------------------------------------

def compare_reference(entry, stats, unseeded):
    failures = []
    for key in ("mean", "std"):
        for c, (expected, actual) in enumerate(zip(entry[key], stats[key])):
            if abs(expected - actual) > STAT_TOLERANCE:
                failures.append(f"{key}[{'rgba'[c]}] {actual:.3f} vs {expected:.3f}")
    if unseeded:
        worst = 0.0
        worst_at = None
        for y, (row_e, row_a) in enumerate(zip(entry["blocks"], stats["blocks"])):
            for x, (cell_e, cell_a) in enumerate(zip(row_e, row_a)):
                for c, (expected, actual) in enumerate(zip(cell_e, cell_a)):
                    difference = abs(expected - actual)
                    if difference > worst:
                        worst, worst_at = difference, (x, y, "rgba"[c], actual, expected)
        if worst > BLOCK_TOLERANCE:
            x, y, channel, actual, expected = worst_at
            failures.append(f"block ({x},{y}).{channel} {actual:.3f} vs {expected:.3f}")
    return failures


def constant_ok(node_type, slot):
    return (node_type in CONSTANT_OK) or (f"{node_type}:{slot}" in CONSTANT_OK)


def compare_stats(label, reference, images, unseeded):
    """Check 5 for one state: failures, and the stats per slot for --record."""
    failures = []
    stats_by_slot = {}
    for slot, (width, height, rows) in images.items():
        stats = image_stats(width, height, rows)
        stats_by_slot[str(slot)] = stats
        entry = (reference or {}).get(str(slot))
        if entry is None:
            failures.append(f"{label} output {slot}: no reference recorded")
        else:
            failures += [f"{label} output {slot}: {text}" for text in compare_reference(entry, stats, unseeded)]
    return failures, stats_by_slot


def run_node(session, info, results, references, recorded, sheet_cells, record):
    node_type = info["type"]
    outputs   = info["outputs"]
    inputs    = info["inputs"]
    added     = session.call("texture_graph_add_node", {"type": node_type})
    node_id   = added["id"]

    # 1. default
    failures = []
    default_images = {}
    for slot in range(len(outputs)):
        exported = session.export(node_id, slot, CHECK_SIZE, count_nonfinite=True)
        if isinstance(exported, str):
            failures.append(f"output {slot}: {exported}")
            continue
        width, height, rows, reply = exported
        default_images[slot] = (width, height, rows)
        if reply.get("nonfinite_texels", 0) != 0:
            failures.append(f"output {slot}: {reply['nonfinite_texels']} non-finite texels")
        if is_constant(rows) and not constant_ok(node_type, slot):
            failures.append(f"output {slot}: constant image {list(rows[0][0:4])}")
    results.record(node_type, 1, failures)

    sheet_default = {}
    if sheet_cells is not None:
        for slot in range(len(outputs)):
            exported = session.export(node_id, slot, SHEET_SIZE)
            sheet_default[slot] = None if isinstance(exported, str) else exported[2]

    # 4. seed
    if info["seeded"]:
        failures = []
        _, error = session.set_parameters(node_id, {"seed": RESEED_VALUE})
        if error is not None:
            failures.append(error)
        else:
            differs = False
            for slot, (_, _, rows) in default_images.items():
                exported = session.export(node_id, slot, CHECK_SIZE)
                if isinstance(exported, str):
                    failures.append(f"output {slot}: {exported}")
                elif exported[2] != rows:
                    differs = True
            if not differs and not failures and (node_type not in RESEED_SAME_OK):
                failures.append("no output changed after a reseed")
            session.set_parameters(node_id, {"seed": added["parameters"]["seed"]})
        results.record(node_type, 4, failures)

    # 2. connected
    connected_images = {}
    sheet_connected = {}
    if inputs:
        failures = []
        for slot, pin in enumerate(inputs):
            source = session.source(pin["type"])
            if isinstance(source, str):
                failures.append(f"input {pin['name']}: {source}")
                continue
            _, error = session.try_call("texture_graph_connect", {
                "source_node_id": source[0], "source_slot": source[1], "sink_node_id": node_id, "sink_slot": slot
            })
            if error is not None:
                failures.append(f"input {pin['name']}: {error}")
        differs = False
        for slot in range(len(outputs)):
            exported = session.export(node_id, slot, CHECK_SIZE)
            if isinstance(exported, str):
                failures.append(f"output {slot}: {exported}")
                continue
            connected_images[slot] = (exported[0], exported[1], exported[2])
            if (slot in default_images) and (exported[2] != default_images[slot][2]):
                differs = True
        if not failures:
            if (not differs) and (node_type not in CONNECTED_SAME_OK):
                failures.append("no output changed with the inputs connected")
            elif differs and (node_type in CONNECTED_SAME_OK):
                failures.append("an output changed with the inputs connected, but the node is in CONNECTED_SAME_OK")
        results.record(node_type, 2, failures)
        if sheet_cells is not None:
            for slot in range(len(outputs)):
                exported = session.export(node_id, slot, SHEET_SIZE)
                sheet_connected[slot] = None if isinstance(exported, str) else exported[2]

    if sheet_cells is not None:
        for slot in range(len(outputs)):
            sheet_cells.append((node_type, slot, sheet_default.get(slot), bool(inputs), sheet_connected.get(slot)))

    # 5. reference
    stem      = info["stem"]
    unseeded  = not info["seeded"]
    reference = references.get(stem, {})
    format_error = reference if isinstance(reference, str) else None
    reference = {} if (format_error is not None) else reference.get(node_type, {})
    failures, default_stats = compare_stats("default", reference.get("default"), default_images, unseeded)
    connected_stats = {}
    if inputs:
        connected_failures, connected_stats = compare_stats("connected", reference.get("connected"), connected_images, unseeded)
        failures += connected_failures
    if format_error is not None:
        failures = [format_error]
    if record:
        complete = (len(default_images) == len(outputs)) and ((not inputs) or (len(connected_images) == len(outputs)))
        if complete:
            entry = {"default": default_stats}
            if inputs:
                entry["connected"] = connected_stats
            recorded.setdefault(stem, {})[node_type] = entry
    else:
        results.record(node_type, 5, failures)

    # 3. sweep
    swept = [p for p in info["parameters"] if p["kind"] in ("enum", "bool")]
    if swept:
        failures = []
        for parameter in swept:
            for value, label in sweep_values(parameter):
                _, error = session.set_parameters(node_id, {parameter["name"]: value})
                if error is not None:
                    failures.append(f"{label}: {error}")
                    continue
                for slot in range(len(outputs)):
                    exported = session.export(node_id, slot, SWEEP_SIZE)
                    if isinstance(exported, str):
                        failures.append(f"{label} output {slot}: {exported}")
            session.set_parameters(node_id, {parameter["name"]: parameter_default(parameter)})
        results.record(node_type, 3, failures)

    session.call("texture_graph_remove_node", {"node_id": node_id})


# --- Reference files and sheets ---------------------------------------------------

def load_references(stems, record):
    """{stem: {node type: {"default": {slot: stats}, "connected": {slot: stats}}}}, or an error text per stem."""
    references = {}
    for stem in stems:
        path = os.path.join(REFERENCE_DIR, f"{stem}.json")
        if os.path.isfile(path):
            with open(path, "r", encoding="utf-8") as file:
                content = json.load(file)
            if content.get("format") == REFERENCE_FORMAT:
                references[stem] = content["nodes"]
            elif record:
                print(f"{os.path.relpath(path, REPO_ROOT)}: format {content.get('format')} replaced by format {REFERENCE_FORMAT}")
            else:
                references[stem] = (
                    f"{os.path.relpath(path, REPO_ROOT)} has reference format {content.get('format')}, "
                    f"expected {REFERENCE_FORMAT}; re-record with --record"
                )
    return references


def write_references(references, recorded):
    os.makedirs(REFERENCE_DIR, exist_ok=True)
    for stem, nodes in recorded.items():
        merged = dict(references.get(stem, {}))
        merged.update(nodes)
        path = os.path.join(REFERENCE_DIR, f"{stem}.json")
        # One line per output and state, so a re-record diffs per output.
        node_texts = []
        for node_type in sorted(merged):
            state_texts = []
            for state in ("default", "connected"):
                slots = merged[node_type].get(state)
                if slots is None:
                    continue
                slot_lines = [f'        "{slot}": {json.dumps(slots[slot], sort_keys=True)}' for slot in sorted(slots, key=int)]
                state_texts.append(f'      "{state}": {{\n' + ",\n".join(slot_lines) + "\n      }")
            node_texts.append(f'    "{node_type}": {{\n' + ",\n".join(state_texts) + "\n    }")
        with open(path, "w", encoding="utf-8", newline="\n") as file:
            file.write(f'{{\n  "format": {REFERENCE_FORMAT},\n  "nodes": {{\n' + ",\n".join(node_texts) + "\n  }\n}\n")
        print(f"recorded {len(nodes)} node(s) into {os.path.relpath(path, REPO_ROOT)}")


def write_sheet(stem, cells):
    """Per node output a pair of cells: the default render, then the connected one."""
    os.makedirs(SHEET_DIR, exist_ok=True)
    pairs_per_row = SHEET_COLUMNS // 2
    columns = 2 * min(pairs_per_row, len(cells))
    rows_of_cells = (len(cells) + pairs_per_row - 1) // pairs_per_row
    width  = columns * SHEET_SIZE
    height = rows_of_cells * SHEET_SIZE
    failed = b"\x40\x00\x40\xff" * SHEET_SIZE  # dark magenta marks a failed export
    rows   = [bytearray(b"\x00\x00\x00\xff" * width) for _ in range(height)]
    lines  = []

    def place(cell_x, cell_y, image_rows):
        start = cell_x * SHEET_SIZE * 4
        for y in range(SHEET_SIZE):
            source = image_rows[y] if image_rows else failed
            rows[(cell_y * SHEET_SIZE) + y][start:start + (SHEET_SIZE * 4)] = source

    for index, (node_type, slot, default_rows, has_inputs, connected_rows) in enumerate(cells):
        cell_x, cell_y = 2 * (index % pairs_per_row), index // pairs_per_row
        lines.append(f"row {cell_y} column {cell_x}: {node_type} output {slot} default" + ("" if default_rows else " (export failed)"))
        place(cell_x, cell_y, default_rows)
        if has_inputs:
            lines.append(f"row {cell_y} column {cell_x + 1}: {node_type} output {slot} connected" + ("" if connected_rows else " (export failed)"))
            place(cell_x + 1, cell_y, connected_rows)
        else:
            lines.append(f"row {cell_y} column {cell_x + 1}: {node_type} output {slot} connected (no inputs, left black)")
    encode_png(os.path.join(SHEET_DIR, f"{stem}.png"), width, height, [bytes(r) for r in rows])
    with open(os.path.join(SHEET_DIR, f"{stem}.txt"), "w", encoding="utf-8", newline="\n") as file:
        file.write("\n".join(lines) + "\n")


# --- Main ------------------------------------------------------------------------

def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--editor", default=DEFAULT_EDITOR)
    parser.add_argument("--only-stem", default="", help="comma-separated stems to check")
    parser.add_argument("--only-nodes", default="", help="comma-separated node types to check")
    parser.add_argument("--record", action="store_true", help="write the check 1 and check 2 statistics as the reference")
    parser.add_argument("--sheet", action="store_true", help="write logs/texture_graph_nodes/<stem>.png and .txt")
    parser.add_argument("--keep", action="store_true", help="keep the temporary export directory")
    args = parser.parse_args()

    only_stems = {s for s in args.only_stem.split(",") if s}
    only_nodes = {s for s in args.only_nodes.split(",") if s}

    work_dir = tempfile.mkdtemp(prefix="texture_graph_node_verify_")
    editor = Editor(args.editor)
    results = Results()
    node_count = 0
    try:
        types = [t for t in editor.call("texture_graph_list_node_types")["types"] if t["descriptor"]]
        known = {t["type"] for t in types}
        for name in sorted(only_nodes - known):
            raise RuntimeError(f"--only-nodes: unknown node type {name}")
        selected = [
            t for t in types
            if ((not only_stems) or (t["stem"] in only_stems)) and ((not only_nodes) or (t["type"] in only_nodes))
        ]
        if not selected:
            raise RuntimeError("no node type selected")
        stems = []
        for t in selected:
            if t["stem"] not in stems:
                stems.append(t["stem"])
        references = load_references(stems, args.record)
        recorded = {}

        scene = new_scene(editor)
        editor.call("create_graph_texture", {"name": "Node verify", "scene_name": scene})
        session = Session(editor, work_dir, types, results)
        for stem in stems:
            cells = [] if args.sheet else None
            for info in (t for t in selected if t["stem"] == stem):
                node_count += 1
                run_node(session, info, results, references, recorded, cells, args.record)
            if args.sheet:
                write_sheet(stem, cells)
        if args.record:
            write_references(references, recorded)
    finally:
        editor.stop()
        if not args.keep:
            shutil.rmtree(work_dir, ignore_errors=True)

    passed = results.checks - results.failed
    print(f"nodes={node_count} checks={results.checks} pass={passed} fail={results.failed}")
    return 1 if results.failed else 0


if __name__ == "__main__":
    sys.exit(main())
