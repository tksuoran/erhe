# Geometry graph output mesh cache

Status: in progress

Open item 45. Extends the residency behavior in
`doc/editor/geometry_nodes.md` and the derived-data storage in
`doc/editor/prepared_assets.md`. The storage and portability rulings are
in `doc/plans/texture_graph_memory.md` "Rulings".

## D1. Inputs and the published revision

Build a versioned key from `write_graph_mesh_graph()`'s evaluation data
(factory types, parameters, ordered links and display/ghost indices) and
the external inputs captured for that evaluation. Preserve link order for
multi-input nodes. Use deterministic encoding and typed, length-delimited
fields with the asset-store key builder. Key equality must survive a
second editor process and the supported scene round trip. Advance the
recipe version when a node or dependency encoding changes the result.

Have the source nodes contribute the snapshot they hand to the worker.
Cover brush and scene-mesh geometry with topology and attribute content,
the captured curve profile and capture state, and the captured local or
world matrix of a transform driver. Encode numeric captures bit-exactly.
Stable references identify what to resolve, and captured values establish
what it read. Resolve materials at install through the output node's
existing material reference, including its fallback. A material that
enters the graph through a pin must have its consumed values covered by
the key for those nodes to qualify.

For groups, parse the same bytes whose digest is in the key. Include
nested group contents in traversal order and use the evaluator's path
resolution and nesting limit. A missing, invalid or cyclic group, an
unresolved source, or a node with an unaccounted external input makes the
graph ineligible until its inputs can be established. Resolve graph-
produced scene-mesh sources in producer order when their published inputs
are available. A cyclic graph-to-graph dependency uses ordinary evaluation.

Carry the key on the evaluation run that owns the snapshot. Associate it
with the actual published mesh revision only on a successful output
publish. Failed runs, restore-only runs, and results superseded by edits
supply no new cache entry. At save, compare the current resolved input key
with the key stamped on the current publication. This prevents saving
new graph inputs with an old mesh when a worker finishes after an edit.
Compute at load, publication and save or export boundaries.

## D2. Mesh data and installation

Give mesh bakes their own asset-store item kind and payload version. Record
the public item-kind addition in `CHANGELOG.md`. One item holds the main and ghost outputs as optional geometry records. A
record with neither output represents a successful empty bake. Encode
polygon rings, edge endpoints and attribute stores with
`Geometry_flat_data` from `erhe_geometry/geometry_serialization.hpp`.
Before choosing its numeric encoding, test that the flat representation
round-trips the precision and attributes of every eligible output.
Validate version, sizes, counts and indices before allocating or decoding;
publish only after the whole item has decoded and its runtime products
have been built.

Share the product-build path of `Geometry_output_node` to recreate render
streams, raytrace shapes and any current-backend physics shapes. Feed it
the already processed geometry from the item. Publish on the main thread
through `Graph_mesh::set_baked_products()` and the normal bound-node push.
One publish serves every binding. A miss or an unusable item leaves the
graph eligible for its ordinary first evaluation.

A mesh-only hit consumes the graph's birth dirty flag and initializes all
unevaluated node payloads and previews as missing, including scalars and
materials. The existing `release_intermediates()` only drops previously
computed heavy payloads, so using it alone would leave a clean node with
default inputs on the next edit. An open window or MCP hold requests
restoration and preserves the baked revision. A real edit restores the
dependencies it needs and republishes. Initialize source capture and
observer state before accepting the hit, so initial resolution does not
look like a new edit. Install before scheduling the graph's first run and
recheck scene lifetime and graph state if product construction completes
asynchronously.

Eligibility starts with one top-level mesh output and all of its inputs
covered by D1. Graphs with `sdf_raymarch` or `sdf_function_output` continue
through evaluation because their published scene products include live
functions. Multiple mesh outputs also use normal evaluation until their
publication semantics are represented in the cache.

## D3. Editor assets

