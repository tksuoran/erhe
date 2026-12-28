#!/usr/bin/env python3
"""Phase 6 scene-persistence verification harness (glTF-everything round-trip).

Drives the in-editor MCP server (headless Vulkan build) through the phase 6
verification of doc/editor/gltf_scene_roundtrip.md:

1. Builds a comprehensive scene: shape instances (geometry-normative
   meshes), an imported textured glTF asset (triangle soup + embedded
   images), an imported skinned + animated asset, physics bodies + a joint,
   a brush placement, a graph mesh binding, a graph texture bound to a
   material slot, a layout node, a level of detail group, tags, a
   locked node, authored animation keys, and an external-asset prefab
   instance.
2. Saves the scene and validates every ERHE_* extension payload in the
   .glb against its JSON schema (doc/gltf_extensions/schema/), asserting
   full extension coverage (all 9 ERHE_* extensions present) and clean
   extensionsUsed / extensionsRequired conventions. Then asserts the R5
   data-loss tripwire (asset-manager plan step R5.1): every
   library-DEFINED material / brush / animation appears in the file with
   its FULL payload (parameter values, brush geometry, animation
   samplers) - never as a name-only reference stub.
3. Loads the saved scene back and diffs the MCP-visible state: node set
   (name / parent / TRS / tags / locked), per-node
   physics and joint fields, materials, animations (channel-level), the
   brush library, and graph assets. Saves the reloaded scene again and
   compares every node transform of the two files bit for bit. Captures
   screenshots before and after.
4. Round-trips a prefab scene ("res/editor/scenes/Prefab test.glb") when
   present (untracked user scene; the section is skipped when absent).
5. Optional foreign-tool checks: the Khronos glTF validator
   (--gltf-validator or ERHE_GLTF_VALIDATOR) and a Blender headless
   import + render (--blender or ERHE_BLENDER; a Windows default install
   is probed automatically).
6. Round-trips USD content on its own leg (doc/erhe/usd_compatibility_design.md
   E3): the .usda files under src/erhe/usd/test/data/ open as scenes, are
   edited through MCP, saved as USDA, reloaded and diffed with the same
   helpers the glTF leg uses, saved a second time and text-compared, and
   handed to usdchecker when one is available (--usdchecker or
   ERHE_USDCHECKER). The two legs share the diff helpers and nothing else:
   neither format is ever converted into the other.
7. Round-trips an animation whose channels drive a light, a material, a
   visibility and the scene item (ERHE_animation), keys compared bit for
   bit, and loads the file as an asset container, which names the channel
   it loses (--only-animation runs this group alone).
8. Round-trips an animation sequence in both formats (ERHE_sequences, and
   the Animation and Animation_sequence prims of a USD file): the tracks,
   every clip value as a hexadecimal float, the sequence the scene plays and
   the poses it shows. The same file is imported into an open scene, loaded
   as an asset container and instantiated as a prefab
   (--only-sequence runs this group alone).
9. Round-trips edited corner frames through USD (doc/erhe/usd.md
   "Tangents"): normals, tangents and handedness of the Geometry and of the
   GPU vertices, for hard edges, split tangents, mirrored handedness, a mesh
   with tangents on some corners and one without any
   (--only-corner-frames runs this group alone).
10. Round-trips folders outside the content library, and the instances of USD
   files, through glTF scene files: several arcs in their order, arcs to a
   prim of a file and into the file itself, payloads, variants, nested
   instances and overrides. Each file is saved, opened, saved again with the
   same content, and imported into another scene with undo and redo. An arc
   that names no file or closes a cycle stays in the scene without content
   (--only-instances runs this group alone).

Launches a headless editor (--editor), or drives the one on --port, which
has to be a fresh session:

    py -3 scripts/scene_roundtrip_verify.py

Exit code 0 = every executed check passed (skipped sections do not fail).
Artifacts: logs/phase6_*.png screenshots; the saved .glb files under
res/editor/scenes/ are removed on success unless --keep-files is given.
"""

import argparse
import base64
import glob
import json
import math
import os
import pathlib
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import time

import erhe_mcp
from erhe_mcp import wait_for_save
from prepared_asset_verify import add_editor_arguments, editor_client, read_log

CLIENT = None
# The Lod group values the glTF leg authors on "P6 Box" and checks after the
# reload, in the string form get_item_properties reports.
LOD_VALUES = {
    "Lod.apply_lod":    "true",
    "Lod.mode":         "Forced",
    "Lod.forced_level": "2",
    "Lod.bias":         "1",
}
SCHEMA_DIR = pathlib.Path("doc/gltf_extensions/schema")
RESULTS = []

ALL_ERHE_EXTENSIONS = [
    "ERHE_brushes",
    "ERHE_camera",
    "ERHE_collections",
    "ERHE_geometry",
    "ERHE_light",
    "ERHE_material",
    "ERHE_node",
    "ERHE_node_graphs",
    "ERHE_physics_joint",
    "ERHE_scene",
]


# --------------------------------------------------------------------------
# MCP plumbing (same retry discipline as geometry_nodes_smoke_test.py)
# --------------------------------------------------------------------------

def rpc(method, params, timeout=180):
    return CLIENT.post(method, params, timeout)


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


def is_busy_error(error):
    text = str(error)
    return ("Request timed out" in text) or ("Server busy" in text)


def call(tool, args=None, timeout=180, deadline_s=900):
    """Queries / idempotent tools: retry freely until the server drains."""
    deadline = time.time() + deadline_s
    while True:
        try:
            return call_once(tool, args, timeout=timeout)
        except RuntimeError as error:
            if not is_busy_error(error) or (time.time() > deadline):
                raise


def mutate(tool, args=None, deadline_s=900):
    """Mutations: issue ONCE; on server-side timeout poll until drained and
    treat the mutation as applied (re-issuing would double-execute)."""
    try:
        return call_once(tool, args)
    except RuntimeError as error:
        if not is_busy_error(error):
            raise
        print(f"  (server busy on {tool}; waiting for the main thread to drain)")
        deadline = time.time() + deadline_s
        while True:
            try:
                call_once("get_undo_redo_stack")
                return None  # mutation applied; result unavailable
            except RuntimeError as poll_error:
                if not is_busy_error(poll_error) or (time.time() > deadline):
                    raise


def wait_until(condition, timeout_s=60.0):
    """condition()'s first true value, or its last one at the timeout. Each MCP call it makes is
    answered in a later editor frame, so the loop needs no sleep."""
    deadline = time.monotonic() + timeout_s
    while True:
        value = condition()
        if value or (time.monotonic() > deadline):
            return value


def scene_brushes_prepared(scene_name, deadline_s=300):
    """get_scene_brushes with every brush 'ready'.

    Brush geometry is prepared on demand (doc/editor/brushes.md):
    get_scene_brushes is a tier 2 consumer, so it requests preparation and
    returns at once, reporting facet_count / vertex_count only for brushes that
    are already ready. The snapshot diff compares those counts, so it waits for
    the queue to drain first. get_brush_geometry_states requests nothing, which
    is why the poll goes through it rather than through repeated listings.
    """
    brushes = call("get_scene_brushes", {"scene_name": scene_name}).get("brushes", [])

    def is_drained():
        counts = call("get_brush_geometry_states", {"scene_name": scene_name}).get("counts", {})
        return (counts.get("queued", 0) == 0) and (counts.get("preparing", 0) == 0)

    wait_until(is_drained, deadline_s)
    return call("get_scene_brushes", {"scene_name": scene_name}).get("brushes", brushes)


def check(section, name, condition, detail=""):
    RESULTS.append((section, name, bool(condition), detail))
    status = "PASS" if condition else "FAIL"
    print(f"[{status}] {section}: {name}" + (f" -- {detail}" if detail and not condition else ""))
    return bool(condition)


def guarded(section, name, block):
    """Run one build block; an exception fails that block's check but lets
    the remaining blocks run (a partial scene still exercises the rest)."""
    try:
        block()
    except Exception as error:
        check(section, name, False, repr(error))


def skip(section, name, reason):
    erhe_mcp.skip(f"{section}, {name}", reason)


# --------------------------------------------------------------------------
# GLB / schema helpers
# --------------------------------------------------------------------------

def read_glb_json(path):
    """Parse the JSON chunk of a .glb file, or the JSON of a text .gltf."""
    blob = pathlib.Path(path).read_bytes()
    if pathlib.Path(path).suffix == ".gltf":
        return json.loads(blob.decode("utf-8"))
    if blob[0:4] != b"glTF":
        raise RuntimeError(f"not a GLB file: {path}")
    offset = 12
    while offset + 8 <= len(blob):
        chunk_length = int.from_bytes(blob[offset:offset + 4], "little")
        chunk_type = blob[offset + 4:offset + 8]
        if chunk_type == b"JSON":
            return json.loads(blob[offset + 8:offset + 8 + chunk_length].decode("utf-8"))
        offset += 8 + chunk_length
    raise RuntimeError(f"no JSON chunk in GLB: {path}")


# Minimal JSON-schema (draft 2020-12 subset) validator covering exactly the
# keywords the ERHE_* schemas use. Unknown keywords are a validation error so
# schema growth cannot silently skip constraints - extend KNOWN_KEYWORDS (and
# the logic) when a schema legitimately adds one.
KNOWN_KEYWORDS = {
    "$schema", "$id", "$defs", "$ref", "title", "description",
    "type", "properties", "required", "enum", "items",
    "minItems", "maxItems", "minimum", "maximum", "anyOf",
    "additionalProperties", "default", "const",
}

TYPE_CHECKS = {
    "object":  lambda v: isinstance(v, dict),
    "array":   lambda v: isinstance(v, list),
    "string":  lambda v: isinstance(v, str),
    "boolean": lambda v: isinstance(v, bool),
    "number":  lambda v: isinstance(v, (int, float)) and not isinstance(v, bool),
    "integer": lambda v: (isinstance(v, int) and not isinstance(v, bool))
                         or (isinstance(v, float) and float(v).is_integer()),
}


def schema_validate(instance, schema, root_schema, path, errors):
    if "$ref" in schema:
        ref = schema["$ref"]
        prefix = "#/$defs/"
        target = root_schema.get("$defs", {}).get(ref[len(prefix):]) if ref.startswith(prefix) else None
        if target is None:
            errors.append(f"{path}: unresolvable $ref '{ref}'")
        else:
            schema_validate(instance, target, root_schema, path, errors)
        return

    unknown = set(schema) - KNOWN_KEYWORDS
    if unknown:
        errors.append(f"{path}: schema uses unsupported keywords {sorted(unknown)} (extend the validator)")

    expected_type = schema.get("type")
    if expected_type is not None:
        type_check = TYPE_CHECKS.get(expected_type)
        if type_check is None:
            errors.append(f"{path}: schema has unknown type '{expected_type}'")
            return
        if not type_check(instance):
            errors.append(f"{path}: expected {expected_type}, got {type(instance).__name__} ({str(instance)[:60]})")
            return

    if "enum" in schema and instance not in schema["enum"]:
        errors.append(f"{path}: value {instance!r} not in enum {schema['enum']}")

    if ("const" in schema) and (instance != schema["const"]):
        errors.append(f"{path}: value {instance!r} != const {schema['const']!r}")

    if isinstance(instance, (int, float)) and not isinstance(instance, bool):
        if ("minimum" in schema) and (instance < schema["minimum"]):
            errors.append(f"{path}: value {instance} < minimum {schema['minimum']}")
        if ("maximum" in schema) and (instance > schema["maximum"]):
            errors.append(f"{path}: value {instance} > maximum {schema['maximum']}")

    if isinstance(instance, dict):
        for key in schema.get("required", []):
            if key not in instance:
                errors.append(f"{path}: missing required property '{key}'")
        for key, sub_schema in schema.get("properties", {}).items():
            if key in instance:
                schema_validate(instance[key], sub_schema, root_schema, f"{path}.{key}", errors)
        # additionalProperties: false forbids unlisted keys; a subschema
        # constrains their values (the property bags write string values
        # under names the schema cannot enumerate).
        if "additionalProperties" in schema:
            additional = schema["additionalProperties"]
            named = set(schema.get("properties", {}))
            for key, value in instance.items():
                if key in named:
                    continue
                if additional is False:
                    errors.append(f"{path}: unexpected property '{key}' (additionalProperties: false)")
                elif isinstance(additional, dict):
                    schema_validate(value, additional, root_schema, f"{path}.{key}", errors)

    if isinstance(instance, list):
        if "minItems" in schema and len(instance) < schema["minItems"]:
            errors.append(f"{path}: {len(instance)} items < minItems {schema['minItems']}")
        if "maxItems" in schema and len(instance) > schema["maxItems"]:
            errors.append(f"{path}: {len(instance)} items > maxItems {schema['maxItems']}")
        if "items" in schema:
            for index, element in enumerate(instance):
                schema_validate(element, schema["items"], root_schema, f"{path}[{index}]", errors)

    if "anyOf" in schema:
        all_branch_errors = []
        for branch in schema["anyOf"]:
            branch_errors = []
            schema_validate(instance, branch, root_schema, path, branch_errors)
            if not branch_errors:
                break
            all_branch_errors.append(branch_errors)
        else:
            errors.append(f"{path}: no anyOf branch matched: {all_branch_errors}")


def collect_erhe_payloads(doc):
    """Yield (extension_name, json_path, payload) for every ERHE_* extension
     object in the document, from every extension site the writers use."""
    found = []

    def take(obj, where):
        for name, payload in obj.get("extensions", {}).items():
            if name.startswith("ERHE_"):
                found.append((name, where, payload))

    take(doc, "asset-root")
    for index, scene in enumerate(doc.get("scenes", [])):
        take(scene, f"scenes[{index}]")
    for index, node in enumerate(doc.get("nodes", [])):
        take(node, f"nodes[{index}]")
    for index, camera in enumerate(doc.get("cameras", [])):
        take(camera, f"cameras[{index}]")
    for index, material in enumerate(doc.get("materials", [])):
        take(material, f"materials[{index}]")
    for index, mesh in enumerate(doc.get("meshes", [])):
        take(mesh, f"meshes[{index}]")
        for prim_index, primitive in enumerate(mesh.get("primitives", [])):
            take(primitive, f"meshes[{index}].primitives[{prim_index}]")
    return found


def validate_erhe_extensions(section, glb_path, expect_all_extensions):
    """Schema-validate every ERHE_* payload in the GLB; check the
    extensionsUsed / extensionsRequired conventions; optionally assert
    full 11-extension coverage."""
    doc = read_glb_json(glb_path)
    payloads = collect_erhe_payloads(doc)
    check(section, f"{glb_path.name}: ERHE_* payloads found", len(payloads) > 0, "no ERHE_* extensions in file")

    schemas = {}
    error_count = 0
    per_extension_counts = {}
    for name, where, payload in payloads:
        per_extension_counts[name] = per_extension_counts.get(name, 0) + 1
        if name not in schemas:
            schema_path = SCHEMA_DIR / f"{name}.schema.json"
            schemas[name] = json.loads(schema_path.read_text(encoding="utf-8")) if schema_path.is_file() else None
        schema = schemas[name]
        if schema is None:
            check(section, f"schema exists for {name}", False, f"missing {SCHEMA_DIR / name}.schema.json")
            error_count += 1
            continue
        errors = []
        schema_validate(payload, schema, schema, where, errors)
        if errors:
            error_count += len(errors)
            for error in errors[:5]:
                print(f"       schema violation [{name}] {error}")
    counts = ", ".join(f"{k}:{v}" for k, v in sorted(per_extension_counts.items()))
    check(section, f"{glb_path.name}: all ERHE_* payloads validate against their schemas",
          error_count == 0, f"{error_count} violations ({counts})")
    print(f"       validated payloads: {counts}")

    extensions_used = doc.get("extensionsUsed", [])
    found_names = sorted(per_extension_counts.keys())
    check(section, f"{glb_path.name}: every present ERHE_* extension is declared in extensionsUsed",
          all(name in extensions_used for name in found_names),
          f"missing: {[n for n in found_names if n not in extensions_used]}")
    required = doc.get("extensionsRequired", [])
    check(section, f"{glb_path.name}: no ERHE_* extension in extensionsRequired",
          not any(name.startswith("ERHE_") for name in required), str(required))

    if expect_all_extensions:
        missing = [name for name in ALL_ERHE_EXTENSIONS if name not in per_extension_counts]
        check(section, f"{glb_path.name}: full ERHE_* coverage (all {len(ALL_ERHE_EXTENSIONS)} extensions present)",
              not missing, f"missing: {missing}")
    return doc


# --------------------------------------------------------------------------
# Scene snapshot + diff
# --------------------------------------------------------------------------

def scene_names():
    return {scene.get("name") for scene in call("list_scenes").get("scenes", [])}


def scene_nodes(scene_name):
    return call("get_scene_nodes", {"scene_name": scene_name}).get("nodes", [])


def wait_for_scene(scene_name):
    """load_scene is queued; poll list_scenes until the scene appears."""
    return wait_until(lambda: scene_name in scene_names())


def wait_for_scene_node(scene_name, node_name):
    return wait_until(lambda: any(node.get("name") == node_name for node in scene_nodes(scene_name)))


def wait_for_mesh_child(scene_name, node_name):
    """A Mesh is a child prim of the node it belongs to
    (doc/erhe/usd_compatibility_design.md C5)."""
    return wait_until(lambda: any(
        (node.get("parent") == node_name) and (node.get("type") == "Mesh") for node in scene_nodes(scene_name)
    ))


def wait_for_async_idle():
    """Async asset loads (glTF prefab templates) publish on a later frame:
    poll get_async_status until every counter is zero."""
    keys = ["pending", "running", "queued_operations", "pending_scene_commits", "asset_loads"]

    def is_idle():
        status = call("get_async_status")
        return all(int(status.get(key, 0)) == 0 for key in keys)

    return wait_until(is_idle, 120.0)


def round_vec(values, digits=4):
    return [round(float(v), digits) for v in values]


def norm_quat(values, digits=4):
    """q and -q are the same rotation: canonicalize the sign before rounding.
    A prim outside Xformable carries no transform (doc/erhe/usd_compatibility_design.md
    C5), so get_scene_nodes reports none for it and the record stays empty."""
    q = [float(v) for v in values]
    if not q:
        return q
    pivot = max(range(len(q)), key=lambda i: abs(q[i]))
    if q[pivot] < 0.0:
        q = [-v for v in q]
    return [round(v, digits) for v in q]


def norm_node(node, parent_name=None):
    return {
        "name":        node.get("name"),
        # The prim's erhe class (doc/erhe/usd_compatibility_design.md C5): a prim
        # that comes back as another class is a round-trip failure.
        "type":        node.get("type"),
        "parent":      parent_name if parent_name is not None else node.get("parent"),
        "position":    round_vec(node.get("position", [])),
        "rotation":    norm_quat(node.get("rotation_xyzw", [])),
        "scale":       round_vec(node.get("scale", [])),
        "tags":        sorted(node.get("tags", [])),
        "locked":      node.get("locked"),
    }


# The kind scopes a scene's content library keeps its resources under
# (doc/erhe/usd_compatibility_design.md U4). They are prims of the scene tree, so
# get_scene_nodes reports them and the resources below them; the node diff
# excludes that subtree because the library round trip is compared by the
# dedicated materials / brushes / graph_meshes / graph_textures records, and
# a scene always creates its own default materials, so library membership is
# not a node-tree difference.
LIBRARY_SCOPE_NAMES = {
    "Brushes", "Animations", "Skins", "Materials", "Textures", "Graph Textures",
    "Graph Meshes", "Physics Materials", "Collision Filters", "Physics Joints", "Styles",
}


def drop_library_prims(raw_nodes):
    library_ids = {
        n.get("id")
        for n in raw_nodes
        if (n.get("type") == "Scope") and (n.get("name") in LIBRARY_SCOPE_NAMES) and (n.get("parent") == "root")
    }
    changed = True
    while changed:
        changed = False
        for n in raw_nodes:
            if (n.get("parent_id") in library_ids) and (n.get("id") not in library_ids):
                library_ids.add(n.get("id"))
                changed = True
    return [n for n in raw_nodes if n.get("id") not in library_ids]


def normalize_import_roots(raw_nodes):
    """import_root wrapper nodes are transparent on export (their children
    are written in their place; doc/editor/scene_serialization.md save pipeline
    step 1). Apply the same transparency to the pre-save snapshot: drop
    wrapper nodes and lift their children's parent."""

    def resolve_parent_name(node, by_id):
        parent_id = node.get("parent_id")
        parent_name = node.get("parent")
        while (parent_id is not None) and (parent_id in by_id) and by_id[parent_id].get("import_root"):
            wrapper = by_id[parent_id]
            parent_id = wrapper.get("parent_id")
            parent_name = wrapper.get("parent")
        return parent_name

    by_id = {n.get("id"): n for n in raw_nodes}
    out = []
    for node in raw_nodes:
        if node.get("import_root"):
            continue
        out.append(norm_node(node, parent_name=resolve_parent_name(node, by_id)))
    return out


def node_sort_key(record):
    # The whole normalized record, so the order is total: the scene holds an
    # imported copy AND a prefab instance of the same asset, whose nodes
    # share name, parent name and local transform and differ only in the
    # remaining fields. A key over a subset of the fields leaves those
    # siblings tied, and the tie is broken by the (differing) query order of
    # the two snapshots - a spurious diff.
    return json.dumps(record, sort_keys=True)


NODE_PHYSICS_FIELDS = ["motion_mode", "friction", "restitution", "mass", "gravity_factor", "is_trigger", "collision_shape"]
# joint_settings is intentionally NOT compared: a settings-less (free
# six-dof) joint materializes a Physics_joint_settings item on reload.
JOINT_FIELDS = ["connected_node", "enable_collision"]


def norm_physics_details(details):
    # The rigid body is values of the node itself (P8): get_node_details
    # reports it under "physics".
    physics = details.get("physics")
    if not isinstance(physics, dict):
        return None
    record = {k: physics.get(k) for k in NODE_PHYSICS_FIELDS}
    if record.get("motion_mode") == "static":
        # A static body's mass is physically meaningless and not representable
        # in KHR_physics_rigid_bodies (no "motion" object): the reported value
        # is shape-derived noise.
        record.pop("mass", None)
    for key, value in list(record.items()):
        if isinstance(value, float):
            record[key] = round(value, 4)
    return record


def norm_joint_details(details):
    """The joints of the prim, which are child prims of their own
    (doc/erhe/property_system.md section 4.17)."""
    out = []
    for joint in details.get("joints", []):
        record = {k: joint.get(k) for k in JOINT_FIELDS}
        for key, value in list(record.items()):
            if isinstance(value, float):
                record[key] = round(value, 4)
        record["type"] = "Joint"
        out.append(record)
    return sorted(out, key=lambda r: json.dumps(r, sort_keys=True))


def norm_animation(animation):
    return {
        "name":       animation.get("name"),
        "start_time": round(float(animation.get("start_time", 0.0)), 4),
        "end_time":   round(float(animation.get("end_time", 0.0)), 4),
        "channels":   sorted(
            (
                {
                    "target":        channel.get("target"),
                    "path":          channel.get("path"),
                    "interpolation": channel.get("interpolation"),
                    "keyframes":     channel.get("keyframes"),
                    "components":    channel.get("components"),
                }
                for channel in animation.get("channels", [])
            ),
            key=lambda c: json.dumps(c, sort_keys=True),
        ),
    }


NATIVE_GLTF_FLAG = 1 << 5  # erhe::property::Property_flags::native_gltf


