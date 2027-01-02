#!/usr/bin/env python3
"""Regression sweep: a physics drag never pulls a jointed body's joint apart.

Launches a headless editor, or drives the one on --port. For every case it rebuilds the Newton's cradle of
scripts/creations/creation_21_newtons_cradle.py (--reuse --scene-only
--no-save, which CLOSES the editor's open scenes first, and leaves the cradle
playing, as the drags need) so each drag starts from a cradle at rest: an undamped cradle keeps the energy of every earlier
release, and a leftover swing lets balls collide in ways that belong to an
earlier case, not to that case's drag.

Each case drags one ball through one tool with release=false, holds the drag
(--hold-s), releases it and watches the row (--after-s):
  - drag_selection (the Transform tool's gizmo drag path): seven translations
    (slow / fast far pulls, out of the swing plane, up into slack, down,
    the end ball pushed into the row, a fast diagonal) and a 90 degree
    rotation;
  - physics_drag (the Physics tool's right-drag path), grabbed off center at
    ball center + (0.047, 0.017, 0.054): the same seven translations and the
    reported drag of Ball 5 to world (0.87, 0.36, -0.22) over 60 frames.
The script steps the simulation itself (manual clock): each editor frame runs one fixed step of 1/240 s and is read, so
no step goes unread and a run gives the same numbers on every machine. The goal of a drag moves once in
STEPS_PER_GOAL steps, as in a frame at 60 frames a second. Every reading composes the world positions of every
"Ball N Hinge" (under the ball) and "Ball N Pivot" (under the frame) from the parent-local transforms and takes the
worst hinge-to-pivot distance of any ball; the table also shows how far the dragged ball got from its start
during the hold (a drag that did not move the ball proves nothing; a ball
pulled straight down or up along its thread legitimately stays put).

A case fails when the distance exceeds --threshold-mm in any step that is not of a hit between balls. The cradle swings
during every case (its left ball starts lifted), and a hit opens a hinge for a few steps: the solver shares its impulse
between contact and hinges, and Jolt leaves the hinge of a sleeping ball out of the step in which a hit wakes it. The
ball then moves without its hinge for one step, so a hit may open a hinge by the threshold and the way that
its change of speed makes in one step, for HIT_STEPS steps. A ball that changes its speed by more than HIT_SPEED in
one step was hit: gravity and the bounded pull of a drag reach less than half of it. Exit code 0 = every case passed,
1 = a case failed, 2 = the sweep could not run.

The physics backend is not reported over MCP, so pass --box3d for a Box3D
editor (the flag picks the cradle's ball gap, see creation 21); --jolt is the
default. When logs/log.txt names a different backend, a warning is printed.

Usage:
    py -3 scripts/physics_drag_joint_sweep.py [--editor <path> | --port <port>] [--box3d]
"""

import argparse
import math
import os
import subprocess
import sys

REPO_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(REPO_ROOT, "scripts"))
sys.path.insert(0, os.path.join(REPO_ROOT, "scripts", "creations"))
import editor_build  # noqa: E402
from prepared_asset_verify import add_editor_arguments, editor_client  # noqa: E402
from common import Creation  # noqa: E402

CRADLE_SCRIPT = os.path.join(REPO_ROOT, "scripts", "creations", "creation_21_newtons_cradle.py")
BALL_COUNT = 5
GRAB_OFFSET = (0.047, 0.017, 0.054)
STEP_SECONDS = 1.0 / 240.0
STEPS_PER_GOAL = 4
HIT_SPEED = 0.5  # m/s in one step
HIT_STEPS = 8

TRANSLATIONS = [
    ("far +X 2 m slow",      "Ball 3", {"translation": [2.0, 0.0, 0.0],  "frames": 60}),
    ("far +X 2 m fast",      "Ball 3", {"translation": [2.0, 0.0, 0.0],  "frames": 2}),
    ("out of plane +Z 1 m",  "Ball 3", {"translation": [0.0, 0.0, 1.0],  "frames": 30}),
    ("up +Y 1 m (slack)",    "Ball 3", {"translation": [0.0, 1.0, 0.0],  "frames": 30}),
    ("down -Y 0.5 m",        "Ball 3", {"translation": [0.0, -0.5, 0.0], "frames": 30}),
    ("end ball into row -X", "Ball 5", {"translation": [-0.6, 0.0, 0.0], "frames": 10}),
    ("diagonal far fast",    "Ball 5", {"translation": [1.5, 1.0, 1.5],  "frames": 3}),
]

