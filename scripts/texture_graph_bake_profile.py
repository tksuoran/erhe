#!/usr/bin/env python3
"""Summarize a texture graph bake profile (doc/editor/graph_texture.md "Bake profile").

The input is the reply of the MCP tool texture_graph_bake_profile 'stop', saved as JSON.

  py -3 scripts/texture_graph_bake_profile.py profile.json
  py -3 scripts/texture_graph_bake_profile.py profile.json --top 20 --trace trace.json

--trace writes a trace-event file for ui.perfetto.dev.
"""

import argparse
import collections
import json


def union_us(intervals):
    """The time at least one interval covers."""
    total = 0
    reached = None
    for begin, end in sorted(intervals):
        begin = begin if reached is None else max(begin, reached)
        if end > begin:
            total += end - begin
        reached = end if reached is None else max(reached, end)
    return total


def overlap_us(intervals, begin, end):
    return union_us([(max(a, begin), min(b, end)) for a, b in intervals if b > begin and a < end])


def trim_idle(frames):
    busy = [i for i, frame in enumerate(frames) if frame["state"] != "idle"]
    return frames[busy[0]:busy[-1] + 1] if busy else []


def summarize(profile, top):
    frames = trim_idle(profile["frames"])
    if not frames:
        print("no bake was recorded")
        return
    begin, end = frames[0]["begin_us"], frames[-1]["end_us"]
    spans = [s for s in profile["spans"] if s["end_us"] > begin and s["begin_us"] < end]
    by_stage = collections.defaultdict(list)
    for span in spans:
        by_stage[span["stage"]].append((span["begin_us"], span["end_us"]))
    wall = end - begin
    print(f"bake session: {wall / 1e6:.2f} s, {sum(f['frame_count'] for f in frames)} frames, "
          f"longest frame {max(f['longest_us'] for f in frames) / 1e6:.2f} s")

    print("\nwhat the baker did, frame by frame (adds up to the session)")
    states = collections.defaultdict(lambda: [0, 0, 0])
    for frame in frames:
        entry = states[frame["state"]]
        entry[0] += frame["end_us"] - frame["begin_us"]
        entry[1] += frame["frame_count"]
        entry[2] += frame["pass_count"]
    for state, (us, count, passes) in sorted(states.items(), key=lambda item: -item[1][0]):
        print(f"  {state:14} {us / 1e6:7.2f} s {100 * us / wall:5.1f} %  {count:5} frames  {passes:4} passes")

    print("\nstages, on any thread (they overlap the frames above and each other)")
    for stage, intervals in sorted(by_stage.items(), key=lambda item: -union_us(item[1])):
        lengths = [b - a for a, b in intervals]
        print(f"  {stage:14} {union_us(intervals) / 1e6:7.2f} s  n={len(lengths):4}  sum {sum(lengths) / 1e6:7.2f} s  longest {max(lengths) / 1e6:5.2f} s")

    gpu = profile["gpu"]
    gpu_us = sum(m["us"] for m in gpu)
    missed = sum(m["name"] == "not measured" for m in gpu)
    print(f"\nGPU time of the bake passes: {gpu_us / 1e6:.2f} s in {len(gpu) - missed} measurements" + (f", {missed} not measured" if missed else ""))
    passes = collections.Counter()
    for measurement in gpu:
        passes[measurement["name"]] += measurement["us"]
    for name, us in passes.most_common(top):
        print(f"  {us / 1e3:9.1f} ms  {name}")

    print("\nby graph: wait for the former graphs / programs / memory, render, GPU time")
    graphs = {}
    for frame in frames:
        if frame["graph"]:
            graphs.setdefault(frame["graph"], collections.Counter())[frame["state"]] += frame["end_us"] - frame["begin_us"]
    for graph, times in graphs.items():
        own = sum(us for name, us in passes.items() if name.startswith(graph + " "))
        print(f"  {graph:30} " + " / ".join(f"{times[s] / 1e6:5.2f}" for s in ("wait_former", "wait_programs", "wait_memory"))
              + f", {times['render'] / 1e6:5.2f}, {own / 1e6:5.2f} s")

    waits = [(f["begin_us"], f["end_us"]) for f in frames if f["state"] in ("wait_former", "finish")]
    if waits:
        total = sum(b - a for a, b in waits)
        print(f"\nwhat ran during wait_former and finish ({total / 1e6:.2f} s)")
        for stage, intervals in sorted(by_stage.items()):
            print(f"  {stage:14} {sum(overlap_us(intervals, a, b) for a, b in waits) / 1e6:7.2f} s")
        everything = [interval for intervals in by_stage.values() for interval in intervals]
        print(f"  {'nothing':14} {(total - sum(overlap_us(everything, a, b) for a, b in waits)) / 1e6:7.2f} s")


def write_trace(profile, path):
    events = [{"ph": "M", "pid": 1, "tid": 0, "name": "thread_name", "args": {"name": "baker state"}}]
    for frame in profile["frames"]:
        events.append({"ph": "X", "pid": 1, "tid": 0, "name": f"{frame['state']} {frame['graph']}", "ts": frame["begin_us"],
                       "dur": frame["end_us"] - frame["begin_us"], "args": {"frames": frame["frame_count"], "passes": frame["pass_count"]}})
    for span in profile["spans"]:
        events.append({"ph": "X", "pid": 1, "tid": 1 + span["thread"], "name": f"{span['stage']} {span['name']}", "ts": span["begin_us"],
                       "dur": span["end_us"] - span["begin_us"]})
    with open(path, "w", encoding="utf-8") as handle:
        json.dump({"traceEvents": events}, handle)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("profile", help="JSON reply of texture_graph_bake_profile 'stop'")
    parser.add_argument("--top", type=int, default=12, help="bake passes to list")
    parser.add_argument("--trace", help="write a trace-event file here")
    args = parser.parse_args()
    with open(args.profile, encoding="utf-8") as handle:
        profile = json.load(handle)
    summarize(profile, args.top)
    if args.trace:
        write_trace(profile, args.trace)


if __name__ == "__main__":
    main()