def snapshot_scene(scene_name, material_names, detail_nodes):
    """Collect the diffable MCP-visible state of a scene."""
    snap = {}

    nodes = drop_library_prims(call("get_scene_nodes", {"scene_name": scene_name}).get("nodes", []))
    snap["nodes"] = sorted(normalize_import_roots(nodes), key=node_sort_key)

    materials = call("get_scene_materials", {"scene_name": scene_name}).get("materials", [])
    snap["materials"] = sorted(
        (
            {
                "name":       m.get("name"),
                "base_color": round_vec(m.get("base_color", [])),
                "metallic":   round(float(m.get("metallic", 0.0)), 4),
                "roughness":  round_vec(m.get("roughness", [])) if isinstance(m.get("roughness"), list) else round(float(m.get("roughness", 0.0)), 4),
                "emissive":   round_vec(m.get("emissive", [])),
            }
            for m in materials
            if m.get("name") in material_names
        ),
        key=lambda m: m["name"],
    )

    # A local value is an authored value (doc/erhe/property_system.md D32): a
    # material field nothing authored reports Value_source::default_value,
    # and a round trip must not turn it into a local one. Only the default
    # set is compared: a value a material's STYLE supplies still imports as
    # local, because the native glTF fields carry the styled material's
    # effective value (doc/plans/gltf_properties_extension.md). A local
    # value equal to the default of a property a native field carries
    # (Property_flags::native_gltf) is recorded apart: "the native field plus
    # the default elision" reconstructs it as a default (property_metadata.hpp).
    snap["material_default_sources"] = {}
    snap["material_authored_defaults"] = {}
    for material in materials:
        if material.get("name") not in material_names:
            continue
        properties = call("get_item_properties", {"item_id": material["id"]}).get("properties", [])
        snap["material_default_sources"][material["name"]] = sorted(
            p["name"] for p in properties if p.get("source") == "default"
        )
        snap["material_authored_defaults"][material["name"]] = sorted(
            p["name"] for p in properties
            if (p.get("source") == "local") and (p.get("local") == p.get("default")) and ((p.get("flags", 0) & NATIVE_GLTF_FLAG) != 0)
        )

    animations = call("get_scene_animations", {"scene_name": scene_name}).get("animations", [])
    snap["animations"] = sorted((norm_animation(a) for a in animations), key=lambda a: a["name"])

    brushes = scene_brushes_prepared(scene_name)
    snap["brushes"] = sorted(
        (
            {
                "name":         b.get("name"),
                "folder_path":  b.get("folder_path"),
                "facet_count":  b.get("facet_count"),
                "vertex_count": b.get("vertex_count"),
            }
            for b in brushes
        ),
        key=lambda b: json.dumps(b, sort_keys=True),
    )

    graph_meshes = call("get_graph_meshes", {"scene_name": scene_name}).get("graph_meshes", [])
    snap["graph_meshes"] = sorted(
        ({"name": g.get("name"), "has_bake": g.get("has_bake")} for g in graph_meshes),
        key=lambda g: g["name"],
    )
    graph_textures = call("get_graph_textures", {"scene_name": scene_name}).get("graph_textures", [])
    snap["graph_textures"] = sorted(
        ({"name": g.get("name"), "has_output": g.get("has_output")} for g in graph_textures),
        key=lambda g: g["name"],
    )

    snap["node_details"] = {}
    for node_name in detail_nodes:
        try:
            details = call("get_node_details", {"scene_name": scene_name, "node_name": node_name})
        except RuntimeError as error:
            snap["node_details"][node_name] = f"lookup failed: {error}"
            continue
        if isinstance(details, dict):
            snap["node_details"][node_name] = {
                "joints":  norm_joint_details(details),
                "physics": norm_physics_details(details),
            }
    return snap


def diff_json(loaded, original, path, mismatches, limit=40):
    """Every caller passes the reloaded state first and the original second;
    the messages name the sides the same way (`loaded != original`)."""
    if len(mismatches) >= limit:
        return
    if type(loaded) is not type(original):
        mismatches.append(f"{path}: type {type(loaded).__name__} != {type(original).__name__}")
        return
    if isinstance(loaded, dict):
        for key in sorted(set(loaded) | set(original)):
            if key not in loaded:
                mismatches.append(f"{path}.{key}: only in original")
            elif key not in original:
                mismatches.append(f"{path}.{key}: only in loaded")
            else:
                diff_json(loaded[key], original[key], f"{path}.{key}", mismatches, limit)
    elif isinstance(loaded, list):
        if len(loaded) != len(original):
            mismatches.append(f"{path}: length loaded {len(loaded)} != original {len(original)}")
            preview_loaded   = [e.get("name") if isinstance(e, dict) else e for e in loaded]
            preview_original = [e.get("name") if isinstance(e, dict) else e for e in original]
            only_loaded   = [x for x in preview_loaded if x not in preview_original]
            only_original = [x for x in preview_original if x not in preview_loaded]
            if only_loaded or only_original:
                mismatches.append(f"{path}: only-loaded={only_loaded[:6]} only-original={only_original[:6]}")
            return
        for index, (el, eo) in enumerate(zip(loaded, original)):
            label = el.get("name", index) if isinstance(el, dict) else index
            diff_json(el, eo, f"{path}[{label}]", mismatches, limit)
    else:
        if loaded != original:
            mismatches.append(f"{path}: loaded {loaded!r} != original {original!r}")


# --------------------------------------------------------------------------
# Screenshots
# --------------------------------------------------------------------------

def screenshot(path):
    call("capture_screenshot", {"path": str(path)})
    return pathlib.Path(path)


def png_statistics(path):
    """Return (stddev, mean) of the grayscale image, or None without PIL."""
    try:
        from PIL import Image, ImageStat
    except ImportError:
        return None
    with Image.open(path) as image:
        stat = ImageStat.Stat(image.convert("L"))
        return (stat.stddev[0], stat.mean[0])


def compare_screenshots(section, before_path, after_path):
    for label, path in (("before-save", before_path), ("after-load", after_path)):
        exists = pathlib.Path(path).is_file() and pathlib.Path(path).stat().st_size > 1000
        check(section, f"screenshot {label} written ({pathlib.Path(path).name})", exists)
        if not exists:
            return
    stats_before = png_statistics(before_path)
    if stats_before is None:
        skip(section, "screenshot content checks", "PIL not installed")
        return
    stats_after = png_statistics(after_path)
    check(section, "before-save screenshot shows content (not blank)", stats_before[0] > 2.0, f"stddev={stats_before[0]:.2f}")
    check(section, "after-load screenshot shows content (not blank)", stats_after[0] > 2.0, f"stddev={stats_after[0]:.2f}")
    try:
        from PIL import Image, ImageChops, ImageStat
        with Image.open(before_path) as image_a, Image.open(after_path) as image_b:
            small_a = image_a.convert("L").resize((64, 64))
            small_b = image_b.convert("L").resize((64, 64))
            diff_mean = ImageStat.Stat(ImageChops.difference(small_a, small_b)).mean[0]
        # Informational: the loaded scene opens its own viewport, so dock
        # layout differences make a pixel-exact comparison meaningless.
        print(f"       screenshot mean |before - after| (64x64 gray) = {diff_mean:.2f}")
    except ImportError:
        pass


# --------------------------------------------------------------------------
# Section 1-3: end-to-end round-trip
# --------------------------------------------------------------------------

E2E_GLB = pathlib.Path("res/editor/scenes/phase6_roundtrip.glb")
FOREIGN_GLB = pathlib.Path("res/editor/scenes/phase6_foreign.glb")
PREFAB_RESAVE_GLB = pathlib.Path("res/editor/scenes/phase6_prefab_resave.glb")
E2E_RESAVE_GLB = pathlib.Path("res/editor/scenes/phase6_roundtrip_resave.glb")
# Text .gltf: these legs also cover a save that writes its buffer to <stem>.bin.
R6_GLTF = pathlib.Path("res/editor/scenes/phase6_r6_reference.gltf")
R6_RESAVE_GLTF = pathlib.Path("res/editor/scenes/phase6_r6_reference_resave.gltf")
R6_BUFFERS = [R6_GLTF.with_suffix(".bin"), R6_RESAVE_GLTF.with_suffix(".bin")]
DECCER_GLB = "res/editor/assets/SM_Deccer_Cubes_Textured.glb"
RIGGED_GLB = "res/editor/assets/RiggedFigure/RiggedFigure.glb"
# The bone of RIGGED_GLB that carries the Ik.* values.
IK_BONE = "arm_joint_L_3"
# The joint-settings item whose name and folder-supplied axis value ride the
# ERHE_scene physics_joints entry, and the folder that supplies the value.
JOINT_SETTINGS_NAME = "P6 Hinge Settings"
JOINT_SETTINGS_FOLDER = "Physics Joints/P6 Hinges"

E2E_STATE = {}


def create_fresh_scene(section):
    before = scene_names()
    mutate("create_scene")
    added = wait_until(lambda: scene_names() - before)
    if added:
        return sorted(added)[0]
    check(section, "create_scene produced a new scene", False)
    return None


def section_build_scene():
    S = "build-scene"
    scene = create_fresh_scene(S)
    if scene is None:
        return
    E2E_STATE["scene"] = scene
    print(f"  (scene: {scene})")
    node_ids = {}

    # The fixture's dynamic bodies have no ground under them; the scene stays
    # stopped, so they stand where the file puts them in every snapshot.

    def block_shapes():
        # Shapes (geometry-normative meshes). "P6 Brush" doubles as the brush
        # library source; the physics pair keeps unique names so name-keyed
        # detail lookups stay unambiguous.
        box = mutate("create_shape", {
            "scene_name": scene, "shape": "box", "name": "P6 Box",
            "position": [0.0, 0.5, 0.0], "motion_mode": "dynamic",
        })
        check(S, "create_shape box", bool(box) and box.get("node_id") is not None, str(box))
        E2E_STATE["material"] = box.get("material") if box else None
        node_ids["P6 Box"] = box.get("node_id")
        sphere = mutate("create_shape", {
            "scene_name": scene, "shape": "uv_sphere", "name": "P6 Sphere",
            "position": [2.0, 0.5, 0.0], "motion_mode": "dynamic",
        })
        check(S, "create_shape uv_sphere", bool(sphere) and sphere.get("node_id") is not None, str(sphere))
        node_ids["P6 Sphere"] = sphere.get("node_id")
        torus = mutate("create_shape", {
            "scene_name": scene, "shape": "torus", "name": "P6 Torus",
            "position": [4.0, 0.5, 0.0], "motion_mode": "static",
        })
        check(S, "create_shape torus (static)", bool(torus) and torus.get("node_id") is not None, str(torus))
        node_ids["P6 Torus"] = torus.get("node_id")
        brush_src = mutate("create_shape", {
            "scene_name": scene, "shape": "box", "name": "P6 Brush", "add_brush": True,
            "position": [0.0, 0.5, -2.0], "motion_mode": "static", "size": [1.0, 0.5, 1.0],
        })
        check(S, "create_shape with add_brush", bool(brush_src) and brush_src.get("brush_id") is not None, str(brush_src))
        E2E_STATE["brush_id"] = brush_src.get("brush_id")

    def block_imports():
        # Imports: textured triangle soup (embedded images) + skinned/animated.
        imported = mutate("import_gltf", {"scene_name": scene, "path": DECCER_GLB})
        check(S, "import_gltf textured asset", bool(imported) and imported.get("imported"), str(imported))
        imported = mutate("import_gltf", {"scene_name": scene, "path": RIGGED_GLB})
        check(S, "import_gltf skinned+animated asset", bool(imported) and imported.get("imported"), str(imported))

    def block_physics():
        # Physics: a material carrying the serialized scalars (ERHE_scene
        # physics_materials), one body using it, join the two bodies.
        material = mutate("create_physics_material", {
            "scene_name": scene, "name": "Roundtrip rubber",
            "static_friction": 0.4, "dynamic_friction": 0.4, "restitution": 0.25,
            "linear_damping": 0.05, "angular_damping": 0.07, "wind_receptivity": 0.5, "density": 2.0,
        })
        check(S, "create_physics_material", bool(material) and material.get("created"), str(material))
        edited = mutate("edit_physics_body", {
            "scene_name": scene, "node_name": "P6 Box", "material_name": "Roundtrip rubber",
        })
        check(S, "edit_physics_body (material_name)", bool(edited) and "material_name" in edited.get("applied", []), str(edited))
        joint = mutate("create_joint", {
            "scene_name": scene, "node_name": "P6 Sphere", "connected_node_name": "P6 Box",
        })
        check(S, "create_joint", bool(joint) and joint.get("created"), str(joint))
        # A named joint-settings item under a folder that supplies one of its
        # axis values: what the ERHE_scene physics_joints entry carries
        # (doc/gltf_extensions/ERHE_scene.md). The KHR physicsJoints entry has
        # no name field and states effective values, so without that entry the
        # reload renames the item and bakes the folder's value in as a local.
        settings = mutate("create_physics_joint_settings", {"scene_name": scene, "name": JOINT_SETTINGS_NAME})
        check(S, "create_physics_joint_settings", bool(settings) and settings.get("created"), str(settings))
        E2E_STATE["joint_settings_id"] = settings.get("id") if settings else None
        scope = mutate("create_scope", {"scene_name": scene, "path": JOINT_SETTINGS_FOLDER})
        check(S, "joint settings folder created", bool(scope) and scope.get("scope_id") is not None, str(scope))
        moved = mutate("reparent_item", {
            "scene_name": scene, "item_id": E2E_STATE["joint_settings_id"], "parent_name": "P6 Hinges",
        })
        check(S, "joint settings moved into the folder", bool(moved) and moved.get("queued"), str(moved))
        supplied = mutate("set_item_property", {
            "scene_name": scene, "item_name": "P6 Hinges",
            "property": "Physics_joint_settings.rot_z_limit_max", "value": "0.5",
        })
        check(S, "the folder supplies rot_z_limit_max", bool(supplied) and supplied.get("after") == "0.5", str(supplied))
        limited = mutate("set_item_property", {
            "scene_name": scene, "item_id": E2E_STATE["joint_settings_id"],
            "property": "rot_z_limit", "value": "Limited",
        })
        check(S, "the settings item limits rot_z", bool(limited) and limited.get("after") == "Limited", str(limited))

    def block_brush_placement():
        placed = mutate("place_brush", {
            "scene_name": scene, "brush_id": E2E_STATE["brush_id"],
            "position": [-2.0, 0.5, 0.0], "motion_mode": "static",
        })
        check(S, "place_brush", bool(placed) and placed.get("node_id") is not None, str(placed))

    def block_layout():
        # A layout is the Layout value group of the node itself: setting the key
        # property Layout.type makes the node a layout node, and both the
        # container values and a child's hints ride ERHE_node properties.
        layout = mutate("set_item_property", {"scene_name": scene, "item_name": "P6 Torus", "property": "Layout.type", "value": "Grid"})
        check(S, "set Layout.type on the layout node", bool(layout) and layout.get("after") == "Grid", str(layout))
        gapped = mutate("set_item_property", {"scene_name": scene, "item_name": "P6 Torus", "property": "Layout.gap", "value": "0.25 0 0"})
        check(S, "set Layout.gap on the layout node", bool(gapped) and gapped.get("after") == "0.25 0 0", str(gapped))
        mutate("create_node", {
            "scene_name": scene, "name": "P6 Layout Child",
            "parent_node_name": "P6 Torus", "position": [4.0, 1.0, 0.0],
        })
        check(S, "layout child node created", wait_for_scene_node(scene, "P6 Layout Child"))
        # Per-child hints are Layout.* attached properties on the child (ERHE_node properties).
        aligned = mutate("set_item_property", {"scene_name": scene, "item_name": "P6 Layout Child", "property": "Layout.align_y", "value": "Stretch"})
        check(S, "set Layout.align_y on layout child", bool(aligned) and aligned.get("after") == "Stretch", str(aligned))
        spanned = mutate("set_item_property", {"scene_name": scene, "item_name": "P6 Layout Child", "property": "Layout.grid_span", "value": "2 1 1"})
        check(S, "set Layout.grid_span on layout child", bool(spanned) and spanned.get("after") == "2 1 1", str(spanned))

    def block_lod():
        # Level of detail control is the Lod value group of the node
        # (doc/erhe/property_system.md section 4.29): the key Lod.apply_lod
        # and the values ride ERHE_node properties.
        for name, value in LOD_VALUES.items():
            written = mutate("set_item_property", {"scene_name": scene, "item_name": "P6 Box", "property": name, "value": value})
            check(S, f"set {name} on P6 Box", bool(written) and written.get("after") == value, str(written))
        info = call("get_lod_info", {"scene_name": scene, "node_name": "P6 Box"})
        check(S, "P6 Box resolves to the forced record",
              isinstance(info, dict) and (info.get("lod", {}).get("mode") == "forced") and (info.get("lod", {}).get("forced_level") == 2),
              str(info.get("lod") if isinstance(info, dict) else info))

    def block_tags_locks():
        # Tags (ERHE_collections) + a locked node (ERHE_node flags).
        tagged = mutate("add_tags", {
            "scene_name": scene, "ids": [node_ids["P6 Box"], node_ids["P6 Sphere"]],
            "tags": ["phase6", "roundtrip"],
        })
        check(S, "add_tags", bool(tagged) and tagged.get("tagged_count") == 2, str(tagged))
        locked = mutate("lock_items", {"scene_name": scene, "ids": [node_ids["P6 Torus"]]})
        check(S, "lock_items", bool(locked) and locked.get("locked_count") == 1, str(locked))

    def block_animation():
        # Authored animation keys on top of the imported animation.
        animations = call("get_scene_animations", {"scene_name": scene}).get("animations", [])
        check(S, "imported animation present", len(animations) == 1, str([a.get("name") for a in animations]))
        if not animations:
            return
        animation_name = animations[0]["name"]
        E2E_STATE["animation"] = animation_name
        targeted = mutate("set_animation_target", {"scene_name": scene, "animation": animation_name})
        check(S, "set_animation_target", bool(targeted) and targeted.get("target") == animation_name, str(targeted))
        # A node of its own: the shapes carry bodies, and a node with a body takes no key.
        mutate("create_node", {"scene_name": scene, "name": "P6 Keyed", "position": [2.0, 2.0, 0.0]})
        check(S, "keyed node created", wait_for_scene_node(scene, "P6 Keyed"))
        keyed_a = mutate("animation_create_key", {"items": ["P6 Keyed"], "time": 0.0, "properties": ["translation", "rotation"]})
        keyed_b = mutate("animation_create_key", {"items": ["P6 Keyed"], "time": 0.5, "properties": ["translation", "rotation"]})
        check(S, "animation_create_key authored keys",
              bool(keyed_a) and keyed_a.get("channels_created") == 2 and bool(keyed_b) and len(keyed_b.get("items", [])) == 1,
              f"{keyed_a} / {keyed_b}")

    def block_graph_texture():
        # Graph texture bound to a material slot (ERHE_node_graphs material binding).
        created = mutate("create_graph_texture", {"scene_name": scene, "name": "P6 Tex"})
        check(S, "create_graph_texture", bool(created) and created.get("created"), str(created))
        perlin = mutate("texture_graph_add_node", {"type": "perlin"})
        output = mutate("texture_graph_add_node", {"type": "output"})
        connected = mutate("texture_graph_connect", {
            "source_node_id": perlin["id"], "source_slot": 0,
            "sink_node_id": output["id"], "sink_slot": 0,
        })
        check(S, "texture graph perlin->output", bool(connected) and connected.get("connected"), str(connected))
        bound = mutate("set_material_texture_source", {
            "scene_name": scene, "material_name": E2E_STATE.get("material"),
            "graph_texture": "P6 Tex", "slot": "base_color",
        })
        check(S, "set_material_texture_source", bool(bound) and bound.get("bound"), str(bound))

    def block_material():
        # Material fields that serialize through ERHE_material.
        edited = mutate("edit_material", {
            "scene_name": scene, "material_name": E2E_STATE.get("material"),
            "roughness": [0.3, 0.6], "bxdf_model": "anisotropic_brdf",
        })
        check(S, "edit_material anisotropic fields", bool(edited) and edited.get("changed"), str(edited))

    def block_graph_mesh():
        # Graph mesh bound to a scene node (ERHE_node_graphs node binding).
        created = mutate("create_graph_mesh", {"scene_name": scene, "name": "P6 GM"})
        check(S, "create_graph_mesh", bool(created) and created.get("created"), str(created))
        gm_box = mutate("geometry_graph_add_node", {"type": "mesh_box"})
        gm_out = mutate("geometry_graph_add_node", {"type": "output"})
        connected = mutate("geometry_graph_connect", {
            "source_node_id": gm_box["id"], "source_slot": 0,
            "sink_node_id": gm_out["id"], "sink_slot": 0,
        })
        check(S, "geometry graph box->output", bool(connected) and connected.get("connected"), str(connected))
        call("get_geometry_graph")  # evaluation barrier
        mutate("create_node", {"scene_name": scene, "name": "P6 GM Node", "position": [0.0, 2.0, 0.0]})
        check(S, "graph mesh carrier node created", wait_for_scene_node(scene, "P6 GM Node"))
        bound = mutate("set_node_graph_mesh", {"scene_name": scene, "node_name": "P6 GM Node", "graph_mesh": "P6 GM"})
        check(S, "set_node_graph_mesh", bool(bound) and bound.get("bound"), str(bound))
        check(S, "graph mesh bake materialized on the carrier", wait_for_mesh_child(scene, "P6 GM Node"))

    def block_light():
        # A light (ERHE_light) - create_scene scenes start with a camera only.
        light = mutate("create_light", {
            "scene_name": scene, "name": "P6 Light", "type": "point",
            "position": [0.0, 4.0, 0.0], "color": [1.0, 0.9, 0.8], "intensity": 20.0, "cast_shadow": True,
        })
        check(S, "create_light", bool(light) and light.get("node_id") is not None, str(light))
        check(S, "light node landed", wait_for_scene_node(scene, "P6 Light"))

    def block_resource_placement():
        # A resource is a prim of the scene tree and may sit under any prim
        # (doc/erhe/usd_compatibility_design.md C5); ERHE_scene library_folders
        # carries where. Three placements, one per shape the carrier can take:
        # a folder scope under the kind scope, a scope under an Xform, and a
        # Mesh that binds the material directly.
        folder = mutate("create_scope", {"scene_name": scene, "path": "Materials/P6 Metals"})
        check(S, "create_scope below the Materials scope", bool(folder) and folder.get("scope"), str(folder))
        for name in ("P6 Folder Material", "P6 Node Material", "P6 Mesh Material"):
            created = mutate("create_material", {"scene_name": scene, "name": name})
            check(S, f"create_material {name}", bool(created) and created.get("id") is not None, str(created))
        moved = mutate("reparent_item", {
            "scene_name": scene, "item_name": "P6 Folder Material", "parent_name": "Materials/P6 Metals",
        })
        check(S, "material moved into the folder scope", bool(moved) and moved.get("parent"), str(moved))
        # Every one of the three must be USED: the exporter is lazy and never
        # writes an unused library material (doc/editor/asset_manager.md).
        for shape_name, material_name in (
            ("P6 Folder Box", "P6 Folder Material"),
            ("P6 Node Box",   "P6 Node Material"),
        ):
            made = mutate("create_shape", {
                "scene_name": scene, "shape": "box", "name": shape_name,
                "position": [10.0, 0.5, 0.0], "motion_mode": "static",
            })
            check(S, f"create_shape {shape_name}", bool(made) and made.get("node_id") is not None, str(made))
            assigned = mutate("assign_mesh_material", {
                "scene_name": scene, "mesh_name": shape_name, "material_name": material_name,
            })
            check(S, f"{material_name} assigned to {shape_name}", bool(assigned), str(assigned))

        # A scope under an Xform: the Create-menu scope, then the material
        # under it.
        mutate("create_node", {"scene_name": scene, "name": "P6 Holder", "position": [6.0, 0.5, 0.0]})
        check(S, "resource holder node created", wait_for_scene_node(scene, "P6 Holder"))
        scoped = mutate("create_node", {"scene_name": scene, "name": "P6 Holder Scope", "prim_type": "Scope", "parent_node_name": "P6 Holder"})
        check(S, "scope under the holder created", bool(scoped) and scoped.get("node_id") is not None, str(scoped))
        moved = mutate("reparent_item", {
            "scene_name": scene, "item_name": "P6 Node Material", "parent_name": "P6 Holder Scope",
        })
        check(S, "material moved under the scope below an Xform", bool(moved) and moved.get("parent"), str(moved))

        # Directly under the Mesh that binds it.
        box = mutate("create_shape", {
            "scene_name": scene, "shape": "box", "name": "P6 Bound Box",
            "position": [8.0, 0.5, 0.0], "motion_mode": "static",
        })
        check(S, "create_shape for the bound material", bool(box) and box.get("node_id") is not None, str(box))
        assigned = mutate("assign_mesh_material", {
            "scene_name": scene, "mesh_name": "P6 Bound Box", "material_name": "P6 Mesh Material",
        })
        check(S, "material assigned to the mesh", bool(assigned), str(assigned))
        moved = mutate("reparent_item", {
            "scene_name": scene, "item_name": "P6 Mesh Material", "parent_name": "P6 Bound Box",
        })
        check(S, "material moved under the mesh that binds it", bool(moved) and moved.get("parent"), str(moved))

        E2E_STATE["resource_placements"] = {
            "P6 Folder Material": "P6 Metals",
            "P6 Node Material":   "P6 Holder Scope",
            "P6 Mesh Material":   "P6 Bound Box",
        }

    def block_rig():
        # Per-bone IK values as attached properties of the bone node itself
        # (doc/plans/rigging/ik_settings.md section 1): a pole target, a pole
        # angle and one limit. They ride ERHE_node.properties and
        # property_node_refs (ik_settings.md section 6).
        mutate("create_node", {"scene_name": scene, "name": "P6 IK Pole", "position": [0.0, 1.0, 2.0]})
        check(S, "IK pole node created", wait_for_scene_node(scene, "P6 IK Pole"))
        details = call("get_node_details", {"scene_name": scene, "node_name": IK_BONE})
        bone_item_id = details.get("id")
        check(S, "IK bone found", bone_item_id is not None, str(details))
        if bone_item_id is None:
            return
        poled = mutate("set_item_property", {"item_id": bone_item_id, "property": "Ik.pole_target", "value": "P6 IK Pole"})
        check(S, "set Ik.pole_target on the bone", bool(poled), str(poled))
        angled = mutate("set_item_property", {"item_id": bone_item_id, "property": "Ik.pole_angle", "value": 0.5})
        check(S, "set Ik.pole_angle on the bone", bool(angled), str(angled))
        limited = mutate("set_item_property", {"item_id": bone_item_id, "property": "Ik.limit_x", "value": True})
        check(S, "set Ik.limit_x on the bone", bool(limited), str(limited))

    guarded(S, "shapes block", block_shapes)
    guarded(S, "imports block", block_imports)
    guarded(S, "physics block", block_physics)
    guarded(S, "brush placement block", block_brush_placement)
    guarded(S, "layout block", block_layout)
    guarded(S, "lod block", block_lod)
    guarded(S, "tags/locks block", block_tags_locks)
    guarded(S, "animation block", block_animation)
    guarded(S, "rig block", block_rig)
    guarded(S, "graph texture block", block_graph_texture)
    guarded(S, "material block", block_material)
    guarded(S, "graph mesh block", block_graph_mesh)
    guarded(S, "light block", block_light)
    guarded(S, "resource placement block", block_resource_placement)