CASES = (
    [("drag_selection", label, ball, drag) for label, ball, drag in TRANSLATIONS]
    + [("drag_selection", "rotate 90 about X", "Ball 3",
        {"rotation_axis": [1.0, 0.0, 0.0], "rotation_angle_deg": 90.0, "frames": 20})]
    + [("physics_drag", label, ball, drag) for label, ball, drag in TRANSLATIONS]
    + [("physics_drag", "reported drag Ball 5", "Ball 5",
        {"target": [0.87, 0.36, -0.22], "frames": 60})]
)


# ------------------------------------------------------------ world transforms

def quat_to_mat3(q):
    x, y, z, w = q
    return [
        [1.0 - 2.0 * (y * y + z * z), 2.0 * (x * y - z * w),       2.0 * (x * z + y * w)],
        [2.0 * (x * y + z * w),       1.0 - 2.0 * (x * x + z * z), 2.0 * (y * z - x * w)],
        [2.0 * (x * z - y * w),       2.0 * (y * z + x * w),       1.0 - 2.0 * (x * x + y * y)],
    ]


def local_matrix(node):
    """3x4 affine [R*S | T] of a get_scene_nodes entry (parent from node)."""
    r = quat_to_mat3(node.get("rotation_xyzw", [0.0, 0.0, 0.0, 1.0]))
    s = node.get("scale", [1.0, 1.0, 1.0])
    t = node.get("position", [0.0, 0.0, 0.0])
    return [[r[i][0] * s[0], r[i][1] * s[1], r[i][2] * s[2], t[i]] for i in range(3)]


def compose(a, b):
    """a * b of two 3x4 affine matrices."""
    out = []
    for i in range(3):
        row = [sum(a[i][k] * b[k][j] for k in range(3)) for j in range(3)]
        row.append(sum(a[i][k] * b[k][3] for k in range(3)) + a[i][3])
        out.append(row)
    return out


def world_positions(nodes, names):
    """World positions of the named nodes, composed up each parent chain.
    A prim without a transform (a Scope) contributes identity."""
    by_id = {node["id"]: node for node in nodes}
    by_name = {node["name"]: node for node in nodes}
    result = {}
    for name in names:
        node = by_name.get(name)
        if node is None:
            raise RuntimeError(f"node '{name}' not found in the scene")
        matrix = local_matrix(node) if "position" in node else None
        parent_id = node.get("parent_id")
        while parent_id is not None and parent_id in by_id:
            parent = by_id[parent_id]
            if "position" in parent:
                parent_matrix = local_matrix(parent)
                matrix = parent_matrix if matrix is None else compose(parent_matrix, matrix)
            parent_id = parent.get("parent_id")
        result[name] = [matrix[0][3], matrix[1][3], matrix[2][3]] if matrix is not None else [0.0, 0.0, 0.0]
    return result


def measure(nodes, ball):
    """(worst hinge-to-pivot distance, the ball it belongs to), the world
    position of the dragged ball and those of all balls."""
    names = [f"Ball {index}" for index in range(1, BALL_COUNT + 1)]
    for index in range(1, BALL_COUNT + 1):
        names += [f"Ball {index} Hinge", f"Ball {index} Pivot"]
    positions = world_positions(nodes, names)
    worst = (0.0, "")
    for index in range(1, BALL_COUNT + 1):
        distance = math.dist(positions[f"Ball {index} Hinge"], positions[f"Ball {index} Pivot"])
        if distance > worst[0]:
            worst = (distance, f"Ball {index}")
    return worst, positions[ball], [positions[f"Ball {index}"] for index in range(1, BALL_COUNT + 1)]


# -------------------------------------------------------------------- stepping

