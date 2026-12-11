#!/usr/bin/env python3
"""Compares erhe's texture graph against Material Maker node by node
(doc/editor/texture_graph.md "Parity export").

Both sides export every node output of one .ptex as PNG plus a manifest.json
in the same format; this script pairs the outputs by Material Maker node path
and port, measures the differences and writes an HTML report.

- erhe side: a running editor (MCP, --port) imports the .ptex with groups
  flattened, so every Material Maker node is a node of one graph, then
  texture_graph_export_png renders each output slot whose node records its
  Material Maker source.
- Material Maker side: --mm-dir names a directory that `material_maker
  --export-nodes` wrote, or --mm-command runs it (a template with {ptex},
  {out} and {size}).

A mismatching output whose upstream outputs all match is a root mismatch; the
others inherit theirs from upstream and are listed below the roots.

Usage:
  python3 scripts/material_maker_parity.py <file.ptex> --out <dir>
      [--mm-dir <dir> | --mm-command "<cmd>"] [--size 512] [--port 3743]
      [--tolerance 0.03] [--node <mm node path>]...
"""

from __future__ import annotations

import argparse
import html
import json
import os
import pathlib
import subprocess
import sys

import numpy as np
from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from erhe_mcp import McpClient, wait_for_server  # noqa: E402


def file_key(node_path: str) -> str:
    return node_path.replace("/", "__")


def export_erhe(client: McpClient, ptex: pathlib.Path, out_dir: pathlib.Path, size: int, only: set[str]) -> dict:
    out_dir.mkdir(parents=True, exist_ok=True)
    scene = client.call("get_active_scene")["active_scene"]
    name = f"parity {ptex.stem}"
    imported = client.call(
        "texture_graph_import_material_maker",
        {"scene_name": scene, "path": str(ptex), "name": name, "groups": "flatten", "material": "none"},
        timeout_s=120.0,
    )
    graph_name = imported["name"]
    client.call("set_texture_graph_target", {"scene_name": scene, "graph_texture": graph_name})
    graph = client.call("get_texture_graph", timeout_s=60.0)
    outputs = []
    upstream: dict[str, set[str]] = {}
    by_id = {node["id"]: node for node in graph["nodes"]}
    for link in graph.get("links", []):
        sink = by_id.get(link["sink_node_id"], {}).get("source", {}).get("node")
        source = by_id.get(link["source_node_id"], {}).get("source", {}).get("node")
        if sink and source and (sink != source):
            upstream.setdefault(sink, set()).add(source)
    for node in graph["nodes"]:
        source = node.get("source")
        if not source or (only and source["node"] not in only):
            continue
        for slot, port in enumerate(source.get("ports", [])):
            if port < 0:
                continue
            file_name = f"{file_key(source['node'])}.{port}.png"
            entry = {
                "node": source["node"],
                "type": source["type"],
                "port": port,
                "value_type": node["outputs"][slot]["value_type"] if slot < len(node["outputs"]) else None,
                "file": file_name,
                "glsl": f"{file_key(source['node'])}.{port}.glsl",
                "seed": node["parameters"].get("seed"),
                "parameters": node["parameters"],
                "erhe_node": {"id": node["id"], "name": node["name"], "type": node["type"], "slot": slot},
            }
            try:
                client.call(
                    "texture_graph_export_png",
                    {
                        "node_id": node["id"], "output_slot": slot, "path": str(out_dir / file_name), "width": size, "height": size,
                        "glsl_path": str(out_dir / entry["glsl"]),
                    },
                    timeout_s=120.0,
                )
            except RuntimeError as error:
                entry["error"] = str(error)
            outputs.append(entry)
    manifest = {
        "tool": "erhe",
        "source": str(ptex),
        "size": size,
        "graph_texture": graph_name,
        "upstream": {key: sorted(value) for key, value in upstream.items()},
        "outputs": outputs,
    }
    (out_dir / "manifest.json").write_text(json.dumps(manifest, indent=1))
    return manifest