def section_save_and_validate():
    S = "save-validate"
    scene = E2E_STATE.get("scene")
    if scene is None:
        check(S, "scene available", False, "build-scene failed")
        return

    screenshot("logs/phase6_before.png")

    # Foreign-tool variant FIRST: without a prefab instance the asset stays
    # plain glTF 2.0 (stock viewers reject 2.1 / externalAssets).
    saved = wait_for_save(call, mutate("save_scene", {"scene_name": scene, "path": str(FOREIGN_GLB)}))
    check(S, "save_scene (foreign-tool variant, pre-prefab)", bool(saved) and saved.get("saved"), str(saved))
    if FOREIGN_GLB.is_file():
        foreign_doc = read_glb_json(FOREIGN_GLB)
        check(S, "foreign-tool variant is plain glTF 2.0",
              foreign_doc.get("asset", {}).get("version") == "2.0", str(foreign_doc.get("asset")))

    # External-asset prefab instance (glTF 2.1 files/externalAssets on save).
    # The prefab template loads asynchronously (async glTF asset loading,
    # commit 768113501): a first load of a file defers, so the tool reports
    # loading and the instance appears once the template lands. Both answers
    # are correct; wait for the instance either way.
    before_ids = {n.get("id") for n in call("get_scene_nodes", {"scene_name": scene}).get("nodes", [])}
    instantiated = mutate("instantiate_prefab", {"scene_name": scene, "path": DECCER_GLB, "position": [0.0, 0.0, -4.0]})
    check(S, "instantiate_prefab accepted", bool(instantiated) and instantiated.get("queued"), str(instantiated))
    check(S, "async prefab load drained", wait_for_async_idle())
    added = wait_until(lambda: [node for node in scene_nodes(scene) if node.get("id") not in before_ids])
    check(S, "prefab instance node present", bool(added), str(instantiated))

    saved = wait_for_save(call, mutate("save_scene", {"scene_name": scene, "path": str(E2E_GLB)}))
    check(S, "save_scene", bool(saved) and saved.get("saved"), str(saved))
    if not E2E_GLB.is_file():
        check(S, "saved file exists", False, str(E2E_GLB))
        return

    doc = validate_erhe_extensions(S, E2E_GLB, expect_all_extensions=True)
    E2E_STATE["doc"] = doc

    check(S, "asset is glTF 2.1 (external assets present)", doc.get("asset", {}).get("version") == "2.1", str(doc.get("asset")))
    check(S, "files + externalAssets arrays present",
          len(doc.get("files", [])) == 1 and len(doc.get("externalAssets", [])) == 1,
          f"files={len(doc.get('files', []))} externalAssets={len(doc.get('externalAssets', []))}")
    check(S, "embedded images survived import->save", len(doc.get("images", [])) == 5, f"images={len(doc.get('images', []))}")
    check(S, "skin exported", len(doc.get("skins", [])) == 1, f"skins={len(doc.get('skins', []))}")
    animations = doc.get("animations", [])
    check(S, "animation exported with authored channels",
          len(animations) == 1 and len(animations[0].get("channels", [])) == 59,
          f"animations={len(animations)} channels={[len(a.get('channels', [])) for a in animations]}")
    check(S, "KHR physics extensions declared",
          all(name in doc.get("extensionsUsed", []) for name in ["KHR_physics_rigid_bodies", "KHR_implicit_shapes"]),
          str(doc.get("extensionsUsed")))


def section_definitions_full_data():
    """R5 data-loss tripwire (asset-manager plan, step R5.1): every asset
    the scene DEFINES must appear in the saved glTF with its full payload,
    never as a name-only stub. Guards the R5 definition-vs-reference
    classification cliff: a migration bug that classifies definitions as
    references would save stubs instead of data - silent data loss on the
    next load. Written pre-R5 (must be green before any R5 change lands);
    stays green through R5/R6 because reference STUBS may only ever be
    written for assets defined in OTHER containers, which this scene has
    none of."""
    S = "definitions-full-data"
    doc = E2E_STATE.get("doc")
    if doc is None or not E2E_GLB.is_file():
        check(S, "prerequisites available", False, "save-validate failed")
        return

    accessors = doc.get("accessors", [])

    def accessor_count(index):
        if not isinstance(index, int) or not (0 <= index < len(accessors)):
            return 0
        return accessors[index].get("count", 0)

    # Materials: every exported material entry is a full definition. A
    # reference stub (R6 wire format, plan D5) is a name-only material
    # carrying ERHE_asset_reference; a definition always writes its PBR
    # block.
    materials = doc.get("materials", [])
    stub_like = [
        m.get("name") for m in materials
        if ("ERHE_asset_reference" in m.get("extensions", {})) or ("pbrMetallicRoughness" not in m)
    ]
    check(S, "every exported material is a full definition (no reference stubs)",
          len(materials) > 0 and not stub_like, f"materials={len(materials)} stub-like={stub_like}")

    # The material edited in build-scene: authored parameter VALUES are in
    # the wire (roughness [0.3, 0.6] -> pbr roughnessFactor + ERHE_material
    # roughness_y; bxdf_model anisotropic_brdf).
    edited_name = E2E_STATE.get("material")
    edited = next((m for m in materials if m.get("name") == edited_name), None)
    edited_erhe = (edited or {}).get("extensions", {}).get("ERHE_material", {})
    edited_pbr = (edited or {}).get("pbrMetallicRoughness", {})
    check(S, "edited material carries its authored parameter values",
          (edited is not None)
          and (edited_erhe.get("bxdf_model") == "anisotropic_brdf")
          and (abs(float(edited_pbr.get("roughnessFactor", -1.0)) - 0.3) < 1e-4)
          and (abs(float(edited_erhe.get("roughness_y", -1.0)) - 0.6) < 1e-4),
          f"material={edited_name!r} pbr={edited_pbr} erhe={edited_erhe}")

    # Brushes: every ERHE_brushes entry points at an extra mesh whose
    # geometry is actually present (primitives with POSITION data).
    brush_payloads = [p for (name, _w, p) in collect_erhe_payloads(doc) if name == "ERHE_brushes"]
    check(S, "ERHE_brushes payload present", len(brush_payloads) == 1, f"found {len(brush_payloads)}")
    brush_entries = brush_payloads[0].get("brushes", []) if brush_payloads else []
    meshes = doc.get("meshes", [])
    geometry_less = []
    for entry in brush_entries:
        mesh_index = entry.get("mesh")
        mesh = meshes[mesh_index] if isinstance(mesh_index, int) and (0 <= mesh_index < len(meshes)) else {}
        primitives = mesh.get("primitives", [])
        position_counts = [accessor_count(p.get("attributes", {}).get("POSITION")) for p in primitives]
        if (not primitives) or (not all(count > 0 for count in position_counts)):
            geometry_less.append(entry.get("name"))
    check(S, "every brush definition carries real geometry (POSITION data on its mesh)",
          len(brush_entries) > 0 and not geometry_less,
          f"entries={len(brush_entries)} geometry-less={geometry_less}")
    check(S, "authored brush 'P6 Brush' is among the brush definitions",
          any(entry.get("name") == "P6 Brush" for entry in brush_entries),
          str([entry.get("name") for entry in brush_entries]))

    # Animations: full sampler data (input/output accessors with keys),
    # not name-only entries.
    animations = doc.get("animations", [])
    hollow = []
    for animation in animations:
        samplers = animation.get("samplers", [])
        channels = animation.get("channels", [])
        samplers_have_data = all(
            (accessor_count(sampler.get("input")) > 0) and (accessor_count(sampler.get("output")) > 0)
            for sampler in samplers
        )
        if (not channels) or (not samplers) or (not samplers_have_data):
            hollow.append(animation.get("name"))
    check(S, "every animation definition carries sampler data",
          len(animations) > 0 and not hollow, f"animations={len(animations)} hollow={hollow}")


def section_reload_and_diff():
    S = "reload-diff"
    scene = E2E_STATE.get("scene")
    doc = E2E_STATE.get("doc")
    if scene is None or doc is None or not E2E_GLB.is_file():
        check(S, "prerequisites available", False, "save-validate failed")
        return

    # Targeting an animation applies it, and an applied clip holds its pose in
    # the animated value layer (doc/erhe/property_system.md D5) over the transform
    # the nodes authored. A save writes that authored base, so the live
    # snapshot has to be taken on the base too: stopping the player drops the
    # layer and puts every target back on what the file holds.
    if E2E_STATE.get("animation"):
        stopped = mutate("animation_playback", {"action": "stop"})
        check(S, "playback stopped before the snapshot", bool(stopped) and not stopped.get("playing", False), str(stopped))

    exported_materials = {m.get("name") for m in doc.get("materials", [])}
    detail_nodes = ["P6 Sphere", "P6 Torus", "P6 GM Node", "P6 Light", IK_BONE]
    original = snapshot_scene(scene, exported_materials, detail_nodes)

    queued = mutate("load_scene", {"path": str(E2E_GLB)})
    check(S, "load_scene queued", bool(queued) and queued.get("queued"), str(queued))
    loaded_scene = E2E_GLB.stem
    check(S, "loaded scene appears in list_scenes", wait_for_scene(loaded_scene))
    check(S, "graph mesh re-baked on load", wait_for_mesh_child(loaded_scene, "P6 GM Node"))

    loaded = snapshot_scene(loaded_scene, exported_materials, detail_nodes)
    # The authored values equal to their default load as defaults (D32).
    original["material_default_sources"] = {
        name: sorted(set(defaults) | set(original["material_authored_defaults"].get(name, [])))
        for name, defaults in original["material_default_sources"].items()
    }
    for key in ["nodes", "materials", "material_default_sources", "animations", "brushes", "graph_meshes", "graph_textures", "node_details"]:
        mismatches = []
        diff_json(loaded[key], original[key], key, mismatches)
        check(S, f"round-trip diff: {key} identical", not mismatches, f"{len(mismatches)} mismatches")
        for mismatch in mismatches[:10]:
            print(f"       {mismatch}")

    # Save -> load -> save writes every node transform bit for bit
    # (doc/erhe/gltf.md): Python's float() of the shortest-round-trip text is
    # the float's exact value, so == is a bit comparison.
    resaved = wait_for_save(call, mutate("save_scene", {"scene_name": loaded_scene, "path": str(E2E_RESAVE_GLB)}))
    check(S, "re-save of the reloaded scene", bool(resaved) and resaved.get("saved"), str(resaved))
    if E2E_RESAVE_GLB.is_file():
        def node_transforms(gltf_doc):
            return [
                (n.get("name"), n.get("translation"), n.get("rotation"), n.get("scale"), n.get("matrix"))
                for n in gltf_doc.get("nodes", [])
            ]
        first_transforms  = node_transforms(read_glb_json(E2E_GLB))
        second_transforms = node_transforms(read_glb_json(E2E_RESAVE_GLB))
        drifted = [
            f"{a} -> {b}" for a, b in zip(first_transforms, second_transforms) if a != b
        ]
        check(S, "re-save writes every node transform bit-identically",
              (len(first_transforms) > 0) and (len(first_transforms) == len(second_transforms)) and not drifted,
              f"{len(first_transforms)} vs {len(second_transforms)} nodes; first drift: {drifted[:1]}")

    # Resource placement (C5): every resource is back under the prim it was
    # saved under, and the mesh-bound one is still bound.
    placements = E2E_STATE.get("resource_placements", {})
    if placements:
        loaded_nodes = call("get_scene_nodes", {"scene_name": loaded_scene}).get("nodes", [])
        by_name = {n.get("name"): n for n in loaded_nodes}
        for material_name, parent_name in placements.items():
            entry = by_name.get(material_name)
            check(S, f"resource '{material_name}' reloaded under '{parent_name}'",
                  (entry is not None) and (entry.get("parent") == parent_name),
                  str(entry))
        bound_box = call("get_node_details", {"scene_name": loaded_scene, "node_name": "P6 Bound Box"})
        bound_materials = json.dumps(bound_box)
        check(S, "the mesh-bound resource is still bound after reload",
              "P6 Mesh Material" in bound_materials, bound_materials[:200])

    # The ERHE_scene physics_joints entry (J14 of the property system's
    # section 4.22): the joint-settings item comes back under its own name
    # instead of "Physics joint <i>", and the axis value its folder supplies
    # is supplied by the folder again rather than baked in as a local value.
    settings = [
        entry for entry in call("get_physics_items", {"scene_name": loaded_scene}).get("physics_joint_settings", [])
        if entry.get("name") == JOINT_SETTINGS_NAME
    ]
    check(S, "the joint-settings item keeps its name across the reload", len(settings) == 1, str(settings))
    if len(settings) == 1:
        properties = {
            entry.get("name"): entry
            for entry in call("get_item_properties", {"scene_name": loaded_scene, "item_id": settings[0]["id"]}).get("properties", [])
        }
        own = properties.get("rot_z_limit", {})
        check(S, "the settings item's own rot_z_limit is local after the reload",
              (own.get("value") == "Limited") and (own.get("source") == "local"), str(own))
        supplied = properties.get("rot_z_limit_max", {})
        check(S, "the folder still supplies rot_z_limit_max after the reload",
              (supplied.get("value") == "0.5") and (supplied.get("source") == "inherited"), str(supplied))

    # The Lod group's values (ERHE_node properties) come back as local values
    # of the node, and the node resolves to the same effective record.
    lod_properties = {
        entry.get("name"): entry
        for entry in call("get_item_properties", {"scene_name": loaded_scene, "item_name": "P6 Box"}).get("properties", [])
        if entry.get("name", "").startswith("Lod.")
    }
    for name, value in LOD_VALUES.items():
        entry = lod_properties.get(name, {})
        check(S, f"{name} survives the reload as a local value",
              (entry.get("value") == value) and (entry.get("source") == "local"), str(entry))
    lod_info = call("get_lod_info", {"scene_name": loaded_scene, "node_name": "P6 Box"})
    check(S, "P6 Box resolves to the same Lod record after the reload",
          isinstance(lod_info, dict) and (lod_info.get("lod", {}).get("mode") == "forced") and (lod_info.get("lod", {}).get("forced_level") == 2) and (lod_info.get("lod", {}).get("bias") == 1),
          str(lod_info.get("lod") if isinstance(lod_info, dict) else lod_info))

    screenshot("logs/phase6_after.png")
    compare_screenshots(S, "logs/phase6_before.png", "logs/phase6_after.png")


def ik_bone_state(scene_name):
    """The bone's Ik.* values, with the pole reference resolved in `scene_name`.

    `pole_is_own_pole` is what matters for the pole: the reference must name
    THIS scene's copy of the pole node, not a same-named node of another
    open scene (doc/plans/rigging/pole_target.md R24, R25).
    """
    details = call("get_node_details", {"scene_name": scene_name, "node_name": IK_BONE})
    bone_item_id = details.get("id")
    if bone_item_id is None:
        return None
    by_name = {
        entry.get("name"): entry
        for entry in call("get_item_properties", {"item_id": bone_item_id}).get("properties", [])
    }
    pole = call("get_node_details", {"scene_name": scene_name, "node_name": "P6 IK Pole"})
    reference_id = by_name.get("Ik.pole_target", {}).get("reference_id")
    return {
        "pole_is_own_pole": (reference_id is not None) and (reference_id == pole.get("id")),
        "pole_reference":   reference_id,
        "own_pole":         pole.get("id"),
        # get_item_properties reports values in their D16 text form.
        "pole_angle":       by_name.get("Ik.pole_angle", {}).get("value"),
        "limit_x":          by_name.get("Ik.limit_x", {}).get("value"),
    }


def ik_values_kept(state):
    """The Ik.* values the rig block authored, read back from their text."""
    try:
        angle_kept = abs(float(state["pole_angle"]) - 0.5) < 1.0e-6
    except (TypeError, ValueError):
        angle_kept = False
    return {"limit_x": str(state["limit_x"]).lower() == "true", "pole_angle": angle_kept}


def section_rig_reload():
    """P8: the bone's Ik.* values and its pole survive both reload forms.

    (a) save + load_scene, where the file's nodes sit in the scene root's
    place, and (b) import of the same file into another scene, where they
    sit below an import root - the pole reference has to land on the
    imported copy either way.
    """
    S = "rig-reload"
    if not E2E_GLB.is_file():
        check(S, "prerequisites available", False, "save-validate failed")
        return
    loaded_scene = E2E_GLB.stem
    if not wait_for_scene(loaded_scene):
        check(S, "re-opened scene available", False, loaded_scene)
        return

    opened = ik_bone_state(loaded_scene)
    check(S, "re-opened bone found", opened is not None, str(opened))
    if opened is not None:
        kept = ik_values_kept(opened)
        check(S, "re-opened bone keeps Ik.limit_x", kept["limit_x"], str(opened))
        check(S, "re-opened bone keeps Ik.pole_angle", kept["pole_angle"], str(opened))
        check(S, "re-opened bone's pole names the re-opened pole node", opened["pole_is_own_pole"], str(opened))

    importing = create_fresh_scene(S)
    if importing is None:
        return
    imported = mutate("import_gltf", {"scene_name": importing, "path": str(E2E_GLB)})
    check(S, "import_gltf of the saved scene", bool(imported) and imported.get("imported"), str(imported))
    check(S, "imported bone appears", wait_for_scene_node(importing, IK_BONE))
    state = ik_bone_state(importing)
    check(S, "imported bone found", state is not None, str(state))
    if state is not None:
        kept = ik_values_kept(state)
        check(S, "imported bone keeps Ik.limit_x", kept["limit_x"], str(state))
        check(S, "imported bone keeps Ik.pole_angle", kept["pole_angle"], str(state))
        check(S, "imported bone's pole names the imported pole node", state["pole_is_own_pole"], str(state))
    mutate("close_scene", {"scene_name": importing})


# --------------------------------------------------------------------------
# Section 3b: R6 asset references (ERHE_asset_reference wire format)
# --------------------------------------------------------------------------

def wait_for_scene_gone(scene_name):
    return wait_until(lambda: scene_name not in scene_names())


def section_asset_references():
    """R6 wire format (asset-manager plan phase R6 / design D5): a scene
    using another container's material saves a name-only proxy carrying
    ERHE_asset_reference {file, uid} plus a glTF 2.1 files entry; loading
    resolves the proxy through the Asset_manager to THE container object
    (open-scene and loaded-container directions both); a missing container
    falls back to the stub while KEEPING the key across re-save, and
    resolves again once the container returns."""
    S = "asset-references"
    if not E2E_GLB.is_file():
        check(S, "container scene file available", False, "save-validate failed")
        return
    # reload-diff left the saved scene OPEN, path-bound to E2E_GLB - the
    # cross-scene source whose make_key produces durable file-scope keys.
    container_scene = E2E_GLB.stem
    material_name = E2E_STATE.get("material")
    materials = call("get_scene_materials", {"scene_name": container_scene}).get("materials", [])
    source = next((m for m in materials if m.get("name") == material_name), None)
    if not check(S, "container scene provides the source material", source is not None,
                 f"scene={container_scene} material={material_name!r}"):
        return
    source_id = source["id"]

    # Reference scene: a fresh scene whose only tie to the container is the
    # cross-scene material on one shape (register_mesh lists it as a
    # reference entry carrying a file-scope key).
    scene = create_fresh_scene(S)
    if scene is None:
        return
    created = mutate("create_shape", {
        "scene_name": scene, "shape": "box", "name": "R6 Box",
        "material_id": source_id, "motion_mode": "static",
    })
    check(S, "create_shape with the container material", created is None or bool(created), str(created))

    saved = wait_for_save(call, mutate("save_scene", {"scene_name": scene, "path": str(R6_GLTF)}))
    check(S, "save_scene", bool(saved) and saved.get("saved"), str(saved))
    if not R6_GLTF.is_file():
        check(S, "saved reference file exists", False, str(R6_GLTF))
        return
    doc = read_glb_json(R6_GLTF)
    buffer_uris = [b.get("uri") for b in doc.get("buffers", [])]
    check(S, "text .gltf save writes its buffer file next to it",
          buffer_uris == [R6_BUFFERS[0].name] and R6_BUFFERS[0].is_file(), str(buffer_uris))
    proxy = next(
        (m for m in doc.get("materials", [])
         if (m.get("name") == material_name) and ("ERHE_asset_reference" in m.get("extensions", {}))),
        None,
    )
    check(S, "referenced material saved as an ERHE_asset_reference proxy", proxy is not None,
          str([(m.get("name"), sorted(m.get("extensions", {}))) for m in doc.get("materials", [])]))
    reference = (proxy or {}).get("extensions", {}).get("ERHE_asset_reference", {})
    uid = reference.get("uid")
    if proxy is not None:
        # The serializer writes an empty pbrMetallicRoughness object for a
        # default material - equivalent to absent; only real data fails.
        check(S, "proxy is a name-only stub (no PBR data, no ERHE_material, no uid property)",
              (not proxy.get("pbrMetallicRoughness")) and ("ERHE_material" not in proxy.get("extensions", {})) and ("uid" not in proxy),
              str(proxy))
        file_index = reference.get("file")
        files = doc.get("files", [])
        file_ok = isinstance(file_index, int) and (0 <= file_index < len(files))
        check(S, "proxy file index resolves to a files entry", file_ok, str(reference))
        if file_ok:
            uri = files[file_index].get("uri", "")
            check(S, "files entry names the container", pathlib.Path(uri).name == E2E_GLB.name, uri)
        check(S, "proxy carries the target uid", isinstance(uid, str) and bool(uid), str(reference))
        check(S, "asset declares glTF 2.1 (files array present)",
              doc.get("asset", {}).get("version") == "2.1", str(doc.get("asset")))
        check(S, "ERHE_asset_reference declared in extensionsUsed",
              "ERHE_asset_reference" in doc.get("extensionsUsed", []), str(doc.get("extensionsUsed")))

    # Resolve leg, open-scene direction: reload the reference scene while the
    # container is OPEN as a scene - the proxy resolves to THE scene's object.
    mutate("close_scene", {"scene_name": scene})
    check(S, "reference scene closed", wait_for_scene_gone(scene))
    mutate("load_scene", {"path": str(R6_GLTF)})
    loaded_scene = R6_GLTF.stem
    check(S, "reference scene reloaded", wait_for_scene(loaded_scene))
    loaded_materials = call("get_scene_materials", {"scene_name": loaded_scene}).get("materials", [])
    loaded = next((m for m in loaded_materials if m.get("name") == material_name), None)
    check(S, "proxy resolved to THE open container scene's object (same item id)",
          (loaded is not None) and (loaded.get("id") == source_id),
          f"source id={source_id} loaded={loaded}")

    # Missing-container negative: hide the container file - the stub is kept
    # and the key survives a re-save (never silently dropped).
    mutate("close_scene", {"scene_name": loaded_scene})
    check(S, "loaded reference scene closed", wait_for_scene_gone(loaded_scene))
    mutate("clear_undo_history")  # undo entries pin assets and would refuse the courtesy unload
    mutate("close_scene", {"scene_name": container_scene})
    check(S, "container scene closed", wait_for_scene_gone(container_scene))
    hidden = E2E_GLB.with_suffix(".hidden")
    E2E_GLB.rename(hidden)
    try:
        mutate("load_scene", {"path": str(R6_GLTF)})
        check(S, "reference scene loads with the container missing", wait_for_scene(loaded_scene))
        stub_materials = call("get_scene_materials", {"scene_name": loaded_scene}).get("materials", [])
        stub = next((m for m in stub_materials if m.get("name") == material_name), None)
        check(S, "stub fallback material present (a new object, not the container's)",
              (stub is not None) and (stub.get("id") != source_id), f"source id={source_id} stub={stub}")
        saved = wait_for_save(call, mutate("save_scene", {"scene_name": loaded_scene, "path": str(R6_RESAVE_GLTF)}))
        check(S, "re-save with the container missing", bool(saved) and saved.get("saved"), str(saved))
        re_doc = read_glb_json(R6_RESAVE_GLTF) if R6_RESAVE_GLTF.is_file() else {}
        re_proxy = next(
            (m for m in re_doc.get("materials", [])
             if (m.get("name") == material_name) and ("ERHE_asset_reference" in m.get("extensions", {}))),
            None,
        )
        re_reference = (re_proxy or {}).get("extensions", {}).get("ERHE_asset_reference", {})
        check(S, "asset key survives the re-save (proxy + uid intact)",
              (re_proxy is not None) and (re_reference.get("uid") == uid),
              f"expected uid={uid!r} got={re_reference}")
        mutate("close_scene", {"scene_name": loaded_scene})
        check(S, "stub scene closed", wait_for_scene_gone(loaded_scene))
    finally:
        hidden.rename(E2E_GLB)

    # Restore leg, loaded-container direction: with the container back (and
    # no scene open on that path), the re-saved file resolves by LOADING the
    # container; a direct acquire of the same key returns the same object.
    mutate("load_scene", {"path": str(R6_RESAVE_GLTF)})
    resaved_scene = R6_RESAVE_GLTF.stem
    check(S, "re-saved reference scene loads after restore", wait_for_scene(resaved_scene))
    resolved_materials = call("get_scene_materials", {"scene_name": resaved_scene}).get("materials", [])
    resolved = next((m for m in resolved_materials if m.get("name") == material_name), None)
    hold = None
    if (resolved is not None) and uid:
        hold = call("acquire_asset", {
            "hold_name": "r6-verify", "scope": "file", "type": "material",
            "path": str(E2E_GLB), "uid": uid,
        })
    check(S, "proxy resolves against the loaded container (same object as a direct acquire)",
          (resolved is not None) and (hold is not None) and (hold.get("item_id") == resolved.get("id")),
          f"resolved={resolved} hold={hold}")
    if hold is not None:
        call("release_asset", {"hold_name": "r6-verify"})
    mutate("close_scene", {"scene_name": resaved_scene})
    check(S, "restored reference scene closed", wait_for_scene_gone(resaved_scene))


