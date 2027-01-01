---
name: erhe-creations
description: Build an MCP-driven showcase scene ("creation") in the erhe editor. Read BEFORE starting, revising, or debugging any creation in scripts/creations/ - covers the workflow (self-launching scripts, screenshot iteration in either build, windowed showing), the mandatory scene-graph hierarchy rules, and the MCP editor gotchas (transforms, materials, lighting); domain recipes (vegetation, physics rigs, CSG/hulls, settling, sweep blades) live in references/*.md indexed inside. Revise this document (and the matching reference file) at the end of each creation session with new learnings.
---

# Editor AI Creations

Showcase scenes built by driving the in-editor MCP server from Python
scripts in `scripts/creations/`. Each script is self-contained and
reproducible: it launches the editor, builds one scene, frames the
camera, screenshots and saves the scene.

**Maintenance contract:** read this document before any creation work;
at the end of a session, fold new facts in (and prune anything they
made obsolete). This file is the workflow contract + gotcha index;
stable domain recipes live in `references/*.md` (see "Domain recipes"
below) - fold workflow/tooling facts HERE and domain facts into the
matching reference file (new domain = new file + one index line here).
This skill is the canonical home for creation knowledge - agent memory
and doc/plans/open_items.md only point here.

## Existing creations

`creation_1_conway_cathedral` ... `creation_28_region_workshop` (henge,
reef, robots, ragdoll, glass audience, sandbox + L-system oak, forest
glade, monster portal island, UAP hangar, windswept glade = glade +
physics foliage + wind, spider sentinel = motor-held STANDING ragdoll,
tree garden = 28 Finnish species via lsystem_trees.py, sail ships =
CSG-carved convex-hull hulls + FFD-billowed sails, rockfall =
physics-settled rock piles + staged cairn under the manual clock,
fish = geometry-graph body box->lattice->subdivide + CSG-forked tail,
dolphin = organic body as ONE editable geometry graph: per-part
box->subdivide->lattice chains, Transform-posed (quaternion mode),
Join + single Boolean union + final subdivide, see csg_hulls.md +
geometry_graph_sculpt.md,
frog = sitting frog on a lily pad, same one-graph recipe scaled to 25
parts: segment-aligned articulated legs + toes, probed surface accents
(iris/nostril/tympanum), low-frequency mottle texture, CSG pad slits,
and a LIVE POSE RIG - every part posed by a transform_from_node driven
by a scene node under Frog > "Frog Rig" -
see geometry_graph_sculpt.md + csg_hulls.md),
newtons cradle = five hinged dynamic spheres on a lossless physics
material; the ball gap that makes momentum transfer work depends on the
physics backend - see physics_rigs.md "Collision chains",
skin test boxes = three boxes as one rigid-skinned mesh on a three-bone
chain, built with the `create_skin` MCP tool and exported as a test asset,
joint constraint test = one physics joint station / IK-limited chain per
constraint kind, a test asset whose STATIONS / IK_CASES tables an automated
verify script imports - see physics_rigs.md "Test assets",
gi test rooms = seven one-scene-each GI stations (closed white rooms, black
ambient, headlight off) whose STATIONS table of views + raycast-verified
viewport-fraction rectangles scripts/gi_verify.py imports; rectangles are
fractions of the VIEWPORT, since capture_screenshot grabs the whole window),
shadow test rooms = seven box-only shadow stations whose STATIONS table (boxes,
light poses per type, render_scene_image views, pose sweeps) is the data
source of scripts/shadow_verify.py; measure with render_scene_image, not
capture_screenshot,
character test level = terrain + level kit stations for the character
controller whose make_level(agent) table scripts/character_verify.py imports;
it self-launches the headless editor through prepared_asset_verify.Editor (no
windowed run), sets terrain heights exactly with raise/lower strokes of a
0.1 m hard-edged circle brush (one stroke per height), and removes the old
.glb.erhe_terrain before saving (a rebuild is a new scene id, whose terrain
store refuses the previous container),
region workshop = level kit pieces (`level_place_pieces` under group nodes)
and the graph meshes of the demonstration group files as exhibits on a bench,
a shelf and a table - see "Kit pieces and group-file graph meshes" below; its
images are `render_views` renders.
Look at the two or three most recent scripts before writing a new one -
they carry the current idioms.

## Workflow

- Every script launches a HEADLESS editor of its own with
  `--commands config/editor/commands_empty.json` (no default scene; the
  creation scene is the ONLY scene) and stops it at the end. Flags from
  `common.standard_args`: `--windowed` (show the build to the user, editor
  left open), `--leave-open` (keep the headless editor for `--reuse` runs),
  `--reuse --port <port>` (attach to a running editor), `--editor-exe`
  (pick a build, e.g. a Release one),
  `--pause N` (recording pause after first visible mesh, default 10 s),
  `--no-save` (optional: skip `save_scene`).
- **Iterate with screenshots, headless**: the viewport fills the editor
  window (`set_window_layout`), whatever the user's own layout is.
  Judge the PNG in `logs/creations/`, fix, rerun. Expect 2-4
  iterations; composition problems (occlusion, framing, washed
  lighting) are the usual finds.
- Iteration modes (2026-08-08): `--reuse` attaches to the running
  editor AND closes the previous run's scenes first (`--keep-scenes`
  opts out) - iterate without relaunching or leaking scenes.
  `--reframe <glb>` skips the build: it load_scenes the saved .glb and
  runs only the script's camera/screenshot stage - composition
  iteration in seconds instead of a full rebuild. Generic since
  2026-08-09: hoist the shot list to a module SHOTS constant and put
  `if common.reframe(args, title, base_path, SHOTS): return` at the
  top of main() (creation_16 is the pattern; creation_14 has the older
  hand-rolled version). EVERY new creation should wire this.
- **`--only <object>` partial rebuild** (2026-08-09; creation_16 is the
  pattern): attach to the running editor's scene (implies reuse +
  keep-scenes), `c.delete_nodes(names=[obj])` the object's root group,
  rebuild only that object, close-up screenshot via `shot_relative`.
  Structure main() so it supports this: objects in a name -> builder
  map, scene-level setup (ambience/lights/ground) gated on `not only`,
  materials through `c.ensure_material` (returns the existing library
  material by name instead of stacking suffixed duplicates). Measured
  on creation 16: 182 vs 419 MCP calls for a one-ship change. EVERY
  new creation should wire this too.
- **FIRST use of a new MCP tool / shape / parameter goes into a
  30-second scratch-scene probe** (fresh scene, one shape, one
  screenshot) before wiring it into a full creation run. Two full
  rockfall runs died on exactly this (capsule `radius=`,
  chamfer-on-deleted-ids); the probe costs ~5% of a run.
- **Wrap the build in `common.fail_soft`** (2026-08-09; creation 17 is
  the pattern): `with common.fail_soft(c, base_path, failed_glb=None):`
  around everything after the Creation is constructed - a crashed build
  still screenshots the aftermath (`<base>_failed.png`, optionally saves
  a `*_failed.glb`) before the process exits, instead of losing the
  whole run's evidence. It also restores the wall clock if the crash
  happened mid-manual-settle. EVERY new creation wires this.
- When done: commit the script (see Conventions), then run it with
  `--windowed --no-save` so the user can watch it build; the editor is left
  open, and accepts the user's input once the script ends.
- **Tiny viewport in a windowed run (2026-08-11)**: after several
  `--reuse` scene close/reopen cycles the fresh scene's viewport window
  can spawn as a tiny corner window instead of taking the docked slot -
  kill and relaunch the editor (fresh launch restores the user layout).
- **Look nodes up by type, not bare name**: `create_shape` with a pooled
  brush names the library brush after the shape, so `get_node_details
  node_name="Ball 1"` can answer with the Brush entry (no transform).
  Filter `get_scene_nodes` by `type == "Mesh"` + parent instead.
- `--keep-windows` (common.standard_args, 2026-09-17; creation 21 and
  `--reframe` honor it): `presentation()` then never shows, hides or
  focuses windows - use it when running against a user's live editor,
  whose window visibility the editor persists to desktop_windows.json.
- **Wireframe overlay in screenshots**: the per-viewport Visual Style
  defaults come from `config/editor/default_viewport_config.json`, read
  at EVERY viewport construction (`make_viewport_config`). If the user's
  file has `edge_lines: true`, dense subdivided meshes read as black.
  There is no MCP toggle: back the file up, set both render styles'
  `edge_lines` false, create the scene (its fresh viewport picks the
  file up - no restart), and RESTORE the file when done.
- **GPU without working ray tracing**: `config/editor/erhe_graphics.json`
  `vulkan: {"_version": 2, "disable_ray_tracing": true}` keeps it off
  (Device_info::use_ray_query false; ray-trace renderer + lightmap baker
  report unsupported). The `_version: 2` is REQUIRED (versionless JSON
  parses as v1 and drops the field). Whether this machine needs it is
  recorded in `memory-bank/local/`.
- Outputs: screenshots `logs/creations/*.png`, headless-saved scenes
  `res/editor/scenes/creations/*.glb` (untracked; loadable with
  `load_scene`). Only the script is committed.
- `scripts/creations/common.py` is the shared API: scene bootstrap,
  look-at camera, material creation, graph builders, brushes, lights,
  physics helpers, screenshots, `group()` - plus module-level vector
  math (`v_add`/`v_cross`/`v_rotate`/...), `align_y_quaternion`,
  `probe_tilt` / `probe_pose` / `rest_rotation` / `body_axis_elevation`,
  `hierarchy_report`, and the randomized-placement kit promoted from
  creation 17 (`rand_quat` Shoemake, `tilt_yaw_quat`, `power_law_size`,
  `quantize_scale`, `sim(c, seconds)` manual-clock tick, `fail_soft`).
  IMPORT these, never re-derive them locally.
  Extend common.py rather than duplicating helpers - but keep
  per-creation code (L-system rules, critters) in the creation script.
- Runtime budget (measured 2026-08-08 against a live Release editor):
  queries ~10 ms, mutations ~15-25 ms, a posed shape (create + select +
  rotate + deselect) ~70 ms, get_scene_nodes on a 2400-node scene
  ~90 ms. Cost scales with CALL COUNT (a posed part is 4 calls), fixed
  sleeps and settle polls - not per-call latency. Every run prints an
  MCP telemetry summary at exit (per-tool counts + seconds); read it
  before optimizing anything. Background command timeout is 10 min;
  scenes of ~2500 nodes build fine.
- SETTLE SLEEPS dominate wall time, not MCP latency (2026-08-09,
  measured on creation 16: 411 -> 255 calls, get_async_status 60 -> 6).
  csg()/lattice_deform() ops on INDEPENDENT targets go out with
  wait=False + ONE settle() at the end of the builder; screenshot()'s
  settle is the backstop. presentation()'s hide pass runs once per
  scene automatically (was 147 set_window_visibility calls/run when it
  repeated per screenshot).
- `c.batch([{"tool": ..., "arguments": {...}}, ...])` (batch MCP tool,
  2026-08-08) runs N calls in one request, one editor frame and ONE
  undo entry - use it for burst construction (many create_shape /
  set_node_transform in a row) when telemetry shows call count
  dominating. Sub-call results come back in order; any sub-call error
  raises (earlier sub-calls stay applied). batch cannot nest and
  capture_screenshot cannot be inside one.
- **Clean images: `c.render_views(base, SHOTS, size)`** (creation 28)
  takes the same views as `screenshot_views` through `render_scene_image`
  and the scene's camera: the scene alone at a stated size, where
  `capture_screenshot` gives the whole editor window with its menu and
  tool bars at the size the window happens to have. Pass
  `render_size=` to `common.reframe` too; a reframe of the saved scene then
  gives the build's images pixel for pixel. Set the camera's field of view
  once (`edit_camera fov_y`, radians; 40 degrees keeps a building's
  verticals calm) so that a windowed showing frames as the images do.
- Screenshot from 2-3 angles per iteration
  (`c.screenshot_views(base, [(suffix, eye, target), ...])`) -
  composition problems (occlusion, a buried face, a floating prop) then
  surface in ONE iteration instead of one per rerun. Object-relative
  cameras: `eye, target = c.shot_relative(node_name, local_eye,
  local_target)` converts OBJECT-LOCAL offsets through the node's live
  world transform - no hand heading trigonometry for close-ups.
- **Never GUESS a framing distance - fit it**: `eye, target =
  c.frame(node_name, azimuth, elevation, margin=1.3)` (2026-08-09)
  reads the subtree's merged world AABB (`get_node_details
  subtree_world_aabb`, one call) and places the camera where the
  bounding sphere fills the view from the given direction, returning
  the pair for screenshot_views. A guessed eye can land INSIDE the
  object (the rockfall `_cactus` shot did, twice); a fitted one cannot.
  `shot_relative` stays for authored close-ups.
- **Probe the ACTUAL surface instead of guessing offsets**
  (`geometry_query` MCP tool, 2026-08-09): `c.closest_points(points,
  node_name="Hull")` returns closest surface point + unit normal +
  distance per input point in ONE batched call;
  `c.geometry_query([...])` also does raycasts (same mask as the
  viewport hover ray). Convex hulls bulge past their authored station
  points - place hull-hugging trim at `hit + normal * standoff` rather
  than iterating hug factors from screenshots (that guessing was the
  single biggest time sink of the sail-ships bow sessions). Probe
  choice matters: closest_point answers "nearest surface anywhere" and
  DRIFTS toward the bulkier body near curved ends - for "surface AT
  this station" cast a RAY from outside toward the centerline
  (creation 16 hull_surface()). The full hull-hugging band recipe is in
  `references/csg_hulls.md`.

## Scene-graph hierarchy (MANDATORY for all creations)

Every logical object (a plant, a robot, a prop, a craft) is ONE subtree
under its own group node, and nesting continues INSIDE the object
following its construction logic:

- `common.Creation.group(name, position, parent_node_id=None)` makes the
  empty root node. Children pass `parent_node_id=` on `create_shape` /
  `create_node` with **WORLD positions** - `create_shape` sets
  `world_from_node` first, then parents world-preservingly, and
  `create_node` inserts synchronously, so a just-created group/shape id
  is immediately usable as a parent. No reparent pass, no settle needed.
- **L-system structures mirror their bracket structure in the graph**:
  the turtle's bracket stack doubles as the node parent stack - each
  segment's parent is the segment it grew from (`[` pushes the current
  parent, `]` pops it); leaves/blooms/pinnae hang off their carrying
  segment; canopy clusters attach to the branch that contributed most
  tips.
- Non-L-system props nest by construction: mushroom group > stem > cap >
  speckles; moss on its rock; a fallen log carries its stubs, moss and
  colonizing mushrooms on the log node; a lamp's shade/bulb/light are
  children of the swinging rod.
- Children under rotated parents keep working with world positions and
  global-space `transform_selection` - creation 8 (lamp) and 10 (deep
  glade) rely on this.
- Verify with `get_scene_nodes` (`parent` / `parent_id` fields): count
  root-level nodes (should be ~one per object + camera/floor/lights) and
  the depth histogram. Reference: forest glade = 742 nodes, 37 roots,
  depth up to 7.

## Transform gotchas (cost real debugging time - trust these)

- **Pose at creation**: `create_shape` takes `rotation_xyzw`, `scale`
  (number = uniform brush bake, collision follows; [x,y,z] array = node
  TRS scale, visual only - pair with motion_mode "none") and `mass`
  (dynamic parts; inertia rescales). One call replaces the old create +
  select + rotate + deselect sequence, which was 69% of a big scene's
  MCP time.
- **Geometry reuse (2026-08-09)**: `common.shape()` pools by shape type
  + geometry parameters - repeated calls place instances of ONE
  content-library brush (`create_shape add_brush` once, `place_brush`
  after), so N same-shaped parts cost one geometry + GPU allocation and
  save/load as one glTF mesh with N node references. Free win: keep
  geometry parameters identical across repeated parts (quantize instead
  of jittering slice counts / radii); vary look per instance with
  material, node scale ([x,y,z]) and pose, which stay per-instance. A
  NUMBER bake scale builds one primitive per distinct value (memoized) -
  fine for a few sizes, wasteful for per-part random scales. Pass
  `reuse=False` if a placed instance must not register a library brush
  at all; geometry ops are safe on shared instances - they REPLACE the
  mesh's primitives, so the edited instance silently goes private while
  the others keep sharing. Brushes appear in the scene's Content
  Library (Brushes folder) and persist in the saved .glb via
  ERHE_brushes.
- **Unit-geometry parts**: for procedurally SIZED visual parts (jittered
  lengths/radii would defeat the pool), use `common.part()` - a unit
  box/sphere/cone brush shared per proportion key, sized per instance
  with node TRS scale (cone taper quantizes to 0.1 steps; it is baked
  geometry). Node scale scales the whole subtree, so `part()` keeps the
  scaled mesh a LEAF: pass `as_parent=True` when the part will carry
  children and it inserts an unscaled pose node as the attach point.
  NOT for physics parts - collision shapes and body shape="auto" hulls
  ignore node scale, so sway spines and static colliders keep `shape()`.
  The pose node is RIGID (position + rotation, no scale; server-side via
  place_brush pose_node), so joint carriers on pose nodes keep the same
  rotated constraint frames a mesh carrier would have.
- **Batch placements**: `batch = c.part_batch()` collects parts and
  `batch.flush()` places them all with ONE `place_brush_instances` call
  (one round trip, one editor frame). `batch.part()` returns a handle
  usable as the parent_node_id of LATER parts in the same batch
  (server-side parent_index) - whole branch chains batch; handles
  resolve to real node ids at flush. Only spines/statics interleave:
  create them with shape() (real ids), flush part batches around them.
  Pilot numbers (windswept glade, 2026-08-09): baseline 37.6 s wall /
  3060 MCP calls / 18.5 s MCP; unit-parts 33.0 s; + batching 25.8 s /
  1099 calls / 5.8 s MCP (~2900 placements in 66 batch calls, 0.4 s);
  create_shape 2231 -> 170; viewport frame ~9.6 -> ~8.2 ms.
- **`set_node_transform`** sets a node's transform by id/NAME with NO
  selection: ABSOLUTE semantics, all provided components in one call,
  undoable, rigid body teleported to the pose. It retries client-side
  ('Node not found') while a same-frame insert is pending - rotating a
  just-created light by name needs no settle() anymore. Prefer it over
  select_items + transform_selection everywhere (selection has a side
  effect: gizmo rebind).
- `transform_selection` (when you do use it) applies **ONE component
  per call** (translation OR rotation OR scale); combined calls
  silently drop components.
- Geometry ops (remesh / decimate / smooth / chamfer / merge_faces /
  catmull_clark) accept `node_ids` / `node_id` / `node_name` +
  `scene_name` since 2026-08-08 - no select_items dance; the previous
  selection is restored server-side. The Laplacian `smooth` op has no
  visible effect (see `references/csg_hulls.md`).
- Align-to-direction quaternion (chained cones, blades): axis MUST be
  `cross(+Y, dir) = (d.z, 0, -d.x)`. The mirrored sign renders every
  chained segment tilted opposite its chain step -> gapped "dashed"
  trunks. Import `common.align_y_quaternion` (or
  `axis_angle_quaternion`); never re-derive by hand.
- Rotation pivots at the **node origin** (= cone base for base-origin
  cones). No bbox-center compensation.
- Non-uniform scale then rotation, as two sequential calls, composes as
  local TRS: elongated-Y sphere + align rotation = a blade pointing any
  direction (petals, pinnae, cut-face discs). UNROTATED anisotropic
  scale stays world-axis - orient every elongated part explicitly.
- Box `size` is plain world [x, y, z] extents (the old Create_box
  swap_xy quirk was fixed in the editor 2026-08-08; common.shape() no
  longer compensates - do not swap anywhere).
- Cone base sits at the node origin, +Y up, `height` upward; box and
  sphere are center-origin. Capsule is center-origin, length along Y.
- Debug recipe for placement bugs: build an ISOLATED minimal repro in
  the running editor (e.g. a 3-cone chain at 45 deg), then compare
  `get_scene_nodes` TRS against expectations, then screenshot.

## Kit pieces and group-file graph meshes (creation 28)

- **Kit pieces**: one `level_place_pieces` call per object with
  `parent_id` = the object's group id; a piece that lies IN another (the
  goods of a crate) names it with `parent_index`, the index of the earlier
  piece in the same call. Positions stay world positions. `materials` maps
  a slot to a palette name or to a material of the scene (`make_material`).
  A parameter that a shape derives from its seed (`prop.barrel` height) is
  refused unless `"derive": []` is in the same `parameters`.
- **Poses of kit shapes** are in the shape's description
  (`level_get_kits`): a `prop.cog_wheel` lies flat with its axis along Y,
  so a quarter turn about X hangs it on a wall that faces +Z, its origin on
  the wall face; leaning by an angle a about X, the origin goes to
  `y = R sin(a)`, `z = wall + R cos(a)`. A `prop.bracket` turned half about
  Z carries a shelf: origin at the underside of the board, `z = wall +
  depth / 2`. Spin a hung wheel about its own axis with `quat_mul(on_edge,
  about_y(angle))` - the local turn goes on the RIGHT.
- **A graph mesh from a group file**: `create_graph_mesh`,
  `geometry_graph_add_node`
  `group` + `geometry_graph_set_parameter {"path": ..., "values": {...}}`,
  an `output` node `{"name", "material"}` connected to the group's output
  slot (the index of the name in `get_geometry_graph` ->
  `node["group"]["interface"]["outputs"]`), then `create_node` +
  `set_node_graph_mesh`. An Output node publishes ONE mesh: one Graph Mesh
  per mesh output shown. `get_geometry_graph` is the evaluation barrier;
  read the two nodes' `warnings` there and print them.
- **Leave the Graph Mesh in the scene's "Graph Meshes" Scope** (no
  `parent_id`): one created under an Xform comes back from a save and load
  as an untyped prim beside a second asset `<name>_1`. Its name is unique
  in the scene, so start it with the object's name (`"Bench: ..."`) and
  let `--only` delete the Graph_mesh prims with that prefix
  (`delete_nodes ids=`) together with the object's group.
- **`set_node_graph_mesh` finds its node by NAME**, the first of that
  name: a bound node named as its group binds the group. Name the node
  `<exhibit> - <output>`.
- **Check the saved scene, not only the build**: `--reframe` the saved
  .glb and compare its images with the build's. They are equal when the
  file holds the scene; both traps above showed only there.
- **Build at the origin, measure, then place**: the outputs of a
  demonstration file lie where its own layout puts them, metres apart.
  Make the exhibit's group at the origin, bind its nodes there, read
  `c.subtree_world_aabb(group_id)` (an id: exhibit names repeat), then
  one `set_node_transform` of the group with a uniform scale, the rotation
  and the translation that puts the base centre of the rotated, scaled
  bounds on the spot. Outputs that belong together (the faces of one solid
  by tag) go into ONE group and keep their relative places.
- Rows on a bench: lay the measured widths side by side and print a
  warning when the row is wider than the board - the first run then tells
  every scale to change, instead of one per image.
- Flat parts (plates of regions) read badly lying on a bench seen from
  the yard: lean them on the wall (68 degrees about X, back edge on the
  wall face). A set of loose flat parts needs a panel under it before it
  can lean; add a thin box to the group before measuring.

## Materials & appearance

- `common.make_material(name, **fields)` CREATES a fresh material via
  the `create_material` MCP tool (2026-08-08) - no more 12-metal pool
  budget or copy_library_item fallback; make as many as the scene
  needs. Fresh materials are plain (no textures, isotropic BRDF,
  non-metal white), so `clear_textures` is a no-op kept for old call
  sites. Always set `metallic` and `base_color` explicitly - defaults
  are white non-metal, NOT the old stock-metal look.
- (Scene libraries still ship the 12 stock metals; they default to a
  circular-brushed anisotropic BRDF that draws an X/ring pattern per
  UV tile - avoid claiming them directly.)
- Translucency: raster transparency is selected by
  `blending_mode="alpha_blend"` + `opacity` (opacity alone renders
  OPAQUE; `transmission` only affects the ray tracer). Glass ~0.16
  opacity, water ~0.55-0.7 over a bright seabed, UFO shells ~0.30.
- Metals under the procedural sky: `metallic` 0.9 turns flat faces dark
  and olive (there is only the sky to mirror); the kit palette's 0.4 - 0.6
  with a bright base colour reads as steel, brass and copper (creation 28).
- Window glass in an open kit window: one thin box in the middle of the
  wall's thickness behind all the openings, dark blue-grey,
  `blending_mode="alpha_blend"`, `opacity` ~0.6.
- Emissive: `emissive=[r,g,b]` with values ~2-3.5 for visible glow.
- Procedural texture graphs (`c.texture_graph` + fbm/noise/colorize ->
  output, `bind_material_texture`) give sand/granite-style surfaces;
  box-face UV tiling repeats per face at box default steps.
- **Texture slots default to clamp-to-edge** (2026-08-10): a material
  slot without an explicit sampler renders clamped, so any UV that runs
  past [0, 1] smears the edge texel into stripe bands. Tiling textures
  need `bind_material_texture(..., wrap="repeat")`, which routes through
  the `edit_material` per-slot sampler args (`wrap` string or [u, v]
  pair: repeat / clamp_to_edge / mirrored_repeat, plus `min_filter` /
  `mag_filter` nearest|linear). The Properties window has matching
  Wrap/Filter rows per bound slot.

## Lighting

- Sky: `ambience(sky={"_version": 3, "enabled": True, "mode": 1})` for
  the physically-based blue atmosphere; `enabled` without `mode: 1`
  keeps the gray checker (mode 0 = gradient/checker), and without
  `_version: 3` the versionless JSON parses as v1 and drops fields.
  Indoor scenes: `sky=False` + dark `clear_color`.
- Point lights need intensity in the hundreds at room scale (150-400);
  they also wash large areas fast - accent glows want intensity < 100,
  range < 8 (a 320-intensity portal light turned a whole island pink).
- `cast_shadow=False` on fills avoids floor shadow blotches; keep ONE
  shadow-casting key light to ground objects.
- Directional sun: create, then rotate the node - light aims down -Z;
  pitch about X then yaw about Y (`quat_mul(qy, qx)`); pitch -134 deg ~
  45 deg elevation, -168 deg ~ dusk.
- Camera: `place_camera(eye, target)`; `exposure()` if needed. Check
  every screenshot for objects occluding the camera ray and for the
  floor's horizon edge (floor boxes want ~60 m for eye-level cameras).
- **Ground beyond the shadow fit renders as a hard dark band** (creation
  17): keep the WHOLE ground box - including its diagonal corners -
  inside `shadow_range` (500 m ground + 40 m range drew a giant dark
  trapezoid; a 160 m ground left a corner wedge past its 90 m range).
  Make the ground a THIN slab (0.08 m) so its unlit side face at the far
  edge reads as a hairline instead of a dark bar.
- Ground textures: a box face has ONE UV tile, so noise scales must be
  huge (fbm scale ~90 on a 110 m plane) or the pattern stretches to
  featureless flatness; and watch value-noise cell size - `noise` size 9
  = 12 m cells that read as a regular checker from a raised camera
  (size 48 keeps grain ~2 m).
- **Set up lights + `shadow_range()` FIRST** (before any geometry) so a
  windowed viewing is lit and shadowed from the first shape onward.
  `shadow_range(value)` also sets the camera far clip to `value` - for
  big open scenes pass `z_far` explicitly (e.g.
  `shadow_range(160, z_far=900)`) or the ground/sea plane far-clips
  into a hard horizon band.
  Light nodes insert on the NEXT frame (unlike create_node's synchronous
  insert); rotate the sun with `c.set_node_transform("<light name>",
  rotation_xyzw=q)` - its not-found retry rides out the pending insert,
  no settle() needed.
## Domain recipes (references/)

Stable domain knowledge lives in `references/` next to this file - read
the relevant file(s) BEFORE building in that domain, the same way this
file is read before any creation work:

- `references/vegetation.md` - L-system plants and trees
  (lsystem_trees.py species system), the one-spine physics LOD, sway
  motor rigs, sibling-spine collision filters, scene wind + tuning
  tables. Creations 9-10, 13, 15.
- `references/physics_rigs.md` - joint plumbing (anchors, limits,
  drives), play/stop semantics, ragdolls, load-bearing motor rigs
  (the standing spider), pose probes and collision chains (Newton's
  cradle ball gap per backend). Creations 7-8, 14, 21.
- `references/csg_hulls.md` - CSG carving (batched tools), authored
  convex-hull silhouettes, lattice/FFD deformation, bent-strip trim,
  probed hull-hugging bands, ship-scale composition. Creation 16.
- `references/settling_rock_piles.md` - the manual simulation clock
  (advance_time), deterministic settles, whole-scene plays, staged
  construction (the cairn), rock piles, chamfer batches, dunes and
  cacti. Creation 17.
- `references/blades_sweep.md` - the sweep shape for blades / leaves
  (agave rosettes). Creation 17.
- `references/geometry_graph_sculpt.md` - smooth organic bodies as live
  geometry graphs (box -> lattice FFD -> subdivide via MCP: offsets array
  layout, station-squeeze sculpting, cap rounding, cross-section shaping,
  probed attachments). Creations 18-20.

## Conventions

- Commit message: `scripts/creations: <scene> (<hook>)` + a body that
  records WHY and any debugging lesson; end with the attribution trailer
  the session's commit guidance gives. Only the script (and common.py changes) are committed; the user
  pushes.
- Agent memory and doc/plans/open_items.md only POINT at git log and this skill -
  do not grow commit ledgers in them; git log is the history.
- MCP node/material ids are per-session - never hardcode them.
- **Box "steps" means SUBDIVISIONS since 2026-08-10** (breaking change,
  user-approved): the create_shape/place pools still use the "steps" key,
  but the value is now interior subdivision planes per axis - s gives
  s + 1 cells, 0 = vertices only at that axis' min/max corners. The old
  semantics produced 2*s cells, so existing scripts get roughly half the
  resolution they used to; bump values where a lattice needs interior
  vertices. The geometry-graph Box node parameter/serialized key is
  renamed "subdivisions" outright.
- `select_items` requires `scene_name`. `place_brush` takes the full
  placement set since 2026-08-09 (rotation_xyzw, parent_node_id, name,
  scale number-or-array, mass, motion_mode incl. "none", brush_name) -
  identical to create_shape's instance parameters.

## Test assets (creations 22-23)

- An asset other scenes IMPORT is `c.export()`ed; an asset opened as a
  scene that must keep erhe-only state (Ik.* values, joint prims' names and
  `active`, library items) is `c.save()`d and opened with load_scene.
- A new scene's library ships ~100 default brushes (~5.6 MB of geometry in
  the file): when the asset's parts use `reuse=False` (no brushes of its
  own), `delete_nodes names=["Brushes"]` before the save.
- Keep the case tables at module level so a verify script imports them
  (`scripts/joint_constraint_assets_verify.py` is the pattern) instead of
  restating the cases.

## Open bugs (workarounds in place; fix only if asked)

- Files saved before the 2026-08-10 graph-mesh material export fix lack the
  material outright; re-save them from a fresh build.
