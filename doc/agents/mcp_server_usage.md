# erhe Editor MCP Server

Stability: mostly stable

The editor embeds an MCP (Model Context Protocol) server that exposes editor commands and scene/content-library queries over HTTP using JSON-RPC 2.0. The server starts automatically with the editor on `127.0.0.1:3743` ("erhe" on a phone keypad). The `ERHE_MCP_PORT` environment variable overrides the preferred port, and `ERHE_MCP_TOKEN_FILE` names the bearer-token file explicitly (default `~/.agents/erhe_mcp_token`; "Authentication" below). If the preferred port is already in use the server falls back to the next free port, scanning 20 successors (`[3743, 3763)` by default); the port it actually bound is logged as `MCP server: listening on 127.0.0.1:<port>`. The client scripts (`scripts/mcp_call.py`, `scripts/erhe_mcp.py`) also honor `ERHE_MCP_PORT` for their default port.

## Endpoints

| Method | Path | Description |
|--------|------|-------------|
| POST | `/mcp` | JSON-RPC 2.0 endpoint for MCP protocol |
| GET | `/health` | Readiness check: `200 {"status":"ok"}` once the main loop serves requests, `503 {"status":"starting"}` while the editor is still starting (the HTTP thread is up seconds before the first frame; a `tools/call` sent then expires) |

## Requests

The server checks every request before a tool sees it:

| Checked | Accepted | Otherwise |
|---|---|---|
| `Host` header | `127.0.0.1`, `localhost` or `[::1]`, with the port the server listens on | 403 |
| `Origin` header | none, or a loopback origin (any port) | 403 |
| `Content-Type` of a `POST` | `application/json` | 415 |
| Bearer token | "Authentication" | 401 |
| JSON text | at most 256 arrays and objects inside each other | error -32700 |
| Envelope | one JSON-RPC 2.0 object with `"jsonrpc": "2.0"`, a string `method` and a string, number or null `id` | error -32600 |
| `params`, `params.arguments` | objects, whose strings hold no NUL character | error -32602 |

`scripts/mcp_call.py` and MCP clients send these headers by themselves; curl needs `-H "Content-Type: application/json"`.
A client that reaches the server through a forwarded port with another number
names the port of the server in its `Host` header (`mcp_call.py --server-port`
or `ERHE_MCP_SERVER_PORT`; `scripts/quest_bench.py` sets it).

A client has 10 s to send a request and 30 s to take the reply. At most 128
connections are open; the server closes further ones. When the
editor exits, a request that waits is answered "the editor is closing" and
every connection ends within about a second.

Counts and sizes in tool arguments have the limits of the same value in the
UI or in the graph nodes (a mesh shape takes at most 1024 slices, a drag at
most 3600 frames); a value outside is refused with the range, before anything
changes.

### Authentication

Without a token file the server takes requests without a token. With one,
every `/mcp` request needs `Authorization: Bearer <token>`. The file is the one
`ERHE_MCP_TOKEN_FILE` names, else `~/.agents/erhe_mcp_token` when it exists. On
POSIX it has mode 0600 and belongs to the user. A file that cannot be used
(missing although it is named, another mode or owner, unreadable, empty, not a
regular file) keeps the server off, and the log says why ("MCP server: not
started, ...").

## Registering as an HTTP MCP server

The server is a spec-conformant MCP HTTP endpoint (request/response only, no
SSE stream), so MCP clients can register it directly and get native
`mcp__erhe__*` tools instead of driving raw HTTP. Verified end-to-end with
Claude Code 2026-08-22 (handshake, `tools/list`, native tool calls):

```bash
claude mcp add --transport http erhe http://127.0.0.1:3743/mcp
claude mcp list        # erhe: ... - Connected  (requires the editor to be running)
```

or equivalently in a project `.mcp.json`:

```json
{
  "mcpServers": {
    "erhe": {
      "type": "http",
      "url": "http://127.0.0.1:3743/mcp"
    }
  }
}
```

Caveats:

- **The server only exists while the editor runs.** A client session started
  before the editor shows the server as failed/disconnected; reconnect (in
  Claude Code: `/mcp`) or start a new session after launching the editor.
  `scripts/mcp_call.py` remains the right tool for scripted flows that
  launch the editor themselves.
- **Register a fixed port.** The registration pins one URL, but the editor's
  fallback scan may move the server off 3743 when the port is taken (e.g. a
  second editor). Set `ERHE_MCP_PORT` to give an instance a deterministic
  port, and verify identity with `get_server_info` (it reports pid + build
  timestamp). Its `tracy_connected` field reports whether the editor has an
  active Tracy capture connection, and `manual` what Help > Manual opens:
  `is_there`, the file `url` and `open_count` (an unattended run counts the
  request and starts no browser, `doc/editor/windows.md` "Help menu").
- **Bearer auth**: if `~/.agents/erhe_mcp_token` exists the server requires
  the token; add it to the registration:
  `claude mcp add --transport http erhe http://127.0.0.1:3743/mcp --header "Authorization: Bearer <token>"`.
- **The tool list is a startup snapshot.** The server does not send
  `tools/list_changed`, so tools added at runtime (registered editor
  commands) appear only after the client re-lists.

## MCP Methods

All requests are JSON-RPC 2.0 POST to `/mcp`.

### initialize

Handshake - returns server info and capabilities.

```bash
curl -X POST http://127.0.0.1:3743/mcp \
  -H "Content-Type: application/json" \
  -d '{"jsonrpc":"2.0","id":"1","method":"initialize"}'
```

### tools/list

List all available tools (query tools + editor commands).

```bash
curl -X POST http://127.0.0.1:3743/mcp \
  -H "Content-Type: application/json" \
  -d '{"jsonrpc":"2.0","id":"2","method":"tools/list"}'
```

### tools/call

Invoke a tool by name. All tools are queued for execution on the main editor thread (5-second timeout).

A tool that waits for the editor (a rendered frame, a GPU readback, a
background run) defers: its request is re-run on each frame's pass until it
can answer, while the main thread keeps rendering and serving other
requests. A request expires 5 s after its last progress. `get_geometry_graph`
is the geometry graph evaluation barrier: it defers while an evaluation run
(and the raymarch program compile it carries) is in flight, counts each such
pass as progress, and answers in the pass that finds every graph evaluated;
without worker contexts the run completes inside the request.

`batch` answers within one frame. It is refused as a whole, before its first
call runs, when one of its calls needs several frames (`wait_frames`, the input
gestures, the image and readback tools, a `drag_selection` or `physics_drag`
of more than one frame); make that call on its own.

An integer argument may be sent as a float with a whole value (`30.0`). An
integer outside the range of its argument - a negative id, index or count, a
number too large - is an error that names the argument and the range.

```bash
curl -X POST http://127.0.0.1:3743/mcp \
  -H "Content-Type: application/json" \
  -d '{"jsonrpc":"2.0","id":"3","method":"tools/call","params":{"name":"TOOL_NAME","arguments":{}}}'
```

## Query Tools

These tools query editor state and return structured JSON data.

### list_scenes

List all scenes with summary counts.

```bash
curl -X POST http://127.0.0.1:3743/mcp \
  -H "Content-Type: application/json" \
  -d '{"jsonrpc":"2.0","id":"1","method":"tools/call","params":{"name":"list_scenes","arguments":{}}}'
```

Returns: `{scenes: [{name, node_count, camera_count, light_count, material_count, unsaved_changes, terrain_open_problem}]}`
(`unsaved_changes`: `doc/editor/operations.md` "Unsaved changes";
`terrain_open_problem`: null, or the `container` that the open of the scene did
not read, or not all of, and the `reason`, `doc/editor/terrain.md` "Storage").
`open_scene` and `load_scene` only queue the open, so their caller reads it here.

### get_scene_nodes

List every prim of a scene's tree with its class, place and - for the prims
that have one - its transform.

```bash
curl -X POST http://127.0.0.1:3743/mcp \
  -H "Content-Type: application/json" \
  -d '{"jsonrpc":"2.0","id":"1","method":"tools/call","params":{"name":"get_scene_nodes","arguments":{"scene_name":"Default Scene"}}}'
```

Returns: `{nodes: [{name, id, type, parent, parent_id, locked, active, import_root, gltf_uid, tags}]}`,
each transformable prim additionally carrying `position`, `rotation_xyzw`,
`scale` and `world_from_node_hex` (its world matrix as 16 hexfloat strings,
column-major, for bit-exact comparisons). `type` is the prim's class name (`Xform`, `Mesh`, `Camera`,
`Light`, `Scope`, ...); a prim outside `Xformable` - a `Scope` - has no
transform, and the prims below it are listed with it as their `parent`.

### get_node_details

Get detailed info for a specific prim including world position, local transform, the prim's own class section, children, and selection state. A `Mesh` prim carries a `mesh` section (materials, primitive and vertex counts, world AABB, layer diagnostics), a `Camera` prim a `camera` section (`exposure`, `shadow_range`) and a `Light` prim a `light` section (`light_type`, `color`, `intensity`, `range`); the key is `null` on a prim of another class. A node placed by a brush carries a `brush_placement` section (`brush_name`, `brush_id`, `facet`, `corner`), null on every other node. A node carrying a rigid body carries a `physics` section (`motion_mode`, `is_trigger`, `gravity_factor`, `physics_material`, `collision_filter`, `collision_mesh`, `collision_shape`, and the live body's `mass`, `is_active` and damping), null on every other node. `joints` lists the `Joint` child prims that name this prim as their first frame node (`name`, `id`, `connected_node`, `joint_settings`, `enable_collision`, `constraint`). `composition_arcs` lists the composition arcs the prim carries, in authored order (doc/erhe/item.md, "Composition arcs"): each entry carries `source_path`, `name`, `prim_path` (the prim a USD `references` arc named, empty for a glTF prefab), `kind` (`reference` or `payload`) and `variant_selections` (`path`, `set`, `variant` per entry); it is empty on every prim that carries no arc. `parent` is the prim's parent in the tree and `transform_parent` the nearest transformable ancestor its world transform composes with (they differ when a `Scope` sits between them). A prim outside `Xformable` answers with its `type`, place and children alone. Every entry carries `active`: the effective `Item_flags::active` bit, false for an inactive prim and for everything below one (doc/erhe/usd_compatibility_design.md X2).

```bash
curl -X POST http://127.0.0.1:3743/mcp \
  -H "Content-Type: application/json" \
  -d '{"jsonrpc":"2.0","id":"1","method":"tools/call","params":{"name":"get_node_details","arguments":{"scene_name":"Default Scene","node_name":"Cube"}}}'
```

### get_scene_cameras

List all cameras in a scene.

```bash
curl -X POST http://127.0.0.1:3743/mcp \
  -H "Content-Type: application/json" \
  -d '{"jsonrpc":"2.0","id":"1","method":"tools/call","params":{"name":"get_scene_cameras","arguments":{"scene_name":"Default Scene"}}}'
```

Returns: `{cameras: [{name, node, exposure, shadow_range}]}`

### get_scene_lights

List all lights in a scene.

```bash
curl -X POST http://127.0.0.1:3743/mcp \
  -H "Content-Type: application/json" \
  -d '{"jsonrpc":"2.0","id":"1","method":"tools/call","params":{"name":"get_scene_lights","arguments":{"scene_name":"Default Scene"}}}'
```

Returns: `{lights: [{name, node, type, color, intensity, range, cast_shadow, muted, solo, shaded, shadow_mapped, ...}]}`.
`muted` / `solo` are the Light Mixer flags (doc/editor/light_mixer.md). `shaded` is false for a light
the last frame's light set left out (inactive, muted or not solo, or over the preset's light limits);
`shaded` and the shadow fields are absent before the scene's first rendered frame.

The shadow pass counts (`shadow_draw_list_entry_count` /
`shadow_draw_list_culled_count`): under the `gpu` culling classification with
GPU-generated shadow commands ([culling.md](../plans/culling.md) phase 6)
the CPU counts nothing, and the counts are the GPU count readback of an
earlier, retired frame (frames in flight late, laid out by that frame's
passes), named by the top-level `shadow_draw_list_counts_frame_index`; zero
before the first readback. Compare them with the `cpu` counts in steady
state; `get_cull_classification_check` compares the same frame's GPU and CPU
counts per job.

### get_cull_classification_check

