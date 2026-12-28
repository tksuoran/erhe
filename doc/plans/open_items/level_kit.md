# Open items: Level kit, layouts, curves, foliage

Status: in progress

One topic of `doc/plans/open_items.md`, which states the rules of the list.

Read first: `doc/editor/level_tools.md` (over 7,000 lines: read the sections
an item names, never the whole), `memory-bank/topics/level_tools.md`; foliage
wind: `memory-bank/topics/foliage_wind.md`.

The items on costs that grow with the number of foliage items or mesh nodes
(the first ones below) were measured in the scale step of the foliage paint
tool (`doc/editor/level_tools.md` "Foliage paint", Scale): headless editor,
one support carrying 1,000 items.

## An agent can close

- Two slow test cases with MSVC Debug: `Kit_derive.derived_values_are_accepted_and_walkable_at_other_level_lengths`
  (790 s on a busy machine, more than the 600 s limit of its shard) and
  `Kit_shape_files.every_seed_of_a_seeded_file_gives_a_shape_of_its_own` (399 s).
- A NaN that a geometry graph computes, such as the radius `(-1) ^ 0.5`, ends the
  editor at an `output` (`ERHE_VERIFY` in `Build_context::build_vertex_position()`)
  and at a `lattice` (cause not looked at). The node that makes the mesh should refuse the number.
- `Level_kits::build_auto_connections()` (`level_kits.cpp`) reads the
  connectors of every kit piece of the scene when a changed piece has typed
  connectors (a wall; a piece without them reads nothing), about 7 us per
  piece in Debug. It should read only the pieces near the changed ones.
- `gather_attachments()` (`level_kits_attachment.cpp`) runs three times
  per follow operation in a scene with connections, each a scan of the
  scene with a hash map of its own; one gather per follow operation serves
  all three.
- Every step of a parameter row or handle drag runs the release's whole follow
  operation, so it gathers the scene's attachments each time
  (`Level_kits::show_parameter_step()`); one gather at the drag's begin could
  serve its steps.
- The carry of a surface attachment is one surface search per item
  (`Level_kits::compute_surface_carry()`): a shape change of a support with
  1,000 items takes 0.31 s in Debug, at every step of a live parameter drag
  too, nearly all of it rays tested against the box of every item. Casting
  them against the support alone would make the carry linear in the count.
- A saved scene carries each item's mesh, about 26 KB per item (36.6 MB
  at 1,200 items, 109 MB at 5,000), and the open uploads all of it before
  the kit refresh points the items at the shared kit brushes. Kit pieces
  need a saved form that names the kit brush and carries no mesh.
- Kit brushes are held only weakly, so every stroke and every scene open
  makes the brushes of its palette's variants again: about 1 s in Debug
  and 80 ms in Release on the first stamp of each stroke. The tool's
  palette can hold its brushes while the tool is active.
- Scene open: after the rendergraph prepare one frame takes 0.49 s at
  1,200 mesh nodes and 4.9 s at 5,000 (Release), growing faster than the
  node count (likely the raytrace scene preparation); open until idle is
  2.4 s and 13.5 s. In Debug the open of 1,400 items takes 74 s.
- A reopened scene runs about 1.5 ms per frame slower than the same scene
  before its save (the cause is not known).
- Items painted in one MCP call stay out of the raytrace scene's BVH for
  30 commits, so the rays of that call's later stamps test the box of each;
  interactive painting commits once a frame and is not affected.
- Kit pieces refresh over frames after a load (`doc/editor/level_tools.md`
  "Persistence"); three edges of that window remain. A parameter edit made
  and undone before the piece's turn leaves the piece without its brush
  (undo restores the loaded mesh and no brush placement, and the queue has
  passed it), and a copy made in the window is not queued; Level Check then
  reports it until the scene reloads. The navigation item installs when the
  last piece is refreshed and replaces a navigation clear or settings edit
  made in the window. The raytrace kickoff of the open still works on the
  loaded primitives that the refresh replaces (worker time only).
- Importing the same erhe glTF twice into one scene keeps the file's node
  uids (`resolve_object_uids` in `gltf_fastgltf.cpp`), so two live nodes
  share each uid; uid-keyed lookups across them are ambiguous (kit
  attachments treat such a uid as dormant / inert).
- Derived walkability at other level lengths: the derive ranges of six built
  kit shapes are stated in modules or wall heights while their walkability
  checks use the agent's fixed size, so at other level lengths derived
  values fail the check (`editor_level_tests`
  `Kit_derive.derived_values_are_accepted_and_walkable_at_other_level_lengths`
  leaves them out by name and records the counts; of 300 seeds): at module
  0.5 m and wall height 2.5 m the wedge 97, stairs 97, floor slab 141, arch
  150, land mass 21, shore 21; at module 1 m, wall height 2.4 m the arch 79;
  at module 2 m, wall height 2.4 m the arch 54; at module 0.25 m nearly all.
  The torii and the tower state their agent-bound sizes in meters
  (`doc/editor/level_kit_shapes.md` "Derive ranges").
