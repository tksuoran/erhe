# Level kit texture coordinates

Status: in progress

Kit pieces get texture coordinate set 0, written by the shape generators
through `Kit_mesh_builder`, and tangents made from it, so a tiling material
(brick, stone, wood, metal, with a normal map) reads right on every kit
shape. This plan extends `doc/editor/level_kit_shapes.md` "Shared
construction" and `doc/editor/level_tools.md` "Kit brushes", and follows the
conventions of `doc/erhe/geometry.md` "Shape texture coordinates".

Done: A1 - A4 (with A3b), P0 - P15, R0 and R0F, R1 and R1F, B4, B5, C1 -
C9 (with C8B), R2, R2F, R2G, R3, R3F, R3G, R3G2, R3H, D1, D2, R4, R4G, R4F,
R4F2, R4H, R4I; Q1 - Q9 ruled (U5, U6, U9), U7, U8, U10 - U22 ruled. Next:
the texture graph bake mipmaps (`doc/plans/texture_graph_bake_mipmaps.md`),
then D2B, D3.
Each unit's line under "Units" states its present state.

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

- U5 (user, 2026-12-11) Q1 - Q6 and Q8 take the recommended answers
  ("Decisions").
- U6 (user, 2026-12-11) Q7: the box map is not one fixed rule; L2 takes
  options and parameters so every need is met. `Kit_box_map` carries a
  mode (`upright` by T4 from the box's frame; `along` a named axis by T5;
  `longest`, along the longest side where it is the given ratio of the
  next, else `upright`; `fitted`, one image per face), the axis or ratio,
  an optional texture frame apart from the geometry frame (so boxes of one
  row or wall continue each other), an offset and a quarter-turn rotation
  of the map. A call site picks what its part needs; `set_facet_params()`
  overrides single faces after the call.

- U7 (user, 2026-12-11) Tangent cost: speed MikkTSpace up, use a faster
  method while a drag regenerates a brush and MikkTSpace when the drag
  ends, and accept the remaining cost (A3).

