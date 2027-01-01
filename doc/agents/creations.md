# AI creations: MCP-driven scene building in the erhe editor

Stability: mostly stable

![Fish](../images/creations/18_fish.png)

*One weekend experiment to see what kind of content Claude Fable 5 can do with erhe editor*

"Creations" are showcase scenes built by an AI agent (or any script)
driving the **in-editor MCP server** - the editor's live JSON-RPC
scripting surface - from self-contained Python scripts in
`scripts/creations/`. Each script launches the editor, builds one scene
end to end (geometry, materials, procedural textures, lighting, physics),
frames the camera, screenshots itself for iteration, and saves the scene
as glTF. They range from a Conway-automaton cathedral to a live
geometry-graph frog and a working Newton's cradle; `git log --
scripts/creations` carries the per-creation history, and video
recordings are collected in the
[erhe YouTube playlist](https://youtube.com/playlist?list=PLkxdzwaNHiJZVrlre-Y_LBxCzZaOObH9N).

This document maps the creation features to the editor features they are
built on. The **canonical workflow guide** (read before building or
revising a creation) is the `erhe-creations` skill:
`.claude/skills/erhe-creations/SKILL.md` plus its domain recipe files in
`.claude/skills/erhe-creations/references/`. The MCP server itself is
documented in `doc/agents/editor_runs.md` ("In-editor MCP server") and
`doc/agents/mcp_server_usage.md`.

## Architecture

```
creation script (scripts/creations/creation_N_*.py)
        |  imports
scripts/creations/common.py        shared Creation API + math helpers
        |  uses
scripts/erhe_mcp.py                JSON-RPC client (retry, bearer token)
        |  HTTP POST http://127.0.0.1:3743/mcp
src/editor/mcp/mcp_server.*        in-editor MCP server (~180 tools)
        |  dispatches on the main thread, once per frame
editor subsystems                  scene graph, brushes, geometry,
                                   graphs, physics, renderer, glTF I/O
