# Texture graph: absolute and relative resolutions for intermediate targets

Status: proposed

Extends `doc/editor/texture_graph.md` "Buffer" and "Iteration zones".

The user, 2026-12-13, on finding a 2048 buffer behind a 256 output: "It
sounds off that we had 2048 sized buffers/images when output resolution was
set to 256. I would have expected intermediate node resource resolutions be
derived/matched from the output resolution." Ruling, 2026-12-13: "We want
multiple options 1) explicit absolute resolution 2) Relative scale (say 0.5,
1.0 or 2.0) of output node. Default to 1.0 output resolution."

## What is true now

Most nodes own no resolution at all: a graph composes into one fragment
shader per materializing node, so an ordinary node is inlined and evaluated
at the resolution of whatever target consumes it. Resolution exists only on
the nodes that own a render target: Output and Material output (default
1024), Buffer (default 512), the iteration end and zone nodes, `sdf_render`
and `image`. Each keeps its own `m_size_index` into a table of 128 to 2048
and serializes it as `"size"`; `render_target_size()` returns it. Nothing
relates one of those sizes to another, so a buffer feeding a 256 output
renders 2048 x 2048 (64 MB, 64 times the fill rate) for detail the output
discards.

The Buffer node's fixed size is deliberate - it is the explicit
render-to-texture cut point, as Material Maker's `gen_buffer` is - so the
ruling keeps the absolute mode and makes the relative mode the default.

## The two modes

```cpp
enum class Target_size_mode : unsigned int { relative = 0, absolute };
```

- `relative`: the target is `scale` times the resolution of the materializing
  node that consumes this one, rounded to the size table. `scale` is one of
  0.25, 0.5, 1.0, 2.0 (a combo, not a free float: the sizes are powers of two
  and a key must not move on a rounding difference). Default 1.0.
- `absolute`: today's behaviour, the size table.

New nodes default to `relative` at 1.0. A node loaded from a file that has
only `"size"` stays `absolute` at that size, so no existing graph changes
what it renders.

JSON: `"size_mode"` (`"relative"` or `"absolute"`) beside the existing
`"size"`, and `"size_scale"` for the relative mode. `read_parameters()`
takes each key that is present; a file without `"size_mode"` is `absolute`.

## Resolving a relative size

`render_target_size()` is `const`, takes no context and is called from the
render path, from `make_target_key()` and from serialization, so the
resolved size has to be a value the node already holds - not a graph walk per
call, and never a per-frame recompute (`AGENTS.md` "No update each frame
patterns").

The node holds `m_resolved_size`, recomputed only when something it depends
on changes:

- a link is added or removed in the graph,
- a materializing node's own size, mode or scale is edited (the widget is
  the change site),
- a graph is loaded.

Each of those already has a change site in `Texture_graph` / the node
widgets; the plan adds one call from each to a graph-level
`resolve_target_sizes()`, which walks the materializing nodes once and
assigns every `relative` node its resolved size. Nothing polls.

Resolution runs downstream-first so a chain of relative nodes (a buffer
feeding an iteration zone feeding an output) resolves against the already
resolved consumer, and a cycle through an iteration zone resolves against
the zone's own target.

A node with no materializing consumer (not yet connected, or connected only
to previews) resolves to the preview size, 128, as its render target does
now.

## Open point for the user

A buffer reachable from several materializing nodes of different sizes has
no single consumer to scale from. This plan takes the largest, so no
consumer is ever fed a target coarser than it asks for, and shows the
resolved number beside the scale combo so the cost is visible. The
alternatives are the smallest (cheapest, blurs the larger consumer) or
refusing the relative mode for such a node (an error the user has to
resolve by hand).

## Keys

`make_target_key()` and the iteration zone's hash take
`render_target_size()`, so they must take the RESOLVED size, which they do
as soon as `render_target_size()` returns it: a buffer whose output grows
from 256 to 1024 then gets a different key and rebakes, which is correct.
The mode and the scale are not hashed separately - two nodes that resolve to
the same size render the same bytes.

## Steps

1. Editor: `Target_size_mode`, the `scale` member and the resolved size on
   the Buffer node alone, its two rows, its JSON and `read_parameters()`,
   and `resolve_target_sizes()` driven from the link and size change sites.
   Checks: a case in `src/editor/texture_graph/test/` proving that a
   resolved size moves the target key (the `Bake_key` suite is the only key
   suite there now; a `Target_key` suite is new), and
   `scripts/texture_graph_smoke_test.py --only buffer,residency`.
2. Editor: the same on the iteration end and zone nodes, `sdf_render` and
   `image`, sharing the Buffer node's free functions.
   Check: `scripts/texture_graph_smoke_test.py --only
   iterate_across_frames,iterate_chained_zones,iterate_nested_bypass,sdf_render`.
3. Smoke test: a buffer at 1.0 behind a 256 output renders 256; at 2.0
   renders 512; an absolute buffer keeps its size; a graph saved by this
   editor and loaded keeps mode and scale; a graph whose file has only
   `"size"` loads as absolute.
4. Documents: `doc/editor/texture_graph.md` "Buffer" and "Iteration zones"
   (the two modes, the default, what a relative size resolves against, the
   several-consumer rule), and the node parameter table.
5. Final pass, once: `ctest -j 2 -LE "gpu|editor"` and the full
   `scripts/texture_graph_smoke_test.py`.

## Harness

| Unit | Model | Why |
|---|---|---|
| 1 | opus | the resolution pass and its change sites are the design call of the plan |
| 2 | sonnet | the same shape applied to four more nodes, interface fixed by step 1 |
| 3 | sonnet | smoke test cases against a specified behaviour |
| 4 | sonnet | documents against built code |
| 5 | orchestrator | the final pass |

Reviews: after step 1 (the change sites - that nothing polls and nothing is
missed), and after step 3 (the whole behaviour). The reviewer reads the diff
and the orchestrator re-runs the step's own checks; a reviewer that did not
run the code gives its reading as a hypothesis, which the orchestrator
confirms with a repro (`doc/agents/orchestration_harness.md`).