STATIC_COMPOUND_GLTF = pathlib.Path("res/editor/scenes/phase6_static_compound.gltf")
STATIC_COMPOUND_RESAVE_GLTF = pathlib.Path("res/editor/scenes/phase6_static_compound_resave.gltf")
STATIC_COMPOUND_BUFFERS = [path.with_suffix(".bin") for path in (STATIC_COMPOUND_GLTF, STATIC_COMPOUND_RESAVE_GLTF)]


def section_static_compound_fold():
    """An erhe static body whose compound the save put on synthesized collider child nodes (two offset 1 m boxes)
    loads back as one body on its node, the carriers folded in and removed, and a re-save writes the same two carriers
    (doc/erhe/khr_physics_rigid_bodies_support.md)."""
    S = "static-compound"
    erhe_node = {"ERHE_node": {"flags": ["show_in_ui", "content", "id", "expand"], "properties": {"Node_physics.motion_mode": "Static"}}}
    document = {
        "asset": {"version": "2.0"},
        "extensionsUsed": ["KHR_implicit_shapes", "KHR_physics_rigid_bodies", "ERHE_node", "ERHE_scene"],
        "extensions": {"KHR_implicit_shapes": {"shapes": [{"type": "box", "box": {"size": [1.0, 1.0, 1.0]}},
                                                          {"type": "box", "box": {"size": [1.0, 1.0, 1.0]}}]}},
        "nodes": [
            {"name": "Static pair", "children": [1, 2], "extensions": erhe_node},
            {"name": "Static pair_collider_0", "translation": [-1.0, 0.5, 0.0],
             "extensions": {"KHR_physics_rigid_bodies": {"collider": {"geometry": {"shape": 0}}}}},
            {"name": "Static pair_collider_1", "translation": [1.0, 0.5, 0.0],
             "extensions": {"KHR_physics_rigid_bodies": {"collider": {"geometry": {"shape": 1}}}}},
        ],
        "scene": 0,
        "scenes": [{"nodes": [0], "extensions": {"ERHE_scene": {"enable_physics": True, "properties": {}}}}],
    }
    STATIC_COMPOUND_GLTF.write_text(json.dumps(document, indent=2), encoding="utf-8")

    def loaded_state(path):
        mutate("load_scene", {"path": str(path)})
        scene = path.stem
        if not wait_for_scene(scene):
            return scene, None, {}
        wait_for_async_idle()
        names = [n.get("name") for n in call("get_scene_nodes", {"scene_name": scene}).get("nodes", [])]
        details = call("get_node_details", {"scene_name": scene, "node_name": "Static pair"}) if "Static pair" in names else {}
        return scene, names, details.get("physics") or {}

    # The backend defines the mass reported for a static body.
    def has_folded_body(names, physics):
        return ((names is not None) and ("Static pair" in names) and
                not any("_collider_" in (name or "") for name in names) and
                (physics.get("motion_mode") == "static") and
                ("compound_shape(" in physics.get("body_shape_base", "")))

    scene, names, physics = loaded_state(STATIC_COMPOUND_GLTF)
    check(S, "the two collider carriers fold into one live static compound body",
          has_folded_body(names, physics), f"nodes {names} physics {physics}")
    saved = wait_for_save(call, mutate("save_scene", {"scene_name": scene, "path": str(STATIC_COMPOUND_RESAVE_GLTF)}))
    check(S, "save_scene", bool(saved) and saved.get("saved"), str(saved))
    resaved = read_glb_json(STATIC_COMPOUND_RESAVE_GLTF) if STATIC_COMPOUND_RESAVE_GLTF.is_file() else {}
    shapes = resaved.get("extensions", {}).get("KHR_implicit_shapes", {}).get("shapes", [])
    carriers = []
    for node in resaved.get("nodes", []):
        name = node.get("name", "")
        if "_collider_" not in name:
            continue
        collider = node.get("extensions", {}).get("KHR_physics_rigid_bodies", {}).get("collider", {})
        shape_index = collider.get("geometry", {}).get("shape", -1)
        shape = shapes[shape_index] if 0 <= shape_index < len(shapes) else None
        carriers.append((name, node.get("translation"), shape))
    expected_carriers = [
        ("Static pair_collider_0", [-1.0, 0.5, 0.0], {"type": "box", "box": {"size": [1.0, 1.0, 1.0]}}),
        ("Static pair_collider_1", [1.0, 0.5, 0.0], {"type": "box", "box": {"size": [1.0, 1.0, 1.0]}}),
    ]
    check(S, "the re-save writes both box carriers with their original offsets and sizes",
          sorted(carriers, key=lambda carrier: carrier[0]) == expected_carriers, str(carriers))
    mutate("close_scene", {"scene_name": scene})
    check(S, "scene closed", wait_for_scene_gone(scene))
    scene, names, reloaded_physics = loaded_state(STATIC_COMPOUND_RESAVE_GLTF)
    check(S, "the re-saved file folds into the same live static compound body",
          has_folded_body(names, reloaded_physics) and (reloaded_physics.get("body_shape_base") == physics.get("body_shape_base")),
          f"nodes {names} physics {reloaded_physics}")
    mutate("close_scene", {"scene_name": scene})
    check(S, "re-saved scene closed", wait_for_scene_gone(scene))

# --------------------------------------------------------------------------
# Section 4: prefab scene round-trip (user scene, skipped when absent)
# --------------------------------------------------------------------------

def section_prefab_scene():
    S = "prefab-scene"
    source = pathlib.Path("res/editor/scenes/Prefab test.glb")
    if not source.is_file():
        skip(S, "prefab scene round-trip", f"{source} not present (untracked user scene)")
        return

    queued = mutate("load_scene", {"path": str(source)})
    check(S, "load_scene queued", bool(queued) and queued.get("queued"), str(queued))
    scene = source.stem
    check(S, "prefab scene appears in list_scenes", wait_for_scene(scene))

    source_doc = read_glb_json(source)
    exported_materials = {m.get("name") for m in source_doc.get("materials", [])}
    original = snapshot_scene(scene, exported_materials, [])

    saved = wait_for_save(call, mutate("save_scene", {"scene_name": scene, "path": str(PREFAB_RESAVE_GLB)}))
    check(S, "save_scene (resave)", bool(saved) and saved.get("saved"), str(saved))
    if not PREFAB_RESAVE_GLB.is_file():
        return
    resaved_doc = validate_erhe_extensions(S, PREFAB_RESAVE_GLB, expect_all_extensions=False)

    def external_asset_summary(doc):
        files = [f.get("uri") for f in doc.get("files", [])]
        assets = [(a.get("name"), a.get("file")) for a in doc.get("externalAssets", [])]
        return {"files": files, "externalAssets": assets}

    check(S, "files / externalAssets preserved on resave",
          external_asset_summary(source_doc) == external_asset_summary(resaved_doc),
          f"{external_asset_summary(source_doc)} != {external_asset_summary(resaved_doc)}")

    queued = mutate("load_scene", {"path": str(PREFAB_RESAVE_GLB)})
    check(S, "resaved scene load queued", bool(queued) and queued.get("queued"), str(queued))
    reloaded_scene = PREFAB_RESAVE_GLB.stem
    check(S, "resaved scene appears in list_scenes", wait_for_scene(reloaded_scene))

    reloaded = snapshot_scene(reloaded_scene, exported_materials, [])
    for key in ["nodes", "materials", "brushes"]:
        mismatches = []
        diff_json(reloaded[key], original[key], key, mismatches)
        check(S, f"prefab round-trip diff: {key} identical", not mismatches, f"{len(mismatches)} mismatches")
        for mismatch in mismatches[:10]:
            print(f"       {mismatch}")



# --------------------------------------------------------------------------
# Section 5: foreign tools (Khronos validator, Blender)
# --------------------------------------------------------------------------

def find_gltf_validator(explicit):
    for candidate in [explicit, os.environ.get("ERHE_GLTF_VALIDATOR"), shutil.which("gltf_validator")]:
        if candidate and pathlib.Path(candidate).is_file():
            return candidate
    return None


def find_blender(explicit):
    candidates = [explicit, os.environ.get("ERHE_BLENDER"), shutil.which("blender")]
    program_files = os.environ.get("ProgramFiles", r"C:\Program Files")
    candidates += sorted(glob.glob(os.path.join(program_files, "Blender Foundation", "*", "blender.exe")), reverse=True)
    for candidate in candidates:
        if candidate and pathlib.Path(candidate).is_file():
            return candidate
    return None


def run_khronos_validator(section, validator, glb_path):
    with tempfile.TemporaryDirectory() as tmp:
        result = subprocess.run(
            [validator, "-o", "-a", str(glb_path.resolve())],
            capture_output=True, text=True, timeout=600, cwd=tmp,
        )
        report = None
        try:
            report = json.loads(result.stdout)
        except json.JSONDecodeError:
            report_file = pathlib.Path(tmp) / (glb_path.name + ".report.json")
            if report_file.is_file():
                report = json.loads(report_file.read_text(encoding="utf-8"))
    if report is None:
        check(section, f"validator produced a report for {glb_path.name}", False,
              f"exit={result.returncode} stdout={result.stdout[:200]} stderr={result.stderr[:200]}")
        return
    issues = report.get("issues", {})
    errors = issues.get("numErrors", -1)
    warnings = issues.get("numWarnings", -1)
    check(section, f"Khronos validator: {glb_path.name} has 0 errors", errors == 0,
          f"errors={errors} warnings={warnings} messages={[m.get('code') for m in issues.get('messages', [])[:8]]}")
    print(f"       validator: errors={errors} warnings={warnings} infos={issues.get('numInfos')} hints={issues.get('numHints')}")


BLENDER_RENDER_SCRIPT = r"""
import sys
import bpy
import mathutils

argv = sys.argv[sys.argv.index("--") + 1:]
glb_path, png_path = argv

bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.gltf(filepath=glb_path)
mesh_objects = [o for o in bpy.data.objects if o.type == "MESH"]
print("BLENDER_IMPORT_OK objects=%d meshes=%d" % (len(bpy.data.objects), len(mesh_objects)))
assert mesh_objects, "no mesh objects imported"

corners = []
for obj in mesh_objects:
    for corner in obj.bound_box:
        corners.append(obj.matrix_world @ mathutils.Vector(corner))
minimum = mathutils.Vector((min(c[i] for c in corners) for i in range(3)))
maximum = mathutils.Vector((max(c[i] for c in corners) for i in range(3)))
center = (minimum + maximum) * 0.5
diagonal = max((maximum - minimum).length, 1.0)

camera_data = bpy.data.cameras.new("VerifyCamera")
camera = bpy.data.objects.new("VerifyCamera", camera_data)
bpy.context.scene.collection.objects.link(camera)
camera.location = center + mathutils.Vector((1.0, -1.0, 0.6)).normalized() * diagonal * 1.6
direction = center - camera.location
camera.rotation_euler = direction.to_track_quat("-Z", "Y").to_euler()
camera_data.clip_end = diagonal * 10.0
bpy.context.scene.camera = camera

scene = bpy.context.scene
scene.render.engine = "BLENDER_WORKBENCH"
scene.render.resolution_x = 640
scene.render.resolution_y = 480
scene.render.filepath = png_path
bpy.ops.render.render(write_still=True)
print("BLENDER_RENDER_OK")
"""


def run_blender_check(section, blender, glb_path):
    render_png = pathlib.Path("logs/phase6_blender_render.png").resolve()
    with tempfile.TemporaryDirectory() as tmp:
        script_path = pathlib.Path(tmp) / "blender_render.py"
        script_path.write_text(BLENDER_RENDER_SCRIPT, encoding="utf-8")
        result = subprocess.run(
            [blender, "--background", "--factory-startup", "--python", str(script_path),
             "--", str(glb_path.resolve()), str(render_png)],
            capture_output=True, text=True, timeout=600,
        )
    imported = "BLENDER_IMPORT_OK" in result.stdout
    rendered = "BLENDER_RENDER_OK" in result.stdout and render_png.is_file()
    check(section, f"Blender imports {glb_path.name} (stock glTF importer)", imported,
          f"exit={result.returncode} tail={result.stdout[-300:]} err={result.stderr[-200:]}")
    check(section, "Blender renders the imported scene", rendered, f"exit={result.returncode}")
    if rendered:
        stats = png_statistics(render_png)
        if stats is not None:
            check(section, "Blender render shows content (not blank)", stats[0] > 2.0, f"stddev={stats[0]:.2f}")
        print(f"       render: {render_png}")


def section_foreign_tools(gltf_validator_arg, blender_arg):
    S = "foreign-tools"
    if not FOREIGN_GLB.is_file():
        check(S, "saved scene available", False, "save-validate failed")
        return

    validator = find_gltf_validator(gltf_validator_arg)
    if validator is None:
        skip(S, "Khronos glTF validator", "not found (pass --gltf-validator or set ERHE_GLTF_VALIDATOR; "
             "download from github.com/KhronosGroup/glTF-Validator releases)")
    else:
        run_khronos_validator(S, validator, FOREIGN_GLB)
        if E2E_GLB.is_file():
            # The full scene is glTF 2.1 (externalAssets): version and
            # files/externalAssets warnings are expected, errors are not.
            run_khronos_validator(S, validator, E2E_GLB)

    # Blender's stock importer requires glTF 2.0: run it on the
    # prefab-free variant.
    blender = find_blender(blender_arg)
    if blender is None:
        skip(S, "Blender import+render", "not found (pass --blender or set ERHE_BLENDER)")
    else:
        run_blender_check(S, blender, FOREIGN_GLB)


# --------------------------------------------------------------------------
# Section 6: USD round trip (doc/erhe/usd_compatibility_design.md E3)
# --------------------------------------------------------------------------

USD_DATA_DIR   = pathlib.Path("src/erhe/usd/test/data")
USD_SAVE_DIR   = pathlib.Path("logs")
USD_ARTIFACTS  = []


def find_usdchecker(explicit):
    for candidate in [explicit, os.environ.get("ERHE_USDCHECKER")]:
        if candidate and pathlib.Path(candidate).is_file():
            return candidate
    return shutil.which("usdchecker")


def usd_support_available():
    """False when the editor was built with ERHE_USD_LIBRARY=none: the tool
    is listed in every build and answers with that error."""
    try:
        answer = call("describe_usd_file", {"path": str(USD_DATA_DIR / "cube.usda")})
    except RuntimeError as error:
        return "USD support not built" not in str(error)
    return "USD support not built" not in str(answer)


def usd_snapshot(scene_name):
    """The authored prims and resources of a USD-backed scene as reported by MCP."""
    snap = {}
    nodes = call("get_scene_nodes", {"scene_name": scene_name}).get("nodes", [])
    graph_ids = {node["id"] for node in nodes if node["type"] == "Graph_texture"}
    # A graph's generated textures can appear as children as soon as its bake finishes.
    nodes = [node for node in nodes if node["type"] != "Texture" or node.get("parent_id") not in graph_ids]
    snap["nodes"] = sorted(normalize_import_roots(nodes), key=node_sort_key)

    materials = call("get_scene_materials", {"scene_name": scene_name}).get("materials", [])
    snap["materials"] = sorted(
        (
            {
                "name":       m.get("name"),
                "base_color": round_vec(m.get("base_color", [])),
                "metallic":   round(float(m.get("metallic", 0.0)), 4),
                "emissive":   round_vec(m.get("emissive", [])),
            }
            for m in materials
        ),
        key=lambda m: m["name"],
    )

    lights = call("get_scene_lights", {"scene_name": scene_name}).get("lights", [])
    snap["lights"] = sorted(
        (
            {
                "name":        l.get("name"),
                "type":        l.get("type"),
                "color":       round_vec(l.get("color", [])),
                "intensity":   round(float(l.get("intensity", 0.0)), 4),
                "cast_shadow": l.get("cast_shadow"),
            }
            for l in lights
        ),
        key=lambda l: l["name"],
    )

    cameras = call("get_scene_cameras", {"scene_name": scene_name}).get("cameras", [])
    snap["cameras"] = sorted(
        (
            {
                "name":     c.get("name"),
                "node":     c.get("node"),
                "fov_y":    round(float(c.get("fov_y", 0.0)), 4),
                "exposure": round(float(c.get("exposure", 0.0)), 4),
            }
            for c in cameras
        ),
        key=lambda c: c["name"],
    )

    textures = call("get_scene_textures", {"scene_name": scene_name}).get("textures", [])
    snap["textures"] = sorted(
        ({"name": t.get("name"), "width": t.get("width"), "height": t.get("height")} for t in textures),
        key=lambda t: t["name"],
    )

    # The brushes the scene carries (doc/erhe/usd_compatibility_design.md E4a): the
    # same keys the glTF leg diffs, plus what a Brush prim authors of its own.
    brushes = scene_brushes_prepared(scene_name)
    snap["brushes"] = sorted(
        (
            {
                "name":         b.get("name"),
                "folder_path":  b.get("folder_path"),
                "facet_count":  b.get("facet_count"),
                "vertex_count": b.get("vertex_count"),
                "density":      round(float(b.get("density", 0.0)), 4),
                "normal_style": b.get("normal_style"),
                "material":     b.get("material"),
            }
            for b in brushes
        ),
        key=lambda b: json.dumps(b, sort_keys=True),
    )

    # The texture node graphs the scene carries
    # (doc/erhe/usd_node_graphs.md): every graph asset with its nodes,
    # parameters and node positions, the links between them by name, and the
    # material slots fed from it. Names rather than ids, because a reload
    # reshuffles ids. The graph's own path is not diffed: a save of a scene
    # opened from USD writes one wrapper prim around the file's top-level
    # prims, so every prim of a reloaded save sits one level deeper - a trait
    # of the writer, not of graphs (a saved material's path gains the same
    # level). The save after that is byte-identical, so the depth is stable.
    node_graphs = call("get_scene_node_graphs", {"scene_name": scene_name}).get("node_graphs", [])
    snap["node_graphs"] = sorted(
        (
            {
                "name":   g.get("name"),
                "format": g.get("format"),
                "nodes":  sorted(
                    (
                        {
                            "name":       n.get("name"),
                            "type":       n.get("type"),
                            "x":          round(float(n.get("x", 0.0)), 3),
                            "y":          round(float(n.get("y", 0.0)), 3),
                            # The output node names its holding scene, which
                            # the round trip renames by construction (the
                            # reload opens the saved file as its own scene),
                            # so that one key is not diffable.
                            "parameters": json.dumps(
                                {k: v for k, v in n.get("parameters", {}).items() if k != "scene"},
                                sort_keys=True,
                            ),
                        }
                        for n in g.get("nodes", [])
                    ),
                    key=lambda n: n["name"],
                ),
                "links": sorted(
                    (
                        {
                            "source_node": l.get("source_node"),
                            "source_pin":  l.get("source_pin"),
                            "sink_node":   l.get("sink_node"),
                            "sink_pin":    l.get("sink_pin"),
                        }
                        for l in g.get("links", [])
                    ),
                    key=lambda l: json.dumps(l, sort_keys=True),
                ),
                "material_bindings": sorted(
                    ({"material": b.get("material"), "slot": b.get("slot")} for b in g.get("material_bindings", [])),
                    key=lambda b: (b["material"], b["slot"]),
                ),
            }
            for g in node_graphs
        ),
        key=lambda g: g["name"],
    )

    # The variant sets the scene carries (doc/erhe/usd_compatibility_design.md X4):
    # which variant each set has selected and what each variant binds. The
    # count of opinions beyond material bindings is deliberately NOT diffed -
    # this slice does not carry them, so a saved file has none where the
    # source authored some (the same thing the erhe_usd_tests round trip
    # checks).
    variant_sets = call("get_scene_variants", {"scene_name": scene_name}).get("variant_sets", [])
    snap["variants"] = sorted(
        (
            {
                "prim_path": v.get("prim_path"),
                "set_name":  v.get("set_name"),
                "selected":  v.get("selected"),
                "variants":  [
                    {
                        "name":     variant.get("name"),
                        "bindings": sorted(
                            (
                                {"relative_path": b.get("relative_path"), "material": b.get("material")}
                                for b in variant.get("bindings", [])
                            ),
                            key=lambda b: (b["relative_path"], b["material"]),
                        ),
                    }
                    for variant in v.get("variants", [])
                ],
            }
            for v in variant_sets
        ),
        key=lambda v: (v["prim_path"], v["set_name"]),
    )

    # A local value is an authored value (doc/erhe/property_system.md D32): the
    # names an item authors, per item, so an edit that survived the round
    # trip is visible as such and an unauthored value stays unauthored.
    # `styles` is the same walk's other half: which style each item names, and
    # what each style item holds locally, so a `class` prim and its `inherits`
    # arc (doc/erhe/usd_compatibility_design.md X3) are diffed like any other value.
    snap["local_property_names"] = {}
    snap["styles"] = {}
    for item in [{"name": n["name"], "id": n["id"]} for n in nodes] + [{"name": m["name"], "id": m["id"]} for m in materials]:
        properties = call("get_item_properties", {"item_id": item["id"]}).get("properties", [])
        snap["local_property_names"][item["name"]] = sorted(
            p["name"] for p in properties if p.get("source") == "local"
        )
        style = next((p.get("value") for p in properties if p.get("name") == "style"), "")
        snap["styles"][item["name"]] = {
            "style":  style or "",
            "values": sorted(
                f"{p['name']}={p.get('value')}"
                for p in properties
                if (p.get("source") == "style") and ("." in p["name"])
            ),
        }
    return snap


def usd_open_scene(section, path, scene_name):
    queued = mutate("load_scene", {"path": str(path)})
    check(section, f"load_scene queued: {path.name}", bool(queued) and queued.get("queued"), str(queued))
    if not check(section, f"scene '{scene_name}' appears in list_scenes", wait_for_scene(scene_name)):
        return False
    scenes = call("list_scenes").get("scenes", [])
    entry = next((sc for sc in scenes if sc.get("name") == scene_name), {})
    return check(section, f"scene '{scene_name}' is USD-backed", entry.get("source_format") == "usd",
                 str(entry.get("source_format")))


def usd_save_scene(section, scene_name, out_path):
    USD_ARTIFACTS.append(out_path)
    answer = wait_for_save(call, mutate("save_scene", {"scene_name": scene_name, "path": str(out_path)}))
    written = out_path.is_file()
    check(section, f"save_scene wrote {out_path.name} as USDA",
          written and isinstance(answer, dict) and (answer.get("format") == "usd"), str(answer))
    return written


def usd_close_scene(section, scene_name):
    mutate("close_scene", {"scene_name": scene_name})
    check(section, f"scene '{scene_name}' closed", wait_for_scene_gone(scene_name))


def usd_item_id(scene_name, kind, name):
    if kind == "node":
        for node in call("get_scene_nodes", {"scene_name": scene_name}).get("nodes", []):
            if node.get("name") == name:
                return node["id"]
    elif kind == "material":
        for material in call("get_scene_materials", {"scene_name": scene_name}).get("materials", []):
            if material.get("name") == name:
                return material["id"]
    elif kind == "light":
        for light in call("get_scene_lights", {"scene_name": scene_name}).get("lights", []):
            if light.get("name") == name:
                return light["id"]
    return None


def usd_open_pbr_terminals(S, saved):
    """The written file offers both surface terminals for the material whose
    values only the OpenPBR network carries (doc/erhe/usd_compatibility_design.md
    E2)."""
    if saved is None or not saved.is_file():
        check(S, "open_pbr: saved file present", False, "no file")
        return
    text = saved.read_text(encoding="utf-8")
    check(S, "open_pbr: the saved material offers outputs:mtlx:surface",
          "outputs:mtlx:surface" in text, "not written")
    check(S, "open_pbr: the saved network is an OpenPBR surface",
          "ND_open_pbr_surface_surfaceshader" in text, "not written")
    check(S, "open_pbr: the edited values are in the network",
          ("inputs:transmission_weight = 0.4" in text) and ("inputs:specular_roughness_anisotropy" in text),
          "edited values not in the network")


