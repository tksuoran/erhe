#!/usr/bin/env python3
"""Writes a terrain set of power_deluxe whose scale S is scale 1 of another set enlarged S times with the nearest texel.

doc/power_deluxe.md "Drawing the map"; scripts/power_deluxe_verify.py --only-tileset draws such a set beside the source.

    python3 scripts/power_deluxe_tileset/enlarge.py <source set> <target name> [--scales 1 2 4 8] [--out <directory of sets>]

The source is read from the directory of sets given by --out, else from res/power_deluxe/tilesets of the repository.
With --mark every opaque pixel of scale S has the color MARK_COLORS[S] in place of the terrain, so a screenshot tells
which scale was drawn.
"""
import argparse
import json
import os
import sys

from PIL import Image

MARK_COLORS = {1: (255, 0, 0), 2: (0, 255, 0), 4: (0, 0, 255), 8: (255, 255, 0)}


def repo_root():
    return os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("source", help="name of the set whose terrain_1.png is enlarged")
    parser.add_argument("target", help="name of the set that is written")
    parser.add_argument("--scales", type=int, nargs="+", default=[1, 2, 4, 8], help="the scales of the target; the first is 1")
    parser.add_argument("--mark", action="store_true", help="each scale is one color of MARK_COLORS")
    parser.add_argument("--out", default=os.path.join(repo_root(), "res", "power_deluxe", "tilesets"), help="directory of sets")
    args = parser.parse_args()

    scales = sorted(set(args.scales))
    if scales[0] != 1:
        raise SystemExit("the scales have to start with 1")
    if any(character in args.target for character in "/\\.") or not args.target:
        raise SystemExit(f"{args.target!r} is not a directory name")
    source_path = os.path.join(args.out, args.source, "terrain_1.png")
    if not os.path.isfile(source_path):
        source_path = os.path.join(repo_root(), "res", "power_deluxe", "tilesets", args.source, "terrain_1.png")
    source = Image.open(source_path).convert("RGBA")
    if args.mark and any(scale not in MARK_COLORS for scale in scales):
        raise SystemExit(f"--mark has colors for the scales {sorted(MARK_COLORS)} only")

    directory = os.path.join(args.out, args.target)
    os.makedirs(directory, exist_ok=True)
    for scale in scales:
        enlarged = source.resize((source.width * scale, source.height * scale), Image.NEAREST)
        if args.mark:
            alpha = enlarged.getchannel("A")
            enlarged = Image.new("RGBA", enlarged.size, MARK_COLORS[scale] + (255,))
            enlarged.putalpha(alpha.point(lambda value: 255 if value == 255 else 0))
        path = os.path.join(directory, f"terrain_{scale}.png")
        enlarged.save(path, format="PNG")
        print("wrote " + path)
    tileset = {"name": f"{args.source} {'marked' if args.mark else 'enlarged'}", "scales": scales, "source": f"scripts/power_deluxe_tileset/enlarge.py {args.source}{' --mark' if args.mark else ''}"}
    with open(os.path.join(directory, "tileset.json"), "w", encoding="ascii") as file:
        file.write(json.dumps(tileset) + "\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