class Phase:
    """The readings of one phase: the worst separation apart from hits, and the worst after a hit."""

    def __init__(self):
        self.free = (0.0, "")
        self.hit = (0.0, "")
        self.failed_steps = 0

    def add(self, sample, threshold, hit_opening):
        """hit_opening: how far a hit of the last steps can have opened a hinge, 0 without one."""
        if hit_opening > 0.0:
            self.hit = max(self.hit, sample)
        else:
            self.free = max(self.free, sample)
        if sample[0] > threshold + hit_opening:
            self.failed_steps += 1


class Hits:
    """Finds hits in the positions of the balls, one reading per step."""

    def __init__(self, positions):
        self.positions = positions
        self.velocities = [[0.0, 0.0, 0.0] for _ in positions]
        self.recent = []  # (steps left, opening)

    def add(self, positions):
        velocities = [[(now - before) / STEP_SECONDS for now, before in zip(a, b)] for a, b in zip(positions, self.positions)]
        change = max(math.dist(now, before) for now, before in zip(velocities, self.velocities))
        self.positions, self.velocities = positions, velocities
        self.recent = [(left - 1, opening) for left, opening in self.recent if left > 1]
        if change > HIT_SPEED:
            self.recent.append((HIT_STEPS, change * STEP_SECONDS))
        return max((opening for _, opening in self.recent), default=0.0)


def step(c, ball, calls=()):
    """Runs the calls and one fixed step, and measures the scene in the same frame."""
    results = c.batch([*calls,
                       {"tool": "advance_time", "arguments": {"seconds": STEP_SECONDS}},
                       {"tool": "get_scene_nodes", "arguments": {"scene_name": c.scene}}])
    return measure(results[-1]["result"]["nodes"], ball)


def goal_arguments(tool, drag, grab_point, fraction):
    """The drag's goal at a fraction of its way, as the tool takes it."""
    if tool == "physics_drag":
        end = drag.get("target") or [grab_point[i] + drag["translation"][i] for i in range(3)]
        return {"target": [grab_point[i] + (end[i] - grab_point[i]) * fraction for i in range(3)]}
    if "translation" in drag:
        return {"translation": [value * fraction for value in drag["translation"]]}
    return {"rotation_axis": drag["rotation_axis"], "rotation_angle_deg": drag["rotation_angle_deg"] * fraction}


# ---------------------------------------------------------------------- cases

def build_cradle(port, backend):
    command = [sys.executable, CRADLE_SCRIPT, "--reuse", "--scene-only", "--no-save",
               "--port", str(port), f"--{backend}"]
    completed = subprocess.run(command, cwd=REPO_ROOT, capture_output=True, text=True)
    if completed.returncode != 0:
        raise RuntimeError(f"creation_21 failed ({completed.returncode}):\n{completed.stdout}\n{completed.stderr}")


def run_case(c, args, tool, label, ball, drag):
    c.call("advance_time", {"mode": "manual"})  # before the cradle plays, so that it has made no step
    build_cradle(args.port, args.backend)
    c.attach_scene()
    c.settle()
    nodes = c.nodes()
    baseline, ball_start, positions = measure(nodes, ball)
    ball_node = next((node for node in nodes if node["name"] == ball and node["type"] == "Mesh"), None)
    if ball_node is None:
        raise RuntimeError(f"'{ball}' mesh not found")

    request = {"frames": 1, "release": False}
    grab_point = None
    if tool == "drag_selection":
        c.select([ball_node["id"]])
    else:
        center = world_positions(nodes, [ball])[ball]
        grab_point = [center[i] + GRAB_OFFSET[i] for i in range(3)]
        request.update({"scene_name": c.scene, "node_name": ball, "grab_point": grab_point})

    threshold = args.threshold_mm / 1000.0
    hold, after, hits = Phase(), Phase(), Hits(positions)
    moved = 0.0
    goal_count = drag["frames"]
    for index in range(goal_count * STEPS_PER_GOAL + round(args.hold_s / STEP_SECONDS)):
        calls = []
        goal = index // STEPS_PER_GOAL
        if (index % STEPS_PER_GOAL == 0) and (goal < goal_count):
            arguments = goal_arguments(tool, drag, grab_point, (goal + 1) / goal_count)
            calls = [{"tool": tool, "arguments": {**arguments, **(request if goal == 0 else {"action": "move"})}}]
        sample, ball_position, positions = step(c, ball, calls)
        hold.add(sample, threshold, hits.add(positions))
        moved = max(moved, math.dist(ball_position, ball_start))
    c.mutate(tool, {"action": "release"})
    if tool == "drag_selection":
        c.clear_selection()
    for _ in range(round(args.after_s / STEP_SECONDS)):
        sample, _, positions = step(c, ball)
        after.add(sample, threshold, hits.add(positions))
    return {"tool": tool, "label": label, "ball": ball, "baseline": baseline, "moved": moved, "hold": hold, "after": after}


