#!/usr/bin/env python3
"""Download the Material Maker website library (www.materialmaker.org) as .ptex files.

Lists every asset with /api/getMaterials, then fetches each one's graph with
/api/getMaterial?id=N and writes it as <id>_<name>.ptex (the same JSON the
site's download button saves). A manifest.json beside the files records id,
name, author, license, description and tags of every downloaded asset, since
CC-BY and CC-BY-SA assets require attribution. Files already present are
skipped, so an interrupted run resumes where it stopped.

Usage:
  python3 scripts/download_material_maker_materials.py [--out DIR]
      [--types material,brush,environment] [--license CC0,CC-BY,CC-BY-SA]
      [--previews] [--limit N] [--delay SECONDS]
"""

import argparse
import json
import pathlib
import re
import sys
import time
import urllib.error
import urllib.request

BASE_URL = "https://www.materialmaker.org"
USER_AGENT = "erhe-material-maker-downloader/1.0"
REPO_ROOT = pathlib.Path(__file__).resolve().parent.parent

# Low nibble of the site's "type" field; brushes carry feature bits above it.
TYPE_NAMES = {0: "material", 1: "brush", 2: "environment"}


def type_name(type_value: int) -> str:
    return TYPE_NAMES.get(type_value & 15, f"type{type_value & 15}")


def fetch(url: str, retries: int = 3) -> bytes:
    request = urllib.request.Request(url, headers={"User-Agent": USER_AGENT})
    last_error = None
    for attempt in range(retries):
        try:
            with urllib.request.urlopen(request, timeout=60) as response:
                return response.read()
        except (urllib.error.URLError, TimeoutError) as error:
            last_error = error
            time.sleep(2.0 * (attempt + 1))
    raise RuntimeError(f"{url}: {last_error}")


def slug(name: str) -> str:
    # Same rule as the site's downloadMaterial(): non-word runs -> '_', lowercase.
    return re.sub(r"[^\w]+", "_", name).lower().strip("_") or "unnamed"


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", default=str(REPO_ROOT / "res/editor/assets/material_maker"),
                        help="output directory (default: <repo>/res/editor/assets/material_maker, gitignored)")
    parser.add_argument("--types", default="material",
                        help="comma-separated asset types: material, brush, environment, or 'all' (default: material)")
    parser.add_argument("--license", default="",
                        help="comma-separated licenses to keep, e.g. CC0,CC-BY (default: all)")
    parser.add_argument("--previews", action="store_true", help="also download the .webp preview images")
    parser.add_argument("--limit", type=int, default=0, help="download at most N assets (0 = no limit)")
    parser.add_argument("--delay", type=float, default=0.2, help="pause between requests, to go easy on the site")
    args = parser.parse_args()

    out_dir = pathlib.Path(args.out)
    out_dir.mkdir(parents=True, exist_ok=True)

    listing = json.loads(fetch(f"{BASE_URL}/api/getMaterials"))
    wanted_types = None if args.types == "all" else {t.strip() for t in args.types.split(",") if t.strip()}
    wanted_licenses = {l.strip() for l in args.license.split(",") if l.strip()}

    selected = [
        entry for entry in listing
        if ((wanted_types is None) or (type_name(entry["type"]) in wanted_types))
        and ((not wanted_licenses) or (entry.get("license") in wanted_licenses))
    ]
    if args.limit > 0:
        selected = selected[:args.limit]
    print(f"{len(listing)} assets listed, {len(selected)} selected")

    manifest_path = out_dir / "manifest.json"
    manifest = {}
    if manifest_path.exists():
        manifest = {entry["id"]: entry for entry in json.loads(manifest_path.read_text(encoding="utf-8"))}

    downloaded = 0
    skipped = 0
    failed = []
    for index, entry in enumerate(selected, start=1):
        asset_id = entry["id"]
        kind = type_name(entry["type"])
        file_name = f"{asset_id:05d}_{slug(entry['name'])}.ptex"
        sub_dir = out_dir / kind
        sub_dir.mkdir(exist_ok=True)
        ptex_path = sub_dir / file_name
        record = {
            "id": asset_id,
            "name": entry["name"],
            "type": kind,
            "author": entry.get("author", ""),
            "license": entry.get("license", ""),
            "description": entry.get("description", ""),
            "tags": entry.get("tags", ""),
            "file": str(ptex_path.relative_to(out_dir)),
            "url": f"{BASE_URL}/material?id={asset_id}",
        }
        try:
            if ptex_path.exists():
                skipped += 1
            else:
                material = json.loads(fetch(f"{BASE_URL}/api/getMaterial?id={asset_id}"))
                graph_text = material["json"]
                json.loads(graph_text)  # reject a truncated or non-JSON body before writing
                ptex_path.write_text(graph_text, encoding="utf-8")
                downloaded += 1
                time.sleep(args.delay)
            if args.previews:
                preview_path = ptex_path.with_suffix(".webp")
                if not preview_path.exists():
                    preview_path.write_bytes(fetch(f"{BASE_URL}/data/materials/material_{asset_id}.webp"))
                    time.sleep(args.delay)
            manifest[asset_id] = record
        except Exception as error:  # report and continue with the next asset
            failed.append((asset_id, entry["name"], str(error)))
            print(f"  FAILED {asset_id} {entry['name']}: {error}", file=sys.stderr)
        if (index % 50) == 0:
            print(f"  {index}/{len(selected)}")
            manifest_path.write_text(json.dumps(sorted(manifest.values(), key=lambda r: r["id"]), indent=1), encoding="utf-8")

    manifest_path.write_text(json.dumps(sorted(manifest.values(), key=lambda r: r["id"]), indent=1), encoding="utf-8")
    print(f"downloaded {downloaded}, already present {skipped}, failed {len(failed)} -> {out_dir}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
