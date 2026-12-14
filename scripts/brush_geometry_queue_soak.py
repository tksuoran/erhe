#!/usr/bin/env python3
"""Concurrency soak for the brush geometry preparation queue.

doc/editor/brushes.md, "Verification": start the editor built with
ERHE_DEBUG_VALIDATE_GEOMETRY set to 1 and, right after frame 12, request
every palette brush (tier 2, worker preparation) and immediately place ten
different brushes (tier 1, preparation on the calling thread) while the queue
is busy. The two tiers then race for the same brushes, which is exactly the
path the per-brush mutex and the slot state machine guard.

A run passes when the editor exits with code 0, its log holds no
`MESH CORRUPT` line (geometry validation) and no error line beyond the two
known startup ones, and every brush reaches `ready` or `failed`.

Usage:
    py -3 scripts/brush_geometry_queue_soak.py --runs 20
"""

import argparse
import os
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import editor_build  # noqa: E402

from erhe_mcp import McpClient  # noqa: E402


# Error lines every startup emits today; they predate this queue and are not
# what the soak is looking for (see the "startup-log-error" notes in the
# memory bank).
KNOWN_ERROR_SUBSTRINGS = (
    "property 'mass': value rejected by validate callback",
    "property 'lightmapped': object is sealed",
)

PLACEMENT_COUNT = 10


def check_log(text: str, problems: list[str]) -> None:
    for line in text.splitlines():
        if "MESH CORRUPT" in line:
            problems.append("MESH CORRUPT: " + line.strip())
        elif "[E]" in line and not any(known in line for known in KNOWN_ERROR_SUBSTRINGS):
            problems.append("error line: " + line.strip())


def run_once(run_index: int, editor_path: str, repo_root: str, timeout_s: float) -> bool:
    log_path = editor_build.log_path(repo_root)
    environment = dict(editor_build.check_environment(), ERHE_DEBUG_VALIDATE_GEOMETRY="1")
    process, port = editor_build.launch_editor(editor_path, environment=environment, timeout_s=timeout_s)
    problems: list[str] = []
    try:
        client = McpClient(port=port)
        scene = client.call("list_scenes")["scenes"][0]["name"]

        states = client.call("get_brush_geometry_states", {"scene_name": scene})["states"]
        unprepared = [entry["name"] for entry in states if entry["state"] == "unprepared"]

        # Tier 2 first: the whole palette goes to the queue and the workers
        # start on it immediately.
        client.call("request_brush_geometry", {"scene_name": scene})

        # Tier 1 while the queue is busy: ten brushes the workers are also
        # holding requests for.
        placements = unprepared[:PLACEMENT_COUNT]
        for index, name in enumerate(placements):
            client.call(
                "place_brush",
                {
                    "scene_name": scene,
                    "brush_name": name,
                    "position": [3.0 * index, 5.0, 0.0],
                    "motion_mode": "none",
                },
            )

        deadline = time.monotonic() + timeout_s
        while True:
            counts = client.call("get_brush_geometry_states", {"scene_name": scene})["counts"]
            if (counts["unprepared"] == 0) and (counts["queued"] == 0) and (counts["preparing"] == 0):
                break
            if time.monotonic() >= deadline:
                problems.append(f"brushes did not finish preparing: {counts}")
                break

        if counts["failed"] != 0:
            problems.append(f"{counts['failed']} brush(es) failed to prepare")
        if len(placements) != PLACEMENT_COUNT:
            problems.append(f"only {len(placements)} unprepared brushes to place")

        client.call("request_exit")
    except Exception as error:  # noqa: BLE001 - any failure fails the run
        problems.append(f"{type(error).__name__}: {error}")

    try:
        exit_code = process.wait(timeout=timeout_s)
    except subprocess.TimeoutExpired:
        process.kill()
        process.wait()
        problems.append("editor did not exit; killed")
        exit_code = None

    if exit_code not in (0, None):
        problems.append(f"editor exit code {exit_code}")

    with open(log_path, "r", encoding="utf-8", errors="replace") as handle:
        check_log(handle.read(), problems)

    if problems:
        print(f"run {run_index}: FAIL")
        for problem in problems:
            print(f"    {problem}")
        return False
    print(f"run {run_index}: pass (exit 0, no MESH CORRUPT, no new error lines)")
    return True


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--runs", type=int, default=20, help="number of editor startups (default 20)")
    parser.add_argument("--editor", default=editor_build.default_editor(), help="editor executable (repo-root relative or absolute)")
    parser.add_argument("--timeout", type=float, default=180.0, help="per-phase timeout in seconds (default 180)")
    arguments = parser.parse_args()

    repo_root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    editor_path = os.path.join(repo_root, arguments.editor)
    print(f"editor: {editor_path}")
    passed = 0
    for run_index in range(1, arguments.runs + 1):
        if run_once(run_index, editor_path, repo_root, arguments.timeout):
            passed += 1
    print(f"\n{passed}/{arguments.runs} runs passed")
    return 0 if passed == arguments.runs else 1


if __name__ == "__main__":
    sys.exit(main())