The gate of the draw lists' GPU culling classification and GPU command
generation ([culling.md](../plans/culling.md) phases 5 and 6,
[draw_list_renderer.md](../erhe/draw_list_renderer.md) Q6 "GPU
classification", "GPU command generation"): the render phase of the next
frame the scene's draw lists classify on the GPU copies the frame's GPU mask
region, and the counts and commands its command generation wrote for the
shadow and color passes, to host memory and keeps the frame's CPU masks and what the
CPU command writer produces from them per job; once the frame retired, every
(entry, view) bit of every published draw list is compared, and per job
the GPU count and the commands up to it. A new request replaces an earlier
one. Errors when the device has no GPU path or the setting is cpu
(`set_culling_classification` `mode=gpu` first; the check then waits for the
first frame published with it, so both calls can go in one batch) and waits
a few frames. With level of detail selection active the check's frame is a
hysteresis restart point on both paths, in both `lod_cpu_selection` modes:
an entry inside a hysteresis band may take its fresh level there once, and
the reply's `lod_hysteresis_reset` (true) and
`lod_hysteresis_reset_frame_index` name that frame. A script asserting a
band hold runs its checks before and after the hold, not during it.

```bash
py -3 scripts/mcp_call.py get_cull_classification_check b64:<base64 of {"scene_name":"Bench Heavy"}>
```

Returns: `{scene, frame_index, entry_count, view_count, dispatch_count,
mismatch_count, gpu_time_ns, gpu_bounds_write_count, lists: [{list_index,
purpose, entry_count, mismatch_count, mismatches: [{entry, view, cpu,
gpu}]}]}`. `mismatch_count` 0 is the gate. `entry_count` counts the entries
of all lists, `view_count` the views of the frame's set (every view of the
frame, classified at once before the first draw), `dispatch_count` the
compute dispatches of the frame (1, or 0 for a scene without entries).
`gpu_time_ns` is the dispatch's `Gpu_timer` result, the latest completed
measurement; a dispatch that overlaps the previous work on the GPU measures
close to 0 (the timer counts work where it finishes).
With the PVS rule ([pvs.md](../editor/pvs.md)) both
mask sets carry it; `pvs_culled_cpu_count` and `pvs_culled_gpu_count` count
the bits it removed on each path (the CPU lanes' bits, the GPU's PVS culled
words) and `pvs_mismatch_count` the bits they disagree on (also in
`mismatch_count`).
The command generation adds `command_job_count` (one job per shadow view and
chunk of each drawn shadow list, and per color pass selection and chunk of
each color list the pass draws; 0 for a frame without either),
`command_color_job_count` (the color selections' jobs among them),
`command_count` (the commands the CPU writer produces over all jobs, the
drawn entries), `command_mismatch_count` (jobs whose GPU count or
commands differ; 0 is the gate), `command_gpu_time_ns` (the compaction's
`Gpu_timer` result), `command_views: [{view, cpu_drawn, gpu_drawn}]` (per
view the drawn entries over its jobs: what the CPU writer produces and the
GPU-written count) and `command_mismatches: [{job, view, list_index,
chunk_begin, cpu_count, gpu_count, command_mismatch_count}]` (the first few).
`get_draw_lists` reports `cull_classification` (what the last publish
recorded) and `gpu_bounds_write_count` (the list bounds ranges written to
the GPU bounds buffers; unchanged on an idle scene).

### get_light_cluster_check

The gate of the GPU light binning
([clustered_lights.md](../plans/clustered_lights.md) V2,
[scene_renderer.md](../erhe/scene_renderer.md) `Light_cluster_gpu_binner`):
the render phase of the first frame binned on the GPU whose render phase
starts after the request (at least one frame after the one being prepared)
bins every GPU-binned view's inputs on the CPU as well and copies the view's
GPU lists and overflow counters to host memory; once the frame retired,
every cluster's category counts and slots are compared. A new request
replaces an earlier one. Errors when the binning pipeline did not build,
the `light_cluster_binning` setting is cpu (`set_light_cluster_binning`
`mode=gpu` first) or no view was shaded clustered in the last frame (the
preset's `light_shading` is `loops`, or `automatic` with at most 16 active
lights; `set_graphics_preset` `light_shading=clustered` first); waits a few
frames.

```bash
py -3 scripts/mcp_call.py get_light_cluster_check
```

Returns: `{frame_index, view_count, mismatch_count, views: [{scene_view,
tiles_x, tiles_y, slices, cluster_count, binned_light_count, listed_count,
mismatch_count, cpu_overflow_count, gpu_overflow_count,
cpu_max_list_length, gpu_max_list_length, mismatches: [{cluster,
cpu_counts, gpu_counts, cpu_slots, gpu_slots, gpu_offset_wrong}]}]}`.
The gate is `mismatch_count` 0 with `view_count` >= 1 and `listed_count` > 0
in the views that matter (a scene without spot or point lights checks empty
lists). `mismatch_count` counts the clusters whose GPU list
differs, plus each view whose GPU overflow count or longest list differs
from the CPU's. `listed_count` is the list entries over all clusters.

### get_light_cluster_stats

The light cluster binning of each scene view (one shadow render node per
view; [clustered_lights.md](../plans/clustered_lights.md) C4, V6) as the
frame results of the last rendered frame carry it.

Returns: `{binning_setting, gpu_supported, light_shading, views:
[{scene_view, rendered_last_frame, light_shading, frame_index, binning, tiles_x, tiles_y,
slices, cluster_count, binned_light_count, capacity, overflow_cluster_count,
max_list_length, gpu_time_ns}]}`. With `gpu` binning `frame_index` names
the retired frame whose counters were read back (frames in flight earlier);
with `cpu` it is the frame itself. A view in loop mode or without a camera
reports the single-cluster grid (1 x 1 x 1). `overflow_cluster_count` > 0
also logs a warning in `editor.render`, once each time the count changes.
`gpu_time_ns` is the view's binning dispatch (`Gpu_timer` `Light cluster
binning <view>`, latest completed measurement).

### get_pvs_status

The scene's potentially visible set database
([pvs.md](../editor/pvs.md); `erhe::scene::Pvs_database`, stored as the
PVS item of the editor asset and named by a Scene item's
`ERHE_pvs` (`doc/erhe/gltf.md` "PVS items"); a scene save writes none).

Returns: `{scene_name, state, camera}`, `state` one of `absent` (no
database), `ready`, `stale`; `camera` is `{viewport, camera, position}` of
the first viewport showing the scene. With a database also `version,
scene_id, grid_origin, cell_size, cell_counts, cell_count, page_size,
page_dims, page_count, stored_pages, column_count, words_per_cell,
cells_with_pvs, bytes {columns, pages, bits, total}, bake {method,
face_resolution, tile_size, layer_count, face_fov, samples_per_face,
silhouette_tests, duration_seconds}`, and in `camera`: `cell` (`"outside"` outside the grid), `page`,
`local_cell`, `page_stored`, `has_pvs`, `pvs_size`. `bake` includes
`method` (`sampled` or `disocclusion`); `bits_hash` is the 64-bit FNV-1a of
the bits as 16 hex digits, equal for two equal bakes and across an Export
and its prepared run. The consumer ([pvs.md](../editor/pvs.md)):
`culling_enabled` (the `pvs_culling` setting), `frame_culling_active` (the
scene's draw lists published the last frame with the rule on: the setting on
and the database ready) and `views: [{view, tested, culled}]`, per viewport
of the scene drawn in the last rendered frame (`view` its settings key):
the entries the rule tested (inside the frustum, with bounds and a baked
column) and those it culled. `bits_hash` is computed once when the
database is made (`Pvs_database::get_bits_hash()`), the camera's `pvs_size`
reads the one cell.

`streaming` is the PVS page streaming ([draw_list_renderer.md](../erhe/draw_list_renderer.md)
Q6 "PVS resident set and page table"; `Draw_list_scene::get_pvs_streaming_status()`):
`active` (a residency exists), `resident_pages_setting` and
`stream_radius_pages` (the settings, `set_pvs_streaming`), `generation` (a
new one per database or settings change), `page_count`, `stored_pages`,
`words_per_page`, `capacity` (the resident page slots), `resident_pages`,
`max_resident_pages` (the most at once, never above `capacity`),
`slot_bytes`, `uploads` and `evictions` (since the residency was made),
`last_frame_index` with `last_frame_uploads` and `last_frame_evictions`,
`max_uploads_per_frame` (at most 1), `pending_requests`, `read_in_flight`,
`queued_uploads` (placed pages the render phase has not written yet),
`failed_pages`, `applied_uploads` (pages the render phase wrote into their
slots), the residency check `nonresident_views` and `nonresident_culled`
(views of a frame whose PVS rule read a cell whose page table slot did not
hold that page, and the entries they culled: 0 is the gate), and `views: [{view, active, last_frame, page_min,
page_max, wanted_pages, resident_pages, box_resident}]`, per view
registering a query box: its page box, the stored pages within the stream
radius of it and how many are resident, and whether every stored page the
box touches is resident (the rule can cull for the view). Settled after a
camera move: `box_resident`, `pending_requests` 0, no read in flight, no
queued uploads and `applied_uploads == uploads`.

```bash
python3 scripts/mcp_call.py get_pvs_status '{"scene_name":"Default Scene"}'
```

### pvs_bake, pvs_debug_face, get_pvs_bake_status, pvs_cancel, pvs_clear

The PVS bake (`Pvs_baker`, [renderers.md](../editor/renderers.md);
[pvs.md](../editor/pvs.md) "Bake"). `pvs_bake` starts a bake and returns at
once: it queues Bake World-Space Meshes first (stage `baking world-space
meshes`; the scene is read-only meanwhile, and `get_pvs_bake_status` is
answered during it), then bakes the cells on the world-space form over
frames (stage `baking cells`), sets the database on the scene when its last
cell is done and stores it as the PVS item of the scene's editor asset. It
is refused like an Export for a scene without a source file or export
settings; the grid fields of the reply are known once the cells start.

Arguments of `pvs_bake`: `scene_name`, `method` (`"sampled"`, the default,
or `"disocclusion"`), `cell_size`, `region_min` and `region_max` (both or
neither; they override the scene's `Scene_settings` `export_settings`
`pvs_cell_size` and `pvs_region_min` / `pvs_region_max` for this bake, and an unset region,
both corners zero, is the union of the static entries' world bounds; a
scene without export settings is refused),
`face_resolution` (512 sampled, 1024 disocclusion), `face_fov_degrees`
(120); sampled: `samples_per_cell` (9), `captures_in_flight` (8);
disocclusion: `layer_count` (64, at most 64), `tile_size` (8, a divisor of
`face_resolution`), `samples_per_face` (1; each further sample repeats the
face with a sub-pixel jitter of the projection), `silhouette_tests`
(false; rule 3 of [pvs.md](../plans/pvs.md) "Open"), `trace_cell`,
`trace_entries`, `trace_only` and `trace_face` (the bake trace below).
Mesh nodes the bake covers get a glTF uid when they have none. The
disocclusion method bakes one cell per frame (`capture_count` counts the
cells): it picks the cell's sample point (the first free one of the center
and the 26 points a quarter cell away; a cell without one gets no PVS),
renders six faces of `samples_per_face` depth passes each into the layered
buffer and runs the disocclusion passes, whose bounds vote forms the cell's
PVS: every entry whose world bounds reach into the cube [-z_near, z_near]^3
around the sample point or overlap a disoccluded chunk of a face's
90-degree core. For its duration the scene's database is the bake's column table (no
stored page: nothing is culled); an edit that stales it fails the bake,
and a bake that does not finish puts the previous database back.

The bake trace ([pvs.md](../editor/pvs.md) "Bake" 7): `pvs_bake` with
`trace_cell` (a cell index of the grid) and `trace_entries`
(`[[node_uid, primitive_index], ...]`); with `trace_only` true it bakes
only that cell of the grid. Given the full bake's region, cell size and
parameters, the traced cell gets the full bake's sample point and depth
range and reproduces the full bake's cell bit for bit (a region of only
that cell would not: its depth range differs). The trace
also runs the id pass and makes `get_pvs_bake_status` return `trace
{cell, sample_point, columns, faces}`: per traced column `in_cell_pvs`, and
per face and column the depth-pass `fragments`, the `samples` whose
`id_min` / `id_max` name it, `core_samples`, `disoccluded_samples`,
`in_column_words` (the cell's column words after this face),
`bounds_vote` (this face's vote alone), and the bounds' projection
(`near`, `in_face`, `rectangle`, `layers`, the middle `tile` and its
per-layer `tile_column {closed, disoccluded}`). `scripts/pvs_verify.py
--trace` buckets the misses with it. With `trace_face` (0..5) the bake also
copies that face's whole depth region to the host (256 MB at the
defaults), re-runs the face on the CPU with the silhouette tests on and
off, and returns `trace.diagnostics` (one line each): per traced entry
the first layer bit its chunk lacks, the windows of that layer whose cones
cover it without the tests, their rule 3 side decisions with the pixel
pair closest to a gap, and the surface at that pixel from the sample point
(raycast: mesh, primitive, double_sided, facing, cell corners behind its
plane).

`pvs_debug_face` shows the layered buffer of one face without a bake (from
the cell's sample point as the bake picks it, the center when it has no
free one; no disocclusion passes):
`scene_name`, `cell` (index in the grid `pvs_bake` with the same arguments
would use), `face` (0..5: +X -X +Y -Y +Z -Z), `layer`, `path` (prefix of
the two PNGs), and the grid and disocclusion arguments of `pvs_bake`. It
returns at once (status `running`, `debug_face` true); the job runs the
depth and id passes of that face once, reads `layer` back and writes
`<path>_depth.png` (the closest depth per pixel, black at the layer's front
depth to light gray at its back, white where the layer has no sample) and
`<path>_id.png` (`id_min` as a hashed color, black where empty), then puts
the scene's database back. When done, `get_pvs_bake_status` adds
`debug_cell`, `debug_face_index`, `debug_layer`, `debug_z_near`,
`debug_z_far`, `debug_layer_front`, `debug_layer_back`,
`debug_depth_entries` and `debug_id_entries` (entries the passes drew),
`debug_covered_pixels`, `debug_distinct_ids`, `debug_depth_path` and
`debug_id_path`.

`get_pvs_bake_status` returns `{state, scene_name, method, grid_origin,
cell_size, cell_counts, cell_count, column_count, cells_done, capture_count,
captures_done, unmatched_entries, cells_with_pvs,
seconds_elapsed, seconds_remaining, debug_face, error, stage}`, after a done
bake `pvs_item {key, made, bytes}` (the PVS item it stored; `made` false
when the editor asset held it), and for the
disocclusion method `sample_point_test` (false: some static entry has no
raytrace geometry and every cell samples from its center),
`cells_without_sample_point` and `gpu_ms {cell, depth_pass, id_pass,
tiles, layer_loop, map, vote}` (the latest measured cell: all its faces,
and its first face's passes; `id_pass` 0 outside a trace; kept after the
bake ends); `state` is `idle`,
`running`, `done`, `cancelled` or `failed` (`error` set). `pvs_bake`
replies with the same object plus the parameters used. `pvs_cancel` ends a
running bake (the scene keeps the database it had) and reports
`cancelled`. `pvs_clear` removes the scene's database.

```bash
python3 scripts/mcp_call.py pvs_bake '{"scene_name":"Default Scene","cell_size":2,"region_min":[-6,0.2,-1.5],"region_max":[6,4.2,6.5]}'
python3 scripts/mcp_call.py pvs_debug_face '{"scene_name":"Default Scene","cell_size":2,"region_min":[-6,0.2,-1.5],"region_max":[6,4.2,6.5],"cell":39,"face":5,"layer":41,"path":"logs/pvs_face"}'
python3 scripts/mcp_call.py get_pvs_bake_status '{}'
```

### get_pvs_cell

One cell of a scene's PVS database: `scene_name` and exactly one of `cell`
(index) or `position` [x, y, z] (inside the grid). Returns `{scene_name,
cell, coordinate, cell_min, cell_max, page, local_cell, page_stored,
has_pvs, pvs_size, columns}`, `columns` the cell's PVS as `[{node_uid,
node_name, primitive_index}]` (`node_name` of the live mesh with that uid,
`""` when none; empty for a cell without a PVS). With `all_columns` true
it also returns `all_columns`, every column of the database as `[{node_uid,
primitive_index}]` (the tracked entries; an entry without a column is
always kept).

```bash
python3 scripts/mcp_call.py get_pvs_cell '{"scene_name":"Default Scene","cell":0}'
```

### get_visible_entries

The set of mesh primitives seen from an explicit camera pose, the exact
from-point visibility a PVS must contain ([pvs.md](../editor/pvs.md)
"Verification"; design in [editor.md](../editor/editor.md) "Whole-image id
capture"). Renders the scene's id pass over a whole offscreen image and reads
it back; independent of the viewport windows; spans several frames like
`render_scene_image` and cannot run inside `batch`.

Arguments: `scene_name`, `position` [x, y, z], exactly one of `target`
[x, y, z] (with `up`, default [0, 1, 0]) and `orientation` [x, y, z, w] (the
camera looks down its local -Z), `fov_y_degrees` (60), `width` / `height`
(1024 x 1024, at most 8192), `near` (0.03), `far` (200), `scene_only` (true:
content layer only; false: also the rendertarget and bone layers, as the
viewport id pass).

Returns: `{scene_name, width, height, scene_only, camera, frame_index,
covered_pixels, unresolved_pixels, entry_count, entries}`, `entries` a list of
`{node_uid, node_name, primitive_index, mesh_name, pixels}` sorted by
`node_uid` then `primitive_index`; `node_uid` is the mesh node's glTF uid,
`""` for a node without one. `covered_pixels` counts the pixels with any id;
`unresolved_pixels` the ids that name no live mesh primitive (a mesh
destroyed while the capture was in flight).

```bash
python3 scripts/mcp_call.py get_visible_entries '{"scene_name":"Default Scene","position":[0,1.3,8],"orientation":[0,0,0,1]}'
```

### get_scene_materials

List all materials in a scene's content library.

A scene's content-library resources are prims of the scene's own tree
(`doc/erhe/usd_compatibility_design.md` U4), under the `Scope`s named for their kind
(`Materials`, `Textures`, `Brushes`, `Styles`, `Physics Materials`, ...), so
`get_scene_nodes` reports them with their class as `type` and the property
tools address them by `item_name`, `item_id` or path like any prim.
Any prim may be the child of any other prim: `create_scope` creates the
`Scope`s (folders) along a slash-separated `path` below any prim, and
`reparent_item` moves any prim - a node, a resource or a `Scope` - under any
prim, naming each by id, by a name that names exactly one prim, or by path.
Every `create_*` tool that makes a resource - `create_material`,
`create_style`, `create_physics_material`, `create_collision_filter`,
`create_physics_joint_settings`, `create_graph_texture`, `create_graph_mesh` -
takes an optional `parent_id` / `parent_name` (any prim; without one the
resource goes into its kind scope) and inserts through an
`Item_insert_remove_operation`, so it is undoable; `copy_library_item` is not.

```bash
curl -X POST http://127.0.0.1:3743/mcp \
  -H "Content-Type: application/json" \
  -d '{"jsonrpc":"2.0","id":"1","method":"tools/call","params":{"name":"get_scene_materials","arguments":{"scene_name":"Default Scene"}}}'
```

Returns: `{materials: [{name, base_color, metallic, roughness, emissive}]}`

### get_material_details

Get full material properties including texture presence flags.

```bash
curl -X POST http://127.0.0.1:3743/mcp \
  -H "Content-Type: application/json" \
  -d '{"jsonrpc":"2.0","id":"1","method":"tools/call","params":{"name":"get_material_details","arguments":{"scene_name":"Default Scene","material_name":"Gold"}}}'
```

Returns: `{name, base_color, opacity, roughness, metallic, reflectance, emissive, unlit, has_base_color_texture, ...}`

### get_scene_brushes

List all brushes in a scene's content library.

```bash
curl -X POST http://127.0.0.1:3743/mcp \
  -H "Content-Type: application/json" \
  -d '{"jsonrpc":"2.0","id":"1","method":"tools/call","params":{"name":"get_scene_brushes","arguments":{"scene_name":"Default Scene"}}}'
```

Returns: `{brushes: [{name, id, folder_path, geometry_state, vertex_count, facet_count, material, density, normal_style}]}` -
`material` is the name of the material a placed instance gets, or `null`;
`normal_style` is the token a USD `erhe:Brush:normal_style` attribute and the
glTF `ERHE_brushes` field are spelled with.
`folder_path` is the scope path below the `Brushes` scope, empty for a brush
directly under it.
`geometry_state` is `unprepared`, `queued`, `preparing`, `ready` or `failed`
(`doc/editor/brushes.md` G1). Brush geometry is prepared on demand, and this
query is a tier 2 consumer (G3): it asks the preparation queue for every
listed brush and returns at once, so `vertex_count` and `facet_count` carry
counts only for a brush that is already `ready` and are `null` otherwise.

### get_brush_geometry_states

Report the geometry state of a scene's palette brushes without preparing any
of them: per-state counts plus the state of each brush named in the optional
`brush_names` array (every brush of the palette when it is absent). This is
how a caller waits for a `request_brush_geometry` batch to finish.

```bash
curl -X POST http://127.0.0.1:3743/mcp \
  -H "Content-Type: application/json" \
  -d '{"jsonrpc":"2.0","id":"1","method":"tools/call","params":{"name":"get_brush_geometry_states","arguments":{"scene_name":"Default Scene"}}}'
```

### request_brush_geometry

Ask the preparation queue to build the geometry of a scene's palette brushes
on worker threads and return at once (tier 2). Takes the same `scene_name` and
optional `brush_names`, and returns the same counts as
`get_brush_geometry_states`, taken right after the requests were made; poll
`get_brush_geometry_states` until nothing is `queued` or `preparing`.

### get_scene_variants

List the variant sets a scene carries (doc/erhe/usd_compatibility_design.md X4): a
USD file's material-binding `variantSet`s become one entry each, and a glTF
file's `KHR_materials_variants` list one entry named `materials`, carried by
the prim the file's content sits under (the scene's root prim, whose path is
empty, for a scene opened from a file; the import root for an imported
asset).

```bash
curl -X POST http://127.0.0.1:3743/mcp \
  -H "Content-Type: application/json" \
  -d '{"jsonrpc":"2.0","id":"1","method":"tools/call","params":{"name":"get_scene_variants","arguments":{"scene_name":"variants"}}}'
```

Returns: `{scene_name, variant_sets: [{prim_path, set_name, selected,
variants: [{name, bindings: [{relative_path, material}]}],
unsupported_opinion_count}]}` - `prim_path` is the path of the prim carrying
the set, `relative_path` the path of the bound prim below it (empty for that
prim itself, and `<mesh path>#<primitive index>` for a primitive a file names
only by position, which is every glTF primitive), and `unsupported_opinion_count` how many opinions beyond
material bindings the file's variants authored, which this slice neither
applies nor writes back.

