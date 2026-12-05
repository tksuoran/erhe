#!/usr/bin/env python3
"""Material Maker node converter for the texture graph (doc/editor/texture_graph.md
"Porting a Material Maker node", decision D14 of doc/plans/texture_graph.md).

Reads the .mmg node files of a Material Maker checkout and writes C++ in the
form of src/editor/texture_graph/nodes/: a starting point the coder edits and
commits, never a build step.

  --descriptor <name>[,<name>...] --out <file>
      For each node: the attribution comment, build_<name>() in the builder
      helpers of texture_node_builder.hpp, the register line and the coverage
      row for doc/editor/texture_graph.md. Parameter defaults are the values
      of the .mmg's instance "parameters" block; generic ports ('#') are
      expanded at arity 1. GLSL is copied verbatim.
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
import difflib
import json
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
}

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
]

# Newer Material Maker node -> the erhe factory name it replaces (D15 of
# doc/plans/texture_graph.md): erhe registers the newer .mmg's descriptor under
# the unversioned name. Every replacement of S3, ported or not yet.
REPLACEMENTS = {
    "japanese_glyphs2": "japanese_glyphs", "seven_segment2": "seven_segment",
    "roman_numerals3": "roman_numerals", "scratches2": "scratches", "weave2": "weave",
    "noise2": "noise", "wavelet_noise2": "wavelet_noise", "fbm4": "fbm", "blend2": "blend",
    "transform2": "transform", "kaleidoscope2": "kaleidoscope", "bricks3": "bricks",
    "beehive2": "beehive", "voronoi2": "voronoi",
}
REPLACED_BY = {erhe: mmg for mmg, erhe in REPLACEMENTS.items()}


def erhe_name_of(mmg_name):
    return REPLACEMENTS.get(mmg_name, mmg_name)


# Library sections whose nodes the texture graph ports (R1 of doc/plans/texture_graph.md).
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
        library_path = os.path.join(root, "material_maker", "library", "base.json")
        if os.path.isfile(library_path):
            with open(library_path, encoding="utf-8") as file:
                self.library = json.load(file)["lib"]

    def path(self, name):
        return os.path.join(self.nodes_dir, name + ".mmg")

    def has(self, name):
        return os.path.isfile(self.path(name))

    def load(self, name):
        with open(self.path(name), encoding="utf-8") as file:
            text = file.read()
        return json.loads(TRAILING_COMMA.sub(r"\1", text))

    def library_entry(self, name):
        """The node's library entry, or that of its newest version (beehive -> beehive2) for the section."""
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


def scan_glsl(findings, node, where, text):
    """S14: GLSL that Godot accepts and glslang rejects."""
    for call, arguments in call_arguments(text, "pow"):
        if any(INTEGER_LITERAL.match(argument) for argument in arguments):
            findings.add(node, f"{where}: integer literal argument of pow: {call}")
    for call, arguments in call_arguments(text, "clamp"):
        if any(INTEGER_LITERAL.match(argument) for argument in arguments):
            findings.add(node, f"{where}: integer literal argument of clamp (an error when the value is a float): {call}")
    for match in re.finditer(r"\w+\s*\[\s*\w*\s*\]\s*=\s*\{|\w+\s+\w+\s*\[\s*\w*\s*\]\s*=\s*\{", text):
        findings.add(node, f"{where}: brace-initialized array: {match.group(0)}")
    if "$?" in text:
        findings.add(node, f"{where}: controlled variation ($?1 - $?4), left out by R7")
    if ".variation(" in text:
        findings.add(node, f"{where}: input variation ($in.variation), needs D7 of doc/plans/texture_graph.md")
    for marker in ("@NOCODE", "@KEEPTYPE"):
        if marker in text:
            findings.add(node, f"{where}: {marker} marker, which the descriptor does not interpret")
    for match in re.finditer(r"\$\w+\.(size|texture)\b", text):
        findings.add(node, f"{where}: input suffix {match.group(0)}, which erhe does not substitute")


def scan_collisions(findings, node, own_global, includes, erhe_globals):
    """S14: a function the node's global defines that another, different text defines too."""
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
    """A shader_model after generic expansion at arity 1, with the instance defaults."""

    def __init__(self, material_maker, name, findings):
        self.name = name
        self.erhe_name = erhe_name_of(name)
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
        self.expand_generic(findings)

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
        findings.add(self.name, "generic ports expanded at arity 1 (R3)")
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
        if self.model_name:
            return self.model_name
        if self.library_entry and self.library_entry.get("display_name"):
            return self.library_entry["display_name"]
        return self.erhe_name.replace("_", " ").title()

    def category(self):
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
    """S14: the instance block holds the value a new node starts with."""
    name = parameter["name"]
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


def parameter_records(model, findings):
    """The parameters as texture_graph_list_node_types reports them, plus what the C++ needs."""
    records = []
    for parameter in model.parameters:
        kind = PARAMETER_KINDS.get(parameter.get("type"))
        record = {"name": parameter["name"], "label": item_label(parameter), "mm_type": parameter.get("type"), "kind": kind}
        if kind is None:
            findings.add(model.name, f"parameter '{parameter['name']}' of type '{parameter.get('type')}' has no Parameter_kind (D8), not written")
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
    out.append(f"// {model.label()} - ported from Material Maker {name}.mmg (MIT).")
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
        default = cpp_string(record["default"], findings, name, f"input '{record['name']}'")
        function = ", true" if record["function"] else ""
        out.append(f"    add_input(d, {cpp_string(record['name'])}, Value_type::{value_type}, {default}{function});")
    for record in parameters:
        label = cpp_string(record["label"], findings, name, f"parameter '{record['name']}' label")
        kind = record["kind"]
        pname = cpp_string(record["name"])
        if kind is None:
            out.append(f"    // Not written: parameter {record['name']} of type {record['mm_type']} (D8).")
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


# --- Main -------------------------------------------------------------------------

def split_names(text):
    return [n for n in (text or "").split(",") if n]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--material-maker", required=True, help="Material Maker checkout")
    parser.add_argument("--descriptor", default="", help="comma-separated node names")
    parser.add_argument("--includes", default="", help="comma-separated include names, or 'library'")
    parser.add_argument("--check", default="", help="comma-separated node names erhe has")
    parser.add_argument("--diff", default="", help="comma-separated node names: committed build_<name>() against the generator")
    parser.add_argument("--diff-stem", default="", help="--diff for every node a stem file registers")
    parser.add_argument("--editor", default="", help="headless editor for --check")
    parser.add_argument("--out", default="", help="output file (--descriptor) or directory (--includes)")
    args = parser.parse_args()

    material_maker = Material_maker(args.material_maker)
    findings = Findings()
    if not (args.descriptor or args.includes or args.check or args.diff or args.diff_stem):
        parser.error("one of --descriptor, --includes, --check, --diff, --diff-stem is required")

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
