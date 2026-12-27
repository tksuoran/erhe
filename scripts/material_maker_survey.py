#!/usr/bin/env python3
"""Survey of the Material Maker graph import over a directory of graphs
(doc/plans/material_maker_import.md D12, S7).

Launches its own headless editor (doc/testing.md "Verify scripts"), imports
every .ptex (and .json: a .ptex body, or a site API reply whose "json" field
holds one) of --dir with texture_graph_import_material_maker and prints per
file: complete, partial or refused, the left-out types, the approximate
types and, unless --no-render, the shader programs that failed to compile
when the graph's Material Output renders (texture_graph_export_material at a
small size; its "Shader compile failed" error, which names the first channel
that fails, or "Sampled texture failed", which names the buffer whose own
composition or program failed). Then the totals:
whole, partial and refused imports, the most common left-out types and
reasons, the approximate rows used, the failed renders.

Usage:
  py -3 scripts/material_maker_survey.py --dir <material-maker>/material_maker/examples
      [--workdir <dir with config/ and res/>] [--editor <editor binary>]
      [--no-render] [--render-size 64] [--top 15]
  py -3 scripts/material_maker_survey.py --fetch-sample 200 --seed 1 --dir <cache dir>

--fetch-sample <n> --seed <s> is an explicit opt-in and the only use of the
network: it downloads a seeded sample of the site's materials (GET
/api/getMaterials, then /api/getMaterial?id=<id>, sequentially, 0.5 s
apart) into --dir, skipping files already there, and then runs the survey.
Keep --dir outside res/ and never commit it. Without it nothing is fetched.

The editor runs in --workdir (default: the repository root), where it reads
config/ and res/ and writes logs/log.txt; run it from a worktree or a
directory holding the committed config/ beside a res/ link (see
scripts/material_maker_import_verify.py). The exit status is 0 when the
survey ran, whatever the import outcomes.
"""

import argparse
import collections
import json
import os
import random
import re
import shutil
import subprocess
import sys
import tempfile
import time
import urllib.request

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from material_maker_import_verify import DEFAULT_EDITOR, Editor, REPO_ROOT  # noqa: E402

SITE = "https://www.materialmaker.org"
# The texture_graph_export_material errors of a channel whose program fails to compile, and of a
# channel sampling a buffer whose own composition or program failed.
EXPORT_PROGRAM_ERRORS = ("Shader compile failed", "Sampled texture failed")


def fetch_sample(directory, count, seed):
    os.makedirs(directory, exist_ok=True)

    def get(url):
        request = urllib.request.Request(url, headers={"User-Agent": "erhe-material-maker-survey/1.0"})
        with urllib.request.urlopen(request, timeout=60) as reply:
            return reply.read()

    listing = json.loads(get(f"{SITE}/api/getMaterials"))
    materials = sorted((m for m in listing if (int(m["type"]) & 15) == 0), key=lambda m: int(m["id"]))
    sample = random.Random(seed).sample(materials, min(count, len(materials)))
    fetched = 0
    for material in sample:
        path = os.path.join(directory, f"{int(material['id'])}.json")
        if os.path.exists(path):
            continue
        try:
            body = get(f"{SITE}/api/getMaterial?id={int(material['id'])}")
        except OSError as error:
            print(f"fetch {material['id']} failed: {error}", flush=True)
            continue
        with open(path, "wb") as handle:
            handle.write(body)
        fetched += 1
        time.sleep(0.5)
    print(f"fetch: {fetched} new files, {len(sample)} in the sample, in {directory}", flush=True)


def editor_exited(editor):
    """True when the editor process has ended; a hung call right before an abort gets 30 s to show it."""
    try:
        editor.process.wait(timeout=30.0)
    except subprocess.TimeoutExpired:
        return False
    return True


