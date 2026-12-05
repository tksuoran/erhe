#!/usr/bin/env python3
"""Per-node checks of the texture graph node types (doc/editor/texture_graph.md
"Verification Strategy", decision D20 of doc/plans/texture_graph.md).

Launches its own headless editor through prepared_asset_verify.Editor
(doc/testing.md "Verify scripts"), lists the node types with
texture_graph_list_node_types and checks every descriptor node, or those of
--only-stem / --only-nodes:

1. default: the node alone, each output exported at 64 x 64: the export
   succeeds, no value is NaN or infinite (the export's nonfinite_texels),
   and the image is not one constant unless the node is in CONSTANT_OK;
2. connected: every input linked to the standard source of its type
   (STANDARD_SOURCES): the export succeeds and at least one output differs
   from check 1 unless the node is in CONNECTED_SAME_OK;
3. sweep: from the connected state, each enum value and each state of each
   bool, one at a time: the export of every output succeeds;
4. seed: a seeded node gives a different image after a reseed, unless it is
   in RESEED_SAME_OK;
5. reference: mean and standard deviation per channel of the check 1 images
   against scripts/texture_graph_reference/<stem>.json (tolerance 0.05), and
   for an unseeded node the 4 x 4 block averages (tolerance 0.08). --record
   writes the entries of the nodes it ran into those files instead.

--sheet writes logs/texture_graph_nodes/<stem>.png, the check 1 renders at
128 x 128 in a grid in table order, and <stem>.txt naming the node and output
of each cell. One line is printed per failed check, then the summary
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

# Input value type -> (source node type, output slot) linked to it by check 2.
STANDARD_SOURCES = {
    "f":    ("perlin", 0),
    "rgb":  ("perlin_color", 0),
    "rgba": ("perlin_color", 0),
}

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
}

# Nodes whose outputs stay the same with every input linked to its standard source.
CONNECTED_SAME_OK = {
    "compare",         # both inputs get the same source, and the node measures their difference
    "roman_numerals",  # bevel_map scales Bevel, whose default is 0
    "seven_segment",   # bevel_map scales Bevel, whose default is 0
    "edge_detect",     # the standard perlin source stays under the 0.4 threshold; unit H5 revisits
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
    def __init__(self, editor, work_dir):
        self.editor   = editor
        self.work_dir = work_dir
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
        if value_type not in STANDARD_SOURCES:
            return None
        node_type, slot = STANDARD_SOURCES[value_type]
        if node_type not in self.sources:
            self.sources[node_type] = self.add(node_type)
        return self.sources[node_type], slot

    def set_parameters(self, node_id, parameters):
        return self.try_call("texture_graph_set_parameter", {"node_id": node_id, "parameters": parameters})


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


def run_node(session, info, results, references, recorded, sheet_cells, record):
    node_type = info["type"]
    outputs   = info["outputs"]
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

    if sheet_cells is not None:
        for slot in range(len(outputs)):
            exported = session.export(node_id, slot, SHEET_SIZE)
            sheet_cells.append((node_type, slot, None if isinstance(exported, str) else exported[2]))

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

    # 5. reference
    stem = info["stem"]
    failures = []
    stats_by_slot = {}
    for slot, (width, height, rows) in default_images.items():
        stats = image_stats(width, height, rows)
        stats_by_slot[str(slot)] = stats
        entry = references.get(stem, {}).get(node_type, {}).get(str(slot))
        if entry is None:
            failures.append(f"output {slot}: no reference recorded")
        else:
            failures += [f"output {slot}: {text}" for text in compare_reference(entry, stats, not info["seeded"])]
    if record:
        if len(default_images) == len(outputs):
            recorded.setdefault(stem, {})[node_type] = stats_by_slot
    else:
        results.record(node_type, 5, failures)

    # 2. connected
    inputs = info["inputs"]
    if inputs:
        failures = []
        for slot, pin in enumerate(inputs):
            source = session.source(pin["type"])
            if source is None:
                failures.append(f"input {pin['name']}: no standard source for type {pin['type']}")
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
            elif (slot in default_images) and (exported[2] != default_images[slot][2]):
                differs = True
        if not differs and not failures and (node_type not in CONNECTED_SAME_OK):
            failures.append("no output changed with the inputs connected")
        results.record(node_type, 2, failures)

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

def load_references(stems):
    references = {}
    for stem in stems:
        path = os.path.join(REFERENCE_DIR, f"{stem}.json")
        if os.path.isfile(path):
            with open(path, "r", encoding="utf-8") as file:
                references[stem] = json.load(file)
    return references


def write_references(references, recorded):
    os.makedirs(REFERENCE_DIR, exist_ok=True)
    for stem, nodes in recorded.items():
        merged = dict(references.get(stem, {}))
        merged.update(nodes)
        path = os.path.join(REFERENCE_DIR, f"{stem}.json")
        # One line per output, so a re-record diffs per output.
        lines = []
        for node_type in sorted(merged):
            slots = merged[node_type]
            slot_lines = [f'    "{slot}": {json.dumps(slots[slot], sort_keys=True)}' for slot in sorted(slots, key=int)]
            lines.append(f'  "{node_type}": {{\n' + ",\n".join(slot_lines) + "\n  }")
        with open(path, "w", encoding="utf-8", newline="\n") as file:
            file.write("{\n" + ",\n".join(lines) + "\n}\n")
        print(f"recorded {len(nodes)} node(s) into {os.path.relpath(path, REPO_ROOT)}")


def write_sheet(stem, cells):
    os.makedirs(SHEET_DIR, exist_ok=True)
    columns = min(SHEET_COLUMNS, len(cells))
    rows_of_cells = (len(cells) + columns - 1) // columns
    width  = columns * SHEET_SIZE
    height = rows_of_cells * SHEET_SIZE
    blank  = b"\x40\x00\x40\xff" * SHEET_SIZE  # magenta-ish marks a failed export
    rows   = [bytearray(b"\x00\x00\x00\xff" * width) for _ in range(height)]
    lines  = []
    for index, (node_type, slot, image_rows) in enumerate(cells):
        cell_x, cell_y = index % columns, index // columns
        lines.append(f"row {cell_y} column {cell_x}: {node_type} output {slot}" + ("" if image_rows else " (export failed)"))
        for y in range(SHEET_SIZE):
            source = image_rows[y] if image_rows else blank
            start  = cell_x * SHEET_SIZE * 4
            rows[(cell_y * SHEET_SIZE) + y][start:start + (SHEET_SIZE * 4)] = source
    encode_png(os.path.join(SHEET_DIR, f"{stem}.png"), width, height, [bytes(r) for r in rows])
    with open(os.path.join(SHEET_DIR, f"{stem}.txt"), "w", encoding="utf-8", newline="\n") as file:
        file.write("\n".join(lines) + "\n")


# --- Main ------------------------------------------------------------------------

def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--editor", default=DEFAULT_EDITOR)
    parser.add_argument("--only-stem", default="", help="comma-separated stems to check")
    parser.add_argument("--only-nodes", default="", help="comma-separated node types to check")
    parser.add_argument("--record", action="store_true", help="write the check 1 statistics as the reference")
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
        references = load_references(stems)
        recorded = {}

        scene = new_scene(editor)
        editor.call("create_graph_texture", {"name": "Node verify", "scene_name": scene})
        session = Session(editor, work_dir)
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
