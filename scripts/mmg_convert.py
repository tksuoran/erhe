#!/usr/bin/env python3
"""Material Maker node converter for the texture graph (doc/editor/texture_graph.md
"Porting a Material Maker node").

Reads the .mmg node files of a Material Maker checkout and writes C++ in the
form of src/editor/texture_graph/nodes/: a starting point the coder edits and
commits, never a build step.

  --descriptor <name>[,<name>...] --out <file>
      For each node: the attribution comment, build_<name>() in the builder
      helpers of texture_node_builder.hpp, the register line and the coverage
      row for doc/editor/texture_graph.md. Parameter defaults are the values
      of the .mmg's instance "parameters" block; a generic node's ports and
      parameters ('#') and its #for blocks are written as the template a
      node expands at its arity. GLSL is copied verbatim.
  --includes <name>[,<name>...] --out <directory>
      Writes texture_node_includes.hpp and .cpp: one mm_include_<name>()
      per Material Maker include, whose code is that node's "global"
      verbatim. The chunks already in the committed texture_node_includes.cpp
      are kept, so the files can be regenerated with only the new names.
      "--includes library" names every include of the library's 2D nodes.
  --check <name>[,<name>...] --editor <path>
      Launches a headless editor, reads texture_graph_list_node_types and
      prints every difference between the node erhe has and the pins and
      parameters --descriptor would write.
  --diff <name>[,<name>...] | --diff-stem <stem>
      Per node, a unified diff of the committed build_<name>() (generated
      text on the left, committed on the right) or "identical", and the line
      "diff: <n> identical, <m> differ: <names>". Only line-end whitespace
      and comment lines are ignored. Exit code 0.

  --type-map [--out <file>] | --type-map --check [--material-maker <dir>]
      Writes the Material Maker type map (D2 of doc/plans/material_maker_import.md):
      src/editor/texture_graph/material_maker_type_map.cpp, one row per
      REPLACEMENTS, INNER_TYPES and GEOMETRY_TYPES entry with its graph (texture,
      or geometry for the 3D SDF nodes), its fidelity (exact or approximate),
      added parameter values and, for geometry rows, the .mmg defaults, and the
      erhe types ported from a .mmg of another name, onto which the importer
      maps no node without a row. --check compares the committed file, exit
      code 1 when it differs. Needs no Material Maker checkout; with one, exit
      code 1 also when a .mmg named as such an erhe type has no row, or when a
      geometry row's defaults are not its .mmg's.

  --group <name>[,<name>...] [--library-graph "<display name>"[,...]] [--stem <stem>] [--out <file>] [--dry-run]
      Converts a compound (.mmg of type "graph") to the library group asset
      res/editor/texture_graph/library/<name>.json (doc/editor/texture_graph.md
      "Library groups"): ios ports become group_input / group_output nodes,
      buffer and iterate_buffer the buffer node and an iteration zone, the
      remote's widgets the asset's exposed parameters (a target holding a
      size in pixels or a buffer format gets the map pow2 or f32_format,
      after the targets without one: TARGET_MAPS), a node erhe has keeps its
      type (INNER_TYPES maps an older version to the newer erhe node), an
      enum value is matched to erhe's list by code, and a seeded inner node
      gets Material Maker's seed (seed_int / 2^32, seed, or its position). A
      linked parameter whose targets all need a map states its own kind.
      --library-graph converts an inline graph of material_maker/library/base.json
      (type "graph", picked by its display name) as the asset <snake_case name>.
      A graph node inside a compound becomes its own asset <group>_<node name>
      with "hidden": true, which the palette leaves out.
      An inline shader, a node whose float parameter is an expression, and a
      shader .mmg the library does not name become hidden companion
      descriptors, written with their register lines for
      texture_nodes_<stem>.cpp (default groups_plain) to --out. Inner nodes
      keep their .mmg order, so a re-run writes the same files. --dry-run
      writes nothing and prints "group <name>: lacks <type>: <reason>" for
      each inner node or parameter erhe cannot represent; without --dry-run
      such a compound is not written. The asset names Material Maker's
      license, which res/editor/texture_graph/library/LICENSE.md carries.

A newer .mmg name (REPLACEMENTS: japanese_glyphs2, bricks3, ...) stands for the
erhe node it replaces, whose factory name has no version suffix: --descriptor
writes build_<erhe name>() and the register line under that name, --check and
--diff compare against it, and --diff-stem diffs a replaced node against its
newer .mmg.

Every construct the script recognizes as a porting trap is printed as a
"finding" line and left unchanged.
"""

import argparse
import ast
import copy
import difflib
import json
import math
import os
import re
import sys

REPO_ROOT       = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
NODES_DIR       = os.path.join(REPO_ROOT, "src", "editor", "texture_graph", "nodes")
DESCRIPTORS_DIR = os.path.join(NODES_DIR, "descriptors")
INCLUDES_CPP    = os.path.join(NODES_DIR, "texture_node_includes.cpp")
COMMON_LIBRARY  = os.path.join(REPO_ROOT, "src", "erhe", "texgen", "erhe_texgen", "common_library.cpp")

# Material Maker io type -> erhe Value_type enumerator (doc/erhe/texgen.md).
VALUE_TYPES = {"f": "grayscale", "rgb": "rgb", "rgba": "rgba", "sdf2d": "sdf2d", "fill": "fill"}

# Material Maker parameter type -> kind name of texture_graph_list_node_types.
PARAMETER_KINDS = {
    "float": "float", "color": "color", "enum": "enum", "boolean": "bool",
    "size": "size", "gradient": "gradient", "curve": "curve",
    "polygon": "polygon", "polyline": "polyline", "splines": "splines", "lattice": "lattice",
}
POINT_LIST_KINDS = ("polygon", "polyline", "splines", "lattice")

# Library section (base.json tree_item) -> erhe palette category; the longest prefix wins.
CATEGORIES = [
    ("Simple/Gradient",          "Gradients"),
    ("Simple/SDF",               "SDF"),
    ("Simple",                   "Generators"),
    ("Noise",                    "Generators"),
    ("Pattern",                  "Patterns"),
    ("Filter/Fill",              "Fill"),
    ("Filter/Tones",             "Color"),
    ("Filter/Colorize",          "Color"),
    ("Filter",                   "Filters"),
    ("Transform",                "Transform"),
    ("Miscellaneous/Variations", "Variations"),
    ("Miscellaneous",            "Utility"),
    ("Workflow",                 "Workflow"),
]

# Newer Material Maker node -> the erhe factory name it replaces: erhe registers
# the newer .mmg's descriptor under the unversioned name.
REPLACEMENTS = {
    "japanese_glyphs2": "japanese_glyphs", "seven_segment2": "seven_segment",
    "roman_numerals3": "roman_numerals", "scratches2": "scratches", "weave2": "weave",
    "noise2": "noise", "wavelet_noise2": "wavelet_noise", "fbm4": "fbm", "blend2": "blend",
    "transform2": "transform", "kaleidoscope2": "kaleidoscope", "bricks3": "bricks",
    "beehive2": "beehive", "voronoi2": "voronoi", "normal_map2": "normal_map",
}
REPLACED_BY = {erhe: mmg for mmg, erhe in REPLACEMENTS.items()}


def erhe_name_of(mmg_name):
    return REPLACEMENTS.get(mmg_name, mmg_name)


# Library sections the texture graph does not port (out of scope, doc/editor/texture_graph.md).
LIBRARY_SKIP_SECTIONS = ("3D", "Workflow")

# Fields of a shader_model the descriptor carries no equivalent of.
UNSUPPORTED_MODEL_FIELDS = ("custom", "exports", "preview_shader", "template")

# Godot JSON accepts a comma before a closing bracket; Python's json does not.
TRAILING_COMMA = re.compile(r",(\s*[\]}])")


class Findings:
    def __init__(self):
        self.lines = []

    def add(self, node, text):
        self.lines.append(f"finding {node}: {text}")


# --- Material Maker sources -------------------------------------------------------

class Material_maker:
    def __init__(self, root):
        self.root      = root
        self.nodes_dir = os.path.join(root, "addons", "material_maker", "nodes")
        if not os.path.isdir(self.nodes_dir):
            raise RuntimeError(f"no addons/material_maker/nodes under {root}")
        self.library = []
        self.inline  = {}   # asset name -> library entry of type "graph" (--library-graph)
        library_path = os.path.join(root, "material_maker", "library", "base.json")
        if os.path.isfile(library_path):
            with open(library_path, encoding="utf-8") as file:
                self.library = json.load(file)["lib"]

    def add_inline(self, display_name):
        """Registers the library's inline graph <display_name> under its snake_case name and returns that name."""
        entry = next((e for e in self.library if (e.get("type") == "graph") and (e.get("display_name") == display_name)), None)
        if entry is None:
            raise RuntimeError(f"no inline graph '{display_name}' in material_maker/library/base.json")
        name = re.sub(r"[^a-z0-9]+", "_", display_name.lower()).strip("_")
        self.inline[name] = entry
        return name

    def path(self, name):
        return os.path.join(self.nodes_dir, name + ".mmg")

    def has(self, name):
        return (name in self.inline) or os.path.isfile(self.path(name))

    def load(self, name):
        if name in self.inline:
            return self.inline[name]
        with open(self.path(name), encoding="utf-8") as file:
            text = file.read()
        return json.loads(TRAILING_COMMA.sub(r"\1", text))

    def library_entry(self, name):
        """The node's library entry, or that of its newest version (beehive -> beehive2) for the section."""
        if name in self.inline:
            return self.inline[name]
        versions = re.compile(re.escape(name) + r"\d+$")
        fallback = None
        for entry in self.library:
            if entry.get("type") == name:
                return entry
            if versions.match(entry.get("type", "")):
                fallback = entry
        return fallback

    def global_text(self, name):
        model = self.load(name).get("shader_model") or {}
        return multiline(model.get("global", ""))

    def library_includes(self):
        """Every include named by a node of the library's 2D sections, inner nodes of compounds included."""
        names = []
        for entry in self.library:
            if entry.get("tree_item", "").split("/")[0] in LIBRARY_SKIP_SECTIONS:
                continue
            self.collect_includes(entry, names, set())
        return names

    def collect_includes(self, data, names, seen):
        if isinstance(data, dict):
            model = data.get("shader_model")
            if isinstance(model, dict):
                for include in model.get("includes") or []:
                    if include and (include not in names):
                        names.append(include)
            node_type = data.get("type")
            if isinstance(node_type, str) and ("shader_model" not in data) and (node_type not in seen):
                seen.add(node_type)
                if self.has(node_type):
                    self.collect_includes(self.load(node_type), names, seen)
            for value in data.values():
                self.collect_includes(value, names, seen)
        elif isinstance(data, list):
            for value in data:
                self.collect_includes(value, names, seen)


def multiline(value):
    """loader.gd replace_arrays_with_multiline_strings: a list of lines joins with newlines."""
    if isinstance(value, list):
        return "\n".join(value)
    return value if isinstance(value, str) else ""


# --- erhe sources -----------------------------------------------------------------

CPP_STRING = re.compile(r'"((?:[^"\\\n]|\\.)*)"')


def cpp_concatenation(text):
    return "".join(ast.literal_eval('"' + part + '"') for part in CPP_STRING.findall(text))


def read_erhe_globals():
    """(owner, text) of every GLSL library erhe has: the common library, each chunk, each descriptor global."""
    result = []
    if os.path.isfile(COMMON_LIBRARY):
        with open(COMMON_LIBRARY, encoding="utf-8") as file:
            source = file.read()
        match = re.search(r"c_common_library_glsl\{(.*?)\};", source, re.S)
        if match:
            result.append(("common library", cpp_concatenation(match.group(1))))
    for name, code in read_chunks().items():
        result.append((f"chunk {name}", code))
    if os.path.isdir(DESCRIPTORS_DIR):
        pattern = re.compile(r'd\.name\s*=\s*"([^"]+)"|d\.global\s*=((?:\s*"(?:[^"\\\n]|\\.)*")+)\s*;')
        for file_name in sorted(os.listdir(DESCRIPTORS_DIR)):
            with open(os.path.join(DESCRIPTORS_DIR, file_name), encoding="utf-8") as file:
                source = file.read()
            node = None
            for match in pattern.finditer(source):
                if match.group(1):
                    node = match.group(1)
                else:
                    result.append((f"node {node}", cpp_concatenation(match.group(2))))
    return result


def read_chunks():
    """name -> code of the chunks in the committed texture_node_includes.cpp."""
    chunks = {}
    if not os.path.isfile(INCLUDES_CPP):
        return chunks
    with open(INCLUDES_CPP, encoding="utf-8") as file:
        source = file.read()
    pattern = re.compile(r'\.name\s*=\s*"([^"]+)",\s*\.code\s*=((?:\s*"(?:[^"\\\n]|\\.)*")+)\s*\}')
    for match in pattern.finditer(source):
        chunks[match.group(1)] = cpp_concatenation(match.group(2))
    return chunks


# --- GLSL scanning ----------------------------------------------------------------

def function_definitions(text):
    """Names of functions defined at brace depth 0, as check_texture_node_descriptors() reads them."""
    names = []
    depth = 0
    i = 0
    while i < len(text):
        c = text[i]
        if c == "{":
            depth += 1
        elif c == "}":
            depth -= 1
        elif (depth == 0) and (c == "(") and (i > 0) and is_identifier_char(text[i - 1]):
            begin = i
            while (begin > 0) and is_identifier_char(text[begin - 1]):
                begin -= 1
            before = begin
            while (before > 0) and text[before - 1].isspace():
                before -= 1
            has_type = (before < begin) and (before > 0) and is_identifier_char(text[before - 1])
            end = matching_parenthesis(text, i)
            after = end + 1
            while (after < len(text)) and text[after].isspace():
                after += 1
            if has_type and (after < len(text)) and (text[after] == "{"):
                names.append(text[begin:i])
        i += 1
    return names


def is_identifier_char(c):
    return c.isalnum() or (c == "_")


def matching_parenthesis(text, position):
    depth = 0
    for j in range(position, len(text)):
        if text[j] == "(":
            depth += 1
        elif text[j] == ")":
            depth -= 1
            if depth == 0:
                return j
    return len(text) - 1


def call_arguments(text, function):
    """Argument lists (split at depth 0) of every call of function in text."""
    calls = []
    for match in re.finditer(r"\b" + function + r"\s*\(", text):
        open_position = match.end() - 1
        close_position = matching_parenthesis(text, open_position)
        inner = text[open_position + 1:close_position]
        arguments = []
        depth = 0
        current = ""
        for c in inner:
            if c in "([":
                depth += 1
            elif c in ")]":
                depth -= 1
            if (c == ",") and (depth == 0):
                arguments.append(current.strip())
                current = ""
            else:
                current += c
        arguments.append(current.strip())
        calls.append((text[match.start():close_position + 1], arguments))
    return calls


INTEGER_LITERAL = re.compile(r"^[-+]?\d+$")

# embedded_descriptor.cpp c_glsl_reserved_words: GLSL keywords and reserved words Godot takes as identifiers.
GLSL_RESERVED_WORDS = frozenset("""
    active asm atomic_uint attribute buffer cast centroid class coherent common enum extern external filter fixed
    fvec2 fvec3 fvec4 goto half hvec2 hvec3 hvec4 inline input interface invariant layout long namespace noinline
    noperspective output partition patch precise public readonly resource restrict sample sampler3DRect shared short
    sizeof static subroutine superp template this typedef union unsigned using volatile writeonly
""".split())