Save the item beside a glTF scene through the existing Save Scene path and
editor asset store. Keep the graph and its bindings in the scene file. The
USD save path continues to carry the authored graph for evaluation on load.
Open the sidecar after the scene's references, variants and transforms
have been applied. Defer the decision for inputs produced by a later
load phase until that phase completes, or evaluate when capture cannot
establish a key. Old assets and scenes moved without their sidecars use
the same miss path. Keep a mesh bake out of export's required item set
and account for it as editor-only data in status and drop handling.
Cover Save As and close during load with the existing scene task and
save-job ownership rules.

## D4. Prepared assets

The current prepared Scene item exports graph-derived triangles as
ordinary meshes and omits the geometry graph and its bindings. Export
graph inputs and bindings for graphs whose dependencies the prepared
file can supply on its own. Start with self-contained mesh graphs. Keep
the existing baked-mesh export for graphs that depend on inputs the
prepared file cannot supply. Revisit eligibility as their inputs become
portable. In particular, a path to a group file on the authoring machine
does not make the file portable. Preserve baked meshes for export modes
that consume them, including world-space baking and PVS, until their
dependency on those meshes is addressed.

For a graph exported as inputs, a cold prepared run evaluates and stores
the D2 item under its input key. A warm run looks up the same key before
its first evaluation. Keep prepared files read-only, with their portable
graph inputs and no cache item dependency. Share one
`Derived_data_cache` owner and its serialized last-use and eviction work
between mesh and texture bakes. Apply the existing scene size limits to
both kinds together. A disabled or unavailable cache leaves the scene
load functional.

## Steps

The input-key checks cover changes during evaluation and nested group files.
The codec checks cover precision, attributes, malformed items and empty and
ghost-only payloads. Fresh-process checks cover a Save As sidecar, released
payload restoration, an edit of the restored graph, damaged editor items,
cold and warm prepared starts and eviction across both bake kinds.

1. **Input identity (D1).** Resolve graph-produced scene meshes in producer
   order before they can supply a key. Groups with scene-dependent members
   use ordinary evaluation.
2. **Payload and released installation (D2).** Add the item codec and
   share output product construction. Test empty and ghost-only outputs,
   polygon and attribute round trips and malformed data. Extend the
   geometry node smoke script with a cache-hit case that observes the
   published revision, restores intermediates through MCP, and then
   edits an input driven by an unevaluated scalar.
3. **Editor asset (D3).** Save in one editor, load in a fresh one, and
   assert an item hit before using any graph query that holds residency.
   Check zero publishing evaluations on the warm load, matching geometry
   and bindings, and an evaluation after changing an external input.
   Exercise a missing or damaged item, Save As, and close during lookup.
4. **Prepared run (D4).** Extend `scripts/prepared_asset_verify.py` with
   a geometry graph group. Run Export, remove access to the authoring
   inputs, then start with an empty cache and restart with the cache
   populated. Assert a cold evaluation, a warm hit without evaluation,
   unchanged prepared bytes, and eviction shared with texture bakes.
   Include a graph that exports as ordinary mesh and a prior-format
   prepared file. Compare the same bound mesh behavior on both starts.
5. **Final verification.** Build the editor and affected test targets
   through the Linux Vulkan build flow. Run the geometry node smoke and
   prepared asset verify scripts and the affected test suites. Use
   isolated headless jobs and state-based waits
   (`doc/testing.md`, `doc/agents/editor_runs.md`). Count graph publications
   and cache hits to verify the cold and warm paths. Record optional
   timings independently of the pass criteria. Move built behavior into
   the owning documents and close item 45.

## Harness

The execution workflow is `doc/agents/orchestration_harness.md`.
Steps 1, 2 and 4 use Opus for capture ownership, residency and prepared
export decisions. Step 3 uses Sonnet after the D2 install interface is
set. The orchestrator owns step 5 and reviews every unit's diff. Fable
medium reviews follow steps 2 and 4, covering snapshot identity and
released-state semantics first, then both store lifecycles and export
portability. Each checkpoint builds the affected Linux Vulkan targets
and runs the checks for its changes.