def usd_round_trip_leg(S, source_file, scene_name, edits, extra_keys):
    """One file through open -> edit -> save -> close -> reload -> diff, plus
    a second save whose text must match the first."""
    source = USD_DATA_DIR / source_file
    if not usd_open_scene(S, source, scene_name):
        return

    for kind, target, property_name, value in edits:
        item_id = usd_item_id(scene_name, kind, target)
        if item_id is None:
            check(S, f"{scene_name}: edit target '{target}' found", False, f"{kind} lookup failed")
            continue
        mutate("set_item_property", {"item_id": item_id, "property": property_name, "value": value})
        check(S, f"{scene_name}: edited {target}.{property_name}", True)

    original = usd_snapshot(scene_name)

    first_save = USD_SAVE_DIR / f"usd_roundtrip_{scene_name}.usda"
    if not usd_save_scene(S, scene_name, first_save):
        return
    # An image file the source binds is written back (the open has to find it).
    if "asset inputs:file" in source.read_text(encoding="utf-8"):
        check(S, f"{scene_name}: the first save writes the source's image file",
              "asset inputs:file" in first_save.read_text(encoding="utf-8"), "no image file in the saved file")
    usd_close_scene(S, scene_name)

    reloaded_name = first_save.stem
    if not usd_open_scene(S, first_save, reloaded_name):
        return
    reloaded = usd_snapshot(reloaded_name)

    for key in ["nodes", "materials", "lights", "cameras", "local_property_names"] + extra_keys:
        mismatches = []
        diff_json(reloaded[key], original[key], key, mismatches)
        check(S, f"{scene_name} round-trip diff: {key} identical", not mismatches, f"{len(mismatches)} mismatches")
        for mismatch in mismatches[:10]:
            print(f"       {mismatch}")

    # A second save of the reloaded scene must reproduce the first file: the
    # writer is a function of the scene, and the reload restored the scene.
    second_save = USD_SAVE_DIR / f"usd_roundtrip_{scene_name}_2.usda"
    if usd_save_scene(S, reloaded_name, second_save):
        first_lines  = first_save.read_text(encoding="utf-8").splitlines()
        second_lines = second_save.read_text(encoding="utf-8").splitlines()
        identical = first_lines == second_lines
        detail = ""
        if not identical:
            differing = [i for i, (a, b) in enumerate(zip(first_lines, second_lines), start=1) if a != b]
            detail = (f"{len(first_lines)} vs {len(second_lines)} lines, "
                      f"{len(differing)} differing (first at line {differing[0] if differing else '-'})")
        check(S, f"{scene_name}: second save is textually identical", identical, detail)
        if not identical:
            for index, (a, b) in enumerate(zip(first_lines, second_lines), start=1):
                if a != b:
                    print(f"       line {index}: {a!r} != {b!r}")
                    break
    usd_close_scene(S, reloaded_name)
    return first_save


def usd_instance_item_state(scene_name, carrier_name):
    """The items of the instance under `carrier_name`, by their path below the
    carrier: what each one holds locally, whether it is active, and where it
    sits. Paths are built from parent_id, because two instances of the same
    target file hold items of the same names."""
    nodes = call("get_scene_nodes", {"scene_name": scene_name}).get("nodes", [])
    by_id = {node["id"]: node for node in nodes}

    def path_of(node):
        names = []
        current = node
        while current is not None:
            names.append(current.get("name"))
            current = by_id.get(current.get("parent_id"))
        return "/".join(reversed(names))

    state = {}
    carrier_path = None
    for node in nodes:
        if node.get("name") == carrier_name:
            carrier_path = path_of(node)
            break
    if carrier_path is None:
        return state
    # Bridged properties (the name, the flags, the TRS) always read as local:
    # only the stored values an `over` can carry say whether the file authored
    # an override.
    carried = {"visible", "purpose", "active", "shadow_cast", "lightmapped"}
    for node in nodes:
        path = path_of(node)
        if not path.startswith(carrier_path + "/"):
            continue
        relative = path[len(carrier_path) + 1:]
        properties = call("get_item_properties", {"item_id": node["id"]}).get("properties", [])
        state[relative] = {
            "active":   node.get("active"),
            "position": node.get("position"),
            "local":    sorted(p["name"] for p in properties
                               if (p.get("source") == "local") and (p.get("name") in carried)),
        }
    return state


def usd_library_folder_leg(S):
    """A content-library folder is a `Scope` of the scene tree
    (doc/editor/content_library_folders.md) and a USD file carries every `Scope` it is
    given (doc/erhe/usd_compatibility_design.md E4d): a folder holding a material and
    an empty folder beside it both come back at their paths, the kind scope
    they hang off is adopted by name on reload rather than doubled, and the
    save is a fixed point from the first reload."""
    # The scene takes its name from the file it was loaded from.
    scene_name = "looks"
    if not usd_open_scene(S, USD_DATA_DIR / "looks.usda", scene_name):
        return
    # The kind scope is created by the first resource of its kind; the file
    # keeps its own materials in its own scopes, so it has none yet.
    material = mutate("create_material", {"scene_name": scene_name, "name": "E4d Folder Material"})
    check(S, "material created", bool(material) and material.get("queued"), str(material))
    holding = mutate("create_scope", {"scene_name": scene_name, "path": "Materials/E4d Metals"})
    check(S, "folder created under the Materials kind scope", bool(holding) and holding.get("scope"), str(holding))
    empty = mutate("create_scope", {"scene_name": scene_name, "path": "Materials/E4d Empty"})
    check(S, "empty folder created beside it", bool(empty) and empty.get("scope"), str(empty))
    moved = mutate("reparent_item", {
        "scene_name": scene_name, "item_name": "E4d Folder Material", "parent_name": "Materials/E4d Metals",
    })
    check(S, "material moved into the folder", bool(moved) and moved.get("parent"), str(moved))

    saved = USD_SAVE_DIR / "usd_library_folders.usda"
    if not usd_save_scene(S, scene_name, saved):
        return
    usd_close_scene(S, scene_name)

    written = saved.read_text(encoding="utf-8")
    check(S, "the empty folder is written as a Scope prim",
          'def Scope "E4d_Empty"' in written, "no E4d_Empty scope in the file")
    check(S, "the holding folder is written as a Scope prim",
          'def Scope "E4d_Metals"' in written, "no E4d_Metals scope in the file")

    reloaded_name = saved.stem
    if not usd_open_scene(S, saved, reloaded_name):
        return
    scope_paths, material_paths = usd_folder_paths(reloaded_name)
    for wanted in ["Materials/E4d_Metals", "Materials/E4d_Empty"]:
        check(S, f"'{wanted}' reloads as a Scope in its place",
              any(path.endswith(wanted) for path in scope_paths), str(scope_paths))
    # The stage spells an identifier, so the reloaded names are the sanitized
    # ones (doc/erhe/usd.md, sanitize_usd_identifier).
    check(S, "the material reloads inside its folder",
          any(path.endswith("E4d_Metals/E4d_Folder_Material") for path in material_paths), str(material_paths))

    # The reload settles the file - the writer gathers several top-level prims
    # under one `World` - so the save is a fixed point from here on.
    second = USD_SAVE_DIR / "usd_library_folders_2.usda"
    if usd_save_scene(S, reloaded_name, second):
        check(S, "second save of the folder tree is textually identical",
              second.read_text(encoding="utf-8") == written)

    # The kind scope of the reloaded file is the one a new material goes into:
    # its name is the recognition, so no second Materials scope appears.
    probe = mutate("create_material", {"scene_name": reloaded_name, "name": "E4d Adopt Probe"})
    check(S, "probe material created in the reloaded scene", bool(probe) and probe.get("queued"), str(probe))
    scope_paths, material_paths = usd_folder_paths(reloaded_name)
    check(S, "the reloaded Materials scope is adopted, not doubled",
          sum(1 for path in scope_paths if path.split("/")[-1] == "Materials") == 1, str(scope_paths))
    check(S, "the new material lands in the reloaded kind scope",
          any(path.endswith("Materials/E4d Adopt Probe") for path in material_paths), str(material_paths))
    usd_close_scene(S, reloaded_name)


def usd_folder_paths(scene_name):
    """The tree paths of the scene's Scope prims and of its material prims."""
    nodes = call("get_scene_nodes", {"scene_name": scene_name}).get("nodes", [])
    by_id = {node["id"]: node for node in nodes}

    def path_of(node):
        names  = [node.get("name")]
        parent = by_id.get(node.get("parent_id"))
        while parent is not None:
            names.append(parent.get("name"))
            parent = by_id.get(parent.get("parent_id"))
        return "/".join(reversed(names))

    scope_paths    = sorted(path_of(n) for n in nodes if n.get("type") == "Scope")
    material_paths = sorted(path_of(n) for n in nodes if n.get("type") == "Material")
    return scope_paths, material_paths



# The bodies of physics.usda whose state a save carries whole: a body whose
# collider is a guide prim of its own or its own mesh. `Rock` is left out
# because what erhe holds of it is less than the file said, which a round trip
# cannot restore: its convex hull is built from the mesh of its child `shell`
# prim and an erhe hull shape keeps no reference to that mesh, the same
# limitation the glTF export has for a compound child hull.
USD_PHYSICS_LEG_BODIES = ["Crate", "Ball", "Ground", "Slab", "Sensor"]


def usd_physics_state(scene_name, node_names):
    """The physics of a USD-backed scene: the shared items by category and the
    physics values of the named prims, in the form the glTF leg diffs."""
    items = call("get_physics_items", {"scene_name": scene_name})
    state = {
        "physics_materials":      sorted(m.get("name") for m in items.get("physics_materials", [])),
        "collision_filters":      sorted(f.get("name") for f in items.get("collision_filters", [])),
        "physics_joint_settings": sorted(s.get("name") for s in items.get("physics_joint_settings", [])),
        "bodies":                 {},
    }
    for name in node_names:
        details = call("get_node_details", {"scene_name": scene_name, "node_name": name})
        state["bodies"][name] = {
            "joints":  norm_joint_details(details),
            "physics": norm_physics_details(details),
        }
    return state


def usd_physics_leg(S):
    """The physics a file carries (doc/erhe/usd_compatibility.md, "Physics"):
    physics.usda holds a dynamic body with a mass and a material, a kinematic
    one, a static mesh collider, a trigger, two collision groups and three
    joints. The leg adds the three things the glTF leg's physics block adds -
    a physics material, a body using it and a joint - and a save, a reload and
    a diff show every body, shared item and joint coming back as it went
    out."""
    scene_name = "physics"
    if not usd_open_scene(S, USD_DATA_DIR / "physics.usda", scene_name):
        return
    # The leg verifies what a file carries; the opened scene is stopped, so no
    # simulation step moves what it compares.

    # A resource is a prim, so its name is a USD identifier: a name a save can
    # write as it stands is what a reload gives the item back
    # (doc/erhe/usd.md, sanitize_usd_identifier).
    material = mutate("create_physics_material", {
        "scene_name": scene_name, "name": "Roundtrip_ice",
        "static_friction": 0.05, "dynamic_friction": 0.04, "restitution": 0.1,
        "linear_damping": 0.02, "angular_damping": 0.03, "wind_receptivity": 0.25, "density": 900.0,
        "friction_combine": "minimum",
    })
    check(S, "physics: create_physics_material", bool(material) and material.get("created"), str(material))
    edited = mutate("edit_physics_body", {
        "scene_name": scene_name, "node_name": "Crate", "material_name": "Roundtrip_ice",
    })
    check(S, "physics: edit_physics_body (material_name)",
          bool(edited) and "material_name" in edited.get("applied", []), str(edited))
    joint = mutate("create_joint", {
        "scene_name": scene_name, "node_name": "Sensor", "connected_node_name": "Anchor",
        "settings_name": "Hinge_settings", "enable_collision": True,
    })
    check(S, "physics: create_joint", bool(joint) and joint.get("created"), str(joint))

    original = usd_physics_state(scene_name, USD_PHYSICS_LEG_BODIES)
    check(S, "physics: the file's shared items are in the library",
          original["physics_materials"] == ["Roundtrip_ice", "Rubber"] and
          original["collision_filters"] == ["Characters", "Props"] and
          original["physics_joint_settings"] == ["Door", "Flap", "Hinge_settings", "Weld"],
          str({k: original[k] for k in ("physics_materials", "collision_filters", "physics_joint_settings")}))

    saved = USD_SAVE_DIR / "usd_physics.usda"
    if not usd_save_scene(S, scene_name, saved):
        return
    usd_close_scene(S, scene_name)

    reloaded_name = saved.stem
    if not usd_open_scene(S, saved, reloaded_name):
        return
    reloaded = usd_physics_state(reloaded_name, USD_PHYSICS_LEG_BODIES)
    mismatches = []
    diff_json(reloaded, original, "physics", mismatches)
    check(S, "physics round-trip diff: bodies, joints and shared items identical",
          not mismatches, f"{len(mismatches)} mismatches")
    for mismatch in mismatches[:10]:
        print(f"       {mismatch}")
    usd_close_scene(S, reloaded_name)


def usd_references_leg(S):
    """A reference with sparse overrides (doc/erhe/usd_compatibility_design.md X2):
    each `over` below the referencing prim reloads as the local values of one
    instance item - a value, a transform and the `active` metadatum - and a
    save writes them back, so a reopened file holds the same set."""
    scene_name = "references_override"
    if not usd_open_scene(S, USD_DATA_DIR / "references_override.usda", scene_name):
        return

    before = usd_instance_item_state(scene_name, "Carrier")
    arm   = before.get("Widget/arm", {})
    plate = before.get("Widget/arm/plate", {})
    check(S, "references_override: the over on 'arm' authored a local value",
          arm.get("local") == ["visible"], str(arm))
    check(S, "references_override: 'arm' carries the override transform",
          arm.get("position") == [1.0, 2.0, 3.0], str(arm))
    check(S, "references_override: the nested over deactivates 'plate'",
          plate.get("active") is False, str(plate))
    check(S, "references_override: the nested over authored its erhe value",
          "shadow_cast" in plate.get("local", []), str(plate))
    # A typed `def` below a referencing prim adds structure to a reference,
    # which is out of scope (doc/erhe/usd_compatibility_design.md "Out of
    # scope"): `def Xform "extra"` is dropped and no item of that name exists.
    # A typeless `def` names an existing child of the target and is its
    # override, the way an `over` is (X2): `def "arm"` authors `visible`.
    def_state = usd_instance_item_state(scene_name, "DefCarrier")
    def_arm = def_state.get("Widget/arm", {})
    check(S, "references_override: the typed def below a carrier added no prim",
          not any(path.endswith("extra") for path in def_state), str(sorted(def_state)))
    check(S, "references_override: the typeless def below a carrier is the override of 'arm'",
          (def_arm.get("local") == ["visible"]) and (def_arm.get("active") is True), str(def_arm))
    check(S, "references_override: nothing else below DefCarrier authored a value",
          all(not entry["local"] and entry["active"]
              for path, entry in def_state.items() if path != "Widget/arm"),
          str(def_state))

    saved = USD_SAVE_DIR / "usd_roundtrip_references_override.usda"
    if not usd_save_scene(S, scene_name, saved):
        return
    usd_close_scene(S, scene_name)

    reloaded_name = saved.stem
    if not usd_open_scene(S, saved, reloaded_name):
        return
    after = usd_instance_item_state(reloaded_name, "Carrier")
    check(S, "references_override: the overrides survive save and reload", after == before,
          f"{after} != {before}")
    def_after = usd_instance_item_state(reloaded_name, "DefCarrier")
    check(S, "references_override: the typeless def's override survives save and reload",
          def_after == def_state, f"{def_after} != {def_state}")
    usd_close_scene(S, reloaded_name)


def usd_resource_placement_leg(S):
    """A resource is a prim of the scene tree and may sit under any prim
    (doc/erhe/usd_compatibility_design.md C5, U4); in USD the tree is the file, so a
    material comes back where it was written. looks.usda already keeps its
    materials in a Scope below an Xform, and moving one into a Scope below
    that Scope adds the folder-scope shape; both must reload at the same
    path, still bound."""
    scene_name = "looks"
    if not usd_open_scene(S, USD_DATA_DIR / "looks.usda", scene_name):
        return
    scoped = mutate("create_node", {
        "scene_name": scene_name, "name": "Metals", "prim_type": "Scope", "parent_node_name": "Looks",
    })
    check(S, "folder scope created below the material scope",
          bool(scoped) and scoped.get("node_id") is not None, str(scoped))
    moved = mutate("reparent_item", {
        "scene_name": scene_name, "item_name": "Gold", "parent_name": "Metals",
    })
    check(S, "material moved into the folder scope", bool(moved) and moved.get("parent"), str(moved))

    saved = USD_SAVE_DIR / "usd_placement_looks.usda"
    if not usd_save_scene(S, scene_name, saved):
        return
    usd_close_scene(S, scene_name)

    reloaded_name = saved.stem
    if not usd_open_scene(S, saved, reloaded_name):
        return
    nodes = call("get_scene_nodes", {"scene_name": reloaded_name}).get("nodes", [])
    placements = sorted((n.get("name"), n.get("parent")) for n in nodes if n.get("type") == "Material")
    check(S, "the material prims reload where they were saved",
          placements == [("Gold", "Metals"), ("Shared", "Looks"), ("Shared", "Other")], str(placements))
    check(S, "no Materials kind scope is invented",
          not any(n.get("name") == "Materials" for n in nodes), str(sorted(n.get("name") for n in nodes)))
    for mesh_name, material_name in (("gold_panel", "Gold"), ("looks_panel", "Shared"), ("other_panel", "Shared")):
        details = call("get_node_details", {"scene_name": reloaded_name, "node_name": mesh_name})
        materials = (details.get("mesh") or {}).get("materials", [])
        check(S, f"'{mesh_name}' is still bound to '{material_name}'",
              materials == [material_name], str(details.get("mesh")))
    usd_close_scene(S, reloaded_name)


def usd_graph_mesh_state(scene_name, graph_name):
    """The geometry graph of that name as get_scene_node_graphs reports it:
    the nodes by name with their parameters, the links, and the prims bound to
    it. Names rather than ids, which a reload reshuffles."""
    for graph in call("get_scene_node_graphs", {"scene_name": scene_name}).get("node_graphs", []):
        if (graph.get("name") != graph_name) or (graph.get("format") != "erhe_geometry_graph"):
            continue
        return {
            "nodes": sorted(
                (
                    {
                        "name":       n.get("name"),
                        "type":       n.get("type"),
                        "parameters": json.dumps(n.get("parameters", {}), sort_keys=True),
                    }
                    for n in graph.get("nodes", [])
                ),
                key=lambda n: n["name"],
            ),
            "links": sorted(
                (
                    {
                        "source_node": l.get("source_node"),
                        "source_pin":  l.get("source_pin"),
                        "sink_node":   l.get("sink_node"),
                        "sink_pin":    l.get("sink_pin"),
                    }
                    for l in graph.get("links", [])
                ),
                key=lambda l: json.dumps(l, sort_keys=True),
            ),
            "node_bindings": sorted(b.get("prim") for b in graph.get("node_bindings", [])),
        }
    return None


def usd_geometry_graph_leg(S):
    """A geometry graph in a USD file (doc/erhe/usd_node_graphs.md section
    4): a `Graph_mesh` is the marked `NodeGraph` prim a texture graph is, with
    its nodes' `info:id` under `erhe:geometry:` and its evaluated geometry as
    the child `Mesh "result"`, and the prim it is bound to gets its binding
    back from the scene block. The graph is built through MCP on top of a USD
    scene, since the binding is editor state no fixture file carries and only
    a USD-backed scene saves as USDA.

    The scene gains a level on the first save - the graph asset's kind scope
    is a second top-level prim, so the writer gathers both under one `World`
    prim (E1) - which every other USD leg shows as well. The scene block is
    unaffected: it names a prim by the path the write PLANS for it, which is
    the path the reloaded item has, so the first save is already the textual
    fixed point."""
    scene_name = "cube"
    graph_name = "USD_GM"
    carrier    = "GM_Carrier"

    if not usd_open_scene(S, USD_DATA_DIR / "cube.usda", scene_name):
        return
    graph = mutate("create_graph_mesh", {"scene_name": scene_name, "name": graph_name})
    check(S, "geometry graph leg: create_graph_mesh", bool(graph) and graph.get("created"), str(graph))
    box    = mutate("geometry_graph_add_node", {"type": "mesh_box"})
    output = mutate("geometry_graph_add_node", {"type": "output"})
    connected = mutate("geometry_graph_connect", {
        "source_node_id": box["id"], "source_slot": 0,
        "sink_node_id": output["id"], "sink_slot": 0,
    })
    check(S, "geometry graph leg: box->output", bool(connected) and connected.get("connected"), str(connected))
    call("get_geometry_graph")  # evaluation barrier
    mutate("geometry_graph_set_display_flags", {"node_id": box["id"], "display": True})
    call("get_geometry_graph")
    mutate("create_node", {"scene_name": scene_name, "name": carrier, "position": [0.0, 1.0, 0.0]})
    check(S, "geometry graph leg: carrier node created", wait_for_scene_node(scene_name, carrier))
    bound = mutate("set_node_graph_mesh", {
        "scene_name": scene_name, "node_name": carrier, "graph_mesh": graph_name,
    })
    check(S, "geometry graph leg: set_node_graph_mesh", bool(bound) and bound.get("bound"), str(bound))
    check(S, "geometry graph leg: the bake materialized on the carrier",
          wait_for_mesh_child(scene_name, carrier))

    original = usd_graph_mesh_state(scene_name, graph_name)
    check(S, "geometry graph leg: the graph is reported before the save",
          (original is not None) and (len(original["nodes"]) == 2), str(original))

    first_save = USD_SAVE_DIR / "usd_roundtrip_graph_mesh.usda"
    if not usd_save_scene(S, scene_name, first_save):
        return
    text = first_save.read_text(encoding="utf-8")
    check(S, "geometry graph leg: the graph prim carries the geometry format token",
          'custom token erhe:graph:format = "erhe_geometry_graph"' in text, "marker not written")
    check(S, "geometry graph leg: the node ids are under erhe:geometry:",
          ('uniform token info:id = "erhe:geometry:mesh_box"' in text) and
          ('uniform token info:id = "erhe:geometry:output"' in text), "node info:id not written")
    check(S, "geometry graph leg: the evaluated geometry is the result child",
          'def Mesh "result"' in text, "no result child")
    usd_close_scene(S, scene_name)

    reloaded_name = first_save.stem
    if not usd_open_scene(S, first_save, reloaded_name):
        return
    # The reloaded graph is born dirty: point the window at it, which is what
    # get_geometry_graph waits for the evaluation of.
    mutate("set_geometry_graph_target", {"scene_name": reloaded_name, "graph_mesh": graph_name})
    window = call("get_geometry_graph")
    wait_for_async_idle()
    display = [node.get("name") for node in window.get("nodes", []) if node.get("id") == window.get("display_node_id")]
    check(S, "geometry graph leg: the display node is designated again", display == ["Mesh Box"], str(display))

    reloaded = usd_graph_mesh_state(reloaded_name, graph_name)
    if not check(S, "geometry graph leg: the graph is reported after the reload", reloaded is not None):
        return
    # The bound prim's path gains the `World` level the first save adds, so
    # the binding is checked by the prim it names rather than diffed.
    for key in ["nodes", "links"]:
        mismatches = []
        diff_json(reloaded[key], original[key], key, mismatches)
        check(S, f"geometry graph round-trip diff: {key} identical", not mismatches, f"{len(mismatches)} mismatches")
        for mismatch in mismatches[:10]:
            print(f"       {mismatch}")
    check(S, "geometry graph leg: the carrier prim is bound to the graph again",
          reloaded["node_bindings"] and reloaded["node_bindings"][0].endswith(carrier),
          str(reloaded["node_bindings"]))
    check(S, "geometry graph leg: the carrier still shows a mesh",
          wait_for_mesh_child(reloaded_name, carrier))

    second_save = USD_SAVE_DIR / "usd_roundtrip_graph_mesh_2.usda"
    if usd_save_scene(S, reloaded_name, second_save):
        first_lines  = first_save.read_text(encoding="utf-8").splitlines()
        second_lines = second_save.read_text(encoding="utf-8").splitlines()
        identical = first_lines == second_lines
        detail = ""
        if not identical:
            differing = [i for i, (a, b) in enumerate(zip(first_lines, second_lines), start=1) if a != b]
            detail = (f"{len(first_lines)} vs {len(second_lines)} lines, "
                      f"{len(differing)} differing (first at line {differing[0] if differing else '-'})")
        check(S, "geometry graph leg: second save is textually identical", identical, detail)
        if not identical:
            for index, (a, b) in enumerate(zip(first_lines, second_lines), start=1):
                if a != b:
                    print(f"       line {index}: {a!r} != {b!r}")
                    break
    usd_close_scene(S, reloaded_name)