def scan_glsl(findings, node, where, text):
    """GLSL that Godot accepts and glslang rejects."""
    for call, arguments in call_arguments(text, "pow"):
        if any(INTEGER_LITERAL.match(argument) for argument in arguments):
            findings.add(node, f"{where}: integer literal argument of pow: {call}")
    for call, arguments in call_arguments(text, "clamp"):
        if any(INTEGER_LITERAL.match(argument) for argument in arguments):
            findings.add(node, f"{where}: integer literal argument of clamp (an error when the value is a float): {call}")
    for match in re.finditer(r"\w+\s*\[\s*\w*\s*\]\s*=\s*\{|\w+\s+\w+\s*\[\s*\w*\s*\]\s*=\s*\{", text):
        findings.add(node, f"{where}: brace-initialized array: {match.group(0)}")
    for word in sorted({m.group(2) for m in re.finditer(r"(\$\(?)?\b([A-Za-z_]\w*)", text) if (m.group(1) is None) and (m.group(2) in GLSL_RESERVED_WORDS)}):
        findings.add(node, f"{where}: GLSL reserved word '{word}' as an identifier")
    if "$?" in text:
        findings.add(node, f"{where}: controlled variation ($?1 - $?4; doc/erhe/texgen.md \"Variations\")")
    if ".variation(" in text:
        findings.add(node, f"{where}: input variation ($in.variation; doc/erhe/texgen.md \"Variations\")")
    for marker in ("@NOCODE", "@KEEPTYPE"):
        if marker in text:
            findings.add(node, f"{where}: {marker} marker, which the descriptor does not interpret")
    for match in re.finditer(r"\$\w+\.(size|texture)\b", text):
        findings.add(node, f"{where}: input suffix {match.group(0)}, which erhe does not substitute")


def scan_collisions(findings, node, own_global, includes, erhe_globals):
    """A function the node's global defines that another, different text defines too."""
    chunks = read_chunks()
    own_names = function_definitions(own_global)
    included_texts = {chunks[name] for name in includes if name in chunks}
    for owner, text in erhe_globals:
        if (text == own_global) or (text in included_texts) or (owner == f"node {node}"):
            continue
        shared = sorted(set(own_names) & set(function_definitions(text)))
        if shared:
            findings.add(node, f"global defines {', '.join(shared)}, which {owner} also defines with a different text")


# --- Node model -------------------------------------------------------------------

class Node_model:
    """A shader_model after generic expansion at arity 1, with the instance defaults.

    A generic node also keeps its template (template: a Node_model with the '#' names and the
    #for blocks), which --descriptor writes; the expansion serves --check and --group."""

    def __init__(self, material_maker, name, findings, data=None):
        """data: an inline shader node of a compound instead of <name>.mmg."""
        self.name = name
        self.erhe_name = erhe_name_of(name)
        self.label_override       = None
        self.category_override    = None
        self.attribution_override = None
        if data is None:
            data = material_maker.load(name)
        if data.get("type") not in (None, "shader"):
            raise RuntimeError(f"{name}.mmg is of type '{data.get('type')}', not a shader node")
        model = data.get("shader_model")
        if not isinstance(model, dict):
            raise RuntimeError(f"{name}.mmg has no shader_model")
        self.instance_values = data.get("parameters") or {}
        for key in ("seed", "seed_locked"):
            if key in data:
                findings.add(name, f"instance '{key}' is {data[key]!r}, not written")
        self.library_entry   = material_maker.library_entry(name)
        self.model_name      = model.get("name", "")
        self.inputs          = [dict(i) for i in model.get("inputs") or []]
        self.outputs         = [dict(o) for o in model.get("outputs") or []]
        self.parameters      = [dict(p) for p in model.get("parameters") or []]
        self.includes        = [i for i in model.get("includes") or [] if i]
        self.global_text     = multiline(model.get("global", ""))
        self.code            = multiline(model.get("code", ""))
        self.instance        = multiline(model.get("instance", ""))
        if "" in (model.get("includes") or []):
            findings.add(name, "includes names an empty string, skipped")
        for field in UNSUPPORTED_MODEL_FIELDS:
            if model.get(field):
                findings.add(name, f"shader_model field '{field}' has no descriptor equivalent, not written")
        for output in self.outputs:
            output_type = output.get("type")
            if (output_type is None) or (output_type not in output):
                for key in output:
                    if key in VALUE_TYPES or key in ("sdf3d", "sdf3dc", "tex3d", "tex3d_gs"):
                        output_type = key
                output["type"] = output_type
        self.template = None
        if self.is_generic():
            self.template = copy.copy(self)
            for key in ("inputs", "outputs", "parameters"):
                setattr(self.template, key, [dict(item) for item in getattr(self, key)])
            findings.add(name, "generic ports kept as a template (arity 1 to 16)")
        self.expand_generic(findings)

    def is_generic(self):
        """gen_shader.gd is_generic(): an input or parameter name holds '#'."""
        return any("#" in item["name"] for item in self.inputs + self.parameters)

    # gen_shader.gd get_generic_range / expand_generic / expand_generic_code at generic_size 1.
    @staticmethod
    def generic_range(items, key):
        first, last = -1, -1
        for i, item in enumerate(items):
            text = item.get(key, "") if key != "*type" else item.get(item.get("type"), "")
            if "#" in text:
                if first == -1:
                    first = i
                elif last != -1:
                    return -1, -1
            elif (first != -1) and (last == -1):
                last = i
        if (first != -1) and (last == -1):
            last = len(items)
        return first, last

    @staticmethod
    def expand_generic_code(code):
        result = ""
        code = code.replace("#count", "1")
        while code:
            position = code.find("#for")
            if position == -1:
                result += code
                break
            result += code[:position]
            code = code[position + 4:]
            end = code.find("#end")
            if end == -1:
                block, code = code, ""
            else:
                block, code = code[:end], code[end + 4:]
            result += block.replace("#", "1")
        return result

    def expand_generic(self, findings):
        first_input, last_input = self.generic_range(self.inputs, "name")
        first_parameter, _      = self.generic_range(self.parameters, "name")
        first_output, last_out  = self.generic_range(self.outputs, "*type")
        if (first_input == -1) and (first_parameter == -1):
            return
        for item in self.inputs:
            if "#" in item["name"]:
                for key in ("name", "label", "shortdesc"):
                    if key in item:
                        item[key] = item[key].replace("#", "1")
        for item in self.parameters:
            if "#" in item["name"]:
                for key in ("name", "shortdesc"):
                    if key in item:
                        item[key] = item[key].replace("#", "1")
        if first_output != -1:
            for item in self.outputs[first_output:last_out]:
                item[item["type"]] = item[item["type"]].replace("#", "1")
        self.code     = self.expand_generic_code(self.code)
        self.instance = self.expand_generic_code(self.instance)

    def label(self):
        """The node's title in Material Maker: the shader_model name."""
        if self.label_override:
            return self.label_override
        if self.model_name:
            return self.model_name
        if self.library_entry and self.library_entry.get("display_name"):
            return self.library_entry["display_name"]
        return self.erhe_name.replace("_", " ").title()

    def category(self):
        if self.category_override:
            return self.category_override
        tree_item = self.library_entry.get("tree_item", "") if self.library_entry else ""
        for prefix, category in CATEGORIES:
            if (tree_item == prefix) or tree_item.startswith(prefix + "/"):
                return category
        return "Utility"


def item_label(item):
    """The label Material Maker shows: "N:" is a row position, an empty label falls back to shortdesc."""
    label = re.sub(r"^\d+:", "", item.get("label", "")).strip()
    if not label:
        label = item.get("shortdesc", "").strip()
    return label if label else item["name"]


def instance_value(model, parameter, findings):
    """The instance block holds the value a new node starts with."""
    name = parameter["name"].replace("#", "1")  # a template's generic parameter takes the value of index 1
    model_default = parameter.get("default")
    if name not in model.instance_values:
        return model_default
    value = model.instance_values[name]
    if without_type(value) != without_type(model_default):
        findings.add(model.name, f"parameter '{name}': default {format_value(value)} from the instance block (shader_model says {format_value(model_default)})")
    return value


def without_type(value):
    """An instance block value carries a "type" key ("Color", "Gradient") the shader_model default may lack."""
    if isinstance(value, dict):
        return {k: without_type(v) for k, v in value.items() if k != "type"}
    if isinstance(value, list):
        return [without_type(v) for v in value]
    return value


def format_value(value):
    return json.dumps(value) if not isinstance(value, float) else repr(value)