- **25.** Level kit level of detail: convert the remaining shapes to the shared
  `detail` parameter, curved ones first, then automatic LOD chains
  (`doc/plans/level_kit_detail.md`).
- **21.** Foliage paint tool (GitHub issue 302): steps 1 - 8 are built and
  committed; step 9 is in progress - read
  `doc/plans/foliage_paint_tool_implementation.md` "9 Final pass" first
  (uncommitted fixes of a coder may be in the working tree, its report in
  `logs/foliage_final_fixes_report.md`). Then the user's windowed test
  and rulings (`doc/plans/foliage_paint_tool.md` "For the user to rule
  on"), then the push.
- **52.** Level kit shapes as geometry graphs, 26 of 104 remain: read
  `doc/plans/level_kit_graph_shapes.md` "Porting the remaining shapes" first and
  go on with "Next steps". The user's windowed test and decisions of the
  schematic are in `doc/plans/schematic_view_and_graph_shapes.md`.
- USD import and export take `Light`'s spot angles, which are across the cone,
  for UsdLux `shaping:cone:angle`, which is from its axis
  (`spot_angles_from_cone()` and `cone_from_spot_angles()` in
  `usd_conversions.hpp`): cones of USD files come in half as wide as they are.
  The glTF side had the same fault and is fixed. The fix widens the cones of USD
  scenes saved before: the user decides.
- Collision hulls that Box3D refuses: resizing an `industrial.tank` logs
  "b3CreateHull failed for 112 points" and "body 'Tank': convex hull shape has
  no valid hull and was not attached", so the tank has no collision. Other
  shapes log the hull message too (55 to 152 points; a full
  `level_tools_verify.py` run shows them), and a `machine.washer` of the form
  `lock`, diameter 0.5, thickness 0.002 gets a hull of 0 vertices. Start with
  `box3d_hull_builder.cpp` and the edge limit in `doc/erhe/box3d_physics.md`.
- Geometry Graph window: a node added at (320, 0) came back at (0, 0) after undo
  and redo, seen in `kit_shape_graph_verify.py --only-interface`; the cause is not
  traced.
- An instance of a kit shape's group in an ordinary geometry graph takes the raw
  number of a default that is scaled by a level length, so a door wall there is
  1 m high and folded. The user decides whether it takes the lengths of the
  scene's level; the shape's own graph and its pieces do.
- A doubled point in the `profile` of a loft or sweep probably gives a band
  without texture length (`check_along_profile()`); not tested.
- `architecture.roof` as a pyramid of pitch 60, four to five times as long as wide,
  has two corners that almost meet at single values (32 of 18,720 swept), where a
  corner of a hip's cap crosses the middle. Only the tests check for it.
- 10 of 128 smooth scallops of nature.shell (ribs 7 - 12, seeds 8, 9 and 12)
  fail check K6 at 1 - 3 corners near the umbo; no test pins them. The ears
  had the same fault and end in a hard edge now.
- geogram fork: after a parallel loop the calling thread keeps a pointer to a
  freed `Thread` (TBB manager, `basic/process.cpp`), found under `repair` with
  ThreadSanitizer. Reset it after the loop.
- Auto-connect grows with the square of the pieces that change together: the
  pair loop of `Level_kits::build_auto_connections()` takes 24 ms for 100 walls
  and 89 ms for 200 (Debug) at each step of a drag that changes them all. Find
  the connectors by position.
- Regenerating a kit layout of 500 children takes over 5 s (Debug) and blocks
  the main loop; find the cause (`scripts/schematic_verify.py --only-scale`).
- Parameter handles, possible extensions (`doc/editor/level_tools.md` "Parameter
  handles"): an arc handle for angles, one drag for several selected pieces of
  one shape, handles on the Brush tool's placement preview, corner and edge
  handles that set two sizes.
- Kit items, further targets and sources (`doc/editor/level_tools.md`
  "Dragging a kit item"): the foliage tool palette accepts a dragged kit item
  (user, 2026-11-22: "later also to foliage tool palette"); a kit slot dragged
  from the Inventory window into a viewport places its piece; the hotbar
  overlay itself accepts drops; the XR radial menu shows a kit slot's
  thumbnail. For the user to review: a drop places one piece and leaves the
  tool as it was, a non-chosen row carries the shape's defaults, a kit slot's
  values are used as stored (not resolved against the scene's lengths again),
  and a kit slot in the Inventory grid activates on a click.
- Loading a scene builds the collision mesh of every kit piece on the main thread
  (`Gltf_load_task::tick()`, `import_gltf_physics()`, Jolt `MeshShape::Create`): in a
  Metal Debug build the one big scene of `scripts/kit_shape_files_verify.py` gives no
  MCP reply within the server's limit. Build them on a worker or take them from the prepared data.

## Needs another platform or hardware

- `scripts/kit_shape_files_verify.py`: collision hulls differ between the C++ shape and its shape file, three on an ARM Mac (43
  and 42 points, 53 and 52 points, a reach of 0.00830 and 0.00898; the meshes are the same), one on Windows (43 and 42 points,
  in 2 checks, with Jolt). The first report found them equal on x86. The cause is not known.
- `editor_level_tests` `Kit_texcoords.*` on macOS arm64 and on Linux with Jolt:
  the scallop shell no longer sits on the K6 limit; run on Linux with Box3D
  only.
- Parameter handles in XR: the drag with a controller trigger is neither
  compiled nor run (`doc/editor/level_tools.md` "Handle drags"); the readout is
  drawn in viewports only.
- Level tools, windowed Metal: a path stairs control point drag shows no
  stale staircase geometry (the mesh upload order is verified headless
  only).

## Needs the user

- **15.** Level tools: the user's windowed review of the steps built on
  2026-11-18 (`doc/plans/level_tools_implementation.md` "Built"), then the
  push (U58).
- **17.** Level kit connections: every step is built. The user's windowed test
  ("User test (windowed, pending)") and rulings ("For the user to rule
  on") of `doc/plans/level_kit_connections_implementation.md`, and the
  review of design K0. Riders (`doc/plans/level_kit_connections.md` C10, design
  K13) are built and the user verified them windowed; open is the
  review of the choices of ruling L26, and the full verify scripts and
  `ctest` before the push.
- **20.** Level kit surface attachments (GitHub issue 304): every step is built.
  The user's windowed test ("State") and the review of the planner's
  choices ("For the user to review") of
  `doc/plans/level_kit_surface_attachment.md`.
- **28.** Foliage wind animation: every step is built and the gates pass; the
  user's windowed test and rulings, then the push
  (`doc/plans/foliage_wind.md` "User test"). Working notes:
  `memory-bank/topics/foliage_wind.md`.
- Kit shapes: `nature.hill` takes at most 60 segments (the triangle ceiling
  binds at every in-range value), so a piece saved with 61 - 64 segments
  no longer reads its parameters; for the user to rule whether such pieces
  read clamped.
- **24.** Level kit shared points: the user's later pick of the deferred joins
  (tower merlons, roof courses, entablature, nut, container, stairs, stone
  lantern): `doc/plans/level_kit_shared_points.md` "Not yet fixed".
- **26.** Level kit normals: the default shading of the rocks, the cliff and the
  land mass, and a review of the other shapes' defaults
  (`doc/plans/level_kit_normals.md` "For the user to decide").
- **18.** Kit layout composition (GitHub issue 301): the user's rulings on the
  open questions of `doc/plans/kit_layout_composition.md`, then its build
  order.
- Kit item drag and kit slots (`doc/editor/level_tools.md` "Dragging a kit
  item", "Kit slots"): checked headless only (`level_tools_verify.py
  --only-kit-drag`, `--only-kit-slots`); the windowed drag from the Level Kit
  window into a viewport and onto Inventory slots, and the load of saved kit
  slots from `user_state.json` in a normal session, have not run by hand.
- `scripts/level_test_session.py` (the hand-off script of
  `doc/agents/editor_runs.md` "Handing the editor to the user") has not been
  run end to end: it was written on 2026-11-15 while the user's editor was
  open, and only its read-only queries were checked against that editor. Run
  it at the next hand-off and fix what fails.

## On hold

- **16.** Level tools and curves: the "On hold" steps of
  `doc/plans/level_tools_implementation.md` "Next steps" and the "Steps" of
  `doc/plans/curves.md` wait for the user to make them active.
- **43.** Retire `doc/plans/level_kit_texcoords.md` (all units done, the user
  deferred this 2026-12-12): conventions, mechanism and checks into the
  subsystem documents, its "left for later" list into this file, code
  comments repointed, the plan deleted.
- A scene row's context menu in a docked Scene Hierarchy window closes in
  the frame it opens, while a foliage stroke is held, once the
  `level_tools_verify.py` group "Level Kit window foliage brush" has run in
  the same editor (`--mothballed --groups "Level Kit window foliage
  brush,foliage tool"`, step 9); alone it stays open. Cause not found.