- U8 (user, 2026-12-11) Tapered surfaces: T6 stays (every ring takes the
  widest ring's tile count, so the map compresses toward an apex). K4
  judges a `metric` facet at its widest edge; a corner disagreement above
  the factor 1.5 counts as `taper` in the survey, not as a failure.

- U9 (user, 2026-12-11) Q9: the user left the choice to the orchestrator
  ("you choose"), which took the recommended answer: the arch's grooves
  shade crisp, with every crease around them a named hard edge.

- U10 (orchestrator, 2026-12-11, under the user's "make choices as best you
  can") A fan's seam edge: T7 gives each apex corner the middle of its base
  cell, so across the edge where the ring seam reaches the apex the ring
  ends differ by the period and the apex corners by one cell less. That is
  the fan's nature, not a defect: K5 counts the edge as `pole` (R2G).

- U11 (orchestrator, 2026-12-12, from R3) K4's factor 4 bounds stretch
  only. A `metric` facet denser than the tile, in one direction or both, is
  `taper` at any ratio where its component has a facet within 1.5 of the
  tile in each direction; alone it fails. The shape edits made to keep tip
  rings inside the factor (C3 - C7) are reverted.
- U12 (orchestrator, 2026-12-12, from R3) A band whose cells differ in
  length along takes its longest cell at the tile, the rest denser; one
  helper in `kit_blocks.cpp` holds the rule for lofts and sweeps. The
  length around is the widest ring's (T6, factor 1); no shape scales it.
- U13 (orchestrator, 2026-12-12, from R3) The tunnel bore maps `along` by
  L5 (u along X, v around the outline), so its jambs stay upright beside
  the wall faces.
- U14 (orchestrator, 2026-12-12, from R3) The scallop maps `metric` like
  the conch and the starfish in its slots: its upper valve is projected
  from above (T11), its underside planar; the stretch is reported.
- U15 (orchestrator, 2026-12-12, from R3G) The scallop's upper valve maps as
  a fan from the umbo: v the arc length along each ray (metric, so the short
  ear and notch rays end at a smaller v), u around by T6 at the widest ring
  (the rim, its length along the rim edge the period), compressing toward the
  umbo (taper, U11; T7 at the apex). The underside, the rim wall and the hard
  edges stay as R3G made them. Then (orchestrator, 2026-12-12): the underside
  maps as a fan from the umbo the same way, so the umbo is the apex of one
  closed fan; and u follows U12 across the rays on both sides, the step
  between two neighbouring rays the widest cell between them over all
  stations, so every column has its widest cell at the tile and the rest are
  denser (taper).
- U16 (orchestrator, 2026-12-12, from C8, under the user's "make choices as
  best you can") A feature that moves with `segments` breaks T9, so the rock
  spire places its ledges by angle: each ledge's start angle and angular span
  come from seeded draws in turns, and it covers the columns whose angle falls
  inside, at every detail. Its stack and mesa forms' bands along take
  `get_kit_longest_cell_t()` (U12), and so does its fallen block.
- U17 (orchestrator, 2026-12-12, from C8B) The rock spire's grass shelf is
  quantized by the column count: the shelf itself is a cell wider or
  narrower at another detail, so K7 on its grass slot measures the geometry,
  not the map. The spire keeps its continuous map (T11) and stays out of the
  enforcement list, a limit for the user's review; R4 judges it again.

- U18 (orchestrator, 2026-12-12, from C9) The tree's foliage clumps keep
  their offset rings and diagonals: the corner where a diagonal meets the
  upper ring has no stable tangent under any around map, and only a
  silhouette change avoids it, so the tree stays out of the enforcement list.
  The land mass keeps its planar facets (Q6), which hold faceted only; under
  smooth shading a continuous map would put its benches, placed by column,
  into the grass slot's bounds as with U17. Both are limits for the user's
  review; R4 judges them again.

- U19 (orchestrator, 2026-12-12, from R4) The land mass maps around like the
  hill (its walls continuous, the level fans flat) and places its benches by
  angle (U16); this replaces U18 for the land mass. The rock spire takes the
  map fixes of R4 finding 2 and a column at each ledge's exact start and end
  angle, so its shelf is the same at every detail; its counts change. The
  tree's clumps take the short diagonal and a per-ring s offset; if a corner
  still has no stable tangent the tree stays a limit (U18).
- U20 (orchestrator, 2026-12-12, from R4) A loft's seam is stated by angle
  (a `Kit_loft` member), not snapped to the nearest vertex, so the map does
  not turn with detail. The shore and the water map like every other level
  face. K5 judges coordinate continuity on every edge whose facets lie within
  the crease angle, whatever the shading.
- U21 (orchestrator, 2026-12-12, from R4F) The seam by angle of U20 is
  withdrawn: a slot that goes the whole way around has its u bounds at the
  wrap, so a seam held by angle moves those bounds with the point count and
  K7 fails 15 shapes. A loft's seam stays on the nearest point to the back
  (L4); the map turns by up to half a segment between details. A shape that
  needs its seam fixed stands a column at the seam's angle, as the rock spire
  does.
- U22 (orchestrator, 2026-12-12, from R4F2) The rock arch at roughness 0.9
  and 24 segments keeps its noise per section point: under smooth shading a
  corner or a few have no stable tangent. It stays a pinned limit; making the
  noise independent of the station count would reshape every rough arch.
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
- M3 Surface state: a facet reads the parameters its vertices carry
  (`set_vertex_param()`). Within a `Kit_texture_scope{builder, s_period,
  kind}` the facet's corners are unwrapped against its first corner (a
  difference above half the period moves by one period), so a ring whose
  indices close with `(i + 1) % n` needs no seam vertices; a facet spanning
  half the period or more fails a verify.
- M4 Explicit corners: `set_facet_texcoords(std::span<const glm::vec2>)`
  replaces the coordinates of the facet added last.
- M5 Kind: `set_texture_kind(Kit_texture_kind::metric | planar | fitted)`
  marks the facets added after it, and `map_planar()` and the upright box
  faces mark theirs `planar`; `write()` stores it as a facet attribute
  beside the slot, for check K4.
- M6 `write()` writes corner texture coordinate 0 of every corner.
  `add_mesh()` takes a source mesh's corner texture coordinate 0 when it
  has one. `extract_kit_slot_mesh()` copies corner texture coordinate 0.
- M7 The blocks of "Building blocks" set their own state inside a scope:
  a lathe maps its bands by M3 and its caps by M2. A generator states only
  what differs from that.
- M8 `process_kit_geometry()` and the layout child brush path make tangents
  after the crease normals (S6), for the whole geometry and each part.
  Faces, vertices and positions stay as they are; only GPU vertices at a
  seam double (S7).
- M9 The automatic LOD chain of a piece and its wind vertex stream are
  built from the processed geometry; unit A3 confirms both keep set 0 and
  the tangents.

## Building blocks

The catalogue of U4: eight blocks, L1 - L8. Site and face counts are those
of the P1 reports (`logs/kit_block_survey/`), faces at default parameters
and rounded; about 28 500 faces in all. A block uses the builder's public
interface alone and states its coordinates as M1 says. L2 depends on the
rulings on Q3 and Q7, the `around` map of L3 on Q2 and Q4, N3 on Q8, L8
on Q5.

Where they live: `Kit_frame`, `add_box()`, `add_strip()` and
`map_fitted()` are `Kit_mesh_builder` members (`kit_mesh_builder.hpp`);
the frame makers, `add_loft()` and its fronts `add_lathe()`,
`add_extrusion()`, `add_sweep()`, and `add_leaf_shell()` are free
functions in `kit_blocks.hpp` / `kit_blocks.cpp`. A front makes ring
points and calls `add_loft()`; it adds no facet itself. The builder keeps
`add_band()` (rows of unequal counts, keyed) and `add_mesh()`; its
`add_prism()`, `add_ring_solid()`, `add_ring_solid_paired_caps()` and
`add_x_prism()` are removed in the unit that moves their last caller.

Rules of every block:

- N1 Topology comes from integers: a block's facets follow from its
  counts and enum values, and a per-cell choice (a seeded diagonal, a
  slot) is a list the caller makes from integer draws.
- N2 Lengths come from dimensions (T9): the caller states the length
  around (`around_length`) and, where its stations follow `detail`, the
  length along (`ring_t`, from its own curve by `Kit_arc_length`). The
  measured defaults serve fixed counts only.
- N3 A polygon end, and a band whose two rings lie in one plane (the face
  of a washer, a frame, a plate with a bore), is a flat face and maps by
  T4 from the block's `flat_frame`; a fan end maps by T7.
- N4 A block returns the index of its first vertex; ring `r`, point `i` is
  `first + r * point_count + i`, so a caller sets wind values, leaf
  coordinates and hard edges on it afterwards. The caller reads
  `get_facet_count()` before the call when it projects the block's facets
  by choice (M2; the land mass and the cliff of Q6).

### L1 Frame

```cpp
class Kit_frame // kit_mesh_builder.hpp
{
public:
    [[nodiscard]] auto at(const glm::vec3& p) const -> glm::vec3; // origin + p.x * x + p.y * y + p.z * z
    glm::vec3 origin{0.0f};
    glm::vec3 x     {1.0f, 0.0f, 0.0f};
    glm::vec3 y     {0.0f, 1.0f, 0.0f};
    glm::vec3 z     {0.0f, 0.0f, 1.0f};
};
// kit_blocks.hpp
[[nodiscard]] auto make_kit_frame_turned (const glm::vec3& origin, const glm::vec3& direction) -> Kit_frame;
[[nodiscard]] auto make_kit_frame_leaning(const glm::vec3& origin, const glm::vec2& lean) -> Kit_frame;
[[nodiscard]] auto make_kit_frame_sloping(const glm::vec3& origin, float slope) -> Kit_frame;
[[nodiscard]] auto make_kit_frame_rising (const glm::vec3& origin, float rise) -> Kit_frame;
[[nodiscard]] auto make_kit_frame_along  (const glm::vec3& a, const glm::vec3& b) -> Kit_frame; // y from a to b
```

Where a part stands; the axes may be sheared and scaled. It adds no face.
It replaces the class `Placement` copied in seven files (the five
`kit_shapes_extra_*` and the two `kit_shapes_machine_*`) with their
`make_turned_placement()`, `make_leaning_placement()`,
`make_sloping_placement()`, `make_rising_placement()`,
`make_pipe_placement()` and `make_x_placement()` copies, the `(a, b, u, v)`
arguments of `add_cylinder()` (`classical`) and the yaw of
`add_turned_box()` (`build_21_24`). P3 takes each maker's arguments from
the copies it replaces.

### L2 Box

```cpp
enum class Kit_box_map_mode : unsigned int { upright = 0, along, longest, fitted };
class Kit_box_map // U6; P3 settles the exact members
{
public:
    Kit_box_map_mode                 mode{Kit_box_map_mode::upright};
    int                              axis{0};            // along: 0 x, 1 y, 2 z of the box frame
    float                            longest_ratio{4.0f}; // longest: the side ratio that makes it a long member
    std::optional<Kit_texture_frame> texture_frame;      // empty: the box's own frame
    glm::vec2                        offset{0.0f};       // metres
    int                              quarter_turns{0};
};
void Kit_mesh_builder::add_box(const Kit_frame& frame, const glm::vec3& lo, const glm::vec3& hi, const Kit_box_map& map = {});
```

The box `[lo, hi]` of the frame: 8 vertices, 6 quads, as `add_box(lo, hi)`
builds it. `add_box(lo, hi)` forwards with the piece's frame and
`upright`; `add_beam()` forwards with the frame along a - b and the map
along that axis.

- Directions (U6 adds `longest`, `fitted`, the texture frame, the offset
  and the quarter turns to these): `upright` maps every face by T4 from the box's frame
  (origin, x, y), so a leaning leg carries its texture with it and the
  coplanar faces of the boxes of one frame continue each other. `along_*`
  is T5: the four faces along the named axis map s along it from the
  frame's origin and t across, the two end faces by T4. A row of planks
  or slats built in one frame with the map along the planks reads as one
  image across the row. No seam.
- Replaces: `add_placed_box()` (7 copies, about 50 sites),
  `add_turned_box()` (`build_21_24`, 7 sites) and the lantern post box
  beside it, `add_base_box()` (`basic`, 2 sites). The thin wrappers
  (`add_wall_box()`, `add_frame_box()`, `add_side_box`,
  `add_shaft_stand()`, `add_table_leg()`) stay and pass a map. With the
  `add_box()` and `add_beam()` sites of S1 the block covers about 3 600
  faces.
- Geometry: unchanged.

### L3 Loft

```cpp
enum class Kit_loft_wrap    : unsigned int { closed = 0, open };            // each ring: a loop, or a row
enum class Kit_loft_end     : unsigned int { polygon = 0, fan, paired, open, loop };
enum class Kit_loft_cell    : unsigned int { quad = 0, diagonal_a, diagonal_b, alternating, mirrored };
enum class Kit_loft_map     : unsigned int { around = 0, along, fitted };
enum class Kit_loft_shading : unsigned int { by_angle = 0, smooth };

class Kit_loft
{
public:
    std::span<const glm::vec3>             points;         // ring after ring; counter-clockwise seen from the last ring's end
    int                                    point_count{0};
    Kit_loft_wrap                          wrap     {Kit_loft_wrap::closed};
    Kit_loft_end                           first_end{Kit_loft_end::polygon};
    Kit_loft_end                           last_end {Kit_loft_end::polygon};
    glm::vec3                              first_point{0.0f}; // of a fan end
    glm::vec3                              last_point {0.0f};
    std::span<const std::vector<uint32_t>> cap_pieces;     // a polygon end of a concave ring: its convex pieces
    Kit_loft_cell                          cell{Kit_loft_cell::quad};
    int                                    mirror_run{1};  // mirrored: the points of one side of the ring
    std::span<const Kit_loft_cell>         cells;          // when given: per cell, band after band (quad, diagonal_a, diagonal_b)
    std::span<const uint32_t>              band_slots;     // when given: per band; an end takes its band's
    std::span<const uint32_t>              cell_slots;     // when given: per cell
    std::span<const uint32_t>              end_slots;      // when given: the first end's, the last end's
    std::span<const uint32_t>              end_cell_slots; // when given: per cell of the fan ends, the first end's first
    std::span<const uint32_t>              hard_rings;     // rings whose loops are hard edges; by_angle also the sharper edges reaching them
    float                                  crease_degrees; // by_angle: the shape's (get_kit_crease_degrees())
    Kit_loft_shading                       shading{Kit_loft_shading::by_angle};
    std::span<const float>                 ring_w1;        // inside a branch scope: per ring
    Kit_loft_map                           map{Kit_loft_map::around};
    float                                  around_length{0.0f}; // metres; 0: the widest ring's measured length
    std::span<const float>                 point_s;        // when given: each point's share of the way around
    std::span<const float>                 ring_t;         // when given: each ring's metres along
    uint32_t                               seam_point{0};  // the point around with s = 0
    Kit_texture_frame                      flat_frame;     // of N3
};
auto add_loft(Kit_mesh_builder& builder, const Kit_loft& loft) -> uint32_t;
```

Rings of `point_count` points, one or more, a band of cells between
neighbours, and two ends. An end is the ring's polygon (or its convex
pieces), a fan to a point, quads pairing point `i` with point
`point_count - 1 - i`, nothing, or `loop` (both ends: the last ring joins
the first). `wrap` `open` makes each ring a row, so the loft is a grid. A
cell is a planar quad or two triangles; `alternating` flips the diagonal
by `(ring + point) % 2`, `mirrored` by the half of its side, `cells` lists
it per cell (N1). One ring with a polygon end and a fan end is a pyramid.

- Directions, `around` (T6, T7): s around the ring from `seam_point`,
  growing eastward seen from the last ring's end, each point at its share
  (`point_s`, or `i / point_count`) of `around_length`; t along the rings
  from the last ring, `ring_t` or the mean distance between neighbour
  rings. The length around is set to a whole number of tiles by Q2 in one
  function of `kit_blocks.cpp`, and the block sets the s period (M3). A
  loft of `wrap` `open` has no period and no rounding.
- Directions, `along` (T5): u runs along the rings and v around the ring
  at its true length, turned so the map is unmirrored (T3); for a member
  that lies or runs (a rail, a rope, a lintel, an extruded wall). The seam
  runs along the member through `seam_point`, which the caller puts on
  the underside (Q4).
- Directions, `fitted` (T8): the corner coordinates are `point_s` and
  `ring_t` as given, 0 to 1, under `Kit_texture_kind::fitted`: a blade or
  a ribbon states the across-width share of each ring point.
- Seams: the block writes the corners of the facets that cross the ring's
  closing edge from its (ring, point) grid, and those of a `loop`'s
  closing band the same way, so no vertex is doubled. A `loop` has a seam
  in t at ring 0; the caller starts the profile at a section corner.
- Replaces, called directly (about 9 700 faces): the builder's
  `add_ring_solid()` (29 sites) and `add_ring_solid_paired_caps()` (1);
  `build_21_24`: `add_limb()` (5 sites; its patch is `cell_slots`), the
  conch loop, `add_lantern_solid()` with `add_lantern_profile()` (about
  10 sites; `mirrored`), the lantern ridges, `add_lantern_panel()` (a
  `loop` of four outline rings), `add_arch_band()` (2);
  `build_13_16`: the bands of `add_blade()` (6; `fitted`), `add_stem()`
  (4), `add_stone()` (2; `cells`), `add_window_ring()` with
  `add_window_band()` and `add_window_lining()` (a `loop` per ring pair),
  `add_rectangle_band()` (9); `build_17_20`: the cane loop of
  `add_bamboo_cane()`, `add_strip_prism()` (3; rings of four points,
  `along`), the railing post (polygon and fan ends);
  `nature`: `add_ring_band()`, `add_fan_above()`, `add_fan_below()` under
  the rock piece, the land mass and the hill (`cell_slots`);
  `nature_rocks`: the spire loop (`cells` from its integer draws);
  `nature_terrain`: the cliff, shore and water grids (`open`,
  `alternating`); `extra_09_16`: `add_tube()` (2);
  `extra_17_24`: `add_cut_prism()` (2); `machine_01_08`: the cam loop and
  `add_bored_prism()` (2); `machine_09_18`: `add_bored_plate()` (1; a
  `loop` of rim and bore rings at two levels); `medieval`:
  `add_prism(stations)` (7) and `add_sweep()` (2; `cap_pieces`, `cells`
  for its split end cells), which ends the clash with the builder's and
  `kit_leaf.cpp`'s names; `japanese`: `add_curved_beam()` (2; `along`);
  `roof`: `add_extruded_section()` (2; `along`).
- Geometry: the square and hex nut of `add_bored_prism()` take a rim of
  as many points as the bore (the rim gains a point at the middle of each
  side), so both annuli are quads; about 24 triangles more on a hex nut.
  Every other site keeps its faces through `cell`, `cells` and the end
  values.

### L4 Lathe

```cpp
class Kit_lathe_ring { public: float radius{0.0f}; float y{0.0f}; };
enum class Kit_lathe_phase : unsigned int { point = 0, side };
enum class Kit_lathe_cap   : unsigned int { polygon = 0, point, loop };

class Kit_lathe
{
public:
    std::span<const Kit_lathe_ring> rings;
    int                             segments{8};
    Kit_lathe_phase                 phase {Kit_lathe_phase::point};
    std::span<const glm::vec2>      plan;          // when given: the outline (x, z) a ring scales, in place of the circle
    Kit_lathe_cap                   bottom{Kit_lathe_cap::polygon};
    Kit_lathe_cap                   top   {Kit_lathe_cap::polygon};
    float                           bottom_y{0.0f}; // of a point cap
    float                           top_y   {0.0f};
    std::span<const uint32_t>       band_slots;
    std::span<const uint32_t>       end_slots;
    std::span<const float>          point_scales;  // when given: each point's share of the ring's radius
    std::span<const uint32_t>       hard_rings;
    std::span<const float>          ring_t;        // when given: each ring's metres along the profile (N2)
};
auto add_lathe(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_lathe& lathe) -> uint32_t;
auto add_prism(Kit_mesh_builder& builder, const Kit_frame& frame, int segments, float radius, float y0, float y1, Kit_lathe_phase phase = Kit_lathe_phase::point) -> uint32_t;
[[nodiscard]] auto make_kit_ring_profile(float inner_radius, float outer_radius, float y0, float y1) -> std::array<Kit_lathe_ring, 4>;
```

A front of L3: rings of a circle or a plan outline around the frame's y,
planar quad bands, ends a polygon, a point on the axis or a `loop`.
`add_prism()` is the lathe of two rings; `make_kit_ring_profile()` is the
profile of a ring of rectangular section for a `loop`.

- Directions: `around` of L3 with `around_length` 2 pi times the widest
  radius (the plan's own length times the widest scale), t the profile's
  arc length, N3 on flat bands and polygon caps, T7 on point caps. The
  seam point is the ring point nearest the piece's back where the
  frame's y stands within 45 degrees of up, and nearest down otherwise
  (Q4); s = 0 lies on that point at every `detail`, so the tile count
  and the bounds of K7 hold and the seam moves by half a segment at most.
- Replaces (about 5 900 faces): the seven `add_lathe()` copies of S2 with
  their `Lathe` records (86 call sites; the `hard_rings` of the
  `machine_01_08` copy is in the block), `add_ring()` (`machine_09_18`,
  9 sites) and the seven inline four-ring arrays of `machine_01_08`
  (`make_kit_ring_profile()`), `add_x_bar()` (4), `add_rope_coil()`'s
  lathes, `make_lamp_rings()` callers; `architecture`: `add_lathe()` (2;
  the square pier is a `plan`); `medieval`: `add_plan_solid()` (2; a
  `plan`, `band_slots`, `end_slots`); `classical`: `add_section_lathe()`
  and `add_round_lathe()` (3; the flutes are `point_scales`, the ends
  point caps), `add_cylinder()` (2); `japanese`: `add_sheared_prism()`
  (4; a sheared frame); `basic`: the cylinder; `build_17_20`:
  `add_baluster()`; `build_21_24`: `add_lantern_lathe()` (3);
  `nature_terrain`: the basalt columns; the builder's `add_prism()` (4
  sites).
- Geometry: unchanged. The builder's `add_prism()` sites state `point`
  or `side`; the root ball of the palm clump, the one site with another
  phase, turns its frame.

### L5 Extrusion

```cpp
enum class Kit_extrusion_map : unsigned int { around = 0, along };

class Kit_extrusion
{
public:
    std::span<const glm::vec3>             outline;    // counter-clockwise seen from its front
    glm::vec3                              depth{0.0f}; // the back is the outline moved by it,
    std::span<const glm::vec3>             back;       // or these points when given,
    std::optional<glm::vec3>               apex;       // or this point: a pyramid
    std::span<const std::vector<uint32_t>> cap_pieces; // a concave outline: its convex pieces
    Kit_extrusion_map                      map{Kit_extrusion_map::around};
    std::span<const uint32_t>              end_slots;
};
auto add_extrusion(Kit_mesh_builder& builder, const Kit_extrusion& extrusion) -> uint32_t;
```

A front of L3: a capped loft between an outline and its back, of two
rings with polygon ends, or of one ring with a fan to the apex.

- Directions: the caps by T4 (N3). The sides by `around` where the solid
  stands (a pier, a tooth, a newel, a dentil) and by `along` where it
  lies (a wall or a roof body extruded along X: u along the extrusion, so
  courses stay level). `around_length` is the outline's own length; the
  seam point is the outline's first point, which the caller puts at the
  back or underneath.
- Replaces (about 900 faces): `add_prism_between()` (8 copies, 13 sites;
  the unused copies of `extra_17_24` and `extra_25_32` are deleted),
  `add_extrusion()` (`build_13_16`, `build_17_20`; 7 sites),
  `add_flat_prism()` (2 copies; `add_gear_tooth()` calls the block), the
  bevel gear tooth and the cracked floor fragment (`back`), the spiral
  step, the builder's `add_x_prism()` (4 sites; `along`),
  `add_bamboo_twig()`, the pinnacle spire and the starfish knob (`apex`).
- Geometry: unchanged.

### L6 Sweep

```cpp
class Kit_sweep_station { public: glm::vec3 center{0.0f}; glm::vec3 side{0.0f, 0.0f, 1.0f}; glm::vec3 up{0.0f, 1.0f, 0.0f}; };
enum class Kit_sweep_path : unsigned int { open = 0, closed };

class Kit_sweep
{
public:
    std::span<const Kit_sweep_station> stations;
    std::span<const glm::vec2>         section; // (side, up) factors, counter-clockwise seen from the path's end
    Kit_sweep_path                     path   {Kit_sweep_path::open};
    Kit_loft_cell                      cell   {Kit_loft_cell::quad};
    Kit_loft_shading                   shading{Kit_loft_shading::by_angle};
    Kit_branch_w1                      w1     {Kit_branch_w1::from_scope};
    std::span<const float>             station_s; // when given: each station's metres along (N2)
};
auto add_sweep(Kit_mesh_builder& builder, const Kit_sweep& sweep) -> uint32_t;
```

A front of L3: a section carried along stations that each hold a frame,
between two polygon ends, or closed.

- Directions: `along` of L3; s the arc length through the station
  centres, t the section's own length around; the ends by T4. The seam
  point is the section point nearest down at the first station.
- Replaces (about 1 500 faces): `add_wire()` (2 copies, 6 sites; springs,
  worm, lock washer; `diagonal_a`), `add_rope()` (`extra_33_36`, 3 sites;
  `smooth`), `add_arch_arm()` (`extra_17_24`, 2 sites).
- Geometry: unchanged. `add_kit_sweep()` of `kit_leaf.cpp` stays on
  `erhe::geometry` `make_sweep()`, whose mesh carries its own
  coordinates (B4).

### L7 Strip

```cpp
enum class Kit_strip_path : unsigned int { open = 0, closed };
enum class Kit_strip_map  : unsigned int { from_vertices = 0, ruled };
void Kit_mesh_builder::add_strip(std::span<const uint32_t> first, std::span<const uint32_t> second, Kit_strip_path path = Kit_strip_path::open, Kit_strip_map map = Kit_strip_map::from_vertices);
```

Facets between two rows of added vertices of equal count, wound
`(first[i], first[i + 1], second[i + 1], second[i])`; a cell whose two
vertices of one row are one vertex is a triangle, so a row that repeats a
single vertex makes a fan. For shells whose rows share vertices with
their neighbours, where L3 would double them.

- Directions: `from_vertices` reads the parameters the generator gave the
  vertices (M1). `ruled` writes the corners: s the arc length along the
  first row, t the distance from the first row to the second. No period;
  a closed strip has its seam at index 0.
- Replaces (about 470 faces): the four strips of the arch
  (`architecture`), the entablature outline (`classical`), the riser,
  tread and base strips of `generate_stairs()` (`basic`),
  `add_ring_bands()` (`roof`), the wall strips of `Tower_wall`
  (`medieval`), the pediment's nested bands (`build_13_16`), the back,
  bottom and top strips and the end fans of the cliff and the shore
  (`nature_terrain`).
- Geometry: unchanged.

### L8 Leaf shell

```cpp
class Kit_leaf_frame { public: glm::vec3 attachment{0.0f}; glm::vec3 tip{0.0f}; glm::vec3 across{0.0f}; }; // across: the half width
void Kit_mesh_builder::map_fitted(uint32_t first_facet, const Kit_leaf_frame& frame);

enum class Kit_shell_rim : unsigned int { closed = 0, open };
class Kit_leaf_shell
{
public:
    std::span<const glm::vec3> top;    // the hub, then the rim points counter-clockwise about the upper face's normal
    glm::vec3                  offset{0.0f}; // from the upper face to the underside
    Kit_shell_rim              rim{Kit_shell_rim::closed};
    std::span<const uint32_t>  folds;  // rim points whose spokes are hard edges
    Kit_leaf_frame             frame;
};
auto add_leaf_shell(Kit_mesh_builder& builder, const Kit_leaf_shell& shell) -> uint32_t;
```

A thin closed shell: a fan from the hub over the rim, the same
underneath, a wall of quads between the two rims, end walls on an open
rim; the rim and the folds are hard edges.

- Directions (T8): `map_fitted()` maps the facets from `first_facet` on,
  under `Kit_texture_kind::fitted`: u from 0 to 1 across the frame's
  width, v from 0 at the tip to 1 at the attachment, both faces alike.
  The shell calls it; a hand-built leaf calls it too.
- Replaces (about 750 faces at the defaults, more on the fan palms):
  `add_shell()` (callers `add_fan()` 3 sites, `add_heart()` 1) and
  `add_fan_leaf()` (2 sites), both `nature_plants`.
- Geometry: the rim wall of `add_shell()` becomes planar quads (the same
  triangles, fewer facets); `add_fan_leaf()` takes the shell's vertex
  order, its pleats being the heights of its rim points.

### Faces left hand-built

About 2 500 faces (9 %) at the defaults keep their own vertices and
facets. A C unit gives each group parametric coordinates per vertex (M1)
or explicit corners (M4), or calls `map_planar()` or `map_fitted()` by
choice.

| File | Faces | Count | Coordinates |
|---|---|---|---|
| `machine_01_08` | bolt thread (`add_helical_shank()`) | 661 | per vertex: s along the helix, t across the thread (T5) |
| `build_17_20` | `add_bamboo_leaf()` (90 leaves) | 540 | `map_fitted()` |
| `extra_33_36` | boat skins and rim | 376 | per vertex: s the keel's arc length, t across the section |
| `architecture` | `Relief_slab` (door wall) | 300 | per node: the slab's own x and y; walls by T4 |
| `medieval` | `Tower_wall` cells outside its strips, merlon face pairs, tower base ends | 200 | per vertex: s around the plan, t up; merlon faces by T4 |
| `roof` | `add_roof_course()`, ring roof sides, ridge and hip caps | 116 | courses by `map_planar()` in the helper; the ring roof's sides by `map_unrolled()` (s along the eave, t the slope length over the rings); caps `add_beam()` (along) |
| `architecture` | arch groove cells, step cells, feet | 80 | groove cells from their vertices' (s, t), as the strips; step cells and feet by `map_planar()` |
| `extra_17_24` | tunnel (a section with a bore) | 65 | bore `along` (U13): u along X, v around the outline; faces by T4 |
| `extra_01_08` | broken wall | 55 | T4 per face group |
| `build_13_16` | window wall fans, pediment cornice face, platform deck and bottom | 37 | T4 |
| `build_17_20` | `add_flight_body()` | 32 | T4 per face group |
| `basic` | wedge, stairs side walls | 35 | T4 |
| `classical` | entablature end caps | 22 | T4 |
| `kit_leaf.cpp` | arched folded leaf cap | 20 per leaf | `map_fitted()` (B4) |
| `nature*` | single apex and corner vertices | 20 | with their block |

Faces of forms that are not a default: the scallop (about 320) and the
starfish disc (about 190) of `build_21_24`, per vertex by T6 from their
ray grid; the leaflets of `add_frond()` (`nature_plants`; 880 on the
cycad), `map_fitted()`; the round and pointed window heads
(`build_13_16`), T4. `stairs_mesh.cpp` and `floor_polygon.cpp` are layout
child meshes and belong to B4.

## Checks

In `kit_shape_checks.cpp`, reported per shape in a `Kit_texcoord_report`.
K1 - K5 and K7 read the generator's mesh; K6 reads the processed geometry.

- K1 Every corner has a finite texture coordinate 0.
- K2 No facet has zero area in texture space.
- K3 Every facet is unmirrored (T3).
- K4 Density: metres per tile along `u` and along `v` (the lengths of
  dP/du and dP/dv) of every `planar` and `metric` facet (M5), at each
  corner triangle (previous, corner, next), keeping the least and the most
  per direction. A `planar` facet is at T2 within 0.1 % at every corner,
  with dP/du at right angles to dP/dv (|cos| at most 0.001; shear fails).
  A `metric` facet is judged at its widest edge, the most (U8): within the
  factor 1.5; where the most and the least of a direction differ by more
  than the factor 1.5 it counts as `taper`, reported and not a failure.
  A facet denser than the tile by more than 1.5, in one direction or both
  and at any ratio (a ring narrower than the widest ring, T6; a band's
  shorter cells, U12), is `taper` and no failure where its component (the
  `metric` facets joined by continuous or seam edges, K5) has a facet
  within 1.5 of the tile in each direction it is denser in; alone it fails
  (U11). Stretch (metres per tile above 1.5) fails; beyond the factor 4 it
  counts as extreme stretch too. A `fitted` facet passes K2 and K3 only.
- K5 Continuity, judged whatever the shading (U20): an edge between two
  facets of one slot where the generator's corner normals agree at both ends
  (`set_smooth_from()`), or where the facet normals are within the crease
  angle and no corner normals disagree. Across it the coordinates agree, or
  differ by one translation, equal at both ends, along `u` or along `v`,
  between two facets neither of which is `planar` (a `planar` facet's map
  continues across a bend or the edge fails): a seam. A seam by a whole number
  of tiles counts as a whole seam; one by a fraction counts as a fractional
  seam only where it is the period both facets state along its axis and that
  period is below two tiles (Q2); any other translation fails. A facet's
  stated period is the s or t period of the `Kit_texture_scope` it was added
  in, written per facet in tiles to the facet attribute
  `c_kit_texture_period_attribute`: `add_loft()` states its length around as
  s mapped `around` and as t mapped `along` (so `add_sweep()` and
  `add_kit_wire()` do), `add_kit_sweep()` its wood period as s; the `map_*()`
  calls and the box maps state none.
  An edge that would be a discontinuity but has an endpoint at a fan apex
  counts as `pole`, not a failure: a vertex whose incident facets (at
  least three) are all triangles, whose corner coordinates share one
  coordinate and differ in the other (T7), each corner strictly within its
  base edge's range in that coordinate, the base edges chaining into one
  ring or run, and across the edge the coordinates at its other end agree.
  The edge from such an apex to the ring vertex where the fan's ring seam
  lies counts as `pole` too (U10): across it the ring ends differ by one
  translation along the coordinate the apex corners differ in, and the apex
  corners differ along it by that translation less half the sum of the two
  facets' base cells (one cell where the cells are equal, each apex corner
  at the middle of its base cell).