def load_rgba(path: pathlib.Path) -> np.ndarray:
    return np.asarray(Image.open(path).convert("RGBA"), dtype=np.float32) / 255.0


def compare(mm: np.ndarray, erhe: np.ndarray, value_type: str | None, tolerance: float) -> dict:
    if mm.shape != erhe.shape:
        erhe = np.asarray(Image.fromarray((erhe * 255.0).astype(np.uint8)).resize((mm.shape[1], mm.shape[0]), Image.BILINEAR), dtype=np.float32) / 255.0
    channels = 1 if value_type in ("f", "grayscale") else (3 if value_type in ("rgb",) else 4)
    a = mm[:, :, :channels]
    b = erhe[:, :, :channels]
    diff = np.abs(a - b).max(axis=2)
    block = max(1, mm.shape[0] // 64)
    height = (diff.shape[0] // block) * block
    width = (diff.shape[1] // block) * block
    low_a = a[:height, :width].reshape(height // block, block, width // block, block, channels).mean(axis=(1, 3))
    low_b = b[:height, :width].reshape(height // block, block, width // block, block, channels).mean(axis=(1, 3))
    flipped = np.abs(a[::-1] - b).max(axis=2).mean()
    return {
        "mae": float(diff.mean()),
        "max": float(diff.max()),
        "over": float((diff > tolerance).mean()),
        "low_mae": float(np.abs(low_a - low_b).max(axis=2).mean()),
        "flipped_mae": float(flipped),
        "diff": diff,
    }


def parameter_differences(mm: dict, erhe: dict) -> list[str]:
    result = []
    for key in sorted(set(mm) | set(erhe)):
        if key not in erhe:
            result.append(f"{key}: mm {mm[key]!r}, erhe -")
        elif key not in mm:
            continue  # erhe-only parameters (types, sizes) say nothing about a mismatch
        else:
            a, b = mm[key], erhe[key]
            if isinstance(a, (int, float)) and isinstance(b, (int, float)):
                if abs(float(a) - float(b)) > 1.0e-4 * max(1.0, abs(float(a))):
                    result.append(f"{key}: mm {a}, erhe {b}")
            elif a != b:
                result.append(f"{key}: mm {json.dumps(a)[:80]}, erhe {json.dumps(b)[:80]}")
    return result


def write_report(out_dir: pathlib.Path, rows: list[dict], mm_dir: pathlib.Path, erhe_dir: pathlib.Path, ptex: pathlib.Path, tolerance: float) -> pathlib.Path:
    diff_dir = out_dir / "diff"
    diff_dir.mkdir(parents=True, exist_ok=True)
    lines = [
        "<!DOCTYPE html><html><head><meta charset='utf-8'><title>Material Maker parity</title>",
        "<style>body{font-family:sans-serif;background:#222;color:#ddd}table{border-collapse:collapse}"
        "td,th{border:1px solid #444;padding:4px;vertical-align:top}img{width:192px;height:192px;image-rendering:pixelated}"
        ".root{background:#4a2020}.inherited{background:#3a3220}.match{background:#203a20}.missing{background:#333}"
        "pre{white-space:pre-wrap;max-width:420px;margin:0}</style></head><body>",
        f"<h1>{html.escape(ptex.name)}</h1><p>tolerance {tolerance}; columns: Material Maker, erhe, |difference| x4</p>",
        "<table><tr><th>node / port</th><th>verdict</th><th>metrics</th><th>Material Maker</th><th>erhe</th><th>difference</th><th>seed / parameters</th></tr>",
    ]
    for row in rows:
        metrics = row.get("metrics")
        diff_cell = ""
        if metrics is not None:
            diff_path = diff_dir / row["file"]
            Image.fromarray(np.clip(metrics["diff"] * 4.0 * 255.0, 0, 255).astype(np.uint8)).save(diff_path)
            diff_cell = f"<img src='{html.escape(os.path.relpath(diff_path, out_dir))}'>"
        metric_text = "" if metrics is None else (
            f"mae {metrics['mae']:.4f}\nmax {metrics['max']:.3f}\nover {100.0 * metrics['over']:.2f}%\n"
            f"low mae {metrics['low_mae']:.4f}\nflipped mae {metrics['flipped_mae']:.4f}"
        )
        mm_image = mm_dir / row["file"]
        erhe_image = erhe_dir / row["file"]
        shader_links = []
        for label, glsl in (("Material Maker GLSL", mm_dir / row["file"].replace(".png", ".glsl")), ("erhe GLSL", erhe_dir / row["file"].replace(".png", ".glsl"))):
            if glsl.exists():
                shader_links.append(f"<a href='{html.escape(os.path.relpath(glsl, out_dir))}'>{label}</a>")
        lines.append(
            f"<tr class='{row['verdict'].split()[0]}'>"
            f"<td><b>{html.escape(row['node'])}</b><br>port {row['port']}<br>{html.escape(row.get('type') or '')}<br>{html.escape(row.get('erhe') or '')}</td>"
            f"<td>{html.escape(row['verdict'])}</td><td><pre>{html.escape(metric_text)}</pre></td>"
            f"<td>{'<img src=' + repr(os.path.relpath(mm_image, out_dir)) + '>' if mm_image.exists() else '-'}</td>"
            f"<td>{'<img src=' + repr(os.path.relpath(erhe_image, out_dir)) + '>' if erhe_image.exists() else '-'}</td>"
            f"<td>{diff_cell}</td><td><pre>{html.escape(row.get('notes', ''))}</pre>{'<br>'.join(shader_links)}</td></tr>"
        )
    lines.append("</table></body></html>")
    report = out_dir / "report.html"
    report.write_text("\n".join(lines))
    return report


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("ptex", type=pathlib.Path)
    parser.add_argument("--out", type=pathlib.Path, required=True)
    parser.add_argument("--mm-dir", type=pathlib.Path)
    parser.add_argument("--mm-command")
    parser.add_argument("--size", type=int, default=512)
    parser.add_argument("--port", type=int, default=int(os.environ.get("ERHE_MCP_PORT", "3743")))
    parser.add_argument("--tolerance", type=float, default=0.03, help="per-texel difference counted as over (0..1)")
    parser.add_argument("--max-over", type=float, default=0.01, help="share of texels over the tolerance a match allows")
    parser.add_argument("--node", action="append", default=[], help="only this Material Maker node path (repeatable)")
    parser.add_argument("--skip-erhe", action="store_true", help="reuse <out>/erhe from an earlier run")
    args = parser.parse_args()

    ptex = args.ptex.resolve()
    out_dir = args.out.resolve()
    erhe_dir = out_dir / "erhe"
    mm_dir = (args.mm_dir.resolve() if args.mm_dir else out_dir / "material_maker")
    only = set(args.node)

    if args.mm_command:
        mm_dir.mkdir(parents=True, exist_ok=True)
        command = args.mm_command.format(ptex=str(ptex), out=str(mm_dir), size=args.size)
        print(f"Material Maker: {command}")
        subprocess.run(command, shell=True, check=True)

    if args.skip_erhe:
        erhe_manifest = json.loads((erhe_dir / "manifest.json").read_text())
    else:
        client = McpClient(args.port)
        wait_for_server(client, 30.0)
        erhe_manifest = export_erhe(client, ptex, erhe_dir, args.size, only)
        print(f"erhe: {len(erhe_manifest['outputs'])} outputs in {erhe_dir}")

    mm_manifest_path = mm_dir / "manifest.json"
    mm_outputs = json.loads(mm_manifest_path.read_text())["outputs"] if mm_manifest_path.exists() else []
    if not mm_outputs:
        print(f"No Material Maker manifest at {mm_manifest_path}; the report shows erhe only")

    erhe_by_key = {(entry["node"], entry["port"]): entry for entry in erhe_manifest["outputs"]}
    mm_by_key = {(entry["node"], entry["port"]): entry for entry in mm_outputs if (not only) or (entry["node"] in only)}
    rows = []
    for key in sorted(set(erhe_by_key) | set(mm_by_key)):
        mm_entry = mm_by_key.get(key)
        erhe_entry = erhe_by_key.get(key)
        entry = erhe_entry or mm_entry
        row = {"node": key[0], "port": key[1], "type": (mm_entry or entry).get("type"), "file": entry["file"]}
        if erhe_entry is not None:
            erhe_node = erhe_entry["erhe_node"]
            row["erhe"] = f"erhe node {erhe_node['id']} '{erhe_node['name']}' ({erhe_node['type']}) slot {erhe_node['slot']}"
        notes = []
        if mm_entry is not None and erhe_entry is not None:
            notes.append(f"seed: mm {mm_entry.get('seed')}, erhe {erhe_entry.get('seed')}")
            notes.extend(parameter_differences(mm_entry.get("parameters", {}), erhe_entry.get("parameters", {})))
        for side, side_entry in (("mm", mm_entry), ("erhe", erhe_entry)):
            if side_entry is not None and side_entry.get("error"):
                notes.append(f"{side} error: {side_entry['error']}")
        row["notes"] = "\n".join(notes)
        mm_file = mm_dir / mm_entry["file"] if mm_entry else None
        erhe_file = erhe_dir / erhe_entry["file"] if erhe_entry else None
        if (mm_file is None) or (erhe_file is None) or (not mm_file.exists()) or (not erhe_file.exists()):
            row["verdict"] = "missing " + ("in Material Maker" if (mm_file is None or not mm_file.exists()) else "in erhe")
        else:
            metrics = compare(load_rgba(mm_file), load_rgba(erhe_file), (mm_entry or {}).get("value_type") or erhe_entry.get("value_type"), args.tolerance)
            row["metrics"] = metrics
            row["verdict"] = "match" if (metrics["over"] <= args.max_over) else "mismatch"
        rows.append(row)

    # A mismatch is a root when no upstream node of it mismatches.
    mismatching = {row["node"] for row in rows if row["verdict"] == "mismatch"}
    upstream = erhe_manifest.get("upstream", {})

    def mismatching_ancestors(node: str, seen: set[str]) -> set[str]:
        found = set()
        for parent in upstream.get(node, []):
            if parent in seen:
                continue
            seen.add(parent)
            if parent in mismatching:
                found.add(parent)
            found |= mismatching_ancestors(parent, seen)
        return found

    for row in rows:
        if row["verdict"] != "mismatch":
            continue
        ancestors = mismatching_ancestors(row["node"], set())
        row["verdict"] = ("inherited from " + ", ".join(sorted(ancestors))) if ancestors else "root mismatch"

    order = {"root": 0, "inherited": 1, "missing": 2, "match": 3}
    rows.sort(key=lambda row: (order[row["verdict"].split()[0]], -(row.get("metrics") or {}).get("over", 0.0), row["node"], row["port"]))
    report = write_report(out_dir, rows, mm_dir, erhe_dir, ptex, args.tolerance)

    counts: dict[str, int] = {}
    for row in rows:
        counts[row["verdict"].split()[0]] = counts.get(row["verdict"].split()[0], 0) + 1
    print("Results: " + ", ".join(f"{key} {value}" for key, value in sorted(counts.items())))
    for row in rows:
        if row["verdict"] == "root mismatch":
            metrics = row["metrics"]
            print(f"  ROOT {row['node']} port {row['port']} ({row['type']}): over {100.0 * metrics['over']:.1f}% mae {metrics['mae']:.4f} - {row.get('erhe', '')}")
    print(f"Report: {report}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