### get_viewports

Lists every viewport: each viewport window (the four view's four panes are
four windows) with `kind` `window`, and, when the OpenXR session runs, the
headset view with `kind` `headset` and `title` `headset`. The `title` is the
name the `viewport` argument of other tools takes.

Returns: `{viewports: [{kind, title, scene, camera, render_width,
render_height, msaa_sample_count, camera_path, camera_world_from_camera,
camera_projection_type, camera_fov_y, camera_fov_x, camera_z_near,
camera_z_far, ...}]}`. `render_width` / `render_height` are the size of the
image the viewport renders (a window's content render target; the headset's
per-view swapchain image). A window entry adds `x, y, width, height`, the
rectangle the image occupies in the editor window (top-left origin, the
pixel space of a `capture_screenshot` PNG and of the UI-driving tools), and
`has_shadow_node`, true while the window shows a scene. A
headset entry adds `active, view_count, multiview, views [{width, height}],
color_format`.

### get_viewport_size

The size of one viewport's image: `viewport` is a window title or
`headset` (default: the first viewport window).

Returns: `{viewport, kind, render_width, render_height, msaa_sample_count}`
plus `window_rect {x, y, width, height}` for a window, or `view_count,
multiview, views, color_format, active` for the headset. A build without
OpenXR refuses `headset` with that reason.

### set_overdraw_visualization

A viewport's overdraw visualization (`doc/plans/overdraw_visualization.md`):
`mode` (required: `off`, `shaded`, `rasterized` or `cost`), `viewport` (window
title, or `Headset` for the OpenXR headset view, multiview path only;
default: the first viewport window with a scene view), `max_count`
(the count shown white, default 8, kept per viewport). Not off, the
viewport's content passes count per pixel with the viewport's real
pipelines, draw order and draw-list / culling paths, and the viewport shows
the counts as a heat map with a legend. `shaded` counts the fragment shader
invocations the frame runs (after the early depth test); `rasterized` counts
every rasterized fragment, ignoring the depth test - the mode that shows what
occlusion and frustum culling remove. Refused with the reason on a device
without fragment stage buffer atomics.

`cost` (`doc/plans/shader_cost.md` B) counts as `shaded` but each fragment
adds its shader variant's static cost in `metric` (default: the selected
one; `load_shader_analytics` loads the costs and lists the metrics); the
heat map is a continuous ramp up to `max_value` (metric units; default four
fragments of the costliest recorded variant). A variant the analytics lack
weighs 0 (`get_overdraw_stats` `missing_variants`). In this mode
`get_overdraw_stats` reports `covered_pixels`, `max_weight` and
`max_value` (the costliest pixel, metric units) instead of the total, means
and histogram, which a 32-bit sum of weights overflows.

Returns: `{viewport, mode, max_count}`, plus `metric, metric_title,
weight_scale, max_value` for `cost`.

### get_overdraw_stats

The counts of the newest retired frame of a viewport whose overdraw
visualization is not off (`viewport` as above), a few frames behind the
current one: `{viewport, mode, counted_mode, valid, frame_index, width, height,
invocations_total, covered_pixels, mean_per_covered_pixel, mean_per_pixel,
max_count, histogram, histogram_last_bin}`. `histogram[n]` is the pixel
count with n invocations for n < `histogram_last_bin` (64); the last entry
holds every larger count. `valid` is false (with a `message`) until a counted
frame retired, and after the mode turned off. `counted_mode` is the mode
the reported frame counted with; after a mode change, wait until it equals
`mode`. With MSAA, the pixels a
triangle edge splits count once per covering triangle. For `Headset` the
counts cover both eyes: `height` is the eyes' rows together (2 x the eye
image height), view 1's rows after view 0's.
`scripts/overdraw_verify.py` checks the counts against stacked full-screen
rectangles.

### capture_fragment_invocations

Fragment shader invocations per render pipeline of the next rendered frame
(`doc/plans/shader_cost.md` A): pipeline statistics queries around every
pipeline bind range of every render pass, so every pipeline counts (scene
content, grid, sky, occlusion test, post-processing, ImGui) with the
frame's real shaders. The call returns once the captured frame retired.
Arguments: `top` (programs and pipelines listed, default 50, 0: all),
`include_defines` (each program's defines), `browser_directory` (where to
write `fragments.js`; default: the session's `--shader-variant-browser`
directory). Returns `{frame_id, total_invocations, range_count,
dropped_ranges, program_count, pipeline_count, programs, pipelines,
sidecar}`: per program (name and defines) `invocations`, `share`, `ranges`,
`pipelines` and `browser_id` (its `variants/<id>.html` in this session's
browser, null when the program was served from the SPIR-V cache); per
pipeline debug label and program `invocations`, `share`, `ranges`. The
counter may include helper invocations: on Intel the default scene's
`standard` invocations read 1.5 % above the overdraw shaded total of the
same frame. Only the frame's visible viewports render: a viewport window
hidden behind another tab of its dock draws nothing. Refused on a device
without pipeline statistics queries.

### load_shader_analytics

Loads the static shader costs the cost overdraw mode weighs by
(`doc/plans/shader_cost.md` B): `directory` names a shader variant browser
directory with `analytics.js` (`scripts/shader_analytics.py`); without it the
tool reports what is loaded. The editor option `--shader-analytics
<directory>` loads at startup; a desktop editor also analyzes every program
it builds in the background (doc/editor/shader_analytics.md), reported as
`service` (`queued`, `running`, `analyzed`, `failed`, the cores; null when
off; `--no-shader-analytics` turns it off). Returns `{loaded, directory, program_count,
metrics, selected_metric, missing_variants}`; `metrics` lists per metric the
loaded cores provide `metric` (the name `set_overdraw_visualization` takes),
`title`, `core`, `max_value` (the largest per-fragment value recorded) and
`weight_scale` (metric units per weight unit). Mali metrics are cycles
(`mali_cycles`, `mali_arithmetic_cycles`, `mali_texture_cycles`,
`mali_load_store_cycles`), PowerVR metrics the profiling compiler's
counters (`powervr_cycles`, `powervr_instructions`, `powervr_samples`,
`powervr_registers`). Programs match by name and variant defines, so the
browser must have recorded the variants the scene draws (a recording
records every program the session uses).

### analyze_shader_programs

The full offline compiler analysis of the programs this session built,
run in the editor (doc/editor/shader_analytics.md "Session programs"):
`analyze` `all` queues every program not analyzed yet, `listed` the
`program_ids`; the jobs run in background tasks, so call again without
`analyze` until `analyzed` counts them. Returns `compilers_ready`,
`program_count`, `analyzed`, `queued`, `programs` (`id`, `name`,
`analyzed`) and `listed` (`id`, `name`, `key`, `analysis` per core: the
`analytics.js` core block fields as `block` and the program's stage
summaries as `program`) for the `program_ids`.

### pick_at

Headless pick probe: arm the pointer at viewport pixel coordinates and run
the same hover update a real pointer runs. Reports every hover slot
(content / tool / brush / rendertarget / grid / bone) plus `nearest` - the
hit resolved by the same slot-ownership rule a viewport click uses (in bone
selection mode the bone slot replaces content, and a bone hit reports the
`joint` a click would select).

The id-render readback is asynchronous: the first call at a position returns
raytrace hits only (which never include deformed meshes: skinned or with a
wind response, `doc/editor/rendering.md` "ID renderer"). The armed position
keeps the id pass rendering there for a few frames, so call again shortly
after for the merged result that includes the id-picked meshes.

```bash
py -3 scripts/mcp_call.py pick_at b64:eyJ4IjogNjU2LCAieSI6IDI4Mn0=   # {"x": 656, "y": 282}
```

Arguments: `x`, `y` (viewport pixels, origin bottom-left), optional
`viewport` (window title from `get_viewports`; default: first viewport).

Returns: `{x, y, slots: [{slot, valid, mesh?, node?, joint?, grid?, position?, normal?, facet?}], nearest}`

### get_selection

Get currently selected items, and the active item: the one reference item of
the selection (doc/editor/active_item.md). The active item can be an item that
is no longer selected, which is why it is reported with its own `selected`
flag.

```bash
curl -X POST http://127.0.0.1:3743/mcp \
  -H "Content-Type: application/json" \
  -d '{"jsonrpc":"2.0","id":"1","method":"tools/call","params":{"name":"get_selection","arguments":{}}}'
```

Returns: `{items: [{name, type, id, scene_name?}], active_item?: {name, type, id, scene_name?, selected}, active_scene?, ...}`

### select_items

Select items by unique ID. Searches scene nodes, cameras, lights, materials, and brushes.
The last listed item becomes the active item; the optional `active` argument
(an id or a name / path) names another one of the listed items instead.

```bash
curl -X POST http://127.0.0.1:3743/mcp \
  -H "Content-Type: application/json" \
  -d '{"jsonrpc":"2.0","id":"1","method":"tools/call","params":{"name":"select_items","arguments":{"scene_name":"Default Scene","ids":[716,720]}}}'
```

Returns: `{selected_count, items: [{name, type, id}], active_item?: {name, type, id}}`

Pass an empty `ids` array to clear selection. Clearing the selection leaves the
active item as it is. All query responses include `id` fields for use with this tool.

### set_active_item

Make one item the active item: the single reference item commands act on. The
item does not have to be selected, and the selection is left unchanged. Takes
`scene_name` plus `id` or `path`.

```bash
curl -X POST http://127.0.0.1:3743/mcp \
  -H "Content-Type: application/json" \
  -d '{"jsonrpc":"2.0","id":"1","method":"tools/call","params":{"name":"set_active_item","arguments":{"scene_name":"Default Scene","path":"Cube"}}}'
```

Returns: `{active_item: {name, type, id, selected}}`

### attach_selection_to_active

The Operations window "Attach" button (Blender Ctrl-P): parent every node of
the command target selection other than the active node under the active node,
as one undoable compound operation. Takes no arguments; name the parent with
`set_active_item` first (or make it the last item of `select_items`). Nodes
that are ancestors of the active node are skipped.