def graph_text(path):
    """The .ptex text of a file: the file itself, or the "json" field of a site API reply."""
    with open(path, "r", encoding="utf-8") as handle:
        text = handle.read()
    if path.endswith(".json"):
        try:
            wrapper = json.loads(text)
        except ValueError:
            return text
        if isinstance(wrapper, dict) and isinstance(wrapper.get("json"), str):
            return wrapper["json"]
    return text


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--dir", required=True, help="directory of .ptex / .json graphs")
    parser.add_argument("--editor", default=DEFAULT_EDITOR)
    parser.add_argument("--workdir", default=REPO_ROOT, help="the editor's working directory (config/, res/, logs/)")
    parser.add_argument("--fetch-sample", type=int, default=0, metavar="N", help="first download N site materials into --dir")
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("--no-render", action="store_true", help="do not render each graph (no failed-program count)")
    parser.add_argument("--render-size", type=int, default=64)
    parser.add_argument("--top", type=int, default=15, help="rows of the left-out and approximate tables")
    args = parser.parse_args()
    directory = os.path.abspath(args.dir)
    if args.fetch_sample > 0:
        fetch_sample(directory, args.fetch_sample, args.seed)
    files = sorted(f for f in os.listdir(directory) if f.endswith((".ptex", ".json")) and f not in ("materials.json", "sample_ids.json", "licenses.json"))
    if not files:
        print(f"no .ptex or .json files in {directory}")
        return 1

    scratch = tempfile.mkdtemp(prefix="material_maker_survey_")
    workdir = os.path.abspath(args.workdir)
    editor = Editor(args.editor, workdir)
    whole, partial, refused = [], [], []
    left_types, left_reasons, approx_rows = collections.Counter(), collections.Counter(), collections.Counter()
    failed_renders, crashed, not_rendered, source_nodes, kept_nodes = [], [], [], 0, 0
    try:
        def survey_file(name):
            nonlocal editor, source_nodes, kept_nodes
            ptex = os.path.join(scratch, "graph.ptex")
            with open(ptex, "w", encoding="utf-8") as handle:
                handle.write(graph_text(os.path.join(directory, name)))
            scene = editor.new_scene()
            try:
                reply = editor.import_ptex(scene, ptex, name="survey")
            except RuntimeError as error:
                if editor_exited(editor):
                    raise
                refused.append(name)
                print(f"{name}: refused: {str(error)[:120]}", flush=True)
                editor.close(scene)
                return
            report = reply["report"]
            left = report["left_out"]
            approx = report["approximate"]
            source_nodes += report["source_node_count"]
            kept_nodes += report["node_count"] + report.get("geometry_node_count", 0)
            (whole if reply["status"] == "complete" else partial).append(name)
            for node in left:
                left_types[node["mm_type"]] += 1
                left_reasons[node["reason"]] += 1
            for node in approx:
                approx_rows[f"{node['mm_type']} -> {node['erhe_type']}"] += 1
            failed_text = ""
            node_id = reply.get("material_output_node_id")
            if (not args.no_render) and (node_id is not None):
                out_dir = os.path.join(scratch, "images")
                export_error = None
                try:
                    editor.call("texture_graph_export_material",
                                {"node_id": node_id, "dir": out_dir, "width": args.render_size, "height": args.render_size}, timeout_s=300.0)
                except RuntimeError as error:
                    if editor_exited(editor):
                        crashed.append(name)
                        print(f"{name}: {reply['status']}; the editor exited with {editor.process.returncode} while rendering (see {editor.log_path})", flush=True)
                        return
                    export_error = str(error)
                shutil.rmtree(out_dir, ignore_errors=True)
                program_error = next((e for e in EXPORT_PROGRAM_ERRORS if (export_error is not None) and (e in export_error)), None)
                if program_error is not None:
                    failed_renders.append(name)
                    failed_text = ", failed program: " + " | ".join(export_error[export_error.find(program_error):].split("\n")[:3])[:240]
                elif export_error is not None:
                    not_rendered.append(name)
                    failed_text = f", not rendered: {export_error[:80]}"
            left_summary = ", ".join(sorted({n["mm_type"] for n in left}))
            approx_summary = ", ".join(sorted({n["mm_type"] for n in approx}))
            geometry_text = f" + {report['geometry_node_count']} in the Graph Mesh" if report.get("geometry_node_count", 0) > 0 else ""
            print(f"{name}: {reply['status']}, {report['node_count']}{geometry_text}/{report['source_node_count']} nodes"
                  f"; left out [{left_summary}]; approximate [{approx_summary}]{failed_text}", flush=True)
            editor.close(scene)

        for name in files:
            try:
                survey_file(name)
            except Exception as error:  # the editor died: record it and start a new one
                if not editor_exited(editor):
                    raise
                crashed.append(name)
                print(f"{name}: the editor exited with {editor.process.returncode} ({type(error).__name__}); see {editor.log_path}", flush=True)
                editor = Editor(args.editor, workdir)
    finally:
        editor.stop_or_raise()
        shutil.rmtree(scratch, ignore_errors=True)

    total = len(files)
    def share(n):
        return f"{n:4d} {100.0 * n / total:5.1f} %"
    print(f"\nSurvey of {directory}")
    print("| Imports | Files | Share |\n|---|---|---|")
    print(f"| whole (nothing left out) | {share(len(whole))} |")
    print(f"| partial | {share(len(partial))} |")
    print(f"| refused | {share(len(refused))} |")
    print(f"| total | {total} |")
    if not args.no_render:
        print(f"Not rendered (no connected material input, or the render failed): {len(not_rendered)} files; editor exited while rendering: {len(crashed)} files"
              + (": " + ", ".join(crashed) if crashed else ""))
        print(f"Renders with failed programs: {len(failed_renders)} files"
              + (": " + ", ".join(failed_renders[:20]) if failed_renders else ""))
    print(f"Nodes kept: {kept_nodes} of {source_nodes} ({100.0 * kept_nodes / max(source_nodes, 1):.1f} %)")
    print("\n| Left-out type | Nodes |\n|---|---|")
    for key, count in left_types.most_common(args.top):
        print(f"| {key} | {count} |")
    print("\n| Left-out reason | Nodes |\n|---|---|")
    for key, count in left_reasons.most_common():
        print(f"| {key} | {count} |")
    print("\n| Approximate row | Nodes |\n|---|---|")
    for key, count in approx_rows.most_common(args.top):
        print(f"| {key} | {count} |")
    return 0


if __name__ == "__main__":
    sys.exit(main())
