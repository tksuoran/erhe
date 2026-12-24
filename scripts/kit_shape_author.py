#!/usr/bin/env python3
"""Makes a shipped kit shape file (res/editor/kit_shapes/<id>.json) as an author does: in the Geometry Graph window's group
editing, through the editor's MCP tools, ending with Save As.

The file is the one the editor writes; this script never writes it. It is the starting point of a shape: once a file is
edited in the editor, the file is the original and the script's entry goes. The entries are in kit_shape_authors/, one
module per kit.

Formulas compute in double where a C++ generator computes in float. Where a count or a comparison follows from a length, one bit
decides at a whole number of steps: write single(length / step) for the float quotient, as in
"int count = round(single(length / step))", and floor(), ceil() or round() for the function the generator has. An int row alone
rounds to the nearest, where static_cast<int> cuts: floor() for a positive value.
Elsewhere formulas are plain. Besides such a condition single() is for a sum whose rounding adds up over many steps and for a point
that must have the bits of another part's; a comment says which.

Usage: python3 scripts/kit_shape_author.py <shape id> [--output FILE] [--image PNG] [--editor PATH] [--cwd DIR]
Exit code 0 = the file is written; on any failure it is not, the last line says so and the exit code is 1.
"""

import argparse
import os
import shutil
import sys
import tempfile
import traceback

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import editor_build  # noqa: E402
import prepared_asset_verify as pav  # noqa: E402
from kit_shape_authors import AUTHORS, common  # noqa: E402


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("shape", choices=sorted(AUTHORS), help="the shape to make")
    parser.add_argument("--output", help="the file (default: the shape's in res/editor/kit_shapes)")
    parser.add_argument("--image", help="a PNG of the graph on the canvas")
    parser.add_argument("--editor", default=editor_build.default_editor(), help="editor binary (relative to the repository root or absolute)")
    parser.add_argument("--cwd", default=pav.REPO_ROOT, help="working directory of the editor: its config/, res/ and logs/")
    args = parser.parse_args()
    common.IMAGE = args.image
    output = args.output or os.path.join(pav.REPO_ROOT, "res", "editor", "kit_shapes", f"{args.shape}.json")
    try:
        write_shape(args, os.path.abspath(output))
    except Exception:  # noqa: BLE001 - whatever failed, say that the file was not written
        traceback.print_exc()
        print(f"FAILED: {output} was not written", file=sys.stderr)
        return 1
    print(output)
    return 0


def write_shape(args, output):
    os.makedirs(os.path.dirname(output), exist_ok=True)
    # Beside the kit shape directory first: Save As does not replace the file of a shape.
    with tempfile.TemporaryDirectory() as folder:
        made = os.path.join(folder, os.path.basename(output))
        try:
            editor = pav.Editor(args.editor if os.path.isabs(args.editor) else os.path.join(pav.REPO_ROOT, args.editor), args.cwd)
            AUTHORS[args.shape](editor).save(made)
        finally:
            for launched in pav.LAUNCHED:
                launched.stop()
        if editor.process.returncode != 0:
            raise RuntimeError(f"the editor ended with {editor.process.returncode}")
        # Copied beside the output and renamed, so that a failed copy leaves the output as it was.
        partial = f"{output}.new"
        try:
            shutil.copyfile(made, partial)
            os.replace(partial, output)
        finally:
            if os.path.exists(partial):
                os.remove(partial)


if __name__ == "__main__":
    sys.exit(main())
