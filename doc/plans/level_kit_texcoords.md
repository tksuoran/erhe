# Level kit texture coordinates

Status: proposed

Kit pieces get texture coordinate set 0, written by the shape generators
through `Kit_mesh_builder`, and tangents made from it, so a tiling material
(brick, stone, wood, metal, with a normal map) reads right on every kit
shape. This plan extends `doc/editor/level_kit_shapes.md` "Shared
construction" and `doc/editor/level_tools.md` "Kit brushes", and follows the
conventions of `doc/erhe/geometry.md` "Shape texture coordinates".

Unit A1 is built. The open decisions Q1 - Q6 ("For the user to rule
on") are answered before unit P3 starts; P1, P2 and A1 - A4 do not depend
on them. The order is A1, P, A2 - A4, R1, B, C, D.

## Rulings

- U1 (user, 2026-12-11) The per-facet texture coordinates that
  `Geometry::process()` writes into set 1 serve the brushed metal effect on
  platonic and Johnson solids; they are not the texture coordinates of kit
  pieces and set 1 stays as it is. Kit pieces get set 0 from their
  generators ("option C").
- U2 (user, 2026-12-11) Set 0 holds generator-authored coordinates only.
  The four alternatives the user rejected stay out: per-facet unit-disc
  coordinates in set 0, one generic box projection as the main mapping,
  an xatlas unwrap, triplanar mapping in the shader.
- U3 (user, 2026-12-11) The building block shapes carry parametric
  coordinates, and those are the default source of texture coordinate 0.
  A flat-face projection is never the default: it is a helper a generator
  calls by choice for a face group (T4), and a facet that nobody gives
  coordinates has none, which check K1 reports.
- U4 (user, 2026-12-11) Before coordinates are authored face by face, a
  pre-step looks for reusable shared building blocks among the hand-built
  faces and moves the generators onto them (units P). Kit shapes may change
  through it: no content that matters is built from kit shapes, and no
  older kit shape, former build or former shape id is kept for backward
  compatibility.

## Source facts

Read from the tree at `1aa29c69d`.

- S1 Shapes are built by 20 files `src/editor/level/kit_shapes_*.cpp`
  through `Kit_mesh_builder` (`kit_mesh_builder.hpp`). Builder call counts:
  `add_box` 306, `add_beam` 47, `add_ring_solid` 29 (paired caps 3),
  `add_prism` 25, `add_x_prism` 9, `add_band` 5; hand-built `add_quad` 483,
  `add_triangle` 366, `add_polygon` 151, `add_vertex` 651. `add_mesh` is
  called from `kit_leaf.cpp` only (`add_leaf()`, `add_kit_sweep()`).
- S2 Most hand-built faces sit in file-local strip helpers and loops. An
  `add_lathe(Kit_mesh_builder&, const Placement&, const Lathe&)` with the
  same body is repeated in seven files (`kit_shapes_extra_01_08`,
  `extra_09_16`, `extra_17_24`, `extra_25_32`, `extra_33_36`,
  `machine_01_08`, `machine_09_18`; about 90 call sites). Other file-local
  helpers: `add_tube` (`extra_09_16`), `add_ring` (`machine_09_18`),
  `add_section_lathe`, `add_round_lathe`, `add_cylinder` (`classical`),
  `add_lathe` (`architecture`), `add_lantern_lathe`, `add_arch_band`
  (`build_21_24`), `add_window_band`, `add_window_lining`, `add_blade`,
  `add_tuft_blade` (`build_13_16`), `add_strip_prism`, `add_bamboo_leaf`
  (`build_17_20`), `add_extruded_section`, `add_ring_corners`,
  `add_ring_bands` (`roof`), `add_ring_band`, `add_fan_above`,
  `add_fan_below`, `add_leaf_clump`, `add_broadleaf` (`nature`).
- S3 The material slot is builder state: `set_slot()` applies to the facets
  added after it, stored per facet and written as the facet attribute
  `c_kit_slot_attribute`.
- S4 `Kit_mesh_builder::write()` writes positions, facets, slots, the wind
  vertex attributes and the corner normals at hard edges and smooth
  vertices. `extract_kit_slot_mesh()` copies positions, those corner
  normals and the wind attributes, and nothing else.
- S5 `process_kit_geometry()` (`kit_geometry.cpp`) runs
  `Geometry::process()` with connect, build edges and facet texture
  coordinates, then `set_crease_corner_normals()` by the shape's shading.
  `make_kit_geometry()` processes the whole mesh; `make_kit_part_geometries()`
  extracts one mesh per slot and processes each. The layout child brush
  path (`level_kits.cpp`, the brush of a stairs insert or a polygon floor,
  meshes from `stairs_mesh.cpp` and `floor_polygon.cpp`) runs the same
  flags and its own crease pass.
- S6 `process_flag_generate_tangents` calls `compute_mesh_tangents()`
  (MikkTSpace), which reads corner texture coordinate 0 (then the vertex
  value) and writes corner and facet tangents and bitangents, `w` the
  handedness. `Primitive_builder` takes a corner tangent first and falls
  back to a basis made from the normal when a mesh has none.
- S7 `Primitive_builder::build_vertex_texcoord()` takes the corner value
  first; corners of one vertex with different values become separate GPU
  vertices.
- S8 A scene stores a piece as shape id and parameter text
  (`write_kit_piece()`); the mesh is generated again at load and cached in
  memory by `Level_kits::get_mesh_key()`. No file holds a kit mesh, so no
  file version changes.
- S9 `Level_kits::mirror()` turns a piece with a rotation
  (`mirror_pose()`); node scale stays positive and the mesh is never
  reflected.
- S10 `check_kit_mesh()` (`kit_shape_checks.cpp`) checks topology,
  convexity, planarity, winding and shared positions; it reads no texture
  coordinate. `check_kit_shape()` runs it per row of the tables
  `test/kit_shape_rows_*.cpp` in `editor_level_tests`.
- S11 `render_scene_image` takes `shader_debug` (4 tangent, 5
  vertex_tangent_w, 6 bitangent, 7 texcoord_0;
  `erhe_scene_renderer/shader_key.hpp`). `scripts/level_shape_render.py`
  renders each shape on a pad; `scripts/level_shape_contact_sheet.py` joins
  its images.

## Conventions

The mapping rules. T1 - T4 and T9 - T11 follow from U1, U2 and
`doc/erhe/geometry.md`; T5 - T8 state the recommended answer of the
question each names.

- T1 Texture coordinate 0 is a corner attribute
  (`Mesh_attributes::corner_texcoord_0`), present on every corner of every
  facet a generator makes.
- T2 Coordinates count tiles and are not normalized: one tile is
  `c_kit_metres_per_tile` metres (Q1) on every kit, and a material's own
  scale sets the look. A piece made larger by its parameters shows more
  tiles, never larger ones.
- T3 Image row 0 is at `v = 0` and the map is unmirrored seen from outside,
  so every tangent `w` is +1.
- T4 A face group a generator chooses to project (U3) maps in its own
  plane, without stretch, from a texture
  frame (origin, x axis, up axis; the piece's own frame by default). With
  `n` the face normal: `u_dir = normalize(cross(up, n))`, or the frame's x
  axis when `n` is along `up`; `v_dir = cross(u_dir, n)`;
  `(u, v) = (dot(p - origin, u_dir), dot(p - origin, v_dir)) / tile`. On
  axis-aligned faces this is the table of the subdivided `make_box()`; on a
  slope `v` runs down the slope. Coplanar faces of one frame continue each
  other, and so do pieces placed a whole number of tiles apart.
- T5 A long member (`add_beam()`, a sweep, a rail, a pipe) maps `u` along
  its length on its long faces, whatever its direction; its end faces map
  by T4 (Q3).
- T6 A surface around an axis (prism, lathe, ring solid, tube) maps `u`
  around it, growing eastward seen from the axis' top end, and `v` along
  the profile's arc length from the top end. The tile count around is
  whole where the circumference is two tiles or more, and true to T2 with
  a seam below that (Q2). The seam lies at the piece's back, on the
  underside of a lying tube (Q4). A tapered solid takes its widest ring's
  circumference for every ring.
- T7 A flat cap maps by T4. A fan to an apex (cone, dome) continues the
  surface map of T6, each triangle's apex corner taking the middle `u` of
  its base edge.
- T8 A leaf, blade, frond or petal maps fitted: `u` 0 to 1 across its
  width, `v` 0 at the tip to 1 at the attachment (Q5). Wood (trunk, branch,
  stem) maps by T6.
- T9 Coordinates depend on the piece's parameters alone and are the same
  at every `detail` value at the same surface point: seam place and tile
  counts come from dimensions, never from segment counts.
- T10 Generators state coordinates from final positions, so both halves of
  a shape with a mirror plane read unmirrored.
- T11 A rock or terrain shape maps as one surface patch (Q6): continuous
  across its smooth edges, with the stretch its unit reports.

## Mechanism

- M1 Parametric coordinates (U3): whatever adds geometry gives it
  parametric coordinates (s, t), metres of surface distance along the
  block's own directions; texture coordinate 0 is (s, t) divided by
  `c_kit_metres_per_tile`. A building block (M7) states its own; a
  hand-built face states them per vertex as it adds it, or per corner (M4).
  The builder resolves and stores the corner coordinates of each facet when
  the facet is added; texture state that applies to later facets is
  restored by a scope class, as `Kit_wind_branch_scope` does.
- M2 Projection helper, by choice only: a generator projects a face group
  by T4 from a `Kit_texture_frame`. Nothing applies it automatically, and
  `write()` leaves a facet without coordinates without texture
  coordinate 0 (no zero fill, no fallback).
- M3 Surface state: `set_texture_surface(float u_period)`; a facet reads
  the surface coordinates its vertices carry (`set_vertex_surface(vertex,
  uv)`, tiles). With a period, the facet's corners are unwrapped against
  its first corner (a difference above half the period moves by one
  period), so a ring whose indices close with `(i + 1) % n` needs no seam
  vertices.
- M4 Explicit corners: `set_facet_texcoords(std::span<const glm::vec2>)`
  replaces the coordinates of the facet added last.
- M5 Kind: `set_texture_kind(Kit_texture_kind::metric | fitted)` marks the
  facets added after it; `write()` stores it as a facet attribute beside
  the slot, for check K4.
- M6 `write()` writes corner texture coordinate 0 of every corner.
  `add_mesh()` takes a source mesh's corner texture coordinate 0 when it
  has one. `extract_kit_slot_mesh()` copies corner texture coordinate 0.
- M7 The builder's helpers and the file-local helpers of S2 set their own
  state inside a scope: a prism maps its side by M3 and its caps by M2. A
  generator states only what differs from that.
- M8 `process_kit_geometry()` and the layout child brush path make tangents
  after the crease normals (S6), for the whole geometry and each part.
  Faces, vertices and positions stay as they are; only GPU vertices at a
  seam double (S7).
- M9 The automatic LOD chain of a piece and its wind vertex stream are
  built from the processed geometry; unit A3 confirms both keep set 0 and
  the tangents.

## Checks

In `kit_shape_checks.cpp`, reported per shape in a `Kit_texcoord_report`.
K1 - K5 and K7 read the generator's mesh; K6 reads the processed geometry.

- K1 Every corner has a finite texture coordinate 0.
- K2 No facet has zero area in texture space.
- K3 Every facet is unmirrored (T3).
- K4 Density: metres per tile along `u` and along `v` of every metric
  facet. A planar facet is at T2 within 0.1 %; a surface facet within the
  factor 1.5; any facet beyond the factor 4 fails as extreme stretch. A
  fitted facet (M5) passes K2 and K3 only.
- K5 Continuity: across an edge between two facets of one slot that shades
  smooth, the coordinates agree, or differ by one translation along `u`
  that is equal at both ends (a ring seam). The report counts the seams.
- K6 Every corner has a tangent made from set 0 (no fallback basis), at
  right angles to its normal, with `w` = +1.
- K7 The texture-space bounds of each slot are equal at every `detail`
  value (T9).

The test `Kit_texcoords` runs the checks over the rows of S10. An
enforcement list in the test support names the shape ids whose failures
fail the test; each unit adds the shapes it finishes. The disabled test
`Kit_texcoords.DISABLED_survey` writes `logs/kit_texcoord_survey.txt`, one
line per shape with the count of failures per check, for every shape
whether enforced or not: the work list of the C units.

## Harness

`doc/agents/orchestration_harness.md` applies; this section holds what is
specific to the plan.

- H1 One coder at a time, in the main checkout, on the user's build tree
  `build/Ninja_Vulkan_Debug_clang` (windowed, Debug, clang, tests on). No
  other tree is configured or built, and one build runs at a time. Builds
  name their targets: `cmake --build --preset
  local-Ninja_Vulkan_Debug_clang --target editor_level_tests`, and
  `--target editor` only in a unit that renders. The first build of
  `editor_level_tests` in this tree is a full build of that target.
- H2 A brief names the unit and the labels to read (the unit's line, T, M,
  K, H) and copies no rule text. A C unit's brief adds the unit's lines of
  the survey file and nothing else.
- H3 Per-unit gate, run by the coder: `editor_level_tests
  --gtest_filter=Kit_texcoords.*:<the suites of the unit's files>`; the
  survey lines of the unit's shapes show no failure; the vertex, facet and
  triangle counts of the unit's rows are unchanged in A, B and C units. A P
  unit may change them (U4): it updates the rows, keeps every shape within
  its kit's triangle ceiling and passing `check_kit_mesh()`, and lists the
  changed shapes with a before / after contact sheet.
- H4 Per-unit renders, by the coder: `python3 scripts/level_shape_render.py
  --editor build/Ninja_Vulkan_Debug_clang/bin/editor --only <ids>
  --uv-check --tag uv`, then the contact sheet. The coder reads the single
  images and names in its report every shape it corrected after looking.
  The orchestrator reads the contact sheet only, and gives its path to the
  user (`memory-bank/topics/level_tools.md` "Shape work preferences").
- H5 Renders run only while no other editor runs (`pgrep -ax editor`
  prints none) and the display is unlocked; otherwise the coder reports
  "renders pending" and the orchestrator runs H4 for the pending units
  before the next checkpoint.
- H6 Models: `opus` where the unit decides a mapping or an interface,
  `sonnet` where T, M and an earlier unit's code state the work. A sonnet
  coder that meets a shape no rule covers stops on that shape, reports it
  and finishes the others; the orchestrator rules or sends that shape to an
  `opus` coder.
- H7 Scouts answer the orchestrator's questions before a brief (`haiku`
  for locations, `sonnet` for a summary); the orchestrator reads no
  generator file whole.
- H8 Review checkpoints R1 - R4 are a fresh `Agent` on Fable at medium
  effort, given the commit range, this plan's labels and the contact
  sheets, never the orchestrator's conclusions. Its findings are fixed by
  one coder unit before the next unit starts.
- H9 The orchestrator reviews each unit's diff by `git diff --stat` and
  per file, and commits it with the coder's message. After each commit it
  rewrites the unit's line under "Units" to its present state.

## Units

Each unit is one commit. "Files" lists what it changes besides its tests.

### A Foundation

- A1 (`opus`, done) The builder mechanism by U3: per-vertex parameters
  (`add_vertex(position, param)`, `set_vertex_param()`), the ring period
  (`set_param_period()`), explicit corners (`set_facet_params()`), the
  opt-in projection (`map_planar(first_facet, frame)`), the kind
  (`set_texture_kind()`), `Kit_texture_scope`, `write()`, `add_mesh()` and
  `extract_kit_slot_mesh()` carrying texture coordinate 0; tests
  `Kit_mesh_builder_texcoords.*`. No shape has coordinates yet. The leaf and
  sweep meshes of `kit_leaf.cpp` pass normalized 0 - 1 coordinates through
  `add_mesh()` as metric ones; B4 makes them metric or marks them fitted.
- A2 (`sonnet`) Checks K1 - K5 and K7, the `Kit_texcoords` test, the
  enforcement list (empty) and the survey. Files: `kit_shape_checks.hpp`,
  `kit_shape_checks.cpp`, `test/kit_shape_test_support.*`, a new
  `test/test_kit_texcoords.cpp`.
- A3 (`opus`) M8 and M9 with check K6: tangents in `process_kit_geometry()`
  and the layout child brush path, in the order S6 needs for flat, smooth
  and creased shading. Reports the brush build time of the three shapes
  with the most triangles before and after; a rise above 20 % on a shape
  that is generated again during a drag stops the unit for the user.
  Files: `kit_geometry.cpp`, `level_kits.cpp`, `kit_shape_checks.*`;
  `doc/editor/level_tools.md` "Kit brushes" (the facet texture coordinates
  statement). A change to an `erhe::geometry` header also updates
  `doc/erhe/geometry.md` and `CHANGELOG.md`.
- A4 (`sonnet`) Render tooling: `scripts/level_shape_render.py` takes
  `--uv-check` (every slot of every piece gets one material with a
  numbered, arrowed grid texture, so direction, mirroring and tile size
  show), `--shader-debug <n>` (S11) and a comma-separated `--only`. A
  scout first reports how a script gives a material a base color texture
  over MCP; the texture graph tools are the fallback. Files: the script,
  the grid texture, `doc/editor/level_tools.md` "Shape images".
- R1 Review of A1 - A4: the interface before the generators use it, the
  check thresholds, the tangent order.

### P Shared building blocks

U4. A P unit changes geometry only; the blocks it adds state their
parametric coordinates (M1) from the start, by T5 - T8 and the rulings on
Q1 - Q4.

- P0 (`sonnet`) Removal (U4): the former builds (`<id>_old`,
  `test/kit_shape_rows_former_builds.cpp`) and the former shape id
  mapping (`doc/editor/level_tools.md` "Former shape ids", `former_ids`),
  with every reference in sources, tests, scripts and documents;
  `doc/plans/level_kit_shared_points.md` drops what this settles.
- P1 (`sonnet` scouts, read only, run side by side since none builds)
  Each scout takes a group of the S1 files and writes
  `logs/kit_block_survey/<group>.md`: every recurring hand-built pattern
  (strip between two polylines, extruded or swept section, lathe, fan to an
  apex, band of quads, row of planks or slats, frame around an opening,
  the S2 helpers), its call sites and face counts, how far the copies
  differ, and the faces that fit no pattern.
- P2 (Fable, medium effort) From the P1 reports, the block catalogue as a
  section "Building blocks" of this plan: each block's signature, its
  parametric directions, the call sites it replaces, the shapes that change
  and how; the faces left hand-built after it, with their count. The S2
  `add_lathe()` copies become one block here. The orchestrator gives the
  catalogue to the user before P3.
- P3 (`opus`) The catalogue's blocks in a new `kit_blocks.hpp` /
  `kit_blocks.cpp` (or the builder where a block belongs there), with unit
  tests, and the first file group moved onto them; sets the pattern of the
  moves.
- P4 - Pn (`sonnet`) The remaining file groups moved onto the blocks, a
  group of the C units' size per unit.
- R0 Review of P1 - Pn: the catalogue against the code it replaced, the
  changed shapes' contact sheets.

### B Helpers

- B1 (`opus`) The builder's own helpers by M7, each with its natural
  parameterization (M1): `add_box()` (per face, T4 orientation),
  `add_beam()` (T5), `add_prism()`, `add_ring_solid()`,
  `add_ring_solid_paired_caps()`, `add_x_prism()`, `add_band()` (T6, T7).
  Files: `kit_mesh_builder.cpp`.
- B2 is folded into P2 - P3 (the `add_lathe()` copies become one block).
- B3 (`sonnet`) Any S2 helper the catalogue keeps outside the blocks maps
  by T6 and T7, after the pattern of B1.
- B4 (`sonnet`) `kit_leaf.cpp` (`add_leaf()` by T8, `add_kit_sweep()` by
  T5), and the layout child meshes of `stairs_mesh.cpp` and
  `floor_polygon.cpp` by T4, which write texture coordinate 0 themselves
  where they do not use the builder.

After B4 the orchestrator runs the survey once and sizes the C units from
it: a file without failing shapes needs only its enforcement lines.

### C Generators

Each C unit takes the failing shapes of its files from the survey (after
P, the faces the catalogue left hand-built), gives them parametric
coordinates per vertex (M1) or explicit corners (M4), projects a face group
by T4 where the shape calls for it (M2), and adds the files' shapes to the
enforcement list.

- C1 (`opus`) `kit_shapes_basic.cpp`, `kit_shapes_classical.cpp`,
  `kit_shapes_japanese.cpp`, `kit_shapes_roof.cpp`. Sets the patterns for
  literal faces, section lathes and extruded sections, and writes them as
  recipes into the part A1 added to `doc/editor/level_kit_shapes.md`.
- C2 (`opus`) `kit_shapes_architecture.cpp`, `kit_shapes_medieval.cpp`:
  arch soffits and faces, towers, band-joined roofs.
- R2 Review of B1 - B4, C1, C2: the helper mappings and the recipes before
  the remaining files follow them.
- C3 (`sonnet`) `kit_shapes_extra_01_08.cpp`, `kit_shapes_extra_09_16.cpp`.
- C4 (`sonnet`) `kit_shapes_extra_17_24.cpp`, `kit_shapes_extra_25_32.cpp`,
  `kit_shapes_extra_33_36.cpp`.
- C5 (`sonnet`) `kit_shapes_machine_01_08.cpp`,
  `kit_shapes_machine_09_18.cpp`: gear teeth, threads and springs map by
  T5 along the helix or by T6 around the axis.
- C6 (`sonnet`) `kit_shapes_build_13_16.cpp`, `kit_shapes_build_17_20.cpp`
  without their plant and rock shapes.
- C7 (`sonnet`) `kit_shapes_build_21_24.cpp` without its plant shapes.
- R3 Review of C3 - C7.
- C8 (`opus`) `kit_shapes_nature_rocks.cpp`,
  `kit_shapes_nature_terrain.cpp` and the rock shapes left by C6: T11.
- C9 (`opus`) `kit_shapes_nature.cpp`, `kit_shapes_nature_plants.cpp` and
  the plant shapes left by C6 and C7: T6 on wood, T8 on leaves, inside the
  wind branch scopes.


### D Completion

- D1 (`sonnet`) Documents: `doc/editor/level_kit_shapes.md` "Shared
  construction" states T1 - T11 and M1 - M7 as current behavior, and each
  shape section whose mapping differs from them says how;
  `doc/editor/level_tools.md` "Kit brushes" states M8; `python3
  scripts/check_doc_links.py` is clean.
- D2 Final pass, by the orchestrator: the build of `editor` and
  `editor_level_tests`; the whole `editor_level_tests`;
  `scripts/level_tools_verify.py`; `scripts/level_shape_render.py` over
  every shape with `--uv-check`, and once more with `--shader-debug 5`;
  `ctest`. It stops at the first failed build.
- R4 Review of the whole series (`memory-bank/topics/level_tools.md`
  "Agent workflow traps"), then the fixes as one unit.
- D3 The user's windowed test with tiling materials that carry normal
  maps (brick, stone, wood, metal from the Material Maker import) on
  pieces of every kit; then this plan's line leaves
  `doc/plans/open_items.md` "Work order".

## For the user to rule on

- Q1 Tile size. Recommended: 1 metre per tile on every kit, as the
  subdivided `make_box()`; a material scales itself.
- Q2 Tiles around a ring. Recommended: a whole count where the
  circumference is two tiles or more (density changes by at most 25 %, no
  seam shows); below that the true density with a seam. The other choice
  is a whole count always, which packs a tile around a thin pipe.
- Q3 Long members. Recommended: `u` along the length on beams, sweeps,
  rails and pipes, upright posts included (wood grain and brushed metal
  follow the member); boxes stay upright by T4. The other choice is T4 for
  everything, which keeps brick upright on a post made with `add_beam()`
  and turns grain across a horizontal beam's top.
- Q4 Seam place. Recommended: the piece's back, the underside of a lying
  tube. The other choice is `u = 0` at +X as `make_sphere()`.
- Q5 Foliage. Recommended: fitted 0 to 1 maps on leaves, blades, fronds
  and petals (a leaf texture is one leaf), metric maps on wood.
- Q6 Rocks and terrain. Recommended: rocks map as their ring grid (around
  and up, T6), the land mass by a projection from above, the cliff by a
  projection from its front, each within the extreme stretch bound of K4
  and with its stretch in the unit's report. The other choice is a box
  projection for these shapes alone.