- K6 Every corner has a tangent made from set 0 (no fallback basis), at
  right angles to its normal, with `w` = +1.
- K7 The texture-space bounds of each slot over its `metric` and `fitted`
  facets are equal at every `detail` value (T9): each bound within 2 % of
  the larger of the two spans along its axis, at least 0.001 tiles.
  `planar` facets map by T4 from final positions and are left out.

A check that cannot run (no generator, a slot without a part geometry,
`detail` not settable on a shape that follows it) counts as a `setup`
failure. The test `Kit_texcoords` runs the checks. In the test support,
`get_texcoord_enforced_shapes()` and `get_texcoord_excluded_shapes()` (each
with its reason) name every shape of the library once; each unit adds the
shapes it finishes to the first. `every_shape_of_the_rows` asserts that and
runs each enforced shape at the seeds of its pin rows of S10 (derived values
resolved) in both shadings, every check passing. Each excluded shape has a
test `excluded_<shape>` that pins its failures, and `Kit_texcoords.limits`
pins the limits the units list the same way: every other check passes, a
known one fails at one value set at least and at each at most its bound, so a
limit that grows or starts passing is seen. The forms tests pin the forms
R4G found failing (`get_r4f_forms()`). The disabled test
`Kit_texcoords.DISABLED_survey` writes `logs/kit_texcoord_survey.txt`, one
line per shape with the count of failures per check, for every shape
whether enforced or not: the work list of the C units.