```bash
curl -X POST http://127.0.0.1:3743/mcp   -H "Content-Type: application/json"   -d '{"jsonrpc":"2.0","id":"1","method":"tools/call","params":{"name":"attach_selection_to_active","arguments":{}}}'
```

Returns: `{queued, active_item: {name, type, id}}`

## Action Tools

### Saving scenes: save_scene, prepare_scene, get_save_status

The save tools (`save_scene`, `prepare_scene`, `save_scene_for_quest`, and
`save_container` of a container that is open as a scene) are asynchronous. The tool validates its arguments (unknown scene, a USD-backed
scene for an Export), queues the save and returns
the job at once: `{job_id, tool, scene_name, path, format, state: "pending",
saved: false, message}`. The save runs in the editor's scene save service,
as File > Save does (doc/editor/scene_serialization.md "Saving in the
background"): `running` once the queued operations have drained, on a worker
thread while the editor keeps rendering. While a save runs every tool except
`get_save_status`, `cancel_save`, `get_async_status`, `get_navigation_status`, `get_viewports`, `list_scenes`,
`capture_screenshot`, `inject_input_events` and the save tools themselves (with
`get_prepared_status` and `drop_prepared_items`) is refused with an error
naming the running save; `get_save_status` is answered by the server thread
directly from the job table. Poll `get_save_status {job_id}` until `state` is
`done` or `failed` before reading the file or issuing other tools.

`get_save_status {job_id}` returns that job: `state` is `pending`,
`running`, `done` or `failed`. A done job adds `saved: true`, `file_bytes`,
`save_ms` and, for a glTF save, `export_ms` and `prepared{prepared_count,
retained_count, skipped_count, skip_reasons, bvh_reused_count,
bvh_rebuilt_count, bvh_stored_count, bvh_none_count,
dropped_degenerate_triangles, preparation_ms}` and `sources{overwrote_sources,
rebound_primitive_count, detached_primitive_count, rebound_image_count}`
(a save onto the scene's own source file, doc/editor/scene_serialization.md
"Saving onto the source file"). `warning` says what the file is not as it should
be in, `unsaved_edits` which edits no file has although `saved` is true, and
`lost_content` (a list) what a USD file cannot hold
(doc/editor/operations.md "Unsaved changes"); an Export job is described with
`prepare_scene` below. A failed job carries `error` (a scene closed before its save ran, mesh or image data that cannot be read back, a write
failure; details in `logs/log.txt`). Without `job_id` the tool returns
`{jobs: [...]}`, the most recent 64 jobs.

`cancel_save {job_id}` cancels a job that has not started and a running Export,
bake or navigation build (doc/editor/scene_serialization.md "Cancelling"); the
job then ends `failed` with `cancelled: true`.

The file is written through a temporary file in the target directory and
replaces the target only once complete (`erhe::file::write_file_via_temp`),
so a save onto the scene's own source works and a failed save leaves the
old file untouched.

`save_scene` writes the scene in its own format (the scene persistence
path, File > Save Scene); `set_as_source` binds the scene to `path` once the
save succeeds.

`prepare_scene` (File > Export (Quest) / Export (PC); `target` `quest` or
`pc`) and `save_scene_for_quest` (`prepare_scene` with `target` `quest`)
run an Export into the scene's editor asset `<stem>.erhe_editor` and the
target's prepared asset `<stem>.<target>.erhe_prepared` beside the source
file (`path` names another prepared asset; `.erhe_prepared` is appended
when missing; doc/editor/prepared_assets.md "Export"). The prepared asset
is the only prepared format: the editor writes no `<scene name>_quest.glb`
/ `_pc.glb` any more (one written by an earlier build opens as a source,
doc/editor/scene_serialization.md "Save pipeline"). The Export reads the
scene's export settings (`Scene_settings` `export_settings`,
`doc/gltf_extensions/ERHE_scene.md`), its only settings input:
`export_settings`, `texture_supercompression` and `container` are not
arguments, and a call that names one is refused. A scene without export
settings, without a source file, or USD-backed is refused with a message
saying what to do (`doc/editor/prepared_assets.md` "Export settings").
Adding or changing them is `set_scene_settings` with an `export_settings`
object (fields merge over the scene's export settings, or over a copy of
the editor's defaults when it has none; `_version` optional):

```bash
py -3 scripts/mcp_call.py set_scene_settings '{"scene_name":"small","merge":true,"settings":{"_version":3,"export_settings":{"raytrace_bvh":false}}}'
```

With `bake_static_to_world_space` the Scene item holds the static meshes
under a "World Space" node against World-space mesh items, which the Export
makes when missing (`doc/editor/world_space_bake.md`). An export: the
scene's source binding and dirty state stay. Its job has `format:
"store"`, and a done job carries `path` (the prepared asset), `file_bytes`,
`save_ms` and `export{files[{source, editor_asset, role, depth, location,
counts}], target, editor_asset, prepared_asset, scene_key,
counts{<kind>{made, present, written}}, inline_primitive_count,
prepared_item_count, prepared_asset_bytes, ensure_ms, scene_ms, copy_ms}`
(doc/editor/prepared_assets.md "MCP"); an Export of an unchanged scene
reports `made` 0 for every kind, and `written` counts every item of the
prepared asset, which each Export writes anew. A running Export job also
carries `progress{stage, done, total}`, `stage` being `computing mesh
keys`, `making world-space mesh items`, `making mesh items`, `computing
texture keys`, `encoding basis texture items`, `making texture items`,
`writing scene item` or `copying items`.

`get_prepared_status` (`scene_name`; `target` `pc` (default) or `quest`; `path` as for
`prepare_scene`; `update`; `refresh`) answers at once with the last computed
status: `{scene_name, target, pending, stale, error, prepared_status{files[{source,
editor_asset, role, depth, location, editor_asset_bytes}], scene_name, target,
editor_asset, editor_asset_bytes, prepared_asset, prepared_asset_exists,
prepared_asset_bytes, prepared_item_count, scene_key, prepared_scene_key,
matches, mismatch, kinds{<kind>{present, missing, stored_count,
stored_bytes, unreferenced_count, unreferenced_bytes}},
inline_primitive_count, asked_key_count, computed_hash_count, drop,
dropped_count, bytes_before_drop, compute_ms}}` (doc/editor/prepared_assets.md
"Status"). An edit only marks it `stale`: pass `update: true` once, then poll
until `pending` is false (`prepared_status` is absent while it is true);
`refresh: true` also lists the stores again for a change another process made. `drop_prepared_items` (the same arguments plus `drop`:
`unreferenced`, `target`, `all` or `prepared_asset`) queues a status job of the
store container in the scene save service and returns its job at once; the
scene is read-only while it runs (a drop removes what it names; a drop changes
the scene's own editor asset only), a done job carries the `prepared_status`
measured after the drop, a running one `progress` with the extra stages
`checking items` and `dropping items`. Both are refused for a scene without a
source file, a USD-backed scene and a prepared run. While a status job the
editor queued on its own runs (the Scene key of a scene whose items are all
present), a request the read-only scene would refuse waits for it instead.

`load_scene` (and `open_scene`, which routes it there) opens a prepared
asset: its source when that file is readable, else a prepared run named
`<stem>.<target>`; the reply's `scene_name` names the scene that opens.
The format stamps are checked before the open is queued: a prepared asset
this build cannot run is refused with the error, and the reply's
`format_notices` list the stamps rebuilt in memory and another target
(doc/editor/prepared_assets.md "Format stamps"). For the prepared run `save_scene`, `prepare_scene`,
`save_scene_for_quest` and `export_gltf` return an error naming the
prepared asset (doc/editor/prepared_assets.md "Prepared run").

```bash
py -3 scripts/mcp_call.py prepare_scene '{"scene_name":"bistro_src.glb","target":"quest"}'
# -> {"job_id": 1, "state": "pending", "format": "store", ...}
py -3 scripts/mcp_call.py get_save_status '{"job_id":1}'
# -> {"job_id": 1, "state": "done", "path": ".../bistro_src.quest.erhe_prepared", "export": {...}, ...}
```

### bake_world_space_meshes

Mesh > Bake World-Space Meshes on a scene (`doc/editor/world_space_bake.md`):
a job of the scene save service that makes the scene's missing World-space
mesh items in its editor asset and then loads the scene's world-space form
from them; the node tree and the undo stack stay as they are. The scene's
export settings choose the instancing and the LOD request; it is refused as
Export is (no export settings, no source file, USD-backed, a prepared run),
and so is an `export_settings` argument. The reply is the job (poll
`get_save_status`); a done job carries `export{counts{world_mesh,
raytrace_bvh}, world_mesh_node_count, world_form_mesh_count, ensure_ms,
scene_ms}`. `get_world_space_meshes {scene_name}` then reports `baked`,
`admitted_count`, `valid_count`, `missing_count`, `scene_changed`,
`settings_changed` and `available` (a viewport, and `render_scene_image`
with `mesh_form: "world_space"`, can draw the world-space form). Moving a
baked node or editing its mesh makes it missing at the edit; the undo makes
it valid again.

```bash
py -3 scripts/mcp_call.py bake_world_space_meshes '{"scene_name":"bistro_lights_c"}'
# -> {"job_id": 3, "state": "pending", ...}
py -3 scripts/mcp_call.py get_world_space_meshes '{"scene_name":"bistro_lights_c"}'
# -> {"admitted_count": 2670, "valid_count": 2670, "missing_count": 0, "available": true, ...}
```

### character_create, game_play, game_stop, get_game_state, character_set_input, character_set_goal, get_character_state

Game characters and the scene's play state (`doc/editor/character_controller.md`
"Scene", "Play", "MCP"; `doc/editor/game.md`): `character_create {scene_name, name, position, yaw,
kind, settings}` inserts a character node (undoable, executed at once) with
`Character_settings` overrides and returns its `node_id`; `game_play
{scene_name, player_node_id}` gives every character a controller with the scripted driver
- the `player_node_id` character the player's driver, whose `Game.*` commands
(W A S D, Space, right drag) then take the input from the tools while the
follow camera drives a viewport camera - and `game_stop`
removes them and restores the character nodes' start poses, the dynamic
bodies' nodes and the camera, leaving every body without velocity (refused while a save, Export or
navigation build reads the scene), and
`get_game_state` reads `playing`, the counts, `step_count`,
`simulation_running` (the same as `playing`), `player_node_id`, `input_focus`,
the follow `camera` (position, target, boom length, whether the boom is
shortened, yaw, pitch) and the `round` of the collection game (`state` none,
playing or won, `score`, `pickup_count`, `pickups_left`, `caught_count`,
`start_position`, each pickup and each bot's goal). With a player,
`game_play` runs a round unless `round` is false (`doc/editor/game.md`
"Rules"). `game_play` is refused for a scene that is already playing. A script drives the
player with `key_press` and `mouse_drag` over the scene's viewport, the path
real input takes, or, with `game_play` `player_driver: "bot"`, with
`character_set_goal` on the player (`doc/editor/game.md` "MCP").
`character_set_input {node_id, move: [x, z], facing_yaw, speed_scale, jump}`
drives a playing character until the next call (one jump per `jump` true);
`character_set_goal {node_id, goal: [x, y, z]}` (or `{node_id, clear:
true}`) gives a playing bot (kind `bot`) a goal: its bot driver plans a path
on the scene's navigation mesh at the next fixed step and walks it
(`doc/editor/character_controller.md` "Bots");
`get_character_state {node_id}` reads its position, velocity, yaw, ground
state, normal and ground node, `grounded`, its `driver`, a bot's `bot`
state (`following`, `arrived`, `no_path` with its `failure`, `stuck`, the
path's corners, `plan_count`) and the fixed `step_count` since
play, which is what a script waits on. Every edit and save is
refused while a scene plays ("physics_play" below). Yaw is in radians, 0 facing -Z.
`scripts/character_verify.py` drives all of them.

```bash
python3 scripts/mcp_call.py character_create '{"scene_name":"Default Scene","position":[0,1,0],"settings":{"walk_speed":3}}'
# -> {"node_id": 1493, "kind": "player", "overrides": {"walk_speed": 3.0}, "settings": {...}, ...}
python3 scripts/mcp_call.py game_play '{"scene_name":"Default Scene"}'
python3 scripts/mcp_call.py character_set_input '{"node_id":1493,"move":[0,-1]}'
python3 scripts/mcp_call.py get_character_state '{"node_id":1493}'
# -> {"grounded": true, "ground_state": "on_ground", "horizontal_speed": 3.0, "step_count": 556, ...}
python3 scripts/mcp_call.py character_create '{"scene_name":"Default Scene","position":[2,0,0],"kind":"bot"}'
python3 scripts/mcp_call.py character_set_goal '{"node_id":1494,"goal":[2,0,-6]}'
python3 scripts/mcp_call.py get_character_state '{"node_id":1494}'
# -> {"driver": "bot", "bot": {"state": "following", "corner_index": 1, "remaining_length": 5.2, ...}, ...}
```

```bash
python3 scripts/mcp_call.py game_play '{"scene_name":"Default Scene","player_node_id":1493}'
python3 scripts/mcp_call.py key_press '{"key":"w","hold_frames":60}'
python3 scripts/mcp_call.py get_game_state '{"scene_name":"Default Scene"}'
# -> {"player_node_id": 1493, "input_focus": true, "camera": {"boom_length": 4.0, "shortened": false, ...},
#     "round": {"state": "playing", "score": 0, "pickups_left": 5, "caught_count": 0, ...}, ...}
python3 scripts/mcp_call.py game_play '{"scene_name":"Default Scene","player_node_id":1493,"player_driver":"bot"}'
python3 scripts/mcp_call.py character_set_goal '{"node_id":1493,"goal":[9,2,-13.8]}'
```

### navigation_set_seed, get_navigation_status, navigation_build, navigation_clear, get_navigation_mesh, navigation_set_visualization, navigation_paint

Navigation seeds and the navigation mesh (`doc/editor/navigation.md` "Seeds",
"Job", "MCP"): `navigation_set_seed {scene_name, node | node_id, seed}` marks
(`seed` true, the default) or unmarks a node as a seed with one undoable
operation and returns `{scene_name, node, id, uid, point, seed, changed}`.
`navigation_build {scene_name}` queues Build Navigation Mesh and returns the
job at once; poll `get_save_status {job_id}` (progress stages `reading
triangles`, `building tiles`, `flooding`) until it is `done` (with the
`navigation` status) or `failed` (`error` names the reason). It is refused for
a scene without export settings or without a seed. `get_navigation_status
{scene_name}` returns `available`, `pending` (a build queued or running, or an
Export's navigation stage running), `stale` and `stale_reasons`, the
totals, `tile_count`, `skipped_mesh_count`, `build_ms`, `build_count`,
`flood_count`, `built_seeds` (with each seed's polygon or reason), the
current `seeds` and `item` (`{key, made, bytes}` of the navigation mesh item in
the editor asset - `doc/editor/navigation.md` "Saving" - or null) and the
span tops a build with `keep_span_tops` kept (`span_tops_kept`,
`span_top_count` and the counts by area, `span_top_bytes`;
`doc/editor/navigation.md` "Span tops"); it is answered while a save or
build runs.
`get_navigation_mesh {scene_name, reachable_only, max_polygons}` returns the
bounds and the polygons (vertices, area, `area_type` walkable, steep or
blocked, reachable); `navigation_clear
{scene_name}` removes the mesh, its "Navigation Mesh" node and its item.
`navigation_paint {scene_name, area, points, radius}` paints the polygons
within `radius` (0 .. 50 m; 0: the polygon under the point) of each point
(scene root space) `walkable`, `blocked` or `steep` as one undoable stroke of
the Navigation Paint tool and returns `changed_polygon_count`, `recorded` and
the totals (`doc/editor/navigation.md` "Painting"); a build drops the paint.
`navigation_set_visualization {mode, depth_bias, span_tops, viewport}` sets
the viewports' Navigation Mesh mode (`off`, `reachable`, `all`), depth bias
(meters the polygons are drawn nearer to the camera, default 0.5) and
Navigation Span Tops toggle, any of them, and `render_scene_image` draws the
navigation mesh with `navigation_mesh` (`reachable` or `all`, default `off`),
the span tops with `navigation_span_tops` (default false) and
`navigation_depth_bias` (`doc/editor/navigation.md` "Visualization"). An unknown or
ambiguous scene or node name is an error. `scripts/navigation_verify.py`
drives all of them.

```bash
python3 scripts/mcp_call.py navigation_set_seed '{"scene_name":"Default Scene","node":"street seed"}'
python3 scripts/mcp_call.py navigation_build '{"scene_name":"Default Scene"}'
# -> {"job_id": 3, "state": "pending", ...}; then get_save_status {"job_id": 3}
python3 scripts/mcp_call.py get_navigation_status '{"scene_name":"Default Scene"}'
# -> {"available": true, "stale": false, "polygon_count": 47, "reachable_area": 318.7, "built_seeds": [{"node": "street seed", "result": {"found": true, "polygon": 19, ...}}], ...}
python3 scripts/mcp_call.py get_navigation_mesh '{"scene_name":"Default Scene","reachable_only":true,"max_polygons":10}'
python3 scripts/mcp_call.py navigation_paint '{"scene_name":"Default Scene","area":"blocked","points":[[2,0,3],[3,0,3]],"radius":0.5}'
# -> {"changed_polygon_count": 2, "recorded": true, "blocked_polygon_count": 2, "reachable_area": 301.2, ...}
python3 scripts/mcp_call.py render_scene_image '{"scene":"Default Scene","camera":{"eye":[0,30,0],"target":[0,0,0],"up":[0,0,-1]},"width":640,"height":640,"path":"logs/navigation_all.png","navigation_mesh":"all"}'
```

### create_node

Create an empty prim (undoable, inserted on the next editor frame).
`prim_type` selects the class: `Xform` (default; a transform with children) or
`Scope` (children only, no transform - what resources are gathered under). A
`Scope` accepts no `position`.

```bash
curl -X POST http://127.0.0.1:3743/mcp \
  -H "Content-Type: application/json" \
  -d '{"jsonrpc":"2.0","id":"1","method":"tools/call","params":{"name":"create_node","arguments":{"scene_name":"Default Scene","name":"Materials","prim_type":"Scope"}}}'
```

Returns: `{node_name, node_id, prim_type, parent, queued}` (plus `position` for
an `Xform`).

### place_brush

Place a brush instance in a scene at a given world position.

```bash
curl -X POST http://127.0.0.1:3743/mcp \
  -H "Content-Type: application/json" \
  -d '{"jsonrpc":"2.0","id":"1","method":"tools/call","params":{"name":"place_brush","arguments":{"scene_name":"Default Scene","brush_id":354,"position":[0,0.5,0],"material_name":"Gold","scale":1.0}}}'
```

Parameters:
- `scene_name` (required) - target scene
- `brush_id` (required) - brush ID from `get_scene_brushes`
- `position` (required) - `[x, y, z]` world position
- `material_name` (optional) - material name, defaults to first available
- `scale` (optional) - scale factor, default 1.0
- `motion_mode` (optional) - `"static"` or `"dynamic"` (default)

Returns: `{node_name, node_id, brush, material, position, scale}`

### create_skin

Build ONE rigidly skinned mesh out of mesh prims that are already in the scene
(undoable; the compound operation executes on the next editor frame). Each
entry of `parts` names a mesh prim and the joint node that drives every vertex
of that mesh: the part geometries are merged into a single `Geometry` with
their world transforms baked in, and each part's vertices get
`joint_indices_0 = (joint, 0, 0, 0)` and `joint_weights_0 = (1, 0, 0, 0)`. The
skin's joints are the distinct joint nodes in order of first appearance in
`parts`, its inverse bind matrices are the inverses of the joint world
transforms at the time of the call, and it names no skeleton (the transform
root is computed from the joints). The new mesh is built with the skinned
vertex format, so the GPU buffer carries the joint streams; the part mesh
prims are removed from the scene.

Rigid weights only - the weight paint tool authors smooth weights. Refuses a
part that carries no mesh, a part that is already skinned, an empty `parts`
array, an unknown id and a joint in another scene.

```bash
py -3 scripts/mcp_call.py create_skin b64:<base64 of {"scene_name":"Scene 1","name":"arm","parent_node_id":5535,"parts":[{"node_id":5540,"joint_node_id":5536},{"node_id":5545,"joint_node_id":5537}]}>
```

Parameters:
- `scene_name` (required) - target scene
- `parts` (required) - `[{node_id, joint_node_id}, ...]`, at least one
- `name` (optional) - name of the new mesh prim; the skin is `"<name> skin"`
- `parent_node_id` / `parent_node_name` (optional) - parent prim, default scene root
- `material` (optional) - material name, default the first part's material

Returns: `{node_name, node_id, skin_name, skin_id, joint_count, vertex_count,
material, joints: [{joint_index, node_name, node_id, vertex_count}], queued}`.

`get_node_details` reports `skinned`, and for a skinned mesh also `skin_name`,
`skin_id`, `joint_count` and the `joints` list.

### select_variant

Select one variant of one variant set: the chosen variant's material bindings
are assigned and the selection is recorded in the scene settings
(`Scene_settings.variant_selections`, saved with the scene), as ONE undoable
operation. Use `get_scene_variants` for the paths and names; an empty
`prim_path` names the scene's root prim.

```bash
py -3 scripts/mcp_call.py select_variant b64:<base64 of {"scene_name":"variants","prim_path":"World/Holder","set_name":"look","variant_name":"red"}>
```

Returns: `{queued, scene_name, prim_path, set_name, variant_name}`.

### physics_play, physics_stop, get_physics_play_state, resolve_physics_conflict

A scene's physics play (`doc/editor/physics.md` "Play"). `physics_play
{scene_name}` starts a play without a player; the scene simulates until it
stops. It is refused for a scene that is already playing and while
operations or loads are in flight, a value is being edited in a window, a level
kit parameter drag is held or a
PVS or lightmap bake runs, so wait for `get_async_status` after an edit. `physics_stop {scene_name, result}` takes `result` `keep` (the nodes stay
where the simulation put them, as one undo entry "Physics play") or `revert`
(every node back bit for bit, nothing recorded); a play with a player ends with
`revert` only. `get_physics_play_state {scene_name}` reads `scene_name`,
`state` (`stopped` or `playing`), `step_count`, `player_node_id` and `conflicts`; the
play and the stop return the same fields, `physics_stop` also `result` and
`changed_node_count`. A refusal is an error reply naming its cause. A play
wakes the scene's dynamic bodies, so it needs no `wake_physics_bodies`.

While any scene plays, only tools that read, drive input, select, look, or
belong to the play run: `physics_drag`, `drag_selection`, the character tools,
`animation_playback`, `advance_time`, `close_scene` and `request_exit` among
them. Every other tool, undo, redo, a save of any scene and an editor command
called by name is an error reply "<tool> of '<scene>' refused: the scene is
playing; stop or revert the play first" and changes nothing; stop the play
before the edit. `batch` is refused when any of its calls is. `drag_selection`
is refused before it moves a node, except for a drag of jointed dynamic bodies
alone, which pulls them and records nothing. `get_prepared_status` with `refresh` is
refused, and an `update` stays pending until the stop. `get_geometry_graph` replies `evaluation_held` true while
a graph waits for the stop. `frame_scene` is refused when it would create its
camera (`doc/editor/operations.md` "While a scene plays").

```bash
python3 scripts/mcp_call.py physics_play '{"scene_name":"Default Scene"}'
# -> {"scene_name": "Default Scene", "state": "playing", "step_count": 0, "player_node_id": null}
python3 scripts/mcp_call.py physics_stop '{"scene_name":"Default Scene","result":"keep"}'
# -> {..., "state": "stopped", "result": "keep", "changed_node_count": 3}
```

A scene with a node that is both animated and physics-bound does not play
(`doc/editor/physics.md` "Conflicts in loaded data"). `conflicts` lists each such node:
`node_id`, `node_name`, `bindings` (`rigid_body`, `character`, `pickup`),
`animated_nodes` (the node itself and the nodes above it whose channels move it,
each with its `animations`), `text`, and `remove_physics_refusal` and
`remove_channels_refusal`, null when that side can be removed.
`resolve_physics_conflict {scene_name, node_id | node_name, remove}` removes one
side as one undo entry: `remove` `physics` takes the node's body, character kind and
pickup off, `channels` the node's channels and the transform channels of the nodes
above it. It returns `scene_name`, `node_id`, `removed`, `queued` and the
`conflicts` that are left.

```bash
python3 scripts/mcp_call.py resolve_physics_conflict '{"scene_name":"robot.glb","node_name":"Arm","remove":"channels"}'
```

### get_scene_animations

Each channel entry carries `label` (the text of the Animation window's channel list: the target's name and the property qualified by its owner, as `Lamp Light.color`), `component_names` (`r g b a` for a color, `x y z w` otherwise, empty for a scalar) and `interpolation_modes` (the modes the channel's menu offers: `Step` alone for a bool, int, enumeration or integer vector).

### animation_playback

Play, pause, stop or seek the animation of one scene; every scene plays its own
(`doc/editor/editor.md` "Scene playback"). `scene_name` names the scene, the
default is the scene of the Animation window's target (`set_animation_target`).
`animation` names an animation to play and makes it the window's target, the
one of `scene_name` when several scenes hold the name. `source` `"sequence"` makes
the scene play its sequence instead (`get_scene_sequence`), any other `source` is an
animation's name; a change of the source stops the scene. `edit_clip` is the index
of the clip whose animation takes the keys while the sequence is the source, null for none;
an index is refused while an animation is the source.
When the sequence is the source, set its `loop` property. The transport accepts `looping` only for an animation preview. `autokey` is one mode for
the whole editor; the other arguments are the scene's. Times are seconds.
`set_animation_target` without `animation` clears the target and takes the
animation out of its scene's preview.

```bash
python3 scripts/mcp_call.py animation_playback '{"scene_name": "Default Scene", "action": "play", "looping": true}'
# -> {"scene": "Default Scene", "source": "animation", "sequence": null, "edit_clip": null, "edit_time": 0.0, "state": "playing", "animation": "Walk", "playing": true, "looping": true, "speed": 1.0, "time": 0.0, "start_time": 0.0, "end_time": 10.0, "autokey": "off"}
```

### get_scene_sequence, sequence_edit

`get_scene_sequence` replies the sequences of a scene, the one it names
(`scene_sequence`) with its tracks and clips, the lanes (per driven property the
clips that drive it) and the playback; `sequence` reads another one by name or id.
`timeline` is what the Timeline window shows of the sequence: `selected_clips`,
`time_min`, `time_max` and, while clips are dragged there, `drag` (`gesture`,
`clips`, `clip`, `snap_time`, `blocking_clip`), null for a sequence the window has not shown. With the
range and the rectangle of the item `timeline_ruler` (`get_imgui_items`) a time is a
pixel. In a short dock only the ruler is visible. Expand the dock and use
the `M` button of a track to find its row before pointing at a clip.
Every time is also given as a hexadecimal float, `start_hex` beside `start`.

`sequence_edit` is one undo entry per call: `create_sequence`, `add_track`,
`edit_track` (`name`, `muted`), `remove_track`, `place_clip`, `edit_clip`, `remove_clip` and `split_clip`.
`add_track` and `place_clip` make the sequence when the scene names none.
`edit_clip` applies all its values together, where `set_item_property` with
`sub_object` the index of the clip writes one. Put a clip at the `end` of the one
before it, or overlap clips only on different tracks and when they drive
different properties: any other overlap is refused, with the two clips named.

```bash
python3 scripts/mcp_call.py sequence_edit '{"scene_name": "Default Scene", "action": "place_clip", "animation": "Walk", "start": 0.0}'
python3 scripts/mcp_call.py sequence_edit '{"scene_name": "Default Scene", "action": "place_clip", "animation": "Run", "start": 2.0}'
python3 scripts/mcp_call.py animation_playback '{"scene_name": "Default Scene", "source": "sequence", "time": 1.5}'
```

### animation_create_key, animation_delete_key

Key any animatable property of any item of a scene into the edit target of that
scene: the animation it plays (`set_animation_target`, `animation_playback`
`animation`), or that of the edit clip of its sequence (`animation_playback`
`edit_clip`), in which `key_time` of the reply is the time of the key; the items of one
call are of one scene. The rules are in
`doc/editor/editor.md` "Keyframing". `items` lists names, paths or session ids (a
light, a camera, a material, the scene by its name) and defaults to the
selection; `properties` lists names as `get_item_properties` gives them and
defaults to `translation`, `rotation` and `scale`, which only nodes have. `time`
defaults to the playhead. `animation_create_key` makes and targets an animation
when the scene plays none; that and the keys are one undo entry, and after its undo
the scene has none again. `animation_delete_key` without `properties` takes the
keys of every channel of the items; the last key of a channel stays.

```bash
python3 scripts/mcp_call.py animation_create_key '{"scene_name": "Default Scene", "items": ["Key Light"], "properties": ["intensity"], "time": 0.0}'
# -> {"animation": "Animation", "items": [{"name": "Key Light", "id": 812, "properties": ["intensity"]}], "time": 0.0, "key_time": 0.0, "channels_created": 1, "channels": 1}
```

The value is the effective one: the pose while `animation_playback` shows one.
A new key shows its pose, so a scripted sequence stops the playback before it
sets the next value: `animation_playback {"action": "stop"}`, `set_item_property`,
`animation_create_key`. `set_item_property` writes the authored value and leaves
a shown pose as it is, so the value shows after the stop; a row of the
Properties window and `set_node_transform` adopt the pose of what they set
instead (`doc/editor/editor.md` "Adopting a pose"). A refusal is an error reply naming the item and the
cause, and nothing changes.

### set_graphics_settings

Set app-wide graphics settings that no graphics preset holds:
`headlight_when_unlit`, `sky_enabled`, `grid_visible` (booleans) and
`shader_variant_path` (`specialized_only`, `generic_then_specialized`,
`generic_only`, `backend_default`; `doc/erhe/shader_variants.md` "Resolution
paths"; the reply names the resolved path). They hold
for the rest of the editor run and none is written to `editor_settings.json`,
which keeps its stored `shader_variant_path`. A path takes effect at the next frame; a script that needs
the specialized variants built waits for `get_async_status`
`background_idle` (owner `shader_variants`), and one that compares images
selects `generic_only` or `specialized_only`. Returns the values in effect,
the path as requested, so `{}` queries them.

### set_graphics_preset

Set shadow fields of the graphics preset in effect, and the draw-list gate,
for the rest of the editor run: `shadow_filter`, `shadow_bias`,
`shadow_technique`, `shadow_cull_mode` (enum value names, e.g. `hard`,
`receiver_plane`, `distance`, `cull_back`), `shadow_tint` (boolean: the
transparent shadow tint maps), `shadow_depth_bits` (a requested
bit count, as in `graphics_presets.json`: any positive value, resolved by
`choose_shadow_depth_format()` to the nearest supported depth format,
preferring more bits), `shadow_resolution`, `point_shadow_resolution`,
`shadow_depth_bias_constant`, `shadow_depth_bias_slope`,
`shadow_bias_texel_scale`, `shadow_bias_origin_scale` (the minimum bias scales
of [shadows.md](../erhe/shadows.md) "Minimum bias", numbers >= 0),
`shadow_enable` (false: no shadow maps, every light unshadowed), the per
light type limits `directional_shadow_light_count`,
`directional_unshadowed_light_count`, `spot_shadow_light_count`,
`spot_unshadowed_light_count`, `point_shadow_light_count`,
`point_unshadowed_light_count` (integers >= 0; their total is clamped to the
renderer's `max_light_count`), `light_shading` (`loops` | `clustered` |
`automatic`: clustered shades every active light from per-fragment light
cluster lists and ignores the unshadowed counts; automatic, the default, is
clustered while the scene has more than 16 active lights, else loops;
[shader_variants.md](../erhe/shader_variants.md) "Light shading"), `specular_anti_aliasing` (`off` | `normal_kernel` |
`finite_difference`: the anisotropic BRDF's specular anti-aliasing,
[scene_renderer.md](../erhe/scene_renderer.md) "Specular anti-aliasing"),
`use_draw_lists`. Omitted arguments keep their values, so `{}` queries. The edited preset goes
through `Graphics_settings::apply_preset()`, the same apply as a Settings
window preset edit (limits clamp; the shadow maps are reconfigured on the next
frame, logged as `Reconfiguring N shadow render node(s) from preset ...`). The
change is session-only: neither `graphics_presets.json` nor
`editor_settings.json` is modified, and the next Settings window preset edit or
selection re-applies the stored preset. An unknown enum name or unsupported
value is an error and applies nothing.

```bash
py -3 scripts/mcp_call.py set_graphics_preset b64:<base64 of {"shadow_filter":"hard","shadow_depth_bias_constant":-4,"shadow_resolution":1024}>
```

Returns: every field above with the value in effect, plus `preset_name`,
`shadow_map_format` (the depth format the requested
`shadow_depth_bits` resolves to, e.g. `format_d32_sfloat` for 24 on a device
without a 24-bit format) and `shadow_depth_bits_axis` (that format's
`ERHE_SHADOW_DEPTH_BITS` variant value: 16 / 24 UNORM, 32 float).

### set_culling_classification

Set `Editor_settings_config::culling_classification` (the live setting, as
the Settings window's Culling Classification combo edits it; saved only by a
Settings window save): `mode` `cpu` or `gpu`
([culling.md](../plans/culling.md) phases 5 and 6; `gpu` classifies on
the GPU and generates the shadow passes' draw commands there). The next
frame's render
settings snapshot carries it to the draw lists' publish; a device without the
GPU path's capability keeps the CPU path (`get_draw_lists`
`cull_classification` reports what was published). Omit `mode` to query.

Returns: `{mode, gpu_supported}`.

### set_occlusion_culling

Set `Editor_settings_config::occlusion_culling` (the live setting, as the
Settings window's Occlusion Culling checkbox edits it; saved only by a
Settings window save): `enabled` true or false
([occlusion_culling.md](../plans/occlusion_culling.md)). With the `gpu`
culling classification on a device whose classifier supports the test
(fragment shader storage atomics), every viewport's "Occlusion test"
composition pass rasterizes the draw lists' entry boxes against the view's
opaque depth and marks the visible entries, and the next frame's
classification removes the entries it found hidden from the view's GPU
color commands (one frame of lag; a static view renders the same image).
Omit `enabled` to query.

Returns: `{enabled, classification, gpu_supported}`.

### set_pvs_culling

Set `Editor_settings_config::pvs_culling` (the live setting, as the Settings
window's PVS Culling checkbox edits it; saved only by a Settings window
save): `enabled` true or false ([pvs.md](../editor/pvs.md)). With a ready database, both culling classification paths
cull from each viewport's color view the baked entries whose bit is clear
in every grid cell holding a corner of the view's query box (the camera
position plus and minus `pvs_query_margin`, default 0.05 m; an orthographic
camera has none). An absent or stale database culls nothing; previews,
thumbnails, `render_scene_image`, the id pass, the shadow passes and the
headset get no PVS culling. Takes effect at the next frame's render settings
snapshot. Omit `enabled` to query. Counts: `get_pvs_status` `views`,
`get_composition_passes` `last_pvs_tested_count` / `last_pvs_culled_count`.

Returns: `{enabled, query_margin, classification}`.

### set_pvs_streaming

Set `Editor_settings_config::pvs_resident_pages` and
`pvs_stream_radius_pages` (the live settings, as the Settings window's PVS
Resident Pages and PVS Stream Radius entries edit them; saved only by a
Settings window save) and push them to every scene's draw lists at once
([draw_list_renderer.md](../erhe/draw_list_renderer.md) Q6 "PVS resident set and page table"): `resident_pages`
(1 to 65536, default 64) page slots hold PVS pages on the GPU and in the CPU
lanes' copy; `stream_radius_pages` (0 to 64, default 1) is the radius, in
pages, around a viewport camera's page that its query box registration
requests when the camera enters another page. A change remakes the resident
set (the pages stream in again, one per frame); a page without a slot reads
as everything visible. Omit both to query. Progress: `get_pvs_status`
`streaming`.

Returns: `{resident_pages, stream_radius_pages}`.
### set_content_draws

Set which content draws the composition passes make, by the blending class
of the primitive's material (`src/editor/renderers/content_draws.hpp`;
session only, never saved; the Settings window's Content Draws combo):
`mode` `all` or `opaque_only`. `opaque_only` leaves out the alpha-tested
content passes (`alpha_test` and `screen_door` materials, the draws whose
fragment shader discards) and the translucent content passes (`alpha_blend`
and the other blended modes) in every view, viewports and the headset, to
measure what those draws cost. Shadow passes draw opaque casters only in
both modes. Takes effect at the next frame's render settings snapshot. Omit
`mode` to query. `scripts/content_draws_verify.py` checks it with the
rasterized overdraw count.

Returns: `{mode}`.

### set_viewport_style

Set the Visual Style toggles of every viewport scene view, as the toolbar
Visual Style popup's checkboxes do: `style` `not_selected` (default) or
`selected`, and any of `polygon_fill`, `edge_lines`, `corner_points`,
`polygon_centroids`, `solid_wireframe` (booleans; omitted keeps the value),
and `line_color` (`[r, g, b, a]`) and `line_width` (non-zero; negative is a
constant width in logical pixels; the color components in [0, 1], all
finite, or nothing is applied), the style's edge line appearance (the
Settings window's Default / Selection Style Appearance; omitted keeps it).
They are editor-global, not per viewport, and persisted like a Settings
window edit (`editor_settings.json`; an `ERHE_AI_DRIVER` run writes no
configuration). Turning on a mode only
a full mesh build provides queues the on-demand full build of every prepared
primitive in every scene (doc/editor/async_asset_loading.md "Prepared mesh
data"), exactly as the checkbox does; wait for `get_async_status` idle before
capturing. `render_scene_image` draws no content edge lines; capture them with
`capture_screenshot` of a viewport.

Returns: `{style, polygon_fill, edge_lines, corner_points, polygon_centroids, solid_wireframe, line_color, line_width, full_builds_queued}`.

### set_viewport_mesh_form

Choose the form every viewport scene view of `scene_name` draws, as the
viewport toolbar combo does (doc/editor/world_space_bake.md "Two forms"):
`mesh_form` `source` or `world_space`. A view that asks for the world-space
form while it is unavailable draws source meshes until it is available. PVS
culling applies in the views that draw the form the scene's PVS was baked on
(`get_pvs_status` `form`; doc/editor/pvs.md D5).

Returns: `{scene_name, mesh_form, views, world_space_form_available}`.

### set_headset_scene

Home the global tools (Hud, Hotbar and, under OpenXR, the headset view) in
the open scene `scene_name`, so the headset renders that scene; the same as
the headset window's scene combo (`doc/editor/tools.md` "Headset scene").
The move is queued and completes on a following frame; the log line
`Global tools homed in scene '<name>'` marks it. Closing the scene the tools
are homed in (`close_scene`) moves them to the most recently opened
remaining scene without this call. On Quest, the headset passes'
`last_mesh_count` in `get_composition_passes` and the `XR multiview` timer
in `get_gpu_timers` show which scene the headset renders.

Returns: `{queued, scene_name}`; an error when no scene has that name.

### set_headlamp

Enable (`enabled` true) or disable the OpenXR headset's headlamp, the spot
light on the headset camera (`doc/editor/tools.md` "Headlamp"); the same as
the Scene Control window's headlamp button. It starts disabled. Omit
`enabled` to read the state.

Returns: `{enabled, cast_shadow}`; an error without an OpenXR headset.

### get_occlusion_check

The gate of the raster occlusion test: the next frame with occlusion views
keeps its CPU masks and entry identities; once the frame retired and the
frame reusing its slot decoded its occlusion words, the call returns per
occlusion view `bounded_in_frustum` (CPU masks), `tested`, `visible`,
`occluded`, `untested` (marked visible without a test), `near_plane` (boxes
reaching the near plane), `near_plane_occluded` (0 is the gate), `culled`
(entries that frame's classification removed because the frame before it
found them occluded) and
`first_occluded` `[{list_index, entry_index, name}]` (up to 16). Errors
unless `culling_classification` is `gpu` and `occlusion_culling` is on, on
a device with the test. `scripts/occlusion_wall_check.py` builds a wall with
boxes behind and in front of it, then a box around the camera, in a running
editor and checks the result. `get_cull_classification_check` reports
`occlusion_culled_count` and compares the masks with the culled bits added
back.

```bash
python3 scripts/mcp_call.py get_occlusion_check '{"scene_name":"Default Scene"}'
```

Returns: `{scene, frame_index, entry_count, view_count, views: [{view,
scene_view, bounded_in_frustum, tested, visible, occluded, untested,
culled, near_plane, near_plane_occluded, first_occluded}]}`. The counts of
the same test are also in `get_composition_passes` (`last_occlusion_*` of the
"Occlusion test" pass); they are decoded only for frames a
`get_occlusion_check` recorded, so they update only when a check runs
(`last_occlusion_counts_frame_index` names the frame, 0 before the first).

### set_light_cluster_binning

Set `Editor_settings_config::light_cluster_binning` (the live setting, as the
Settings window's Light Cluster Binning combo edits it; saved only by a
Settings window save): `mode` `gpu` (default; a compute pass per clustered
view, `res/shaders/light_cluster_bin.comp`) or `cpu` (the CPU binner on the
render thread) ([clustered_lights.md](../plans/clustered_lights.md) C4). The
next frame's render settings snapshot carries it to the shadow render
nodes; a device whose binning pipeline did not build bins on the CPU. Both
modes produce the same lists. Omit `mode` to query.

Returns: `{mode, gpu_supported}`.

### set_shadow_map_cache_enabled

Session-only switch of the shadow map cache
(`App_settings::shadow_map_cache_session`, default on; `doc/erhe/shadows.md`
"Shadow map cache"): `enabled` false draws every shadow pass every frame.
`get_scene_lights` reports per shadow-mapped light the passes the last
rendered frame kept: `shadow_cached` (2D layer, 0 / 1) and
`shadow_cube_cached_faces` (point cube, bit f = face f), and how often the
cache's owner has drawn each pass since the cache was created (cumulative):
`shadow_draw_count` (2D layer) and `shadow_cube_face_draw_counts` (six
counts, +X -X +Y -Y +Z -Z). A count that moved between two queries was
redrawn in between, whichever frames the queries read.
`scripts/shadow_map_cache_check.py` compares captures with it on and off.

Returns: `{enabled}`.

### set_shadow_fit_cache_enabled

Session-only switch of the shadow fit cache
(`App_settings::shadow_fit_cache_session`, default on; `doc/erhe/shadows.md`
"Shadow fit cache"): `enabled` false computes every shadow-mapped light's
caster-derived limits every frame. `get_scene_lights` reports per light
whether the last rendered frame reused them (`shadow_fit_reused`) and which
computation they are (`shadow_fit_serial`: equal in two queries means the
light was not refitted in between).
`scripts/shadow_map_cache_check.py` compares captures with it on and off.

Returns: `{enabled}`.

### set_shadow_maps_frozen

Measurement switch, session-only (`App_settings::shadow_maps_frozen_session`,
carried to the render phase by `Render_settings::shadow_maps_frozen`): with
`frozen` true the shadow render nodes record no shadow pass and the maps
keep what the last drawn frame left in them, while the light projections are
still fitted and published every frame. A run then measures what a perfect
shadow map cache would save (GPU time, render-thread time, cadence); the
shadows go stale if lights or casters move. `scripts/bistro_frame_bench.py
--mcp-before-settle 'set_shadow_maps_frozen={"frozen": true}'` measures
Bistro with it.

Returns: `{frozen}`.

### instantiate_prefab / reload_prefab / get_prefabs / set_prefab_template_property

`instantiate_prefab` places a prefab (a glTF file, or a USD file at a prim) into a scene as a carrier prim recording the composition arc, with the template's content cloned below it; `reload_prefab` re-reads a prefab's file and refreshes every instance, keeping their overrides; `get_prefabs` lists the loaded templates. `set_prefab_template_property` sets (or, with a null value, clears) a local value on an item INSIDE a template - `source_path`, optional `prim_path`, `item_path` (the M1 path below the template root), `property`, `value` - which no scene lookup reaches otherwise; every instance reads the change live through its reference layer. It is not undoable, like `reload_prefab`. An item inside an instance is edited with `set_item_property` (a local value there is an override; a null value clears it and exposes the template's value) and reports `"source": "reference"` in `get_item_properties` for what the template supplies.

### get_item_properties

Lists the registered properties of one item. Beside the erhe value source
(`source`, `local`, `default`, `inherits`, `style`) each property of the item
carries `origin`, the same value's provenance in the terms of the file the
scene was opened from (`doc/erhe/usd_compatibility_design.md` X5, whose table in
`doc/erhe/usd_compatibility.md` says what each source reports):

- `layer` - the file the value is authored in, or `session` for a scene that
  has no file yet;
- `prim_path` - the prim path in that layer that authors it (an override
  inside a reference instance reports the `over`'s collapsed path);
- `arc` - `none`, `root layer`, `reference`, `payload` or `inherits`;
- `arc_target` - the arc's `<file></prim>` target, or the class prim of a
  style;
- `authored_as` - the attribute a save spells the value as
  (`erhe:Material:roughness`, `surface.inputs:diffuseColor`, `xformOp:*`, or
  `properties["Owner.name"]` for a glTF-backed scene).

The properties of a sub-object (a mesh primitive) carry no `origin`: no file
spells a sub-object as a prim of its own.

### lock_items / unlock_items

Lock or unlock items by ID. Locked items (`lock_edit` flag) cannot be deleted or have properties edited.

```bash
curl -X POST http://127.0.0.1:3743/mcp \
  -H "Content-Type: application/json" \
  -d '{"jsonrpc":"2.0","id":"1","method":"tools/call","params":{"name":"lock_items","arguments":{"scene_name":"Default Scene","ids":[506]}}}'
```

### add_tags / remove_tags

Add or remove string tags on items by ID.

```bash
curl -X POST http://127.0.0.1:3743/mcp \
  -H "Content-Type: application/json" \
  -d '{"jsonrpc":"2.0","id":"1","method":"tools/call","params":{"name":"add_tags","arguments":{"scene_name":"Default Scene","ids":[506],"tags":["important"]}}}'
```

### get_undo_redo_stack

Get the undo/redo operation history.

```bash
curl -X POST http://127.0.0.1:3743/mcp \
  -H "Content-Type: application/json" \
  -d '{"jsonrpc":"2.0","id":"1","method":"tools/call","params":{"name":"get_undo_redo_stack","arguments":{}}}'
```

Returns: `{undo: [{description, error?}], redo: [{description, error?}], can_undo, can_redo}`

### get_async_status

Get pending/running async operation counts. The scene is settled only when
`pending`, `running`, `queued_operations`, `pending_scene_commits` and
`asset_loads` are all 0. `held_operations` counts the results of background work
that wait for the end of every play (`doc/editor/operations.md` "While a scene
plays"): they cannot change a scene before that, so they keep neither `idle`
false nor another scene from playing. `queued_operations` holds the operations
that run in the next frame, or after a save or a live edit, and not the held
ones; after the last `physics_stop` the held operations become queued ones, so
wait for `idle` there. `texture_encodes` counts the texture graphs whose
compressed bakes are being encoded by background jobs, or wait for them
(`doc/editor/graph_texture.md` "Encode jobs"); `idle` is false while it is not 0.

```bash
curl -X POST http://127.0.0.1:3743/mcp \
  -H "Content-Type: application/json" \
  -d '{"jsonrpc":"2.0","id":"1","method":"tools/call","params":{"name":"get_async_status","arguments":{}}}'
```

Returns: `{pending, running, queued_operations, pending_scene_commits, asset_loads, texture_encodes, idle, failed_loads, refusal_notice, lightmap_prepare?, background, background_idle}`.
`failed_loads` lists the most recent failed asset loads as `{path, error}`
(`doc/editor/async_asset_loading.md` "Failed loads"); `reset_editor_state`
clears it. `refusal_notice` is the last refusal that the status bar shows,
also of a geometry tool that replied `queued` before its operation ran; the
next key or mouse press clears it, else it stays, so it can be older than the
last call. `background` reports each owner of background work
(`brush_geometry`, `scene_payload_release`, `asset_browser`,
`kit_thumbnails`, `texture_file_loader`, `lightmap_streamer`,
`terrain_texture_coordinates`, `pvs_page_streamer`, `shader_variants` (the
background builds of specialized shader variants, `doc/erhe/shader_variants.md`
"Editor wiring"), and `shader_analytics` and `shader_session_programs` when
the session analyzes shaders) as `{queued, running, ready}`, `ready`
being results waiting to be applied on the main thread;
`background_idle` is true when every owner reports 0 for all three.
Background work is not part of `idle`: a script that needs it finished
waits for `background_idle` too (`doc/editor/editor.md` "Worker executors").

### get_shader_variants

The shader variant cache (`doc/erhe/shader_variants.md` "Observation").
Arguments, all optional: `state` (list only the entries in this state:
`unbuilt`, `queued`, `building`, `built`, `published`, `failed`), `limit`
(most entries, and most generics, listed; default 100) and `describe` (the
full define list of each listed key; default false).

Returns `{shader_variant_path, counts, entry_count, entries, generic_count,
generics, axes}`:

- `counts`: `{queued, building, built, published, failed, generic, stand_in}`.
- `entries`, sorted by `key_hash`: `{key_hash, generic_key_hash, state, path,
  need, used_frame, build_ms}`. `generic_key_hash` is null for an entry
  without a generic shader, `path` the shader its draws use (`specialized`,
  `generic`, `error`, `none`), `need` `visible`, `scene`, `library` or `none`,
  `used_frame` the latest frame a draw of its generic shader or a per-frame
  resolution stamped (null: never; `specialized_only` stamps nothing): two
  calls around a render name the entries it drew. `entry_count` counts the
  entries matching `state`, before `limit`.
- `generics`, sorted by `key_hash`: `{key_hash, built, variant_count,
  pipeline_uses}`, a pipeline use being `{pipeline, blend, hash}`: `blend`
  `any` (the base pipeline fixes the blend state), `unblended` (opaque and
  alpha-tested keys) or `blended` (translucent keys). `state` does not filter
  them.
- `axes`: every variant axis, `{name, type, class, value_count}`, `type`
  `bool` or `int`, `class` `compile_time`, `primitive` or `environment`,
  `value_count` 0 for a count axis.

The call joins the render phase in flight. To wait for the background builds,
poll `get_async_status` until the owner `shader_variants` is at rest.

### get_executor_status

The editor's two executors and the owners of background work
(`doc/editor/editor.md` "Worker executors"); the Frame Pacing window's
"Workers" section shows the same. `executors` holds one object per
executor: `role` (`foreground`, `background`), `name` (the worker thread
name prefix), `worker_count`, `configured_thread_count` (the
`threading.thread_count` or `threading.background_thread_count` setting the
executor was made with; 0 or less is one worker per hardware thread),
`requested_priority` (`normal`, `lowered`), `priority_applied_workers` (the
workers on which the requested priority is in effect),
`read_back_priorities` (the distinct values read back on the workers: nice
on Linux and Android, `qos_class_t` on macOS, `GetThreadPriority()` on
Windows), `busy_workers` (workers not parked, read now) and `topologies`
(task graphs running). `background` and `background_idle` are those of
`get_async_status`. No arguments.

### get_frame_ticks

The main loop's recent ticks, for wall-clock frame time measurements
(`scripts/worker_executors_bench.py`). The editor records every tick in a
ring of the newest 8192 (`Frame_tick_history`, written at the end of
`frame()` with no allocation): its sequence number (1 for the first
main-loop tick), its end in seconds since the editor process started, its
duration in milliseconds (`start_frame()` begin to `frame()` end, the loop
period of the "Phase timing" line's `full tick`) and whether
`App_context::is_scene_load_in_flight()`, the predicate of
`get_async_status` `idle`, read idle at its end. It also records two terms
of "Phase timing" (`doc/editor/editor.md`): `main_ms`, the tick's M1 + M2 +
M3, and `render_ms`, R of the frame whose render phase was joined during the
tick (with frame pipelining the previous frame's; 0 when none was joined).
Arguments: `after_tick`
(default 0: from the oldest tick in the ring) and `max_count` (default
2000, at most 8192). A client that passes the previous reply's
`latest_tick` as `after_tick` collects a gap-free series; one call a frame
keeps up with any frame rate.

Returns: `{oldest_tick, latest_tick, now_s, scene_idle, columns, ticks}`,
`columns` being
`["tick", "end_s", "duration_ms", "scene_idle", "main_ms", "render_ms"]` and each
entry of `ticks` an array in that order (`scene_idle` 1 or 0). An
`oldest_tick` above `after_tick + 1` means ticks in between were
overwritten. The ticks measure wall time only on the wall clock: under
`ERHE_DETERMINISTIC_CLOCK=1` the durations are still wall time, but the
editor's time-dependent work no longer follows them.

### generate_lods / get_lod_info

Mesh level of detail on request (`doc/erhe/meshoptimizer_integration.md`
"Level of detail"). `generate_lods` takes `scene_name` and `node_ids`, or
`node_id` / `node_name`, of mesh nodes, or `scope: "scene"` (every mesh of
the scene's content layer; the default scope `items` takes the node
arguments), plus either `settings` (the
`Lod_settings` fields: `level_count`, `ratio`, `attributes`
`positions_only` / `normals_and_colors`, `normal_weight`, `color_weight`,
`border` `free` / `locked`, `seams` `keep` / `permissive`, `fallback` `none`
/ `sloppy`, `normal_merge_angle`; omitted fields take the defaults) or
`clear: true`. It sets the request on every distinct primitive of the meshes
and queues the rebuild of their optimized variants. A save
(`save_scene`) stores the chains that exist and generates none (an Export
generates chains with the export settings `lod` for primitives without one),
so a scene to profile with LODs everywhere takes `scope: "scene"` first. Returns
`{mode, scope, settings,
mesh_count, primitive_count, queued_count, task_count, unchanged_count,
held_count, not_optimized_count}`; poll `get_async_status` until `idle`.

`get_lod_info` takes `scene_name` and `node_id` / `node_name`. Returns
`{node, node_id, lod, draw_lists, primitives}`. `lod` is the mesh's
effective `Lod` record `{mode, forced_level, bias, min_level, max_level,
level}` (`erhe::scene::resolve_lod`; `level` is the forced level before the
chain clamp). `draw_lists` (null without draw lists) is `{registered, lod,
entries}`: the record the draw lists hold and, per entry, `{mesh_primitive_index,
purpose, variant, first_index, index_count, triangle_count, level}`, where
`level` is the chain level whose range the entry copied at registration (-1
when none matches). Per primitive `{primitive_index, name, prepared,
has_optimized_variant, optimization_hold, lod_settings (null when unset),
has_chain, generation_seconds, levels}`, each level `{level, first_index,
index_count, triangle_count, edge_count, error}` (`edge_count`: the level's
own edge lines, 0 for level 0, which draws the original variant's).
`drawn` lists, per view of the rendered frame `drawn_frame_index`, the level
each view drew the mesh's color entries at: `{view (the viewport's scene
view name, ? for another view), mesh_primitive_index, level, source}`,
`source` `selected` (the view's automatic level of detail selection,
`doc/editor/lod.md` "Drawn levels") or `template` (the entry's template
range: the forced level, or level 0). The call waits for a rendered frame
that recorded them, a few frames; for a scene no view renders it answers
after 16 frames with `drawn: []` and `drawn_frame_index: null`. It cannot
run inside `batch`. A level
is forced with the property
tools: `set_item_property` `Lod.apply_lod` true, `Lod.mode` `Forced` and
`Lod.forced_level` on the mesh node or on a node above it.

### get_lod_selection

The automatic level of detail selection of one classified frame
(`doc/editor/lod.md` "Automatic selection"; turn it on with
`set_graphics_preset` `lod_enabled` true). Takes `scene_name` and `node_id` /
`node_name` of a mesh node; the call waits until the render phase of the
next classified frame copied the CPU level region for the mesh's draw-list
entries. Returns `{scene, frame_index, active, selection, threshold_pixels,
bias, column_overflow_count, columns, entries}`: `active` is the frame's
selection (on, and some entry has a chain); `columns` one per color culling
view with a LOD view `{column, view, origin, projection_scale,
projection}`; per entry `{list_index, entry_index, purpose,
mesh_primitive_index, center, extent, max_axis_scale, lod_table_index,
mode, level_count, levels}`, `levels[i]` the level selected in
`columns[i]` (empty for shadow entries). `scripts/lod_dolly_verify.py`
dollies a camera with it.

```bash
python3 scripts/mcp_call.py get_lod_selection '{"scene_name":"Default Scene","node_name":"torus"}'
```

### get_lod_stats

The level of detail counts of the draw-list color passes of the last
rendered frame (`doc/editor/lod.md` "Automatic selection"). Optional
`scene_view` keeps the passes that scene view (its settings key, as
`get_composition_passes` `last_scene_view` reports it) drew. Returns
`{frame_index, passes, entry_count, triangle_count, levels}`; per pass that
drew through the draw lists `{name, scene_view, gpu_generated,
counts_ready, counts_frame_index, entry_count, triangle_count,
drawn_entry_count, levels}` (`gpu_generated`: the pass drew GPU-generated
commands; `counts_ready` false: their count readback has not named the
pass yet and every count is 0), `levels` eight `{level, entries, triangles}`: the entries drawn
at each level (the selected level, or the template range's) and their
triangles. `counts_frame_index` 0 means the CPU command writer counted the
frame's own commands; otherwise the counts are the GPU compaction's for
that retired frame (frames in flight late, occlusion included). The totals
sum the passes. With occlusion off and a still camera the `cpu` and `gpu`
`culling_classification` settings report equal counts.

```bash
python3 scripts/mcp_call.py get_lod_stats '{}'
```

## Physics Tools

Create and edit KHR_physics_rigid_bodies features: the rigid body values of a node, the `Joint` prims and the shared content-library items (physics materials, collision filters, joint settings). Creation tools queue undoable operations ("queued": true in the response - the object exists on the next editor frame). Edit tools apply immediately. Nodes are addressed by `node_id` (preferred) or `node_name`.

### get_physics_items

List the shared physics content-library items with full properties.

```bash
curl -X POST http://127.0.0.1:3743/mcp \
  -H "Content-Type: application/json" \
  -d '{"jsonrpc":"2.0","id":"1","method":"tools/call","params":{"name":"get_physics_items","arguments":{"scene_name":"Default Scene"}}}'
```

Returns: `{physics_materials: [...], collision_filters: [...], physics_joint_settings: [...]}`

### create_physics_body / edit_physics_body

Give a node a rigid body / edit it, by writing the node's `Node_physics.*` values (doc/erhe/property_system.md section 4.26). One rigid body per node. `create_physics_body` is one undo entry, the collision shape included, and returns once the body exists (`queued` true, `created` false while a save holds the undo stack). `get_node_details` reports the body under `physics` (`motion_mode`, `collision_shape`, `mass`, `is_trigger`, `physics_material`, `collision_filter`, ...).

```bash
curl -X POST http://127.0.0.1:3743/mcp \
  -H "Content-Type: application/json" \
  -d '{"jsonrpc":"2.0","id":"1","method":"tools/call","params":{"name":"create_physics_body","arguments":{"scene_name":"Default Scene","node_name":"Cube","shape":"box","half_extents":[0.5,0.5,0.5],"motion_mode":"dynamic","mass":2.0}}}'
```

Parameters (all optional except `scene_name` + node reference):
- `shape` - `auto` (default: convex hull from the node's mesh, unit box without one), `box`, `sphere`, `capsule`, `tapered_capsule`, `cylinder`, `tapered_cylinder`, `convex_hull`, `mesh` (static/kinematic only); with shape params `half_extents`, `radius`, `bottom_radius`, `top_radius`, `length`, `axis`
- `motion_mode` - `static`, `kinematic`, `kinematic_non_physical`, `dynamic` (default)
- `mass`, `friction`, `restitution`, `linear_damping`, `angular_damping`, `gravity_factor`
- `is_trigger` - create as sensor/trigger volume
- `linear_velocity`, `angular_velocity` - initial velocities `[x, y, z]` in world space (given at each play's start, and at body creation in a scene that simulates)
- `center_of_mass` - `[x, y, z]` offset
- `material_name`, `filter_name` - shared item names from the content library (empty string clears in edit)

`edit_physics_body` takes the same fields; only fields supplied are changed. Shape fields replace the collision shape and recreate the body. `mass` / `friction` / `restitution` / damping edit the live body.

### create_joint / edit_joint

Create a `Joint` prim below a node / edit it (`create_joint` / `edit_joint`). The joint joins the nearest self-or-ancestor rigid body of that node - its first frame node - to that of the connected node (no connected node = the world).

```bash
curl -X POST http://127.0.0.1:3743/mcp \
  -H "Content-Type: application/json" \
  -d '{"jsonrpc":"2.0","id":"1","method":"tools/call","params":{"name":"create_joint","arguments":{"scene_name":"Default Scene","node_name":"Door","connected_node_name":"Frame","settings_name":"Hinge","enable_collision":false}}}'
```

Parameters: node reference, `connected_node_id`/`connected_node_name` (optional), `settings_name` (optional, empty = free six-dof joint), `enable_collision` (default false). `edit_joint` additionally takes `joint_index` (default 0, for nodes with several joints), `connect_to_world` (clear the connected node) and `rebuild` (re-capture joint frames from current node transforms).

### create_physics_material / edit_physics_material

Shared physics material in the content library.

```bash
curl -X POST http://127.0.0.1:3743/mcp \
  -H "Content-Type: application/json" \
  -d '{"jsonrpc":"2.0","id":"1","method":"tools/call","params":{"name":"create_physics_material","arguments":{"scene_name":"Default Scene","name":"Ice","static_friction":0.05,"dynamic_friction":0.02,"restitution":0.1,"friction_combine":"minimum"}}}'
```

Fields: `static_friction`, `dynamic_friction`, `restitution`, `friction_combine`, `restitution_combine` (`average`/`minimum`/`maximum`/`multiply`). Edits re-apply the material to all bodies using it. `edit_physics_material` also takes `new_name`.

### create_collision_filter / edit_collision_filter

Shared collision filter (collision-system lists).

```bash
curl -X POST http://127.0.0.1:3743/mcp \
  -H "Content-Type: application/json" \
  -d '{"jsonrpc":"2.0","id":"1","method":"tools/call","params":{"name":"create_collision_filter","arguments":{"scene_name":"Default Scene","name":"Debris","collision_systems":["debris"],"not_collide_with_systems":["debris"]}}}'
```

Fields: `collision_systems`, `collide_with_systems` (allowlist), `not_collide_with_systems` (denylist, used when the allowlist is empty). In edit, lists supplied replace the existing lists and re-apply to all bodies using the filter.

### create_physics_joint_settings / edit_physics_joint_settings

Shared joint settings (per-axis limits + drives).

```bash
curl -X POST http://127.0.0.1:3743/mcp \
  -H "Content-Type: application/json" \
  -d '{"jsonrpc":"2.0","id":"1","method":"tools/call","params":{"name":"create_physics_joint_settings","arguments":{"scene_name":"Default Scene","name":"Hinge","limits":[{"linear_axes":[true,true,true],"min":0,"max":0},{"angular_axes":[false,true,false],"min":-1.57,"max":1.57},{"angular_axes":[true,false,true],"min":0,"max":0}]}}}'
```

`limits` entries: `linear_axes`/`angular_axes` (`[x, y, z]` booleans), `min`, `max` (absent = unbounded; min == max fixes the axis), `stiffness` (absent = hard limit), `damping`. `drives` entries: `type` (`linear`/`angular`), `mode` (`force`/`acceleration`), `axis` (0-2), `max_force`, `position_target`, `velocity_target`, `stiffness` (> 0 selects a position motor), `damping`. In edit, arrays supplied replace the existing ones and all joints using the settings are rebuilt automatically.

### wake_physics_bodies

Activate the sleeping dynamic rigid bodies of a playing scene. This and
`apply_physics_force` are refused for a stopped scene, whose bodies stand at
their nodes (`doc/editor/physics.md` "Bodies of a stopped scene").

```bash
curl -X POST http://127.0.0.1:3743/mcp \
  -H "Content-Type: application/json" \
  -d '{"jsonrpc":"2.0","id":"1","method":"tools/call","params":{"name":"wake_physics_bodies","arguments":{"scene_name":"Default Scene"}}}'
```

## UI Driving Tools

Tools that inspect the editor's ImGui content and inject window input events,
so the menu- and mouse-driven entry points can be exercised headlessly. The
run-book - the inspect / resolve / act loop, item addressing, the standing
traps - is [doc/agents/mcp_ui_driving.md](mcp_ui_driving.md). All
rectangles and all `x` / `y` arguments are editor window pixels with the
origin at the top left, the space `get_viewports` and `capture_screenshot`
use.

| Tool | Arguments | Result |
|------|-----------|--------|
| `get_imgui_hosts` | - | The ImGui contexts: name, default flag, visibility, display size, window count, recorded-frame flag, `hook_calls_total` |
| `get_imgui_windows` | `host` | Per window: `name`, `display_name`, `id`, rectangle, `active`, `hidden`, `collapsed`, `child`, `docked`, `dock_id`, `focused` |
| `get_imgui_items` | `host`, `window`, `label_contains`, `visible_only`, `limit` | Items of one recorded frame: `id`, `label`, `display_label`, `window`, rectangle and center, `index`, `status` |
| `get_imgui_item_rect` | `host`, `window`, `label` or `id`, `index`, `visible_only` | One item's rectangle, center, `status`, `match_count` |
| `imgui_click` | item selector, `button`, `modifiers`, `double` | Clicks the resolved item's center; returns `target` |
| `imgui_hover` | item selector, `modifiers` | Leaves the pointer on the item; returns `target` |
| `imgui_scroll` | `window` or item selector, `dx`, `dy`, `modifiers` | Turns the wheel over it; returns `target` |
| `mouse_click` | `x`, `y`, `button`, `modifiers`, `double` | Press and release without moving |
| `mouse_drag` | `from`, `to`, `button`, `modifiers`, `frames`, `hold` | Press, interpolated moves, release unless held |
| `mouse_release` | `button` | Ends a held drag |
| `mouse_wheel` | `x`, `y`, `dx`, `dy`, `modifiers` | Wheel at a point; positive `dy` zooms in over a viewport |
| `key_press` | `key`, `modifiers`, `hold_frames` | A key chord as real input |
| `type_text` | `text` | UTF-8 text events to whatever holds keyboard focus |
| `inject_input_events` | `events` | Raw `erhe::window::Input_event` values with per-event `frame` offsets |
| `get_input_state` | - | Injected pointer position, held buttons, modifiers, the stepping gesture, `active_tool`, `active_mouse_command`, `last_hovered_scene`, `hovered_scene` (`doc/agents/mcp_ui_driving.md`) |
| `set_active_tool` | `tool` | Makes the named tool (as `active_tool` names it) the active tool, or none with null |
| `list_input_bindings` | `filter` | Per user-bindable command: input kind, `defaults` and `bindings` (effective), their display labels `default_labels` and `binding_labels` (parallel arrays, such as `Ctrl+X`), `modified`, conflicts (`doc/editor/input_bindings.md`) |
| `set_command_bindings` | `command`, `bindings` | Replaces the command's bindings (`Binding_desc` text form, e.g. `key:ctrl+x`) |
| `reset_command_bindings` | `command` or `all` | Back to the default bindings |
| `get_transform_handles` | `viewport` | Per gizmo handle, a window point that picks it, its `handle_value`, the gizmo anchor and radius |

```bash
curl -X POST http://127.0.0.1:3743/mcp \
  -H "Content-Type: application/json" \
  -d '{"jsonrpc":"2.0","id":"1","method":"tools/call","params":{"name":"imgui_click","arguments":{"window":"Operations","label":"Merge"}}}'
```

`capture_screenshot` takes `annotate_imgui_items` (plus `annotate_window` and
`annotate_limit`), which draws numbered rectangles over the recorded items and
returns the number -> item table.

## Image Tools

Two tools write images; choose by what is being verified.

- `render_scene_image` renders a scene offscreen through an explicit camera
  (`camera`: `eye`, `target`, `up`, `fov_y_degrees`, `near`, `far`,
  `exposure`, `shadow_range`; or `camera_node`: a scene camera's name or id)
  at the `width` x `height` the request states (both required) into a render
  target owned by the request.
  The image is independent of viewport windows and the ImGui layout, and
  editor overlays (grid, gizmos, selection outline, hover, debug
  visualizations) are never drawn. `output`: `png` (tonemapped, what a
  viewport shows), `linear` (HDR scene color as `.pfm`, with luminance
  statistics in the reply) or `overdraw` (the overdraw heat map as a png,
  `overdraw_mode` `shaded`, `rasterized` or `cost` (with `metric` and
  `max_value`) and `max_count` as `set_overdraw_visualization` takes them,
  with `overdraw_statistics` in the reply in the shape `get_overdraw_stats`
  reports; occlusion culling culls nothing in a one-frame capture). Options: `scene`, `path`, `shader_debug`,
  `shadow_debug_light` (the light, by name or id, that `shader_debug` 30
  shadow_visibility shows), `shader_debug_range` (the mean curvature
  `shader_debug` 44 normal_curvature shows at full color, default 1), `msaa_samples`, `color_format` (`rgba16f`
  default, `rgba32f` for `output: "linear"`), `navigation_mesh` (`off`
  default, `reachable`, `all`: the navigation mesh fills and borders,
  `doc/editor/navigation.md` "Visualization"), `navigation_span_tops`
  (default false: the kept span tops), `navigation_depth_bias`
  (meters, default 0.5), `solid_wireframe` (default false: the solid
  wireframe over the fill, the `SOLID_WIREFRAME` variant). `shader_debug` 36
  world_position with `output: "linear"` reads back the per-pixel world
  position (use `rgba32f`: fp16 rounds by about 1 mm at 1 m). Linear
  debug renders mark uncovered pixels with NaN RGB (`background` in the
  reply). The reply's `shadow_maps` / `shadow_lights` give each
  shadow-mapped light's `texture_from_world` (row-major), map resolution
  and layer as that render's shadow pass used them. `failed_sdf_draws`
  lists the source hashes (hex) of the raymarched SDF functions the image
  lacks because their lit program or pipeline variant failed to build
  (empty when none). The forward render pass
  of each capture is timed by the GPU timer `render_scene_image forward
  pass`; `get_gpu_timers` lists every live GPU timer's latest result, which
  lands a few frames after the reply. Use it for scene-content verification: rendering changes,
  lighting, GI, A/B and reference comparisons. Design:
  `doc/editor/rendergraph.md` "Scene image capture".
- `capture_screenshot` captures the whole editor window as presented,
  ImGui included. Use it for UI verification (windows, widgets, gizmos,
  hover and selection feedback) and with `annotate_imgui_items`.

Both span the frames they need and cannot run inside `batch`.

## Notes

- `get_node_details` includes `brush_name`, `brush_id`, `locked`, `tags`, and mesh `vertex_count`/`facet_count`
- `get_scene_nodes` includes `locked` and `tags` fields per node
- `get_scene_brushes` includes `geometry_state` per brush, and `vertex_count` / `facet_count` for the brushes that are `ready`
- Brush instance scale is baked into the geometry at placement time and not stored separately - it cannot be queried back from existing nodes
- Operations that fail set an `error` field visible in `get_undo_redo_stack`

## Editor Command Tools

All registered editor commands are also exposed as tools (undo, redo, clipboard operations, scene commands, etc.). These take no arguments:

```bash
curl -X POST http://127.0.0.1:3743/mcp \
  -H "Content-Type: application/json" \
  -d '{"jsonrpc":"2.0","id":"1","method":"tools/call","params":{"name":"Undo","arguments":{}}}'
```

## Threading Model

The HTTP server runs on a dedicated background thread. All `tools/call` requests are placed in a thread-safe queue and the HTTP handler blocks on a `std::future`. On the main editor thread, `process_queued_requests()` is called each frame, drains the queue, dispatches to the appropriate handler (query or command), and sets the promise to unblock the HTTP response.

## Configuration

The server listens on `127.0.0.1:3743` by default (localhost only). The preferred port can be changed via the `Mcp_server` constructor parameter. If the preferred port is already bound, the server retries the next ports in sequence - up to 20 attempts, i.e. the range `[3743, 3763)` - and binds the first that is free, logging `MCP server: listening on 127.0.0.1:<port>`. If all 20 are unavailable it logs `failed to bind any port in [3743, 3763)` and the server stays offline (the editor otherwise runs normally).

## Accessing the server on Quest / Android

On device the server binds the same loopback address (`127.0.0.1:3743`), which is not reachable from the host directly. Forward the port over adb and then talk to it exactly as on desktop:

```bash
# host -> device loopback (re-run after each device reconnect)
adb forward tcp:3743 tcp:3743
curl -X POST http://127.0.0.1:3743/mcp \
  -H "Content-Type: application/json" \
  -d '{"jsonrpc":"2.0","id":"1","method":"tools/call","params":{"name":"list_scenes","arguments":{}}}'
```

The Quest / Android APK declares the `INTERNET` permission (`android-project/app/src/main/AndroidManifest.xml`). Android gates **all** socket creation - even loopback `127.0.0.1` - behind this permission: an app not in the `AID_INET` group gets `EACCES` from `socket()`/`bind()` on **every** port. Without it the server's port-fallback loop logs `failed to bind any port in [3743, 3763)` (a blanket denial, not a port clash). The permission is granted at install; confirm with:

```bash
adb shell dumpsys package org.libsdl.app.quest | grep INTERNET
# -> android.permission.INTERNET: granted=true
```

## Source Files

- `src/editor/mcp/mcp_server.hpp` - Server class declaration
- `src/editor/mcp/mcp_server.cpp` - Implementation (queries + command dispatch)
- `src/editor/mcp/mcp_http_server.{hpp,cpp}` - Header checks, connection limits and deadlines
- `src/editor/mcp/mcp_auth_token.{hpp,cpp}` - Token file
- `src/editor/editor.cpp` - Startup/shutdown/tick integration

## Dependencies

- [cpp-httplib](https://github.com/yhirose/cpp-httplib) v0.18.7 - Single-header HTTP server (fetched via CPM)
- [nlohmann/json](https://github.com/nlohmann/json) - JSON serialization (already in project)