def usd_library_texture_leg(S):
    """A library texture no material slot names has no prim form: the scene
    block names its file (doc/editor/scene_serialization.md "USD-backed scenes")."""
    scene_name = "textured"
    if not usd_open_scene(S, USD_DATA_DIR / "textured.usda", scene_name):
        return
    original = usd_snapshot(scene_name)["textures"]
    for material in call("get_scene_materials", {"scene_name": scene_name})["materials"]:
        for slot in ("base_color", "metallic_roughness", "normal", "occlusion", "emissive"):
            mutate("set_material_texture_source", {"scene_name": scene_name, "material_name": material["name"], "slot": slot, "graph_texture": ""})
    wait_for_async_idle()
    first = USD_SAVE_DIR / "usd_library_texture.usda"
    if not usd_save_scene(S, scene_name, first):
        return
    text = first.read_text(encoding="utf-8")
    check(S, "library texture leg: no material slot names an image", bool(original) and ("UsdUVTexture" not in text), str(original))
    usd_close_scene(S, scene_name)
    if not usd_open_scene(S, first, first.stem):
        return
    reloaded = usd_snapshot(first.stem)["textures"]
    check(S, "library texture leg: the unused textures are in the library again", reloaded == original, f"{reloaded} / {original}")
    second = USD_SAVE_DIR / "usd_library_texture_2.usda"
    if usd_save_scene(S, first.stem, second):
        check(S, "library texture leg: second save is textually identical", second.read_text(encoding="utf-8") == text)
    usd_close_scene(S, first.stem)


def run_usdchecker(section, usdchecker, usda_path):
    result = subprocess.run([usdchecker, str(usda_path)], capture_output=True, text=True, timeout=300)
    output = (result.stdout + result.stderr).strip()
    check(section, f"usdchecker: {usda_path.name} passes", result.returncode == 0,
          f"exit={result.returncode} output={output[-400:]}")
    if output:
        print(f"       usdchecker: {output[-300:]}")


def section_usd_round_trip(usdchecker_arg):
    S = "usd-roundtrip"
    if not usd_support_available():
        skip(S, "USD round trip", "editor built with ERHE_USD_LIBRARY=none")
        return

    # authored.usda carries what the property mapping needs proved: an
    # authored visibility and purpose, a partially authored material, a light
    # with an erhe-only custom attribute, and a mesh whose shadow_cast is an
    # erhe-only property. One edit per item kind is applied before the save,
    # so the diff shows authored edits surviving rather than only defaults.
    authored_saved = usd_round_trip_leg(
        S, "authored.usda", "authored",
        edits=[
            ("node",              "shown",    "name",        "shown_edited"),
            ("material",          "OnlyDiffuse", "base_color", "0.9 0.1 0.2"),
            ("light",             "lamp",     "intensity",   "7.5"),
            ("node",              "helper",   "purpose",     "Proxy"),
            ("node",              "hidden",   "shadow_cast", "false"),
        ],
        extra_keys=[],
    )

    # cube.usda adds the shapes authored.usda has none of: a materialBind
    # GeomSubset per material and a camera.
    usd_round_trip_leg(S, "cube.usda", "cube", edits=[], extra_keys=[])

    # prims.usda holds one prim of each class the importer creates: an empty
    # Xform, a Scope holding a mesh, a Cube prim and a typeless def with a
    # child. Each must come back under its own class, with the transform of
    # the Xform above the scope still composing through it.
    usd_round_trip_leg(S, "prims.usda", "prims", edits=[], extra_keys=[])

    # textured.usda binds an image file through a UsdUVTexture network; the
    # texture must come back as a scene texture of the reloaded scene, with
    # the asset path rewritten relative to the written file.
    usd_round_trip_leg(S, "textured.usda", "textured", edits=[], extra_keys=["textures"])
    usd_library_texture_leg(S)

    # looks.usda holds its materials in two scopes, one pair of them sharing a
    # name: where a material sits is what the placement leg checks.
    usd_round_trip_leg(S, "looks.usda", "looks", edits=[], extra_keys=[])

    # styles.usda holds a Scope of `class` prims, one class inheriting another,
    # and a material, a mesh and an Xform naming them through `inherits`
    # (doc/erhe/usd_compatibility_design.md X3): the classes must come back as Style
    # items where they sat, with their chain and their assignments.
    usd_round_trip_leg(S, "styles.usda", "styles", edits=[], extra_keys=["styles"])
    # variants.usda holds two material-binding variant sets, one of them
    # selecting a variant the composed stage would not show
    # (doc/erhe/usd_compatibility_design.md X4): the table, the selection and the
    # bound materials must come back as they went out.
    usd_round_trip_leg(S, "variants.usda", "variants", edits=[], extra_keys=["variants"])
    # brushes.usda holds a Brushes scope with two Brush prims, one binding a
    # material and one not, each with its geometry as a child Mesh prim
    # (doc/erhe/usd_compatibility_design.md E4a): the brushes must come back with
    # their counts, density, normal style and material, and their geometry
    # must not appear as a mesh of the scene.
    usd_round_trip_leg(S, "brushes.usda", "brushes", edits=[], extra_keys=["brushes"])
    # skinning.usda holds a SkelRoot with a Skeleton and one skinned Mesh
    # (doc/erhe/usd_compatibility_design.md K1). The skeleton comes back as the
    # Skeleton prim it was, its joints as the same prims below it - a joint is
    # written as an entry of `joints`, so the reload must not find a second
    # set of them - and the mesh keeps its binding.
    skinning_saved = usd_round_trip_leg(S, "skinning.usda", "skinning", edits=[], extra_keys=[])
    # texture_graph.usda holds a marked NodeGraph the material samples in
    # place of an image (doc/erhe/usd_node_graphs.md): the graph must come
    # back node for node, parameter for parameter and link for link, at the
    # place it had, with the material slot still fed from it.
    usd_round_trip_leg(S, "texture_graph.usda", "texture_graph", edits=[], extra_keys=["node_graphs"])
    # open_pbr.usda holds materials whose surface is an OpenPBR network
    # (doc/erhe/usd_compatibility_design.md E2). An anisotropic roughness and a
    # transmission are what only that network carries, so both are edited
    # before the save: they must come back, and the saved file must offer the
    # network again beside its UsdPreviewSurface.
    open_pbr_saved = usd_round_trip_leg(
        S, "open_pbr.usda", "open_pbr",
        edits=[
            ("material", "Anisotropic", "roughness",    "0.5 0.25"),
            ("material", "Anisotropic", "transmission", "0.4"),
        ],
        extra_keys=[],
    )
    usd_open_pbr_terminals(S, open_pbr_saved)
    # A geometry graph is the same prim form with the evaluated geometry as a
    # child Mesh, and the prim it drives bound to it again after a reload
    # (doc/erhe/usd_node_graphs.md section 4).
    usd_geometry_graph_leg(S)
    usd_resource_placement_leg(S)
    usd_library_folder_leg(S)
    usd_references_leg(S)
    usd_physics_leg(S)

    usdchecker = find_usdchecker(usdchecker_arg)
    if usdchecker is None:
        skip(S, "usdchecker", "not found (pass --usdchecker or set ERHE_USDCHECKER; "
             "it ships with an OpenUSD build)")
    else:
        for saved in [authored_saved, skinning_saved]:
            if saved is not None and saved.is_file():
                run_usdchecker(S, usdchecker, saved)


# --------------------------------------------------------------------------
# main
# --------------------------------------------------------------------------

# --------------------------------------------------------------------------
# glTF material variants (doc/erhe/usd_compatibility_design.md X4)
# --------------------------------------------------------------------------

GLTF_VARIANTS_SOURCE = pathlib.Path("src/erhe/gltf/test/data/variants.gltf")
GLTF_VARIANTS_SAVE   = pathlib.Path("logs") / "gltf_roundtrip_variants.glb"


def wait_for_mesh_materials(scene_name, node_name, expected):
    """select_variant is queued on the operation stack; poll the mesh until it
    shows the expected materials."""
    def get_materials():
        details = call("get_node_details", {"scene_name": scene_name, "node_name": node_name})
        return details.get("mesh", {}).get("materials")

    wait_until(lambda: get_materials() == expected)
    return get_materials()


def gltf_variant_sets(scene_name):
    """The scene's variant table without the carrying prim's path: the live
    scene names the set by the prim it hangs on (the import root of a foreign
    file), the saved file by its own root, and those are the same set."""
    sets = call("get_scene_variants", {"scene_name": scene_name}).get("variant_sets", [])
    return sorted(
        (
        {
            "set_name": v.get("set_name"),
            "selected": v.get("selected"),
            "variants": [
                {
                    "name":     variant.get("name"),
                    "bindings": sorted(
                        f"{b.get('relative_path')}={b.get('material')}"
                        for b in variant.get("bindings", [])
                    ),
                }
                for variant in v.get("variants", [])
            ],
        }
        for v in sets
        ),
        key=lambda entry: entry["set_name"]
    )


def section_gltf_variants():
    """KHR_materials_variants: a foreign file's variant list becomes the
    scene's table, a switch assigns the variant's materials, and an erhe save
    writes both the list and the selection back."""
    S = "gltf-variants"
    if not GLTF_VARIANTS_SOURCE.is_file():
        check(S, "variants.gltf fixture available", False, str(GLTF_VARIANTS_SOURCE))
        return

    scene_name = GLTF_VARIANTS_SOURCE.name
    queued = mutate("open_scene", {"path": str(GLTF_VARIANTS_SOURCE)})
    check(S, "open_scene queued", bool(queued) and queued.get("queued"), str(queued))
    if not check(S, f"scene '{scene_name}' appears in list_scenes", wait_for_scene(scene_name)):
        return

    sets = call("get_scene_variants", {"scene_name": scene_name}).get("variant_sets", [])
    check(S, "one variant set named 'materials'",
          (len(sets) == 1) and (sets[0].get("set_name") == "materials"), str(sets))
    check(S, "no variant selected on open (KHR authors none)",
          bool(sets) and (sets[0].get("selected") == ""), str(sets[0].get("selected") if sets else None))
    check(S, "the file's two variants are listed",
          bool(sets) and ([v.get("name") for v in sets[0].get("variants", [])] == ["red", "green"]),
          str([v.get("name") for v in sets[0].get("variants", [])] if sets else None))
    materials = wait_for_mesh_materials(scene_name, "Panel", ["Plain", "Plain"])
    check(S, "primitives keep the file's own materials before a switch",
          materials == ["Plain", "Plain"], str(materials))

    prim_path = sets[0].get("prim_path") if sets else ""
    mutate("select_variant", {"scene_name": scene_name, "prim_path": prim_path,
                              "set_name": "materials", "variant_name": "green"})
    materials = wait_for_mesh_materials(scene_name, "Panel", ["Green", "Plain"])
    check(S, "the selected variant's bindings are assigned; unmapped primitives keep theirs",
          materials == ["Green", "Plain"], str(materials))

    original = gltf_variant_sets(scene_name)

    answer = wait_for_save(call, mutate("save_scene", {"scene_name": scene_name, "path": str(GLTF_VARIANTS_SAVE)}))
    check(S, "save_scene wrote the scene", GLTF_VARIANTS_SAVE.is_file() and bool(answer) and answer.get("saved"),
          str(answer))
    mutate("close_scene", {"scene_name": scene_name})
    check(S, f"scene '{scene_name}' closed", wait_for_scene_gone(scene_name))
    if not GLTF_VARIANTS_SAVE.is_file():
        return

    reloaded_name = GLTF_VARIANTS_SAVE.stem
    mutate("load_scene", {"path": str(GLTF_VARIANTS_SAVE)})
    if not check(S, f"scene '{reloaded_name}' appears in list_scenes", wait_for_scene(reloaded_name)):
        return
    reloaded = gltf_variant_sets(reloaded_name)
    mismatches = []
    diff_json(reloaded, original, "variants", mismatches)
    check(S, "round-trip diff: variant table identical", not mismatches, f"{len(mismatches)} mismatches")
    for mismatch in mismatches[:10]:
        print(f"       {mismatch}")
    reloaded_sets = call("get_scene_variants", {"scene_name": reloaded_name}).get("variant_sets", [])
    check(S, "the reloaded set is carried by the scene's root prim",
          bool(reloaded_sets) and (reloaded_sets[0].get("prim_path") == ""),
          str(reloaded_sets[0].get("prim_path") if reloaded_sets else None))
    materials = wait_for_mesh_materials(reloaded_name, "Panel", ["Green", "Plain"])
    check(S, "the saved selection is bound again after reload",
          materials == ["Green", "Plain"], str(materials))

    # The reloaded table drives a switch of its own, and one undo puts the
    # materials back: the bindings came back as bindings, not as text.
    mutate("select_variant", {"scene_name": reloaded_name, "prim_path": "",
                              "set_name": "materials", "variant_name": "red"})
    materials = wait_for_mesh_materials(reloaded_name, "Panel", ["Red", "Red"])
    check(S, "a switch on the reloaded scene assigns both mapped primitives",
          materials == ["Red", "Red"], str(materials))
    mutate("undo", {})
    materials = wait_for_mesh_materials(reloaded_name, "Panel", ["Green", "Plain"])
    check(S, "one undo restores the previous variant's materials",
          materials == ["Green", "Plain"], str(materials))

    mutate("close_scene", {"scene_name": reloaded_name})
    check(S, f"scene '{reloaded_name}' closed", wait_for_scene_gone(reloaded_name))


# --------------------------------------------------------------------------
# ERHE_scene: the scene item's own property values
# --------------------------------------------------------------------------

AMBIENT_LOCAL_GLB = pathlib.Path("res/editor/scenes/phase6_ambient_local.glb")
AMBIENT_STYLE_GLB = pathlib.Path("res/editor/scenes/phase6_ambient_style.glb")
AMBIENT_USDA      = pathlib.Path("res/editor/scenes/phase6_ambient.usda")
AMBIENT_LEGACY_USDA = pathlib.Path("res/editor/scenes/phase6_ambient_legacy.usda")


def scene_ambient_state(scene_name):
    """(source, effective value, local value, style) of the scene item's
    ambient_light, read the way the Properties window reads it."""
    properties = call("get_item_properties", {"scene_name": scene_name, "item_name": scene_name})
    entry = next((p for p in properties.get("properties", []) if p.get("name") == "ambient_light"), None)
    if entry is None:
        return (None, None, None, None)
    return (entry.get("source"), entry.get("value"), entry.get("local"),
            properties.get("item", {}).get("style"))


def hold_ambient_in_a_style(section, scene_name, style_name, text):
    """Moves the scene's ambient color out of its local value and into a
    style: the H3 case the `properties` map exists for."""
    answer = call("create_style", {"scene_name": scene_name, "name": style_name})
    check(section, f"created style '{style_name}'", isinstance(answer, dict) and ("style" in answer), str(answer))
    mutate("set_item_property", {"scene_name": scene_name, "item_name": style_name,
                                 "property": "Scene.ambient_light", "value": text})
    mutate("set_item_property", {"scene_name": scene_name, "item_name": scene_name,
                                 "property": "ambient_light", "value": None})
    mutate("set_item_property", {"scene_name": scene_name, "item_name": scene_name,
                                 "property": "style", "value": style_name})
    state = scene_ambient_state(scene_name)
    check(section, "the style holds the ambient color before the save",
          (state[0] == "style") and (state[1] == text) and (state[2] is None), str(state))


def section_scene_ambient_light():
    """ERHE_scene / `erhe:scene` `properties` and `style`
    (doc/erhe/property_system.md section 4.20): the scene item's ambient
    color comes back as the layer it was written from - local as local, and
    style-held as style-held - in both file formats, and a file written
    before the map existed reads its `ambient_light` field as a local
    value."""
    S = "scene-ambient"
    local_text = "0.5 0.1 0.1"
    style_text = "0.2 0.2 0.6"

    # glTF leg: a fresh erhe scene saved as .glb and loaded back as a scene.
    scene_name = create_fresh_scene(S)
    if scene_name is None:
        return
    mutate("set_scene_settings", {"scene_name": scene_name, "ambient_light": [0.5, 0.1, 0.1]})
    state = scene_ambient_state(scene_name)
    check(S, "set_scene_settings writes the scene's LOCAL ambient value",
          (state[0] == "local") and (state[1] == local_text), str(state))

    # The settings a scene starts with, changed so that none equals the editor's default.
    def scene_settings(name):
        return call("get_scene_settings", {"scene_name": name}).get("settings") or {}
    def setting_groups(name):
        return {key: scene_settings(name).get(key) for key in ("sky", "wind", "grid", "physics", "shadow_frustum_fit", "camera_controls", "clear_color")}
    started = scene_settings(scene_name)
    def with_change(group, field, value):
        return {"_version": 1, **started[group], field: value}
    mutate("set_scene_settings", {"scene_name": scene_name, "merge": True, "settings": {
        "sky":                with_change("sky", "sun_elevation_deg", started["sky"]["sun_elevation_deg"] + 7.0),
        "wind":               with_change("wind", "speed", started["wind"]["speed"] + 1.0),
        "grid":               with_change("grid", "cell_size", started["grid"]["cell_size"] + 0.5),
        "physics":            with_change("physics", "wind_enable", not started["physics"]["wind_enable"]),
        "shadow_frustum_fit": with_change("shadow_frustum_fit", "texel_snap", not started["shadow_frustum_fit"]["texel_snap"]),
        "camera_controls":    with_change("camera_controls", "sensitivity", started["camera_controls"]["sensitivity"] + 0.25),
        "clear_color":        [0.25, 0.5, 0.75, 1.0]}})
    written = setting_groups(scene_name)
    check(S, "set_scene_settings changes every setting group", all(written[key] != started[key] for key in written), str(written)[:400])

    answer = wait_for_save(call, mutate("save_scene", {"scene_name": scene_name, "path": str(AMBIENT_LOCAL_GLB)}))
    check(S, "save_scene wrote the .glb", AMBIENT_LOCAL_GLB.is_file() and bool(answer) and answer.get("saved"), str(answer))
    mutate("close_scene", {"scene_name": scene_name})
    check(S, f"scene '{scene_name}' closed", wait_for_scene_gone(scene_name))

    reloaded = AMBIENT_LOCAL_GLB.stem
    mutate("load_scene", {"path": str(AMBIENT_LOCAL_GLB)})
    if not check(S, f"scene '{reloaded}' appears in list_scenes", wait_for_scene(reloaded)):
        return
    state = scene_ambient_state(reloaded)
    check(S, "glTF: every setting group reloads as the scene had it, not as the editor's default", setting_groups(reloaded) == written,
          str(setting_groups(reloaded))[:400])
    check(S, "glTF: a local ambient color reloads as a LOCAL value",
          (state[0] == "local") and (state[1] == local_text) and (state[2] == local_text), str(state))

    # The same scene with the color held by a style: the map is the item's
    # complete local set, so nothing is local after the reload.
    hold_ambient_in_a_style(S, reloaded, "Ambience", style_text)
    answer = wait_for_save(call, mutate("save_scene", {"scene_name": reloaded, "path": str(AMBIENT_STYLE_GLB)}))
    check(S, "save_scene wrote the style .glb", AMBIENT_STYLE_GLB.is_file() and bool(answer) and answer.get("saved"), str(answer))
    mutate("close_scene", {"scene_name": reloaded})
    check(S, f"scene '{reloaded}' closed", wait_for_scene_gone(reloaded))

    styled = AMBIENT_STYLE_GLB.stem
    mutate("load_scene", {"path": str(AMBIENT_STYLE_GLB)})
    if not check(S, f"scene '{styled}' appears in list_scenes", wait_for_scene(styled)):
        return
    state = scene_ambient_state(styled)
    check(S, "glTF: a style-held ambient color reloads as STYLE-held, with no local value",
          (state[0] == "style") and (state[1] == style_text) and (state[2] is None) and bool(state[3]), str(state))
    settings = call("get_scene_settings", {"scene_name": styled})
    ambient = [round(c, 4) for c in settings.get("ambient_light", [])[:3]]
    check(S, "glTF: the reloaded scene renders with the style's color",
          ambient == [0.2, 0.2, 0.6], str(ambient))
    mutate("close_scene", {"scene_name": styled})
    check(S, f"scene '{styled}' closed", wait_for_scene_gone(styled))

    # USD leg: the same two cases through the `erhe:scene` customLayerData
    # block, which carries the same JSON object.
    if not usd_support_available():
        skip(S, "USD leg", "editor built with ERHE_USD_LIBRARY=none")
        return
    if not usd_open_scene(S, USD_DATA_DIR / "cube.usda", "cube"):
        return
    mutate("set_scene_settings", {"scene_name": "cube", "ambient_light": [0.5, 0.1, 0.1]})
    if not usd_save_scene(S, "cube", AMBIENT_USDA):
        return
    usd_close_scene(S, "cube")

    usd_name = AMBIENT_USDA.stem
    mutate("load_scene", {"path": str(AMBIENT_USDA)})
    if not check(S, f"scene '{usd_name}' appears in list_scenes", wait_for_scene(usd_name)):
        return
    state = scene_ambient_state(usd_name)
    check(S, "USD: a local ambient color reloads as a LOCAL value",
          (state[0] == "local") and (state[1] == local_text) and (state[2] == local_text), str(state))

    hold_ambient_in_a_style(S, usd_name, "Ambience", style_text)
    if not usd_save_scene(S, usd_name, AMBIENT_USDA):
        return
    usd_close_scene(S, usd_name)
    mutate("load_scene", {"path": str(AMBIENT_USDA)})
    if not check(S, f"scene '{usd_name}' appears in list_scenes again", wait_for_scene(usd_name)):
        return
    state = scene_ambient_state(usd_name)
    check(S, "USD: a style-held ambient color reloads as STYLE-held, with no local value",
          (state[0] == "style") and (state[1] == style_text) and (state[2] is None) and bool(state[3]), str(state))

    # A file written before the map existed: its `ambient_light` field alone
    # is the scene's local value. Written from the saved USDA with the two
    # members removed from the scene block.
    text = AMBIENT_USDA.read_text(encoding="utf-8")
    stripped = re.sub(r',"properties":\{[^}]*\}', "", text)
    stripped = re.sub(r',"style":"[^"]*"', "", stripped)
    check(S, "the legacy form drops both members from the scene block",
          ("properties" not in stripped.split("erhe:scene")[1].split("\n")[0]), "rewrite did not take")
    AMBIENT_LEGACY_USDA.write_text(stripped, encoding="utf-8")
    USD_ARTIFACTS.append(AMBIENT_LEGACY_USDA)
    usd_close_scene(S, usd_name)

    legacy_name = AMBIENT_LEGACY_USDA.stem
    mutate("load_scene", {"path": str(AMBIENT_LEGACY_USDA)})
    if not check(S, f"scene '{legacy_name}' appears in list_scenes", wait_for_scene(legacy_name)):
        return
    state = scene_ambient_state(legacy_name)
    check(S, "a file without `properties` reads `ambient_light` as a LOCAL value",
          (state[0] == "local") and (state[1] == style_text), str(state))
    usd_close_scene(S, legacy_name)


# --------------------------------------------------------------------------
# ERHE_animation: channels on properties other than a node transform
# --------------------------------------------------------------------------

ANIMATION_SOURCE     = pathlib.Path("res/editor/scenes/phase6_animation_source.gltf")
ANIMATION_GLB        = pathlib.Path("res/editor/scenes/phase6_animation.glb")
ANIMATION_RESAVE_GLB = pathlib.Path("res/editor/scenes/phase6_animation_resave.glb")

# Key times as float bits: the float after 0.1, 1/3 and the float after 1.0.
ANIMATION_TIMES = [0x3dccccce, 0x3eaaaaab, 0x3f800001]
ANIMATION_COMPONENTS = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4}


def float_bits(values):
    return list(struct.unpack(f"<{len(values)}I", struct.pack(f"<{len(values)}f", *values)))