def check_backend(backend):
    log_path = editor_build.log_path()
    try:
        with open(log_path, "r", encoding="utf-8", errors="replace") as log:
            head = log.read(200000)
    except OSError:
        return
    logged = "box3d" if "box3d physics backend initialized" in head else "jolt"
    if logged != backend:
        print(f"warning: {log_path} names the {logged} backend but --{backend} is in effect; "
              f"pass --{logged} if that log is this editor's", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    add_editor_arguments(parser)
    backend = parser.add_mutually_exclusive_group()
    backend.add_argument("--jolt", dest="backend", action="store_const", const="jolt",
                         help="the editor runs the Jolt backend (default)")
    backend.add_argument("--box3d", dest="backend", action="store_const", const="box3d",
                         help="the editor runs the Box3D backend")
    parser.set_defaults(backend="jolt")
    parser.add_argument("--threshold-mm", type=float, default=1.0,
                        help="largest allowed hinge-to-pivot distance (default 1.0)")
    parser.add_argument("--hold-s", type=float, default=1.0, help="seconds a drag is held (default 1.0)")
    parser.add_argument("--after-s", type=float, default=2.5,
                        help="seconds watched after the release (default 2.5)")
    parser.add_argument("--only", default=None,
                        help="run only the cases whose tool or label contains this text")
    args = parser.parse_args()
    with editor_client(args) as client:
        args.port = client.port
        return sweep(args)


def sweep(args):
    check_backend(args.backend)
    cases = [case for case in CASES
             if (args.only is None) or (args.only in case[0]) or (args.only in case[1])]
    if not cases:
        print(f"no case matches --only '{args.only}'")
        return 2

    try:
        c = Creation("physics drag joint sweep", port=args.port, reuse=True, keep_scenes=True,
                     manage_windows=False)
    except Exception as error:  # noqa: BLE001
        print(f"no editor MCP server on port {args.port}: {error}")
        return 2
    rows = []
    for tool, label, ball, drag in cases:
        try:
            row = run_case(c, args, tool, label, ball, drag)
        except Exception as error:  # noqa: BLE001 - report and stop the sweep
            print(f"{tool} '{label}': sweep failed: {error}", flush=True)
            return 2
        rows.append(row)
        print(f"{tool:14s} {label:22s} {'pass' if row['hold'].failed_steps + row['after'].failed_steps == 0 else 'FAIL'}", flush=True)
    c.call("advance_time", {"mode": "wall_clock"})

    print()
    print(f"backend {args.backend}, threshold {args.threshold_mm:.3f} mm, hold {args.hold_s} s, after release {args.after_s} s; mm: worst step without / after a hit")
    print(f"{'tool':14s} {'case':22s} {'moved m':>7s} {'start mm':>8s} {'hold':>17s}  {'after release':>17s}  {'failed steps':>12s}  result")
    failed = 0
    for row in rows:
        hold, after = row["hold"], row["after"]
        failed_steps = hold.failed_steps + after.failed_steps
        failed += 1 if failed_steps > 0 else 0
        print(f"{row['tool']:14s} {row['label']:22s} {row['moved']:7.3f} {1000.0 * row['baseline'][0]:8.3f}"
              f"   {1000.0 * hold.free[0]:6.3f} / {1000.0 * hold.hit[0]:6.3f}    {1000.0 * after.free[0]:6.3f} / {1000.0 * after.hit[0]:6.3f}"
              f"  {failed_steps:12d}  {'pass' if failed_steps == 0 else 'FAIL'}")
    print()
    print(f"{len(rows) - failed} of {len(rows)} cases passed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