```

- The `editor` executable embeds the MCP server
  (`src/editor/mcp/mcp_server.{hpp,cpp}`, tool implementations split
  into `mcp_server_scene_query.cpp`, `mcp_server_scene_action.cpp`,
  `mcp_server_physics.cpp`, `mcp_server_graphs.cpp`, and friends;
  schemas in `config/editor/mcp_tools.json`). It listens on
  `127.0.0.1:3743` (fallback scan to 3763), runs on a background
  thread, and queues every call to the main thread - so it can drive a
  *running* editor safely, windowed or headless.
- Nothing in a creation is hand-edited in the UI: the script is the
  scene's source code, and only the script (plus `common.py` changes) is
  committed. Saved `.glb` outputs and screenshots are artifacts.

## Editor features the creations are built on

### Scene construction

| Creation feature | Editor feature underneath |
|---|---|
| `create_shape` (box, uv_sphere, cone, capsule, torus, disc, triangle, quad, rectangle, regular_polyhedron, convex_hull, sweep) | The Create-window brush generators (`Create_box`, `Create_uv_sphere`, ...) and `erhe_geometry::shapes` generators (`make_convex_hull` via Geogram Delaunay, `make_sweep` - closed profile swept along a bezier spine with parallel-transported frames) |
| One-call posed placement (`position`, `rotation_xyzw`, `scale`, `mass`, `motion_mode`, `parent_node_id`) | `Brush` instancing (`place_brush_in_scene`), node TRS transforms, rigid-body creation with inertia rescale; `motion_mode: "none"` removes the rigid body for pure-visual parts |
| Geometry reuse: pooled brushes, `place_brush`, `place_brush_instances` (N placements, one frame, one undo entry, `parent_index` chaining), pose nodes for scaled parents | The **content library** (per-scene brush/material/texture collections): every placement of one brush shares its `Primitive` (GPU buffers, raytrace shape); brushes persist in saved scenes via the `ERHE_brushes` glTF extension |
| `create_node` groups / joint anchors (mandatory one-subtree-per-object hierarchy) | Scene graph nodes with world-preserving reparent (`Node::set_parent`), `Item_insert_remove_operation` |
| `set_node_transform` (absolute, selection-free, undoable) | `Node_transform_operation`; teleports the rigid body to the pose without impulses |
| `create_material` / `edit_material` (base color, metallic, roughness, emissive, `blending_mode` + `opacity` for raster transparency, `transmission` for the ray tracer) | The PBR material system and per-scene material library |
| `create_light` / `edit_light`, `edit_camera` (`exposure`, `shadow_range`, `z_far`) | Scene lights (directional/point/spot) with shadow maps, camera projection and shadow-fit machinery |
| `set_scene_settings` (sky, grid, clear color, physics/wind overrides; `merge: true` deep merge) | Versioned per-scene `Scene_settings` (codegen serialization; unversioned sub-objects are rejected loudly - a missing `_version` would silently drop newer fields) |
| Undo safety everywhere | Every mutating tool goes through the editor's `Operation_stack`, so an AI-built scene is fully undoable in the UI |

**Strict tool arguments**: `create_shape`, `place_brush` and
`place_brush_instances` reject an unrecognized argument key against a
per-shape allowlist instead of silently applying the default; a silently
ignored capsule `radius=` once cost a whole build. A batch placement is
validated before any placement applies.

### Geometry processing

| Creation feature | Editor feature underneath |
|---|---|
| `csg` (union/intersection/difference, batched tool lists, world-space composed) | The CSG boolean mesh operation: replaces the target's primitives in place (id, transform, children, material, rigid body survive), removes the tool nodes, rebuilds collision as a convex hull |
| `lattice_deform` (sparse FFD control-point offsets, bezier/linear, auto-fit cage) | Free-form deformation over the mesh's local bounds - billowed sails, bent trim strips, rippled pennants |
| `chamfer`, `remesh`, `decimate`, `smooth`, `catmull_clark`, `merge_faces`, `delete_mesh_components`, `dissolve_mesh_components`, `dissolve_limited`, `merge_mesh_vertices`, `merge_mesh_by_distance`, `subdivide_mesh_edges`, `split_mesh_components`, `rip_mesh_vertices`, `separate_mesh_selection`, `fill_mesh_selection`, `connect_mesh_vertices`, `bridge_mesh_loops`, `flip_mesh_facets`, `recalculate_mesh_normals`, ... with `node_ids` batches (no selection dance) | The async geometry operation framework (`operations/geometry_operations.*`): queued, undoable, previous selection restored server-side; edited pooled instances silently go private |
| `merge_static_subtree` | Transform-flattening operation that bakes a subtree into few nodes (built for the 11k-node tree garden -> 372 nodes, ~31 ms -> ~4 ms) |
| Mesh component selection (`select_mesh_components`, grow/shrink, attribute dumps) | The mesh-component editing mode; `get_mesh_attribute_values` exposes raw vertex/corner/facet attributes for offline analysis |

### Procedural graphs

| Creation feature | Editor feature underneath |
|---|---|
| `c.texture_graph()` + `texture_graph_*` tools (fbm, noise, colorize, math, output nodes), `set_material_texture_source` | The **texture graph** editor: GPU-evaluated procedural textures bound to material texture slots as live graph outputs |
| `c.geometry_graph()` + `geometry_graph_*` tools, `set_node_graph_mesh` | The **geometry graph** (geometry nodes) editor: node-based mesh generation bound to scene nodes as `Graph_mesh` assets |

### Physics

All physics is Jolt underneath (`erhe_physics`); the MCP layer exposes it
per node.

| Creation feature | Editor feature underneath |
|---|---|
| `create_physics_body` (`shape: "auto"` mesh hulls, mass, `gravity_factor`, `material_name`), `edit_physics_body`, `create_physics_material` / `edit_physics_material` (friction, restitution, damping, `wind_receptivity`, density) | the node's `Node_physics.*` values over Jolt rigid bodies, sharing `Physics_material` items that carry how the matter behaves; `auto` builds a convex hull of the node's own mesh |
| `create_physics_joint` + shared `create_physics_joint_settings` (limits + per-axis drives) | Six-dof Jolt constraints; drives with `position_target 0` act as **rest-pose motors** - the basis for swaying foliage and the standing spider ragdoll |
| `create_collision_filter` (self-denylist groups) | Jolt collision layers/filters - e.g. sibling sway spines that must not collide with each other |
| Scene wind (`common.wind`, `wind_*` settings) | Per-step force `receptivity * (wind_velocity - body_velocity)` on every receptive body, with gusts, turbulence and a wavelength phase field |
| `advance_time` (manual simulation clock: queue exact simulated seconds, `wall_clock`/`paused`/`manual` modes) | The editor's simulation time source - deterministic settles regardless of frame rate, window visibility or wall clock; ~10 simulated seconds settle in under a second |
| `physics_play`, `physics_stop {result: keep|revert}`, `wake_physics_bodies` (scoped: `node_ids` or a `node_name`/`node_id` subtree) | Start and stop of the scene's physics play (a play wakes every dynamic body; a scene is edited and saved stopped), and Jolt body activation while it plays |
| `apply_physics_force` (force/torque/impulse at a point) | Direct Jolt body pokes - shove tests for balance rigs |

The combination enables **staged construction**: with the sim frozen
between explicit ticks, a script can stop the play, place a body, play and
tick 1.2 s, read the landed pose (`get_node_details`), and place the next
course on the measured top - creation 17's cairn is stacked stone by stone
this way, with per-course verification and retry.

### Queries, verification, iteration

| Creation feature | Editor feature underneath |
|---|---|
| `capture_screenshot` (both builds) | Headless: synchronous emulated-swapchain readback; windowed: one-shot swapchain copy armed a frame ahead (`Device::request_frame_capture`) - captures the editor's own composited frame, immune to window occlusion |
| `get_scene_nodes`, `get_node_details` (transforms, child prims, per-mesh `world_aabb`, subtree-merged `subtree_world_aabb`) | Scene graph introspection; the subtree AABB feeds `common.frame()` camera auto-fit in one call |
| `geometry_query` (batched raycasts + closest-point-on-mesh), `raycast`, `pick_at` | The editor's raytrace scene (same mask as the viewport hover ray) and closest-point queries - probe the *actual* surface instead of guessing offsets (convex hulls bulge past their authored points) |
| `get_async_status` (pending + running + queued operations) | The async operation queue - `common.settle()` polls it to zero instead of sleeping fixed amounts |
| `batch` (N tool calls, one request, one frame, one undo entry) | Server-side sub-call dispatch for burst construction |
| `set_window_visibility`, `get_viewports` | ImGui window management - `presentation()` hides clutter and focuses the creation's viewport before captures |
| `select_items`, `get_selection`, `get_undo_redo_stack`, `delete_nodes` | Selection, undo stack introspection, recursive delete (the `--only` partial-rebuild primitive) |

### Persistence

| Creation feature | Editor feature underneath |
|---|---|
| `save_scene` / `load_scene` (`res/editor/scenes/creations/*.glb`) | The glTF exporter/importer with erhe extensions: `ERHE_brushes` (content-library brushes), `ERHE_node` (rigid-body values), `ERHE_scene` (scene settings, physics materials) - a saved creation round-trips with its physics rig and brush pool intact |
| `export_gltf` / `import_gltf`, prefabs, asset manager tools | The broader asset pipeline (see `doc/editor/asset_manager.md`) |

## The Python layer

`scripts/creations/common.py` is the shared client API; scripts import
it rather than re-deriving anything (the skill's "IMPORT these, never
re-derive" rule). Highlights:

- **`Creation`**: scene bootstrap (`new_scene`/`load`/`attach_scene`),
  busy-retry transport with mutation-safe timeout handling, per-tool
  call telemetry printed at exit, `settle()` on the async queue.
- **Shape pooling**: `shape()` keys on shape type + geometry parameters
  and turns repeated calls into `place_brush` instances of one brush;
  `part()`/`part_batch()` place unit-geometry parts sized by node TRS
  scale, flushed through `place_brush_instances`.
- **Cameras**: `place_camera(eye, target)` look-at,
  `shot_relative(node, local_eye, local_target)` object-local close-ups
  through the live world transform, `frame(node, azimuth, elevation,
  margin)` AABB-fitted framing (a fitted eye cannot land inside the
  object), `screenshot_views()` multi-angle capture of the editor window,
  `render_views()` the same views as `render_scene_image` renders of the
  scene alone at a given size.
- **Physics helpers**: `body()`, `joint()`, `joint_settings()`,
  `anchor()`, `wind()`, `play_physics()`, `stop_physics()`, `wake_physics()` (play only),
  `advance_time()` / `run_simulation()` / `sim()` for the manual clock.
- **Fail-soft finalize**: `with common.fail_soft(c, base_path,
  failed_glb=None):` around the build - a crash still screenshots the
  aftermath (`<base>_failed.png`, optional `*_failed.glb`) and restores
  the wall clock before the exception propagates.
- **Placement math**: quaternion kit (`align_y_quaternion`, `quat_mul`,
  `quat_rotate`, `look_at_quaternion`), randomized-placement kit
  (`rand_quat` Shoemake, `tilt_yaw_quat`, `power_law_size`,
  `quantize_scale`), pose probes (`probe_tilt`, `probe_pose`,
  `hierarchy_report`).
- **Standard flags** (`standard_args`): `--windowed` (show the build
  to the user and leave the editor open; the default is a headless editor
  stopped at the end), `--leave-open` (keep the headless editor),
  `--reuse` (attach to the running editor on `--port`, close previous
  scenes), `--editor-exe` (pick a build),
  `--pause N` (recording pause), `--no-save`, `--reframe <glb>`
  (camera/screenshot stage only, seconds instead of a rebuild),
  `--only <object>` (delete + rebuild one object's subtree against the
  live scene - measured ~2x fewer MCP calls than a full run).

## Workflow properties

- **Reproducible**: scripts self-launch the editor with
  `--commands config/editor/commands_empty.json` (the creation is the
  only scene), seed their own RNGs, and settle physics under the manual
  clock - the same script rebuilds the same scene windowed or headless
  at any frame rate (deterministic in simulated time; Jolt threading is
  not bit-identical across runs, so staged builders verify and retry).
- **Iterative by screenshot**: judge the PNG in `logs/creations/`, fix,
  rerun; composition problems (occlusion, framing, washed lighting) are
  the usual finds. Multi-angle shots surface them in one iteration.
- **Probed, not guessed**: surface-relative placement uses
  `geometry_query`, framing uses AABB fitting, and first use of any new
  tool/shape/parameter goes into a 30-second scratch-scene probe before
  a full run.
- **Hierarchy-disciplined**: every logical object is one subtree under
  its own group node, nesting mirrors construction logic (L-system
  bracket structure becomes the node parent structure), verified with a
  root-count/depth histogram.

## Relation to Tencent Hunyuan3D WorldClaw

[WorldClaw](https://tencent-hunyuan.github.io/Hunyuan3D-WorldClaw/)
(Tencent Hunyuan3D, "Agentic 3D Open-World Generation at Scale") is a
coarse-to-fine agentic framework that turns one open-ended text prompt
into an explicit, explorable, editable 3D world: intent becomes a
structured specification, a global terrain with region-aware semantics
is constructed, objects are generated only where regions call for
detail, and render-guided agents refine appearance, arrangement and
object-terrain contact - all driving Blender, with terrain materials
authored as executable Blender node graphs and shader scripts.

The two systems approach the same goal - agent-built, *editable* 3D
scenes - from opposite ends, and erhe's creation stack is essentially a
working instance of both items in WorldClaw's stated future work:

- **"Code-native 3D modeling."** WorldClaw notes that generative 3D
  backbones rarely recover explicit part hierarchies, parametric
  structure, articulation, or interaction logic, and proposes extending
  its code-authored terrain materials to object generation. erhe
  creations are code-native throughout: every object is an executable
  script over parametric generators, with an explicit part hierarchy
  (the mandatory one-subtree-per-object rule; L-system bracket
  structure mirrored in the node graph), adjustable parameters (species
  dicts, ship-yard knobs, profile/spine/taper sweeps), material logic
  as executable texture graphs, and articulation + interaction as real
  physics - six-dof joints with rest-pose motor drives, collision
  filters, wind receptivity. Composition and parameters stay explicitly
  editable because the script *is* the source: `--only` regenerates one
  object, `--reframe` re-runs only the camera stage, and every mutation
  is undoable in the editor.
- **"Production engine integration."** WorldClaw observes that Blender
  lacks runtime procedural generation, physics, and interaction, and
  calls for pairing its planning with engine-side procedural tooling.
  erhe's MCP server is exactly that engine-side tooling: the agent
  scripts the live engine/editor itself, so physics settling, wind,
  joints, rendering and persistence are the engine's own runtime
  systems, and the output loads back into the same engine with its
  physics rig and brush pool intact.

The honest converse: WorldClaw operates at open-world scale from a
single free-form prompt, uses generative backbones for object content,
and closes its quality loop with autonomous render-guided refinement
agents. erhe creations are scene-scale, purely procedural (no learned
3D generation - geometry comes from parametric generators, hulls,
sweeps, CSG and L-systems), and close the loop with the agent judging
`capture_screenshot` output between runs - the same render-guided
refinement idea, in miniature and with a human-readable program as the
artifact. WorldClaw's structure-first decomposition (global layout
specification before local content) is a natural fit for scaling
creations up beyond single showcase scenes.

## The creations

### 28 - Region Workshop

![Region Workshop](../images/creations/28_region_workshop.png)

The yard of a machine workshop, built from what 2D regions, facet tags,
selections and the modifiers brought
([../editor/geometry_nodes.md](../editor/geometry_nodes.md) "Regions",
"Selections", "Demonstration graphs";
[../editor/level_kit_graph_shapes.md](../editor/level_kit_graph_shapes.md)).
The building is two `architecture.window_row` walls and a plain wall under a
shed roof, with `architecture.gutter` pieces along the eave. A board on
turned-over `prop.bracket` pieces carries the parts of the region
demonstrations (the plates of `region_booleans` and the stars of
`region_offset_fillet` lean on the wall, the solids of
`region_extrude_holes` lie before them), `prop.cog_wheel` pieces hang on
the wall as a train of three with one tooth pitch over a shelf with the six
results of `modifiers`, a table shows the blocks of `selection_bevel_inset`,
the lever of `tags_and_selection` whole and as its faces by tag and the
meshes of `mesh_report`, and `prop.crate_open` pieces hold cog wheels,
balls, rods, springs and bolts. Every exhibit is a group node with a scene
node per mesh output of its demonstration file, each bound to a Graph Mesh
of its own (a `group` node with the path of the file, an Output node with
the exhibit's material); it is built at the origin, measured, then scaled
and set on its place, so the scene follows a changed demonstration file. The
images are `render_scene_image` renders through the scene's camera
(`Creation.render_views`), which `--reframe` repeats from the saved scene.

### 27 - Character Test Level

A test level for the character controller, specified in
[../plans/simple_game.md](../plans/simple_game.md) "Test level": a height field
terrain (ramps at half, just under and just over the slope limit, a bowl, a
ridge, a cliff and a moat around an island) and level kit pieces (doorways,
ceilings, ledges, a stairs layout, a ramp piece, a bridge, a slot, a wall, a
rock and two dynamic boxes), each a station of one item of R1, with a
navigation seed, a player start, three bot starts and pickup markers. The
script's `make_level()` derives every station from the scene's navigation
agent values, and `scripts/character_verify.py --only-stations` imports it.
The terrain heights are set exactly, sample by sample, by raise and lower
strokes of a hard-edged 0.1 m circle brush. Saved with its terrain container
to `res/editor/assets/character_test_level/`; the stations, the rebuild and
the checks are in `doc/editor/character_test_level.md`.

### 26 - fp16 Test Rooms

A test asset for the standard shader's fp16 paths, specified in
[../plans/shader_fp16.md](../plans/shader_fp16.md). Five stations are built
as their own scenes, each with one light and no textures:
`roughness_metallic` (spheres over roughness 0.02 to 1.0 and metallic 0 / 1
in gray and red, lit from 15, 45 and 85 degrees off the view; the columns
below the fp16 roughness floor are a separate ungated case), `grazing` (one
large sphere lit from the side and from behind the view), `hdr_ramp` (a
white floor under radiance 2^-12 to 2^14 at exposures 2^-8, 1 and 2^4, with
emissive strips 2^-12 to 2^10), `dark_room` (ambient 2^-10 on base colors
2^-6 to 2^-2) and `attenuation` (a point light 0.1 to 500 m above a floor
and a spot light with 1 to 89 degree cones). The script's `STATIONS` table
carries each station's builder and cases (light, `render_scene_image`
camera, gated or not); `apply_light()` switches the light.
`scripts/shader_fp16_verify.py` imports all of it. The stations are built
per run (no saved assets).

### 25 - Shadow Test Rooms

A test asset for the directional, spot and point shadow paths, specified in
[../erhe/shadows.md](../erhe/shadows.md) "Shadow verification".
Eight stations are built as their own scenes: `head_on_floor` (a floor with
the light on the axis above it), `far_vertices` (a 1000 m rotated floor
with the light above a point 350 m from the floor's node origin),
`grazing_fan` (tiles at 0 to 88 degrees to
the light axis), `contact_blocks` (a cube, a 1 cm plate and a thin post
resting on a floor), `thin_walls` (five closed huts with 1, 2, 5, 10 and 20 cm
walls, viewed from inside), `depth_range` (a non-casting floor beyond the
fitted far plane and a block next to the light), `cube_seams` (a point light
in a closed room with casters on its cube face boundaries) and `spot_cones`
(a spot aimed at a floor, swept over 5, 45 and 80 degree cones). The ninth
station, `cornell`, is `gi_test_rooms/gi_cornell.glb` as is. Every station is
built only from boxes with plain white materials, black ambient and one
shadow-casting light named "Shadow Light" under the station's single root
node, so the ground truth is analytic and the root can be translated as a
whole. The script's `STATIONS` table carries each station's boxes (center,
half extents, rotation, role), the default light pose per light type, the
measurement views, the shadow texel size at the default poses, the contact
lines (`contact_blocks`) and wall regions (`thin_walls`); `pose_sweep()` is
the per-station light pose sweep and `apply_light_pose()` switches the
light's type and pose. `scripts/shadow_verify.py` imports all of it.

The stations are saved as loadable scene assets,
`res/editor/assets/shadow_test_rooms/shadow_<station>.glb`, by
`py -3 scripts/creations/creation_25_shadow_test_rooms.py --save-assets`. Each
file holds the station with its light at the default spot pose and the scene
camera at the station's first view. The lighting assumes the Graphics setting
"headlight when unlit" is off.

### 24 - GI Test Rooms

A test asset for the indirect diffuse producers (DDGI and, next, radiance
cascades), specified in [../plans/radiance_cascades.md](../plans/radiance_cascades.md)
section 7. Seven stations - `leak_pair`, `probe_offset_sweep`, `cornell`,
`emissive_only`, `corridor`, `courtyard` and `dynamic` - each built as its own
scene, because the DDGI probe volume is fitted to the single scene root's
content. Every room is a closed box of thick white parts with black ambient
(except the courtyard), so a surface outside the direct light is lit only by the
indirect term under test. The script's `STATIONS` table carries each station's
measurement views and screen-space rectangles (fractions of the viewport, each
naming its surface and statistic); `build_station()` returns the views for the
realized layout, because `probe_offset_sweep` reads the fitted probe grid over
MCP and then moves its shared walls to 0.0 / 0.25 / 0.5 probe spacings from the
nearest probe plane and centres a pillar on a probe. `check_rects()` raycasts
every rectangle through the live camera to prove it lies on its surface, and the
`dynamic` station exposes its events (move the light, slide the door open) as
functions. `scripts/gi_verify.py` imports all of it.

The stations are also saved as loadable scene assets,
`res/editor/assets/gi_test_rooms/gi_<station>.glb` (File > Load Scene), by
`py -3 scripts/creations/creation_24_gi_test_rooms.py --save-assets`. Each file
holds the station content, its lights and emissive materials, the scene ambient
and the scene camera at the station's first view; `probe_offset_sweep`'s walls
sit at the offsets of the pinned `DDGI_SETTINGS` grid, and `dynamic` holds its
pre-event state. The lighting assumes the Graphics setting "headlight when
unlit" is off (`emissive_only` has no light). Select the producer with the
Indirect Diffuse source in Settings, or the MCP `set_indirect_diffuse` tool.

### 23 - Joint Constraint Test

![Joint Constraint Test](../images/creations/23_joint_constraint_test.png)

A test asset rather than a showcase: thirteen physics joint stations (hinges,
ball joints, a swing pyramid, sliders, a weld, a free joint, an off-zero fixed
axis, a double pendulum and an inactive joint), each a static post with a box
hanging from it, in front of eight three-bone IK chains whose middle bones
carry one kind of Ik.* limit each. It exists for the joint constraint
visualization: the screenshot is the viewport with Joint Constraints set to
All. The script's `STATIONS` / `IK_CASES` tables define every case, and
`scripts/joint_constraint_assets_verify.py` imports them to check the saved
file. It is saved with `save_scene` (not exported) because the Ik.* values
and the joint prims' own state ride erhe's extensions. Building it found and
fixed two persistence gaps: reloaded joints stayed pending forever (the retry
came before the frame node was hosted) and a Joint prim's name and `active`
state were lost (now `ERHE_physics_joint`). User checklist:
`doc/editor/joint_constraint_test_asset.md`.

### 22 - Skin Test (three boxes)

![Skin Test (three boxes)](../images/creations/22_skin_test_boxes.png)

A deliberately plain rigged test asset, and the first creation to build a
skin: a three metre column of three separate closed boxes, each one metre
tall, merged into ONE skinned mesh with ONE primitive and driven by a
three-bone chain. The weights are rigid - every vertex of box k belongs to
bone k with weight 1 - which is what makes the asset worth having, because
every check on it is a closed-form number instead of something to eyeball:
rotate the middle bone ninety degrees about Z and the top two boxes swing
out exactly two metres along -X while the bottom box does not move at all,
and the script prints the posed bounds before and after to prove it. The
boxes keep their own end caps, so the merged mesh has interior faces at the
seams and the joints open into visible wedges when they bend - a skinning
test wants to see that, not hide it.

The scene is built with the `create_skin` MCP tool added for it, which
merges mesh prims that are already in the scene into one skinned mesh with
the skinned vertex format, takes the inverse bind matrices from the joint
world transforms at the time of the call, and removes the part meshes. The
asset is exported to `res/editor/assets/skin_test/skin_test_3_boxes.glb`,
and reimporting it gives back the same three joints, the same single
primitive and the same posed bounds.

### 21 - Newton's Cradle

![Newton's Cradle](../images/creations/21_newtons_cradle.png)

A large chrome Newton's cradle on a walnut desk beside a stack of books,
and it works: each of the five steel balls is a dynamic sphere body on
a hinge joint to the world, on the line through its two V-suspension
threads. All balls share a lossless physics material (restitution 1, no
friction, no damping). The left ball is built lifted to 40 degrees. The
script steps the simulation clock, prints every ball's displacement,
and captures the frame where the far ball tops out. How much gap the
balls need depends on the physics backend: Jolt solves touching
contacts together and swings the whole row off unless the balls hang
2.2 cm apart, while Box3D passes the momentum along with the balls
nearly touching (`--jolt` / `--box3d` pick the gap; the skill's
`physics_rigs.md` has the numbers).

### 20 - Frog

![Frog](../images/creations/20_frog.png)

A green frog sitting on a lily pad in a dark pond, the second creature
built as ONE editable geometry graph and the first to pose a full limb
set: twenty-five coarse box cages - a nine-station body with arched
back and throat bulge, eye bulges, hind legs articulated into thigh
(hip-to-knee) and shank (knee-to-ankle) spindles, webbed feet, and
bulb-tipped toes on all four feet - each Catmull-Clark subdivided and
bezier-lattice sculpted, posed by quaternion Transform nodes, merged
by Join and welded with a single Boolean union, then faired by a final
subdivision and a `smooth_normals` pass. Limbs are aligned to authored
anchor segments so every foot lands exactly on the pad (the
exact-landing recipe in the skill's `geometry_graph_sculpt.md`).
Anything needing its own material sits outside the single-material
union, probed onto the evaluated surface with `closest_points`: gold
iris domes with horizontal slit pupils, nostrils, and tympanum discs.
The skin is a procedural low-frequency fbm mottle bound to the
material's base-color slot (high-frequency layers alias on the union's
compressed UV tiles - a lesson now in the skill). Lily pads carry
their signature radial slit via a CSG box difference, cattails top the
reeds, and a dragonfly hovers in the frog's gaze.

The frog is also the first RIGGED creation: every part pose is a
`transform_from_node` graph node driven by an empty scene node under
the frog's "Frog Rig" group (thirty drivers - eyes, thighs, knees,
shanks, ankles, feet, individual toes, arms, wrists). Grab a driver in
the viewport and that part re-poses live while the Boolean union
re-evaluates - the frog's pose is editable without opening the node
graph; the eye decorations (iris, pupil) are parented under the eye
drivers and ride along.

### 19 - Dolphin

![Dolphin](../images/creations/19_dolphin.png)

A leaping bottlenose dolphin, and the first creature built as ONE
editable geometry graph: six coarse box cages (trunk, rostrum, dorsal
fin, paired flippers, tail flukes) each Catmull-Clark subdivided and
sculpted by a bezier lattice, posed by Transform nodes (the flippers
via the node's new quaternion rotation mode), merged by a Join node
and welded with a single Boolean union, then faired by a final
subdivision and an explicit `smooth_normals` pass. Drag any lattice
control point and the whole dolphin re-evaluates live. The build
established the roundness rule (low box subdivisions + a single
Catmull-Clark iteration per part read round; dense cages read square)
and added three editor features along the way: the quaternion
Transform mode, the `smooth_normals` operation/node, and the
evaluation-aware automatic graph layout.

### 18 - Fish

![Fish](../images/creations/18_fish.png)

A smooth fish sculpted procedurally: the body is a geometry graph (box
cage with interior subdivisions -> Catmull-Clark -> bezier lattice FFD
-> another subdivision level) squeezed station by station into a
laterally compressed fish oval, with lattice-fanned tail, CSG tail
fork, and pooled sweep-blade fins. The skin is two live procedural
texture graphs on one material - a quincunx scale-scallop field driving
both a colorized, fbm-mottled albedo and per-scale `normal_map` relief
- the first creation to use texture graphs.

### 17 - Rockfall

![Rockfall](../images/creations/17_rockfall.jpg)

Physics-settled rock piles: convex-hull rocks from jittered
fibonacci-sphere point clouds, power-law sizes on pooled brushes, a
talus cone settled deterministically under the `advance_time` manual
clock, and a cairn STACKED course by course mid-simulation on measured
poses. Post-settle chamfer batches, smooth sunken-sphere dunes, capsule
cacti and swept-blade agave rosettes (the first use of the `sweep`
shape).

### 16 - Sail Ships

![Sail Ships](../images/creations/16_sail_ships.jpg)

A fleet on open water: hulls are authored `convex_hull` silhouettes
carved with batched CSG (deck wells, gunports, transom windows, the
Amerigo Vespucci's concave clipper stem), sails are FFD-billowed boxes,
and the hull stripes are lattice-bent strips fitted to raycast-probed
surface stations.

### 15 - Tree Garden

![Tree Garden](../images/creations/15_tree_garden.jpg)

28 Finnish tree species at their real heights via the shared
`lsystem_trees.py` module (tropism, phyllotaxis, pipe-model radii,
curved branch chains with forks and twigs), each with beam-scaled
two-level wind sway. Also the performance testbed that motivated
`merge_static_subtree` (11057 -> 372 nodes, ~31 -> ~4 ms).

### 14 - Spider Sentinel

![Spider Sentinel](../images/creations/14_spider_sentinel.jpg)

A 50-part ragdoll spider that STANDS under full gravity on motorized
leg joints - rest-pose six-dof drives sized from static hold torques -
and staggers and recovers from an `apply_physics_force` shove.

### 13 - Windswept Glade

![Windswept Glade](../images/creations/13_windswept_glade.jpg)

The forest glade rebuilt with living foliage: one-spine physics LOD per
plant (114 sway spines), rest-pose motor joints, per-body wind
receptivity and the scene wind system (gusts, turbulence, wavelength).

### 12 - UAP Hangar

![UAP Hangar](../images/creations/12_uap_hangar.jpg)

A dim hangar with five classic UAP silhouettes hovering in their own
light pools - TR-3B triangle, domed saucer, tic-tac, and friends - an
indoor-lighting study (no sky, accent point lights, emissive shells,
raster transparency).

### 11 - Monster Portal Island

![Monster Portal Island](../images/creations/11_monster_portal_island.jpg)

A tropical island with L-system palms and coral, a glowing portal ring,
and primitive-built critters mid-invasion - a composition and accent
lighting exercise (a 320-intensity portal light once turned the whole
island pink).

### 10 - Forest Glade

![Forest Glade](../images/creations/10_forest_glade.jpg)

Two-species L-system trees, L-system bipinnate ferns and flowers, and a
fallen log - the creation that established the mandatory scene-graph
hierarchy rules (the L-system bracket stack IS the node parent stack;
742 nodes, 37 roots, depth 7).

### 9 - Sandbox Afternoon

![Sandbox Afternoon](../images/creations/09_sandbox_afternoon.jpg)

A backyard sandbox scene grown around the first L-system oak - the
proof that string-rewrite vegetation plus a 3D turtle works over the
MCP shape tools.

### 8 - The Glass Audience

![The Glass Audience](../images/creations/08_glass_audience.jpg)

Two thrones facing each other through a clear glass wall, one seating a
primitive-built skeleton under a swinging pendulum lamp - the
transparency showcase (`blending_mode: "alpha_blend"` + opacity) and an
early physics-pendulum rig.

### 7 - Ragdoll Rumble

![Ragdoll Rumble](../images/creations/07_ragdoll_rumble.jpg)

A golden protocol-droid homage vs a wrecking ball: every body part a
dynamic rigid body laced with ball/hinge/weld joints - the first full
physics-joint creation, frozen at the moment of impact aftermath.

### 6 - Robot Roll Call

![Robot Roll Call](../images/creations/06_robot_roll_call.jpg)

Three homage robots on lit showroom pedestals, each built entirely from
parametric shapes so the silhouette carries the character.

### 5 - The Spiral Reef

![The Spiral Reef](../images/creations/05_spiral_reef.jpg)

A double golden-angle helix of organic forms rising from a shallow sea,
sculpted after placement with direct MCP geometry operations.

### 4 - Megalith Henge at Dusk

![Megalith Henge](../images/creations/04_megalith_henge.jpg)

A weathered trilithon circle - the brush-reuse creation: monolith and
capstone authored once with `create_shape add_brush`, erected with
`place_brush`, surfaced with a procedural stone texture graph.

### 3 - The Texture Atelier

![The Texture Atelier](../images/creations/03_texture_atelier.jpg)

A gallery of spheres on plinths, each surfaced live by a different
procedural texture graph (marble, lava, bricks with a normal map,
voronoi stained glass, woven fabric, kaleidoscope).

### 2 - Crystal Garden at Night

![Crystal Garden](../images/creations/02_crystal_garden.jpg)

Emissive crystal clusters on a dark reflective ground, each cluster a
geometry node graph: points scattered over a hidden dome, instanced
with sharpened cones, realized into one mesh.

### 1 - Cathedral of Conway

![Cathedral of Conway](../images/creations/01_conway_cathedral.jpg)

The first creation, a circular colonnade of pedestals, each carrying a
geometry-node sculpture built from a different Conway operator chain
(gyro, kis, chamfer, truncate, meta...) around a central gyro-sphere.

## Pointers

- `.claude/skills/erhe-creations/SKILL.md` - canonical workflow,
  hierarchy rules, gotcha index; domain recipes in
  `references/{vegetation,physics_rigs,csg_hulls,settling_rock_piles,blades_sweep}.md`.
- `doc/agents/editor_runs.md` "In-editor MCP server" + `doc/agents/mcp_server_usage.md` -
  server transport, ports, auth, headless vs windowed, Quest forwarding.
- `config/editor/mcp_tools.json` - the full tool schema, loaded at
  runtime; the editor commands are added on top at runtime by
  `mcp_server_tool_list.cpp`. Editing a
  description here needs only an editor restart, not a rebuild;
  `scripts/mcp_call.py --list` against a running editor prints the live
  list.
- `scripts/creations/common.py` - the client API described above.
- [erhe YouTube playlist](https://youtube.com/playlist?list=PLkxdzwaNHiJZVrlre-Y_LBxCzZaOObH9N) -
  video recordings.