def write_animation_source():
    """Two animations: "Mixed" has a translation channel and shares its sampler with a light color, "Properties"
    has no transform channel, one on the scene's ambient_light and one on a property that is not declared animatable
    (the light's cast_shadow)."""
    binary, views, accessors = bytearray(), [], []

    def add_accessor(bits, accessor_type, bounds):
        views.append({"buffer": 0, "byteOffset": len(binary), "byteLength": 4 * len(bits)})
        binary.extend(struct.pack(f"<{len(bits)}I", *bits))
        accessor = {"bufferView": len(views) - 1, "componentType": 5126,
                    "count": len(bits) // ANIMATION_COMPONENTS[accessor_type], "type": accessor_type}
        if bounds:
            values = struct.unpack(f"<{len(bits)}f", struct.pack(f"<{len(bits)}I", *bits))
            accessor.update({"min": [min(values)], "max": [max(values)]})
        accessors.append(accessor)
        return len(accessors) - 1

    times = add_accessor(ANIMATION_TIMES, "SCALAR", True)

    def sampler(values, accessor_type, interpolation):
        return {"input": times, "output": add_accessor(float_bits(values), accessor_type, False), "interpolation": interpolation}

    tangents = [0.1, 0.2, 0.3]
    cubic    = tangents + [0.25, 0.5, 0.75] + tangents + tangents + [0.5, 0.25, 0.125] + tangents + tangents + [0.1, 0.9, 0.3] + tangents
    animations = [
        {
            "name": "Mixed", "uid": "anim-mixed",
            "samplers": [sampler(cubic, "VEC3", "CUBICSPLINE"), sampler([1.5, 2.75, 3.3], "SCALAR", "LINEAR"), sampler([0.0, 1.0, 0.0], "SCALAR", "STEP")],
            "channels": [{"sampler": 0, "target": {"node": 0, "path": "translation"}}],
        },
        {
            "name": "Properties", "uid": "anim-properties",
            "samplers": [sampler([0.1, 0.2, 0.3, 0.4, 0.5, 0.6, 0.7, 0.8, 0.9], "VEC3", "LINEAR"), sampler([0.1, 0.2, 0.3, 0.4, 0.5, 0.6], "VEC2", "LINEAR"),
                         {"input": add_accessor([0], "SCALAR", True), "output": add_accessor([0, 0, 0], "VEC3", False), "interpolation": "STEP"},
                         sampler([0.0, 1.0, 0.0], "SCALAR", "STEP")],
            "channels": [{"sampler": 2, "target": {"path": "translation"}}],
        },
    ]
    document = {
        "asset": {"version": "2.1"},
        "extensionsUsed": ["KHR_lights_punctual", "ERHE_animation"],
        "extensions": {
            "KHR_lights_punctual": {"lights": [{"type": "point", "color": [1.0, 1.0, 1.0], "intensity": 7.0}]},
            "ERHE_animation": {"version": 1, "animations": [
                {"animation": 0, "channels": [
                    {"sampler": 0, "target": {"uid": "lamp"},  "property": "color"},
                    {"sampler": 1, "target": {"uid": "lamp"},  "property": "intensity"},
                    {"sampler": 2, "target": {"uid": "mover"}, "property": "visible"},
                ]},
                {"animation": 1, "placeholder_sampler": 2, "channels": [
                    {"sampler": 0, "target": {"uid": "paint"}, "property": "base_color"},
                    {"sampler": 1, "target": {"uid": "paint"}, "property": "roughness"},
                    {"sampler": 0, "target": {"scene": 0},     "property": "ambient_light"},
                    {"sampler": 3, "target": {"uid": "lamp"},  "property": "cast_shadow"},
                ]},
            ]},
        },
        "buffers": [{"byteLength": len(binary), "uri": "data:application/octet-stream;base64," + base64.b64encode(bytes(binary)).decode("ascii")}],
        "bufferViews": views, "accessors": accessors, "animations": animations,
        "materials": [{"name": "Paint", "uid": "paint", "pbrMetallicRoughness": {"baseColorFactor": [0.25, 0.5, 0.75, 1.0]}}],
        "nodes": [{"name": "Mover", "uid": "mover"},
                  {"name": "Lamp", "uid": "lamp", "extensions": {"KHR_lights_punctual": {"light": 0}}}],
        "scene": 0, "scenes": [{"nodes": [0, 1]}],
    }
    ANIMATION_SOURCE.write_text(json.dumps(document, indent=1), encoding="utf-8")


def animation_file_channels(path):
    """Every animation of a file by name: its channels by (target name, property), each with the interpolation and
    the bit patterns of its keys."""
    doc = read_glb_json(path)
    uri = doc["buffers"][0].get("uri", "")
    if uri.startswith("data:"):
        binary = base64.b64decode(uri.split(",", 1)[1])
    else:
        blob = pathlib.Path(path).read_bytes()
        json_length = int.from_bytes(blob[12:16], "little")
        binary = blob[20 + json_length + 8:]

    def accessor_bits(index):
        accessor = doc["accessors"][index]
        offset = doc["bufferViews"][accessor["bufferView"]].get("byteOffset", 0) + accessor.get("byteOffset", 0)
        return list(struct.unpack_from(f"<{accessor['count'] * ANIMATION_COMPONENTS[accessor['type']]}I", binary, offset))

    names   = {item["uid"]: item["name"] for kind in ("nodes", "materials") for item in doc.get(kind, []) if "uid" in item}
    entries = {entry["animation"]: entry for entry in doc.get("extensions", {}).get("ERHE_animation", {}).get("animations", [])}
    result  = {}
    for index, animation in enumerate(doc.get("animations", [])):
        channels = {}

        def add(target, prop, sampler_index):
            sampler = animation["samplers"][sampler_index]
            channels[(target, prop)] = (sampler.get("interpolation", "LINEAR"), accessor_bits(sampler["input"]), accessor_bits(sampler["output"]))

        for channel in animation["channels"]:
            if "node" in channel["target"]:
                add(doc["nodes"][channel["target"]["node"]]["name"], channel["target"]["path"], channel["sampler"])
        for channel in entries.get(index, {}).get("channels", []):
            target = channel["target"]
            add("<scene>" if "scene" in target else names.get(target.get("uid"), target), channel["property"], channel["sampler"])
        result[animation["name"]] = channels
    return result


def animation_channels(scene_name):
    """The scene's animations as (animation, target, property, components, interpolation, keys), the scene item as <scene>."""
    return sorted(
        (animation["name"], "<scene>" if channel["target"] == scene_name else channel["target"], channel["property"],
         channel["components"], channel["interpolation"], channel["keyframes"])
        for animation in call("get_scene_animations", {"scene_name": scene_name}).get("animations", [])
        for channel in animation["channels"]
    )


def animation_property(scene_name, item_name, prop):
    properties = call("get_item_properties", {"scene_name": scene_name, "item_name": item_name}).get("properties", [])
    entry = next((p for p in properties if p.get("name") == prop), {})
    return entry.get("source"), entry.get("value")


def section_animation():
    S = "animation"
    write_animation_source()
    expected_channels = sorted([
        ("Mixed",      "Mover",   "translation",   3, "Cubic Spline", 3),
        ("Mixed",      "Lamp",    "color",         3, "Cubic Spline", 3),
        ("Mixed",      "Lamp",    "intensity",     1, "Linear",       3),
        ("Mixed",      "Mover",   "visible",       1, "Step",         3),
        ("Properties", "Paint",   "base_color",    3, "Linear",       3),
        ("Properties", "Paint",   "roughness",     2, "Linear",       3),
        ("Properties", "<scene>", "ambient_light", 3, "Linear",       3),
        ("Properties", "Lamp",    "cast_shadow",   1, "Step",         3),
    ])
    source_keys = animation_file_channels(ANIMATION_SOURCE)

    # Import path (Scene_open_operation), then save.
    imported = ANIMATION_SOURCE.name
    mutate("open_scene", {"path": str(ANIMATION_SOURCE)})
    if not check(S, f"scene '{imported}' appears in list_scenes", wait_for_scene(imported)):
        return
    wait_for_async_idle()
    channels = animation_channels(imported)
    check(S, "the import makes every channel, on the light, the material, the node and the scene item", channels == expected_channels, str(channels))

    # An import into a scene that has content, its undo and its redo.
    mutate("import_gltf", {"scene_name": imported, "path": str(ANIMATION_SOURCE)})
    wait_for_async_idle()
    twice = animation_channels(imported)
    mutate("undo", {})
    wait_for_async_idle()
    undone = animation_channels(imported)
    mutate("redo", {})
    wait_for_async_idle()
    redone = animation_channels(imported)
    mutate("undo", {})
    wait_for_async_idle()
    check(S, "a second import adds its own channels; undo takes them away and redo makes them once",
          (len(twice) == 2 * len(expected_channels)) and (undone == expected_channels) and (redone == twice), f"{twice} / {undone} / {redone}")

    saved = wait_for_save(call, mutate("save_scene", {"scene_name": imported, "path": str(ANIMATION_GLB)}))
    if not check(S, "save_scene wrote the scene", bool(saved) and saved.get("saved") and ANIMATION_GLB.is_file(), str(saved)):
        return
    doc = validate_erhe_extensions(S, ANIMATION_GLB, expect_all_extensions=False)
    check(S, "the file declares and carries ERHE_animation", "ERHE_animation" in doc.get("extensions", {}), str(doc.get("extensionsUsed")))
    check(S, "every core animation has a channel and a sampler", all(a.get("channels") and a.get("samplers") for a in doc.get("animations", [])))
    check(S, "the saved channels and their keys are bit-identical to the source", animation_file_channels(ANIMATION_GLB) == source_keys,
          str(animation_file_channels(ANIMATION_GLB)))
    mutate("close_scene", {"scene_name": imported})
    check(S, f"scene '{imported}' closed", wait_for_scene_gone(imported))

    # Scene path (load_scene of an erhe scene).
    reloaded = ANIMATION_GLB.stem
    reload_log_start = len(read_log())
    mutate("load_scene", {"path": str(ANIMATION_GLB)})
    if not check(S, f"scene '{reloaded}' appears in list_scenes", wait_for_scene(reloaded)):
        return
    wait_for_async_idle()
    channels = animation_channels(reloaded)
    check(S, "the reload makes every channel again", channels == expected_channels, str(channels))

    # The reloaded channels play on their targets and leave the authored values.
    watched = {"Mixed": [("Lamp", "intensity"), ("Lamp", "color")], "Properties": [("Paint", "base_color"), ("Paint", "roughness")]}
    for animation, items in watched.items():
        before = [animation_property(reloaded, item, prop) for item, prop in items]
        mutate("animation_playback", {"scene_name": reloaded, "animation": animation, "time": 1.0 / 3.0})
        posed = [animation_property(reloaded, item, prop) for item, prop in items]
        mutate("animation_playback", {"scene_name": reloaded, "animation": animation, "action": "stop"})
        after = [animation_property(reloaded, item, prop) for item, prop in items]
        check(S, f"'{animation}' drives its targets at the playhead and stop returns them to their authored values",
              all(p[0] == "animated" for p in posed) and (after == before) and all(p[1] != b[1] for p, b in zip(posed, before)),
              f"{before} / {posed} / {after}")

    # The ambient_light channel plays on the scene item and leaves the authored value.
    before = animation_property(reloaded, reloaded, "ambient_light")
    mutate("animation_playback", {"scene_name": reloaded, "animation": "Properties", "time": 1.0 / 3.0})
    posed = animation_property(reloaded, reloaded, "ambient_light")
    mutate("animation_playback", {"scene_name": reloaded, "animation": "Properties", "action": "stop"})
    after = animation_property(reloaded, reloaded, "ambient_light")
    check(S, "'ambient_light' of the scene plays at the playhead and stop returns it to its authored value",
          (posed[0] == "animated") and (after == before) and (posed[1] != before[1]), f"{before} / {posed} / {after}")

    # The channel on the undeclared property is kept (the save below), writes nothing and is named once.
    before = animation_property(reloaded, "Lamp", "cast_shadow")
    for time in (0.2, 1.0 / 3.0):
        mutate("animation_playback", {"scene_name": reloaded, "animation": "Properties", "time": time})
    posed = animation_property(reloaded, "Lamp", "cast_shadow")
    mutate("animation_playback", {"scene_name": reloaded, "animation": "Properties", "action": "stop"})
    warnings = [line for line in read_log()[reload_log_start:].splitlines() if "keeps channels that do not play" in line]
    refusals = {channel["property"]: channel["refusal"]
                for animation in call("get_scene_animations", {"scene_name": reloaded}).get("animations", []) for channel in animation["channels"] if channel["refusal"]}
    check(S, "a channel on a property that is not animatable does not play and is named in one warning",
          (posed == before) and (len(warnings) == 1) and ("animation 'Properties'" in warnings[0]) and ("'cast_shadow' of 'Lamp'" in warnings[0]) and
          (refusals == {"cast_shadow": "it is not declared animatable"}), f"{before} / {posed} / {refusals} {warnings}")

    saved = wait_for_save(call, mutate("save_scene", {"scene_name": reloaded, "path": str(ANIMATION_RESAVE_GLB)}))
    check(S, "second save_scene", bool(saved) and saved.get("saved"), str(saved))
    check(S, "the second save holds the same channels, keys and ERHE_animation payload",
          ANIMATION_RESAVE_GLB.is_file() and (animation_file_channels(ANIMATION_RESAVE_GLB) == source_keys) and
          (read_glb_json(ANIMATION_RESAVE_GLB)["extensions"]["ERHE_animation"] == doc["extensions"]["ERHE_animation"]))
    mutate("close_scene", {"scene_name": reloaded})
    check(S, f"scene '{reloaded}' closed", wait_for_scene_gone(reloaded))

    # An asset container has no scene for the ambient_light channel.
    log_start = len(read_log())
    loaded = call("load_asset_file", {"path": str(ANIMATION_SOURCE)})
    warnings = [line for line in read_log()[log_start:].splitlines() if "loads without the channels it cannot make" in line]
    check(S, "a container load names its lost channel in one editor.asset warning for the animation",
          (len(warnings) == 1) and ("] [W] [editor.asset]" in warnings[0]) and ("asset container" in warnings[0]) and
          ("animation 'Properties'" in warnings[0]) and ("'ambient_light' of 'the scene'" in warnings[0]),
          f"{loaded} {warnings}")


# --------------------------------------------------------------------------
# Animation sequences (ERHE_sequences; doc/erhe/usd.md "Animation and sequence prims")
# --------------------------------------------------------------------------

SEQUENCE_GLB        = pathlib.Path("res/editor/scenes/phase6_sequence.glb")
SEQUENCE_RESAVE_GLB = pathlib.Path("res/editor/scenes/phase6_sequence_resave.glb")
SEQUENCE_TIMES      = [0.0, 0.3, 0.55, 1.1, 2.6, 3.3, 4.75, 9.0]


def sequence_state(scene_name):
    """The sequences of the scene and the one it plays, without what a session gives them (ids, the playback)."""
    reply    = call("get_scene_sequence", {"scene_name": scene_name})
    sequence = reply["sequence"]
    if sequence:
        sequence = {key: value for key, value in sequence.items() if key != "id"}
        sequence["clips"] = [{key: value for key, value in clip.items() if key != "animation_id"} for clip in sequence["clips"]]
    nodes   = {node["id"]: node for node in call("get_scene_nodes", {"scene_name": scene_name}).get("nodes", [])}
    folders = {}
    for entry in reply["sequences"]:
        parent = nodes.get(nodes.get(entry["id"], {}).get("parent_id"), {})
        folders[entry["name"]] = parent.get("name")
    return {"names": sorted(entry["name"] for entry in reply["sequences"]), "folders": folders, "sequence": sequence, "lanes": len(reply["lanes"])}


def unique_sequence_names(state):
    """The names without the number a name gets beside its equal."""
    return [re.sub(r"_[0-9]+$", "", name) for name in state["names"]]


def sequence_poses(scene_name, items):
    """The text of each (item, property) at each time of the playing sequence, stopped again after."""
    poses = []
    for time in SEQUENCE_TIMES:
        mutate("animation_playback", {"scene_name": scene_name, "source": "sequence", "time": time})
        poses.append([animation_property(scene_name, item, prop) for item, prop in items])
    mutate("animation_playback", {"scene_name": scene_name, "action": "stop"})
    return poses


def author_sequence(S, scene_name, first, second):
    """Two tracks: `first` trimmed, retimed and reversed, `second` repeated, and a clip whose animation is removed."""
    def edit(**arguments):
        mutate("sequence_edit", {"scene_name": scene_name, **arguments})
        wait_for_async_idle()

    def animation_id(name):
        return next(entry["id"] for entry in call("get_scene_animations", {"scene_name": scene_name})["animations"] if entry["name"] == name)

    for name in ("Upper", "Lower"):
        edit(action="add_track", name=name)
    edit(action="place_clip", animation=first, start=0.2, track=0)
    edit(action="edit_clip", clip=0, name="Trimmed", source_in=0.35, source_out=0.9)
    edit(action="place_clip", animation=first, start=1.0, track=0)
    edit(action="edit_clip", clip=1, name="Retimed", speed=0.7, before="release")
    edit(action="place_clip", animation=first, start=4.0, track=0)
    edit(action="edit_clip", clip=2, name="Reversed", direction="reverse", after="release")
    edit(action="place_clip", animation=second, start=0.5, track=1)
    edit(action="edit_clip", clip=3, name="Repeated", repeat_count=2.3)
    known = {entry["name"] for entry in call("get_scene_animations", {"scene_name": scene_name})["animations"]}
    mutate("set_animation_target", {})
    mutate("create_node", {"scene_name": scene_name, "name": "Passing", "position": [0.0, 0.0, 0.0]})
    wait_for_async_idle()
    mutate("animation_create_key", {"scene_name": scene_name, "items": ["Passing"], "properties": ["visible"], "time": 0.0})
    wait_for_async_idle()
    made = [entry["name"] for entry in call("get_scene_animations", {"scene_name": scene_name})["animations"] if entry["name"] not in known]
    if check(S, f"{scene_name}: one more animation", len(made) == 1, str(made)):
        edit(action="place_clip", animation=made[0], start=20.0, track=1)
        mutate("delete_nodes", {"scene_name": scene_name, "ids": [animation_id(made[0])]})
        wait_for_async_idle()
    sequence_id = call("get_scene_sequence", {"scene_name": scene_name})["sequence"]["id"]
    for prop, value in (("name", "Main"), ("frame_rate", "23.976"), ("end_time", "21.7"), ("loop", "Repeat")):
        mutate("set_item_property", {"item_id": sequence_id, "property": prop, "value": value})
    edit(action="create_sequence", name="Spare")
    mutate("create_scope", {"scene_name": scene_name, "path": "Sequences/Shots"})
    mutate("reparent_item", {"scene_name": scene_name, "item_name": "Main", "parent_name": "Sequences/Shots"})
    wait_for_async_idle()
    folders = sequence_state(scene_name)["folders"]
    check(S, f"{scene_name}: one sequence is in a folder", folders == {"Main": "Shots", "Spare": "Sequences"}, str(folders))


def sequence_round_trip(S, scene_name, items, path, save, load):
    """Saves, reloads and compares; returns the name of the reloaded scene, or None."""
    state = sequence_state(scene_name)
    poses = sequence_poses(scene_name, items)
    check(S, f"{scene_name}: the sequence has its clips, and one lost its animation",
          (len(state["sequence"]["clips"]) == 5) and (state["sequence"]["clips"][4]["animation"] is None), str(state))
    check(S, f"{scene_name}: the sequence moves what it drives", all(len({str(pose[i]) for pose in poses}) > 1 for i in range(len(items))), str(poses))
    log_start = len(read_log())
    if not check(S, f"{scene_name}: saved as {path.name}", save(), ""):
        return None
    warnings = [line for line in read_log()[log_start:].splitlines() if ("sequence" in line) and ("warn" in line.lower())]
    check(S, f"{scene_name}: the save names no sequence as lost", not warnings, str(warnings))
    mutate("close_scene", {"scene_name": scene_name})
    check(S, f"scene '{scene_name}' closed", wait_for_scene_gone(scene_name))
    if not check(S, f"{path.name} opens", load(), ""):
        return None
    wait_for_async_idle()
    mismatches = []
    diff_json(sequence_state(path.stem), state, "sequence", mismatches)
    check(S, f"{path.name}: the reloaded sequence is the saved one, every time bit for bit", not mismatches, str(mismatches[:6]))
    playback = call("get_scene_sequence", {"scene_name": path.stem})["playback"]
    check(S, f"{path.name}: the reloaded scene is stopped", playback["state"] == "stopped", str(playback))
    again = sequence_poses(path.stem, items)
    check(S, f"{path.name}: the reloaded sequence shows the poses of the saved one", again == poses, f"{again} / {poses}")
    return path.stem


def section_sequence():
    S = "sequence"
    write_animation_source()
    imported = ANIMATION_SOURCE.name
    mutate("open_scene", {"path": str(ANIMATION_SOURCE)})
    if not check(S, f"scene '{imported}' appears in list_scenes", wait_for_scene(imported)):
        return
    wait_for_async_idle()
    author_sequence(S, imported, "Mixed", "Properties")
    items = [("Mover", "translation"), ("Lamp", "intensity"), ("Paint", "base_color")]

    def save_gltf(name, path):
        saved = wait_for_save(call, mutate("save_scene", {"scene_name": name, "path": str(path)}))
        return bool(saved) and bool(saved.get("saved")) and path.is_file()

    def load_gltf(path):
        mutate("load_scene", {"path": str(path)})
        return wait_for_scene(path.stem)

    reloaded = sequence_round_trip(S, imported, items, SEQUENCE_GLB, lambda: save_gltf(imported, SEQUENCE_GLB), lambda: load_gltf(SEQUENCE_GLB))
    if reloaded is None:
        return
    doc = validate_erhe_extensions(S, SEQUENCE_GLB, expect_all_extensions=False)
    check(S, "the file carries two sequences and names the one the scene plays",
          (len(doc["extensions"]["ERHE_sequences"]["sequences"]) == 2) and (doc["extensions"]["ERHE_sequences"]["sequences"][doc["scenes"][0]["extensions"]["ERHE_scene"]["sequence"]]["name"] == "Main"),
          str(doc["extensions"].get("ERHE_sequences"))[:300])
    check(S, "second save_scene", save_gltf(reloaded, SEQUENCE_RESAVE_GLB))
    check(S, "the second save holds the same ERHE_sequences payload",
          SEQUENCE_RESAVE_GLB.is_file() and (read_glb_json(SEQUENCE_RESAVE_GLB)["extensions"]["ERHE_sequences"] == doc["extensions"]["ERHE_sequences"]))

    plain = SEQUENCE_GLB.with_name("phase6_sequence_plain.glb")
    mutate("export_gltf", {"scene_name": reloaded, "path": str(plain)})
    check(S, "a plain export carries the same sequences",
          plain.is_file() and (read_glb_json(plain)["extensions"]["ERHE_sequences"] == doc["extensions"]["ERHE_sequences"]))
    plain.unlink(missing_ok=True)

    # The other paths: an import adds the sequences and changes none the scene plays; a prefab and a container name them.
    before = sequence_state(reloaded)
    mutate("import_gltf", {"scene_name": reloaded, "path": str(SEQUENCE_GLB)})
    wait_for_async_idle()
    twice = sequence_state(reloaded)
    mutate("undo", {})
    wait_for_async_idle()
    undone = sequence_state(reloaded)
    mutate("redo", {})
    wait_for_async_idle()
    redone = sequence_state(reloaded)
    mutate("undo", {})
    wait_for_async_idle()
    check(S, "an import into the open scene adds the sequences beside the one it plays; undo takes them away and redo gives them back",
          (unique_sequence_names(twice) == sorted(before["names"] * 2)) and (twice["sequence"] == before["sequence"]) and (undone == before) and (redone == twice),
          f"{twice['names']} / {undone['names']} / {redone['names']}")
    log_start = len(read_log())
    mutate("instantiate_prefab", {"scene_name": reloaded, "path": str(SEQUENCE_RESAVE_GLB), "position": [0.0, 0.0, 0.0]})
    wait_for_async_idle()
    named = [line for line in read_log()[log_start:].splitlines() if "instances do not carry the sequence" in line]
    check(S, "a prefab made of the file names each sequence once and adds none", (len(named) == 2) and (sequence_state(reloaded) == before), str(named))
    mutate("close_scene", {"scene_name": reloaded})
    check(S, f"scene '{reloaded}' closed", wait_for_scene_gone(reloaded))
    loaded = call("load_asset_file", {"path": str(SEQUENCE_RESAVE_GLB)})
    check(S, "the file loads as an asset container with its animations", loaded.get("animation_count") == 2, str(loaded))
    if check(S, "the container opens as a scene", load_gltf(SEQUENCE_RESAVE_GLB)):
        wait_for_async_idle()
        check(S, "and the scene it opens as has the sequence", sequence_state(SEQUENCE_RESAVE_GLB.stem) == before, str(sequence_state(SEQUENCE_RESAVE_GLB.stem))[:400])
        mutate("close_scene", {"scene_name": SEQUENCE_RESAVE_GLB.stem})
        check(S, f"scene '{SEQUENCE_RESAVE_GLB.stem}' closed", wait_for_scene_gone(SEQUENCE_RESAVE_GLB.stem))


def section_usd_sequence():
    S = "usd-sequence"
    if not usd_support_available():
        skip(S, "USD sequence round trip", "editor built without USD support")
        return
    scene_name = "time_samples"
    if not usd_open_scene(S, USD_DATA_DIR / "time_samples.usda", scene_name):
        return
    wait_for_async_idle()
    # A second animation: the file's samples are the keys of both, so each has to find its own again.
    mutate("set_animation_target", {})
    for time, value in ((0.0, "true"), (1.0, "false"), (1.5, "true")):
        mutate("set_item_property", {"item_id": usd_item_id(scene_name, "node", "not_sampled"), "property": "visible", "value": value})
        mutate("animation_create_key", {"scene_name": scene_name, "items": ["not_sampled"], "properties": ["visible"], "time": time})
        wait_for_async_idle()
        mutate("animation_playback", {"scene_name": scene_name, "action": "stop"})
    blink = [entry for entry in call("get_scene_animations", {"scene_name": scene_name})["animations"] if entry["name"] != scene_name]
    if not check(S, "a second animation is keyed", len(blink) == 1, str(blink)):
        return
    mutate("set_item_property", {"item_id": blink[0]["id"], "property": "name", "value": "Blink"})
    author_sequence(S, scene_name, scene_name, "Blink")
    items = [("animated", "translation"), ("animated", "rotation"), ("not_sampled", "visible")]
    path  = USD_SAVE_DIR / "usd_sequence.usda"

    def load():
        return usd_open_scene(S, path, path.stem)

    counts = lambda name: {entry["name"]: len(entry["channels"]) for entry in call("get_scene_animations", {"scene_name": name})["animations"]}
    channels = counts(scene_name)
    reloaded = sequence_round_trip(S, scene_name, items, path, lambda: usd_save_scene(S, scene_name, path), load)
    if reloaded is None:
        return
    check(S, "each animation has its own channels again", counts(reloaded) == channels, f"{counts(reloaded)} / {channels}")
    second = USD_SAVE_DIR / "usd_sequence_2.usda"
    if usd_save_scene(S, reloaded, second):
        check(S, "second save is textually identical", path.read_text(encoding="utf-8") == second.read_text(encoding="utf-8"))
    before = sequence_state(reloaded)
    mutate("import_usd", {"scene_name": reloaded, "path": str(path)})
    wait_for_async_idle()
    twice = sequence_state(reloaded)
    mutate("undo", {})
    wait_for_async_idle()
    undone = sequence_state(reloaded)
    check(S, "an import into the open scene adds the sequences beside the one it plays, and undo takes them away",
          (unique_sequence_names(twice) == sorted(before["names"] * 2)) and (twice["sequence"] == before["sequence"]) and (undone == before), f"{twice['names']} / {undone['names']}")
    usd_close_scene(S, reloaded)


def section_usd_corner_frames():
    S = "usd-corner-frames"
    if not usd_support_available():
        skip(S, "USD corner frame round trip", "editor built without USD support")
        return
    from normal_edit_verify import Editor, frame_entries, gpu_vertex, select

    if not usd_open_scene(S, USD_DATA_DIR / "cube.usda", "cube"):
        return
    e = Editor(CLIENT)
    e.scene = "cube"
    plain, box, flipped, partial = "cube", "cf_box", "cf_flipped", "cf_partial"
    e.scene_call("create_shape", {"shape": "box",       "name": box})
    e.scene_call("create_shape", {"shape": "box",       "name": flipped, "position": [3.0, 0.0, 0.0]})
    e.scene_call("create_shape", {"shape": "uv_sphere", "name": partial, "position": [6.0, 0.0, 0.0]})
    e.settle()

    # A frame of its own for every corner of the box: hard edges, split tangents, both handednesses.
    corners = list(range(e.counts(box)["corners"]))
    frames = []
    for corner in corners:
        a = 0.7 * (corner + 1)
        frames.append({
            "normal":     [math.cos(a), math.sin(a), 0.3],
            "tangent":    [0.2, math.cos(2.0 * a), math.sin(3.0 * a)],
            "handedness": -1 if (corner % 3) == 0 else 1,
        })
    e.set_frames(box, corners=corners, frames=frames)
    # A normal command: one face of a box mirrored, its frames otherwise the generated ones.
    before_flip = frame_entries(e.frames(flipped, corners=[0, 1, 2, 3]))
    select(e, flipped, "face", [0])
    e.call("flip_mesh_handedness")
    e.settle()
    after_flip = frame_entries(e.frames(flipped, corners=[0, 1, 2, 3]))
    check(S, "flip_mesh_handedness mirrored the four corners",
          all(after_flip[c]["handedness"] == -before_flip[c]["handedness"] for c in after_flip), str(after_flip))
    e.set_frames(partial, corners=[0, 7, 8], normal=[0.3, 0.5, 0.9], tangent=[1.0, 0.2, 0.0], handedness=-1)

    nodes = (plain, box, flipped, partial)
    before = {node: e.all_frames(node) for node in nodes}
    positions = {node: e.positions(node) for node in nodes}
    gpu = {node: e.gpu(node) for node in nodes}
    stored = [entry["stored"]["tangent"] for entry in before[partial]["corners"]]
    check(S, "some corners of the sphere store a tangent and some do not", any(stored) and not all(stored), f"{sum(stored)} of {len(stored)}")
    check(S, "the cube of the file stores no tangent", not any(entry["stored"]["tangent"] for entry in before[plain]["corners"]))

    path = USD_SAVE_DIR / "usd_corner_frames.usda"
    if not usd_save_scene(S, e.scene, path):
        return
    text = path.read_text(encoding="utf-8")
    check(S, "three meshes write tangents and bitangents, the cube none",
          (text.count("primvars:tangents") == 3) and (text.count("primvars:bitangents") == 3), str(text.count("primvars:tangents")))
    usd_close_scene(S, e.scene)
    if not usd_open_scene(S, path, path.stem):
        return
    e.scene = path.stem
    e.settle()

    def largest_difference(node, loaded):
        return max(
            abs(x - y)
            for a, b in zip(before[node]["corners"], loaded["corners"]) for key in ("normal", "tangent") for x, y in zip(a[key], b[key])
        )

    for node in nodes:
        loaded = e.all_frames(node)
        # A load numbers the points in the order the facets use them, so a corner is known by its facet and its position.
        points = e.positions(node)
        placed = lambda reply, at: [(x["facet"], x["handedness"], at[x["vertex"]]) for x in reply["corners"]]
        check(S, f"{node}: every corner has its place and handedness",
              placed(loaded, points) == placed(before[node], positions[node]) and bool(loaded["corners"]))
        difference = largest_difference(node, loaded)
        check(S, f"{node}: every corner has its normal and tangent", difference < 1e-6, f"off by {difference}")
        streams = e.gpu(node)
        different = [
            (corner, usage) for corner in range(len(loaded["corners"])) for usage in ("normal", "tangent")
            if gpu_vertex(streams, usage, corner) != gpu_vertex(gpu[node], usage, corner)
        ]
        check(S, f"{node}: GPU normals and tangents bit for bit", not different, f"{len(different)} differ, first {different[:4]}")

    second = USD_SAVE_DIR / "usd_corner_frames_2.usda"
    if usd_save_scene(S, e.scene, second):
        frame_lines = lambda file: [line for line in file.read_text(encoding="utf-8").splitlines() if ("normals" in line) or ("tangents" in line)]
        check(S, "a second save writes the same normals and tangents", frame_lines(path) == frame_lines(second))
    usd_close_scene(S, e.scene)

    wrong = USD_SAVE_DIR / "usd_corner_frames_wrong_size.usda"
    USD_ARTIFACTS.append(wrong)
    wrong.write_text((USD_DATA_DIR / "cube.usda").read_text(encoding="utf-8").replace(
        "        texCoord2f[] primvars:st",
        '        float3[] primvars:tangents = [(1, 0, 0), (0, 1, 0)] (interpolation = "faceVarying")\n        texCoord2f[] primvars:st', 1), encoding="utf-8")
    if not usd_open_scene(S, wrong, wrong.stem):
        return
    e.scene = wrong.stem
    e.settle()
    check(S, "a wrong-sized array is ignored", not any(entry["stored"]["tangent"] for entry in e.all_frames(plain)["corners"]))
    check(S, "a wrong-sized array is reported in the log",
          "`primvars:tangents` is ignored: it has 2 values and its interpolation 'faceVarying' needs 24" in read_log())
    usd_close_scene(S, e.scene)


# --------------------------------------------------------------------------
# Section 10: folders and instances in a glTF scene file
# --------------------------------------------------------------------------

WORK_DIRECTORIES = []  # removed once the editor has exited, which holds the editor assets of the scenes in them
INSTANCE_SOURCES = ["references_arcs", "references", "references_override", "references_variants", "references_scope_target",
                    "variant_arcs"]
# What the save names of a source, by a part of its text.
INSTANCE_LOSSES = {"references_variants": ["'localVariant'"], "variant_arcs": ["'modelVariant'", "'shadingVariant'"]}


def make_work_directory(prefix):
    WORK_DIRECTORIES.append(pathlib.Path(tempfile.mkdtemp(prefix=prefix)).resolve())
    return WORK_DIRECTORIES[-1]


def tree_state(scene_name, below=None):
    """{path in the file: what the prim is}, without the content library; below is the name of an import root to look at alone."""
    nodes = [node for node in call("get_scene_nodes", {"scene_name": scene_name})["nodes"] if not node["name"].startswith("Rendertarget")]
    by_id = {node["id"]: node for node in nodes}

    def path_of(node):
        parent = by_id.get(node.get("parent_id"))
        prefix = "" if ((parent is None) or parent["import_root"]) else path_of(parent) + "/"
        return prefix + node["name"]

    def root_of(node):
        while (node is not None) and not node["import_root"]:
            node = by_id.get(node.get("parent_id"))
        return node["name"] if node else None

    result = {}
    for node in nodes:
        path = path_of(node)
        is_made_again = node["name"] in ("Camera", "Key Light", "Fill Light")  # by an open or an import of a file without one
        if node["import_root"] or (root_of(node) != below and below is not None) or (path.split("/")[0] in LIBRARY_SCOPE_NAMES) or is_made_again:
            continue
        entry = {"type": node["type"], "locked": node["locked"], "active": node["active"]}
        for field in ("position", "rotation_xyzw", "scale"):
            entry[field] = round_vec(node.get(field) or [])
        properties = call("get_item_properties", {"scene_name": scene_name, "item_id": node["id"]})["properties"]
        entry["visible"] = next(p.get("value") for p in properties if p["name"] == "visible")
        if node["type"] not in ("Scope", "Typed", "Material"):
            details = call("get_node_details", {"scene_name": scene_name, "node_id": node["id"]})
            entry["world"] = round_vec(details["world_position"])
            entry["materials"] = (details.get("mesh") or {}).get("materials")
            entry["arcs"]  = [[os.path.basename(arc["source_path"]), arc["prim_path"], arc["kind"], arc["variant_selections"]] for arc in details["composition_arcs"]]
        while path in result:
            path += "'"
        result[path] = entry
    return result


def check_same_tree(section, label, state, expected):
    mismatches = []
    diff_json(state, expected, "tree", mismatches)
    check(section, label, bool(expected) and not mismatches, f"{len(expected)} prims, {mismatches[:6]}")


def write_scene_file(path, nodes=(), files=()):
    """A glTF scene file without a content library, whose external assets are one per file."""
    document = {
        "asset": {"version": "2.1", "minVersion": "2.1"},
        "extensionsUsed": ["ERHE_node", "ERHE_scene"],
        "scene": 0,
        "scenes": [{"extensions": {"ERHE_scene": {"ambient_light": [0, 0, 0, 0], "enable_physics": False}}}],
    }
    if nodes:
        document["scenes"][0]["nodes"] = list(range(len(nodes)))
        document["nodes"] = list(nodes)
    if files:
        document["files"]          = [{"uri": name, "mimeType": "model/gltf+json"} for name in files]
        document["externalAssets"] = [{"file": index, "name": name} for index, name in enumerate(files)]
    path.write_text(json.dumps(document), encoding="utf-8")
    return path


def close_tree(section, scene_name):
    mutate("close_scene", {"scene_name": scene_name})
    if not wait_for_scene_gone(scene_name):
        check(section, f"scene '{scene_name}' closed", False)


def save_tree(scene_name, path):
    answer = wait_for_save(call, mutate("save_scene", {"scene_name": scene_name, "path": str(path)}))
    if not answer.get("saved"):
        raise RuntimeError(f"save_scene {path.name}: {answer}")
    return answer.get("lost_content") or []


def open_tree(path):
    mutate("load_scene", {"path": str(path)})
    if not wait_for_scene(path.stem):
        raise RuntimeError(f"{path.name} did not open")
    wait_for_async_idle()
    return path.stem


def file_content(path):
    """The document without the names of the files that belong to it."""
    document = read_glb_json(path)
    for buffer in document.get("buffers", []):
        buffer.pop("uri", None)
    document["scenes"][0]["extensions"]["ERHE_scene"].pop("editor_asset", None)
    return document


def check_file_round_trip(section, label, scene_name, directory, expected_loss=()):
    """Saves the scene as .gltf and .glb and opens each; closes the scene."""
    expected = tree_state(scene_name)
    paths    = [directory / f"{label}_saved{suffix}" for suffix in (".gltf", ".glb")]
    for path in paths:
        lost = save_tree(scene_name, path)
        check(section, f"{path.name}: the save names what the file cannot hold and nothing else",
              (len(lost) == len(expected_loss)) and all(any(name in entry for entry in lost) for name in expected_loss), str(lost))
    close_tree(section, scene_name)
    for path in paths:
        opened = open_tree(path)
        check_same_tree(section, f"{path.name}: the opened scene has the same tree", tree_state(opened), expected)
        again = directory / f"{label}_again{path.suffix}"
        save_tree(opened, again)
        mismatches = []
        diff_json(file_content(again), file_content(path), "file", mismatches)
        check(section, f"{path.name}: a second save has the same content", not mismatches, str(mismatches[:6]))
        close_tree(section, opened)
    validate_erhe_extensions(section, paths[1], expect_all_extensions=False)

    target = open_tree(write_scene_file(directory / "target.gltf"))
    before = tree_state(target)
    mutate("import_gltf", {"scene_name": target, "path": str(paths[0])})
    wait_until(lambda: tree_state(target) != before)
    wait_for_async_idle()
    imported = tree_state(target, below=paths[0].name)
    after    = tree_state(target)
    check_same_tree(section, f"{paths[0].name}: an import into another scene has the same tree", imported, expected)
    for tool, state in (("undo", before), ("redo", after)):
        mutate(tool)
        wait_for_async_idle()
        check(section, f"{paths[0].name}: {tool} of the import", tree_state(target) == state)
    from_import = directory / f"{label}_from_import.gltf"
    save_tree(target, from_import)
    close_tree(section, target)
    opened = open_tree(from_import)
    check_same_tree(section, f"{label}: a scene saved after the import has the same tree", tree_state(opened), expected)
    return opened


def material_parent(scene_name, name):
    return next((node["parent"] for node in call("get_scene_nodes", {"scene_name": scene_name})["nodes"] if node["name"] == name), None)


def section_gltf_folders():
    S         = "gltf-folders"
    directory = make_work_directory("gltf_folders_")
    scene = open_tree(write_scene_file(directory / "source.gltf"))
    node_id = lambda name: usd_item_id(scene, "node", name)
    mutate("create_node", {"scene_name": scene, "name": "Holder", "position": [1.0, 2.0, 3.0]})
    wait_for_async_idle()
    for path in ("Outer/Inner/Deep", "Empty", "Holder/Below", "Materials/Moved", "Materials/Kept"):
        mutate("create_scope", {"scene_name": scene, "path": path})
    mutate("create_node",  {"scene_name": scene, "name": "Inside", "parent_node_id": node_id("Inner"), "position": [4.0, 0.0, 0.0]})
    for name, parent in (("In Folder", "Outer"), ("In Moved", "Moved")):
        mutate("create_material", {"scene_name": scene, "name": name, "parent_id": node_id(parent)})
    wait_for_async_idle()
    mutate("create_shape", {"scene_name": scene, "shape": "box", "name": "Box", "size": [1.0, 1.0, 1.0], "position": [0.0, 1.0, 0.0], "motion_mode": "static",
                            "parent_node_id": node_id("Below")})
    wait_for_async_idle()
    mutate("reparent_item", {"scene_name": scene, "item_id": node_id("Moved"), "parent_id": call("get_scene_nodes", {"scene_name": scene})["nodes"][0]["parent_id"]})
    mutate("set_item_property", {"scene_name": scene, "item_id": node_id("Inner"), "property": "visible", "value": False})
    mutate("lock_items", {"scene_name": scene, "ids": [node_id("Empty"), node_id("Below")]})
    wait_for_async_idle()
    state = tree_state(scene)
    check(S, "the scene has its folders", {"Outer/Inner/Deep", "Empty", "Holder/Below", "Moved"} <= set(state), str(sorted(state)))
    opened = check_file_round_trip(S, "folders", scene, directory)
    check(S, "a material in a folder comes back there", (material_parent(opened, "In Folder"), material_parent(opened, "In Moved")) == ("Outer", "Moved"),
          f"{material_parent(opened, 'In Folder')}, {material_parent(opened, 'In Moved')}")
    close_tree(S, opened)

    # A node in a folder of the content library is no node of a glTF file.
    scene = open_tree(write_scene_file(directory / "source.gltf"))
    mutate("create_scope", {"scene_name": scene, "path": "Materials/Metals"})
    mutate("create_node", {"scene_name": scene, "name": "Stray", "parent_node_id": node_id("Metals")})
    wait_for_async_idle()
    lost = save_tree(scene, directory / "stray.gltf")
    check(S, "the save names a node in a folder of the library", (len(lost) == 1) and ("'Stray'" in lost[0]), str(lost))
    close_tree(S, scene)


def section_gltf_instances():
    S = "gltf-instances"
    if not usd_support_available():
        skip(S, "instances of USD files in a glTF scene", "this editor is built without USD")
        return
    directory = make_work_directory("gltf_instances_")
    for path in USD_DATA_DIR.glob("*.usda"):
        shutil.copy(path, directory)
    for source in INSTANCE_SOURCES:
        scene = open_tree(write_scene_file(directory / "source.gltf"))
        mutate("import_usd", {"scene_name": scene, "path": str(directory / f"{source}.usda")})
        wait_until(lambda: tree_state(scene))
        wait_for_async_idle()
        state = tree_state(scene)
        check(S, f"{source}: the scene has instances", any(entry.get("arcs") for entry in state.values()))
        if source == "references_arcs":  # an override in the target of the second arc that the first one has too
            clone = next(node for node in call("get_scene_nodes", {"scene_name": scene})["nodes"] if (node["name"] == "In") and (node["parent"] == "Same"))
            mutate("set_item_property", {"scene_name": scene, "item_id": clone["id"], "property": "visible", "value": False})
            mutate("create_material", {"scene_name": scene, "name": "Paint"})
            wait_for_async_idle()
            bar = next(node for node in call("get_scene_nodes", {"scene_name": scene})["nodes"] if node["name"] == "bar")
            mutate("assign_mesh_material", {"scene_name": scene, "mesh_id": bar["id"], "material_name": "Paint"})
            wait_for_async_idle()
            check(S, f"{source}: a mesh of an instance has a material of the scene", any(entry.get("materials") == ["Paint"] for entry in tree_state(scene).values()))
        opened = check_file_round_trip(S, source, scene, directory, INSTANCE_LOSSES.get(source, []))
        if source == "references_arcs":
            state = tree_state(opened)
            mutate("reload_prefab", {"path": str(directory / "reftarget.usda")})
            wait_for_async_idle()
            check_same_tree(S, f"{source}: a reload of one of the files keeps the arcs and overrides", tree_state(opened), state)
        close_tree(S, opened)

    # A point instancer and its prototypes have no glTF form; its instances do.
    scene = open_tree(write_scene_file(directory / "source.gltf"))
    mutate("import_usd", {"scene_name": scene, "path": str(directory / "point_instancer.usda")})
    wait_until(lambda: "World" in tree_state(scene))
    wait_for_async_idle()
    instances = {path: entry for path, entry in tree_state(scene).items() if entry.get("arcs")}
    lost      = save_tree(scene, directory / "instancer.gltf")
    check(S, "point_instancer: the save names the instancer and its prototypes", len(lost) == 3 and all(any(f"'{name}'" in entry for entry in lost) for name in ("Scatter", "BoxProto", "BallProto")), str(lost))
    close_tree(S, scene)
    opened = open_tree(directory / "instancer.gltf")
    check_same_tree(S, "point_instancer: its instances come back", {path: entry for path, entry in tree_state(opened).items() if entry.get("arcs")}, instances)
    close_tree(S, opened)

    # A file that instantiates itself through another one, and one that names a file that is not there.
    (directory / "cycle.usda").write_text('#usda 1.0\n(\n    defaultPrim = "Ring"\n)\n\ndef Xform "Ring" (\n    references = @cycle.gltf@\n)\n{\n}\n', encoding="utf-8")
    for label, file_name in (("cycle", "cycle.usda"), ("missing", "not_there.usda")):
        path = directory / f"{label}.gltf"
        write_scene_file(path, files=(file_name, "reftarget.usda"), nodes=({"name": "Carrier", "externalAsset": 0, "extensions": {"ERHE_node": {
            "flags": ["content", "visible", "show_in_ui"],
            "arcs": [{"external_asset": 0, "prim_path": "/Ring"}, {"external_asset": 1, "prim_path": "/Widget"}]}}},))
        opened = open_tree(path)
        state  = tree_state(opened)
        arcs   = [[file_name, "/Ring", "reference", []], ["reftarget.usda", "/Widget", "reference", []]]
        check(S, f"{label}: the scene opens with both arcs and the content of the second", (state.get("Carrier", {}).get("arcs") == arcs) and ("Carrier/Widget/plate" in state), str(state)[:400])
        again = directory / f"{label}_again.gltf"
        if label == "cycle":
            answer = wait_for_save(call, mutate("save_scene", {"scene_name": opened, "path": str(path)}))
            check(S, "cycle: a save onto the file that would contain itself is refused", not answer.get("saved") and ("contain itself" in json.dumps(answer)), str(answer)[:300])
        else:
            save_tree(opened, again)
            check(S, "missing: a save writes the arc again", [arc.get("prim_path") for arc in file_content(again)["nodes"][0]["extensions"]["ERHE_node"].get("arcs", [])] == ["/Ring", "/Widget"])
        close_tree(S, opened)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    add_editor_arguments(parser)
    parser.add_argument("--gltf-validator", help="path to the Khronos gltf_validator executable")
    parser.add_argument("--blender", help="path to the Blender executable")
    parser.add_argument("--usdchecker", help="path to the OpenUSD usdchecker executable")
    parser.add_argument("--only-animation", action="store_true", help="run only the animation group (ERHE_animation channels)")
    parser.add_argument("--only-sequence", action="store_true", help="run only the animation sequence group, in both formats")
    parser.add_argument("--only-corner-frames", action="store_true", help="run only the USD corner frame group")
    parser.add_argument("--only-instances", action="store_true", help="run only the folders and instances of glTF scenes")
    parser.add_argument("--keep-files", action="store_true", help="keep the saved .glb test artifacts")
    arguments = parser.parse_args()

    global CLIENT
    with editor_client(arguments) as CLIENT:
        result = run(arguments)
    for directory in WORK_DIRECTORIES:
        shutil.rmtree(directory, ignore_errors=True)
    if (result == 0) and not arguments.keep_files:
        remove_artifacts(is_editor_running=(arguments.port != 0))
    return result


def remove_artifacts(is_editor_running):
    """Removes the files the sections saved. An editor holds the editor asset of a scene that it saved open until it
    exits, and Windows removes no open file."""
    scenes = [E2E_GLB, E2E_RESAVE_GLB, FOREIGN_GLB, PREFAB_RESAVE_GLB, R6_GLTF, R6_RESAVE_GLTF, GLTF_VARIANTS_SAVE,
              AMBIENT_LOCAL_GLB, AMBIENT_STYLE_GLB, STATIC_COMPOUND_GLTF, STATIC_COMPOUND_RESAVE_GLTF, ANIMATION_SOURCE,
              ANIMATION_GLB, ANIMATION_RESAVE_GLB, SEQUENCE_GLB, SEQUENCE_RESAVE_GLB]
    for artifact in scenes + R6_BUFFERS + STATIC_COMPOUND_BUFFERS + USD_ARTIFACTS:
        artifact.unlink(missing_ok=True)
    if not is_editor_running:
        for scene in scenes:
            scene.with_suffix(".erhe_editor").unlink(missing_ok=True)


def run(arguments):
    sections = [
        section_build_scene,
        section_save_and_validate,
        section_definitions_full_data,
        section_reload_and_diff,
        section_rig_reload,
        section_asset_references,
        section_static_compound_fold,
        section_prefab_scene,
        lambda: section_foreign_tools(arguments.gltf_validator, arguments.blender),
        lambda: section_usd_round_trip(arguments.usdchecker),
        section_gltf_variants,
        section_scene_ambient_light,
        section_animation,
        section_sequence,
        section_usd_sequence,
        section_usd_corner_frames,
        section_gltf_folders,
        section_gltf_instances,
    ]
    if arguments.only_instances:
        sections = [section_gltf_folders, section_gltf_instances]
    if arguments.only_corner_frames:
        sections = [section_usd_corner_frames]
    if arguments.only_animation:
        sections = [section_animation]
    if arguments.only_sequence:
        sections = [section_sequence, section_usd_sequence]
    for section in sections:
        name = getattr(section, "__name__", "lambda section")
        print(f"\n=== {name} ===")
        try:
            section()
        except Exception as error:  # keep sweeping; report the wreck
            check(name, "section completed without exception", False, repr(error))

    print("\n===== SUMMARY =====")
    failed = [r for r in RESULTS if not r[2]]
    print(f"total={len(RESULTS)} pass={len(RESULTS) - len(failed)} fail={len(failed)}")
    for section, name, _, detail in failed:
        print(f"  FAIL {section}: {name} -- {detail}")

    if arguments.keep_files:
        print(f"(kept {E2E_GLB}, {E2E_RESAVE_GLB}, {FOREIGN_GLB}, {PREFAB_RESAVE_GLB}, {R6_GLTF} and {R6_RESAVE_GLTF})")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
