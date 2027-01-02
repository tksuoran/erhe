# Geometry nodes

Stability: mostly stable

The editor's geometry node graph: a directed acyclic graph of nodes that build
and modify `erhe::geometry::Geometry` and feed the result into the scene. It
replicates the core of Blender's Geometry Nodes, scaled down to erhe. All the
code lives in `src/editor/geometry_graph/`.

Related documents: `doc/editor/geometry_graph_mesh.md` (the `Graph_mesh` asset and the
node value group that binds a scene mesh to a graph), `doc/editor/graph_editor.md` (the
shared graph-editor infrastructure), `doc/editor/texture_graph.md` (the sibling
texture graph).

## Table of Contents

1. [Architecture](#architecture)
2. [Node types](#node-types)
3. [Groups](#groups) and [Groups: reference](#groups-reference)
4. [Undo/redo](#undoredo)
5. [Serialization](#serialization)
6. [MCP tools](#mcp-tools)
7. [Verification](#verification)
8. [Blender Geometry Nodes Architecture](#blender-geometry-nodes-architecture)
9. [Key Files Reference](#key-files-reference)
10. [Future work](#future-work)

---

## Architecture

**Payload.** `Geometry_payload` (`geometry_payload.{hpp,cpp}`) is a variant
carrying `shared_ptr<erhe::geometry::Geometry>`, float, `glm::vec3`,
`glm::vec4`, `glm::mat4`, int, bool, `shared_ptr<erhe::primitive::Material>`,
`Point_cloud` (parallel position and normal arrays), `Geometry_instances`
(entries of shared source geometry plus per-instance transforms), the arc of a leaf
(`leaf_arc`), an SDF grid, an SDF function (see "SDF" below), a 2D region
("Regions" below) and a selection ("Selections" below). Each payload
type has its own pin key, and `erhe::graph::Graph::connect()` enforces key
equality, so a geometry pin only connects to a geometry pin.

**Evaluation is dirty-flag driven and incremental**, not per-frame: geometry
operations are far too expensive to run every frame the way the older
`Shader_graph` does. `Geometry_graph::evaluate_if_dirty()` re-evaluates only
when topology or a node parameter changed (node widgets call `mark_dirty()`).
Dirtiness propagates along links while nodes are visited in topological order,
clean nodes keep their cached output payloads, and a structural edit marks only
the directly affected nodes dirty at the edit site.

**Copy-on-write is the sharing model.** Geometry flows through the graph as
`shared_ptr` and is copied only by nodes that actually modify it; pass-through
cases share the upstream pointer (a single-link Join, a 0-iteration Subdivide,
an identity Transform). **Upstream geometry is never mutated**: nodes allocate
new `Geometry` objects, and render processing works on a copy, the render
geometry (below). Intermediate nodes process their outputs with connect +
build_edges only.

**Cycles are refused at connect time.** `erhe::graph::Graph` rejects a
cycle-creating link (`would_create_cycle()`), the window pre-validates before
building the undoable operation, a graph file load rejects a cycle-forming or
key-mismatched link set wholesale, and a group asset with a refused link fails
to load. Without that, `Graph::sort()` fails every frame, the cycle members can
never clear their dirty flags, and the graph re-evaluates forever - a permanent
freeze once a heavy node joins the cycle.

**Evaluation run.** `launch_evaluation()` calls `prepare_for_evaluation()` on
the live nodes, which reads the scene and the content library, and takes a
snapshot (`make_evaluation_snapshot()`): clones of the nodes with their
parameters, cached payloads, dirty flags and links. The snapshot takes the
dirty state, so an edit during the run marks the live node again and the next
run evaluates it. The worker reads and writes the clones alone; it opens no
file and parses no definition. `finish_evaluation()` copies payloads and state
back on the main thread (`take_evaluation_results()`), to the live node each
clone was made from. All of it descends into the subgraphs of groups
("Groups" below).

**A node's `evaluate()` runs only on the worker's shadow clone.** Member
state written there reaches the live node only through the finished run: on
the main thread, after the payloads are copied back, the run moves the
previews and products, and `take_evaluation_state()` copies the state a node
carries to its live node. `take_evaluation_state()` runs only for nodes whose
shadow evaluated (`Geometry_graph::evaluate()` marks them, and
`Geometry_graph_node::adopt_evaluation_state()` checks the mark), so a node
that stays clean keeps its state. It carries only state that `evaluate()`
derived from the inputs and the parameters, such as the plan or the
dimension finding behind a warning.

**`Geometry_payload::operator+=` runs only on a multi-link pin**
(`make_input_pin(..., true)`). A single-link pin replaces on connect and never
accumulates.

**Every geometry on a pin carries connectivity and edges.** Each node that
produces a geometry, merges included, runs `process_for_graph()` on it; a
consumer that meets a geometry without them fails fast on the evaluation
worker, which no handler can catch.

**External-item sources capture their geometry on the main thread.** The
brush and scene mesh source nodes read the item's geometry before the run is
handed to the worker, since the item's lazy geometry getters are not safe on
the evaluation worker.

**Render geometry.** Previews and the output need normals, tangents, texture
coordinates and edges that a payload does not have. A run makes them on a copy,
one per payload geometry, when a preview, the output or the ghost first asks
(`Render_geometries`), and the nodes inside groups use the same ones.

- The run lets go of its render geometries when the evaluation ends. A preview
  primitive has only vertex and index buffers, so a published product is the
  only owner of its geometry: tools may edit the mesh of a bound scene node in
  place, and no later run reads what they edit.
- An output that evaluates again while its source did not (physics, material)
  makes its render geometry again.
- The ghost gets a copy of its own when it shows the same payload as the
  output: an edit of a scene mesh reaches every mesh that has its geometry.
- Nodes with the same payload geometry (a pass-through node, a group and the
  source of its inner output) share one preview primitive, also when they
  evaluate in different runs: `Preview_primitives` finds it by weak references,
  and drops the expired ones after each run.

**Node previews.** With "Show node previews" on, the evaluation worker builds
each evaluated node's thumbnail input when a window shows the graph ("Residency" below), `take_preview()` moves it to the live
node when the run finishes and arms a render, and
`Geometry_graph_window::update_node_previews()` renders at most two
thumbnails per frame into the node's texture, which the node draws under its
content and tumbles on drag or hover. A node whose output 0 is an
`sdf_function` shows its function raymarched by `Sdf_raymarch_renderer`
(`renderers/sdf_raymarch_renderer.{hpp,cpp}`,
`res/editor/shaders/sdf_raymarch.{vert,frag}`; D11 of
`doc/plans/geometry_graph/sdf3d.md`); other nodes show their first geometry
output through `Brush_preview`, built without the optimized mesh variant: its
quantized fill would cover parts of the edge-line overlay, which has the exact
positions. The worker emits the function's GLSL
(`Sdf_glsl_emitter`) and computes the marched box (its bounds, or [-1, 1]^3
for an unbounded function) and the step scale 1 / L, L the largest finite
`get_lipschitz()` bound over the bounding spheres of 4^3 cells of the box
(1 when none is finite), and builds the thumbnail program
(`Sdf_raymarch_renderer::compile_thumbnail()`) unless its source hash is
cached; `finish_evaluation()` looks the program up (`prepare()`), so a
parameter edit only uploads new parameter slots when the thumbnail renders. A tree over the
parameter block capacity, a tree with no GLSL form
(`Sdf_glsl_program::unsupported`: a grid function), or a
failed compile shows a warning in place of the thumbnail, and nothing is
compiled for the first two; `Geometry_graph_node::get_warnings()` reports it too, so it
reaches `get_geometry_graph`.

`draw_preview()` requests the texture size: a power of two from 64 to 2048
that is not below the displayed size, with hysteresis when it shrinks, and at
most 256 outside the canvas (`graph_editor/preview_texture_size.hpp`). A node
that several windows draw in one frame gets the size of its largest visible
draw, and that draw gives the edge line width too (`Preview_draw_state`; the
size is chosen after the ImGui phase, when all draws of the frame are known). A
thumbnail renders when its size or its content changed, in this order: the
hovered node, a node passed over for 30 frames, nodes that grow (the most
stretched first), nodes with new content, nodes that shrink. A raymarched
thumbnail takes part only while its status is `ready`, which guarantees that it
renders. The node shows
its old texture until the new one is rendered. Both renderers generate every
mip level of the texture, and the canvas samples it with mipmaps.

The textures come from `Preview_texture_pool` (`preview/preview_texture_pool.hpp`),
one pool for both graph editors, keyed by size and format:

- `acquire()` returns a `shared_ptr` whose deleter gives the texture back to
  the pool. The node, the texture references of the ImGui frames and any
  other holder keep it lent, so it is free when the last of them, usually the
  render thread, lets go.
- That happens at the earliest while a later frame than the last one that
  samples it is rendered, so the upload command buffer that renders into it
  again is submitted after every use of the old picture, and the barriers
  before the render pass and before each mip level wait for the shader reads.
- `Preview_texture_pool::update()` takes the returned textures in once per
  frame on the main thread, which is where a texture is destroyed. Free ones
  are kept up to 64 MiB, the largest dropped first, and none while no graph is
  shown.
- `Brush_preview` lets go of its render target after the thumbnails of a frame.

`Scene_preview` keeps one depth texture per size in a 12 entry array, least
recently used replaced, so previews of several sizes in a frame and repeated
zooming create none; they are dropped when no graph is shown. A texture that is
replaced is destroyed when the frames that use it complete. `Brush_preview`
releases the color texture after the previews of a frame
(`release_color_texture()`) but keeps its render pass, so rendering the same
texture again (hover spin, arcball drag) creates no pass; a texture that came
back from the pool differs from the kept one and rebuilds it.

Edge lines of a node preview are `graph_node_preview_edge_lines.width` pixels
wide on screen at zoom 1 and above, and shrink with the zoom below 1:
`render_node_preview()` renders them `width * texture size / max(displayed
size, unzoomed size)` texels wide (at least 1 texel). A preview renders again
when that reference size changed by more than a factor 1.2 since its last
render. Two windows that show a node at different zooms share its texture, so
the lines are thinner in the smaller one. Brush thumbnails keep the width in
texels.

**Residency.** Only a graph shown in the editor keeps its previews and
intermediate payloads (user, 2026-12-12: "release intermediate resources when
editor is not open and final bake is ready"); every other graph keeps the
published output mesh. `Geometry_graph_residency` decides:

- A graph a Geometry Graph window draws is **shown**. The window reports it
  when that changes: drawn, hidden (also behind another dock tab), another
  target, closed.
- It reports the level, the graph itself or an entered group
  (`set_shown_level()`). When no other window shows the level it leaves, the
  previews of that level drop to textures of at most 256 and keep showing;
  they grow back when the level is drawn again. A group that closes drops its
  inner previews, and a node removed from the graph gives up its texture and
  gets a new one when an undo brings it back.
- A graph read by MCP `get_geometry_graph` is **held**: it keeps its payloads
  until 60 frames pass without a read. It has previews only while it is shown.
- Any other graph is **released** 60 frames after its last run. Until then
  the next edit finds its inputs, so a drag of a transform driver evaluates
  incrementally. The release drops the payloads that hold meshes, points,
  instances, grids or regions, the preview primitives and the preview textures; numbers,
  materials, selections and SDF function trees stay (a tree over a grid keeps that grid).
- A run of a released graph evaluates the edited nodes and their dependents as
  always, and before them the clean nodes whose released output those read
  ("restoring node" in the `editor.graph_editor` trace). It builds no previews.
- A released graph that is shown or held runs once to restore its payloads, and
  when shown its previews; a held graph that gets shown runs once for its
  previews. Such a run marks nothing dirty and publishes nothing:
  `Graph_mesh::get_baked_revision()` stays, and the bound nodes keep their
  meshes and bodies. A restored source node reads its brush or scene mesh as it
  is now.
- All of this includes the nodes in the subgraphs of groups. A group whose
  subgraph released a payload is itself restored.

MCP `get_geometry_graph_memory` reports what each graph holds without holding
it, and how many of the payloads are in subgraphs (`inner_payload_count`). For a shown graph it lists the displayed, requested and texture
size and the visibility of each preview (`previews`), and for the pool the used and free textures and bytes and the number of
textures created (`preview_pool`). The gates are `scripts/geometry_nodes_smoke_test.py --only residency`, `--only render_geometry` ("Render geometry") and `--only preview_textures` (zoom sweeps: no stretched or leaked preview, off-screen limit, pool limits, hide and show, group enter and leave, remove and undo).

**Profile.** Each run measures the time and the bytes of the graph.

- `Geometry_graph::evaluate()` times each evaluated node's `evaluate()` and its `build_preview_primitive()` with the steady clock. The values
  reach the live node through `adopt_evaluation_state()`, also for the nodes inside groups, and `get_geometry_graph` reports them as
  `evaluate_ms` and `preview_ms` of the last evaluation (absent while the node never ran; `preview_ms` is absent when the run built no
  preview). A group's `evaluate_ms` includes its inner nodes.
- The operations run on the evaluation worker's own thread, so one `Operation_timing` collector (`erhe_geometry/operation/operation_timing.hpp`)
  installed on that thread for the run (`Run_phase_collector`, `geometry_graph_timing.hpp`) sees all of them. It is installed only when the
  `editor.graph_editor` log is at trace level. Each evaluated node then writes one trace line, `Geometry_graph: timed node '<name>' <id>:
  evaluate=<ms> ms preview=<ms> ms phases (ms): <phase>=<ms> ...`, the phases summed per name: the `cc_*`, `interpolate`, `sanitize` and
  `process` phases of the subdivision, `render_geometry_copy` and `render_geometry_process` of the node that first needs a render geometry,
  `preview_renderable_mesh` of the preview, and for the output node `output_renderable_mesh`, `output_raytrace`, `output_convex_hull` and
  `output_ghost_renderable_mesh`. Phases nest: the `process_*` steps are also part of `process` or `render_geometry_process`, and the
  `mesh_*` steps (`doc/erhe/primitive.md` "Build timing") of the renderable mesh phases. Loading a stored mesh bake
  writes `Geometry_graph: stored mesh bake loaded: read=<ms> ms total=<ms> ms phases (ms): ...` with the output node's phases of the rebuild.
- `get_geometry_graph_memory` adds per graph `geometry_bytes` (distinct payload geometries, those of groups too), `preview_geometry_bytes`
  (0: a preview keeps no geometry), `preview_buffer_bytes` (their pool allocations), `product_bytes` split into `product_geometry_bytes`,
  `product_gpu_bytes` and `product_raytrace_bytes`, and `run_peak_bytes`. A geometry or primitive that several nodes hold counts once.
  `run_peak_bytes` is set when a run finishes, before the hand-over: the distinct geometries of the live and the shadow graph.
  `Geometry::get_byte_count()` counts the allocated capacity of the Geogram attribute stores of vertices, facets, corners and edges, the
  corner, edge and facet index arrays (by element count), and the connectivity lists.
- Not counted: allocator overhead; points, instances and SDF grids; render geometries made during a run; the collision shape
  of the products; the edge-line sharing of a preview; textures (`preview_pool` has them); debug text and lines; object names.
- The harness `TimingHarness.DISABLED_GraphSphereSubdivide` (`erhe_geometry_tests --gtest_also_run_disabled_tests`) prints the phases and
  bytes per level of five Catmull-Clark levels of the sphere of the graph tests.
- Gates: `scripts/geometry_nodes_smoke_test.py --only residency`.

**While a scene plays.** No run starts and no finished run is published while
any scene plays, because a run gives the bound nodes new meshes and bodies.
A graph that a simulated node drives (`transform_from_node`) stays dirty and
runs once after the stop. `get_geometry_graph` then replies at once with the
last evaluated payloads and `evaluation_held` true.

**Grid trees in the previews.** A function tree with an
`sdf_function_from_grid` leaf carries the grid's NanoVDB words as emitter
buffer data (`doc/erhe/voxel.md` "Grid function"). Its program declares the
read-only `sdf_buffer` block (binding 2) and compiles with `res/shaders` on
its include paths; programs without buffer data keep the plain layout. The
GPU buffer is one `Sdf_raymarch_buffer` per buffer key: `prepare()` and
`prepare_viewport()` (when a run finishes) give it to the
`Sdf_raymarch_source` that pairs it with its input, uploading it unless a
live one with that key exists. The holders of a source are the node's
thumbnail preview, the `sdf_raymarch` node's published source, its
`Graph_mesh` entry, the bound nodes' `Geometry_graph_mesh_system` entries
and the frame's `Sdf_raymarch_draw`; a node removed from the graph drops
its sources, so the buffer is released with its last holder, on the main
thread, and the backend defers the free past the frames in flight.
A program whose buffer data exceeds 128 MiB gets the status "Grid too large
for the preview" before any compile. The march takes at most
96 + |box diagonal| / (T * step scale) steps, capped at 768, where T is the
trusted band; the cap can leave holes on long grazing rays in very large
boxes. The evaluation run builds the programs of the sources it emits,
on its worker thread (inline on the main thread on a device without worker
contexts), so the main thread keeps answering while a grid tree compiles
(about 4.3 s on RADV with cold caches). The thumbnail and viewport forms
are two caches keyed by source hash under one mutex: a compile looks its
hash up under the lock, builds outside it and inserts under it, the first
entry of a hash staying; an entry, a failed build included, is never
written after insertion nor evicted, so the pointers the composition
prepare stores stay valid. `prepare()` and `prepare_viewport()` compile
nothing: they return the cached entry's status (`pending` without one) and
give the source its buffer. Each build logs one line: the form, the source
hash, the milliseconds and whether the thread is the main thread.

**Viewport preview.** The `sdf_raymarch` sink node (`nodes/sdf_raymarch_node`,
built in every configuration, palette category "SDF") shows its input function
in the scene viewports at every scene node the graph's `Graph_mesh` controls.
It has the box parameters of `sdf_grid_from_function` (voxel size, auto box, center,
size; `make_sdf_box_plan()` serves both nodes) and shows `max(f, box
distance)` with the box shrunk by the narrow band, so the preview is the shape
`sdf_grid_from_function` with the same box meshes. The worker emits the function's GLSL
for the box; when the run finishes, `Sdf_raymarch_node::take_evaluated()`
moves the box plan behind the node's warnings to the live node, looks up the
viewport program the run built (`compile_viewport()` in
`Sdf_raymarch_node::evaluate()`), and publishes the source
to the asset (`Graph_mesh::set_sdf_raymarch_source()`, one per node, a
revision per change), and each bound node's
`Geometry_graph_mesh_system` entry copies the published sources when the
revision moves. Publication happens only when a run finishes. Per frame, the "SDF raymarch" composition pass
(`Sdf_raymarch_composition_pass`, after the opaque and alpha-tested fills)
collects the visible bound nodes' inputs with their world transforms in the
prepare phase (skipped when nothing is published), and
`Sdf_raymarch_renderer::render_viewport()` draws each published function
as the `VARIANT_SDF_RAYMARCH` variant of `standard.{vert,frag}` (the emitted
source, then `#include "standard.frag"`; `doc/erhe/shader_variants.md` "SDF
raymarch"), lit inside a `Scene_pass_resources` pass with the fill passes'
environment (`get_color_pass_preset_axes()`, the view's light projections,
DDGI and lightmap) and the scene's forward material set: it writes the
`sdf_parameters` and `sdf_draw` records (`write_sdf_draw()`) to ring buffers
bound after the pass prologue and draws the box, 36 vertices, once per
function per view; a node transform with a zero
scale is skipped. Three differences from the fill passes are deliberate. It
binds the forward material set also when the fill passes draw through draw
lists, since its draws carry forward set slots. It reads the views from
`context.views` and the reverse depth, depth range and conventions from the
scene view, the values `get_color_view_parameters()` packs for draw-list
culling, which the SDF pass does not do. It takes the shader debug mode from
`context.shader_debug`, not `prepared.shader_debug`, which only the
draw-list path sets; the pass has no shader debug override, so the two
agree. The draw rasterizes the box's back faces, with depth clamp
where the device has it (`Device_info::use_depth_clamp`), so a box past the
far plane still draws. The fragment marches the ray in the node's local space
from the box entry point or the near plane, whichever is farther, so the near
plane cuts the shape, with the cut facing the camera; it discards a miss and
writes the hit depth through the view's clip transform and depth range, so the
shape and the scene meshes occlude each other. A multiview (headset) view does
not draw it. A lit program is keyed by (source hash, `Shader_key`): the
draw's material key (`make_sdf_raymarch_key()` over the materials) is
made when the mesh system applies the sources and made again in the
prepare phase when a material's change serial moved (a texture rebake and
`Material` assignment move only the serial), and the render phase adds the
view's environment axes, which hold no axis the material key forces off. A program's pipeline is one per render pass
format and front face flip, and no thread of the render phase creates one:
the renderer keeps, under its cache mutex, the formats its viewport pass
met and the (source hash, key) pairs its latest SDF frame drew, and
`compile_viewport()` prebuilds a node's new source for each key the
node's previous source was drawn with, in each of those formats, before it
inserts the entry. A draw looks its pipeline up
(`Base_render_pipeline::find_pipeline_for()`); on a miss it skips the draw,
adds the format to the list and, unless the key (source hash, shader key,
format, flip) is already pending, adds the key to the pending list and spawns a task on the
foreground executor that creates the pipeline and removes the key; a failed
pipeline is recorded and never requested again. A draw waits until the frame's
material set update has written the records of its slots
(`Material_slot::recorded_serial`, one read per slot); a draw is held
back only in a frame whose material set update ran before its sources were
applied, and draws from the next frame on. A failure shows as the node's
"Preview shader failed to compile" warning: at publish when a program the
run prebuilt for a key the node drew failed, and later when a program,
caster form or variant a draw requested fails (the task queues
`Sdf_raymarch_draw_failed_message` and the node with that source hash turns
from ready to failed until its next publish). A failure of a key the node no
longer draws does not count. A scene that holds only SDF functions
still resolves its lights (`Scene_render_settings::has_lit_content`). Adding
or retyping a light under `Light_shading::loops` compiles each drawn
function's lit program again (about 0.5 s per program in a Debug build on
an M4 Pro); the function is absent until it is built. A raymarched function casts shadows when
its bound node is visible and, for a Mesh node, has `shadow_cast` set.
`Shadow_render_node` snapshots the casters and their world box bounds in its
prepare phase (`Geometry_graph_mesh_system::collect_sdf_shadow_casters()`)
and hands them to `Shadow_renderer` as its extra casters
(`Sdf_shadow_casters`, `doc/erhe/shadows.md` "Extra shadow casters"). The
caster forms are cached and built like the lit programs, and a pass whose
form is still pending is drawn again. The SDF shadow serial moves when
published functions are applied or released and when a bound node's world
transform, visibility or `shadow_cast` changes (observers on the entry, no
per-frame comparison). `--only-shadows` compares the SDF sphere's shadow
with a mesh sphere's for a directional, a spot and a point light, checks
self shadowing close up where the sphere faces the light (n . l > 0.1), a moved node and the kept shadow passes. The id pass draws each
visible and active bound node's functions with the id form of its program
(`make_sdf_raymarch_id_key()`, built like the caster forms), so the pointer
and the headset's controller ray hover and select the bound node
(`doc/editor/rendering.md` "ID renderer"). The hover entry's position comes
from the id pass depth, its normal from the CPU form of the function the
source holds (`Sdf_raymarch_input::function`): the gradient of the marched
function, max(f, box distance), by the shader's central differences, of the
node's source nearest zero at the hit, through the inverse transpose of the
node's transform (`Geometry_graph_mesh_system::get_sdf_hit_normal()`, main
thread). On a device without worker
contexts the draw creates the pipeline in place. The pending count is the
`raymarch_variants` term of `get_async_status` and of
`App_context::get_async_in_flight_count()`; the editor drains the executor
at shutdown before the renderer goes. A `render_scene_image` view whose
render skipped a draw this way renders again once nothing is pending, so the
image holds the function; a draw skipped for a failed program or variant is
listed by source hash in the reply's `failed_sdf_draws`, and a source the
renderer refuses (no GLSL form, over capacity) is not drawn and shows as the
node's warning; the deferred request counts a variant being built
as progress, so a cold build longer than the MCP request timeout does not
expire it. Its LOD capture is requested again for each
frame it prepares while it waits, so the capture is the kept frame's. Each task logs the source hash, the flip and the
milliseconds. `Sdf_raymarch_renderer` is an `App_context` part shared by the
thumbnails and the viewport pass.
`scripts/sdf_function_verify.py --only-preview` compares the raymarched and
the meshed silhouettes of one function and checks that an undone parameter
edit gives the same image.

**Materials of the raymarched function.** `sdf_raymarch` has a function
input and eight single-link inputs `material 0` .. `material 7`; the id a
function returns (`sdf3d_color`) selects one. An unlinked pin takes the
material of `material 0`, and with that one unlinked, the default material
of the bound node's scene. On each revision change of the published sources
the mesh system makes the materials of each bound entry members of the
scene's forward `Material_set` (`Scene_root::get_material_set()`) under the
entry's own object key, keeps their slots in the entry and releases them
when the entry drops its sources; every `Sdf_raymarch_draw` carries the
slots and the material pointers. The SDF pass therefore binds the forward
set, also when the fill passes draw through draw lists. `material 0`'s BxDF
model shades every id; a linked material of another model gives a node
warning naming both materials and both models. `get_geometry_graph` reports
a sink's `material_names` (eight names, the default material included), a
material payload as `{"type": "material", "name": ...}` and, for an
`sdf_function` payload, `probe_ids` beside `probe_distances`.
`scripts/sdf_function_verify.py --only-materials` checks the pins, the
names, the warning, undo and save / load.

**Dropdowns inside the node canvas.** Enum parameters and item references
use the dropdowns of `graph_editor/graph_editor_widgets.hpp`
(`imgui_enum_combo`, `imgui_item_combo`; `doc/editor/graph_editor.md`
"Parameter widgets").

### Graph owners

A node asks the asset that holds its graph through `IGeometry_graph_owner`
(`geometry_graph_owner.hpp`): the item whose host the nodes share, and the
undo entry of a parameter change. `Graph_mesh` is one owner; under any other
`get_owning_graph_mesh()` is null, so previews, residency and publishing are
off. A `Geometry_graph_kind` states which node types a kind of graph offers,
and the factory refuses the others by name. The MCP node and link tools are
templates over the window and the tool name prefix
(`mcp_server_graphs.cpp`, `Geometry_graph_tools`).

### Link types

An output feeds an input of its own type; an int output also feeds a float
input and a `seed` input, and a bool output an int input as 0 or 1
(`are_geometry_pin_keys_compatible()`). The value converts where the input
reads it; an output keeps its type. A group pin converts on either side and
keeps its own type, and its identity is its name and type. Group Selected
gives an input the type of its outer source. Ungroup refuses when one link
would have to convert bool to float.

Six pin types are of level kit shapes (`doc/editor/level_kit_graph_shapes.md`).
Over a link of type `connector`, `handle`, `supply`, `property` or
`detail_count` no value flows: it makes its source a member of the shape, or
names the connector of a supply. `seed` is the pin of a `group_input` with a
seed rule ("Format" in "Groups: reference"). None of the six goes through a
group (`is_geometry_group_pin_type()`), so a `group_input` or `group_output`
has none of them as its type, and Group Selected refuses to cut such a link.

### Pin rows

A pin that has no meaning at the node's parameters is not shown, unless it has
a link: a node says so by `Graph_editor_node::uses_pin()`, as a Handle does for
the pin `only if` while it has no labels.

The row of a value an input can give holds the constant of the node, with the
pin beside it. With a link the row shows, read only and greyed, the value the
evaluation makes of the input (the index of a Switch clamped to its last linked
option, a count within its limits); the constant stays as it is and is back
when the link goes. The row is `graph_input_row()`, for a named int
`graph_input_combo_row()` (`graph_editor_widgets.hpp`). In Node Properties the
row of a registered property does the same: the node tells what its links give
by `get_linked_property_value()`, for a vector per component (the size of a Mesh
Box has a pin for each). The section `linked_inputs` of
`scripts/geometry_nodes_smoke_test.py` links each such input of each node type
and names the pins that have no constant.

## Node types

The palette and canvas create menu share the same categories. **Mesh
Primitives**, **Mesh Operations** and **Mesh Combine** work with polygon
meshes. **Grid SDF** contains the OpenVDB grid primitives and operations.
**SDF Conversion** contains the mesh, grid and function conversions.
**SDF Function** groups the function constructors by descriptor group in
the create menu. **Output** contains the mesh and raymarch outputs.

- **Sources**: `mesh_box`, `mesh_sphere`, `mesh_torus`, `mesh_cone`,
  `mesh_disc`, and the external-item source nodes (`geometry_source_nodes`)
  that capture geometry from a brush or a scene mesh.
- **Operations**: subdivide (Catmull-Clark / sqrt3, iteration count), conway
  (all 9 operators via an enum plus a per-operator ratio), `mesh_boolean` (CSG union /
  intersection / difference), transform and lattice deform
  (`doc/editor/lattice_deform_geometry_node.md`), and `bevel_edges`, `inset_faces`,
  `delete_faces`, `extrude_faces`, `set_material` and `set_crease` on the edges or faces
  of a selection ("Nodes that change a selection"), and `shell`, `mirror`, `bend`, `twist`, `taper` and `decimate`
  ("Modifiers").
- **Values**: `material` (no inputs, one `material` output on pin key
  `Geometry_pin_key::material`). Its parameter is a material of the owning
  scene's content library, picked and saved by name as the output node's
  material is; both nodes hold a `Material_reference_parameter`
  (`geometry_graph/material_reference_parameter.hpp`: the picker, the
  main-thread resolve and the JSON). The node resolves in
  `prepare_for_evaluation()` and the shadow clone copies that capture, so
  the evaluation worker never touches the asset manager.
- **Grid SDF and conversions** (`sdf_nodes`, compiled with
  `ERHE_VOXEL_LIBRARY=openvdb`, grid pins in orchid): `sdf_grid_sphere`,
  `sdf_grid_capsule`, `sdf_grid_from_mesh` (geometry -> sdf), `sdf_grid_to_mesh` (sdf -> geometry
  through `volumeToMesh` with an adaptivity parameter, then
  `process_for_graph`), `sdf_grid_boolean` (union / intersection / difference, with
  a multi-link b pin; a voxel-size mismatch passes input a through and warns),
  `sdf_grid_offset` (clamped to twice the background, because
  `LevelSetFilter::offset` steps at about half-voxel CFL rate and an unclamped
  offset looks like a hang), `sdf_grid_smooth` and `sdf_grid_from_function` (SDF function ->
  sdf through `Grid::from_function`, plus a `clipped` bool output) and
  `sdf_function_from_grid` (sdf -> SDF function: an `erhe::voxel::Grid_function`
  sharing the input grid; its node and its payload summary's
  `clamp_distance` report the narrow band, and an `sdf3d_smoothboolean`
  whose `k` exceeds the band of a direct input warns). A creator
  node owns a voxel-size parameter; an operation node inherits its input
  grid's resolution. The
  payload alternative is `shared_ptr<erhe::voxel::Grid>` on pin key
  `Geometry_pin_key::sdf`; the header is unconditional because `Grid` is
  pimpl-forward-declarable, and only the accumulate path is guarded.
  Multi-link accumulation on an sdf pin is a union into a new grid (a
  mismatched voxel size keeps the first value). **A grid on a pin is immutable
  by convention** - an operation node deep-copies before mutating - and grids
  are never serialized: they are always re-evaluated from parameters. Grids
  flow only through payloads, so the shadow-clone snapshot model needs no extra
  hooks and the OpenVDB operations are safe on the evaluation worker.
- **`sdf_grid_from_function`** samples its input function over a bounds box (center,
  size) with an "Auto box" toggle: auto uses `make_sdf_box_plan()` (the
  function bounds grown by the narrow band plus one voxel), which falls back
  to the explicit box for an unbounded function. A 2D profile input
  gives no output, and so does a box with an axis no longer than twice the
  narrow band (`from_function` shrinks the box by the band). A box of more than 512^3 voxels at the voxel size gives no
  output, since a function with an infinite Lipschitz bound is sampled at
  every voxel. The warnings ("Unbounded function, using the box", "Shape
  clipped by the box", the wrong dimension, the too-small box and the voxel
  cap) derive from the plan `evaluate()` makes from the input function and
  the parameters (copied to the live node by `take_evaluation_state()`, so
  no frame walks the function's bounds) and from the `clipped` output, and
  `get_geometry_graph` reports them as the node's `warnings` array.
- **SDF functions** (`sdf_function_node`, built in every configuration,
  palette category "SDF Function" with a raspberry pin color): one
  `Sdf_function_node` class serves every descriptor of the `erhe::sdf` table
  (`doc/erhe/sdf.md` "Descriptors" lists them and what each computes); the
  factory type name is the descriptor name (`sdf3d_sphere`, ...). The payload alternative is
  `shared_ptr<const erhe::sdf::Sdf_function>` on pin key
  `Geometry_pin_key::sdf_function`; `evaluate()` builds one tree node over the
  input trees, so a function is graph topology plus parameter values and is
  never serialized. The pins are the descriptor's function inputs (single or
  multi link as the descriptor states), then one value input pin per float
  or vec3 parameter, which overrides the parameter while connected. A loaded
  float or vec3 value (`read_parameters`, also `geometry_graph_set_parameter`)
  is clamped to the descriptor range like int and enum; a value from a
  connected pin is not clamped, so each descriptor's `make()` guards the
  values it needs (a zero scale, a negative radius). Multi-link
  accumulation on a function pin is a union: an `sdf3d_boolean` tree node with
  operation Union. A union of a 2D and a 3D function keeps the 3D operands,
  whatever the link order. A function input whose link sources mix 2D and 3D,
  or carry a dimension the descriptor does not accept (a 2D profile on a 3D
  input), gives no output; `evaluate()` reads the dimensions from the link
  sources, `take_evaluation_state()` copies the finding to the live node, and
  the node shows the warning and reports it from `get_warnings()`. A node
  whose input has a finite trusted band (a grid function below it) and whose
  own band is used up (`doc/erhe/sdf.md` "Trusted band": a rounding, smooth
  blend or fbm wider than the band, a morph between the ends) gives no
  output in the same way, with the warning "Parameters use up the narrow
  band of an input". Enum parameters use
  an `imgui_enum_combo` dropdown. `register_sdf_function_properties()`
  (called from `run_editor()`) registers every descriptor parameter as a
  property of a per-descriptor owner subtype.
- **`sdf2d_from_curve`** (`sdf_curve_profile_node`) binds a scene Curve by
  name (parameter `curve`) and captures its closed path in the curve's local
  xy as the `points` polyline (the draw points, or 64 equal arc-length
  samples), on the main thread at bind and on each `curve_changed` path
  change; an open, short, missing or deleted curve warns and gives no output,
  a curve off its local xy plane warns and gives the projection.
- **Parameterless operations share one class**: triangulate, normalize, reverse
  and repair are instances of `Geometry_unary_operation_node` (a label plus a
  function pointer) rather than four near-identical classes. A mesh that Geogram
  cannot take (`doc/erhe/geogram.md` "Input check"), for example with a NaN
  radius, gives repair and `mesh_boolean` no output and a warning
  (`get_evaluation_problem()`); the rest of the graph is evaluated.
- **A mesh with a point that is not finite is not drawn**: a node that puts it
  out has no preview and tells why below its content and in the `warnings` of
  its MCP summary (`get_mesh_problem()`). The Output node tells the same of the
  mesh it gets, publishes no mesh, and does not store the bake.
- **Combiners and values**: join, math, float / integer / vector / bool
  constants, passthrough, and `transform_from_node`
  (`doc/editor/geometry_graph_transform_from_node.md`).
- **Values from meshes**: `mesh_measure` and `mesh_clearance` ("Mesh measure
  and clearance" below).
- **Choices, draws and frames**: `compare` (two floats to a bool);
  `switch_float`, `switch_int`, `switch_vec3` and `switch_geometry` (the
  option at `index`, clamped to the last linked one; an unlinked option gives
  zero or no geometry; an option of `switch_part` takes several links, joined
  in link order); `random` (the draw of `Kit_random(seed, stream)` at
  `index`, as a float in [minimum, maximum) and as a whole number with both
  ends included; without a stream name it is that of `Kit_random(seed)`, which
  the generators of the C++ level kit shapes draw from in their order); `frame` (a mat4 from an origin and one of the level kit's
  frame makers, `level/kit_frame.hpp`).
- **Parts**: `box`, `prism`, `lathe`, `extrusion`, `loft`, `sweep`, `bored_plate`, `ring_wall`, `faces`, `weld`, `transform_part`, `repeat_part` and
  `switch_part` pass a `part`, a shared list of level kit block calls (`doc/editor/level_kit_shapes.md`
  "Part lists"). Links join in link order, and no mesh is made until
  `part_to_geometry`, or the `shape_output` of a group, runs the list on one
  `Kit_mesh_builder` (at most 10000 parts). A mirroring or flattening matrix gives no part and a warning. A
  part's preview shows the mesh of its list.
- **Repeated parts**: `repeat_part` steps one part by a frame; a for-each group
  ("For each index") makes the part of each index anew.
- **Extrusion**: `extrusion` moves the outline of a profile along the `axis` of
  its frame from `front` to `back`, or to a point. The outline's points are
  (z, y) for axis x, (x, z) for y and (x, y) for z, counter-clockwise seen from
  the front, which faces away from the back. A concave outline states its convex
  `pieces` by point numbers or formulas of them
  (`doc/editor/level_kit_graph_shapes.md` "The graph of a shape"); they must
  cover it once. The two ends may have slots of their own. A `region` in place of the outline needs no pieces.
- **Lofts, sweeps and bored plates**: `loft`, `sweep` and `bored_plate` ("Lofts,
  sweeps and bored plates" below) make a part of a list of points.
- **Ring wall**: `ring_wall` makes the wall around a room, with openings ("Ring wall" below).
- **Faces and weld**: `faces` makes a part of facets over a list of points, and
  `weld` makes one skin of several parts ("Faces" below).
- **Nature**: `trunk`, `limb`, `foliage_clump`, `foliage_tier`, `leaf`, `leaf_shell`,
  `stem`, `tube`, `leaf_arc`, `ribbon`, `frond`, `pointed_leaf`,
  `rock_piece`, `stone`, `wind_branch` and `leaf_coordinate` ("Trees, leaves, rocks and wind" below);
  `rock_shaft`, `rock_face`, `grid_solid`, `loft_lengths`, `loft_slope`, `hex_lattice` and `limit_rise`
  ("Rock faces, ground and lattices" below).
- **Beams**: a `box` from 0 to a length along x, in a `frame` of the form
  `beam`, is `add_beam()`.
- **Geometry as a part**: `geometry_part` and `kit_map`
  (`doc/editor/level_kit_graph_shapes.md` "The graph of a shape").
- **Profiles**: `profile` makes a list of 2D points from typed rows, which its
  scale and offset pins act on, after the points of `before`; `lathe` sweeps
  one around the frame's axis, along a circle or a `plan` profile, and the x of
  its `point scales` are the share of the radius of each point around, which the
  texture coordinates do not follow;
  `switch_profile` picks one. Rows are edited on the canvas or in the JSON.
  `formula_profile` gives rows of formulas ("Formula profile" below).
- **Point lists**: `formula_points` gives points in space by rows of formulas
  ("Formula points" below), on the `points` pins of `distribute`; `point_at` gives
  one of them as numbers ("Point at" below).
- **Regions**: outlines with holes in the xy plane, from `region_rectangle` and the other sources, with
  booleans, offsets, fillets and named edges ("Regions" below); `switch_region` picks one. `extrude_region` and the `region`
  pins of `extrusion`, `lathe` and `sweep` make parts of them, `region_to_sdf2d` a function ("Solids from regions" below).
- **Selections**: rules for the faces or edges that a node takes, from `select_tag` and the other terms, put together by `select_between`,
  `select_outline` and `select_combine` ("Selections" below); `switch_selection` picks one.
- **Normal style**: a geometry payload says whether its corner normals fit its
  surface (`Geometry_payload::normal_style`). `part_to_geometry` sets corner
  normals; transform, passthrough, realize and a join of like geometry keep
  the style, and every other operator falls back to point normals. Previews
  and `output` render by it, so a kit mesh joined with a `mesh_box` looks
  faceted.
- **Components**: `components` gives the x, y and z of a vector as floats.
- **Linked floats**: `integer` rounds a linked float, and `vector` takes one
  per component.
- **Transform** applies its `matrix` input after its own values.
  `transform_mesh()` carries every attribute of the mesh, custom ones too.
- **Join has a single multi-link input pin.** Multi-link accumulation in
  `Geometry_payload::operator+=()` merges geometries, so Join needs no A / B
  pins - a Blender-style multi-input socket.
- **Instances**: `Distribute_points_node` scatters points on a surface (facets
  are fan-triangulated, triangles picked with probability proportional to area,
  points sampled uniformly inside the triangle; deterministic per geometry,
  count and seed, and each point carries its facet normal - random sampling,
  not Poisson disk); `Instance_on_points_node` makes one instance transform per
  point, with a uniform scale parameter and optional +Y-to-normal alignment;
  `Realize_instances_node` flattens to real geometry with one
  `merge_with_transform()` per instance. The referenced geometries are never
  mutated, and multi-link accumulation concatenates point clouds and instance
  sets into newly allocated sets. `Repeat` (`repeat`) makes instance i under
  its `step` matrix applied i times, at most 100000.
- **Groups**: `Group_input_node`, `Group_output_node` and `Group_node`
  ("Groups" below).
- **Output**: `Geometry_output_node` pipes the result into the scene as
  ordinary content (selectable and movable with the Transform tool), with an
  editable scene node name and optional physics. A source with no facets is
  treated like a disconnected input (primitives cleared, rigid body
  removed) - feeding an empty geometry to `Primitive_builder` otherwise aborts
  on `ERHE_VERIFY(total_index_count > 0)`. With `require_closed` ("Mesh
  report" below) a source that is not closed publishes nothing.

### Regions

A `region` pin carries a `std::shared_ptr<const erhe::geometry::Region_2d>` (`doc/erhe/region_2d.md`): outlines with holes in the xy
plane, on a grid of 2^-20 m. The nodes are in the palette category "Regions", and a level kit shape can hold all of them but
`region_from_curve`, which reads the scene. Lengths are in meters, angles in degrees, and each number has an input pin.

| Node | Gives | Parameters |
|---|---|---|
| `region_rectangle` | a rectangle about 0 | `size_x`, `size_y`, `corner_radius` (up to half of the shorter side) |
| `region_circle`, `region_ellipse` | a circle, an ellipse about 0 | `radius`; `radius_x`, `radius_y` |
| `region_slot` | a rectangle with half circles as its ends, along x | `length` (both ends included), `width` |
| `region_polygon` | a regular polygon about 0, its first corner on the x axis | `sides` (3 to 1024), `circumradius`, `corner_radius` (up to the distance of a side) |
| `region_from_profile` | the inside of a closed `profile`, whose points are (x, y) in either direction | |
| `region_from_curve` | the inside of a closed scene Curve | `curve`, its name |
| `region_boolean` | `a` and `b` combined; `b` takes several links | `operation`: `union`, `difference`, `intersection`, `xor` |
| `region_offset` | each edge moved out by `delta`, in below 0 | `delta`, `join` (`miter`, `round`, `bevel`), `miter_limit` |
| `region_fillet` | round or cut corners | `radius`, `mode` (`fillet`, `chamfer`), `corners` (`all`, `convex`, `concave`), `least_turn` |
| `region_transform` | mirrored, then scaled, turned and moved | `mirror` (`none`, `x`, `y`), `scale_x`, `scale_y`, `rotation`, `x`, `y` |
| `region_simplify` | fewer points, the outline within `tolerance` of those it drops | `tolerance` |

- **Chord error**: a node that makes curved edges has `chord_error`, the largest distance of an edge from its curve. There is no count of segments.
- **Edge name**: a source gives all of its edges one `edge_name`, or none when it is empty. Later nodes keep the names (`doc/erhe/region_2d.md`
  "Edge names"). A profile has no names of its own, so an outline of several names is a boolean of several sources.
- **A formula outline** is a `formula_profile` into `region_from_profile`, for example the teeth of a gear, with up to 256 points. Where
  an outline crosses itself, all that it winds around is inside. Sines of a formula are the platform's, rounded to the grid.
- **A curve** is read in its own xy plane, as `sdf2d_from_curve` does (`Curve_outline_node` is the base of both), and the region
  follows each edit of its path, its undo too. Its spans are captured on the main thread and divided by the chord error on the worker.
- **Several links** into one region pin are united. When a union fails, the payload has no region and the reason (`Geometry_payload::region_status`),
  which no further link hides, and the node that reads the pin refuses its input with it.
- **Missing inputs**: a link whose source gives no region is refused, also beside links that give one. `region_boolean`
  with one input unlinked passes the other on.
- **Problems**: a wrong value, or a `Region_status` other than `ok`, gives no output and a warning (`get_evaluation_problem()`), which refuses a level
  kit shape that uses the output. A region without loops, as of a shrinking offset, is a value: the node says that it is empty.
  Corners that `region_fillet` leaves sharp, as their edges are too short, are a warning with their count, beside the region.
- **Preview**: the triangulated region as a flat mesh with a front and a back (`make_region_geometry()`), drawn as other meshes are.
- **MCP** gives `loop_count` (the holes too), `hole_count`, `point_count`, `area`, `bounds_min`, `bounds_max` and `edge_names`.

### Solids from regions

The blocks are in `doc/editor/level_kit_shapes.md` "Regions", so texture coordinates, slots, hard edges and the `frame` are as for other parts.
Each solid is closed, also where loops of the region touch in a point, and has a tunnel for each hole.

- `extrude_region` moves a region along the `axis` of its frame from `front` to `back`, each meters along it. The points are (z, y) for axis x,
  (x, z) for y and (x, y) for z; a region has no direction to state.
  - `taper` is how far the edges of the front are inside of those of the back, in meters, and below 0 those of the back inside of the front's. The
    region is the wider end, so a hole has its own size there and is wider at the other end. Both ends need the same edges: a taper
    at which an edge vanishes, holes join or a corner is too sharp is refused, with a taper that works if a smaller one does. It is a length, as
    the delta of `region_offset`, so the limit does not change with the depth; a draft angle `a` is `depth * tan(a)` in an `expression`.
  - `front_end` and `back_end` are `closed` or `open`.
  - `slot` is that of the sides, `hole_slot` that of the sides on the edges of holes (the reveal of a window, a bore), also where the hole
    touches its outer, `front_slot` and `back_slot` those of the
    ends; -1 is the `slot`.
  - `map` and `map_space` are as for `extrusion`: `around` for a standing solid, `along` for a lying one.
  - A fillet or a circle shades round and a corner is hard, by the hard edge angle of the shape or of `part_to_geometry`. An arc of few edges, by a
    large chord error, that turns more than that angle at each shows its edges.
- `extrusion` takes a `region` in place of the `outline`; it makes the convex pieces itself, and stated `pieces` are left out with a note on
  the node. To a point it takes one outline without holes.
- `lathe` takes a `region` in place of the `profile`, x the radius and y the height. Its ends are its own, so `bottom`, `top` and their heights
  do not count.
  - Off the axis each outline is a ring. A hole makes a closed hollow inside the ring that nothing shows. That is geometry for a mesh, a Boolean or a
    volume, not for a kit shape, whose checks refuse the hollow as a body that looks inward.
  - A region with an edge on the axis (x = 0) is a solid without a bore, such as a ball or a bowl.
  - A region that crosses the axis, touches it in a point alone or comes closer to it than the near miss distance is refused.
- `sweep` takes a `region` in place of the `section`, x along the sides and y along the ups, with holes and concave corners. Its
  points are meters, so `side scale` and `up scale` do not count; the lengths of `sides` and `ups` do. The sides may be on either side of the path.
- `region_to_sdf2d` gives the signed distance to the outline as a function of the plane, for `sdf3d_extrusion` and the other SDF nodes: a polygon
  (`sdf2d_from_curve`) for each loop, holes subtracted from their outer, and these united. As loops do not cross, the value is the true distance
  everywhere, also in holes and islands; the function states so (`is_exact()`) for one loop, since a boolean never does. A loop
  takes up to 64 points (`doc/erhe/sdf.md` "2D profiles"), which a rounded rectangle at the default chord error exceeds: a larger one or
  `region_simplify` gives fewer.
- An input with both a region and what it replaces is refused. Two points of a region closer than 0.00001 of its size are one for a mesh and
  refuse it; `region_simplify` drops one. A place of the region thinner than 0.0000005 of the distance to the origin, such as a wall of 0.4 mm 1000 m
  away, is nothing in `float`: an extrusion, also at its narrow end, and a sweep refuse it and name the place.
- **Repeatability**: without a taper, a lathe and a region made by an offset the mesh has the same bits on every platform.

### Facet tags

Meshes in a graph carry facet tags (`doc/erhe/geometry.md` "Facet tags", which
has the table of what each operation does with them). They come from:

| Source | Tags |
|---|---|
| `mesh_box` | `top` (+Y), `bottom`, `right` (+X), `left`, `front` (+Z), `back` |
| `extrude_region`, `extrusion` with a region | sides `side`, or `hole` for the loop of a hole; ends `cap` with `front` or `back`, and with axis `y` also `top` (the upper end) or `bottom` |
| `sweep` with a region | `side` or `hole`; ends `cap` with `start` or `end` |
| `lathe` with a region | `side` or `hole`; it has no ends |
| each of these solids | the edge name of the region on the facets that the edge makes |
| `tag_faces` | the name `tag` on every facet of its mesh, or on those of its `selection`, beside those it has |
| operations | `bevel`, `rim`, `seam`, `cap`, `side`, on a mesh that has tags |

Other parts and mesh sources have none. `tag_faces` gives a mesh a name before it
goes into a boolean, a join or an instance, and makes an untagged mesh one whose
cuts are tagged. It refuses a name that cannot be used.

The bits go through `join`, `instance`, `realize`, `part_to_geometry`,
`geometry_part` and `kit_map`; the builder of a part moves them without a change
to its mesh. A node whose mesh left out a name for want of room has a warning
with the name, and so have the nodes after it.

See them in the Facet tab of the Geometry Spreadsheet, or with
`get_geometry_graph` and `facet_tags: true`: each geometry output then has
`facet_tags`, a list of `name` and `facet_count`.

### Selections

A `selection` pin carries a rule, `std::shared_ptr<const erhe::geometry::Selection_rule>` (`doc/erhe/geometry.md` "Selection rules"), for
example "the faces with the tag top". It holds no faces: the node that reads it applies it to its own mesh, as faces or as edges. So
one selection serves several meshes, and follows a mesh that changes. The nodes are in the palette category "Selection", and a level kit shape
can hold all of them. Each number and vector has an input pin; angles are in degrees.

| Node | As faces | As edges | Parameters |
|---|---|---|---|
| `select_all` | all | all | |
| `select_tag` | those with the tag | the edges of these faces | `tag` |
| `select_normal` | those that look along the direction | the edges of these faces | `direction`, `tolerance` |
| `select_slope` | those at an angle of `least` to `most` from `up`: 0 a floor, 90 a wall, 180 a ceiling | the edges of these faces | `up`, `least`, `most` |
| `select_sharp` | those with such an edge | where the surface turns by more than `angle` | `angle`, `bend` (`both`, `convex`, `concave`) |
| `select_boundary` | those with such an edge | where the mesh is open | |
| `select_between` | those with such an edge | where a face of `a` meets one of `b` | |
| `select_outline` | those with such an edge | where the faces of `a` end | |
| `select_combine` | `a` and `b` combined, each as faces | `a` and `b` combined, each as edges | `operation`: `and`, `or`, `without`, `not` (of `a` alone) |

- **The edges of faces** are all edges these faces have, also where two of them meet. For a round face, such as the side of a
  cylinder, that includes the edges between its flat pieces: take `select_outline`, or `and` with `select_sharp`.
- **An edge inside a flat face**, as triangulation leaves it, is no edge for any selection, also where two tags meet there.
  A surface that turns by less than 0.1 degrees at each edge, such as a cylinder of 4000 sides, therefore has no edges between its pieces.
- **Faces and edges of one `and` can differ.** Each side is evaluated as what the node asks for: `tag front and normal +X` takes no
  face of a box, as no face is both, but as edges it takes the one where the two faces meet. So one wire into an inset and into a bevel can
  give nothing in the first and an edge in the second.
- **`not` and `without`** take edges away in the same way: `sharp without tag top` leaves the whole rim of the top out.
- **A misspelt tag** takes no face, and the node that reads the selection warns. Under `not`, or as `b` of `without`, it takes
  more and not less: `not tag tpo` is everything. The warning is the same.
- **Several links** into one pin give what any of them takes.
- **Refusals**: a wrong value, a number that is not finite or a missing link gives no selection and a reason, and the node that reads it is
  refused with it, so that a mistake never stands for "all faces".
- **The slack** of 0.1 degrees that every angle has (`doc/erhe/geometry.md` "Selection rules") is part of the program and not stored in files.

Four selections:

| To | Selection |
|---|---|
| bevel the top rim | `select_tag` `top`. In a solid of a region that takes the rims of its holes too; the outer rim alone is `select_between` with the tags `top` and `side` |
| inset the four sides | `select_slope` at its defaults, 80 to 100; in a solid of a region also the tag `side` |
| delete the top | `select_tag` `top` |
| bevel the upright outer edges | `select_between` with the tag `side` as both `a` and `b`, `and` `select_sharp`, which leaves the edges of rounded corners out. The sides of holes have the tag `hole`. Without tags: `select_slope` in place of the tag |

To see what a selection takes, link it to `tag_faces`: the node shows the count of its faces, and the tag is in the
Geometry Spreadsheet. `get_geometry_graph` gives a selection as `rule`, its text, for example `tag top and not sharp 30`.

#### A node with a selection input

`Selection_consumer_node` is the base of a node that changes the faces or edges that a selection takes of its mesh, and `Tag_faces_node` the
example. A derived class has:

- a constructor that gives the base its label and `Selection_form::facets` or `edges`, whichever its operation takes. The base makes the pins
  `geometry` (0) and `selection` (1, several links) and the output; the input pins of its own parameters follow from `c_first_own_input`;
- its parameters, as every node, and `parameters_imgui()` for their rows;
- `make(source, taken)`, which gives the new mesh, processed for the graph. `taken.facets` or `taken.edges` is never empty;
  edges are pairs of vertices for a set such as that of `bevel_edges()`. It returns a refusal when there is no mesh, warnings beside one, `notes`
  for what it tells of the result with nothing to mend (shown below the count, and `notes` of the node in `get_geometry_graph`), and the
  `normal_style` only if the corner normals fit the new surface. No mesh and no refusal means that the input mesh goes on, with the warnings.
  A mesh that Geogram cannot take (`Geogram_input_error`) the base refuses;
- `check_values()`, if a value of its own can be wrong: its reason refuses the node, also with a selection that takes nothing;
- `get_unlinked_selection()`, if an input without links is to be refused, or to take nothing, and not to mean all;
- `get_empty_selection()`, if `make()` is to run for a selection that takes nothing (`shell`);
- `get_taken_faces()`, for a node of faces whose result does not begin with the facets of the source in their order: the highlight needs to know.
  A node whose result has them at other indices in some results alone (`extrude_faces` and `inset_faces` after a weld at their limit, `extrude_faces` after a cut) names them in
  `Made::taken_facets`, which the base keeps for the highlight.

The base does the rest: it refuses an input whose source gives no selection, warns of each tag that no face has and of a selection that takes
nothing, gives the payload of its input on in that case, the same mesh object, and shows `= 4 of 24 faces`.

#### Highlight of the preview

The preview of a node with a linked selection shows what the selection takes, in the color of selected mesh components (the default of the editor
setting, `Mesh_component_style`). `Selection_consumer_node::make_preview_highlight()` decides it for all of them, `tag_faces` too:

| Node | Highlight |
|---|---|
| takes faces and keeps them (`tag_faces`, `inset_faces`, `extrude_faces`, `set_material`) | these faces of the result, where they are now: at their index in the input, or where the node says (`Made::taken_facets`) |
| takes faces away (`delete_faces`, `shell`) | the outline they had, as bars along its edges |
| takes edges (`bevel_edges`, `set_crease`) | bars along the edges of the input mesh |

- The mesh shown stays the result. The input mesh in its place would show the selection as well and hide what the node does. The bars of a
  bevelled convex edge lie outside of the new faces and are seen; those of a concave edge are inside of them.
- Without a link the selection is everything, and nothing is highlighted; likewise when it takes nothing or the node is refused.
- The evaluation worker builds the highlight with the preview (`geometry_graph/preview_highlight.hpp`): vertex colors on a copy of the render
  geometry, which is then a preview of this node alone, or the bars as a second primitive, which `Brush_preview::render_node_preview()` draws. The
  bars are as thick as the size of the mesh asks, and the picture keeps its center. Nothing is done for it per frame.
- `get_geometry_graph_memory` has the count of the taken elements as `highlighted_count` of each entry of `previews`.

The taken elements are those of `get_preview_elements()`, indices into the mesh of the input `geometry`, which a
shown graph keeps. They belong to the preview. A run that builds no previews drops them at once, a release drops them with the preview, and
when the previews of a graph that gets shown are built without an evaluation, `make_preview_payload()` takes them anew. So a hidden graph and the
instance of a kit shape hold none.

### Nodes that change a selection

Six nodes of the category "Mesh Operations" change what a selection takes (`geometry_graph/nodes/selection_consumer_nodes.hpp`); the
operations are those of the mesh tools (`doc/editor/mesh_modeling.md`, `doc/erhe/geometry.md` "Extruding facets"), and a level kit shape can hold the nodes. The numbers have input pins.

| Node | Selection | Parameters |
|---|---|---|
| `bevel_edges` | edges; no link: all but the flat ones | `width` (0.1, over 0), `segments` (1, 1 to 32), `profile` (0.5, 0 to 1), `width_type` (`offset`: the width is how far each new edge is from the bevelled one; `width`: it is the width of the bevel face), `loop_slide` (false), `corner` (`sharp`, `round`), `spread` (1, 0 to 10) |
| `inset_faces` | faces; no link: all | `thickness` (0.1, 0 or more), `depth` (0, negative sinks the faces), `mode` (`region`: one rim around the faces together; `individual`: a rim in each face), `even_offset` (true), `relative_offset` (false), `boundary` (true), `edge_rail` (true), `outset` (false); the last three are of `region` alone. `thickness` and `depth` are not both 0 |
| `delete_faces` | faces; a link is needed, as all faces would be the whole mesh | none |
| `extrude_faces` | faces; no link: all | `distance` (0.1, not 0; above 0 out of the solid, below 0 into it), `mode` (`region`: along the normals, the faces joined; `individual`: each flat face along its own normal; `vector`: along `direction`, the faces joined), `direction` (0, 1, 0, of any length), `cut` (false; true: faces that move into the solid take what they pass through out of it) |
| `set_material` | faces; no link: all | `slot` (0, 0 to 15) |
| `set_crease` | edges; no link: all but the flat ones | `sharpness` (1, 0 to 100; 0 takes the crease away) |

- **Bevel**: the new faces have the tag `bevel`. Every face of the input stays in its plane (`Bevel_between::planar`).
  - The new faces of Bevel, Inset, Extrude, Shell and Mirror have their tag also where the input has no tags (`doc/erhe/geometry.md`
    "Facet tags"); the seam of a Boolean needs a tag in one of its inputs.
  - An edge inside a flat face, as triangulation leaves it, changes nothing: the bevel is that of the solid with whole faces
    (`doc/erhe/geometry.md` "Flat faces").
  - A face that gains a corner that is straight or points inward (the two ends of a bevelled edge that points in, a weld at the
    limit) stays one face: the mesh is that of the bevel, and the mesh tools and the next selection see whole faces. `geometry_part`
    divides such a face into convex ones for a level kit shape (`doc/editor/level_kit_graph_shapes.md` "The graph of a shape"), so no
    Triangulate node goes between.
  - The width stops where an edge or a face is used up (`Bevel_overlap::clamp`, `doc/erhe/geometry.md` "Bevel limit"), with a warning:
    `The width 0.1 is limited to 0.05, where an edge 0.1414 long is used up`, or `where face 12 of the input has no room left`, its index
    in the spreadsheet of the input mesh. A width up to the number named has room. Where joining what met at the limit leaves no
    sound mesh, as a solid used up as a whole, the bevel stops at 0.999 of the limit and the warning ends with `: the faces stop just
    short of it`, as for `extrude_faces`. `inset_faces` limits its thickness in the same words.
  - To bevel the upright edges and the top rim of a solid: both in one node, or the uprights first and then `select_tag` `top`. The bevelled
    uprights leave a short edge at each corner of the top, 1.41 widths at a right angle, which the tag takes too. `select_between` `top` and
    `side` leaves these short edges out, so the bevels from both sides run into them, and the width is limited to what they have room for: half
    of the first width at a right angle, 0.43 of it at the corners of a hexagon.
  - An edge at the boundary of the mesh, of more than two faces, between two faces that are turned opposite ways, or at a vertex whose faces make no single fan
    stays as it is. The node warns with the count of each kind, and gives the input mesh on when it bevels nothing.
  - `corner` `round` joins two bevelled edges that share a corner of a face without a crease, and three in a part of a sphere
    (`doc/erhe/geometry.md` "Round corners"). `spread` is the width of the join in widths of the bevel; it takes room along the edges, so the
    limit of the width is smaller than with `sharp`.
  - `loop_slide` matters where one edge that is not bevelled lies between two bevelled ones and the sides slope differently
    (`doc/erhe/geometry.md` "Bevel corners"). Off, each bevel has the width asked and is flat, and a triangle closes the corner. On, the corner is
    one vertex where neither bevel reaches more than twice as far along that edge as the other, with fewer faces along a curved rim that is cut
    at an angle, but the bevel faces twist and their width is off by up to a half.
- **Inset** puts a rim of the `thickness` inside the outline of the faces taken, and `depth` moves what is inside the rim along its normals
  (`doc/erhe/geometry.md` "Inset"). The new faces have the tag `rim` beside those of the face they lie in. The corner normals of the input are
  kept where `depth` is 0.
  - **Faces.** A flat face is one face however it is divided into triangles or quads, as for the bevel: the rim follows its outline, and
    no rim runs inside it. The mode `region` puts one rim around the faces taken together; `individual` one around each flat face, so two
    faces that meet at an edge each get their own. A region without an outline, such as every face of a closed mesh, gives the input mesh
    on with a warning.
  - **The limit.** A thickness that the faces have no room for is limited to the most there is room for: the node warns with that number
    and with the edge that is used up there, or the face of the input without room, and the mesh is that of the limit, with no face
    folded or without area. A face 2 by 1 has room for 0.5. The room ends where an edge of the outline is used up, so a short edge limits
    it: a top whose upright edges were bevelled by 0.05 has room for 0.085. A face divided into thin pieces has the room of its pieces.
    For a panel with bevelled or rounded corners inset first and bevel then: the sides of a box inset, then their rims or the uprights
    bevelled. A closed input whose result is not closed gives no mesh and the reason. `depth` has no limit: `mesh_report` after the node
    shows a depth that goes through the solid.
  - **`outset`** puts the rim around the faces taken, into their neighbours, whose room limits the thickness. With a `depth` the faces
    taken move and the rim slopes: the top of a box with `outset` and a depth is a box higher by the depth, with a sloped shoulder.
    A depth that sinks the faces past the inner edge of the rim turns the rim over (the top of a box with `outset`, thickness 0.05 and
    depth -0.2): the node warns with the count of such rim faces and the thickness above which none is turned, and changes neither
    amount.
  - **Folds.** Where the faces taken go around a sharp edge of the mesh, as the top and one side of a prism, the outline crosses that
    edge. With `edge_rail` the corner of the rim slides along the edge, and every face stays flat. Without it the corner moves between the
    two faces, and they bend, unless the outline meets the edge at a right angle in both faces, as on a box: there the corner moves along
    the edge either way. The node warns with the count of the vertices where faces bend or the rim is narrower than the thickness,
    and names `edge_rail` when it is off and would keep them flat. An edge that runs along the outline is no rail: the rim would have no
    width there. Edge rail has nothing to slide along where two or more sharp edges
    run into the vertex between the outline (three sides at the apex of a pyramid) or where the outline turns back over the fold (the
    top of an L with the one side at its inner corner): take the faces of one plane there, or the mode `individual`.
  - **`edge_rail` in files.** A new node has it on. A graph file holds the value of each node, so a stored graph keeps what it had; a
    file written by hand without the key gets the value of a new node.
  - `even_offset` gives the rim the thickness along every edge at corners of any angle; off, every corner moves by the thickness and the
    rim is narrower at sharp corners. `relative_offset` multiplies the thickness by the mean length of the outline edges at each corner.
- **Delete** takes the faces and the vertices no face is left to use, and leaves the mesh open. Every face gives an empty mesh and a warning.
- **Extrude** moves the faces taken by the `distance`, and side faces with the tag `side` join them to what stays (`doc/erhe/geometry.md`
  "Extruding facets"). A closed mesh stays closed and an open one open: at the boundary of the mesh the side faces hang on that
  boundary. All faces of a closed mesh have no side faces: it grows, or with `vector` moves. The faces keep their tags, their corner
  normals and the size of their texture, which goes on down the side faces; the side faces are flat.
  - **Faces and modes.** A flat face is one face however it is divided into triangles or quads, as for bevel and inset. `region` moves
    the faces joined: each keeps the distance from where it was, also around an edge of any angle, and the side faces stand at the
    outline of all of them. `individual` moves each flat face by itself along its normal, with side faces at the outline of each, and
    none inside a face. `vector` moves all by the distance along `direction`, joined as in `region`; a face that lies along the direction
    would slide in its own plane, so it stays, with a warning that counts such faces, and with every face among them the node is refused.
  - **The limit.** The distance stops at the most there is room for, with a warning that names it and its cause; a distance up to the
    number named has room. Faces that move together use each other up: the two sides of the inner corner of an L fill it, and the mesh
    is that of the limit, with the vertices that met welded (`The distance 1.5 is limited to 1, where an edge 1 long is used up`, or
    `where face 12 of the input has no room left`, its index in the spreadsheet of the input mesh). Where joining what met leaves no
    sound mesh, the faces stop at 0.999 of the limit and the warning ends with `: the faces stop just short of it`: every face of a box
    sunk by half its size leaves a box of a thousandth of it, a groove whose sides move together stays a thousandth open. A face that moves into the solid
    stops just short of what it reaches, at 0.999 of the way: the far side, another face taken that comes towards it, a side face of
    another pit (`The distance -2 is limited to -0.999, where face 3 of the input is reached: the faces stop just short of it. Turn
    cut on for a hole through the solid`). So a panel sunk too deep leaves a thin sound floor; for a hole turn `cut` on. Outward
    nothing is looked for: parts that meet outside the solid overlap, and `mesh_boolean` unites them. A closed input whose result is
    not closed is refused. A weld renumbers facets and corners: `extrude_faces()` names the facet and the corner of the input that each
    of the result comes from (`Extrude_faces_result::facet_sources`, `corner_sources`), and `Extrude_faces_node::make()` gives the
    faces the normals they showed and the highlight the faces where they are now.
  - **Side faces on their neighbours.** A side face starts at the outline of the faces taken, so it can lie flat on the face beside it
    or go through it, at any distance: the whole top of a box sunk (the side faces lie on the sides of the box: the volume is right,
    and the sides keep their full height under them), a face sunk under a neighbour that leans over it, two faces of a fold sunk in
    `individual`. A side face that goes through another face at one of its ends counts too (a face beside a sharp upright, whose
    corner leaves the solid through the other face of the upright). No distance is right for these, so the limit tells nothing there.
    The node warns with their count: `4 side faces lie on the faces beside them or go through them. Inset the faces
    first`. An inset before the extrusion puts the outline inside the face, where the side faces have room: `inset_faces`, then
    `extrude_faces` with the faces taken but for the tag `rim` (`select_combine` `without`). For a lower box turn `cut` on: without it
    the node does not shorten the faces beside the ones taken. In `individual` the warning names the mode `region` where that leaves
    fewer of them.
  - **`cut`.** On, the faces that move into the solid take what they pass through out of it (`Extrude_inward::cut`,
    `doc/erhe/geometry.md` "Extrude cut"): a panel sunk past the far side is a hole through, a pocket that meets a tunnel or an older
    pit opens into it, and the whole top of a box sunk is a lower box, with shorter sides and no side face. Faces that move out keep
    their side faces, and a pocket that reaches nothing is the mesh without `cut`. It takes about ten times as long as the side faces.
    - A piece of a face keeps the tags, the material slot, the texture and the normals of its face, the floor of a pit those of the
      face taken, and a side face has the tag `side` and the slot of the face it stands at. So the nodes that follow take the pieces
      by tag: `select_between` of `top` and `side` is the mouth of a pocket in the top, which `bevel_edges` eases.
    - The highlight and the next selection see the floors that are left: none for a hole through, the half outside for a pocket half
      in an older pit (`Made::taken_facets`).
    - The reach is no limit and no warning. The node tells it as a text below its count, and `get_geometry_graph` as `notes` of the
      node: `Opens through face 3 of the input at 2` when the distance is past it, `... from 2 on` when it is short of it. The room
      of faces that move together stays a limit, with its warning; side faces on their neighbours are not warned of, since the cut
      shortens the neighbour or opens the pit to that side.
    - The shown normals: `make()` gives the source its shown normals as corner normals before the cut, which blends them at the
      corners it makes (`doc/erhe/geometry.md` "Extrude cut", "Attributes"), and brings the blend to length 1. A round side stays
      round up to the cut and a flat face flat.
    - Where no cut can be made the mesh is that of the side faces, with the reason as the first warning and the warnings of the side
      faces after it; `near face 12 of the input` names the place where the cause has one (`describe_cut_fallback()`):

      | Cause (`Extrude_cut_state`) | Warning, before `: the faces are extruded with side faces` and what helps |
      |---|---|
      | `open_source` | `Cut needs a closed mesh, and this one has an open edge or an edge of more than two faces` |
      | `inside_out_source` | `Cut finds no solid behind the faces`: they face into the mesh, or the mesh is inside out |
      | `crossing_source` | `Cut needs a solid whose faces do not go through each other or lie on each other, and these do`: unite the parts with `mesh_boolean` first |
      | `crossing_sweep` | `The way of the faces into the solid goes through itself`: the faces fold, or their side faces twist |
      | `too_many_volumes` | `Cut takes up to 31 pits that overlap each other, and these are more` |
      | `nothing_left` | `Cut would take the whole solid`: take a shorter distance |
      | `unsound` | `Cut left faces that lie on each other`: a distance a little shorter or longer can help |
  - **Folds.** Where the outline of a region crosses a fold whose other face does not stand square to it, the two side faces at each
    end are not flat, without a warning. A vertex between two faces at less than 0.12 degrees stops at 1000 distances, short of the
    planes of its faces, and a vertex at which the normals of the faces taken cancel each other stays; the node warns with the count of each.
- **Material**: a face has a material slot of a level kit shape, the facet attribute `kit_slot`. `geometry_part` with `slots` `of_facets` takes it; its
  default `of_part` gives all faces the slot of that node. The faces not taken keep the slot they have, or have 0. The Output node publishes the
  mesh with its one material and does not read the slots, so a scene mesh of a graph has one material for each Output node.
  `extrude_faces`, `tag_faces`, `set_crease`, `shell`, `mirror`, `transform`, `join`, `kit_map` and `realize` keep the slots, and the operations that build a new
  mesh, such as bevel, inset, subdivide and boolean, drop them. The tags stay through these: set the materials last, by tag.
- **Crease**: how many steps of a Catmull-Clark `subdivide` keep the edge sharp, a fraction blends (`doc/erhe/subdivision_crease_edges.md`). Edges not
  taken keep their sharpness. Sqrt3 does not read it, and at the boundary of a mesh it changes nothing.

### Modifiers

`shell`, `mirror`, `bend`, `twist`, `taper` and `decimate` of the category "Mesh Operations"
(`geometry_graph/nodes/modifier_nodes.hpp`) change a whole mesh (`doc/erhe/geometry.md` "Shell", "Mirror", "Bend, twist and
taper", "Decimate"); they keep the material slots. A level kit shape can hold all but `decimate`, whose mesh is not the
same bits on every platform.

| Node | Inputs | Parameters |
|---|---|---|
| `shell` | geometry, selection of the faces to open (no link: none), `thickness` | `thickness` (0.1, over 0), `side` (`inward`, `outward`, `both`), `miter_limit` (4, 1 to 100) |
| `mirror` | geometry, `point`, `normal` | `point` (0, 0, 0), `normal` (1, 0, 0, of any length), `keep_original` (true), `weld_distance` (0.0001, 0 or more) |
| `bend` | geometry, `center`, `angle` | `axis` (`y`), `toward` (`x`, not the axis), `angle` (90, degrees), and the range parameters |
| `twist` | geometry, `center`, `angle` | `axis` (`y`), `angle` (90), and the range parameters |
| `taper` | geometry, `center`, `scale_a`, `scale_b` | `axis` (`y`), `scale_a`, `scale_b` (0.5, over 0; of the two other axes in the order x, y, z), and the range parameters |
| `decimate` | geometry, `ratio`, `error` | `target` (`ratio` or `error`), `ratio` (0.5, over 0 to 1), `error` (0.01, 0 or more), `lock_borders` (false) |

The range parameters of `bend`, `twist` and `taper` are `center` (0, 0, 0), `limits_from_bounds` (true), `low` (0) and
`high` (1, over `low`, used when the limits are not from the bounds) and `cuts` (8, 0 to 512).

- **Shell** is a node with a selection input. A selection that takes no face opens nothing, with the warnings of such a
  selection, and the node still gives the thickness. The result shows the normals the input shows. It warns when the
  thickness is more than the mesh has in places, when the miter limit holds vertices short, and when every face is open.
  The preview highlights the outline of the opened faces.
- **Bend, twist and taper** give the input object back at an angle of 0 or scales of 1. The result shows the normals the
  input shows, turned with the surface. A bend past the center of its arc warns.
- **Decimate** gives the input object back at a ratio of 1. The result has corner normals, smooth and hard edge by edge
  where the input shows them so (`doc/erhe/geometry.md` "Decimate"): a box with rounded corners keeps flat faces and
  round corners. A closed mesh stays closed with the same holes and parts; when that or a seam does not allow the ratio,
  the node gives the smallest result it finds and warns with the triangle count asked for and the count kept.
  "Decimate" of the Operations window and the MCP tool `decimate` run the same function with a ratio
  (`decimate_shown_mesh()`, `geometry_graph/decimate_mesh.hpp`) on each primitive of the selected meshes, as one undo
  entry: the result is the node's, and shows corner normals. A ratio of 1 is refused; the warning goes to the log and the
  status line (`Decimate: mesh 'ball': The ratio asks for 19 triangles; the mesh keeps 72`). The button has a slider for
  the ratio; the MCP tool takes `ratio` and refuses `bins` and `regenerate_attributes`; both start at 0.5, and a hotbar
  slot that holds no ratio runs with 0.5.
  `py -3 scripts/mesh_modeling_verify.py --only decimate` compares the two.
- **Shell and the box**: the sides of `mesh_box` are `top`, `bottom`, `left`, `right`, `front` and `back` (there is no `side`
  tag). After a shell the outer side walls of a box are `select_combine` `without` of `or` of `left`, `right`, `front`,
  `back` and the tag `inner`.
- **Mirror** keeps the normal style of its input. It warns when the mesh is on both sides of the plane, when edges have more
  than two faces, and when every face lay in the plane.

### Mesh report

`get_geometry_graph` with `mesh_report: true` gives every geometry output of
every node a `mesh_report`, the values of `erhe::geometry::Mesh_report`
(`doc/erhe/geometry.md` "Mesh report"); `genus` and `volume` are absent for a
mesh that is not closed, the bounds for one without facets. A report is made
when first asked for and kept per payload geometry (`Mesh_reports`,
`geometry_graph/mesh_reports.hpp`, a weak map behind a mutex as the worker and
the main thread both ask), so nodes that pass a geometry on share it. The map is
that of the window, like that of the preview primitives; a graph the window does
not run (a kit shape, a test) has its own.

The Output node and `shape_output` have the option `require_closed` (default
off). A mesh that is open, non-manifold or inconsistently oriented then gets a
warning with the counts, for example `not closed: 4 boundary edges, 0
non-manifold edges`, and nothing is published:

- Output: the source (the wired input or the display node) is checked, and on a
  refusal the scene mesh, its collision shape and the ghost are empty. The
  ghost itself is a viewing aid and is not checked. A refused bake is not
  stored.
- `shape_output`: the mesh of all its parts is made and checked on the worker,
  once per part list, and the shape is refused as for its other errors: the
  kit, an instance's mesh output and the preview have no mesh. Parts share the
  vertices of their own block and are separate components, so overlapping
  closed parts are closed.

### Mesh measure and clearance

Both nodes have no parameters and are in the "Values" category; a kit shape can
hold them.

`mesh_measure` reads the mesh report of its geometry: `volume` (signed, negative
for faces that look inward), `area`, `size x`, `size y`, `size z` (of the
bounds) and `closed` (a bool). A mesh that is not closed has volume 0 and a
warning; without an input or faces every output is zero and `closed` false.

`mesh_clearance` gives the least `distance` between the surfaces of `a` and `b`
and whether they `overlap` (`doc/erhe/geometry.md` "Mesh clearance": touching
is overlap, and so is a mesh inside a closed one). With an input missing or
without faces it gives 0 and false and warns. A mesh Geogram cannot take
(`doc/erhe/geogram.md` "Input check") is an evaluation problem.

### Expression

The `expression` node gives one formula over its float inputs `a` - `h`, in
the language of property expressions (`doc/erhe/property.md`, the `Formula`
class). It shows the inputs the formula reads, those with a link and one more.

- `e` is the input, not Euler's number, which is `exp(1)`.
- A formula is one formula of ASCII text, at most 1000 characters. A file,
  script or property write with another text is refused; one typed on the
  canvas stays in the field with its message, and the node keeps its last good
  formula.
- A result that is not finite, or such an input that the formula reads, gives
  no output and a warning (`get_evaluation_problem()`). It refuses a level kit
  shape at those values, also in a branch no switch selects.
- sin, tan, exp, ln and pow are the platform's, so their last bit can differ
  between platforms.

### Formulas

The `formulas` node is a list of named formulas over named inputs, with an
output pin for each row:

```json
{ "inputs": [ { "name": "width", "value": 1.0 }, { "name": "posts", "type": "int", "value": 4 } ],
  "rows": [ "half = width / 2", "int count = 2.6 * half", "bool wide = gt(width, 3)", "vec3 at = half; 0; count", "reach = at.x + posts" ] }
```

- A row is `name = formula`, with `int`, `bool` or `vec3` before the name for
  another type than float. The language is that of `expression`. A bool is true
  when the value is not 0, and a vec3 has three formulas.
- An int row is rounded to the nearest whole number, where a C++
  `static_cast<int>` cuts: `floor(x)` does so for a positive value and `ceil(x)`
  for a negative one.
- An input is a float, an `int` or a `bool`, by its `type` in the file and by the
  word before its name on the canvas. An int is read whole at any size, a bool
  as 0 or 1.
- A row reads the inputs and the rows above it, as the value their pins give:
  a float in single precision, a bool as 0 or 1, and a vec3 `p` by its components
  `p.x`, `p.y` and `p.z`. The formulas compute in double precision; `single(x)`
  rounds to a float. One bit decides a count at a whole number of steps, so a
  formula that must give the count of C++ float code writes the quotient as
  `single(length / step)`. `single_sin(x)`, `single_cos(x)` and `single_tan(x)` are the
  functions of a float, whose last bit differs from the rounded double ones for a few values.
- `draw(seed, k)` is the draw `k` of a seed, counted from 0: a number from 0 to below
  1, the one a `random` node without a stream name gives at the index `k`, to the bit. It
  takes the same time at any `k`. So the rows of `formula_profile`, `formula_points` and
  `faces` take draws by index, carry a value from one to the next or keep the highest;
  `lerp(low, high, draw(seed, k))` is a draw from a range. A seed that is no whole number,
  or a `k` that is none or below 0, gives no output and a warning, also where `select` does
  not take the draw. A graph with such a formula is a random one, as with a `random` node.
- `draw_int(seed, k, count)` is the draw `k` as a whole number from 0 to `count` - 1: the
  remainder of its 32 bits, as `Kit_random::next_u32() % count` in C++. `draw()` cannot give
  it, as it keeps 24 of the bits.
- `stream_draw('name', seed, k)` and `stream_draw_int('name', seed, k, count)` are the draws of
  the stream of the seed with that name, those of `Kit_random(seed, name)` and of a `random`
  node with that stream. The name is a text in single quotes, without `=`, `;` and `:`.
- A name is a letter and then letters, digits and `_`, at most 64 characters,
  not a type, not used twice, without two `_` side by side, and no function or
  constant of the language (`pi`, `e`, `min`, `step`). A node has at most 32
  inputs and 32 rows.
- Links follow the names when rows or inputs move. A new name in the place of
  one that went is a rename and keeps the link. A linked row or input that goes
  or changes its type is refused: disconnect it first. A rename typed on the
  canvas also renames it in the rows that read it, in the same undo entry.
- A right click on a row or an input's name moves or removes it.
- A refused text stays in its field with the reason, and the node keeps its last
  good state. A file, script or property write with one is refused as a whole.
- A row whose value is not finite, or an input that is not and is read, gives no
  output from that row on, and a warning (`get_evaluation_problem()`), which
  refuses a level kit shape as with `expression`.

### Formula profile

The `formula_profile` node runs its rows `count` times and adds a point for each
row after the points of `before`. A row is `x; y` or `x; y; slot`, over the index
`i` from 0, the count `n` and named inputs, which are those of `formulas`: their
types, names, and the links that follow a move or a rename. It has at most 30.

- The slot is that of the lathe band that ends at the point (at a loop's first
  point, the band that closes it); -1, as a row without a slot, is the slot of
  the part. An outline of an extrusion does not use it.
- `if condition: x; y` is there only at the indices where the condition is not
  0, so one node makes a list with gaps: staves beside the hoops of a barrel, a
  flange a pipe may lack.
- `name = formula` is a value for the rows of points, by the rules of a row of
  `formulas`. All of them run, in their order, before the points of an index.
- A row that reads its own name, or one below it, reads the value of the index
  before, 0 at the first. This carries a sum from index to index:
  `length = length + more`, with `last = x` below the row `more = x - last`.
- A profile has at most 256 points. More, a point that is not finite or a slot
  that is none gives no output and a warning, as for `expression`.

### Formula points

The `formula_points` node is a `formula_profile` whose points are `x; y; z` in
space. It has at most 28 named inputs and gives a list on a `points` pin, after
the points of `before`, at most 4096.

- Each row of a point runs `around` times at an index, for `j` from 0 in the
  count `m`: with `around` above 1 a row is a ring of points. The list has the
  rows of one index after each other, and the indices after each other, which is
  the order of the rings of a `loft`.
- `over` takes a profile in place of `count`: the rows run once for each of its
  points, `p.x` and `p.y`. One profile so gives a tube its radii and places, and
  the texture its lengths.
- A named row that depends on `j` runs for every point of a ring, and only for
  the rows that read it. It keeps no value for the next index. All rows without
  `j` run before it, so it reads their values of this index, also of one that is
  below it; the rule of the index before is for rows without `j` alone.
- The payload is the `Point_cloud` of `distribute`, without normals, so
  `instance` takes the list too. A list is not written once it is on a pin.

### Point at

The `point_at` node gives the `x`, `y` and `z` of one point of a list as numbers.
`index` counts from 0, and below 0 from the end: -1, its default, is the last.

- It reads what a list has carried to its last index: a sum, or the least or
  greatest value over the rows. The list gives that as its one point, up to three
  numbers: `if eq(i, n - 1): length; least; 0`.
- Several results, such as a sum for each strake of a hull, are a point each, read by a
  node with its `index` each; the rows of another list read many as the profile of `over`.
- Without a list, or with an index the list has not, it has no output and a
  warning (`get_evaluation_problem()`), which refuses a level kit shape at those
  values. An index that is no whole number is refused.

### Lofts, sweeps and bored plates

Each calls its block (`doc/editor/level_kit_shapes.md` "Building blocks") in its
`frame`, so mesh, texture coordinates and hard edges are the block's. Points that
make no solid, or one that is inside out, give no part and a warning.

- `loft` is `add_loft()` over rings of `ring points` points, each counter-clockwise
  seen from the last ring's end.
  - An end is the ring's `polygon`, a `point`, `open`, or both are a `loop`. A
    concave polygon states its convex `pieces` as an `extrusion` does. The pieces `i i+1 n-2-i n-1-i`
    are strips that pair the points of its two sides, for a level end such as a crest.
  - `cells` is a formula over the band `i`, the rings `n`, the point `j` and the
    points `m` of a ring: 0 is a quad, 1 and 2 are two triangles split from the
    cell's first or second point. Where `hard rings` over `i` and `hard lines` over
    `j` are not 0, a ring or the line through the rings is a hard edge.
  - `cell slots` is a list whose x is the slot of each cell, band after band, and then, if there
    are more, of the cells of the ends in a point, the first end's first. -1 is the slot of the band
    or the end.
  - `around` measures the texture around the longest ring, by the widest cell
    of each column, or by the shares of a point on `all_rings` together, so that no ring's own bulge
    moves the others; an `around length` above 0 is the length instead. An `along length` above 0 is
    the length that the bands of `along` `longest_cell` share, for a form whose texture is to
    keep its length whatever its draws are.
  - `point places` and `ring places` state the places in place of `around` and `along`, for a texture that
    does not follow the draws. The x of a point place is the share of the way around, rising by
    less than 1 in all. That of a ring place is the length in meters up to the ring, on a
    loop up to the first ring again; two more are those of the points of the first and the last end.
  - `along` is the mean step from ring to ring (`middle`), the longest cell of each
    band, on a loop scaled to whole tiles, or the length along the points of
    `profile`.
  - `ring weights` is a list whose x is the wind weight of each ring on its branch (`wind_branch` by place), as a cane
    has it by its length.
  - `profile` has a point for each ring, on a loop the first again at the end; its
    slots are those of the bands that end at the rings, whatever `along` is. A
    finer one, with k steps to each band, measures a curve closer than its rings
    do.
  - `seam point` -1 is the block's rule, `get_kit_loft_texture_seam_point()`.
- `sweep` is `add_sweep()` of an open path through the points of `centers`. `sides`
  and `ups` have a point for each center or one for all; without them the fields
  Side and Up count. `section` holds (side, up) factors, counter-clockwise, for a
  side to the left of the path; without it the section is the four corners of a
  wire. `side scale` and `up scale` apply to both, and a negative side scale is for
  a side to the right. Where two centers are one, a turn in place, `along` is not
  `middle`, which has no length there. A wire is `add_kit_wire()` with cells `diagonal_a` and
  `along` by the longest cell.
- `bored_plate` is `add_kit_bored_plate()` of an outline (x, z) around the frame's y,
  between two heights. The round bore has a point in the direction of each point of
  the outline, so an outline by an angle needs no second list.

### Ring wall

The `ring_wall` node is `add_kit_ring_wall()` in its `frame`
(`doc/editor/level_kit_shapes.md` "Building blocks"): the wall of a tower, a silo or a room
of any plan, with doorways, windows and arrow slits through it. The node sorts the corners and
the sides of the openings around the axis and joins the two faces, so no formula has to.

- `outer` and `inner` are profiles of (x, z) points around the frame's y, counter-clockwise
  seen from above and once around, with at least 3 points and as many in the one as in the
  other. Point k of the one belongs to point k of the other: the four points of each side make
  a convex face, so an inner outline that starts at another corner is refused. An outline may be
  concave as long as each of its points is seen from the axis. The wall goes from `low y` to
  `high y`.
- `openings` is a list with four points for each opening: its first side, the outer point then
  the inner one, at its low height, then its second side at its high one. The second side is
  counter-clockwise from the first, by less than half a turn. The points of one side have one y.
- `splayed openings` has six points for each: outer, middle and inner point of the first side at
  the low height, then the same of the second side at the high one. The middle points lie inside
  the wall, in the order of their sides and between them seen from the axis, and what is
  between the sides is convex in both halves. No corner of the outlines stays in such an opening;
  a corner in one of `openings` stays over and under it.
- The points of a side lie on the outlines, to 1/40 of their distance from the axis: so a side
  may be on the circle about a round tower of 15 sides or more. The wall goes through the
  points of the side.
- An opening lies within `low y` to `high y`, and may reach either. A splayed one that does has
  middle points nearer to each other than the lines from its outer to its inner points are, as
  the wall's base or top goes on to them.
- Rows of one opening over each other are openings of the same (x, z) points. Openings with
  other points cannot share a part of the turn, at whatever heights they are.
- A corner in the direction of a side, or nearer to it than `clearance` (0.05 m by default), is
  left out over the whole height, and so is one inside a splayed opening.
- Everything else gives no part and a warning: also openings that overlap on one of the faces,
  two heights or two points of a face nearly one, sides that lean over corners so that the
  points of the two faces come in another order, and "no room", a face with a side of 0.499 of
  its length around or more, as is left where the clearance takes the corners. A list
  without points is no opening.

### Faces

The `faces` node makes a part of the facets its rows give, as numbers of the
points of `points`. It is for a form that no block has: a wall with a door frame, a
wedge, a panel around an opening. Its rows run as those of `formula_points` do, over
`i` of `count`, `j` of `around`, `over` and named inputs, of which it has at most 23.

- `a; b; c` is a facet of 3 to 64 points, counter-clockwise seen from outside.
  Facets with a point in common share it, also where they are of two rows. Points no
  facet uses are not in the mesh, so one list serves several nodes.
- `slot k: a; b; c` gives a facet the slot `k`, a formula; -1, as without it, is the
  slot of the node. With a condition it is `if condition: slot k: a; b; c`.
- `hard a; b; c` makes hard edges from point to point; each is an edge of a facet of this node.
- The texture coordinates are by `map`, or by a word before the points
  (`planar a; b; c`): `planar`, `projected` (from the six sides), `unrolled` and
  `first_edge` are maps of the builder (`doc/editor/level_kit_shapes.md` "Texture
  coordinates"), in the `texture frame`, or without a link in that of the part or
  the piece (`map space`). `given` takes x and y of `texture points`, a list as long
  as `points`, in metres, with `s period` and `t period` where they close.
- `projected` takes the side a facet faces most; between two it is that of the frame's
  x axis, then its up axis. A chamfer of 45 degrees so follows the texture frame.
- `edges` says which edges are hard beside those of the rows of `hard`: `by_angle` those
  sharper than the shape's hard edge angle that reach a hard one, `around_faces` also
  the edges around every flat face, at its rim too, and `named` none.
- With `named` a corner at a point of a hard edge averages the facets between hard edges,
  however sharp the others are; at the other points the shape's angle decides. It is for a
  crease that fades out on a round form, as `add_hard_edge()` alone does in a C++ shape.
- The rows run again only when a value they read changes. Point numbers depend on
  counts, so a drag of a length moves the points alone.
- These rows give no part and a warning that names the row, most with `i` and `j`: a point
  below 0 or past the list, or a slot past the last; a facet with a point twice, without
  area, that is not flat, or with a corner that is straight or points inward; a facet whose
  `given` coordinates span half of the `s period` or more; and a hard edge from a point to
  itself or that is no edge of a facet.
- So do points or texture points that are not finite, a period below 0, `given` without a
  texture point for each point, rows without a facet, and a frame that mirrors or flattens.

`weld` takes parts and makes one point of those at one place, the first one. A
facet that loses points to it gets smaller or goes, so points of a ring that has
closed may coincide before the weld. Every facet keeps its texture coordinates. Its
`edges` is `by_angle`, where sharp edges that now reach a hard one are hard too, also those
inside a part of `faces` with `named`; or it is `named`, the hard edges of the parts
alone, for which the `faces` need `named` as well. It joins what needs a map or a node
of its own: open lofts and the plates between them, or `faces` of two maps.

### Trees, leaves, rocks and wind

Each of these nodes calls the block of the C++ nature shapes that its row names
(`doc/editor/level_kit_shapes.md` "Building blocks"), so the graph composes the pieces and
the block keeps the form. All take a `frame` and a `slot`.

| Node | Part | Block |
|---|---|---|
| `trunk` | a tapered trunk up the y axis, its middle moved by half of `bend` | `add_kit_trunk()` |
| `limb` | a bent limb through `start`, `elbow` and `end`, to a point | `add_kit_limb()` |
| `foliage_clump` | an uneven round clump, `base` round or flat; its leaves flutter away from `carrier` | `add_kit_foliage_clump()` |
| `foliage_tier` | one skirt of a conifer, each side a wind branch of its own from `phase` on | `add_kit_foliage_tier()` |
| `leaf` | a leaf or blade along a cubic curve, its section `flat`, `folded` or `thick` | `add_leaf()` |
| `leaf_shell` | a thin closed leaf over `points`: the hub, then the rim | `add_leaf_shell()` |
| `stem` | an uneven stem on the ground through `stations`, rows of (height share, radius share, flare), up to a point | `add_kit_stem()` |
| `tube` | a smooth round sweep along a cubic curve, or with `axis` `line` along the line from `start` to `end`, as thick as its `taper` profile says | `add_kit_tube()` |
| `ribbon` | a blade, a stalk or a rolled leaf along an `arc`, pointed at both ends, through `stations` | `add_kit_ribbon()` |
| `frond` | a midrib along an `arc` with pairs of `leaflets` | `add_kit_frond()` |
| `pointed_leaf` | a small leaf of six facets with a keel, such as a bamboo's | `add_kit_pointed_leaf()` |
| `rock_piece` | one rock of uneven sides through `stations`, rows of (scale, height share) | `add_kit_rock_piece()` |
| `stone` | a rock whose corners are cut by chamfers, so it shades round; `tilt` lays it on others | `add_kit_stone()` |

- **`leaf_arc`** gives the midrib that `ribbon` and `frond` follow, `Kit_leaf_arc` (`kit_leaf_arc.hpp`): a curve
  in the upright plane of its `azimuth` whose direction turns from one elevation to another. With `fall` `over_lowest`
  its descents are scaled so that the tip stays over `lowest`. `root` and `tip` are for the `wind_branch` of the leaf.
  `place`, `frame`, `weight` and `reach` are of the share `at` of its length: a leaf at the end of a stalk stands in
  that frame, on the stalk's branch, with that weight (`weights` `one`).
- **Rows of a `ribbon`** are two points each: (share of the arc, half width, lift of the edges) and (depth of the keel, slot
  from there on, 0), in units of `scale`; the slot -1 is the part's. A row of a `frond` is one point: (share of the
  arc, length, angle toward the tip). Its leaflets are `leaflet width` wide on each side at the root.
- **`leaf_shell`** with `ground` `over_floor` scales the heights of its points about the hub so that none is under
  `floor`, in the frame of the shape. `image from`, `image to` and `image half width` state the rectangle its
  texture shows, for a leaf whose image is not to follow its count of points. `flutter` is the leaf coordinate at the farthest of the rim.
- **Draws**: `trunk`, `stem`, `foliage_clump`, `foliage_tier`, `rock_piece` and `stone` draw a run of numbers
  inside. They take a `seed`, the `first draw`, and in `stream` the name of the stream (empty
  for the seed's own one). The output `next draw` is the first draw after the run. A run is 8 draws for
  a trunk, 51 for a clump, 55 for a tier and one for each side of a stem, whatever the other values. A rock with n stations and k sides takes
  `8 + n + k * (6 + n)`, and 2 more with a `crown`, and a stone `9 + 7 * k + (n + 1) * (1 + k)`; k is
  `least sides + draw_int(seed, first draw, side choices)`. So the first draw of piece i in a
  for-each group is a carried row of a `formula_points` or `formula_profile`.
- **`wind_branch`** puts parts on one level 1 wind branch from `root` to `tip`, with its
  `phase` in turns and its `flexibility` (`doc/editor/level_tools.md` "Wind data"). With
  `weights` `by_place` the weight of a point is its place along the branch, from 0 to 1, but
  where the block states it: a `limb`, or a `leaf`, `tube`, `ribbon` or `frond` whose `weight` is `along` gives each ring its
  share of the length. `one` gives all other points the `weight` of the node, for a clump at the end of a limb.
  `ends` gives every point 0 up to the middle of the branch and 1 past it, for a beam whose end faces move as a whole.
- **`leaf_coordinate`** makes parts flutter as leaves: 0 out to `inner` beyond the point
  nearest to `attachment`, rising to `flutter` at the farthest. With `measure` `height` it rises with
  the height over the attachment, along the y of the parts. `leaf` has `flutters` for the
  same along or across itself.
- Every part node carries the wind on: transforms (they move the root and the tip), repeats, switches, for-each
  groups and `weld`, which keeps the wind of the first of the points it joins. The
  mesh of `part_to_geometry` has it as vertex attributes, and `geometry_part` reads it back.
- A part is on one branch. A second `wind_branch`, also over a `foliage_tier` or a mesh with
  branches, gives no part and a warning. Set `leaf_coordinate` before or after the branch.
- A shape with such parts needs `wind.data` `branches` in its `shape_output`, else it is refused.

### Rock faces, ground and lattices

These call blocks too. Three of them make a list of points or numbers, so a graph can work on
the points before they become a part. A value that makes no list gives no output and a
warning (`get_evaluation_problem()`), which refuses a level kit shape at those values.

| Node | Gives | Block |
|---|---|---|
| `rock_shaft` | a part: a standing shaft of strata, on a flat base, up to an apex | `add_kit_rock_shaft()` |
| `rock_face` | `points`: a grid of a face of rock, `columns` + 1 to a row | `make_kit_rock_face()` |
| `grid_solid` | a part: the solid behind (`wall`) or under (`ground`) a grid of points | `add_kit_grid_solid()` |
| `loft_lengths` | `along` and `around`: the longest line through rings of points, and the longest ring | `get_kit_loft_lengths()` |
| `loft_slope` | `degrees`: the steepest facet of rings with the cells 1, from `first ring` on, and of the fan to `last point` | `get_kit_loft_steepest_degrees()` |
| `hex_lattice` | a `profile` of (x, z), its `count` and the `spacing` used | `make_kit_hex_lattice()` |
| `limit_rise` | the `points`, each lowered to at most `rise` over those within `reach` | `limit_kit_rise()` |

- **Rows of a shaft or a face** are two points each, which one `formula_points` makes:
  - `rock_shaft`: (reach, height share, notch) and (reach of the bed, stratum, kind). The stratum is 0
    in the foot, 1 and on up the shaft and -1 in a cap rock. The kind is 1 for a lip, whose next row
    is the shelf of its ledge with the kind 2, and else 0.
  - `rock_face`: (z, height, jitter) and (patch row, 0, 0). A row with the jitter 0 stays level.
- **`rock_shaft`** has a column of points at the back and at both ends of each ledge, whatever
  `columns` is, and spreads about so many between them. Its draws are of three streams: `stream`
  moves points, `cell stream` has the whole draws that decide the triangles, and `ledge stream`
  places the ledges. Give them different names. `next draw` and `next cell draw` go on after it in the first two.
- **`rock_face`** moves each point by `relief` times the sum of its `bulges` (two points each: x,
  height, radius; amount), its patch and its column's feature. The z of its first and last column
  is that of the rows. It takes 2 draws for a point of a level row and 3 for another.
- **`grid_solid`**: a `wall` has rows along +x from a level base to a level top and ends at the plane z = `end`;
  its top has the `top slot`. `ground` has rows along +x, each toward +z, and ends at y = `end`. The
  grid may not turn back or reach the end, and the corners of the solid must see its borders.
- **`hex_lattice`** starts at the middle of a cell and widens the spacing by a twentieth until
  there are at most `most` cells, up to 256. The profile goes to `over` of a `formula_points`, the
  count to a for-each group. `limit_rise` takes at most 256 points.

### Wrong values

A value that makes no part ends in a message, never in a fault. The check of a block (`check_kit_...()`)
refuses it before the block runs, the node gives a refused part, and the reason is a warning of the node and of
those after it. These limits hold for all parts:

- **Size**: no point of a piece is more than 1e6 m from its origin (`check_kit_reach()`), and a width or a length of
  the foliage, leaf and rock pieces is over 1e-5 of the reach of the piece (`check_kit_piece_size()`).
- **Place**: the frames, transforms and repeats of a part together put it at most 1e6 m from the origin and scale
  it by 1e-4 to 1e4. At a reach of r meters its least scale is 1e-6 r, as nearer points would round to one
  (`Kit_part_list::check_placed()`). Each part of a list is judged by its own place and scale.
- **Texture and wind**: the points and lengths that give texture coordinates, and the root and tip of a wind
  branch, reach at most 1e6 m too, so every attribute of the mesh is finite.
- **Counts of the mesh nodes**: Torus, Sphere, Cone and Disc make at most 1024 parts along each direction and Box 256
  subdivisions (`geometry_graph/nodes/mesh_count.hpp`); a file that states more gives a warning in the log.
- **Weld**: a facet of which two corners become one is split there, and what has no area goes.

`Wrong_values_of` (`test_wrong_values.cpp`) gives every value of every node with a `part` output, and of the nodes
linked to it, extreme values, and runs each to a finite mesh or a warning, also welded and transformed.
A node with a `part` output needs an entry in its `get_setups()`, which
`Wrong_values.every_part_node_is_set_up` demands.

## Groups

A group is a graph with interface nodes (`group_input`, `group_output`),
instantiated by group nodes. Its definition has one of two forms, which share
all the code after the JSON is read:

- an **entry** of the group table the `Graph_mesh` owns. The type name of its
  group nodes is the entry name;
- a **file**, named by the `path` of a node of type `group`.

The first half of this section is for the user of the editor, the second
("Reference") for the programmer. The window code is in
`Geometry_graph_window` (`geometry_graph_window.cpp`), the group node in
`geometry_graph/nodes/group_nodes.*`.

### Group Selected and Ungroup

- **Group Selected** (Ctrl+G, both context menus,
  `Geometry_graph_window::group_nodes()`) moves the selected nodes to a new
  entry with a label no used group has ("Group", "Group 2") and puts an
  instance of it at the middle of their positions. It works at top level and in
  an entered group, and is one undo entry. The pins come from
  `find_group_boundary()` (`graph_editor/group_boundary.hpp`, plain data):
  - one input for each outer output that feeds the selection, one output for
    each inner output that feeds the rest, ordered by the canvas position of
    the inner node (y, then x) and its slot;
  - an input is named after its first inner pin, an output after its pin; a
    repeated name gets a number ("in 2").

  The nodes keep their parameters, positions, sizes and wires. The interface
  nodes stand in a column on either side. An unlinked value input stays a
  parameter of its node. A wire into the group keeps its routing on both sides
  of the pin, but when several wires share the pin the outer one is straight; a
  wire out of the group keeps it outside. An input of a value type defaults to
  the value its outer link carries, a material to its name, so an unlinked
  instance of the new group gives what the nodes gave; where that link is not
  evaluated yet, the default is that of the inner parameter with the name of the
  pin, else the zero of the type (the MCP tool defers until the evaluation has
  settled). The display and ghost flags stay with their node, so the scene falls
  back to the wired input while that node is in the group.
  Refused: an output node, a failed or outdated group, a group with unsaved
  edits, a link into or out of the group whose type goes through no group
  ("Link types"), and a node outside the selection between two selected ones,
  which the refusal names.
  In an entered group the `group_input` and `group_output` nodes stay where
  they are, linked to the instance.
- **Ungroup** (node context menu, `ungroup_node()`) is the inverse of Group
  Selected, also one undo entry, at top level and in an entered group. It puts
  the nodes of the definition around the position of the instance; the entry or
  file and its other instances stay as they are, and a group in the group stays
  an instance. Links pass through the interface nodes. The value of an unlinked
  value input goes to the groups in the group as their instance value, and to
  any other pin from one constant node (`float`, `integer`, `vector`, `bool`,
  `material`) where the `group_input` was, also for an input wired straight to
  an output; an empty material gives no node. A link from the mesh a
  `shape_output` gives comes from a new `part_to_geometry`. Refused: a failed or outdated
  group, a group with unsaved edits, and a vec4 value for a pin outside
  a group, which no constant node holds. Ungroup right after Group Selected
  gives the same graph with new node ids.

A refused action changes nothing and says why. Undo and redo of Group Selected
and Ungroup (`Geometry_graph_replace_nodes_operation`) restore the nodes, their
links with the routing, and the order of the links on a pin that takes several.

### For each index

A group node with "For each index" on, which the palette adds as For Each Part,
runs its group `count` times and joins the parts of the runs in the order of the
index. In the graph JSON it has `"for_each": true` beside `interface`; the
parameter of the same name turns it on and off, one undo entry.

- The group has an int input named `count`, and its outputs are parts. Another
  group cannot run for each index, and says why.
- `for_each_index` in the group gives the `index` from 0 and the `count`. In a
  group that runs once it gives 0 of 1. What a run differs in, such as an
  angle, a place between two ends or every second one, is a formula of the two.
- A `group_output` of the type `part` takes several links, joined in link order,
  so a run may give several parts.
- A count of 0 gives no parts. The count is at most
  `c_max_for_each_count` = 1000; one outside gives no output and a warning.
- A run that fails gives no output, and one part that a block refuses refuses
  the joined part; the message names the index ("at index 3: ..."). The nodes
  inside show the last index, or the one that failed; after a smaller count the
  last index left runs again for it. `for_each_index` shows - when none runs.
- One for-each group in another makes a grid. The inner group has the index of
  the outer one as an input.
- Parts of neighboring indices share points to the bit when one formula makes
  both, so an end is `size * (i + 1) / n` where the next start is
  `size * i / n`, and not the start plus a length.
- The node has one subgraph for all runs and builds none in an evaluation. The
  parts of each index are kept: a new count runs only the added indices, unless
  the group reads the count. Any other changed input runs every index, and in
  it only the nodes the input or the index reaches. The live node and the
  shadow of a run share the kept parts.
- A count of 0, or a refused one, runs no index: the nodes a change reached stay
  dirty until the next count runs them. That leaves the group itself clean, so a
  group around it does not run again.
- Group Selected leaves `for_each_index` in its group, as an interface node.
  Ungroup of a for-each group is refused; turned off, it can be ungrouped.

### Entered groups

- **Enter**: a double click on a loaded group node, or Enter Group in its
  context menu, opens the live subgraph of that instance on the same canvas with
  the same tools; nested groups enter the same way. A row above the canvas shows
  the path (graph > group > nested group). Back in that row and Leave Group in
  the context menus return to where the group was entered, a part of the path to
  its level. Each level returns with the canvas position and zoom it had, and
  the group that was left is selected. A `*` marks a group with unsaved edits. The row shows why an enter, save, leave or
  discard was refused, until the next one that works or Dismiss.
- **Edit** as at top level: the scene follows during a drag, an entered
  `group_input` shows the payload its instance hands in, and the nodes have
  previews. The other instances keep the definition until the save. The display
  and ghost flags name nodes of the Graph Mesh and are not available in a group.
  An add, a paste or a path that puts a definition into itself, nests too deep
  or brings a publishing node is refused at the edit.
- **Save, Discard, leave**: Save in the row saves without leaving; a leave
  writes the unsaved edits back first; Discard drops the unsaved edits of the
  group and of those in it and leaves it. Save As... is under "Embed, Make Unique, Update Interface, Save As".
  A save is refused, with the reason in the row, when the definition would be
  refused, when the entered instance would lose a link of its own, or when an
  enclosing entry would fail; the group then stays entered with its edits.
- **Leaves nobody asked for** (the window closes or turns to another graph)
  save too, and do not wait for a refused group: that one stays open with its
  edits and a warning, and can be entered again. A scene save and a glTF or USD
  export save the groups of the scene first, and wait until no graph of the
  scene has an evaluation pending before a file is written. When a scene, a
  Graph Mesh or the editor closes, the edits of group files are written; those
  of entries go with the graph that holds them.
- **Undo**: each inner edit is an undo step of its own, with its own name and
  its place among the steps of other graphs; enter, save and leave add and
  remove none. A discard is one step, and its undo brings the edits back. Undo
  and redo work after the group is left too ("Undo of group edits" in "Groups: reference").

Edits of an entered group, MCP ones too, never start an automatic layout.

### Instance values

An unlinked input of type `float`, `int`, `bool`, `vec3`, `vec4` or `material`
(by name) carries the instance's value, else the `default` of the definition. A
link wins over both. Each such input is a property sub-object of the group node
(`Group_value`, labelled by the pin;
[property_system.md](../erhe/property_system.md)) with the one property `value`,
whose computed default is that of the definition. Node Properties shows a row
per input with the type's widget and the reset of every property row, and
`set_item_property` reaches the values with `sub_object`. A linked input shows
the value the link gives, read only. The node on the canvas shows the first
six; the others are counted. A drag evaluates at every step and is one undo
entry, in an entered group too. A `group_input` of these types edits its
default on the node and in Node Properties.

A value goes with its input and comes back with it: the node holds the value of
an input its group lost, outside `values` and not saved, until the group has an
input of that name and type again. That is what an undo of the removal needs in
every instance, those of a group file included. An input made anew with the old
name and type takes the value too.

### Palette and context menu

The palette category "Groups" lists, after `group_input`, `group_output`,
`group`, `for_each_part` and `for_each_index`, the entries the shown level can use by label
(`make_live_geometry_groups()`): those of the Graph Mesh, or of the group file
the level belongs to. An entry whose last instance was removed stays until
another group joins the table. An entry that contains the level is left out,
and so is one that an edit replaced. Equal labels show the end of the entry
name. A change of the entries or of the level invalidates the list
(`note_geometry_groups_changed()`). The context menu of a group node holds
Ungroup, Enter Group, Make Unique, Embed for a file instance and Update
Interface for an outdated one; a refusal shows in the row above the canvas.

### Embed, Make Unique, Update Interface, Save As

**Embed and Make Unique** give an instance an entry of its own, as one undo
entry (`Geometry_graph_window::give_own_entry()`), at top level and in an
entered group. The node keeps its position, links and values; its name follows
the label when it was the default one. Undo gives the previous definition back,
with the saved content when a file was saved since. A failed instance, one with
unsaved edits and one with an outdated group in its subgraph are refused.

- *Embed* (`embed_group()`) turns an instance of a file into one of an entry.
  The definition the node works with and the entries of its `groups` join the
  table of the level, all named by content (`embed_group_asset()`), so a name
  the graph uses for another group is no conflict. A nested group named by
  `path` stays one.
- *Make Unique* (`make_group_unique()`) does the same for a file or an entry
  and gives the copy a label no used group has ("Ball" becomes "Ball 2"). The
  label is part of the content an entry is named by, so the copy and the
  original stay two entries, also while everything else in them is equal, and an
  edit of one does not reach the other. The groups nested in the two stay
  shared.

**Update Interface** (`Geometry_graph_window::update_group_interface()`) works
on an outdated instance ("Group files") that is not entered. It removes the links
that block the new definition as one undo entry; the last disconnect takes the
new definition. A link record keeps the definition an outdated end of the link
worked with (`Graph_editor_node::capture_pin_state()`), so undo brings the links
and the old definition back. When no link blocks, the retry alone suffices and
makes no undo entry.

**Save As...**, beside Save in the row of an entered group, writes the group
with its unsaved edits to another group file through
`save_geometry_group_file()`, with its checks and its reload of the instances of
that file. The entered instance stays what it is, and so do its unsaved edits.
A group inside with unsaved edits, and the file of an entered group as the
target, are refused.

### Group files

A path is kept as it is typed and is relative to the working directory of the
editor unless it is absolute, as in the texture graph; a file that is not there
is read from the resource root (`doc/editor/config.md` "Files"). Two paths that name one
file, also through symbolic links, are the same file
(`make_geometry_group_file_key()`).

`save_geometry_group_file()` (`geometry_group_edit.hpp`) writes a group file and
reloads its instances. It first builds the asset once, so everything a load
refuses ("Reference", "Format": refused definitions, a malformed asset) is refused before the file
is touched; the old file is replaced only by a completely written one. The save
then reloads every instance of the file once: in every graph of every open
scene, shown or not, at top level and nested in entries and other files. A file
edited outside the editor reaches an instance when its path is set again.

A reload (`Group_node::reload_definition()`) builds the new subgraph beside the
old one and takes it only when it fits:

- links follow their pins by name and type, in their order and with their
  routing; pins may be reordered, added and, when unlinked, removed;
- an instance value stays where the input still takes it, and an added input
  has the default of the definition;
- an instance with a link on a removed or retyped pin is **outdated**: it keeps
  the old subgraph, pins, links and values, evaluates as before and shows a
  warning. `Lost_link_policy::drop_links` takes the new definition instead and
  removes those links;
- the groups around a reloaded instance become dirty and derive their state
  from the new subgraph.

The next save of the file, setting the path again, and the disconnect of a link
of the instance retry an outdated instance (`Group_node::retry_definition()`).
A save is no undo entry. Undo and redo of a parameter change apply the values
and keep the current definition, and link records find pins that moved. A node,
or a graph, that an undo brings back after its file was saved reloads the file
before it evaluates. A scene file holds the interface, links and values of an
outdated instance and its path, not the old definition: after a load it is
failed. Embed keeps the old definition.

A link in a group file names its pins as well as their slots, and a read
follows the names; a name no pin has refuses the file. A file without names
has slots alone, as the groups embedded in a scene do
(`make_geometry_group_file_text()`, `parse_geometry_group_file()`).

### Demonstration graphs

`res/editor/graphs/demo/` holds one group file per feature group, made to be
read and edited. A `group` node with the path `res/editor/graphs/demo/<name>.json`
loads one; its inputs have names, ranges and defaults, its mesh outputs go to
Output nodes and its value outputs give the numbers it shows. An Output node
publishes one mesh, so a scene that shows every mesh output with a material
of its own has a Graph Mesh with an instance of the file for each.

| File | Shows | Inputs | Outputs |
|---|---|---|---|
| `mesh_report.json` | a closed box beside a crate without its top, `mesh_measure` of both and `mesh_clearance` between them. A column beside each mesh is as high as its volume, over a plinth of 0.05 m, and a rod from the top edge of the box is as long as the clearance; while the meshes overlap the rod stands as a post. The crate's `mesh_measure` warns that the mesh is not closed, which is what the file shows. | `width`, `height`, `gap` (at 0 and below the meshes overlap), `lid` (closes the crate: its warning goes and its column rises) | `solid`, `crate`, `gauges`; `solid volume`, `crate volume`, `crate closed`, `clearance`, `overlap` |
| `region_booleans.json` | a rounded rectangle `a` and a circle `b` that moves over it, and beside them their union, difference, intersection and xor from the same two regions, each a plate on the ground with its area. With the circle inside the rectangle the difference has a hole (genus 1) and equals the xor; with the two apart the intersection is an empty region, which `extrude_region` says, and that output has no mesh. | `radius`, `move x`, `move y` (the circle), `corner` (the rectangle's corner radius) | `a`, `b`, `union`, `difference`, `intersection`, `xor`; the area of each, such as `union area` |
| `region_offset_fillet.json` | a star from a `formula_profile`, ten times. Far row: grown by `region_offset` with the joins `miter`, `round` and `bevel` (the star lies on the result), then its convex corners as fillets and as chamfers. Near row: shrunk with the three joins (the result lies on the star), then its concave corners. A miter limit below what a tip needs cuts the miters; a radius that the edges cannot hold leaves the corners sharp with the warning of `region_fillet`; a delta beyond the arms leaves nothing of the shrunk stars. | `points`, `inner` (the star), `delta`, `miter limit`, `radius` | `star`, `offsets`, `corners`; `star area`, `miter out area`, `round out area`, `round in area`, `fillet convex area`, `fillet concave area` |
| `region_extrude_holes.json` | solids of regions: a plate with a row of holes by `extrude_region`, the same region as a block with a `taper`, a ring by a `lathe` of a rounded square off the axis and a tube with a bore by a `sweep` along a bent path of `formula_points`. Each mesh report is closed with the genus of its holes: the count of `holes` for the plate and the block, 1 for the ring and the tube. A taper at which the holes join (they are 0.2 m apart at the default radius) is refused with the taper that works. | `holes`, `hole radius`, `taper`, `wall` (of the tube and the ring), `bend` (of the tube) | `plate`, `block`, `ring`, `tube`; the volume of each, such as `plate volume` |
| `tags_and_selection.json` | the facet tags of a solid, made visible. The outline is a rounded rectangle, a circle and a hole whose sources name their edges `wall`, `round` and `bore`; it is extruded along y, its outer top rim is bevelled, and a ball that `tag_faces` names `ball` is cut out of a corner. Left stands the solid; right the faces of each tag as a mesh with a material of its own: `top`, `bevel`, `wall`, `round`, `hole` and `seam`. Each is what a `select_tag` takes, kept by the group Tagged faces, which deletes the faces its selection does not take. `explode` moves them apart. The bottom has no mesh; with it the areas of the reports add up to the area of the solid. | `height`, `hole radius`, `bevel`, `cut` (the radius of the ball), `explode` | `solid`, `top`, `bevel`, `wall`, `round`, `hole`, `seam`; `solid volume`, `solid area` |
| `selection_bevel_inset.json` | the selections of "Selections" at work on one solid, a polygon with a hole, six times: as it is; the rims of the top bevelled (`select_tag` `top` as edges, so the rim of the hole too); the sides inset (`select_slope` `and` the tag `side`; one `inset_faces` leaves a rim, whose faces have the tag `rim`, and a second one sinks the sides `without` it); the top deleted, an open mesh whose `reverse` shows its inside; the upright edges bevelled (`select_between` of the sides `and` `select_sharp`); and the rims `or` the upright edges bevelled in one node, which makes the corners where three meet, with the inset after it. The selections name no face, so every result follows `sides`: the open mesh has `sides` + 32 boundary edges. The bevels do not slide (`loop_slide` off). | `sides`, `height`, `hole radius`, `width` (of the bevels), `inset`, `depth` | `base`, `bevel rims`, `inset sides`, `open top`, `bevel uprights`, `all three`, `inside`; the volume of each closed one, such as `base volume` |
| `selection_extrude.json` | Extrude Faces on a block whose top is nine quads. Left the block. In the middle a panel sunk into its top: `inset_faces` leaves a rim, and `extrude_faces` takes the top but for the tag `rim`, so its side faces stand inside the top. Right the top raised in the mode `individual`, which moves the nine quads as one face with side faces at its outline alone. A `sink` above the height of the block stops just short of the bottom, with the warning of the limit. The fourth solid has `cut` on in three nodes: a panel of the front sunk through the block is a tunnel, a pocket in the top, `depth` deep, opens into it from 0.15 on, and the top around the pocket sunk by `lower` leaves a lower block without side faces, whose tunnel is an open channel from 0.15 on. | `rim`, `sink`, `rise`, `depth`, `lower` | `block`, `sunk panel`, `raised top`, `cut block`; the volume of each, such as `sunk panel volume` |
| `modifiers.json` | the six modifiers of "Modifiers", each on a mesh that shows what it is for. In the far row stand the meshes they take, as one mesh, and before each what its modifier gives: a block with round corners as a tub (`shell`, which opens the faces of the tag `top`); half a gate as the whole one (`mirror`: the face of the half in the plane goes, and the result is one closed mesh); a post as a crook (`bend`, whose range is the upper half of the post, so the lower half stands and the end goes on straight); a square bar twisted (`twist`, 24 cuts); a pillar as an obelisk (`taper`, without cuts, as its sides stay flat); and a ball with few faces (`decimate`). Every result is closed. An angle of 0 gives the post and the bar as they are, and a ratio of 1 the ball. The volumes show what each keeps: a bend nearly all, a twist less as the angle between two cuts grows. | `thickness` (of the tub), `opening` (of the gate), `bend`, `twist`, `taper` (size of the top as a share of the foot), `ratio` (of the triangles that stay) | `shell`, `mirror`, `bend`, `twist`, `taper`, `decimate`, `sources`; the volume of each result, such as `shell volume` |

`scripts/graph_demo_author.py [name ...]` makes the files, as
`scripts/kit_shape_author.py` makes the kit shapes: it builds each graph in the
group editing of a headless editor and ends with Save As, so a file is the one
the editor writes, and a repeated run gives the same bytes. `--check` writes
nothing and fails when a file differs from what the script gives; `--image-dir`
saves a picture of each canvas. The entries are in
`scripts/graph_demo_authors/`, one module per file: `common.py` has the
`Demo_author` (inputs, outputs, groups with a label and their further
instances, the group `Plate` that lays a region on the ground with its area,
over the `Shape_author` of the kit shapes) and the `Demo` and `Case`
a module states its materials, camera and expected values with. A `Case` names
the warnings it is meant to show and the mesh outputs it is meant to leave
empty; `scripts/graph_demos_verify.py` fails on any other.

`scripts/creations/creation_28_region_workshop.py` builds one scene from all
seven files, with the kit shapes made of the same nodes: each mesh output is
a part on a bench, a shelf or a table, bound to a Graph Mesh of its own
(`doc/agents/creations.md` "28 - Region Workshop").

A count of copies in a region, such as the holes of the plate, is made without a
loop: one copy, then two and four by `region_transform` and a union, and an
intersection with a rectangle as long as the copies that are asked for. A file that is
edited in the editor gets its edit into its module too, as the check compares
the two.

## Groups: reference

### Format

An entry in the graph JSON, and an instance of it:

```json
{
    "groups": [ { "name": "ball", "asset": {
        "version": 1, "label": "Ball",
        "nodes": [
            { "type": "group_input",  "parameters": { "name": "slices", "type": "int", "order": 0, "default": 8 } },
            { "type": "mesh_sphere",  "parameters": {} },
            { "type": "group_output", "parameters": { "name": "body", "type": "geometry", "order": 0 } }
        ],
        "links": [
            { "source_node": 0, "source_slot": 0, "sink_node": 1, "sink_slot": 1 },
            { "source_node": 1, "source_slot": 0, "sink_node": 2, "sink_slot": 0 }
        ] } } ],
    "nodes": [ { "type": "ball", "parameters": {
        "interface": {
            "inputs":  [ { "name": "slices", "type": "int" } ],
            "outputs": [ { "name": "body", "type": "geometry" } ]
        },
        "values": { "slices": 16 }
    } } ]
}
```

- The table is `Graph_mesh::get_embedded_groups()`, the shared
  `Embedded_group_table` of `graph_editor/embedded_group.hpp` (the texture graph
  uses it too; the graph kind is passed as an `Embedded_group_lookup`,
  `geometry_graph/geometry_embedded_group.hpp`). It travels with the Graph Mesh
  in glTF, as `erhe:graph:groups` in USD, and on the clipboard.
- An asset names a nested group by its entry name and holds no `groups` of its
  own. A file instance has the type `group` and `path` beside `interface` and
  `values`; a group file may hold a `groups` array for the entries it nests.
- The type name of an entry's group nodes is the entry name,
  `geometry_group_<content hash>` unless one is given. A name is an identifier
  (at most `embedded_group_max_name_bytes` = 256) and no node type of the
  factory (`is_geometry_graph_node_type()`, which also knows the grid SDF types
  in a build without OpenVDB), since the factory resolves an entry first; a
  table that breaks this is refused as a whole. A table holds at most
  `embedded_group_max_count` = 20000 entries.
- **Interface.** Each `group_input` / `group_output` node of the definition is
  one pin of the group node: `name`, `type` (`geometry`, `float`, `int`,
  `bool`, `vec3`, `vec4`, `mat4`, `material`, `points`, `instances`, `sdf`,
  `sdf_function`, `part`, `profile`, `leaf_arc`, `region`, `selection`) and `order`. The pins sort by `order`,
  equal orders by node index, at most 32 inputs and 32 outputs
  (`erhe::graph::max_pin_count`). The `shape_output` of a level kit shape gives
  the output `mesh` when no `group_output` gives a mesh or parts
  (`doc/editor/level_kit_graph_shapes.md` "The mesh of a shape in other
  graphs"). Names are unique per direction, also after
  replacing every character that is no letter or digit by `_`, since USD names
  links by pin. The type of a linked interface node does not change. In a graph
  that is no group a `group_input` outputs its default; in the open graph of a
  level kit shape that default is the one a piece gets
  (`doc/editor/level_kit_graph_shapes.md` "Editing a shape"). A `group_input` with a
  `derive` rule, by which a level kit piece takes the value from its seed, has
  an input pin `seed` in every group; the pin takes one int output, the
  `group_input` named `seed` in a kit shape. Its link gives the node no value:
  it states where the value of a piece comes from. While it is there the rule
  cannot be removed; the node shows why such an edit changed nothing. The
  `values` object of a group node holds the instance values; setting it
  replaces the whole set. `"for_each": true` runs the group for each index
  ("For each index").
- **Failed state.** A group node saves the names and types of its pins as
  `interface`. When the definition is missing, unreadable or has other pins than
  the saved interface or than the linked node, the node keeps its pins, links and
  values, outputs nothing and shows the error as a warning. An unlinked node
  takes the pins of the definition its path is set to. Setting the path again
  retries, and so does every save of a group file. A group whose subgraph holds a
  failed or outdated group node loads, and shows the error of that node. A load
  compares the interfaces again once the links exist: an instance whose linked
  pins the definition still has, by name and type, follows the definition, and
  only one that would lose a link fails.
- **Refused definitions** are errors where a definition enters:
  - entries that contain each other, or a file that contains itself, directly,
    through other files or through its own `groups`;
  - nesting deeper than `embedded_group_max_depth` = 8, or more than
    `embedded_group_max_instantiated_nodes` = 200000 nodes in one instance;
  - a node that publishes to the Graph Mesh of its graph: `output`,
    `sdf_raymarch` and `sdf_function_output`
    (`is_publishing_geometry_node_type()`).

  A table is refused when it is read, so a graph load, a paste and
  `geometry_graph_add_group` fail as a whole. A file is refused when an instance
  loads it: the outermost group node fails, at whatever level the cause is.
- **Lifetime.** A group node holds its entry, so an undo record keeps the entry
  of a removed instance. Save and copy write the entries live nodes use and
  those they nest. A paste adds the entries the target lacks and is refused when
  a live node of the target uses a different asset of the same name.

### Subgraph, snapshot and evaluation

The live group node owns its subgraph, built on the main thread when the
definition is set: by an entry, by a graph load, by setting the `path`, which
reads the file and those it nests, or by a reload. A parameter change that keeps
the path, undo included, keeps the subgraph. Each instance builds its own
subgraph from the shared definition, so inputs, cached payloads and dirty state
are per instance; only the definition text is shared. The nodes of a subgraph
belong to the `Graph_mesh` of the outer graph, so `material`, `brush`,
`scene_mesh`, `transform_from_node` and `lattice` read the scene as they do at
top level, at every nesting level.

- `Group_node::make_shadow()` gives an evaluation run its own copy of the
  subgraph ("Evaluation run"); the worker never reads a file. The results of a
  run return only to the subgraph they were made from: a definition set during
  the run evaluates whole in the next one.
- The subgraph keeps its payloads between runs and evaluates only what a change
  reaches. A node that becomes dirty in a subgraph marks the group and the
  groups around it. A group that evaluates compares each input with the payload
  its `group_input` node holds and marks that node only when they differ. When
  the held payload is released, the input is unchanged if its source nodes have
  not evaluated since (`Group_input_source`). The `editor.graph_editor` trace
  names the evaluated nodes of subgraphs too.
- The snapshot takes the dirty marks of the live nodes; a node of a subgraph that
  the run did not get to has its mark back when the run finishes
  (`Group_node::take_back_inner_dirty_state()`). The group stays clean, as
  nothing asks for another run. A shadow starts with the state the live node has
  from its last run, its problem included (`capture_evaluation_state()`).
- When a run does not evaluate a group whose subgraph was dirty, because it
  failed before it got there, the subgraph is marked to evaluate whole and stays
  so until a run evaluates the group (`take_back_dirty_state()`). When the graph
  has released its payloads in between, that run is an edit of the group: it
  evaluates the nodes after the group and publishes
  (`Group_node::prepare_for_evaluation()`).
- The main-thread snapshot copies every group in every run, about 1.7 us per
  inner node in a Release build.
- The **bake key** hashes the definition each subgraph was built from (an
  entry's asset text, a file's bytes) and, in nesting order, what its nodes read
  from outside as at top level; the instance values are node parameters
  ("Serialization"). While a group holds unsaved edits, the graph has no bake
  key. Residency release and restore recurse into subgraphs.

### Levels, open groups and saving edits

`Geometry_graph_level` is what the window edits: the graph of the Graph Mesh or
the subgraph of one group; new nodes go through
`Geometry_graph_level::insert_node()`. Undo records of the graph itself name the
level, so a step applies to it whatever the window shows. A group is **open**
(`Group_node::is_open()`) from the enter to the leave, and as long as it holds
edits a leave could not save. One instance of a definition is open at a time:
entering a second one is refused and names the first. Several windows may be in
the same instance. A level whose group node leaves the graph is dropped from the
path of every window.

An open group is always in its graph. `Group_node::close_edits()` runs before
the node leaves the graph or takes another definition (`switch_definition()`),
whether a tool or an undo step does it: the definition takes the edits as they
are, and the other instances follow. `holds_unsaved_edits()` covers the group
and the open groups in it; it guards what would replace the subgraph (another
path, Embed, a save of the file from outside). `retry_definition()` replaces
pins, so code that waits for a disconnect holds nodes and not pins.

- The interface nodes are matched to the pins of the group node by name and type
  (`Geometry_group_subgraph::map_interface()`); a new, renamed or retyped one
  gets its pin at the save.
- An entry added inside a group joins the table that holds the entries of the
  level: that of the Graph Mesh, or the `groups` of the group file the level
  belongs to.
- *Save* (`save_geometry_group_edits()`) first saves the open groups inside.
  "Unsaved" compares the subgraph with the definition, the order of the links on
  each pin included, so an edit that is undone needs no save. The edits of an
  **entry** make a new entry named by content; it replaces the old one in the
  table, and with it the entries that nest it; all instances follow, and links
  follow their pins by name and type. The edits of a **file** are written to it,
  and its instances reload in every open scene; a file that changed on disk since
  the instance loaded it is not overwritten. The entered instance keeps its
  subgraph. Another instance with a link on a removed or retyped pin becomes
  outdated ("Group files").

### Undo of group edits

`record_geometry_group_edit()` is the record hook of the operation stack
([graph_editor.md](graph_editor.md) "Recording a step as another"): it turns an
edit made on a level into a `Group_edit_operation` with the `Group_content`
before and after. The step holds the change of the definition, not the nodes it
was made on, so it applies whichever instance is there or entered. An operation
that touches several nodes implements `Operation::drop_edits()`.

- While an instance of the definition is open, undo and redo change its live
  nodes, and the other instances follow at the save. A node that a redo adds
  again is a new object with a new id.
- Otherwise they change the definition and with it every instance and enclosing
  entry, as a save does. Undoing all steps gives the first entry its name back,
  and a file its bytes.
- For a file, a step that writes it is refused while the file holds anything but
  what the last save or step wrote. The step stays on the stack. A file that is
  gone is written again, and a step on an open instance writes none.
- A step can pass a state no definition can have, such as two inputs of one
  name. The definition holds it (`Group_definition::held_reason`): the instances
  keep the entry before it and warn, and follow with the next valid step. An
  enter opens the held state as unsaved edits, to be repaired or discarded.
- A `Group_content` names the nodes by keys that outlive the node objects and
  shares the JSON of unchanged nodes with the contents around it, so a step costs
  one pointer per node, the changed nodes and the list of links. The graph is
  captured when a step that changes it is recorded, so a step of something else
  during a drag takes nothing of the drag; during a drag only the nodes it
  touches are compared.
- `Group_definition` holds what the instances of one definition share: the
  content, its entry with the content that has, and the open instance.

MCP tools for groups are listed under "MCP tools"; the checks are the
`group_*` sections of "Verification".

## Undo/redo

Undo is **structural**: every structural edit (add / remove node, connect /
disconnect link, graph load / clear) goes through the editor `Operation_stack`
(`geometry_graph_operations.hpp`).

- `Geometry_graph_node_insert_remove_operation` - removing a node captures its
  links and canvas position, and undo restores the node exactly, links
  included. Link records hold owning-node `shared_ptr`s so pin pointers stay
  valid while operations sit in the stacks; LIFO undo order guarantees nodes
  are restored before their links reconnect.
- `Geometry_graph_link_insert_remove_operation` - connect and disconnect.
- `Geometry_graph_replace_nodes_operation` - nodes for other nodes, with the
  links around them (Group Selected, Ungroup).
- `Geometry_graph_parameter_operation` - node parameter edits. It holds before
  and after state as `write_parameters()` JSON dumps applied through
  `read_parameters()`; the values are already live when the operation is
  pushed, so the first execute only records state. A widget edit commits one
  operation per completed gesture (pushed when the active widget deactivates),
  and the MCP set-parameter tool pushes through the same class.
- A node that refuses the parameters an undo, a load or a paste gives it keeps
  its own, and shows the refusal below its content until it changes; the MCP node
  summary has it among the `warnings` (`note_refused_parameters()`).
- `Operation_stack::execute_now()` executes immediately on the main thread and
  records for undo, so toolbar, canvas and MCP edits observe their effects in
  the same frame. Every operation re-evaluates the graph after execute and
  undo, so the scene output stays current even when the graph window is hidden.
- A node leaving the graph gets the `on_removed_from_graph()` hook (deletion,
  undo of an add, clear, load). The node object may stay alive in the undo
  stack, so side effects outside the graph - the output node's scene mesh - are
  released there, not in the destructor.

## Serialization

For a graph with one mesh output and covered inputs, the published revision
carries an input key. It hashes node types and parameters, ordered links,
display and ghost designations, and the captured matrices, curve profiles,
brushes and scene-mesh primitives the worker reads. The worker hashes the
geometry's topology and attribute bytes in primitive order. A group adds the
hash of the definition its subgraph was built from (an entry's asset text, a
file's bytes) and then, in nesting order, what its nodes read from outside as
at top level; the instance values are node parameters. A node without a key
at top level, such as `material`, leaves the graph without one inside a group
too, and so does a material value. `get_graph_meshes` reports the key as `baked_input_key`.
See `doc/editor/geometry_graph_mesh.md` "Stored mesh bakes" for publication
and loading.

`write_graph_asset_json()` / `read_graph_asset_json()`
(`graph_editor/graph_serialization.hpp`), JSON version 1:

```json
{
    "version": 1,
    "nodes": [ { "type": "mesh_box", "position": [0.0, 0.0], "parameters": {} } ],
    "links": [ { "source_node": 0, "source_slot": 0, "sink_node": 1, "sink_slot": 0 } ]
}
```

- Links reference nodes by index into the `nodes` array, and pins by slot
  index. A descriptor that gains or loses a function input or a float / vec3
  parameter shifts the value-pin slots of graphs saved before: a link whose
  slot then falls out of range or on an incompatible key fails the load
  (graph unchanged), and one that lands on a compatible pin connects there.
- A node's `type` is the factory name
  (`Geometry_graph_node::get_factory_type_name()`, named so it does not clash
  with the `erhe::Item::get_type_name()` virtual); `make_node()` recreates the
  class on load.
- Parameters go through the per-node `write_parameters()` / `read_parameters()`
  virtuals. The output node saves its scene and material by name and
  re-resolves them on load.
- Canvas positions round-trip.
- `groups` holds the embedded groups the nodes use ("Groups").
- A malformed graph file fails the load with the graph left unchanged.
- A number out of the range of the field it is read into (1e30 or -1 for a slot,
  1e39 for a float) is malformed: `graph_editor/json_number.hpp` reads the
  numbers of a file, and a group file or a kit shape file refuses one with a
  message that names it.

## MCP tools

The geometry graph is fully scriptable over the in-editor MCP server:
`get_geometry_graph`, `geometry_graph_add_node`, `geometry_graph_remove_node`,
`geometry_graph_set_parameter`, `geometry_graph_connect`,
`geometry_graph_disconnect`, `get_geometry_graph_palette` (the palette categories
and their factory type names), `get_geometry_graph_memory` ("Residency"). Every mutation is undoable and re-evaluates the graph
immediately, with no window visibility needed. `get_geometry_graph` and
`geometry_graph_add_node` report each node's current `parameters` object and
per-output vertex / facet / point / instance counts (for an SDF function its
dimension, exactness, bounds, trusted band `clamp_distance` when finite and the distances at five fixed probe points),
each pin's `multi_link` flag and, for a node that shows warnings, a
`warnings` array; with `mesh_report: true` each geometry output also has its
report ("Mesh report"), and with `facet_tags: true` its tags ("Facet tags");
`geometry_graph_set_parameter` accepts the same shape with partial updates
(an omitted key keeps its current value). A group node also reports `group`:
`entry` or `path`, `label`, `interface` with the input defaults, `for_each`, `failed`,
`error` and `outdated` (the reason, else null).
`geometry_graph_save_group_file` {path, asset} saves a group file and lists the
instances with what each did, and `geometry_graph_embed_group` {node_id} embeds
one ("Embed, Make Unique, Update Interface, Save As"). `geometry_graph_group` {action, node_id, path} is
the MCP form of "Entered groups" (enter, leave, save, discard, status), of Save As
(`save_as` with `path`), Make Unique (`make_unique`) and Update Interface
(`update_interface`). `geometry_graph_group_selected` {node_ids, label} and
`geometry_graph_ungroup` {node_id} are "Group Selected and Ungroup"; the first
returns the instance and the interface nodes it left out, the second the new
node ids. `get_geometry_graph`
and the editing tools work on the level the window shows, which the reply gives
as `level`: the entered groups, outermost first, each with `unsaved_edits`. `geometry_graph_add_group` adds an instance of a group asset given as
JSON, `geometry_graph_add_node` with an entry name a further one, and
`geometry_graph_clipboard` copies and pastes nodes; `get_graph_meshes` lists
the entry names as `embedded_groups`. `debug_fail_geometry_graph_node`
{node_id} makes the next run that takes an edit of the node throw there, for a
check of what a failed run leaves.

## Verification

`editor_geometry_graph_tests` (`src/editor/geometry_graph/test/`) builds and
evaluates nodes and detached groups without an editor or a graphics device,
on one thread and on two. What a node asks of the editor (undo records,
scene materials, the node types bound to a scene) goes through
`IGeometry_graph_services`, which is null there; a node type made by it is
not available in these tests.

`erhe_geometry_tests` (`Mesh_report.*`) and `editor_geometry_graph_tests`
(`Mesh_report_nodes.*`) cover the report and the refusals, and the smoke test
section `mesh_report` the MCP argument and the Output node.
`Mesh_clearance.*`, `Mesh_measure_nodes.*` and the smoke test section
`mesh_measure` cover `mesh_measure` and `mesh_clearance`. `Region_nodes.*` and
the section `region_nodes` cover the region nodes; with `--shots` the section
saves pictures of them and their previews. `Region_solids.*` and the section
`region_solids` cover what is made of regions. `Facet_tags.*`
(`erhe_geometry_tests`), `Facet_tag_nodes.*` and the section `tags` cover the
facet tags: each operation, each source, the spreadsheet and the extrude tool.
`Selection_rule.*` (`erhe_geometry_tests`), `Selection_nodes.*` and the section
`selections` cover the selections: each term in both forms, the laws of the
combinations, the four examples with the operations they are for, and `tag_faces`.
`Selection_consumers.*` and the section `selection_consumers` cover the nodes that change a
selection and the highlight of their previews, `Extrude_faces.*` (`erhe_geometry_tests`) the extrusion.

`scripts/geometry_nodes_smoke_test.py` sweeps the whole feature over MCP, in
one long session of a headless editor it launches (`--port` drives one that
runs already, `--only` names sections, `--cwd` the editor's working directory, `--jobs <n>` runs the sections in
<n> editors side by side, each section setting up what it needs itself; the files it writes lie in `logs/geometry_smoke/`). It covers every
node type with per-node output payload verification, parameter sweeps with
undo/redo round-trips on every parameter of every node type, incremental
evaluation proved from the trace log (editing one chain re-evaluates only that
chain), multi-link join, value -> math -> math chains, vector-driven transform
pins, structural churn (undo to empty and redo back), a save / clear / load
round-trip over a graph containing every node type, output node edge cases
(rename, removal with undo restoring the scene mesh and physics, two outputs at
once, disconnect), stress chains, multi-link partial disconnects, invalid
connect rejection (type mismatch, self link, 2- and 3-node cycles: an MCP
error, no link, no undo entry, evaluation settles), error-path serialization
including group asset errors, nested groups and refused group files (cycles,
depth, publishing nodes),
embedded groups (`group_entries`: typed pins, instance values, nesting, copy and
paste, scene round trip, missing definition, refused cycles; `group_incremental`:
which nodes of a subgraph a change, an edit in flight and a release evaluate;
`group_file_reload`: saves of a group file, outdated instances, refused saves,
undo across a save, embed;
`group_edit`: enter, edits, save and leave at every level, undo and redo of each
edit, group files, forced leaves, and a drag in the window;
`group_convert`: instance values and their rows in Node Properties, Make Unique,
Embed, Update Interface, the retry at a disconnect, Save As and the palette, at
top level and in an entered group;
`group_ungroup`: Group Selected and Ungroup with undo and redo, at top level and
in an entered group, the refusals, values and constants, nested and open groups,
and Ctrl+G;
`group_scene_inputs`: scene readers in groups; `group_usd`: the USD
round trip, skipped by a build without USD),
out-of-range parameter abuse, output physics edge cases, and screenshot
checkpoints. A new node type must gain its row in the sweep.

`scripts/graph_demos_verify.py [name ...]` checks the demonstration graphs
("Demonstration graphs") in one headless editor: each file is what its author
gives (`--skip-author` leaves that out) and loads through a `group` node; for
each `Case` of its module the value outputs, the named fields of the mesh
reports and the warnings of every node, also inside the groups, are the stated
ones, so a warning the case does not name fails; and an image of each case is
saved to `logs/graph_demos/` below the editor's working directory
(`<name>.png` for the first case, `<name>.<case>.png` for the others).

`scripts/sdf_function_verify.py` covers the SDF function nodes with its own
headless editor; `--only-nodes` adds every type of the "SDF Function" palette
category, connects its function inputs, meshes it through `sdf_grid_from_function` ->
`sdf_grid_to_mesh` -> output, edits its first parameter with undo / redo, checks a
value pin and the multi-link union, and round-trips the graph through a scene
save and load. `--only-rasterize` checks the auto box, the warnings, `clipped`,
the voxel cap, undo / redo of a box edit and renders a smooth union.
`--only-lit` checks the lit SDF viewport by `render_scene_image`: the SDF
sphere against the mesh sphere (mean linear difference at most 8 / 255), two
`sdf3d_color` materials, a base color edit and a texture binding that add no
evaluation run (counted from the `editor.graph_editor` trace), an added
light and a mesh box's shadow (each keeping the SDF's covered pixel count
within 2 %), an undone edit (bit-identical), a lit grid tree, and a glTF base
color texture whose mean linear color matches the texture within 8 / 255.
`--only-pick` picks the SDF sphere by `pick_at` in its viewport: its centre
pixel hovers the bound node on the sphere's surface (within 0.01) with the
sphere's normal (within 0.01, also at an off-centre pixel and on the node
scaled [1, 2, 1] against the ellipsoid's normal), a pixel beside it the ground, a mesh box in front of it the box, a click selects the
bound node, and with the node hidden the pixel hovers the ground behind it.

---

## Blender Geometry Nodes Architecture

### Overview

Blender's Geometry Nodes is a visual programming system that constructs and modifies
geometry through a directed acyclic graph (DAG) of nodes. At the DNA level (Blender's
serialized data structures), a Geometry Nodes modifier references a `bNodeTree` of
type `NTREE_GEOMETRY` containing `bNode` objects connected via `bNodeLink` objects
through typed `bNodeSocket` endpoints.

### Data Types Flowing Through Nodes

**GeometrySet -- the primary container:**

The main data type flowing through geometry sockets is `GeometrySet`, a container
that can hold multiple geometry components simultaneously:

| Component       | Description                                            |
|-----------------|--------------------------------------------------------|
| Mesh            | Vertices, edges, faces, face corners (loops)           |
| Curves          | Control points organized into individual curves        |
| Point Cloud     | Unconnected points with attributes                     |
| Instances       | References to other geometry/objects with transforms   |
| Volume          | OpenVDB volume grids                                   |

A single `GeometrySet` can carry mesh AND instances AND point cloud simultaneously.
Nodes operate on the component types they understand and pass others through unchanged.

**Copy-on-Write Semantics:**

`GeometrySet` uses implicit sharing / copy-on-write (CoW). When geometry flows from
one node to multiple downstream nodes, all share the same underlying data. Only when
a node modifies geometry is a copy made. Individual attributes also have independent
sharing -- modifying one attribute does not force a copy of all attributes.

**Other socket types:**

- Float, Integer, Boolean, Vector (float3), Color (float4) -- as single values or fields
- String -- attribute names, file paths
- Object, Collection, Material -- references to other data-blocks
- Rotation (quaternion), Matrix (4x4 transform)

### Evaluation Model

Geometry Nodes uses a pull-based, demand-driven evaluation model:

1. Evaluation starts at the **Group Output** node (terminal node).
2. The evaluator traces each input backward through links to upstream nodes.
3. Upstream nodes are evaluated recursively, pulling from their own inputs.
4. This continues until reaching source nodes (primitives, Group Input, constants).
5. Nodes not connected to the output path are never evaluated.

Internally, Blender has two execution backends:

- **Multi-Function (`fn::MultiFunction`)** -- For per-element field computations.
  Operates on arrays of values in vectorized tight loops.
- **Lazy-Function (`lf::LazyFunction`)** -- Higher-level evaluation framework. Each
  geometry node is wrapped as a lazy-function. Inputs are only requested when needed --
  a `Switch` node evaluates only the condition first, then requests only the chosen
  branch.

The `bNodeTree` is compiled into a lazy-function graph before evaluation. This
compilation step is cached and only rebuilt when tree topology changes.

### Field System (Lazy Per-Element Computation)

A **field** is a function evaluated for every element of a geometry domain to produce
a value. Fields are lazy, composable, per-element computations represented as
expression trees evaluated in bulk.

**Field architecture:**

- `GField` (generic field): Type-erased handle wrapping a `FieldNode` expression tree.
- `FieldInput`: Leaf node that reads data from geometry (e.g., vertex positions,
  element indices, named attributes).
- `FieldOperation`: Interior node wrapping a `fn::MultiFunction` with child fields
  as inputs.

When connecting Position -> Vector Math (Add) -> Set Position, no computation happens.
Instead, a tree is built:

```
FieldOperation(VectorAdd)
  +-- FieldInput(Position)
  +-- FieldInput(SomeOtherField)
```

When a node needs concrete values (e.g., Set Position writes positions), it evaluates
the entire field tree in bulk over all elements, with parallel chunking. A chain of
10 math nodes does NOT produce 10 intermediate arrays -- a single fused evaluation
pass handles all elements.

Sockets carry either a single value (same for all elements, e.g., constant 0.5) or
a field (varies per element, e.g., Position.x * 2.0). Single values are promoted to
constant fields when needed.

### Attribute System

Attributes are named, typed arrays stored on geometry elements per domain:

- **Point (vertex)**: position, normals, vertex groups
- **Edge**: crease, edge data
- **Face**: material index, shade smooth, face normals
- **Corner (face corner / loop)**: UV maps, vertex colors, per-corner normals

Attribute propagation during topology changes:

- **Interpolation**: New elements from interpolation of existing ones get interpolated
  attribute values (linear for float, nearest for int/bool).
- **Copying**: Directly copied elements get copied attributes.
- **Default**: New elements with no clear source get default values.

Key attribute nodes: `Store Named Attribute`, `Named Attribute`, `Remove Named
Attribute`, `Capture Attribute` (anonymous attributes with reference counting).

### Node Categories

**Mesh Primitives:**
Mesh Circle, Grid, Line, Cube, Cone, Cylinder, UV Sphere, Ico Sphere

**Mesh Operations:**
Subdivide Mesh, Subdivision Surface (Catmull-Clark), Triangulate, Dual Mesh,
Extrude Mesh, Flip Faces, Scale Elements, Merge by Distance, Mesh Boolean,
Mesh to Points, Mesh to Curve, Split Edges

**Geometry Operations:**
Join Geometry, Transform Geometry, Set Position, Delete Geometry, Bounding Box,
Convex Hull, Separate Components, Geometry to Instance

**Curve Operations:**
Curve Circle, Curve Line, Bezier Segment, Resample/Subdivide/Trim/Reverse Curve,
Curve to Mesh (sweep profile along curve), Fill Curve, Fillet Curve

**Instances:**
Instance on Points, Realize Instances, Rotate/Scale/Translate Instances,
Distribute Points on Faces (Poisson disk or random)

**Math/Utility:**
Math (add, subtract, multiply, etc.), Vector Math, Boolean Math, Compare, Clamp,
Map Range, Float Curve, Color Ramp, Mix, Switch, Random Value

**Input Nodes (Field Generators):**
Position, Normal, Index, ID, Value, Integer, Boolean, Vector, Color, Scene Time

**Attribute:**
Attribute Statistic, Capture Attribute, Store/Named/Remove Named Attribute,
Domain Size

### Group Nodes

Reusable subgraphs with `Group Input` and `Group Output` defining the interface.
During evaluation, groups are typically inlined into the parent graph. Groups can
be nested but not recursive. They serve as the primary abstraction mechanism and
can be shared across node trees via asset libraries.

### Simulation and Repeat Zones (Blender 3.6+/4.0+)

- **Simulation Zone**: Input/Output pair maintaining persistent state across frames
- **Repeat Zone**: Input/Output pair enabling loops within a single evaluation

---

## Key Files Reference

### File organization

```
src/editor/geometry_graph/
    geometry_embedded_group.hpp / .cpp    -- Group interface and value types ("Groups: reference")
    geometry_group_edit.hpp / .cpp        -- Saving, undo and record hook of entered groups ("Entered groups")
    geometry_group_file.hpp / .cpp        -- Group file content and the record of its saves ("Group files")
    geometry_graph.hpp / .cpp             -- Geometry_graph (extends erhe::graph::Graph, dirty-flag evaluation)
    geometry_graph_owner.hpp              -- IGeometry_graph_owner: what nodes ask of the asset that holds their graph
    geometry_graph_services.hpp / .cpp    -- IGeometry_graph_services: what nodes ask of the editor
    geometry_graph_mesh.hpp / .cpp        -- Geometry_graph_mesh attached node values (doc/editor/geometry_graph_mesh.md)
    geometry_graph_mesh_system.hpp / .cpp -- Per-scene owner of the mesh / ghost mesh / rigid body a graph controls
    geometry_graph_node.hpp / .cpp        -- Base class + stepper widgets + JSON vec3 helpers
    geometry_graph_node_factory.hpp / .cpp -- make_geometry_graph_node(), shared by windows and group assets
    geometry_graph_operations.hpp         -- Undoable node / link / whole-graph-replace / parameter operations
    geometry_graph_residency.hpp / .cpp   -- Which graphs keep their previews and payloads ("Residency")
    render_geometries.hpp / .cpp          -- The render geometries of a run and the shared preview primitives ("Render geometry")
    selection_input.hpp / .cpp            -- What a selection takes of a mesh ("A node with a selection input")
    geometry_graph_snapshot.hpp / .cpp    -- The copies an evaluation run works on ("Evaluation run")
    geometry_graph_level.hpp / .cpp       -- The graph or group subgraph the window edits ("Groups: reference")
    geometry_graph_window.hpp / .cpp      -- The graph window, node spawn grid, edit API
    geometry_node_grouping.hpp / .cpp     -- Group Selected and Ungroup ("Group Selected and Ungroup")
    geometry_payload.hpp / .cpp           -- Variant payload type + typed pin keys
    mesh_reports.hpp / .cpp               -- The mesh report of each payload geometry ("Mesh report")
    graph_mesh.hpp / .cpp                 -- The Graph_mesh asset (doc/editor/geometry_graph_mesh.md)
    graph_mesh_serialization.hpp / .cpp   -- Asset save / load / clear
    nodes/
        block_part_node                   -- base of the nodes that are one block call with a table of inputs
        boolean_node                      -- CSG union / intersection / difference
        curve_outline_node                -- base of the nodes that read a closed scene curve
        conway_node                       -- all 9 Conway operators via enum + per-operator ratio
        extrusion_node                    -- an outline moved along an axis, as a kit part
        faces_nodes                       -- facets over a list of points, and the weld of parts
        formula_rows_node                 -- what formula_profile_node, formula_points_node and faces_nodes share
        geometry_output_node              -- scene output (terminal node)
        geometry_source_nodes             -- brush / scene-mesh geometry sources
        geometry_unary_operation_node     -- triangulate / normalize / reverse / repair
        group_nodes                       -- group input / output / group instance
        group_value                       -- one instance value of a group node ("Instance values")
        instance_nodes                    -- distribute points / instance on points / realize
        join_geometry_node
        loft_nodes                        -- loft, sweep, bored plate and ring wall, as kit parts
        outline_pieces                    -- the convex pieces of a concave outline, of extrusion and loft
        leaf_arc_nodes                    -- leaf arc, and the ribbon, frond and pointed leaf
        lattice_node                      -- doc/editor/lattice_deform_geometry_node.md
        math_node
        mesh_box_node, mesh_cone_node, mesh_disc_node, mesh_sphere_node, mesh_torus_node
        mesh_measure_nodes                -- mesh_measure and mesh_clearance
        selection_consumer_node           -- The base of the nodes with a selection input ("A node with a selection input")
        modifier_nodes                    -- shell, mirror, bend, twist, taper, decimate ("Modifiers")
        selection_consumer_nodes          -- bevel_edges, inset_faces, delete_faces, extrude_faces, set_material, set_crease ("Nodes that change a selection")
        selection_nodes                   -- select_tag and the other selections ("Selections")
        tag_faces_node                    -- tag_faces ("Facet tags")
        nature_nodes                      -- trunk, limb, clump, tier, leaf, leaf shell, stem, tube, rock piece, wind branch, leaf coordinate
        passthrough_node
        region_from_curve_node            -- region_from_curve: the inside of a scene curve
        region_nodes                      -- the other region sources and operations ("Regions")
        region_outline                    -- what the two share
        region_solid_nodes                -- extrude_region and region_to_sdf2d ("Solids from regions")
        sdf_curve_profile_node            -- sdf2d_from_curve: a scene curve as a 2D profile
        sdf_function_from_grid_node       -- sdf grid -> SDF function; ERHE_VOXEL_LIBRARY=openvdb only
        sdf_function_node                 -- one class for every erhe::sdf function descriptor
        sdf_nodes                         -- ERHE_VOXEL_LIBRARY=openvdb only
        sdf_rasterize_node                -- SDF function -> sdf grid; ERHE_VOXEL_LIBRARY=openvdb only
        sdf_raymarch_node                 -- viewport preview sink; the shared voxel size, band and box constants
        subdivide_node                    -- Catmull-Clark / sqrt3, iteration count
        transform_from_node               -- doc/editor/geometry_graph_transform_from_node.md
        transform_node
        value_nodes                       -- float / integer / vector constants
```

All source files are listed explicitly in `src/editor/CMakeLists.txt` (no
globbing, per project conventions). Outside the directory:
`App_context::geometry_graph_window`, `Operation_stack::execute_now()`, the
geometry-graph MCP tools in `src/editor/mcp/`, and window construction in
`editor.cpp`.

### Infrastructure this builds on

| File | What it provides |
|------|------------------|
| `src/erhe/graph/erhe_graph/graph.hpp` | Graph container API (connect, disconnect, sort, `would_create_cycle`) |
| `src/erhe/graph/erhe_graph/node.hpp` | Node base with input / output pins |
| `src/erhe/graph/erhe_graph/pin.hpp` | Pin: source / sink, key, slot, links |
| `src/erhe/graph/erhe_graph/link.hpp` | Link: source pin to sink pin |
| `src/editor/graph_editor/*` | Shared graph-editor node, asset and window infrastructure (`doc/editor/graph_editor.md`) |
| `src/erhe/geometry/erhe_geometry/operation/*` | The geometry operations the nodes wrap (`doc/erhe/geometry.md`) |
| `src/erhe/geometry/erhe_geometry/shapes/*` | The shape generators the source nodes wrap |
| `src/erhe/primitive/erhe_primitive/primitive_builder.hpp` | Builds a `Buffer_mesh` from a `Geometry` for the output node |
| `src/erhe/scene/erhe_scene/mesh.hpp` | The scene mesh the output node produces |
| `src/editor/operations/operation_stack.hpp` | Undo stack, including `execute_now()` |

`src/editor/graph/` holds the older, simpler `Shader_graph` - a second consumer
of `erhe::graph`, unrelated to this feature despite the similar shape.

## Future work

- [plans/geometry_graph/evaluation_speed.md](../plans/geometry_graph/evaluation_speed.md) -
  faster evaluation, loading and tests, less memory.
- [plans/geometry_graph/geometry_nodes.md](../plans/geometry_graph/geometry_nodes.md) -
  the field system, further node types and curve geometry.
- [plans/geometry_graph/attribute_projection.md](../plans/geometry_graph/attribute_projection.md) -
  the attribute projection node.
- [plans/geometry_graph/openvdb_sdf.md](../plans/geometry_graph/openvdb_sdf.md) -
  the remaining SDF work.
- [plans/geometry_graph/sdf3d.md](../plans/geometry_graph/sdf3d.md) -
  analytic 3D SDF function nodes (the Material Maker sdf3d family).
- [plans/geometry_graph/nanovdb_preview.md](../plans/geometry_graph/nanovdb_preview.md) -
  the raymarched preview of a grid function (NanoVDB).
- [plans/geometry_graph/regions_tags_selections.md](../plans/geometry_graph/regions_tags_selections.md) -
  mesh report, 2D regions, facet tags and selections, modifier nodes.
- [plans/geometry_graph/creation_tools.md](../plans/geometry_graph/creation_tools.md) -
  the authoring tools the AI creations still lack.

### SDF function output

`sdf_function_output` ("SDF Function Output", category "SDF Function", every
build) has one 3D function input and a `name`. When an evaluation run
finishes, it publishes its input tree to its Graph Mesh under that name
(`Graph_mesh::get_sdf_function_output(name)`); a 2D input warns and
publishes nothing. Removing the node withdraws the publication, and undo
publishes it again. When the published tree of a name becomes another
object or none, the Graph Mesh queues `Graph_mesh_sdf_function_message
{graph_mesh, name}` (a rename sends one for each name). The tree is built
on the evaluation worker and published and read on the main thread. A Graph
Mesh in a scene's content library evaluates when it is loaded or edited,
whether or not a scene node uses it or the window is open.
`get_graph_meshes` (MCP) reports `sdf_function_outputs`,
`sdf_function_output_revision` and `baked_material` (the name of the
material of the bake, or empty). A Graph Mesh that enters a host (also by
undo) or whose rename is committed (also by undo) queues the message again
for each published name (`Graph_mesh::announce_sdf_function_outputs()`).

### Raymarched SDF shading

The lit raymarched SDF ("Viewport preview") leaves these for later:

- A texture mapping in place of the placeholder coordinate (the two local
  coordinates other than the dominant normal axis): triplanar blending or
  a mapping the graph gives; the texgen modes of a material on an SDF; the
  detail blend, layer and macro variation paths.
- One draw per shading model for a sink whose materials differ in BxDF
  model (now `material 0`'s model shades every id, with a warning).
- A material bound to a subtree instead of an id.
- The hover tint and the selection outline (stencil bit 7) of an SDF node, the
  occlusion test, the PVS bake, the overdraw count and the multiview
  (headset) pass.
- The SDF in the ray traced paths: DDGI, radiance cascades, the ray trace
  renderer, the lightmap baker.
- Casting into the maps of the distance technique and the tint maps of
  transparent shadows; blended and alpha-tested SDF materials.
- Extra-caster changes that forget only the shadow passes their bounds
  reach (a change now forgets every pass).
- SDF draws shaded clustered in every light mode.
- Lit program cache eviction (entries are never evicted; each topology
  edit times each drawn key adds one).
- A shadow receiver bound for SDF casters whose gradient is below 1
  (smooth blends; `doc/erhe/shader_variants.md` "SDF raymarch").
- Region scans (box and paint selection) and `Scene_id_capture` that
  resolve SDF ids.
- Runs not made yet: native Vulkan with validation (Linux, Windows) and
  OpenGL (Linux) of the `Sdf_*` GPU tests and the `lit`, `shadows` and
  `pick` groups.