## Harness

`doc/agents/orchestration_harness.md` applies; this section holds what is
specific to the plan.

- H0 Orchestrator loop for a C unit: read the unit's survey rows
  (`logs/kit_texcoord_survey.txt`, written by
  `editor_level_tests --gtest_also_run_disabled_tests
  --gtest_filter=Kit_texcoords.DISABLED_survey`; columns: K1 missing, K2,
  K3, K4 (extreme), taper, K5 (whole, fractional seams), pole, K6, K7,
  setup);
  brief the coder with them, the unit's line, the R0 / R1 items for it and
  the "Hand-built faces" recipes of `doc/editor/level_kit_shapes.md`; the
  coder makes every shape of its files pass, adds them to
  `get_texcoord_enforced_shapes()` (`test/kit_shape_test_support.cpp`),
  adds a test of the files' non-default forms (precedent
  `Kit_texcoords.c1_forms`) and renders `--uv-check` with
  `--shader-debug 4`; the orchestrator reads the diff and the contact
  sheet, commits, and sends the sheet to the user.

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
  --uv-check --tag uv`, once more with `--shader-debug 4 --tag tangent`,
  then the contact sheet of the tags `uv` and `tangent`. The coder reads
  the single images and names in its report every shape it corrected after
  looking. The orchestrator reads the contact sheet only, and gives its
  path to the user (`memory-bank/topics/level_tools.md` "Shape work preferences").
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
- A2 (`sonnet`, done) Checks K1 - K5 and K7 (`Kit_texcoord_report`,
  `check_kit_shape_texcoords()`), the `Kit_texcoords` test, its empty
  enforcement list and the survey.
- A3 (`opus`, done) M8, M9 and K6: MikkTSpace tangents after the corner
  normals (`set_kit_tangents()`), per-facet tangents during drag steps
  (`Kit_tangents`), the `compute_mesh_tangents()` fixes and speedup;
  M9 confirmed (LOD levels index the same vertices; the wind format extends
  the unskinned one).
- A3b (`opus`, done) `Tangent_method::accumulated` (adapted from MANGO)
  replaces the per-facet method for drag steps; drag end stays MikkTSpace.
  Measurements: `Kit_texcoords.DISABLED_brush_build_time` and
  `DISABLED_tangent_compare` (`logs/kit_tangent_compare.txt`).
- A4 Done: `--uv-check`, `--shader-debug <n>`, comma-separated `--only` in
  `scripts/level_shape_render.py` (`doc/editor/level_tools.md` "Shape images").
- R1 (Fable, done) Mechanism and tangents sound; no preview brush leak.
  - R1F (`opus`, done) K4 per corner triangle with taper (U8) and planar
    shear, K5 smooth by corner normals and whole / fractional seams along
    u or v, K7 without `planar` facets at 2 % of the span; the s period
    only through `Kit_texture_scope` with a span verify; per-facet corner
    offsets; the `map_projected()` facing verify; labelled grid cells,
    `--uv-repeat`; the whole geometry drops the texture kind attribute.
  - B4 (done): `map_fitted()` takes the wall facets from `add_leaf_shell()`.
  - C1 recipes: a hand-built facet on vertices of two blocks inherits
    their (s, t); state its coordinates explicitly.
  - D1 / A3 follow-up: whole geometry of a multi-slot brush with
    `Kit_tangents::none` if only hull and collision use it
    (`brush.cpp:86,159`); `level_kit_window.cpp:251` builds the final
    brush on each step of a placement-value drag; `run_flow_preview()`
    outside the preview scope; `m_brush_tangents` ambient state; a test
    that the piece's brush after `set_parameters()` and a layout commit is
    the final one; glTF imports without UVs and the fallback tangent log;
    `add_mesh()` source tiles as metres only while the tile is 1 m.

### P Shared building blocks

U4. A P unit moves generators onto the blocks of "Building blocks"; the
blocks it adds state their parametric coordinates (M1) from the start, by
T5 - T8 and the rulings on Q1 - Q5, Q7 and Q8. A move deletes the
file-local helper it replaces and keeps the shape's faces except where
the catalogue names a change; a site the catalogue lists that does not
fit its block as stated stays as it is and is reported.

- P0 (`sonnet`, done) The former builds and the former shape id mapping
  are removed (104 shapes). `scripts/level_tools_verify.py` (its shape
  counts and `--only-door-arch-runs`) is first run at D2.
- P1 (`sonnet` scouts, done) The reports `logs/kit_block_survey/<group>.md`
  (untracked): every recurring hand-built pattern of a group of the S1
  files, its call sites and face counts, how far the copies differ, and
  the faces that fit no pattern.
- P2 (Fable, done) The catalogue: "Building blocks" L1 - L8 with the
  faces left hand-built. The orchestrator gives it to the user before P3.
- P3 (`opus`, done) `kit_blocks.hpp` / `kit_blocks.cpp` hold L1 (makers),
  L3 and L4; `Kit_frame`, `Kit_box_map` and `add_box(frame, lo, hi, map)`
  (L2) are in `kit_mesh_builder.hpp`, and `add_box(lo, hi)` and
  `add_beam()` map through it; tests `Kit_blocks.*`.
  `kit_shapes_extra_01_08.cpp` is on the blocks with its geometry
  unchanged (the barrel chocks are lofts mapped `along`). Deviations: the
  box axis is `Kit_axis`, not an int; `make_kit_frame_along(origin,
  direction)` takes a unit direction (the pipe copies' arguments) and
  sets x straight down, so `make_x_placement()` (x up, z toward -Z) stays a
  literal frame; `Kit_lathe` has no slot (the builder's slot, restored
  after the call, as every block does; `Kit_mesh_builder::get_slot()`);
  `add_loft()` takes its default shares around from the longest ring's
  measured arc length (`i / point_count` on a regular ring), `ring_t` is
  metres from the first ring (a loop gives one more, the closing ring), and
  `cap_pieces` are stated as at the last end; `get_kit_lathe_point()`,
  `get_kit_around_length()` and `make_kit_box_map_along()` are public.
Move pattern (from P3; a P4 - P15 brief cites it):

- MP1 Include `level/kit_blocks.hpp`; delete the file's `Placement`,
  `make_*_placement`, `add_placed_box`, `Lathe*`, `get_ring_point` and
  `add_lathe` copies. `Placement` is `Kit_frame`;
  `make_{turned,leaning,sloping,rising}_placement` are
  `make_kit_frame_{turned,leaning,sloping,rising}`; `get_ring_point` is
  `get_kit_lathe_point`; `make_pipe_placement(o, d)` is
  `make_kit_frame_along(o, d)`; `make_x_placement` stays a literal
  `Kit_frame{.origin = o, .x = y_axis, .y = x_axis, .z = -z_axis}`.
- MP2 `Lathe{...}` is `Kit_lathe{...}`, `.scales` is `.point_scales`;
  `.slot = X` becomes `builder.set_slot(X);` before the call. Blocks
  restore the builder's slot after the call (the old copies left the last
  band's slot set): a following part that relied on it gets its own
  `set_slot`.
- MP3 `add_placed_box(builder, place, lo, hi)` is
  `builder.add_box(place, lo, hi[, map])`. A long member (leg, rail, plank,
  slat, post, brace, rod, stem) takes
  `make_kit_box_map_along(Kit_axis::<length axis>)`, an axis-aligned one
  through `builder.add_box(Kit_frame{}, lo, hi, map)`; blocks, pads and
  plates stay upright.
- MP4 Four-ring section arrays are `make_kit_ring_profile(inner, outer,
  y0, y1)`. L3 sites are `add_loft(builder, Kit_loft{...})`: rings
  counter-clockwise seen from the last ring's end, polygon ends as seen at
  the last end, a lying member `.map = Kit_loft_map::along` with
  `seam_point` on its underside. L5 sites are `add_extrusion(builder,
  Kit_extrusion{...})` with the outline at the front and its first point at
  the back or underneath (an `add_x_prism()` section becomes the outline at
  x1 with `.depth = {x0 - x1, 0, 0}`, `along`); L6 sites make
  `Kit_sweep_station`s with side = cross(up, travel), both scaled to the
  section, and call `add_sweep()`; L7 sites call `builder.add_strip(first,
  second, path, map)`.
- MP5 Gate: the file's suites plus `Kit_shape_library*` and
  `Kit_blocks.*`; counts and pins unchanged unless the catalogue names a
  change.
- MP6 A file-local ring solid becomes a thin wrapper that fills a
  `Kit_loft` and adds no facet itself: its fans or polygons are
  `first_end` / `last_end` (a flat fan stays a `fan`, never a `polygon`),
  its per-band slot list is `band_slots` and the ends' `end_slots`, a patch
  or per-cell slot is `cell_slots`, its diagonal rule is `cell` (the
  windings decide `diagonal_a` (a, b, c) or `diagonal_b` (a, b, d)), a
  per-cell or per-side rule is `cells` or `mirrored` with `mirror_run` the
  points of a side, per-ring w1 is `ring_w1`, hard ring loops are
  `hard_rings`, a ring set built from interleaved vertices is reordered
  ring after ring. The seam is `get_kit_loft_texture_seam_point(points, n)`; a
  loft whose point count follows `detail` states `around_length` from its
  dimensions (N2). Rings of a circle or a plan are `add_lathe()`; a
  per-cell fan end slot fits no option and stays hand-built (H6).

- P4 (`sonnet`, done) L1, L2, L4 in `kit_shapes_extra_09_16.cpp`,
  `kit_shapes_extra_17_24.cpp`; `add_tube()` and `add_cut_prism()` are lofts
  (`around`); geometry unchanged. The cut prism picks its seam point as L4
  does (a file-local function).
- P5 (`sonnet`, done) L1, L2, L4 in `kit_shapes_extra_25_32.cpp`,
  `kit_shapes_extra_33_36.cpp`; geometry unchanged. `add_prism_between()`,
  `add_rope()`, the builder's `add_x_prism()` (P7), and the boat skins and
  rim (hand-built) stay.
- P6 (`sonnet`, done) L1, L2, L4 in `kit_shapes_machine_01_08.cpp`,
  `kit_shapes_machine_09_18.cpp` with `make_kit_ring_profile()` at the ring
  sites; the cam, `add_bored_plate()` and `add_bored_prism()` are lofts
  (`loop`). The nut gained the catalogue's rim points (default hex 72 to
  96 triangles, budget 100). `get_kit_cam_pear_reach()` is shared;
  `add_x_bar()` stays as a wrapper over `add_prism()`.
- P7 (`opus`, done) L5 - L7 with tests `Kit_blocks.*`; the five
  `kit_shapes_extra_*` files are on them with geometry unchanged
  (`add_prism_between()` and the builder's `add_x_prism()` removed;
  `add_rope()` and `add_arch_arm()` stay as wrappers that make stations).
  Deviations: `Kit_extrusion` has a `flat_frame` for its caps and lofts
  the back as ring 0 (the outline last); `add_sweep()` takes its seam by
  `get_kit_texture_seam_point()` from the first station's frame (side as x, travel
  as y, up as z) and makes the end rings hard when it shades smooth; a
  `ruled` strip has t 0 on the second row and the ruling's length on the
  first (T3 with its winding).
- P8 (`sonnet`, done) The L5 and L6 sites of the two `kit_shapes_machine_*`
  files (`add_flat_prism()`, the gear teeth, the bevel tooth (`back`), the
  follower wedge, `add_wire()` as a wrapper over `add_sweep()`); geometry
  unchanged.
- P9 (`opus`, done) `kit_shapes_build_21_24.cpp` on L2 - L5 (MP6):
  `add_limb()`, the cap, ridges, panel and `add_arch_band()` (`along`)
  are lofts; profiles and lathes are `add_lathe()` with point caps; posts
  and turned boxes are L2; prisms and both pyramids are L5; geometry
  unchanged. `mirrored` now takes the catalogue's `mirror_run` (a side's
  points); `get_kit_loft_texture_seam_point()` is new. The conch stays
  hand-built: its end fan has per-cell slots (H6).
- P10 (`sonnet`, done) `kit_shapes_build_13_16.cpp` on L2, L3, L5, L7: blade
  bands (`fitted`, u folded across the width), stem, bud, stone,
  window surround and casing, platform tiers, dentils, pediment strips
  (`ruled`), bars along their length; geometry unchanged.
- P11 (`sonnet`, done) `kit_shapes_build_17_20.cpp` on L2 - L5: baluster
  and newel lathes, cane, railing post, strip prisms (`along`), talus and
  rock arch (`along`) lofts, pickets, slats, spiral step, twig
  extrusions, boxes by MP3; geometry unchanged. The bamboo leaf and
  `add_flight_body()` stay hand-built.
- P12 (`sonnet`, done) `kit_shapes_nature.cpp`, `kit_shapes_nature_rocks.cpp`,
  `kit_shapes_nature_terrain.cpp`: ring solids, polar grids, terrain grids
  and skirts (strips), basalt prisms and the dune (`paired`) are lofts;
  the land mass and the cliff are projected (Q6); geometry unchanged.
- P13 (`opus`, done) L8 (`add_leaf_shell()`, `map_fitted()`,
  `make_kit_leaf_frame()`) with tests `Kit_blocks.*`;
  `kit_shapes_nature_plants.cpp`: shells and the fan leaf on L8 (rim and
  end walls planar quads: palmetto 1246 to 1018 facets, triangles
  unchanged), ribbons and the rachis lofts (`fitted`), stems lofts
  (`around`), the clump's root ball `add_prism()`; the builder's ring
  solids and prism are removed; `kit_two_pi`, `get_kit_around_y()` and
  `draw_kit_signed()` are shared in `kit_shapes.hpp`. Deviations: a fitted
  loft cell whose shares fall reads 1 - share (the folded back unmirrored,
  P10's blades too); `map_fitted()` maps edge-on facets (rim walls) by T4
  about the upper normal.
- P14 (`opus`, done) `kit_shapes_architecture.cpp`, `kit_shapes_medieval.cpp`:
  pillar, pier, tower head and flat top are `add_lathe()` (the square
  pier and the tower a `plan`); the medieval `add_prism()` and
  `add_sweep()` are gone: their stations are lofts mapped `along`
  (`add_station_loft()`; the base with `cells` and `cap_pieces`, the
  string course a `loop`); the arch faces and the tower wall's faces,
  jambs, sills and heads are strips; geometry unchanged. Deviations: the
  arch strips run per slot and read vertex coordinates (s along each
  face over the whole arch) so they continue across stones and grooves;
  the tower wall faces read s around the plan (T6, seam at the back), t
  down; the tower's unequal level faces and the arch feet are projected
  (T4); lofts, not L6, since the stations carry no frame.
- P15 (`sonnet`, done) `kit_shapes_basic.cpp`, `kit_shapes_classical.cpp`,
  `kit_shapes_japanese.cpp`, `kit_shapes_roof.cpp`: cylinder, column and
  scroll lathes, sheared posts (a sheared frame), the torii lintels and
  the roof slab and body lofts (`along`, `cap_pieces` for the roof's cap
  cells), stairs, entablature outline and roof ring bands ruled strips
  (their vertices are shared with hand-built faces); triglyph bars and
  regula by `along` maps; geometry unchanged. The roof courses, caps,
  wedge, stairs side walls and entablature end caps stay hand-built (C).
- R0 (Fable, done) No regression in the moves (winding, slots, hard
  edges, wind, geometry). The findings and where each goes:
  - R0F (`opus`, done): `planar` kind, `map_projected()`, `station_s` /
    `ring_t`, flat fan ends, the `around`-only period, `end_cell_slots`,
    the `_texture_seam_point` names, the shared helpers in
    `kit_blocks.cpp`, `add_kit_outline_prism()`.
  - C1: roof ring bands map by `map_planar()` per side (apex triangles
    have zero texture area today).
  - C7 (done): long members still upright (bridge pier shaft and plinth, drip
    course, gablet slab); the stump's `around_length` takes its root flare.
  - C3 - C5: lying lathe caps take world up for their flat frame; the
    literal along / leaning / rising `Kit_frame` copies use the makers;
    sweeps and lofts whose length follows `detail` state it (spring,
    worm, garland rope, arch arm, tube, cut prism); `Kit_wire_point`
    becomes `Kit_sweep_station`.
  - C6: window surround and casing state their lengths (N2).
  - C7 (done): the conch moves as an `around` loft with `end_cell_slots`.
  - C8: land top and cliff face by `map_projected()`, the land's walls
    `around`; hill and rock arch state lengths and the rock arch its
    `seam_point` (the seam rule ties on its ground ring); the japanese
    curved beam states its `seam_point` too.
  - C9: clump, trunk, limb and conifer tier pass `ring_t` from the
    profile; a fitted fan's point takes v = 1 or 0 exactly; stalks in a
    bark or shoot slot map `around`, foliage stalks take a narrow u band
    at the midrib.
  - B4 (done): `add_leaf_shell()` names its wall facets for `map_fitted()`.
  - R4: per-file copies of `pi`, axis constants and `golden_angle`;
    inline `{cos, 0, -sin}` and `next_range(-1, 1)`; dead `x_axis` /
    `z_axis` (`extra_17_24`), `<span>` (`extra_25_32`), `<numbers>`
    (`japanese`), the `run` argument of `add_lantern_ring`.
  - Accepted: the spiral step's seam on a hard corner (L5: a prismatic
    outline's seam lies on a hard corner); the rock arch `along`.

### B Helpers

- B1 and B2 are folded into P3 - P13: the blocks state their coordinates,
  `add_box()` and `add_beam()` map through L2, and the builder's other
  solids are replaced by L3 - L5. `add_band()` and `add_strip()` with
  `from_vertices` read the parameters of the vertices they join.
- B3 is folded into the C units: the helpers left outside the blocks are
  those of "Faces left hand-built".
- B4 (`sonnet`, done) `add_leaf()` and its arched cap map fitted
  (`map_fitted()` takes the wall facets, named by `add_leaf_shell()` and
  `add_leaf()`); `add_kit_sweep()` maps wood by T6 (T8; since R2F: u
  around from the back point, v along from the top) by rewriting the
  sweep's coordinates before `add_mesh()` (`around_length` from the
  caller's dimensions, T9), its caps planar, so `erhe::geometry` stays as it
  is; the layout child meshes of `stairs_mesh.cpp` (since R2F the bottom and
  the sides unrolled) and `floor_polygon.cpp` map planar. Survey: `nature.palm` and
  `nature.palm_clump` keep K4 failures (the trunk's rings narrower than the
  widest by more than 1 / 1.5: T6 against K4), `nature.palm` K5 failures at
  the nuts' tip fans and caps; `basic.cylinder`, `nature.land_mass` and
  `prop.barrel` were passing and are enforced.

After B4 the orchestrator runs the survey once and sizes the C units from
it: a file without failing shapes needs only its enforcement lines.

- B5 (`sonnet`, done) K4 counts a metric facet denser than the tile in
  its around direction as `taper` (U8), K5 counts an edge ending at a fan
  apex as `pole`; survey columns and tests added; 10 shapes enforced
  (`nature.palm_clump`, `prop.pot`, `machine.nut` and others). Survey:
  55 of 104 shapes still fail.

Survey after B4 (65 of 104 shapes fail; failure counts summed over the
rows): machine_01_08 4374 (bolt 4058), build_17_20 4019 (bamboo 3199),
nature_plants 3907 (palm clump, palm), extra_33_36 2304 (boat 2256),
architecture 2444 (door wall 2400), build_21_24 2406 (shell 1920), roof
864, nature 768, extra_17_24 503 (tunnel), extra_01_08 498 (broken
wall), basic 444, build_13_16 419, machine_09_18 382, nature_rocks 272,
medieval 268, classical 256, nature_terrain 246, extra_09_16 134,
extra_25_32 124.

### C Generators

Each C unit takes its files' rows of "Faces left hand-built" and the
failing shapes of the survey, gives the faces coordinates as that table
says, corrects a block call whose shape fails a check (a wrong map, seam
point or length), and adds the files' shapes to the enforcement list.

- C1 (`opus`, done) `kit_shapes_basic.cpp`, `kit_shapes_classical.cpp`,
  `kit_shapes_japanese.cpp`, `kit_shapes_roof.cpp`: literal faces, the
  roof courses and the ring roof bands by `map_planar()`, the column's
  round lathes with hard end rings; the recipes are in
  `doc/editor/level_kit_shapes.md` "Shared construction"; the files'
  shapes enforced, `Kit_texcoords.c1_forms` checks the other forms.
- C2 (`opus`, done) `kit_shapes_architecture.cpp`, `kit_shapes_medieval.cpp`:
  `Relief_slab` projected per face, the arch's steps planar and its faces'
  t from the stones' envelope, the tower's level faces planar and string
  course whole tiles long, merlons planar, doorway jambs `along`; the
  arch's arrises and the creases across its faces at grooves, steps and
  feet hard edges (U9); the files' shapes enforced,
  `Kit_texcoords.c2_forms` checks the other forms.
- R2 (Fable, done) Review of B4, C1, C2 and the Q9 hard edges: the arch,
  `Relief_slab`, the tower, merlons, wedge, stairs side walls and caps
  sound; ten findings, every one accepted with the reviewer's fix (R2F).
- R2F (`opus`, done) The R2 findings: K5 fails a translation jump where either
  facet is `planar`, and the curved ring roof maps unrolled (s along the
  eave, t the slope length over the rings); `add_kit_sweep()` maps wood by
  T8 (u around from the back point, v along from the top); K4 judges taper
  per component of metric facets joined by continuous or seam edges (the
  least dense within 1.5 of the tile); `add_leaf()` maps fitted from the
  sweep's grid; `add_loft()` names the band edges at its hard rings above
  the crease angle; K5 poles need a real fan; the stairs' bent bottom maps
  unrolled; the tests assert what they claim, the forms tests run
  `check_kit_mesh()`; the protocol comments move to
  `doc/editor/level_kit_shapes.md`.
- R2G (`opus`, done) K5 at a fan's seam (U10): the edge from a fan apex to the
  ring vertex where the fan's ring seam lies counts as `pole`, where the
  apex passes the fan test and the ring ends differ by the seam's
  translation; the nuts' tip failures of `nature.palm` go with it.
- C3 (`sonnet`, done) `kit_shapes_extra_01_08.cpp`, `kit_shapes_extra_09_16.cpp`:
  the broken wall by `map_planar()`, tube maps from radii, flat tops of
  lathes hard rings; the files' shapes enforced, `Kit_texcoords.c3_forms`
  checks the other forms.
- C4 (`sonnet`, done) `kit_shapes_extra_17_24.cpp`, `kit_shapes_extra_25_32.cpp`,
  `kit_shapes_extra_33_36.cpp`: the tunnel bore maps `along` (U13: u along
  X, v around its outline, which does not follow `segments`), its ends and outer faces planar; the boat's skins and rim state their
  corners from the (station, strake) grid (s the longest step along a strake,
  t the arc across the station) and its gunwale rim is one strip around the bow
  with a whole-tile seam at the stem; flat ends of lathes, the antenna dish's
  rim and the boat's rim edges are hard; the broken arch's sweep takes `station_s`
  along its outer edge (R3F) and hard end rings; the files' shapes are enforced and
  `Kit_texcoords.c4_forms` checks the other forms. Limits found: a tank dome
  under about 0.05 radii deep, a broken arch rising over about 8 half spans at
  its default segments, and a boat as wide as it is long still fail (K5, K6,
  K4).
- C5 (`sonnet`, done) `kit_shapes_machine_01_08.cpp`,
  `kit_shapes_machine_09_18.cpp`: the bolt's helical shank maps u around the
  axis from the back and v by the profile's arc length from the top, the
  profile taken along the thread's rise so the map continues across the turns
  (the tip cap and the start and end faces are planar, the tip ring, root and
  crest lines hard); the worm, spring and lock washer wires take
  `station_s` from their widest corner (`get_kit_wire_station_s()`) and the
  worm's end rings are hard. All 18 shapes are enforced and
  `Kit_texcoords.c5_forms` checks the other forms; no vertex, facet or
  triangle count changed. Fractional seams: the bolt's shank (under two tiles
  around at every diameter, Q2); the others come from the blocks. Limits found:
  a bolt thread turn under about 0.04 radii (diameter 0.5 with 40 turns, or with
  length 0.1) fails K5 at the tip.
- C6 (`sonnet`, done) `kit_shapes_build_13_16.cpp`, `kit_shapes_build_17_20.cpp`
  without their plant and rock shapes: the window wall's wall faces and the
  pediment's body are flat faces mapped by `map_planar()` from the piece's frame,
  and so is the stairs' flight body (no stretch, no shear). The window surround
  loft takes `ring_t` from its rings' offsets (a square corner's cell at the
  tile, U12, so the count of segments moves no bound) and names as hard rings the wall's two rings and both sides of the
  flat band; the pediment names the ridges of its rake risers and sides as hard
  edges; the platform's chamfer tops and deck ring are hard rings, so the
  shapes also pass under smooth shading. The window wall, pediment, railing and
  stairs are enforced (the platform, timber bay and spiral stairs were) and
  `Kit_texcoords.c6_forms` checks the other forms of all seven (about 130, a
  third also smooth). No vertex, facet or triangle count changed. Limits found: a window wall under smooth shading
  and thinner than about 0.18 m (the groove shallower than 45 degrees) fails K6
  on two facets (K5 under 0.03 m); it passes in the default faceted shading.
- C7 (`sonnet`, done) `kit_shapes_build_21_24.cpp` (it holds no plant shape): the
  bridge deck's spandrel wall is an extrusion of its outline with convex cap
  pieces (faces flat, T4; seam at a hard corner), its pier shafts map along Y
  and its plinths along Z, the buttress's drip courses and gablet base along X;
  the conch is an `around` loft with `end_cell_slots` (the shares summed over
  the rings); the scallop's
  valve maps metric by U14 and U15 (R3G, R3G2; the rim and each notch's ray are hard edges); the starfish's flanks are a loft, its underside planar,
  its upper side projected from above (T11); the stone lantern's window panels
  are two lofts (opening wall, outer edge) and two flat plates, its flat fans
  meet their bands at hard rings, its cap's hips are hard. The bridge deck, log, shell and
  stone lantern are enforced (the buttress and the blocky tree were) and
  `Kit_texcoords.c7_forms` checks the other forms of all six (about 200, a third
  also smooth). For the user to review: the scallop's rim and notch
  rays and the lantern's cap hips and flat tops shade as hard edges. Limits
  found (R3F re-ran the forms inside derive ranges; its line has the present
  list): the driftwood form (its bark patch of whole cells moves with the
  detail, K7), a square stone lantern
  0.6 high and 2 wide (K5: its cap's underside band lies 2 degrees from the
  flat fan, nearer than the block's flat test and the check's smooth test
  tell apart) and a bridge deck of sixteen courses and 32 m under smooth shading
  (K5).
- R3 (Fable, done) Review of C3 - C7: thirteen findings, every one accepted
  (U11 - U14). Many listed limits and shape changes came from K4's factor 4
  applied to compression and from constants set just under the thresholds.
- R3F (`opus`, done) R3 findings 1, 2 and 5. K4 by U11 (Checks). The C3 -
  C7 tip and ring edits are reverted with their pin rows and triangle counts:
  the lamp post's lantern roof rings (0.42, 0.24), hood hat tip (0.5) and
  hanging hood tip (0.45), the amphora's neck (0.6 of `neck` again), the
  lantern's roof ring (0.11) and the lighthouse's (0.2), the railing pyramid
  (a tenth of the height at most), the conch's ten stations, the stone
  lantern's cap shares (0.76, 0.54, 0.35, 0.20). U12: `get_kit_longest_cell_t()`
  (`kit_blocks.cpp`) gives each ring its metres along from its band's longest
  cell; `get_kit_wire_station_s()`, the conch, the starfish, the stone
  lantern's cap and the log's limbs use it. Two shapes whose points follow
  `segments` measure the same rule on their dimensions (T9): the window
  surround a square corner's cell from its rings' offsets, the broken arch the
  outer edge's arc length (`Kit_arc_length`). Around: the widest ring's length
  (the lying trunk's circumference, the conch's and the cap's widest ring); the
  stump's root ring circumference at the roots' mean reach, and its along from
  the profile of its rings at the farthest and the nearest reach. The starfish
  takes the widest ring's shares (the loft's default; the top ring, longest by
  its zigzag); its bottom ring's fail more (15 facets at the default, up to
  1.84 m per tile). Forms re-run and added: the amphora's neck 0.4
  (`c3_forms`; every neck 0.3 - 0.9 at three sizes passes); a worm of module
  0.04 and diameter 0.1, a lock washer 0.05 thick, an extension spring of wire
  0.1 (`c5_forms`; worm, lock washer and spring over their derive ranges
  pass); a starfish of 10 arms, three conch seeds, stumps 0.5 - 4 long and
  0.2 - 0.8 wide and of 6 - 12 points, logs as wide as long (1 by 0.8, 1 and 2
  by 2) (`c7_forms`). Limits left, stretch along u just above 1.5 (T11): a
  starfish of 9 arms (18 facets of the lower flank rings, 1.52 - 1.54 m per
  tile; it left `c7_forms`) and the default at seed 15 of 16 (6 facets, 1.51 -
  1.53); a conch of 11 ribs at seeds 0 and 4 (2 facets, 1.51 and 1.53; 2 of 64
  forms over ribs 5 - 12 and seeds 0 - 7). Stumps fail K6 (a tangent off u on
  1 - 5 corners) at 14 points (every seed tried), at 12 points seed 2, 0.5 long
  and 0.8 wide, and thin and tall (4 - 8 long at 0.2 - 0.4 wide); one 8 long
  and 0.2 wide also fails K4 (sheared facets, 1.86 m per tile). A log 0.5 long
  and 0.8 or 2 wide fails K5 (and K7 at 2 wide); driftwood K7 (R3H). The
  scallop (R3G): 7 of 32 forms of 11 and 12 ribs over seeds 0 - 15 fail K6
  only (1 - 5 corners). For the user to review: the lamp post, amphora,
  lantern, lighthouse, squat railing, conch and stone lantern cap have their
  silhouettes from before C3 - C7; a bound on compression, if wanted, is a
  second surface (a hard ring that starts a new surface at a neck or finial),
  not a shape edit.
- R3G (`opus`, done) R3 findings 3, 4, 6, 10, 11 and the lying lathe caps of
  finding 7. `add_loft()` names the ring around each flat face (polygon,
  paired or flat fan end, flat band) hard where it would shade smooth into its
  band (an edge within the crease angle, or any edge of a `smooth` loft); the
  crease angle is the builder's (`Kit_mesh_builder builder{get_kit_crease_degrees(values)}`
  in every generator), so `crease_degrees` left `Kit_loft` and `Kit_lathe`, and
  the per-site flat-ring arrays (barrel loop, mooring, lamp post, lantern, fire,
  buoy, lighthouse, tank, antenna, garland, bolt heads, piston, bevel gear,
  column, stone lantern, platform, window surround's flat band, arch arm and
  worm end loops, stem, stone and rock ends, sweeps' smooth ends) are gone. The
  cam and the camshaft's lobes are `add_kit_bored_plate()`: rim and bore walls
  two lofts, each mapped by its own ring, the faces planar strips
  (`get_kit_rim_point_s()` removed); a snail cam lifting 6.7 radii and a lobe
  lifting 4 and 25 radii pass (`c5_forms`). The cracked floor's walls map planar
  with hard corners, its tilt clamp removed (no pin changed; tilt 4 on 5 cm and
  smooth shading pass, `c4_forms`). A lying lathe's (and lying lobe's) flat faces
  take world up. The bolt's period goes through `get_kit_around_length()`; the
  tunnel's bore maps `along` (U13) with its head length by `Kit_arc_length` over
  `get_kit_arch_head_point()`. The scallop's underside is projected from below and
  its rim wall maps u along the rim and v down (its upper side: R3G2). Shading:
  every enforced shape's corner normals are unchanged (a per-corner comparison
  over five value sets each under smooth shading) except the worm's thread ends
  and the stone lantern's jewel, which at HEAD were averaged across their 51 -
  60 degree arrises through the hard end rings and now split by the crease
  angle; the cam and camshaft shade the same with their facets reordered. The
  nature shapes left to C8 and C9 shade differently where a flat end now has a
  hard ring (bamboo, land mass, dune, hill, rock arch, rock spire, palm shrub;
  the dune's and bamboo's K5 failures go to 0).
- R3G2 (`opus`, done) The scallop by U15: both sides fans from the umbo, u by
  each column's widest cell, v along the rays. Forms re-run (ribs 5 - 12,
  seeds 0 - 7, faceted and smooth, 128): 126 pass every check; ribs 12 at
  seeds 2 and 4 under smooth shading fail K6 on one corner (MikkTSpace gives
  a zero tangent at a furrow's rim corner; the same corner failed under the
  fitted and the projected maps, so it comes from the geometry, not the map).
  The 23 scallop rows are back in `c7_forms` with two forms of 11 and 12 ribs
  that the rim-length u failed; `c7_scallop_forms_but_stretch` is deleted.
- R3H (`sonnet`, done) R3 findings 7 (the along, leaning and rising literal
  `Kit_frame`s are the frame makers' now, the wire's points are
  `Kit_sweep_station`s with unit `up` and `side`, so `Kit_wire_point` is gone;
  no pin row moved), 8, 9, 12 and 13. `c3_forms` runs `check_kit_shape()`.
  Tests of the direction and seam claims: the bridge pier shaft along Y and its
  plinth along Z, the buttress drip courses along X, the tunnel bore along X and
  independent of `segments`, the bolt shank's v across its turns, the boat
  rim's whole-tile seam at the stem, and driftwood failing nothing but K7. The
  contact sheets `logs/c3_contact_sheet.png` - `logs/c7_contact_sheet.png` are
  re-rendered with `scripts/level_shape_render.py --fit --lights-off --sun 3
  --ambient 0.5`: each shape framed to its bounds, a uv pass and a tangent pass
  side by side, every tile labelled; C6's plant and rock shapes are left out.
- C8 (`opus`, done but the rock spire) `kit_shapes_nature_rocks.cpp`,
  `kit_shapes_nature_terrain.cpp` and the rock shapes left by C6 (boulder
  cluster, stepping stone, rock arch): T11 over the lofts.
  `get_kit_widest_cell_s()` (`kit_blocks.cpp`) gives a loft's `point_s` and
  length around from each column's widest cell over its rings (U12 around). The
  cliff face is one surface patch of its grid: u along the rows, v down the
  columns, by its widest columns and longest row bands; Q6's projection from
  the front (R0) stretches 1.5 - 1.7 m per tile on 40 facets of the default
  (cracks, buttresses), 3.1 at roughness 0.8 and 6.7 over layered shelves, so
  K4 (U11) rules it out. The face's end columns and bottom row are hard edges
  and the skirt maps planar; the shore's sand border is hard too. The dune takes
  `ring_t` by its longest cells (52 facets failed K4, and K7, at asymmetry 0.8).
  The boulders and the stepping stone map by widest columns and longest bands
  (the defaults' stretched facets, 2.1 - 2.3 and 1.9 m per tile, are gone). The
  rock arch states `seam_point` 0 (the opening's outline, its underside) and both
  lengths from its dimensions, since its sections' draws follow `segments` (T9):
  `Rock_arch_lengths`, the stated arch with the sides' middle draws and the
  noise at its most outward, its longest line along and widest section around,
  shared by the bands' longest and the columns' widest cells; the section point
  is `get_rock_arch_section_point()` and the draw ranges named constants. The
  dune, ground patch, boulder cluster, stepping stone and rock arch are enforced
  (the cliff, shore, water and basalt columns were) and `Kit_texcoords.c8_forms`
  checks 97 forms (each default in the other shading, derive range ends, seeds,
  faceted and smooth). No vertex, facet or triangle count and no pin row changed.
  Stopped, for the user to rule: the rock spire's default fails K7 on its grass
  slot. A ledge starts at column `draw % segments` and spans `2 + draw %
  (segments / 3)` columns, so its shelf cells (grass) lie elsewhere at another
  detail; a metric map's bounds
  follow those cells and a planar map breaks K5 across the shelves' bent facets
  under smooth shading. Placing the ledges by angle fixes it and moves the
  default's ledges. Its stack and mesa forms also fail K4 (bands along at 1.6 -
  1.7, a fallen block at 1.51 m per tile). Limits found (swept over the derive
  range ends at seeds 0, 3, 7, faceted and smooth): a rock arch at roughness
  0.75 - 0.9 with 20 - 24 segments fails K6 under smooth shading on 1 - 19
  corners (twisted sections; the same at HEAD), and one of 384 (span 2.5,
  thickness 0.8, depth 2.6, roughness 0.9, 24 segments, seed 3) K4 at 1.52 m per
  tile along; 15 of 1152 cliffs, all 4 m high and 3 m deep at roughness 0.8, fail K6 under
  smooth shading on 1 - 9 corners (steep crack and buttress facets); a ground
  patch of 8 segments, size 6, dome 0.1 and irregularity 0.5 - 0.6 K6 under
  smooth shading (2 - 10 corners; its generator is unchanged); a stepping stone
  4 m wide and 0.05 m thick K5 (its bevel lies 3 degrees from the flat top, the
  stone lantern's limit). For the user to review: the shore and the water map u
  along Z and v along X, so their grid reads turned a quarter seen from the
  front; the cliff face's and the shore's border hard edges under smooth shading.
- C8B (`opus`, done; the spire not enforced) The rock spire by U16. A ledge is
  a start angle and a span of 1/6 - 5/12 turn, drawn (integer draws) from its
  own stream "rock spire ledges", covering the columns whose nominal angle i / n
  falls inside, at least two (`make_spire_ledge()`). The default's ledges move:
  before, columns 5 - 9, 8 - 9 and 10 - 2 of 12 (150, 240 and 300 degrees,
  spans of 5, 2, 5 columns); after, 9 - 0, 0 - 4 and 1 - 2 (270, 0 and 30
  degrees, spans 4, 5, 2). Taking the ledge draws off the `cells` stream also
  changes the default's cell diagonals and fallen block count: 396 to 376
  triangles (206 to 194 vertices); the pin rows of seeds 1, 3, 17 and the
  triangle count row are updated. Mapping: the grid's `ring_t` is a column's
  nominal profile through every ledge (the rows' heights and reaches from the
  dimensions, T9) shared by the bands' longest cells (U12); a fallen block maps
  by `get_kit_widest_cell_s()` and its longest band. Every form's K4 failure
  goes (32 forms of four forms and seeds 0 - 7 have none). Not enforced: the
  default and 22 of those 32 forms fail K7 on the grass slot. Its shelf cells are
  the cells between two covered columns, so at 6 against 20 columns a ledge's
  ends lie up to a cell apart (u bounds differ by 1.5 - 3.8 tiles of 22, and by
  up to 19 where a ledge reaches the seam at one count only) and the
  shelf rows' and a flat top fan's v follow the random columns (0.1 - 0.3 tiles
  against a 0.15 tolerance); no map that continues across the shelves passes, a
  planar map of the shelf facets passes K7 only with every edge between them
  hard (flat-shaded grass under smooth shading), for the user to rule. The rock
  slot passes K7 in every form. No form joined `c8_forms`. For the user to
  review: the default's moved ledges (`logs/c8b_contact_sheet.png`, before and
  after).
- C9 (`opus`, done but the tree) `kit_shapes_nature.cpp`, `kit_shapes_nature_plants.cpp`
  and the plant shapes left by C6 and C7. Leaves: the bamboo leaf and the
  leaflets map by `map_fitted()` (a leaflet's frame bounds its corners, its
  ridge's side the upper face); a blade and a frond's rachis keep `fitted` and
  state their fan points by `end_t` (a new `Kit_loft` member: a fan point's t,
  and around, t counted from the last one), the tip at the arc's end, so a
  curled crozier's tip no longer runs past v 0 at few stations (K7). A palm's
  fan leaf takes its frame from its arc's radius and half angle (T9: its rim
  points follow the sectors), and `map_fitted()` maps the wall facets from the
  attachment, not the tip, so a fan's rim walls stay inside u 0 - 1 at three
  sectors (the fan palm's and rhapis' K7). Wood (T8): the round stalks and
  croziers of `add_ribbon()` map around as wood (u around the first station's
  section from the seam at the back, v along from the tip by the longer of the
  midrib's and the keel's arc, U12), the blades stay fitted; the stems'
  `ring_t` is the longest cell of each band over the columns their draws can
  make; the conifer tiers' bands and cap points come from the dimensions (K7 at
  seed 7); the rock's pieces map by `get_kit_widest_cell_s()` and
  `get_kit_longest_cell_t()` (the slab form's K4). Every other loft inside the
  wind branch scopes (limbs, forks, twigs, canes, the palm trunk) already mapped
  wood around from the back and along from the top, the clumps metric around.
  `add_kit_sweep()` names a cap's ring hard where it would shade smooth (the
  coconut's nut tops, the palm's 18 K5 failures) and takes a `widest_scale`:
  the palm trunk passes its species' widest key times its ring bulge, since its
  keys follow its steps (date and bottle K7). The hill by U16: the crest stands
  toward an angle drawn from the stream "hill crest" (with the spur's phase),
  the rocks 20 degrees apart about it at one of four distance shares, on the
  surface without its noise, so neither moves with `segments`; its grass maps
  around at the foot's circumference, v from the crest by the nominal longest
  column (`end_t`). The default's crest moves (seed 1: centroid (-0.44, 0.46,
  0.05) to (0.43, 0.47, 0.26); seed 3 (-0.51, 0.38, 0.09) to (0.01, 0.38,
  0.55); seed 17 (0.15, 0.27, -0.65) to (0.01, 0.27, -0.63)); the rim, the
  counts and the horizontal bounds are unchanged, the top moves with the rocks
  (up to 2 cm), and the three pin rows are updated. No other vertex, facet,
  triangle count or pin row changed; the wind data is unchanged. Enforced: rock,
  hill, bush, palm, leaf plant, palm shrub, succulent, grass tuft, bamboo (the
  land mass and palm clump were); `Kit_texcoords.c9_forms` checks 199 forms
  (each default in the other shading, every species and form, derive range
  ends, seeds 0, 3, 7, faceted and smooth) and
  `c9_hill_crest_and_rocks_do_not_follow_segments` the crest and the rocks.
  For the user to rule: the tree's default fails K6 under its smooth shading
  on one corner of a foliage clump: a clump's rings stand half a column apart
  and its diagonal cells put a triangle whose u runs along the lower ring at
  the upper ring's vertex, 60 - 90 degrees off its neighbours' u (any map
  around does it; a fix changes the clump's diagonals or sides, its
  silhouette), so the tree is not enforced; over 12 forms each under smooth
  shading the broadleaf fails on 9 (1 - 3 corners), the bare tree on 4 (1 - 2),
  the bush on 6 (1 - 2; its default passes). The land mass under smooth shading
  fails K5 on about 232 edges: Q6 maps it planar per facet, and a continuous
  map (T11) would put its turf benches, placed by column (T9), in the grass
  slot's bounds (K7), as U17. Limits: a fern's and a tree fern's croziers
  under smooth shading fail K6 on 1 - 11 corners in 10 and 8 of 12 forms (7
  stations through a full curl; the same corners failed under the fitted map).
  Fractional seams for the reader: the shells' rim walls (`map_fitted()`'s T4
  per wall facet; 60 - 300 edges on the fan and heart shapes), and stalks,
  limbs and nuts under two tiles around. For the user to review
  (`logs/c9_contact_sheet.png`): stalks and croziers now read the leaf
  material as wood; the hill's moved crest; the nut tops' hard ring.

### D Completion

- D1 (`sonnet`, done) Documents: `doc/editor/level_kit_shapes.md` "Shared
  construction" states T1 - T11 and M1 - M7 as current behavior, and each
  shape section whose mapping differs from them says how;
  `doc/editor/level_tools.md` "Kit brushes" states M8; `python3
  scripts/check_doc_links.py` is clean. Done: "Shared construction" has a
  "Texture coordinates" subsection (the rules, the builder, the blocks, the
  hand-built recipes) in the kit's own words, the shape sections' lines
  carry no plan labels, and the limits for review (rock spire, tree, land
  mass) read as behavior.
- D2 (orchestrator, done 2026-12-12 at b5d2f89f6) Final pass: `editor`,
  `editor_level_tests`, `mcp_server_tests`, `editor_brush_tests` and
  `editor_asset_tests` build; the whole `editor_level_tests` passes (1123),
  `editor_brush_tests` (15) and `editor_asset_tests` (91) pass;
  `scripts/level_shape_render.py` renders all 176 rows with `--uv-check` and
  with `--shader-debug 4` (sheets `logs/d2_d2uv_sheet.png`,
  `logs/d2_d2tangent_sheet.png`), every shape textured and its tangents
  continuous; `ctest` passes every test it built (1813 of 1855, the 42 others
  not built in this tree). Not passing, in the windowed OpenXR Debug build:
  `scripts/level_tools_verify.py` 2445 of 2453 (one section run twice: after
  an Alt + right click the kit preview no longer follows the pointer, so the
  next click places nothing) and `mcp_server_tests` 101 of 105 (an injected
  click, wheel and handle drag do not reach the viewport; one scene reset
  cycle leaves a scene open). The series changes no input, viewport or
  Brush tool code; R4 judges whether it is involved. The pass fixed two
  script defects: the verify scripts' window handling skips the headset
  viewport, and `level_shape_render.py` without `--only` renders every shape.
- R4 (Fable, done) Review of the whole series: 28 findings
  (`r4_findings.md` of the session, summarized in the units below), every
  one accepted (U19, U20). The final pass's verify and MCP input failures are
  independent of the series (no input, Brush tool or camera code changed);
  they are an open item in `doc/plans/open_items.md`.
- R4G (`opus`, done) Checks and tests (R4 findings 9 - 16): K5 by U20 and
  seams bounded by the stated period (Checks; `add_loft()` and
  `add_kit_sweep()` state theirs, no coordinate changed); setup failures
  counted (the survey's last column); the enforcement and exclusion lists
  name every shape once and the enforced ones run their pin seeds in both
  shadings; `excluded_*` per excluded shape; `limits`; the tunnel, boat rim
  and hill tests strict, driftwood in `limits`, the builder's texcoord tests
  assert one metre per tile; negative cases: a component without a facet at
  the tile, reach along u and v from two facets (allowed: U11 judges each
  direction by the component), K7 at 1.9 and 2.2 % and at its floor, K7
  through `check_kit_shape_texcoords()`, K1 with NaN and infinity. Survey at
  the defaults: K5 failures 0 to 502, fractional seams 669 to 449 (the rest
  stated), whole seams 138 to 154 (faceted shapes judged now), shapes failing
  2 to 10. Limits re-measured: the bridge deck of 16 courses and 32 m and the
  log 0.5 long and 0.8 wide pass K5 (the log fails K7 at seed 6); the rock
  arch's K4 form passes K4; a boat as wide as long fails K5 only. For R4F,
  each excluded or pinned with "R4F" (K5 unless named): land mass (224 - 235
  edges, U19); door wall (6: metric faces 48 degrees from planar ones);
  battlement (24 - 25: planar faces 45 degrees apart); roof (1 at the default,
  the slab's `along` period 9.4 tiles, its seam on the flat underside; hip and
  pyramid 168, curved 11 - 136: planar courses 43 - 45 degrees apart); rock
  arch (7 - 24: its `along` period 3 - 17 tiles, not whole); palm shrub (45 -
  294), the fan palm (109), the rhapis palm clump (84 - 252) and taro leaves
  (40 - 120): fitted u jumps across smooth leaf edges; trestle (2), scaffold
  (4 - 12), tower crane (32) and 16-bay truss (64 - 128): a sheared brace's
  end face within the crease angle of its long face; broken wall's jagged and
  sloped breaks (1 - 12: planar faces 45 degrees apart); bush (K6, 1 - 3
  corners at seeds 3 and 17 smooth: the tree's clumps); the window wall under
  0.03 m (K5 2 faceted too, C6's limit).
- R4F (`opus`, done) Shapes (R4 findings 1 - 8): the land mass maps around
  (U19) with its benches by angle (own stream), enforced; the tree's and the
  bush's clumps take `diagonal_b`, `point_s` by angle and the new
  `Kit_loft::ring_s` (half a default column per ring), both enforced; the
  rock spire stands a column at each ledge end and at the back (places within
  1/24 turn merge), divides each arc between them evenly (so its count grows
  with `segments`: 376 to 444 triangles at the defaults, budget 480, at most
  1026), maps u by angle at those columns and v each band at its longest from
  the dimensions, with `end_t`; it passes K4, K5 and K7 and stays excluded for
  K6 alone (2 corners at seed 3 smooth, 9 and 4 at two roughness 0.9 forms).
  The window wall's surround and casing take their outer ring's true length;
  `add_leaf()` and `add_blade()` state `end_t` and `add_loft()` requires it of
  a fitted fan (the extrapolation is gone); the shore projects from above and
  the water maps planar (u east, v south); a bend band of `add_tube()` is its
  outer side's length. The seam by angle of U20 failed K7 on 15 shapes
  (a slot all the way around has its bounds at the wrap) and is withdrawn by
  U21: seams stay on the nearest point; the spire stands a column at its
  back seam.
- R4F2 (`opus`, done) The shapes R4G's stricter checks failed: each meeting of
  two faces mapped in their own planes is a named hard edge (U9), by the new
  `Kit_mesh_builder::add_hard_creases()`: every box's twelve edges (the
  sheared braces of the trestle, scaffold, tower crane and trusses), each
  merlon, each roof course, the broken wall; the ring roof's hip lines and its
  groups' end rings; the door wall's walls through the slab with the sharper
  edges reaching them. A leaf shell's walls meet at hard edges and map about
  the hub (an open fan's end walls, 2.5 degrees apart at a palm shrub's seed
  17, agree there): the palm shrub, fan palm, rhapis and taro leaves. An
  `along` loft's length around is a whole number of tiles from two tiles up
  (Q2), so the roof slab (seam now on the back's lower corner) and the rock
  arch take whole periods; the rock arch's loose rocks draw from their own
  stream (they moved with `segments`, which failed K7 at seed 17). Door wall,
  battlement, roof, rock arch, palm shrub, trestle and scaffold are enforced;
  `r4f2_forms` runs the forms in smooth shading. The rock arch's K6 at
  roughness 0.9 and 24 segments (1 corner at seed 1, 14 at seed 3) stays a
  limit: the per-point noise of each section grows sharper as the stations
  close up, a geometry question for the user.
- R4H (`sonnet`, done) Consistency and style: the talus rock, the tower
  lofts and string course and the cut prism take the longest-cell band and
  the stubs' limbs the widest-cell columns; `get_kit_flat_frame()` is the one
  flat frame (lathe, plate, cut prism); the nut is `add_kit_bored_plate()`;
  the lying frames are `make_kit_frame_along()`; the stairs' treads and
  risers, the tower merlon body and the tower lintel map as flat faces; the
  arch's back runs s the other way, so v grows outward on both faces. Comment
  blocks over three lines and the plan labels in comments are gone from the
  texture coordinate files; the per-file `pi`, golden angle and axis
  constants are `kit_pi`, `kit_golden_angle` and `kit_x_axis` - `kit_z_axis`
  (the literal `2.4f` of the tree placement stays: a test pins the tree
  positions). Left for later, not needed by D3: the ground patch, the broken
  pillar's length around and the lying trunk keep their nominal length (their
  points follow the detail, R4 finding 18 for the other shapes it lists);
  the gable / hip roof pair (an along loft against an unrolled map), the
  garland bulb's hang, `make_fan_map`, the conch shares and the near
  duplicates `add_stem` / `add_limb` / `add_stone` / `add_rock_piece`; the
  parentheses in `geometry_tangents.cpp` and the wire's non-unit `up`
  (R4 finding 27).
- R4I (`opus`, done) The preview tangent follow-ups of R1 (R4 finding 23):
  the whole geometry of a brush with parts gets `Kit_tangents::none`; the
  Level Kit window's placement rows build preview brushes per step and the
  final brush at the release; `get_brush()` takes the tangents from its
  caller, and flows and layout generations take them from the one preview
  state (`get_flow_tangents()`), so `run_flow_preview()` builds preview
  brushes; `level_get_pieces` `brush_tangents` and `level_get_kits`
  `brush_builds` back the verify checks (`--only-thumbnails`,
  `--only-layout-drags`, `--only-flow-preview`).
- D2B (orchestrator, in progress) The final pass again after R4F - R4I, as
  D2. Passed on 3a8c4c7e5 (2026-12-12): the builds; the whole
  `editor_level_tests` (1133), `editor_brush_tests` (15) and
  `editor_asset_tests` (91). Still to run, with no user editor open (they
  launch editors that share `logs/log.txt`, and the verify script rewrites
  `config/editor/*.json`: back up the user's `desktop_windows.json` and
  `editor_settings.json`, `git checkout --` them for the run, restore and
  compare checksums after): `ctest` (stopped at test 1353 of 1994; its GPU
  tests beside a running editor coincided with an NVIDIA Xid 109 context
  switch timeout that took the editor down), `scripts/level_tools_verify.py`,
  `scripts/level_shape_render.py` over every shape with `--uv-check` and with
  `--shader-debug 4` (both with `--sun 3 --ambient 0.5 --fit --lights-off`;
  sheets as in D2), and `mcp_server_tests`. The known windowed input failures
  (`doc/plans/open_items.md`) are expected. D2B starts after
  `doc/plans/texture_graph_bake_mipmaps.md` is done, since D3 needs mipmapped
  graph materials.
- D3 The user's windowed test with tiling materials that carry normal
  maps (brick, stone, wood, metal from the Material Maker import) on
  pieces of every kit; then this plan's line leaves
  `doc/plans/open_items.md` "Work order".

## Decisions

Ruled 2026-12-11: the recommended answers (U5), Q7 by U6 and Q9 by U9.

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
- Q7 Box texture frame and long boxes (L2). Recommended: a box maps by T4
  from its own frame, so a leaning or turned box carries its texture, and
  a box is a long member (`along_*`) where its call site names it one (a
  rail, a leg, a plank, a brace, a rod), read by the coder that moves the
  site. The other choice is a rule from the box's proportions (the map
  along the longest side where it is four times the next), which needs no
  reading and flips a part's map when a parameter crosses the ratio.
- Q8 Flat bands (N3). Recommended: a band of a lathe or loft whose two
  rings lie in one plane maps by T4 as a cap does (the faces of a washer,
  a gear web, a window casing), since the map around stretches it by the
  ratio of its radii. The other choice keeps T6 on them and lets K4
  report the stretch.
- Q9 (ruled, U9) The arch's V-grooves: the cut intrados (extrados) and the cut
  front (back) meet within the 45 degree crease angle, shade smooth and
  carry different maps, so K5 fails there (24 edges) whatever the
  coordinates. Recommended: name the groove arrises as hard edges, which
  renders the grooves crisp instead of soft; that needs every sharp edge
  around their vertices named, since `Kit_mesh_builder::write()` averages
  a hard edge's vertex by sectors without an angle limit (naming only
  some smeared dark wedges over the stones). The other choice keeps the
  soft grooves and leaves `architecture.arch` unenforced for K5.
