#!/usr/bin/env python3
"""Makes the demonstration graphs (res/editor/graphs/demo/<name>.json) as an author does: in the Geometry Graph window's group
editing, through the editor's MCP tools, ending with Save As. One headless editor makes all of them.

A file is the one the editor writes; this script never writes its text, and a repeated run gives the same bytes. The entries are in
graph_demo_authors/, one module per file; common.py there holds what they share. A demonstration graph is a group file: a `group`
node with its path loads it (doc/editor/geometry_nodes.md "Demonstration graphs").

Usage: python3 scripts/graph_demo_author.py [name ...] [--check] [--output-dir DIR] [--image-dir DIR] [--editor PATH] [--cwd DIR]
Without a name it makes every file. --check writes nothing and fails when a file differs from what its entry gives.
Exit code 0 = every file is written, or equal with --check; else the last lines say which is not, and the exit code is 1.
"""

import argparse
import filecmp
import os
import shutil
import sys
import tempfile
import traceback

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import editor_build  # noqa: E402
import prepared_asset_verify as pav  # noqa: E402
from graph_demo_authors import DEMOS  # noqa: E402
from kit_shape_authors import common as author_common  # noqa: E402

DEMO_DIRECTORY = os.path.join(pav.REPO_ROOT, "res", "editor", "graphs", "demo")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("names", nargs="*", metavar="name", help=f"the files to make (default: all of {', '.join(sorted(DEMOS))})")
    parser.add_argument("--check", action="store_true", help="write nothing; fail when a file differs from what its entry gives")
    parser.add_argument("--output-dir", default=DEMO_DIRECTORY, help="where the files are, or go (default: res/editor/graphs/demo)")
    parser.add_argument("--image-dir", help="a PNG of each graph on the canvas, and of each group in it, goes here")
    parser.add_argument("--editor", default=editor_build.default_editor(), help="editor binary (relative to the repository root or absolute)")
    parser.add_argument("--cwd", default=pav.REPO_ROOT, help="working directory of the editor: its config/, res/ and logs/")
    args = parser.parse_args()
    unknown = sorted(set(args.names) - set(DEMOS))
    if unknown:
        parser.error(f"no demonstration graph {', '.join(unknown)}; there are {', '.join(sorted(DEMOS))}")
    names = args.names or sorted(DEMOS)
    output_directory = os.path.abspath(args.output_dir)
    try:
        failed = make(args, names, output_directory)
    except Exception:  # noqa: BLE001 - whatever failed, say that nothing was written
        traceback.print_exc()
        print("FAILED: no file was written" if not args.check else "FAILED: no file was compared", file=sys.stderr)
        return 1
    for name in failed:
        print(f"FAILED: {os.path.join(output_directory, name)}.json differs from what scripts/graph_demo_author.py {name} gives", file=sys.stderr)
    return 1 if failed else 0


def write(editor, name, path, image_directory=None):
    """Makes one demonstration graph in a scene of its own, which is closed again, and saves it to path."""
    author_common.IMAGE = None
    if image_directory:
        os.makedirs(image_directory, exist_ok=True)
        author_common.IMAGE = os.path.join(os.path.abspath(image_directory), f"{name}.png")
    scenes = set(editor.scene_names())
    DEMOS[name].author(editor).save(path)
    editor.call("geometry_graph_group", {"action": "leave"})
    for scene in set(editor.scene_names()) - scenes:
        editor.close(scene)


def make(args, names, output_directory):
    """Makes the files beside each other in a temporary directory first, so that a failure leaves every output as it was. Returns the
    names whose files differ, with --check."""
    failed = []
    with tempfile.TemporaryDirectory() as folder:
        try:
            editor = pav.Editor(args.editor if os.path.isabs(args.editor) else os.path.join(pav.REPO_ROOT, args.editor), args.cwd)
            for name in names:
                write(editor, name, os.path.join(folder, f"{name}.json"), args.image_dir)
        finally:
            for launched in pav.LAUNCHED:
                launched.stop_or_raise()
        if not args.check:
            os.makedirs(output_directory, exist_ok=True)
        for name in names:
            made, output = os.path.join(folder, f"{name}.json"), os.path.join(output_directory, f"{name}.json")
            if args.check:
                is_equal = os.path.isfile(output) and filecmp.cmp(made, output, shallow=False)
                print(f"{'equal' if is_equal else 'DIFFERS'}: {output}")
                if not is_equal:
                    failed.append(name)
                continue
            # Copied beside the output and renamed, so that a failed copy leaves the output as it was.
            partial = f"{output}.new"
            try:
                shutil.copyfile(made, partial)
                os.replace(partial, output)
            finally:
                if os.path.exists(partial):
                    os.remove(partial)
            print(output)
    return failed


if __name__ == "__main__":
    sys.exit(main())