def point_list_value(kind, value):
    """A .mmg polygon, polyline, splines or lattice value in the JSON form of Texture_descriptor_node::write_parameters()."""
    value = value if isinstance(value, dict) else {}
    if kind in ("polygon", "polyline"):
        return [{"x": float(p.get("x", 0.0)), "y": float(p.get("y", 0.0))} for p in value.get("points", [])]
    if kind == "splines":
        # types/splines.gd deserialize(): 16 floats per bezier, a trailing partial bezier is dropped.
        values = [float(v) for v in value.get("values", [])]
        count = 16 * (len(values) // 16)
        return [{"x": values[i], "y": values[i + 1], "width": values[i + 2], "offset": values[i + 3]} for i in range(0, count, 4)]
    size = value.get("size", {})
    return {"size": [int(size.get("x", 1)), int(size.get("y", 1))],
            "points": [{"x": float(p.get("x", 0.0)), "y": float(p.get("y", 0.0))} for p in value.get("points", [])]}


def parameter_records(model, findings):
    """The parameters as texture_graph_list_node_types reports them, plus what the C++ needs."""
    records = []
    for parameter in model.parameters:
        kind = PARAMETER_KINDS.get(parameter.get("type"))
        record = {"name": parameter["name"], "label": item_label(parameter), "mm_type": parameter.get("type"), "kind": kind}
        if kind is None:
            findings.add(model.name, f"parameter '{parameter['name']}' of type '{parameter.get('type')}' has no Parameter_kind, not written")
            records.append(record)
            continue
        value = instance_value(model, parameter, findings)
        if parameter.get("control") not in (None, "None"):
            findings.add(model.name, f"parameter '{parameter['name']}': control {parameter['control']!r} is not written")
        if kind == "float":
            if isinstance(value, str):
                findings.add(model.name, f"parameter '{parameter['name']}': the instance value is the expression {value!r}; the shader_model default is written")
                value = parameter.get("default", 0.0)
            record.update({"default": float(value), "min": float(parameter.get("min", 0.0)),
                           "max": float(parameter.get("max", 1.0)), "step": float(parameter.get("step", 0.01))})
            if not (record["min"] <= record["default"] <= record["max"]):
                findings.add(model.name, f"parameter '{parameter['name']}': default {value} lies outside [{record['min']}, {record['max']}]")
            model_default = parameter.get("default")
            if isinstance(model_default, (int, float)) and not (record["min"] <= model_default <= record["max"]):
                findings.add(model.name, f"parameter '{parameter['name']}': the shader_model default {model_default} lies outside its own range")
        elif kind == "color":
            value = value if isinstance(value, dict) else parameter.get("default", {})
            record["default"] = [float(value.get(c, 1.0 if c == "a" else 0.0)) for c in "rgba"]
        elif kind == "enum":
            record["default"] = int(value or 0)
            record["values"] = [(v.get("name", ""), v.get("value", "")) for v in parameter.get("values", [])]
            record["enum_labels"] = [v[0] for v in record["values"]]
        elif kind == "bool":
            record["default"] = bool(value)
        elif kind == "size":
            record.update({"default": int(value), "min": int(parameter.get("first", 4)), "max": int(parameter.get("last", 12))})
        elif kind == "gradient":
            value = value if isinstance(value, dict) else parameter.get("default", {})
            record["interpolation"] = int(value.get("interpolation", 1))
            record["stops"] = [
                (float(p.get("pos", 0.0)), [float(p.get(c, 1.0 if c == "a" else 0.0)) for c in "rgba"])
                for p in value.get("points", [])
            ]
            record["default"] = {"interpolation": record["interpolation"],
                                 "stops": [{"pos": s[0], "color": s[1]} for s in record["stops"]]}
        elif kind == "curve":
            value = value if isinstance(value, dict) else parameter.get("default", {})
            record["points"] = [
                (float(p.get("x", 0.0)), float(p.get("y", 0.0)), float(p.get("ls", 0.0)), float(p.get("rs", 0.0)))
                for p in value.get("points", [])
            ]
            record["default"] = [{"x": p[0], "y": p[1], "l": p[2], "r": p[3]} for p in record["points"]]
        elif kind in POINT_LIST_KINDS:
            if not isinstance(value, dict):
                value = parameter.get("default", {})
            if (kind == "splines") and value.get("point_groups"):
                findings.add(model.name, f"parameter '{parameter['name']}': point_groups (linked spline points) are not written")
            record["default"] = point_list_value(kind, value)
        records.append(record)
    return records


def input_records(model, findings):
    records = []
    for item in model.inputs:
        value_type = item.get("type")
        if value_type not in VALUE_TYPES:
            findings.add(model.name, f"input '{item['name']}' has type '{value_type}', which erhe lacks")
        texts = [f"{key} {item[key]!r}" for key in ("label", "shortdesc") if item.get(key)]
        if texts:
            findings.add(model.name, f"input '{item['name']}': {', '.join(texts)} not written")
        default = multiline(item.get("default", ""))
        vector = {"rgb": "vec3", "rgba": "vec4"}.get(value_type)
        if vector and re.fullmatch(r"\s*[-+]?[0-9.]+\s*", default):
            findings.add(model.name, f"input '{item['name']}': scalar default {default!r} of an {value_type} input written as {vector}({default.strip()})")
            default = f"{vector}({default.strip()})"
        records.append({"name": item["name"], "type": value_type, "function": bool(item.get("function", False)),
                        "default": default})
    return records


def output_records(model, findings):
    records = []
    for item in model.outputs:
        value_type = item.get("type")
        if value_type not in VALUE_TYPES:
            findings.add(model.name, f"output of type '{value_type}', which erhe lacks")
        records.append({"type": value_type, "expression": multiline(item.get(value_type, "")),
                        "shortdesc": item.get("shortdesc", "")})
    return records


# --- C++ emission -----------------------------------------------------------------

def cpp_string(text, findings=None, node=None, where=None):
    """One C++ literal of text: escapes, and non-ASCII bytes as \\x escapes (AGENTS.md "Text Encoding")."""
    out = ""
    hex_pending = False
    for c in text:
        if ord(c) > 127:
            if findings is not None:
                findings.add(node, f"{where}: non-ASCII character {c!r} written as UTF-8 escapes")
            for byte in c.encode("utf-8"):
                out += f"\\x{byte:02X}"
            hex_pending = True
            continue
        if hex_pending and (c in "0123456789abcdefABCDEF"):
            out += '" "'
        hex_pending = False
        if c == "\\":
            out += "\\\\"
        elif c == '"':
            out += '\\"'
        elif c == "\t":
            out += "\\t"
        elif c == "\n":
            out += "\\n"
        elif c == "\r":
            continue
        else:
            out += c
    return '"' + out + '"'


def cpp_multiline(text, indent, findings, node, where):
    """Line-per-literal concatenation of a GLSL text, byte-exact (no newline added at the end)."""
    lines = text.split("\n")
    parts = []
    for i, line in enumerate(lines):
        piece = line + ("\n" if i < len(lines) - 1 else "")
        if piece:
            parts.append(indent + cpp_string(piece, findings, node, where))
    return "\n".join(parts) if parts else indent + '""'


def cpp_float(value):
    text = repr(float(value))
    if "e" in text or "E" in text:
        mantissa, exponent = text.lower().split("e")
        if "." not in mantissa:
            mantissa += ".0"
        return f"{mantissa}e{exponent}f"
    return text + "f"


def emit_descriptor(model, findings, erhe_globals):
    if model.template is not None:
        model = model.template  # a generic node's descriptor is its template (doc/erhe/texgen.md "Ports that grow")
    name = model.name
    erhe_name = model.erhe_name
    inputs = input_records(model, findings)
    outputs = output_records(model, findings)
    parameters = parameter_records(model, findings)
    chunks = read_chunks()
    for include in model.includes:
        if include not in chunks:
            findings.add(name, f"include '{include}' has no chunk in texture_node_includes.cpp")
    for where, text in (("global", model.global_text), ("code", model.code), ("instance", model.instance)):
        scan_glsl(findings, name, where, text)
    for parameter in parameters:
        for label, code in parameter.get("values", []):
            scan_glsl(findings, name, f"enum '{parameter['name']}' value '{label}'", code)
    for output in outputs:
        scan_glsl(findings, name, "output", output["expression"])
    scan_collisions(findings, name, model.global_text, model.includes, erhe_globals)

    out = []
    attribution = model.attribution_override or f"{name}.mmg"
    out.append(f"// {model.label()} - ported from Material Maker {attribution} (MIT).")
    out.append(f"auto build_{erhe_name}() -> Node_descriptor")
    out.append("{")
    out.append("    Node_descriptor d{};")
    out.append(f"    d.name     = {cpp_string(erhe_name)};")
    out.append(f"    d.label    = {cpp_string(model.label(), findings, name, 'label')};")
    out.append(f"    d.category = {cpp_string(model.category())};")
    if model.includes:
        references = ", ".join(f"&mm_include_{include}()" for include in model.includes)
        out.append(f"    d.includes = {{{references}}};")
    for record in inputs:
        value_type = VALUE_TYPES.get(record["type"], f"/* {record['type']} */ rgba")
        default_text = record["default"]
        if (record["type"] == "rgb") and re.fullmatch(r"vec4\(\s*[-+0-9.eE]+\s*\)", default_text.strip()):
            # A vec4 default of an rgb input does not compile in the vec3 position of the node's code.
            default_text = "vec3" + default_text.strip()[4:]
            findings.add(name, f"input '{record['name']}': rgb default {record['default']} written as {default_text}")
        elif (record["type"] == "rgba") and re.fullmatch(r"vec3\(\s*[-+0-9.eE]+\s*\)", default_text.strip()):
            # A vec3 default of an rgba input does not compile in the vec4 position of the node's code.
            default_text = "vec4" + default_text.strip()[4:]
            findings.add(name, f"input '{record['name']}': rgba default {record['default']} written as {default_text}")
        default = cpp_string(default_text, findings, name, f"input '{record['name']}'")
        function = ", true" if record["function"] else ""
        out.append(f"    add_input(d, {cpp_string(record['name'])}, Value_type::{value_type}, {default}{function});")
    for record in parameters:
        label = cpp_string(record["label"], findings, name, f"parameter '{record['name']}' label")
        kind = record["kind"]
        pname = cpp_string(record["name"])
        if kind is None:
            out.append(f"    // Not written: parameter {record['name']} of type {record['mm_type']}.")
        elif kind == "float":
            out.append(f"    add_float(d, {pname}, {label}, {cpp_float(record['default'])}, {cpp_float(record['min'])}, "
                       f"{cpp_float(record['max'])}, {cpp_float(record['step'])});")
        elif kind == "color":
            r, g, b, a = (cpp_float(v) for v in record["default"])
            out.append(f"    add_color(d, {pname}, {label}, {r}, {g}, {b}, {a});")
        elif kind == "enum":
            out.append("    add_enum(")
            out.append(f"        d, {pname}, {label},")
            out.append("        {")
            values = record["values"]
            for i, (value_label, code) in enumerate(values):
                comma = "," if i < len(values) - 1 else ""
                where = f"enum '{record['name']}' value '{value_label}'"
                out.append(f"            Enum_value{{{cpp_string(value_label, findings, name, where)}, "
                           f"{cpp_string(code, findings, name, where)}}}{comma}")
            out.append("        },")
            out.append(f"        {record['default']}")
            out.append("    );")
        elif kind == "bool":
            out.append(f"    add_bool(d, {pname}, {label}, {'true' if record['default'] else 'false'});")
        elif kind == "size":
            out.append(f"    add_size(d, {pname}, {label}, {record['min']}, {record['max']}, {record['default']});")
        elif kind == "gradient":
            interpolation = ["constant", "linear", "smoothstep", "cubic"][record["interpolation"]]
            out.append("    add_gradient(")
            out.append(f"        d, {pname}, {label},")
            out.append("        {")
            for i, (position, color) in enumerate(record["stops"]):
                comma = "," if i < len(record["stops"]) - 1 else ""
                colors = ", ".join(cpp_float(c) for c in color)
                out.append(f"            Gradient_stop{{.position = {cpp_float(position)}, .color = {{{colors}}}}}{comma}")
            out.append("        },")
            out.append(f"        Gradient_interpolation::{interpolation}")
            out.append("    );")
        elif kind == "curve":
            out.append("    add_curve(")
            out.append(f"        d, {pname}, {label},")
            out.append("        {")
            for i, (x, y, ls, rs) in enumerate(record["points"]):
                comma = "," if i < len(record["points"]) - 1 else ""
                out.append(f"            Curve_point{{.x = {cpp_float(x)}, .y = {cpp_float(y)}, "
                           f".left_slope = {cpp_float(ls)}, .right_slope = {cpp_float(rs)}}}{comma}")
            out.append("        }")
            out.append("    );")
        elif kind in POINT_LIST_KINDS:
            default = record["default"]
            if kind == "lattice":
                helper = "add_lattice"
                head = f"        d, {pname}, {label}, {default['size'][0]}, {default['size'][1]},"
                items = [f"Point_2d{{.x = {cpp_float(p['x'])}, .y = {cpp_float(p['y'])}}}" for p in default["points"]]
            elif kind == "splines":
                helper = "add_splines"
                head = f"        d, {pname}, {label},"
                items = [f"Spline_point{{.x = {cpp_float(p['x'])}, .y = {cpp_float(p['y'])}, "
                         f".width = {cpp_float(p['width'])}, .offset = {cpp_float(p['offset'])}}}" for p in default]
            else:
                helper = "add_polygon" if kind == "polygon" else "add_polyline"
                head = f"        d, {pname}, {label},"
                items = [f"Point_2d{{.x = {cpp_float(p['x'])}, .y = {cpp_float(p['y'])}}}" for p in default]
            out.append(f"    {helper}(")
            out.append(head)
            if not items:
                out.append("        {}")
            else:
                out.append("        {")
                for i, item in enumerate(items):
                    out.append(f"            {item}{',' if i < len(items) - 1 else ''}")
                out.append("        }")
            out.append("    );")
    for field, text in (("global", model.global_text), ("instance", model.instance), ("code", model.code)):
        if text.strip():
            out.append(f"    d.{field} =")
            out.append(cpp_multiline(text, "        ", findings, name, field) + ";")
    for record in outputs:
        value_type = VALUE_TYPES.get(record["type"], f"/* {record['type']} */ rgba")
        expression = cpp_string(record["expression"], findings, name, "output")
        comment = f" // {record['shortdesc']}" if record["shortdesc"] else ""
        out.append(f"    add_output(d, Value_type::{value_type}, {expression});{comment}")
    out.append("    return d;")
    out.append("}")
    register = f"registry.add(build_{erhe_name}(), Palette_visibility::visible, \"<stem>\");"
    row = f"| `{erhe_name}` | {model.category()} | `{name}.mmg` | Full. |"
    return "\n".join(out), register, row


INCLUDES_HPP_TEXT = """#pragma once

#include "erhe_texgen/node_descriptor.hpp"

#include <vector>

// Generated by scripts/mmg_convert.py --includes (doc/editor/texture_graph.md "Porting a Material Maker node").

namespace editor {{

{declarations}

// Every chunk above, for the collision check of check_texture_node_descriptors().
[[nodiscard]] auto all_mm_include_chunks() -> const std::vector<const erhe::texgen::Global_chunk*>&;

}} // namespace editor
"""


def emit_includes(material_maker, names, findings):
    existing = read_chunks()
    chunks = dict(existing)
    for name in names:
        if not material_maker.has(name):
            raise RuntimeError(f"include '{name}': no {name}.mmg")
        text = material_maker.global_text(name)
        if not text.strip():
            findings.add(name, "include whose node has an empty global")
        if (name in existing) and (existing[name] != text):
            findings.add(name, "the committed chunk differs from the .mmg global; the .mmg text is written")
        chunks[name] = text
        scan_glsl(findings, f"include {name}", "global", text)
    ordered = sorted(chunks)
    declarations = "\n".join(f"[[nodiscard]] auto mm_include_{name}() -> const erhe::texgen::Global_chunk&;" for name in ordered)
    header = INCLUDES_HPP_TEXT.format(declarations=declarations)
    body = []
    body.append('#include "texture_graph/nodes/texture_node_includes.hpp"')
    body.append("")
    body.append("// Generated by scripts/mmg_convert.py --includes (doc/editor/texture_graph.md \"Porting a Material Maker node\").")
    body.append("// Each chunk is the global of the named Material Maker node, verbatim:")
    body.append("// https://github.com/RodZill4/material-maker - MIT license,")
    body.append("// Copyright (c) 2018-2024 Rodolphe Suescun and contributors.")
    body.append("")
    body.append("namespace editor {")
    for name in ordered:
        body.append("")
        body.append(f"// {name}.mmg")
        body.append(f"auto mm_include_{name}() -> const erhe::texgen::Global_chunk&")
        body.append("{")
        body.append("    static const erhe::texgen::Global_chunk chunk{")
        body.append(f"        .name = {cpp_string(name)},")
        body.append("        .code =")
        body.append(cpp_multiline(chunks[name], "            ", findings, f"include {name}", "global"))
        body.append("    };")
        body.append("    return chunk;")
        body.append("}")
    body.append("")
    body.append("auto all_mm_include_chunks() -> const std::vector<const erhe::texgen::Global_chunk*>&")
    body.append("{")
    body.append("    static const std::vector<const erhe::texgen::Global_chunk*> chunks{")
    for i, name in enumerate(ordered):
        comma = "," if i < len(ordered) - 1 else ""
        body.append(f"        &mm_include_{name}(){comma}")
    body.append("    };")
    body.append("    return chunks;")
    body.append("}")
    body.append("")
    body.append("} // namespace editor")
    return header, "\n".join(body) + "\n", ordered


# --- --check ----------------------------------------------------------------------

def close(a, b):
    if isinstance(a, (int, float)) and isinstance(b, (int, float)):
        return abs(float(a) - float(b)) <= 1.0e-5 * max(1.0, abs(float(a)))
    if isinstance(a, list) and isinstance(b, list):
        return (len(a) == len(b)) and all(close(x, y) for x, y in zip(a, b))
    if isinstance(a, dict) and isinstance(b, dict):
        return (a.keys() == b.keys()) and all(close(a[k], b[k]) for k in a)
    return a == b


def check_node(model, erhe_type, findings):
    differences = []

    def differ(what, mmg, erhe):
        differences.append(f"{what}: mmg={json.dumps(mmg)} erhe={json.dumps(erhe)}")

    if model.label() != erhe_type["label"]:
        differ("label", model.label(), erhe_type["label"])
    if model.category() != erhe_type["category"]:
        differ("category", model.category(), erhe_type["category"])
    inputs = input_records(model, findings)
    erhe_inputs = erhe_type["inputs"]
    for i in range(max(len(inputs), len(erhe_inputs))):
        mine = inputs[i] if i < len(inputs) else None
        theirs = erhe_inputs[i] if i < len(erhe_inputs) else None
        if mine is None or theirs is None:
            differ(f"input {i}", mine and {k: mine[k] for k in ("name", "type", "function")}, theirs)
            continue
        for key in ("name", "type", "function"):
            if mine[key] != theirs[key]:
                differ(f"input {i} {key}", mine[key], theirs[key])
    outputs = output_records(model, findings)
    erhe_outputs = erhe_type["outputs"]
    for i in range(max(len(outputs), len(erhe_outputs))):
        mine = outputs[i]["type"] if i < len(outputs) else None
        theirs = erhe_outputs[i]["type"] if i < len(erhe_outputs) else None
        if mine != theirs:
            differ(f"output {i} type", mine, theirs)
    parameters = parameter_records(model, findings)
    erhe_parameters = {p["name"]: p for p in erhe_type["parameters"]}
    mine_names = [p["name"] for p in parameters]
    for record in parameters:
        theirs = erhe_parameters.get(record["name"])
        if theirs is None:
            differ(f"parameter {record['name']}", "present", "missing")
            continue
        for key in ("kind", "label", "default", "min", "max", "step", "enum_labels"):
            if (key in record) or (key in theirs):
                if not close(record.get(key), theirs.get(key)):
                    differ(f"parameter {record['name']} {key}", record.get(key), theirs.get(key))
    for name in erhe_parameters:
        if name not in mine_names:
            differ(f"parameter {name}", "missing", "present")
    order_mine = [n for n in mine_names if n in erhe_parameters]
    order_erhe = [p["name"] for p in erhe_type["parameters"] if p["name"] in mine_names]
    if order_mine != order_erhe:
        differ("parameter order", order_mine, order_erhe)
    return differences


def run_check(material_maker, names, editor_path, findings):
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    from prepared_asset_verify import Editor  # noqa: E402
    editor = Editor(editor_path)
    try:
        types = {t["type"]: t for t in editor.call("texture_graph_list_node_types")["types"]}
    finally:
        editor.stop()
    total = 0
    for name in names:
        erhe_name = erhe_name_of(name)
        if erhe_name not in types:
            print(f"check {name}: erhe has no node type {erhe_name}")
            total += 1
            continue
        model = Node_model(material_maker, name, findings)
        if erhe_name != name:
            print(f"check {name}: against erhe node {erhe_name}")
        differences = check_node(model, types[erhe_name], findings)
        for line in differences:
            print(f"check {name}: {line}")
        print(f"check {name}: {len(differences)} difference(s)")
        total += len(differences)
    return total


# --- --diff: committed descriptors against the generator --------------------------

def committed_function(name):
    """(path, text of build_<name>() from its `auto` line to its closing brace), or (None, None)."""
    pattern = re.compile(r"^auto build_" + re.escape(name) + r"\(\) -> Node_descriptor\n\{\n.*?^\}\n", re.M | re.S)
    for file_name in sorted(os.listdir(DESCRIPTORS_DIR)):
        path = os.path.join(DESCRIPTORS_DIR, file_name)
        with open(path, encoding="ascii", errors="replace") as file:
            match = pattern.search(file.read())
        if match:
            return path, match.group(0)
    return None, None


def stem_node_names(stem):
    path = os.path.join(DESCRIPTORS_DIR, f"texture_nodes_{stem}.cpp")
    if not os.path.isfile(path):
        raise RuntimeError(f"no stem file {path}")
    with open(path, encoding="ascii", errors="replace") as file:
        return re.findall(r"registry\.add\(build_(\w+)\(\)", file.read())


def normalized_lines(text):
    return [line.rstrip() for line in text.strip("\n").split("\n")]


def stem_mmg_names(material_maker, stem):
    """The stem's erhe nodes as .mmg names: a node a newer .mmg replaces is diffed against that .mmg."""
    return [(REPLACED_BY[n] if (n in REPLACED_BY) and material_maker.has(REPLACED_BY[n]) else n) for n in stem_node_names(stem)]


def run_diff(material_maker, names, erhe_globals):
    """Prints a unified diff per node; the generated text is the left side, the committed text the right."""
    identical, differ = [], []
    for name in names:
        if not material_maker.has(name):
            print(f"== {name}: no {name}.mmg, skipped")
            continue
        erhe_name = erhe_name_of(name)
        path, committed = committed_function(erhe_name)
        if committed is None:
            print(f"== {name}: no committed build_{erhe_name}() in {DESCRIPTORS_DIR}")
            differ.append(name)
            continue
        model = Node_model(material_maker, name, Findings())
        function, _, _ = emit_descriptor(model, Findings(), erhe_globals)
        generated = normalized_lines("\n".join(l for l in function.split("\n") if not l.startswith("// ")))
        diff = list(difflib.unified_diff(generated, normalized_lines(committed), "generated", os.path.basename(path), lineterm="", n=2))
        if not diff:
            print(f"== {name}: identical")
            identical.append(name)
        else:
            print(f"== {name}: differs")
            print("\n".join(diff))
            differ.append(name)
    print(f"diff: {len(identical)} identical, {len(differ)} differ: {', '.join(differ)}")


# --- --group: compounds as library groups ("Library groups") -------------------------------

LIBRARY_DIR = os.path.join(REPO_ROOT, "res", "editor", "texture_graph", "library")

# Node types without a descriptor that the texture graph factory creates (doc/editor/texture_graph.md).
BESPOKE_TYPES = ("output", "material_output", "buffer", "image", "group", "group_input", "group_output",
                 "iterate_begin", "iterate_end")


class Inserted_output:
    """An old output that erhe has as a chain: the newer node's slot, then an inserted node of erhe_type
    (its input and output slots), whose output stands for the old output. values: the inserted node's parameter -> value."""

    def __init__(self, slot, erhe_type, input_slot=0, output_slot=0, values=None):
        self.slot        = slot
        self.erhe_type   = erhe_type
        self.input_slot  = input_slot
        self.output_slot = output_slot
        self.values      = values or {}


class Inner_map:
    """An older .mmg version erhe has only as its newer version: the erhe type, port and parameter renames.
    outputs: None keeps every output port; a dict lists the ports the newer node has, a link from another fails.
    A dict value is a slot, or an Inserted_output: the slot feeds an inserted node whose output is the old port.
    parameters: old name -> erhe name, None (dropped) or a list of erhe names (the value feeds each)."""

    def __init__(self, erhe_type, inputs=None, outputs=None, parameters=None, values=None, added=None, fidelity="exact", reason="", float_values=None,
                 graph="texture", defaults=None):
        self.erhe_type  = erhe_type
        self.graph      = graph          # "texture" or "geometry" (an erhe::sdf descriptor, D17)
        self.defaults   = defaults or {} # the .mmg default of a parameter, for a node that does not store it (geometry rows)
        self.inputs     = inputs or {}
        self.outputs    = outputs
        self.parameters = parameters or {}
        self.values     = values or {}   # old parameter -> {old value: erhe enum index}
        self.float_values = float_values or {}   # old parameter -> {old value: erhe float value}
        self.added      = added or {}    # newer node's parameter -> value that reproduces the old node (D8)
        self.fidelity   = fidelity       # "exact" (same GLSL text after the map) or "approximate" (reason says how it differs)
        self.reason     = reason
        assert (fidelity in ("exact", "approximate")) and ((fidelity == "exact") == (reason == "")), erhe_type
        assert graph in ("texture", "geometry"), erhe_type

    def targets(self, key):
        """The erhe parameters an old parameter feeds: a rename, None (dropped) or a list of names (one to many)."""
        target = self.parameters.get(key, key)
        return list(target) if isinstance(target, (list, tuple)) else [target]

    def output_slot(self, port):
        if self.outputs is None:
            return port
        return self.outputs.get(port)


# Inner node types of compounds whose erhe node is a newer version with other ports or parameters.
# blend.mmg: s1 (layer), s2 (base), a; blend2.mmg at arity 1: b (base), l1 (layer), a1.
INNER_TYPES = {
    "blend": Inner_map("blend", inputs={0: 1, 1: 0, 2: 2}, parameters={"blend_type": "blend_type1", "amount": "amount1"}),
    # voronoi.mmg: f nodes, f borders, rgb random color, rgba fill; voronoi2.mmg: nodes, borders, the same fill as type fill.
    "voronoi": Inner_map("voronoi", outputs={0: 0, 1: 1, 2: Inserted_output(2, "fill_to_random_color3"), 3: 2}, fidelity="approximate",
                         reason="the old random color output is fill_to_random_color3 of the fill output, another hash"),
    # transform.mmg: bool repeat; transform2.mmg: enum mode Clamp, Repeat, Extend. The code is the same (fract or clamp).
    "transform": Inner_map("transform", parameters={"repeat": "mode"}, values={"repeat": {False: 0, True: 1}}),
    # bricks.mmg outputs: x, random color, y, z, brick uv, corner uv, direction. bricks3.mmg: x, brick fill, corner fill.
    # bricks3 inserts Flemish Bond (rb3) at pattern index 2, and scales mortar, bevel and round by 1/rows.
    # y, z are the brick center, which fill_to_position2 wraps into [0, 1); oldbrick_uv is fill_to_uv_square.
    "bricks": Inner_map("bricks", outputs={0: 0, 1: Inserted_output(1, "fill_to_random_color3"),
                                           2: Inserted_output(1, "fill_to_position2", values={"axis": 0}),
                                           3: Inserted_output(1, "fill_to_position2", values={"axis": 1}),
                                           4: Inserted_output(1, "fill_to_uv2", values={"mode": 1})},
                        values={"pattern": {0: 0, 1: 1, 2: 3, 3: 4, 4: 5}}, fidelity="approximate",
                        reason="mortar, bevel and round scale by 1/rows, not the brick's smaller side; the random color and the brick uv's random value are other hashes; the y and z of a brick across the edge wrap; the corner uv and direction outputs are not reached"),
    # normal_map.mmg: param0 size, param1 strength, param2 format, param4 buffer; normal_map2.mmg (the library group
    # normal_map): param2 is the algorithm, whose Sobel (0) is the old Default format.
    "normal_map": Inner_map("normal_map", parameters={"param0": "size", "param1": "strength", "param2": None, "param4": "buffer"},
                           added={"param2": 0}, fidelity="approximate",
                           reason="the OpenGL and DirectX formats are not reproduced (Sobel is the old Default), and the buffer stores 32-bit floats"),
    # fbm4.mmg adds lacunarity (2 reproduces the old size *= 2.0) and inserts Cellular 7, 8 before Voronoise and Gabor.
    "fbm3": Inner_map("fbm", added={"lacunarity": 2}, values={"noise": {i: (11 if i == 9 else i) for i in range(10)}}),
    "fbm2": Inner_map("fbm", added={"lacunarity": 2}, values={"noise": {i: (11 if i == 9 else i) for i in range(10)}},
                      fidelity="approximate", reason="every octave uses the same seed (fbm4 adds the octave index), and simplex gradients ignore the seed"),
    # fbm.mmg: Value, Perlin, Cellular - Cellular 6; no offset input or parameter.
    "fbm": Inner_map("fbm", added={"lacunarity": 2, "offset": 0}, values={"noise": {0: 0, 1: 1, 2: 3, 3: 4, 4: 5, 5: 6, 6: 7, 7: 8}},
                     fidelity="approximate", reason="other noise functions (fbm4 passes the random values through the offset sine) and the same seed for every octave"),
    # The compounds' new "32 Bits" parameter: off is the old buffer (16 bits, filter and mipmap on).
    "multi_warp": Inner_map("multi_warp2", added={"param4": 0}),
    "slope_blur": Inner_map("slope_blur2", added={"param2": 0}),
    # clouds_noise2.mmg: the same graph with fbm4 for fbm2 and one fbm offset 0.01 where clouds_noise has 0.
    "clouds_noise": Inner_map("clouds_noise2", fidelity="approximate",
                              reason="its inner fbm2 nodes are fbm4 (per-octave seeds), and one inner fbm offset is 0.01 instead of 0"),
    # custom_uv.mmg clamps the tile UV: custom_uv2 mode Clamp (0) is the same code.
    "custom_uv": Inner_map("custom_uv2", added={"mode": 0}),
    # scratches.mmg: border = 10.0*min(...) and returns v; scratches2.mmg: border = min(...) and returns v * 2.0.
    "scratches": Inner_map("scratches", fidelity="approximate", reason="the old output is 5 times the new one"),
    # fill.mmg: param0 size, param1 iterations; fill2.mmg iterates 50 times on an unfiltered buffer, outputs a fill.
    "fill": Inner_map("fill2", parameters={"param0": "size", "param1": None}, added={"remove_edges": 0, "adjust": 0}, fidelity="approximate",
                      reason="fill2 iterates up to 50 times on an unfiltered buffer where fill iterated param1 times on a filtered one"),
    # The old fill_to_* nodes take the fill as rgba; the newer ones are the same GLSL with a fill input.
    "fill_to_position": Inner_map("fill_to_position2"),
    "fill_to_uv": Inner_map("fill_to_uv2"),
    "fill_to_random_grey": Inner_map("fill_to_random_grey2"),
    "fill_to_gradient": Inner_map("fill_to_gradient2"),
    "fill_to_size": Inner_map("fill_to_size2"),
    "fill_to_color": Inner_map("fill_to_color2"),
    "fill_to_random_color": Inner_map("fill_to_random_color3", fidelity="approximate",
                                      reason="the color hashes the seed and the bounding box with rand3(vec2), the new node with rand3_4d"),
    "fill_to_random_color2": Inner_map("fill_to_random_color3", fidelity="approximate",
                                       reason="the color hashes the seed and the bounding box with rand3(vec2), the new node with rand3_4d"),
    # sdversica.mmg is sdvesica.mmg with only its "name" changed.
    "sdversica": Inner_map("sdvesica"),
    # erhe's curve is the tone curve; curve.mmg is ported verbatim as bezier_curve.
    "curve": Inner_map("bezier_curve"),
    # sdboolean.mmg: in1, in2, op; sdboolean_v.mmg: b, s1, op1 and "$op1 $s1($uv), b)" - the old in1 is s1 (slot 1), in2 is b (slot 0).
    "sdboolean": Inner_map("sdboolean_v", inputs={0: 1, 1: 0}, parameters={"op": "op1"}),
    # sdsmoothboolean.mmg: sdSmooth$op(in1, in2, k); sdsmoothboolean_v.mmg: sdSmooth$op1(s1, b, k1), the same functions.
    "sdsmoothboolean": Inner_map("sdsmoothboolean_v", inputs={0: 1, 1: 0}, parameters={"op": "op1", "k": "k1"}),
    # sdline.mmg has a profile curve parameter (default constant 1); sdline2.mmg has a profile input (default 1.0).
    "sdline": Inner_map("sdline2", parameters={"profile": None}, fidelity="approximate",
                        reason="the profile curve is dropped (a constant 1, the old default, is reproduced), and sdline2 samples its profile input at (t, 0.5)"),
    # directional_blur2.mmg adds the "32 Bits" parameter (param4) and clamps sigma to 1e-5 (the old node divides by zero at 0).
    "directional_blur": Inner_map("directional_blur2", added={"param4": 0}, fidelity="approximate",
                                  reason="sigma is clamped to 1e-5, where the old node divides by zero at 0"),
    # emboss2.mmg is emboss.mmg with the "32 Bits" parameter.
    "emboss": Inner_map("emboss2", added={"param4": 0}),
    # warp_dilation3.mmg adds param1 ("32 Bits") to warp_dilation2.mmg's parameters, with the same graph.
    "warp_dilation2": Inner_map("warp_dilation3", added={"param1": 0}),
    # warp_dilation.mmg: enum mode "-dy,dx", "dy, -dx", "dx,dy" (cw, ccw contour, slope); warp_dilation2.mmg: the float angle
    # cos(a)*(dx,dy)+sin(a)*(-dy,dx), so 90, -90 and 0. The old slope uses an epsilon of 0.0001, the new one the step 1/s.
    "warp_dilation": Inner_map("warp_dilation3", parameters={"mode": "angle"}, float_values={"mode": {0: 90, 1: -90, 2: 0}}, added={"param1": 0},
                               fidelity="approximate",
                               reason="the slope is sampled one step (1/s) apart where the old node used 0.0001, and the path stops where the slope is zero"),
    # morphology3.mmg adds the f32 parameter ("32 Bits") to morphology2.mmg.
    "morphology2": Inner_map("morphology3", added={"f32": 0}),
    # weave.mmg: one width; weave2.mmg: width_x and width_y and the stitch length (1 is the old pattern).
    "weave": Inner_map("weave", parameters={"width": ["width_x", "width_y"]}, added={"stitch": 1}, fidelity="approximate",
                       reason="the sine weights 0.25 and 0.75 (0.5 and 0.5 in the old node), so the over and under levels differ"),
    # kaleidoscope.mmg returns the variation index unscaled, kaleidoscope2.mmg divides it by count.
    "kaleidoscope": Inner_map("kaleidoscope", fidelity="approximate", reason="the variation index is not divided by count"),
    # noise.mmg hashes floor(uv*size)/size, noise2.mmg floor(uv*size).
    "noise": Inner_map("noise", fidelity="approximate", reason="the cell hash input is floor(uv*size)/size, not floor(uv*size)"),
    # wavelet_noise2.mmg offset: 0 to 1, times 2*pi; wavelet_noise.mmg offset: -1 to 1, used as given.
    "wavelet_noise": Inner_map("wavelet_noise", fidelity="approximate", reason="the offset is used as radians, wavelet_noise2 scales it by 2*pi"),
    # japanese_glyphs2.mmg multiplies the bevel by rad.
    "japanese_glyphs": Inner_map("japanese_glyphs", fidelity="approximate", reason="the bevel is not multiplied by rad"),
    # roman_numerals3.mmg inserts number_map (slot 0) before bevel_map; its default 1.0 leaves the number as it was.
    "roman_numerals2": Inner_map("roman_numerals", inputs={0: 1}),
    # roman_numerals.mmg: numbers up to 40 drawn from the origin; roman_numerals3.mmg adds M, D, C, the align a,
    # and scales r, s and bevel by the glyph size. number_map is inserted before bevel_map as in roman_numerals2.
    "roman_numerals": Inner_map("roman_numerals", inputs={0: 1}, fidelity="approximate",
                                reason="other glyph shapes; radius, spacing and bevel scale with the glyph size, and the number is aligned by a"),
    # seven_segment2.mmg inserts number_map (slot 0) before bevel_map, the same GLSL otherwise.
    "seven_segment": Inner_map("seven_segment", inputs={0: 1}),
    # normal_blend.mmg: s1 (layer), s2 (base), a; normal_blend2.mmg at arity 1: b (base), l1 (layer), a1, the same normal_blend().
    "normal_blend": Inner_map("normal_blend2", inputs={0: 1, 1: 0, 2: 2}, parameters={"amount": "amount1"}),
    # bricks2.mmg is bricks3.mmg with rgba for fill outputs and the old pattern labels (the same indices).
    "bricks2": Inner_map("bricks"),
    # bricks_uneven2.mmg and bricks_uneven3.mmg are bricks_uneven2_2.mmg and bricks_uneven3_2.mmg with rgba for fill outputs.
    "bricks_uneven2": Inner_map("bricks_uneven2_2"),
    "bricks_uneven3": Inner_map("bricks_uneven3_2"),
    # bricks_uneven.mmg: oldbrick2 (no brick height scale), no tiling offset, outputs pattern, random color, x, y, brick uv, corner uv, direction.
    "bricks_uneven": Inner_map("bricks_uneven2_2", outputs={0: 0, 1: Inserted_output(1, "fill_to_random_color3")}, fidelity="approximate",
                               reason="mortar, bevel and round do not scale by the brick height, the pattern does not tile; the random color is fill_to_random_color3 of the brick fill; the x, y, brick uv, corner uv and direction outputs are not reached"),
    # beehive.mmg outputs: pattern, random color, uv map. beehive2.mmg: pattern, fill.
    "beehive": Inner_map("beehive", outputs={0: 0, 1: Inserted_output(1, "fill_to_random_color3")}, fidelity="approximate",
                         reason="the random color is fill_to_random_color3 of the fill output, another hash, and the uv map output is not reached"),
    # occlusion.mmg: gaussian blur (sigma 50) of a buffer at param0; occlusion2.mmg: fast_blur (radius param1, quality param3) and fract($uv).
    "occlusion": Inner_map("occlusion2", added={"param1": 20, "param3": 1}, fidelity="approximate",
                           reason="the blur is occlusion2's fast blur (radius 20) where the old node used a gaussian blur with sigma 50"),
}


# 3D SDF nodes onto the erhe::sdf descriptors of the geometry graph (doc/plans/material_maker_import.md D17,
# doc/plans/geometry_graph/sdf3d.md D4). erhe's defaults differ from the .mmg ones, so every row carries the
# .mmg defaults; --type-map --check --material-maker compares them with the .mmg files.
def _geometry(erhe_type, defaults, **kwargs):
    return Inner_map(erhe_type, graph="geometry", defaults=defaults, **kwargs)


# sdf3dc_sub(a, b) is b minus a and erhe's subtraction is a minus b: in1 is erhe's b (slot 1), in2 its a (slot 0).
# The ids follow (doc/erhe/sdf.md "Descriptors"), so the swap is exact.
_BOOLEAN_SWAP = {0: 1, 1: 0}
_HASH_REASON = "erhe's integer hash replaces rand3, so the random values differ"

GEOMETRY_TYPES = {
    "sdf3d_angle":         _geometry("sdf3d_angle",         {"axis": 0, "angle": 180}),
    "sdf3d_bend":          _geometry("sdf3d_bend",          {"r": 0}),
    "sdf3d_boolean":       _geometry("sdf3d_boolean",       {"op": 2}, inputs=_BOOLEAN_SWAP),
    # sdf3d_boolean_v at arity 1: b = op1(s1, b); sdf3dc_sub(s1, b) is b minus s1, erhe's a minus b with a = b.
    "sdf3d_boolean_v":     _geometry("sdf3d_boolean",       {"op1": 0}, parameters={"op1": "op"}),
    "sdf3d_box":           _geometry("sdf3d_box",           {"sx": 0.5, "sy": 0.5, "sz": 0.5, "r": 0.5}),
    "sdf3d_box_frame":     _geometry("sdf3d_box_frame",     {"sx": 0.3, "sy": 0.25, "sz": 0.25, "t": 0.4, "r": 0}),
    "sdf3d_capsule":       _geometry("sdf3d_capsule",       {"axis": 1, "l": 0.25, "r": 0.2}, parameters={"r": ["r0", "r1"], "profile": None},
                                     fidelity="approximate", reason="the profile curve is dropped; the end radii give a constant profile, so a non-constant profile is imported as a constant radius"),
    "sdf3d_capsule2":      _geometry("sdf3d_capsule",       {"axis": 1, "l": 0.25, "r": 0.2}, parameters={"r": ["r0", "r1"]},
                                     fidelity="approximate", reason="the profile input is not imported; the end radii reproduce a constant profile (its default 1.0)"),
    "sdf3d_circle_repeat": _geometry("sdf3d_circle_repeat", {"c": 4}, parameters={"variations": None}),
    "sdf3d_color":         _geometry("sdf3d_color",         {"c": 0}),
    # One sdf3d_color per port of the generic node; the importer reads c1, c2, ... (R9 numbers the values).
    "sdf3d_color_v":       _geometry("sdf3d_color",         {}),
    "sdf3d_cone":          _geometry("sdf3d_cone",          {"axis": 5, "a": 30}),
    "sdf3d_cone2":         _geometry("sdf3d_cone2",         {"r": 0.5, "h": 1}),
    "sdf3d_cut_sphere":    _geometry("sdf3d_cut_sphere",    {"r": 0.4, "h": 0.5}),
    "sdf3d_cylinder":      _geometry("sdf3d_cylinder",      {"axis": 2, "l": 0.5, "r": 0.2}),
    "sdf3d_ellipsoid":     _geometry("sdf3d_ellipsoid",     {"sx": 0.5, "sy": 0.5, "sz": 0.5}),
    "sdf3d_elongation":    _geometry("sdf3d_elongation",    {"x": 0, "y": 0, "z": 0}),
    # sdf3d_extrusion.mmg extrudes along y (uv.xz is the profile plane): the axis Y of sdf3d_extrusion2.mmg.
    "sdf3d_extrusion":     _geometry("sdf3d_extrusion",     {"d": 0.3}, added={"axis": 1}),
    "sdf3d_extrusion2":    _geometry("sdf3d_extrusion",     {"axis": 1, "d": 0.3}),
    "sdf3d_fbm":           _geometry("sdf3d_fbm",           {"mode": 1, "iterations": 5, "smoothness": 0.3, "scaling": 0},
                                     fidelity="approximate", reason=_HASH_REASON),
    # sdf3d_fbm2.mmg is sdf3d_fbm.mmg with the mode argument renamed.
    "sdf3d_fbm2":          _geometry("sdf3d_fbm",           {"mode": 1, "iterations": 5, "smoothness": 0.3, "scaling": 0},
                                     fidelity="approximate", reason=_HASH_REASON),
    "sdf3d_hex_prism":     _geometry("sdf3d_hex_prism",     {"r": 0.36, "h": 0.25}),
    "sdf3d_link":          _geometry("sdf3d_link",          {"le": 0.19, "R": 0.15, "r": 0.07}),
    "sdf3d_morph":         _geometry("sdf3d_morph",         {"amount": 0.5}),
    "sdf3d_octahedron":    _geometry("sdf3d_octahedron",    {"r": 0.5}),
    "sdf3d_plane":         _geometry("sdf3d_plane",         {"axis": 2}),
    "sdf3d_pyramid":       _geometry("sdf3d_pyramid",       {"axis": 2, "r": 0.5, "b": 0.5}),
    "sdf3d_repeat":        _geometry("sdf3d_repeat",        {"rx": 4, "ry": 4, "r": 0.5}, parameters={"variations": None},
                                     fidelity="approximate", reason=_HASH_REASON + ", and z passes through where Material Maker computes mod(z, 0)"),
    # sdf3d_revolution.mmg revolves uv.xy about z: the axis Z of sdf3d_revolution2.mmg.
    "sdf3d_revolution":    _geometry("sdf3d_revolution",    {"d": 0.25}, added={"axis": 2}),
    "sdf3d_revolution2":   _geometry("sdf3d_revolution",    {"axis": 2, "d": 0.25}),
    "sdf3d_rotate":        _geometry("sdf3d_rotate",        {"ax": 0, "ay": 0, "az": 0}),
    "sdf3d_rounded":       _geometry("sdf3d_rounded",       {"r": 0}),
    "sdf3d_scale":         _geometry("sdf3d_scale",         {"s": 1}),
    "sdf3d_scale_xyz":     _geometry("sdf3d_scale_xyz",     {"s": 1, "sx": 1, "sy": 1, "sz": 1}),
    "sdf3d_smoothboolean": _geometry("sdf3d_smoothboolean", {"op": 2, "k": 0}, inputs=_BOOLEAN_SWAP),
    "sdf3d_smoothboolean_v": _geometry("sdf3d_smoothboolean", {"op1": 0, "k1": 0}, parameters={"op1": "op", "k1": "k"}),
    "sdf3d_solid_angle":   _geometry("sdf3d_solid_angle",   {"a": 90, "r": 0.4}),
    "sdf3d_sphere":        _geometry("sdf3d_sphere",        {"r": 0.5}),
    "sdf3d_torus":         _geometry("sdf3d_torus",         {"axis": 2, "R": 0.5, "r": 0.1}),
    "sdf3d_translate":     _geometry("sdf3d_translate",     {"x": 0, "y": 0, "z": 0}),
    "twist":               _geometry("twist",               {"axis": 2, "angle": 0}),
}


# --- Type map (D2) ----------------------------------------------------------------

TYPE_MAP_PATH = os.path.join(REPO_ROOT, "src", "editor", "texture_graph", "material_maker_type_map.cpp")


def ported_types():
    """[(erhe type, source .mmg)] sorted: the erhe node types ported from a .mmg of another name. The importer
    leaves a Material Maker node of such a name out unless a type map row maps it (Group_converter.erhe_type_of())."""
    ported = {name: mmg for name, mmg in Erhe_types(LIBRARY_DIR).source_mmg.items() if name != mmg}
    for mmg, erhe in REPLACEMENTS.items():
        ported.setdefault(erhe, mmg)
    return sorted(ported.items())


def type_map_rows():
    """[(mm_type, Inner_map)] sorted by mm_type: a newer .mmg is an identity row onto the erhe node it replaces."""
    rows = {mmg: Inner_map(erhe) for mmg, erhe in REPLACEMENTS.items()}
    rows.update(INNER_TYPES)
    assert not (set(rows) & set(GEOMETRY_TYPES)), sorted(set(rows) & set(GEOMETRY_TYPES))
    rows.update(GEOMETRY_TYPES)
    return sorted(rows.items())


def cpp_number(value):
    return repr(float(value))


def emit_type_map():
    arrays = []
    row_lines = []

    def array(name, element, items):
        arrays.append(f"constexpr {element} {name}[] = {{\n" + "".join(f"    {item},\n" for item in items) + "};")
        return name

    for mm_type, inner in type_map_rows():
        prefix = f"k_{mm_type}"
        fields = [f'.mm_type = "{mm_type}"', f'.erhe_type = "{inner.erhe_type}"', f".graph = Material_maker_graph::{inner.graph}"]
        if inner.inputs:
            fields.append(".inputs = " + array(prefix + "_inputs", "Material_maker_input_map", [f"{{ .from = {a}, .to = {b} }}" for a, b in sorted(inner.inputs.items())]))
        if inner.outputs is not None:
            fields.append(".output_policy = Material_maker_output_policy::listed")
            items = []
            for port, target in sorted(inner.outputs.items()):
                if isinstance(target, Inserted_output):
                    values = ""
                    if target.values:
                        values_array = array(f"{prefix}_output_{port}_values", "Material_maker_added_value",
                                             [f'{{ .parameter = "{k}", .value = {cpp_number(v)} }}' for k, v in sorted(target.values.items())])
                        values = f", .inserted_values = {values_array}"
                    items.append(f'{{ .from = {port}, .slot = {target.slot}, .inserted_type = "{target.erhe_type}", .inserted_input = {target.input_slot}, .inserted_output = {target.output_slot}{values} }}')
                else:
                    items.append(f"{{ .from = {port}, .slot = {target} }}")
            if items:
                fields.append(".outputs = " + array(prefix + "_outputs", "Material_maker_output_map", items))
        if inner.parameters:
            items = [f'{{ .from = "{a}", .to = "{b or ""}" }}' for a, bs in sorted(inner.parameters.items()) for b in (list(bs) if isinstance(bs, (list, tuple)) else [bs])]
            fields.append(".parameters = " + array(prefix + "_parameters", "Material_maker_parameter_rename", items))
        if inner.values:
            maps = []
            for parameter, mapping in sorted(inner.values.items()):
                entries = [f"{{ .from = {cpp_number(old)}, .index = {index} }}" for old, index in sorted(mapping.items())]
                maps.append(array(f"{prefix}_{parameter}_values", "Material_maker_value_entry", entries))
            items = [f'{{ .parameter = "{parameter}", .entries = {name} }}' for (parameter, _), name in zip(sorted(inner.values.items()), maps)]
            fields.append(".values = " + array(prefix + "_values", "Material_maker_value_map", items))
        if inner.float_values:
            maps = []
            for parameter, mapping in sorted(inner.float_values.items()):
                entries = [f"{{ .from = {cpp_number(old)}, .value = {cpp_number(value)} }}" for old, value in sorted(mapping.items())]
                maps.append(array(f"{prefix}_{parameter}_float_values", "Material_maker_float_entry", entries))
            items = [f'{{ .parameter = "{parameter}", .entries = {name} }}' for (parameter, _), name in zip(sorted(inner.float_values.items()), maps)]
            fields.append(".float_values = " + array(prefix + "_float_values", "Material_maker_float_map", items))
        if inner.added:
            items = [f'{{ .parameter = "{a}", .value = {cpp_number(v)} }}' for a, v in sorted(inner.added.items())]
            fields.append(".added = " + array(prefix + "_added", "Material_maker_added_value", items))
        if inner.defaults:
            items = [f'{{ .parameter = "{a}", .value = {cpp_number(v)} }}' for a, v in sorted(inner.defaults.items())]
            fields.append(".defaults = " + array(prefix + "_defaults", "Material_maker_added_value", items))
        fields.append(f".fidelity = Material_maker_fidelity::{inner.fidelity}")
        if inner.reason:
            fields.append(f'.reason = "{inner.reason}"')
        row_lines.append("    {\n" + "".join(f"        {f},\n" for f in fields) + "    },")

    lines = [
        "// Generated by scripts/mmg_convert.py --type-map from REPLACEMENTS, INNER_TYPES and GEOMETRY_TYPES; do not edit.",
        "// doc/editor/texture_graph.md \"Following Material Maker upstream\".",
        "",
        '#include "texture_graph/material_maker_type_map.hpp"',
        "",
        "#include <algorithm>",
        "",
        "namespace editor {",
        "",
        "namespace {",
        "",
    ]
    for text in arrays:
        lines += [text, ""]
    lines += ["// Sorted by mm_type.", "constexpr Material_maker_type_row k_rows[] = {"] + row_lines + ["};", ""]
    lines += ["// Sorted by erhe_type.", "constexpr Material_maker_ported_type k_ported[] = {"]
    lines += [f'    {{ .erhe_type = "{name}", .source_mmg = "{mmg}" }},' for name, mmg in ported_types()]
    lines += ["};", "", "} // namespace", ""]
    lines += [
        "auto get_material_maker_type_rows() -> std::span<const Material_maker_type_row>",
        "{",
        "    return k_rows;",
        "}",
        "",
        "auto find_material_maker_type_row(const std::string_view mm_type) -> const Material_maker_type_row*",
        "{",
        "    const Material_maker_type_row* end = std::end(k_rows);",
        "    const Material_maker_type_row* row = std::lower_bound(",
        "        std::begin(k_rows), end, mm_type,",
        "        [](const Material_maker_type_row& candidate, const std::string_view type) { return candidate.mm_type < type; }",
        "    );",
        "    return ((row != end) && (row->mm_type == mm_type)) ? row : nullptr;",
        "}",
        "",
        "auto find_material_maker_ported_type(const std::string_view erhe_type) -> const Material_maker_ported_type*",
        "{",
        "    const Material_maker_ported_type* end = std::end(k_ported);",
        "    const Material_maker_ported_type* entry = std::lower_bound(",
        "        std::begin(k_ported), end, erhe_type,",
        "        [](const Material_maker_ported_type& candidate, const std::string_view type) { return candidate.erhe_type < type; }",
        "    );",
        "    return ((entry != end) && (entry->erhe_type == erhe_type)) ? entry : nullptr;",
        "}",
        "",
        "} // namespace editor",
        "",
    ]
    return "\n".join(lines)


def unmapped_ported_types(material_maker_dir):
    """The erhe types ported from another .mmg whose own name is a Material Maker node without a type map row:
    the importer leaves such a node out. Empty when every one has a row."""
    rows = dict(type_map_rows())
    nodes_dir = os.path.join(material_maker_dir, "addons", "material_maker", "nodes")
    return [(name, mmg) for name, mmg in ported_types()
            if (name not in rows) and os.path.isfile(os.path.join(nodes_dir, name + ".mmg"))]


def stale_geometry_defaults(material_maker_dir):
    """[(mm_type, message)] for each geometry row whose defaults are not its .mmg's numeric parameter defaults."""
    nodes_dir = os.path.join(material_maker_dir, "addons", "material_maker", "nodes")
    stale = []
    for mm_type, inner in sorted(GEOMETRY_TYPES.items()):
        path = os.path.join(nodes_dir, mm_type + ".mmg")
        if not os.path.isfile(path):
            stale.append((mm_type, "has no .mmg"))
            continue
        with open(path, encoding="utf-8") as file:
            parameters = json.load(file).get("shader_model", {}).get("parameters", [])
        expected = {p["name"]: p["default"] for p in parameters
                    if ("#" not in p["name"]) and isinstance(p.get("default"), (int, float)) and not isinstance(p.get("default"), bool)}
        if mm_type.endswith("_v"):
            # Generic parameters at arity 1: op# is op1.
            expected.update({p["name"].replace("#", "1"): p["default"] for p in parameters
                             if ("#" in p["name"]) and isinstance(p.get("default"), (int, float)) and (mm_type != "sdf3d_color_v")})
        if {k: float(v) for k, v in inner.defaults.items()} != {k: float(v) for k, v in expected.items()}:
            stale.append((mm_type, f"defaults {inner.defaults} differ from the .mmg's {expected}"))
    return stale


def run_type_map(out, check, material_maker_dir=""):
    if material_maker_dir:
        unmapped = unmapped_ported_types(material_maker_dir)
        for name, mmg in unmapped:
            print(f"type-map: {name}.mmg has no row, and erhe's {name} is ported from {mmg}.mmg; add an INNER_TYPES row")
        stale = stale_geometry_defaults(material_maker_dir)
        for mm_type, message in stale:
            print(f"type-map: geometry row {mm_type}: {message}")
        if unmapped or stale:
            return 1
    text = emit_type_map()
    if check:
        committed = None
        if os.path.exists(out):
            with open(out, encoding="ascii", newline="") as file:
                committed = file.read()
        if committed == text:
            print(f"type-map: {out} is up to date ({len(type_map_rows())} rows)")
            return 0
        print(f"type-map: {out} differs from the tables of mmg_convert.py; run --type-map to regenerate it")
        return 1
    with open(out, "w", encoding="ascii", newline="\n") as file:
        file.write(text)
    print(f"wrote {len(type_map_rows())} type map row(s) to {out}")
    return 0


# Conversions of a linked parameter's value per target ("Groups"); the names and the exponent range mirror
# Texture_group_target_map and apply_texture_group_target_map() in texture_group_node.cpp, which refuses
# an exponent outside the range.
TARGET_SIZE_EXPONENTS = (7, 11)
TARGET_MAPS = {
    "pow2":       lambda value: 1 << int(value),
    "f32_format": lambda value: "float32" if value else "float16",
}
# param_map kinds whose value a target map converts.
MAP_OF_KIND = {"target_size": "pow2", "target_f32": "f32_format"}

# The pin of the buffer node that holds each value type, input and output alike.
BUFFER_SLOTS = {"f": 0, "rgb": 1, "rgba": 2}

# Buffer and iteration target sizes erhe offers (Texture_buffer_node).
TARGET_SIZES = (128, 256, 512, 1024, 2048)


class Erhe_types:
    """The node types erhe has, read from the sources: descriptor names, the .mmg each was ported from, library groups."""

    def __init__(self, library_dir):
        self.source_mmg = {}
        self.names = set(BESPOKE_TYPES)
        # "<x>.mmg node <inner>" names a compound's companion, not a port of <x>.mmg.
        attribution = re.compile(r"ported from Material Maker (\w+)\.mmg(?! node )[^\n]*\n(?:\[\[[^\n]*\n)?auto build_(\w+)\(")
        for file_name in sorted(os.listdir(DESCRIPTORS_DIR)):
            with open(os.path.join(DESCRIPTORS_DIR, file_name), encoding="utf-8") as file:
                source = file.read()
            self.names.update(re.findall(r'd\.name\s*=\s*"(\w+)"', source))
            self.names.update(re.findall(r'registry\.add\(build_\w+\("(\w+)"', source))
            for mmg, function in attribution.findall(source):
                self.source_mmg[function] = mmg
        self.library_dir = library_dir
        self.library = set()
        if os.path.isdir(library_dir):
            self.library = {f[:-5] for f in os.listdir(library_dir) if f.endswith(".json")}

    def has(self, name):
        return (name in self.names) or (name in self.library)

    def enum_values(self, erhe_type, parameter):
        """[(label, code)] of an enum parameter in the committed build_<erhe_type>(), or None."""
        _, function = committed_function(erhe_type)
        if function is None:
            return None
        literal = r'"(?:[^"\\\n]|\\.)*"'
        block = re.search(r'add_enum\(\s*d,\s*"' + re.escape(parameter) + r'".*?\n\s*\}', function, re.S)
        if block is None:
            return None
        values = re.findall(r"Enum_value\{\s*(?:\.label\s*=\s*)?(" + literal + r")\s*,\s*(?:\.code\s*=\s*)?((?:\s*" + literal + r")+)\s*\}", block.group(0))
        return [(cpp_concatenation(label), cpp_concatenation(code)) for label, code in values]


def category_of_entry(entry):
    tree_item = entry.get("tree_item", "") if entry else ""
    for prefix, category in CATEGORIES:
        if (tree_item == prefix) or tree_item.startswith(prefix + "/"):
            return category
    return "Utility"


def glsl_substitute(text, parameter, expression):
    """$parameter and $(parameter) -> (expression)."""
    pattern = re.compile(r"\$\(" + re.escape(parameter) + r"\)|\$" + re.escape(parameter) + r"(?![A-Za-z0-9_])")
    return pattern.sub(lambda _: f"({expression})", text)


def convert_value(record, value, findings, where):
    """A .mmg parameter value in the JSON form of Texture_descriptor_node::write_parameters()."""
    kind = record.get("kind") if record else None
    if kind == "float":
        return float(value)
    if kind == "color":
        value = value if isinstance(value, dict) else {}
        return [float(value.get(c, 1.0 if c == "a" else 0.0)) for c in "rgba"]
    if kind in ("enum", "size"):
        return int(value)
    if kind == "bool":
        return bool(value)
    if kind == "gradient":
        value = value if isinstance(value, dict) else {}
        return {"interpolation": int(value.get("interpolation", 1)),
                "stops": [{"pos": float(p.get("pos", 0.0)), "color": [float(p.get(c, 1.0 if c == "a" else 0.0)) for c in "rgba"]}
                          for p in value.get("points", [])]}
    if kind == "curve":
        value = value if isinstance(value, dict) else {}
        return [{"x": float(p.get("x", 0.0)), "y": float(p.get("y", 0.0)), "l": float(p.get("ls", 0.0)), "r": float(p.get("rs", 0.0))}
                for p in value.get("points", [])]
    if kind in POINT_LIST_KINDS:
        return point_list_value(kind, value)
    if record is None:
        findings.add(where, f"value {format_value(value)} of a parameter whose kind the script does not know, written as is")
    return value


# gen_base.gd MAX_SEED: seed_int is the seed in [0, 1) times this.
MAX_SEED = 4294967296


def model_uses_seed(model):
    """Whether a node's GLSL reads its seed ($seed, $(seed), $rnd, $rndi), as Node_descriptor::uses_seed() decides."""
    texts = [model.global_text, model.code, model.instance]
    texts += [multiline(o.get(o.get("type"), "")) for o in model.outputs]
    texts += [multiline(i.get("default", "")) for i in model.inputs]
    texts += [v.get("value", "") for p in model.parameters for v in (p.get("values") or [])]
    return any(re.search(r"\$\(?seed\b|\$rndi?\(", t) for t in texts)


class Group_converter:
    """One compound .mmg as a group asset plus its companion descriptors. Missing lists what erhe lacks."""

    def __init__(self, material_maker, name, erhe, stem, findings, parent=None):
        self.mm        = material_maker
        self.source    = name                # the .mmg (or inline graph) it is converted from
        self.name      = erhe_name_of(name)  # the asset and the companion prefix
        self.parent    = parent              # the converter of the compound an inline graph is a node of
        self.inline_assets = {}              # asset name -> (Group_converter, asset) of the inline graphs of this compound
        self.erhe      = erhe
        self.stem      = stem
        self.findings  = findings
        self.missing   = []      # (inner type, reason)
        self.nodes     = []      # erhe asset nodes
        self.links     = []
        self.parameters = []
        self.companions = []     # Node_model
        self.shared_companions = {}  # mm type -> Node_model of a companion .mmg
        self.out_map   = {}      # (mm node, port) -> (index, slot)
        self.in_map    = {}
        self.param_map = {}      # (mm node, mm parameter) -> (index, erhe parameter, record)
        self.out_types = {}      # (mm node, port) -> io type
        self.named     = {}      # named_parameter name -> widget
        self.models    = {}      # mm type -> Node_model or None
        data = material_maker.load(name)
        if data.get("type") != "graph":
            raise RuntimeError(f"{name}.mmg is of type '{data.get('type')}', not a compound (graph)")
        self.data = data
        self.entry = material_maker.library_entry(name)
        self.label = data.get("label") or data.get("shortdesc") or name.replace("_", " ").title()
        self.category = category_of_entry(self.entry)
        self.remote_values = {}
        for node in data["nodes"]:
            if node["type"] == "remote":
                self.remote_values.update(node.get("parameters") or {})
                for widget in node.get("widgets") or []:
                    if widget.get("type") == "named_parameter":
                        self.named[widget["name"]] = widget

    def lack(self, inner_type, reason):
        self.missing.append((inner_type, reason))

    def model_of(self, mm_type):
        """The Node_model of a shader .mmg, or None."""
        if mm_type not in self.models:
            model = None
            if self.mm.has(mm_type):
                try:
                    model = Node_model(self.mm, mm_type, Findings())
                except RuntimeError:
                    model = None
            self.models[mm_type] = model
        return self.models[mm_type]

    def add_node(self, erhe_type, parameters, mm_node, offset=0):
        position = mm_node.get("node_position") or {}
        self.nodes.append({"type": erhe_type, "parameters": parameters,
                           "x": float(position.get("x", 0.0)), "y": float(position.get("y", 0.0)) + (80.0 * offset)})
        return len(self.nodes) - 1

    # Inner nodes -------------------------------------------------------------------

    def convert_nodes(self):
        for node in self.data["nodes"]:
            node_type = node["type"]
            name = node["name"]
            if node_type in ("remote", "comment"):
                continue
            if node_type == "ios":
                self.convert_ios(node)
            elif node_type == "buffer":
                self.convert_buffer(node)
            elif node_type == "iterate_buffer":
                self.convert_iterate(node)
            elif node_type == "switch":
                pass  # after the other nodes: its type follows its producers
            elif node_type == "shader":
                model = Node_model(self.mm, name, self.findings, data=node)
                self.add_companion(model, node, f"inline shader '{name}'")
            elif node_type == "graph":
                self.convert_inline_graph(node)
            else:
                self.convert_typed(node)
        for node in self.data["nodes"]:
            if node["type"] == "switch":
                self.convert_switch(node)

    def convert_inline_graph(self, node):
        """A graph node of a compound (occlusion2's Fast Blur) is converted as its own asset <group>_<node name>,
        which the node then instantiates like another compound; the asset is hidden from the palette."""
        asset_name = f"{self.name}_{re.sub(r'[^A-Za-z0-9_]', '_', node['name'])}"
        entry = dict(node)
        entry["tree_item"] = (self.entry or {}).get("tree_item", "")
        self.mm.inline[asset_name] = entry
        converter = Group_converter(self.mm, asset_name, self.erhe, self.stem, self.findings, parent=self)
        asset = converter.convert()
        asset["label"] = f"{self.label}: {node.get('label') or node['name']}"
        self.inline_assets[asset_name] = (converter, asset)
        self.missing.extend(converter.missing)
        self.convert_typed(dict(node, type=asset_name))

    def group_interface(self, erhe_type):
        """(parameter records, output types) of the group asset erhe_type, an inline one of this compound or a library file; (None, None) for another type."""
        asset = self.inline_assets[erhe_type][1] if (erhe_type in self.inline_assets) else None
        if asset is None:
            path = os.path.join(self.erhe.library_dir, erhe_type + ".json")
            if (erhe_type not in self.erhe.library) or not os.path.isfile(path):
                return None, None
            with open(path, encoding="utf-8") as file:
                asset = json.load(file)
        records = {}
        for parameter in asset.get("parameters") or []:
            kind = "group"  # the value is written as the node holds it
            targets = parameter.get("targets") or []
            plain = next((t for t in targets if "map" not in t), None)
            if ("configurations" in parameter):
                kind = "int"
            elif (plain is not None) and (asset["nodes"][plain["node"]]["type"] in ("buffer", "iterate_end")) and (plain["parameter"] == "size"):
                kind = "target_size"  # pixels: Material Maker's exponent is converted
            records[parameter["name"]] = {"kind": kind}
        outputs = sorted((n for n in asset["nodes"] if n["type"] == "group_output"), key=lambda n: n["parameters"].get("order", 0))
        return records, [n["parameters"].get("type") for n in outputs]

    def convert_ios(self, node):
        is_input = node["name"] == "gen_inputs"
        for port, item in enumerate(node.get("ports") or []):
            io_type = item.get("type")
            if io_type not in VALUE_TYPES:
                self.lack(io_type, f"group {'input' if is_input else 'output'} '{item.get('name')}' of type '{io_type}'")
                continue
            index = self.add_node("group_input" if is_input else "group_output",
                                  {"name": item.get("name", f"port{port}"), "type": io_type, "order": port}, node, port)
            if is_input:
                self.out_map[(node["name"], port)] = (index, 0)
                self.out_types[(node["name"], port)] = io_type
            else:
                self.in_map[(node["name"], port)] = (index, 0)

    def target_options(self, parameters, complex_defaults, where):
        """size, format, filter, mipmap of a Material Maker buffer (gen_buffer.gd): 16-bit float unless f32."""
        exponent = int(parameters.get("size", 9))
        size = 1 << exponent
        clamped = min(max(size, TARGET_SIZES[0]), TARGET_SIZES[-1])
        if clamped != size:
            self.findings.add(self.name, f"{where}: size {size} is outside erhe's {TARGET_SIZES[0]} - {TARGET_SIZES[-1]}, written as {clamped}")
        return {
            "size":   clamped,
            "format": "float32" if parameters.get("f32", False) else "float16",
            "filter": "linear" if parameters.get("filter", True) else "nearest",
            "mipmap": bool(parameters.get("mipmap", complex_defaults)),
        }

    def convert_buffer(self, node):
        parameters = node.get("parameters") or {}
        version = node.get("version", 0)
        options = self.target_options(parameters, version == 2, f"buffer {node['name']}")
        options["pause"] = False
        index = self.add_node("buffer", options, node)
        # The buffer node has an input and an output pin per f, rgb, rgba; Material Maker's buffer is rgba. The input
        # slot follows the producer's type in convert_links(), and the output is the rgba pin.
        self.in_map[(node["name"], 0)] = (index, 0)
        self.out_map[(node["name"], 0)] = (index, BUFFER_SLOTS["rgba"])
        self.out_types[(node["name"], 0)] = "rgba"
        self.param_map[(node["name"], "size")] = (index, "size", {"kind": "target_size"})
        self.param_map[(node["name"], "f32")] = (index, "format", {"kind": "target_f32"})
        for key in ("filter", "mipmap"):
            self.param_map[(node["name"], key)] = (index, key, {"kind": "target_" + key})

    def convert_iterate(self, node):
        parameters = node.get("parameters") or {}
        zone = 1 + sum(1 for n in self.nodes if n["type"] == "iterate_begin")
        if parameters.get("autostop", False):
            self.findings.add(self.name, f"iterate_buffer {node['name']}: autostop is not ported (Later), the zone runs every iteration")
        begin = self.add_node("iterate_begin", {"zone": zone}, node)
        options = self.target_options(parameters, False, f"iterate_buffer {node['name']}")
        end_parameters = {"zone": zone, "size": options["size"], "iterations": int(parameters.get("iterations", 5)),
                          "shrink": bool(parameters.get("shrink", False)), "format": options["format"],
                          "filter": options["filter"], "mipmap": options["mipmap"]}
        end = self.add_node("iterate_end", end_parameters, node, 1)
        self.in_map[(node["name"], 0)] = (end, 0)
        self.in_map[(node["name"], 1)] = (end, 1)
        self.out_map[(node["name"], 0)] = (end, 0)
        self.out_map[(node["name"], 1)] = (begin, 0)
        self.out_types[(node["name"], 0)] = "rgba"
        self.out_types[(node["name"], 1)] = "rgba"
        self.param_map[(node["name"], "size")] = (end, "size", {"kind": "target_size"})
        self.param_map[(node["name"], "iterations")] = (end, "iterations", {"kind": "int"})
        self.param_map[(node["name"], "f32")] = (end, "format", {"kind": "target_f32"})
        self.param_map[(node["name"], "shrink")] = (end, "shrink", {"kind": "bool"})
        for key in ("filter", "mipmap"):
            self.param_map[(node["name"], key)] = (end, key, {"kind": "target_" + key})

    def convert_switch(self, node):
        """gen_switch.gd: input c * outputs + o feeds output o when source is c. One erhe switch per output, all sharing the source parameter."""
        parameters = node.get("parameters") or {}
        outputs = int(parameters.get("outputs", 2))
        choices = int(parameters.get("choices", 2))
        if choices > 4:
            self.lack("switch", f"switch {node['name']} with {choices} choices (erhe's switch: 4 choices)")
            return
        for output in range(outputs):
            producer_type = None
            for connection in self.data.get("connections", []):
                if (connection["to"] == node["name"]) and ((int(connection["to_port"]) % outputs) == output):
                    producer_type = self.out_types.get((connection["from"], connection["from_port"]))
                    if producer_type:
                        break
            if producer_type in ("sdf2d", "fill"):
                self.lack("switch", f"switch {node['name']} of type {producer_type}")
                continue
            erhe_type = {"f": "switch_grayscale", "rgb": "switch_rgb"}.get(producer_type, "switch")
            index = self.add_node(erhe_type, {"source": int(parameters.get("source", 0))}, node, output)
            for choice in range(choices):
                self.in_map[(node["name"], (choice * outputs) + output)] = (index, choice)
            self.out_map[(node["name"], output)] = (index, 0)
            self.out_types[(node["name"], output)] = producer_type or "rgba"
            self.param_map.setdefault((node["name"], "source"), []).append((index, "source", {"kind": "enum"}))

    def erhe_type_of(self, mm_type):
        """(erhe type, Inner_map or None, reason when erhe lacks it)."""
        if mm_type in INNER_TYPES:
            inner = INNER_TYPES[mm_type]
            return inner.erhe_type, inner, None
        erhe_type = erhe_name_of(mm_type)
        if (erhe_type in self.erhe.library) or (mm_type in self.inline_assets):
            return erhe_type, None, None  # a library group, before the lookup of a descriptor ported from a node of this .mmg
        if erhe_type not in self.erhe.names:
            # A node erhe registers under another name than its .mmg.
            erhe_type = next((n for n, source in sorted(self.erhe.source_mmg.items()) if source == mm_type), erhe_type)
        if erhe_type in self.erhe.names:
            source = self.erhe.source_mmg.get(erhe_type)
            if (source is not None) and (source != mm_type):
                return None, None, f"erhe's {erhe_type} is ported from {source}.mmg; INNER_TYPES needs a port and parameter map for {mm_type}.mmg"
            return erhe_type, None, None
        if not self.mm.has(mm_type):
            return None, None, f"no {mm_type}.mmg and no erhe node type"
        mm_kind = self.mm.load(mm_type).get("type")
        if mm_kind == "graph":
            if (mm_type in self.erhe.library) or (mm_type in self.inline_assets):
                return mm_type, None, None
            return None, None, f"compound {mm_type}.mmg, not converted to the library yet"
        if any(entry.get("type") == mm_type for entry in self.mm.library):
            return None, None, f"library node {mm_type}.mmg, not ported yet (a descriptor unit ports it)"
        if mm_kind in (None, "shader") and (self.model_of(mm_type) is not None):
            # A shader .mmg the library does not name is a companion of compounds: a hidden descriptor of its own name.
            if mm_type not in self.shared_companions:
                model = Node_model(self.mm, mm_type, self.findings)
                model.category_override = self.category
                self.shared_companions[mm_type] = model
            return mm_type, None, None
        return None, None, f"{mm_type}.mmg of type '{mm_kind}', which erhe has no node for"

    def convert_parameter(self, inner, mm_type, erhe_type, name, key, erhe_key, value, records, group_records, index, parameters):
        """Converts one old parameter onto one erhe parameter; False when the node has no counterpart for its value."""
        if erhe_key is None:
            self.findings.add(self.name, f"node {name}: parameter '{key}' of {mm_type}.mmg has no counterpart on erhe's {erhe_type}, dropped")
            return True
        record = records.get(erhe_key)
        if records and record is None:
            self.findings.add(self.name, f"node {name}: parameter '{key}' is not a parameter of erhe's {erhe_type}, dropped")
            return True
        self.param_map.setdefault((name, key), []).append((index, erhe_key, record))
        if isinstance(value, str):
            named = value.strip()[1:]
            if named not in self.remote_values:
                self.lack(mm_type, f"node {name}: parameter '{key}' reads '{value}', which the compound's remote does not define")
                return True
            value = self.remote_values[named]
        if inner and (key in inner.values):
            if value not in inner.values[key]:
                self.lack(mm_type, f"node {name}: {key} value {value!r} has no counterpart on erhe's {erhe_type}.{erhe_key}")
                return False
            parameters[erhe_key] = inner.values[key][value]
            return True
        if inner and (key in inner.float_values):
            if value not in inner.float_values[key]:
                self.lack(mm_type, f"node {name}: {key} value {value!r} has no counterpart on erhe's {erhe_type}.{erhe_key}")
                return False
            parameters[erhe_key] = inner.float_values[key][value]
            return True
        if group_records is not None:
            parameters[erhe_key] = self.target_value(record, value, f"{self.name} node {name} '{key}'")
            return True
        parameters[erhe_key] = convert_value(record, value, self.findings, f"{self.name} node {name} '{key}'")
        if (record or {}).get("kind") == "enum":
            enum_index = self.enum_index(mm_type, key, erhe_type, erhe_key, parameters[erhe_key], name)
            if enum_index is None:
                return False
            parameters[erhe_key] = enum_index
        return True

    def convert_typed(self, node):
        mm_type = node["type"]
        name = node["name"]
        generic_size = int(node.get("generic_size", 1))
        if generic_size != 1:
            self.lack(mm_type, f"node {name} at generic_size {generic_size} (arity 1)")
            return
        values = node.get("parameters") or {}
        expressions = {k: v for k, v in values.items() if isinstance(v, str) and not re.fullmatch(r"\$\w+", v.strip())}
        if expressions:
            model = self.model_of(mm_type)
            if model is None:
                self.lack(mm_type, f"node {name} has expression parameters {sorted(expressions)} and {mm_type}.mmg is not a shader node")
                return
            model = Node_model(self.mm, mm_type, self.findings)
            model.instance_values = dict(values)
            self.add_companion(model, node, f"node '{name}' ({mm_type}.mmg) with expression parameters")
            return
        erhe_type, inner, reason = self.erhe_type_of(mm_type)
        if erhe_type is None:
            self.lack(mm_type, reason)
            return
        group_records, group_outputs = self.group_interface(erhe_type)
        model = None if (group_records is not None) else self.model_of(self.erhe.source_mmg.get(erhe_type) or mm_type)
        records = group_records if (group_records is not None) else ({r["name"]: r for r in parameter_records(model, Findings())} if model else {})
        parameters = {}
        index = len(self.nodes)
        for key, value in values.items():
            for erhe_key in (inner.targets(key) if inner else [key]):
                if not self.convert_parameter(inner, mm_type, erhe_type, name, key, erhe_key, value, records, group_records, index, parameters):
                    return
        for erhe_key, value in (inner.added.items() if inner else []):
            record = records.get(erhe_key)
            where = f"{self.name} node {name} added '{erhe_key}'"
            parameters[erhe_key] = self.target_value(record, value, where) if (group_records is not None) else convert_value(record, value, self.findings, where)
        self.write_seed(node, model, parameters)
        self.add_node(erhe_type, parameters, node)
        mm_outputs = model.outputs if model else []
        port_count = max([len(mm_outputs)] + [c["from_port"] + 1 for c in self.data.get("connections", []) if c["from"] == name])
        for port in range(port_count):
            slot = inner.output_slot(port) if inner else port
            if slot is None:
                if any((c["from"] == name) and (c["from_port"] == port) for c in self.data.get("connections", [])):
                    self.lack(mm_type, f"node {name}: output {port} of {mm_type}.mmg has no counterpart on erhe's {erhe_type}")
                continue
            if isinstance(slot, Inserted_output):
                chain = len(self.nodes)
                chain_parameters = {}
                chain_model = self.model_of(self.erhe.source_mmg.get(slot.erhe_type) or slot.erhe_type)
                self.write_seed(node, chain_model, chain_parameters)
                chain_records = {r["name"]: r for r in parameter_records(chain_model, Findings())} if chain_model else {}
                for key, value in slot.values.items():
                    chain_parameters[key] = convert_value(chain_records.get(key), value, self.findings, f"{self.name} node {name} inserted '{key}'")
                self.add_node(slot.erhe_type, chain_parameters, node, offset=1)
                self.links.append({"source_node": index, "source_slot": slot.slot, "sink_node": chain, "sink_slot": slot.input_slot})
                self.out_map[(name, port)] = (chain, slot.output_slot)
                self.out_types[(name, port)] = mm_outputs[port].get("type") if port < len(mm_outputs) else None
                continue
            self.out_map[(name, port)] = (index, slot)
            if slot < len(mm_outputs):
                self.out_types[(name, port)] = mm_outputs[slot].get("type")
            elif group_outputs and (slot < len(group_outputs)):
                self.out_types[(name, port)] = group_outputs[slot]
        for connection in self.data.get("connections", []):
            if connection["to"] == name:
                port = connection["to_port"]
                self.in_map[(name, port)] = (index, inner.inputs.get(port, port) if inner else port)

    def enum_index(self, mm_type, mm_key, erhe_type, erhe_key, mm_index, node_name):
        """The erhe index of the enum value mm_index of mm_type.mmg: erhe's list may hold other values in another order
        (math); matched by code, then by label. None, with a lacks line, when erhe has no such value."""
        mm_model = self.model_of(mm_type)
        erhe_values = self.erhe.enum_values(erhe_type, erhe_key)
        if (mm_model is None) or (erhe_values is None):
            return mm_index
        mm_parameter = next((p for p in mm_model.parameters if p["name"] == mm_key), None)
        if (mm_parameter is None) or not (0 <= mm_index < len(mm_parameter.get("values") or [])):
            return mm_index
        mm_value = mm_parameter["values"][mm_index]
        for i, (label, code) in enumerate(erhe_values):
            if code == mm_value.get("value"):
                return i
        for i, (label, code) in enumerate(erhe_values):
            if label == mm_value.get("name"):
                self.findings.add(self.name, f"node {node_name}: {mm_key} '{label}' matched by label; the codes differ")
                return i
        self.lack(mm_type, f"node {node_name}: {mm_key} value {mm_index} '{mm_value.get('name')}' is not among the values of erhe's {erhe_type}.{erhe_key}")
        return None

    @staticmethod
    def seed_value(node):
        """The node's seed as gen_base.gd _deserialize() reads it: seed_int / 2^32, seed, seed_value, else from its position."""
        if "seed_int" in node:
            return float(node["seed_int"]) / MAX_SEED
        if "seed" in node:
            return float(node["seed"])
        if "seed_value" in node:
            return float(node["seed_value"])
        position = node.get("node_position") or {}
        # get_seed_from_position(): GDScript's % truncates toward zero, as math.fmod does.
        return float(int(math.fmod((int(position.get("x", 0)) * 0x1f1f1f1f) ^ int(position.get("y", 0)), 65536)))

    def write_seed(self, node, model, parameters):
        """erhe's seed parameter takes the value of Material Maker's seed_o<id> uniform. The compound's own seed, which
        Material Maker adds to an unlocked inner node's seed (gen_base.gd get_seed()), has no erhe counterpart."""
        if (model is None) or not model_uses_seed(model):
            return
        parameters["seed"] = self.seed_value(node)

    def add_companion(self, model, node, what):
        """A hidden descriptor <group>_<inner name>: an inline shader, or a typed node whose expression parameters are substituted."""
        name = node["name"]
        companion = f"{self.name}_{re.sub(r'[^A-Za-z0-9_]', '_', name)}"
        for key, value in list(model.instance_values.items()):
            if not (isinstance(value, str) and not re.fullmatch(r"\$\w+", value.strip())):
                continue
            parameter = next((p for p in model.parameters if p["name"] == key), None)
            if parameter is None:
                self.findings.add(self.name, f"node {name}: expression parameter '{key}' is not a parameter of the node, dropped")
                continue
            if parameter.get("type") != "float":
                self.lack(node["type"], f"node {name}: parameter '{key}' of type {parameter.get('type')} holds the expression '{value}'")
                continue
            model.parameters = [p for p in model.parameters if p["name"] != key]
            del model.instance_values[key]
            for referenced in re.findall(r"\$(\w+)", value):
                if referenced in ("uv", "seed", "time") or referenced.startswith("name"):
                    continue
                widget = self.named.get(referenced)
                if widget is None:
                    self.lack(node["type"], f"node {name}: '{key}' = '{value}' reads ${referenced}, which is not a named parameter of the compound")
                    continue
                if not any(p["name"] == referenced for p in model.parameters):
                    model.parameters.append({"name": referenced, "type": "float", "label": widget.get("label", referenced),
                                             "default": widget.get("default", 0.0), "min": widget.get("min", 0.0),
                                             "max": widget.get("max", 1.0), "step": widget.get("step", 0.01)})
                    model.instance_values[referenced] = self.remote_values.get(referenced, widget.get("default", 0.0))
            model.global_text = glsl_substitute(model.global_text, key, value)
            model.code        = glsl_substitute(model.code, key, value)
            model.instance    = glsl_substitute(model.instance, key, value)
            for output in model.outputs:
                output[output["type"]] = glsl_substitute(multiline(output.get(output["type"], "")), key, value)
            for item in model.inputs:
                item["default"] = glsl_substitute(multiline(item.get("default", "")), key, value)
            for other in model.parameters:
                for entry in other.get("values") or []:
                    entry["value"] = glsl_substitute(entry.get("value", ""), key, value)
        model.name = companion
        model.erhe_name = companion
        model.label_override = f"{self.label}: {model.label()}" if node["type"] != "shader" else f"{self.label}: {name}"
        model.category_override = self.category
        model.attribution_override = f"{(self.parent or self).source}.mmg node {name}" + (f" ({node['type']}.mmg)" if node["type"] != "shader" else "")
        records = {r["name"]: r for r in parameter_records(model, Findings())}
        index = len(self.nodes)
        parameters = {}
        for key, record in records.items():
            if record.get("kind") is not None:
                self.param_map[(name, key)] = (index, key, record)
                parameters[key] = record["default"]
        self.write_seed(node, model, parameters)
        self.add_node(companion, parameters, node)
        for port, output in enumerate(model.outputs):
            self.out_map[(name, port)] = (index, port)
            self.out_types[(name, port)] = output.get("type")
        for port in range(len(model.inputs)):
            self.in_map[(name, port)] = (index, port)
        self.companions.append(model)
        self.findings.add(self.name, f"companion descriptor {companion}: {what}")

    # Links and parameters ----------------------------------------------------------

    def convert_links(self):
        for connection in self.data.get("connections", []):
            source = self.out_map.get((connection["from"], connection["from_port"]))
            sink = self.in_map.get((connection["to"], connection["to_port"]))
            if (source is None) or (sink is None):
                self.findings.add(self.name, f"link {connection['from']}:{connection['from_port']} -> {connection['to']}:{connection['to_port']} has no erhe end, dropped")
                continue
            sink_slot = sink[1]
            if self.nodes[sink[0]]["type"] == "buffer":
                sink_slot = BUFFER_SLOTS.get(self.out_types.get((connection["from"], connection["from_port"])), BUFFER_SLOTS["rgba"])
            self.links.append({"source_node": source[0], "source_slot": source[1], "sink_node": sink[0], "sink_slot": sink_slot})

    def target(self, node, widget, where):
        """(index, erhe parameter, record) of a remote's target, or None."""
        mapped = self.param_map.get((node, widget))
        if mapped is None:
            self.findings.add(self.name, f"{where}: the target {node}.{widget} has no erhe parameter, dropped")
            return []
        return mapped if isinstance(mapped, list) else [mapped]

    def size_exponent(self, value, where):
        """A size exponent within the target sizes: erhe has no target outside 2^7 - 2^11, so the value is clamped."""
        exponent = min(max(int(value), TARGET_SIZE_EXPONENTS[0]), TARGET_SIZE_EXPONENTS[1])
        if exponent != int(value):
            self.findings.add(self.name, f"{where}: size exponent {value} clamped to {exponent} (target sizes 2^7 - 2^11)")
        return exponent

    def target_value(self, record, value, where):
        kind = record.get("kind") if record else None
        if kind == "target_size":
            return TARGET_MAPS["pow2"](self.size_exponent(value, where))
        if kind in MAP_OF_KIND:
            return TARGET_MAPS[MAP_OF_KIND[kind]](value)
        if kind == "target_filter":
            return "linear" if value else "nearest"
        if kind == "target_mipmap":
            return bool(value)
        if kind == "int":
            return int(value)
        return convert_value(record, value, self.findings, where)

    def convert_parameters(self):
        for node in self.data["nodes"]:
            if node["type"] != "remote":
                continue
            for widget in node.get("widgets") or []:
                name = widget["name"]
                label = (widget.get("label") or widget.get("shortdesc") or name).strip().rstrip(":").strip()
                where = f"remote parameter {name}"
                value = self.remote_values.get(name, widget.get("default"))
                if widget["type"] == "linked_control":
                    resolved = []
                    for linked in widget.get("linked_widgets") or []:
                        resolved.extend(self.target(linked["node"], linked["widget"], where))
                    # The targets that take the value as it is come first: the first gives the kind and range.
                    plain = [m for m in resolved if (m[2] or {}).get("kind") not in MAP_OF_KIND]
                    to_map = [m for m in resolved if (m[2] or {}).get("kind") in MAP_OF_KIND]
                    statement = None
                    if to_map and not plain:
                        kinds = sorted({m[2]["kind"] for m in to_map})
                        if kinds == ["target_size"]:
                            plain, to_map = to_map, []  # buffer sizes only: the parameter holds pixels, no map
                        elif kinds == ["target_f32"]:
                            statement = {"kind": "bool", "default": bool(value)}  # every target is mapped: the parameter states its kind
                        else:
                            self.lack("remote", f"{where} ('{label}'): every target needs a map ({', '.join(kinds)}) and no kind fits them all")
                            continue
                    if to_map and plain and ((plain[0][2] or {}).get("kind") == "size"):
                        record = plain[0][2]
                        if (record.get("min", 0) < TARGET_SIZE_EXPONENTS[0]) or (record.get("max", 99) > TARGET_SIZE_EXPONENTS[1]):
                            self.findings.add(self.name, f"{where}: the size range 2^{record.get('min')} - 2^{record.get('max')} reaches past "
                                                         f"the target sizes 2^{TARGET_SIZE_EXPONENTS[0]} - 2^{TARGET_SIZE_EXPONENTS[1]}; the group node narrows it")
                    if any(MAP_OF_KIND[m[2]["kind"]] == "pow2" for m in to_map):
                        value = self.size_exponent(value, where)
                    targets = []
                    for index, parameter, record in plain:
                        self.nodes[index]["parameters"][parameter] = self.target_value(record, value, where)
                        targets.append({"node": index, "parameter": parameter})
                    for index, parameter, record in to_map:
                        self.nodes[index]["parameters"][parameter] = self.target_value(record, value, where)
                        targets.append({"node": index, "parameter": parameter, "map": MAP_OF_KIND[record["kind"]]})
                    if targets:
                        entry = {"name": name, "label": label}
                        if statement is not None:
                            entry.update(statement)
                        entry["targets"] = targets
                        self.parameters.append(entry)
                elif widget["type"] == "config_control":
                    configurations = []
                    for configuration_label, entries in (widget.get("configurations") or {}).items():
                        values = []
                        for entry in entries:
                            for index, parameter, record in self.target(entry["node"], entry["widget"], where):
                                values.append({"node": index, "parameter": parameter,
                                               "value": self.target_value(record, entry["value"], where)})
                        configurations.append({"label": configuration_label, "values": values})
                    if configurations:
                        self.parameters.append({"name": name, "label": label, "default": int(value or 0),
                                                "configurations": configurations})
                elif widget["type"] == "named_parameter":
                    # Targets: the companion parameters an expression reads and the parameters that are exactly $name.
                    targets = []
                    for index, node_json in enumerate(self.nodes):
                        if node_json["type"].startswith(self.name + "_") and (name in node_json["parameters"]):
                            targets.append({"node": index, "parameter": name})
                    for inner in self.data["nodes"]:
                        for key, inner_value in (inner.get("parameters") or {}).items():
                            if isinstance(inner_value, str) and (inner_value.strip() == f"${name}"):
                                mapped = self.param_map.get((inner["name"], key))
                                for entry in ([] if mapped is None else (mapped if isinstance(mapped, list) else [mapped])):
                                    targets.append({"node": entry[0], "parameter": entry[1]})
                    if targets:
                        self.parameters.append({"name": name, "label": label, "targets": targets})
                else:
                    self.lack("remote", f"{where}: widget type '{widget['type']}'")

    def convert(self):
        self.convert_nodes()
        self.convert_links()
        self.convert_parameters()
        asset = {
            "version":     1,
            "label":       self.label,
            "category":    self.category,
            "stem":        self.stem,
        }
        if self.parent is not None:
            asset["hidden"] = True
        asset.update({
            "attribution": (f"Converted by scripts/mmg_convert.py from the inline graph '{self.data.get('name')}' of Material Maker {self.parent.source}.mmg "
                            if self.parent is not None else
                            f"Converted by scripts/mmg_convert.py from Material Maker {self.source}{'' if self.source in self.mm.inline else '.mmg'} ")
                           + "(MIT license, LICENSE.md in this directory)",
            "nodes":       self.nodes,
            "links":       self.links,
            "parameters":  self.parameters,
        })
        return asset


def run_group(material_maker, names, stem, out, dry_run, library_dir, findings):
    """--group: writes <library_dir>/<asset>.json (and one per inline graph of the compound) and the companion descriptors to out; --dry-run writes nothing."""
    erhe = Erhe_types(library_dir)
    status = 0
    functions, registers = [], []
    erhe_globals = read_erhe_globals()
    for name in names:
        converter = Group_converter(material_maker, name, erhe, stem, findings)
        asset = converter.convert()
        # The group's own asset, then the assets of its inline graphs.
        parts = [(converter, asset)] + [converter.inline_assets[key] for key in sorted(converter.inline_assets)]
        for part, part_asset in parts:
            inner_types = sorted({n["type"] for n in part.data["nodes"]})
            print(f"group {part.name}: {len(part.data['nodes'])} inner nodes ({', '.join(inner_types)}); "
                  f"{len(part_asset['nodes'])} erhe nodes, {len(part_asset['links'])} links, {len(part_asset['parameters'])} parameters, "
                  f"{len(part.companions) + len(part.shared_companions)} companions")
            for companion in sorted(part.shared_companions):
                print(f"group {part.name}: companion descriptor {companion} from {companion}.mmg")
        counts = {}
        for item in converter.missing:
            counts[item] = counts.get(item, 0) + 1
        for (inner_type, reason), count in counts.items():
            print(f"group {name}: lacks {inner_type}: {reason}" + (f" (x{count})" if count > 1 else ""))
        if not converter.missing:
            print(f"group {name}: lacks nothing")
        if dry_run:
            continue
        if converter.missing:
            print(f"group {name}: not written")
            status = 1
            continue
        if any(part.companions or part.shared_companions for part, _ in parts) and not out:
            raise RuntimeError(f"group {name} has companion descriptors; give --out <file>")
        for part, part_asset in parts:
            for model in part.companions + list(part.shared_companions.values()):
                if any(f"auto build_{model.erhe_name}()" in f for f in functions):
                    continue
                function, register, _ = emit_descriptor(model, findings, erhe_globals)
                functions.append(function)
                registers.append("    " + register.replace("Palette_visibility::visible", "Palette_visibility::hidden").replace("<stem>", stem))
            os.makedirs(library_dir, exist_ok=True)
            path = os.path.join(library_dir, f"{part.name}.json")
            with open(path, "w", encoding="ascii", newline="\n") as file:
                file.write(json.dumps(part_asset, indent=4) + "\n")
            print(f"group {part.name}: wrote {path}")
    if functions and not dry_run:
        with open(out, "w", encoding="ascii", newline="\n") as file:
            file.write("\n\n\n".join(functions) + "\n\n")
            file.write(f"// Register lines for texture_nodes_{stem}.cpp:\n")
            file.write("\n".join("//" + r for r in registers) + "\n")
        print(f"wrote {len(functions)} companion descriptor(s) to {out}")
    return status


# --- Main -------------------------------------------------------------------------

def split_names(text):
    return [n for n in (text or "").split(",") if n]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--material-maker", default="", help="Material Maker checkout (--type-map: optional; given, every same-named .mmg of a node erhe ported from another .mmg must have a row)")
    parser.add_argument("--descriptor", default="", help="comma-separated node names")
    parser.add_argument("--includes", default="", help="comma-separated include names, or 'library'")
    parser.add_argument("--check", nargs="?", const="*", default="", help="comma-separated node names erhe has; with --type-map no value: compare the committed file")
    parser.add_argument("--type-map", action="store_true", help="write the Material Maker type map (to --out, default the committed material_maker_type_map.cpp); with --check only compare it")
    parser.add_argument("--diff", default="", help="comma-separated node names: committed build_<name>() against the generator")
    parser.add_argument("--diff-stem", default="", help="--diff for every node a stem file registers")
    parser.add_argument("--editor", default="", help="headless editor for --check")
    parser.add_argument("--group", default="", help="comma-separated compound names: library group assets")
    parser.add_argument("--library-graph", default="", help="--group: comma-separated display names of inline graphs of material_maker/library/base.json (Fibers, Warp 1); the asset is the snake_case name")
    parser.add_argument("--dry-run", action="store_true", help="--group: list what erhe lacks, write nothing")
    parser.add_argument("--stem", default="groups_plain", help="--group: the companion stem and the asset's reference stem")
    parser.add_argument("--library-dir", default=LIBRARY_DIR, help="--group: the directory the assets are written to")
    parser.add_argument("--out", default="", help="output file (--descriptor, --group companions) or directory (--includes)")
    args = parser.parse_args()

    if args.type_map:
        return run_type_map(args.out or TYPE_MAP_PATH, args.check == "*", args.material_maker)
    if args.check == "*":
        parser.error("--check needs node names (or --type-map)")
    if not args.material_maker:
        parser.error("--material-maker is required")
    material_maker = Material_maker(args.material_maker)
    findings = Findings()
    if not (args.descriptor or args.includes or args.library_graph or args.check or args.diff or args.diff_stem or args.group):
        parser.error("one of --descriptor, --includes, --check, --diff, --diff-stem, --group is required")

    status = 0
    if args.descriptor:
        if not args.out:
            parser.error("--descriptor needs --out <file>")
        erhe_globals = read_erhe_globals()
        functions, registers, rows = [], [], []
        for name in split_names(args.descriptor):
            model = Node_model(material_maker, name, findings)
            function, register, row = emit_descriptor(model, findings, erhe_globals)
            functions.append(function)
            registers.append("    " + register)
            rows.append(row)
        with open(args.out, "w", encoding="ascii", newline="\n") as file:
            file.write("\n\n\n".join(functions) + "\n\n")
            file.write("// Register lines:\n")
            file.write("\n".join("//" + r for r in registers) + "\n\n")
            file.write("// Coverage rows for doc/editor/texture_graph.md:\n")
            file.write("\n".join("// " + r for r in rows) + "\n")
        print(f"wrote {len(functions)} descriptor(s) to {args.out}")
    if args.includes:
        if not args.out:
            parser.error("--includes needs --out <directory>")
        names = material_maker.library_includes() if args.includes == "library" else split_names(args.includes)
        header, source, ordered = emit_includes(material_maker, names, findings)
        os.makedirs(args.out, exist_ok=True)
        for file_name, text in (("texture_node_includes.hpp", header), ("texture_node_includes.cpp", source)):
            with open(os.path.join(args.out, file_name), "w", encoding="ascii", newline="\n") as file:
                file.write(text)
        print(f"wrote {len(ordered)} chunk(s) to {args.out}: {', '.join(ordered)}")
    if args.library_graph:
        args.group = ",".join(split_names(args.group) + [material_maker.add_inline(n) for n in split_names(args.library_graph)])
    if args.group:
        if run_group(material_maker, split_names(args.group), args.stem, args.out, args.dry_run, args.library_dir, findings) != 0:
            status = 1
    if args.diff or args.diff_stem:
        diff_names = split_names(args.diff) + (stem_mmg_names(material_maker, args.diff_stem) if args.diff_stem else [])
        run_diff(material_maker, diff_names, read_erhe_globals())
    if args.check:
        if not args.editor:
            parser.error("--check needs --editor <path>")
        if run_check(material_maker, split_names(args.check), args.editor, findings) > 0:
            status = 1
    for line in findings.lines:
        print(line)
    print(f"findings={len(findings.lines)}")
    return status


if __name__ == "__main__":
    sys.exit(main())
