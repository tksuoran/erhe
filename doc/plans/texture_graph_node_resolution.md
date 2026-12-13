# Texture graph: absolute and relative resolutions for intermediate targets

Status: in progress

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
1024), Buffer and the iteration end (default 512). Each keeps its own
`m_size_index` into a table of 128 to 2048 (the outputs: 256 to 2048) and
serializes it as `"size"`; `render_target_size()` returns it. Every other
node, `sdf_render` and `image` included, renders only a thumbnail whose
size follows its display (`uses_display_scaled_preview()`), so it has no
mode. Nothing relates one of those sizes to another, so a buffer feeding a
256 output renders 2048 x 2048 (64 MB, 64 times the fill rate) for detail
the output discards.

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
takes each key that is present: `"size_mode"` sets the mode, `"size"`
without `"size_mode"` sets `absolute`, and a partial update with neither
(`texture_graph_set_parameter` of `"pause"`) keeps the mode. `"size"` is
always the stored absolute choice, never the resolved size.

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

The walk crosses group boundaries in both directions, as
`Texture_iterate_end_node::request_consumer_previews()` does: a buffer
inside a group scales from the consumers of the group's output, and a
buffer feeding a group input from the buffers and zones inside. Each group
instance holds its own subgraph, so each instance resolves by itself, and
only the outermost graph starts a resolution.

A relative size above the table (2.0 of a 2048 output) is 2048, one below it
is 128.

A node with no materializing consumer (not yet connected, or connected only
to previews) resolves to the preview size, 128, as its render target does
now.

## Several consumers

A node reachable from several materializing nodes of different sizes scales
from the largest of them (the user's ruling, 2026-12-13), so no consumer is
ever fed a target coarser than it asks for. The resolved number is shown
beside the scale combo, so the cost of the largest consumer is visible on the
node.

## Keys

`make_target_key()` and the iteration zone's hash take
`render_target_size()`, so they must take the RESOLVED size, which they do
as soon as `render_target_size()` returns it: a buffer whose output grows
from 256 to 1024 then gets a different key and rebakes, which is correct.
The mode and the scale are not hashed separately - two nodes that resolve to
the same size render the same bytes.

## Steps

1. Editor: `Target_size_mode`, the scale and the resolved size on the
   Buffer and iteration end nodes through shared code, their rows, JSON and
   `read_parameters()`, and `resolve_target_sizes()` driven from the link,
   size, and load change sites, groups included.
   Checks: deviceless cases in `src/editor/texture_graph/test/` for the
   size arithmetic and the JSON rule, and
   `scripts/texture_graph_smoke_test.py --only
   buffer,residency,iterate_across_frames,iterate_chained_zones,iterate_nested_bypass`.
2. Smoke test: a buffer at 1.0 behind a 256 output renders 256; at 2.0
   renders 512; an absolute buffer keeps its size; a graph saved by this
   editor and loaded keeps mode and scale; a graph whose file has only
   `"size"` loads as absolute; a buffer inside a group follows the output
   outside it; two outputs of different sizes give the larger.
3. Documents: `doc/editor/texture_graph.md` "Buffer" and "Iteration zones"
   (the two modes, the default, what a relative size resolves against, the
   several-consumer rule), and the node parameter table.
4. Final pass, once: `ctest -j 2 -LE "gpu|editor"` and the full
   `scripts/texture_graph_smoke_test.py`.

## Harness

| Unit | Model | Why |
|---|---|---|
| 1 | opus | the resolution pass and its change sites are the design call of the plan |
| 2, 3 | sonnet | smoke test cases and documents against built behaviour |
| 4 | orchestrator | the final pass |

Reviews: after step 1 (the change sites - that nothing polls and nothing is
missed), and after step 2 (the whole behaviour). The reviewer reads the diff
and the orchestrator re-runs the step's own checks; a reviewer that did not
run the code gives its reading as a hypothesis, which the orchestrator
confirms with a repro (`doc/agents/orchestration_harness.md`).
