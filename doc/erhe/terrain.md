# erhe_terrain

Stability: experimental

## Purpose

`erhe::terrain` is a height map terrain as data and arithmetic: the sample
grid and its regions, region fills, brush dabs and the stroke record, height
and normal queries, the surface map with its brush and rule, the walkability
layer with its brush and the navigation triangles, the color layer with its
brush, the chunk mesh builder, resampling, the area preserving texture map solver, the isotropic
texture map with its curvature pass, the texture displacements and the byte
forms of a region. It
is layer one of `doc/plans/terrain_design.md` D1; the editor puts a terrain
into a scene. Every function runs on whichever thread owns the
`Terrain_data`; the library holds no global state besides its logger.

## Coordinates

- A sample has integer coordinates (i, j) on an unbounded grid; its local
  position is (i * spacing, height, j * spacing) in a right-handed, Y-up
  frame. Functions that take a local position take (x, z) as a `glm::vec2`.
- The region of a sample is (floor(i / region size), floor(j / region
  size)), with `floor_div()` for negative coordinates.
- Quad (i, j) spans samples (i, j) .. (i + 1, j + 1) and exists when all four
  are allocated, so neighbour regions join without a seam and a lone region
  of N samples per side has N - 1 quads per side.
- `Sample_rectangle` is a rectangle of grid coordinates (samples, quads,
  chunks or tiles) with `min` inclusive and `max` exclusive.
- A quad is split by its diagonal from (i, j) to (i + 1, j + 1) into the
  triangles (00, 01, 11) and (00, 11, 10), corner names being the offsets
  in (i, j). Both wind counter-clockwise seen from above, so front faces
  point up (+Y): the winding erhe treats as front (counter-clockwise seen
  from outside, `doc/erhe/geometry.md`).

## Key Types

- `Region` -- region size squared `float` heights in metres and as many
  `Surface_sample`s, `Walkability` values and `Color_sample`s, all row major with j as the row; with
  `Region_displacements::present` (fixed at construction) also as many
  texture displacements ("Texture displacements").
- `Surface_sample` -- 4 bytes: base entry, overlay entry, blend, flags
  ("Surface map").
- `Walkability` -- 1 byte: `automatic` (0), `walkable` (1), `blocked` (2)
  ("Walkability layer").
- `Color_sample` -- 4 bytes: `tint` (red, green, blue, unorm8) and
  `wetness` (unorm8); neutral is white and 0 ("Color layer").
- `Terrain_data` -- sample spacing (0.25 to 16 m, default 1) and region size
  (64, 128, 256, 512 or 1024, default 256), both fixed at construction, and
  a `Region_map` (a `std::map` ordered by j, then i).
- `Region_fill` -- `Fill_kind::flat` at `height`, or `Fill_kind::noise`:
  `height` plus octaves of `simplex_noise()` (`glm::simplex` on scalars:
  fast in an unoptimized build, and the same bits whether or not the
  compiler fuses multiplications into additions) over the local position
  (`Noise_parameters`: amplitude and feature size of the first octave in
  metres, octave count, seed; each octave halves both). The seed picks a
  per octave offset of the noise input. The noise is a function of the
  local position, so regions filled with the same parameters join
  continuously.
- `Brush_dab` -- operation (`Brush_operation::raise`, `lower`, `smooth`,
  `flatten`, `smudge`), centre, radius, strength (smudge: the pickup rate),
  falloff, time step, the reference height (flatten's target), the
  `Brush_shape` (`sphere`, the default, or `circle`), the centre's local
  height (`center_height`, read by the sphere) and smudge's
  `Smudge_patch_anchor` (`sample_grid`, the default, or `brush_center`).
- `Smudge_patch<Value>` -- what a smudge carries from dab to dab
  (`Height_smudge_patch` of heights, `Surface_smudge_patch` of
  `Surface_weights`); `Smudge_patch_frame` -- where a dab lays it
  ("Smudge").
- `Dab_scratch` -- caller-owned buffers of `apply_dab()`.
- `Tile_record<Layer>` -- one layer's samples before and after one stroke,
  per tile of 32 x 32 samples: `Stroke_record` over the heights
  (`Height_layer`), `Surface_stroke_record` over the surface map
  (`Surface_layer`), `Walkability_stroke_record` over the walkability layer
  (`Walkability_layer`), `Color_stroke_record` over the color layer
  (`Color_layer`). A stroke edits one of the four.
- `Surface_dab` -- operation (`Surface_operation::paint`, `spray`,
  `unpaint`, `smooth`, `smudge`), centre, radius, strength, falloff and time
  step as in `Brush_dab`, the palette entry, the rule and snow height (a
  spray over an unpainted sample starts from them; smooth and smudge read an
  unpainted sample's weights from them), the entries that hold a material
  (`set_entries`) and the shape, centre height and patch anchor as in
  `Brush_dab`. `Surface_dab_scratch` holds its buffers.
- `Surface_rule` -- the palette entries of the rule (flat, steep, snow), each
  a `std::optional`; one that is not set counts as entry 0.
- `Walkability_dab` -- centre, radius, shape, centre height and the value to
  write; `Walkability_dab_scratch` holds its buffers.
- `Color_dab` -- operation (`Color_operation::tint`, `wet`, `dry`), centre,
  radius, strength, falloff and time step as in `Brush_dab`, the tint's
  target `color`, the dither `sequence` as in `Surface_dab`, shape and centre
  height; `Color_dab_scratch` holds its buffers.
- `Walkability_parameters` -- the slope limit in radians and the smoothing
  radius in metres; `Walkability_field` -- the slope and the score of each
  sample; `Navigation_triangles` -- positions, indices and one
  `Walkability_area` per triangle; `Walkability_scratch` -- the buffers of
  both functions ("Navigation triangles").
- `Chunk_mesh_buffers` -- caller-owned output and scratch of
  `build_chunk_mesh()`.
- `Chunk_shape` -- the drawn quads of a chunk: `x_end`, `z_end`,
  `corner_missing`, `split_low_z`, `split_low_x`; comparable and ordered.
- `Chunk_edge_list` -- the surface triangle edges of each level of a chunk
  shape, `make_chunk_edge_list()`.
- `Texture_map_record` -- what a terrain records of its texture
  displacements: `freshness` (`Texture_map_freshness::current` or
  `out_of_date`), the `Texture_map_method` that made them, their area error
  (`max_abs_log`, `rms_log`), their `Texture_map_anisotropy` and the planar
  map's `Texture_map_figures` ("Texture displacements").
  `Texture_displacements` -- a whole terrain's
  displacements outside it: an optional record and a map from region
  coordinate to its values.
- `Ray_hit` -- the distance in metres along the ray, the local position, the
  geometric normal of the triangle hit (its front side, +Y up) and the
  `Ray_face` hit (`front` or `back`).

## Public API

- `Terrain_data`: `add_region()` (zero heights), `insert_region()` (takes a
  `Region`, for undo and loading), `remove_region()` (returns it),
  `find_region()`, `find_sample()` (nullptr when unallocated),
  `is_allocated()`, `has_quad()`, `get_allocated_bounds()`,
  `get_region_sample_rectangle()`, `get_sample_count()`,
  `get_height_range()`, and `get_overlapping_regions(samples, out)`, which
  lists the allocated regions holding a sample of a rectangle (the regions a
  changed rectangle dirties for storage).
- `locate_quad(position)` gives the quad under a local position and the
  barycentric weights of its corners 00, 10, 01, 11 on the triangle that
  holds it; the queries below interpolate with it.
- `get_height(position)` and `get_normal(position)` interpolate over the
  quad's triangle under the position, the surface the chunk mesh draws (a
  ray cast against level 0 meets the same height). The normal interpolates
  the sample normals with the same weights. Both are empty where no quad
  exists; a position on the far edge of the allocated area belongs to the
  quad before it.
- `intersect_ray(terrain, origin, direction, max_distance)`: the nearest
  hit of a ray, in local positions, on the triangles level 0 of the chunk
  mesh draws (the quad split of "Coordinates", without skirts), from either
  side, within `max_distance` metres (infinity for no limit). The direction
  need not be unit length. It is empty without a hit, and for a non-finite
  origin, a zero or non-finite direction, or a NaN or negative maximum
  distance. Each allocated region in turn clips the ray to the (x, z) span
  of its quads (its first sample to the first sample of the next region)
  and walks the quads the ray crosses there in order, a 2D grid traversal,
  testing the two triangles of each existing quad (Moller-Trumbore in
  double precision, with a barycentric slack of 1e-9 so a ray through a
  shared edge hits); the walk of a region stops at its first quad with a
  hit. A ray running along a grid line also tests the quads on the line's
  other side, so a ray on the far edge of the allocated area hits as
  `get_height()` there answers. The cost is the allocated regions plus the
  quads the ray crosses inside them, never the gaps between sparse regions;
  the query allocates nothing. A hit's height equals `get_height()` at its
  (x, z) up to rounding, also on a quad's diagonal.
- `get_sample_normal()` / `make_sample_normal()`: central differences of
  the heights, read across region borders, one sided where a neighbour is
  not allocated.
- `hash_heights()`: XXH3-128 (`erhe::hash::Xxh3_128_hasher`) over every
  region in `Region_map` order, each as its coordinate (two 64-bit little
  endian integers) followed by its heights as little endian IEEE-754
  floats.
- `hash_surface()`: XXH3-128 over every region in `Region_map` order, each as
  its coordinate (two 64-bit little endian integers) followed by its surface
  samples as 4 bytes each (base, overlay, blend, flags).
- `gather_heights()`, `read_heights()`, `write_heights()`: copy a
  rectangle of samples between the regions and a row major buffer;
  `gather_surface()`, `read_surface()` and `write_surface()` do the same for
  the surface map (unallocated samples gather as zero), and
  `gather_walkability()`, `read_walkability()` and `write_walkability()` for
  the walkability layer (unallocated samples gather as `automatic`), and
  `gather_color()`, `read_color()` and `write_color()` for the color layer
  (unallocated samples gather as neutral). `find_surface_sample()`,
  `find_walkability_sample()` and `find_color_sample()` are nullptr where no
  region is allocated.
- `hash_walkability()`: XXH3-128 over every region in `Region_map` order, each
  as its coordinate (two 64-bit little endian integers) followed by its
  walkability values as 1 byte each.
- `hash_color()`: XXH3-128 over every region in `Region_map` order, each as
  its coordinate (two 64-bit little endian integers) followed by its color
  samples as 4 bytes each (red, green, blue, wetness).
- `fill_region(terrain, region, fill)` writes every sample of an allocated
  region; `sample_noise()` is the noise of one local position. The fill
  height is finite and the noise parameters pass
  `is_valid_noise_parameters()` (octave count 1 .. 16, amplitude within
  +-1e5 m, feature size 0.01 m to 1e6 m), checked with `ERHE_VERIFY`;
  callers taking outside input test them first.

### Brush dabs

- `get_dab_sample_rectangle(terrain, centre, radius)` is the rectangle of
  allocated samples a dab can reach, clamped to the allocated bounds in float
  before the conversion to integers; `is_valid_dab_shape()` checks the fields
  every dab has. The height and surface dabs share both and
  `get_shape_weight()`.
- `get_brush_weight(distance, radius, falloff)` is 1 inside radius * (1 -
  falloff), 0 at and beyond the radius, and falls by smoothstep between;
  falloff 0 is a hard edge that includes the radius.
- `get_shape_weight(shape, center, center_height, position, height, radius,
  falloff)` is the weight of a sample: `get_brush_weight()` of its 3D
  distance in local space from (center.x, `center_height`, center.y) to
  (x, height, z) for `Brush_shape::sphere`, of its horizontal distance from
  the centre for `Brush_shape::circle`. Every operation of both dabs weighs
  its samples so, each sample at its height before the dab; the candidate
  rectangle is the horizontal one of the radius for both shapes, so a
  sphere never reaches further than the circle. On flat ground with the
  centre on it the two shapes give the same weights; the sphere leaves out
  the samples of a cliff more than a radius above or below the centre,
  which the circle reaches.
- `is_valid_brush_dab(terrain, dab)` is the precondition of `apply_dab()`,
  which asserts it with `ERHE_VERIFY`; callers taking outside input (the
  terrain tool, MCP) test it first: every field finite, the shape one of
  `Brush_shape` (`is_valid_brush_shape()`) and the radius in
  [0, `get_max_dab_radius(spacing)`], 256 sample spacings
  (`max_dab_radius_samples`). The radius bound keeps the dab's samples
  within 513 x 513 (the scratch adds a border of one) and its dirty chunks
  within 9 x 9; the sample range is clamped to the allocated bounds in float
  before it is converted to integers. A dab whose `strength * time_step` is
  not positive changes nothing.
- `apply_dab(terrain, dab, scratch, record)` changes the allocated samples
  within the radius: raise and lower add or subtract `strength * weight *
  time_step` metres; smooth moves a sample toward the mean of the allocated
  samples of its 3 x 3 neighbourhood (read before the dab) by `weight *
  min(1, strength * time_step)`, a share in (0, 1]; flatten moves it toward
  `reference_height` by the same share. The caller sets the reference
  height from `get_height()` under the stroke's first dab. The dab returns
  the rectangle of samples whose value changed and allocates nothing. A
  smudge dab is not `apply_dab()`'s (`ERHE_VERIFY`); `apply_smudge_dab()`
  applies it ("Smudge").
- With a record, the dab (also a smudge dab) first hands the changed rectangle to
  `Stroke_record::capture_before()`, which copies each allocated tile it
  does not hold yet (the only allocation of a stroke, one tile the first
  time the stroke touches it). Region sizes are multiples of 32, so a tile
  lies in one region.
- `Tile_record::finish()` copies the tiles' samples after the stroke and
  drops the tiles whose bits did not change; `is_empty()` is then true for
  a stroke that changed no sample. `apply_before()` and `apply_after()`
  write one side back bit for bit and list one rectangle per tile.
- After `finish()`, `find_before()` gives a sample's value before the
  stroke when the record holds its tile (null otherwise), and
  `get_before_height(record, terrain, position)` is the height at local
  (x, z) before a height stroke: the quad's triangle and weights of
  `get_height()`, each corner sample read by `find_before()` or, outside
  the record, from the terrain. The sum is the one `get_height()` makes,
  so where the stroke changed no corner it is bit for bit the present
  height; empty outside every quad.

### Smudge

Smudge (heights) and material smudge (the surface map) carry a patch of
samples from dab to dab, so a drag moves the terrain's shape with the brush.

- The patch is caller-owned state of the stroke: `Smudge_patch<Value>` holds
  2 * `reach` + 1 cells per side, row major, a value and a valid flag per
  cell; `reach` 0 is the empty patch. `clear()` empties it and keeps the
  capacity, so a stroke allocates only until the capacity of its largest
  radius is reached.
- `get_smudge_patch_frame(terrain, centre, radius, anchor)` lays the patch
  at a dab: reach ceil(radius / spacing), and cell (di, dj) stands for the
  local position (base + fraction + (di, dj)) * spacing. With
  `Smudge_patch_anchor::sample_grid` the base is the sample nearest the
  centre and the fraction 0: the patch moves in whole samples and nothing
  is resampled. With `brush_center` the base is the sample below the
  centre and the fraction the centre's offset from it in [0, 1): the patch
  follows motion below a sample, read and written by bilinear
  interpolation, so a still brush off the sample grid blurs the terrain
  slightly at every dab. A centre far beyond the allocated samples gives a
  frame clamped in float that reads none of them.
- A bilinear read skips a tap of weight 0 (`get_pickup_taps()`,
  `get_push_taps()`: one tap at fraction 0, two otherwise) and starts its
  sum from the first term, so at fraction 0 both anchors read and write the
  same bits.
- `apply_smudge_dab(terrain, dab, patch, scratch, record)` and
  `apply_surface_smudge_dab()` run in two passes. A patch that is empty or
  of another reach (the first dab of a stroke, a radius change) is picked
  up: each cell takes the terrain under it, valid where every sample its
  bilinear read needs is allocated; that dab changes nothing.
- Otherwise the pickup comes first: each cell whose read finds its samples
  allocated takes the value if it is invalid (and becomes valid), or moves
  toward it by `get_smudge_pickup_share(strength, time_step)` = 1 -
  exp(-strength * time_step) (`expm1`; frame rate independent); a cell over
  an unallocated sample keeps its state. The pickup reads the terrain as the
  earlier dabs left it.
- Then the push: each allocated sample of the dab with a positive weight
  (the dab's shape, "Brush dabs") whose cells of its bilinear read are all
  valid moves toward the patch value at its position by `weight *
  min(1, smudge_push_rate * time_step)` (`smudge_push_rate` 10 per second,
  one rate for the heights and the surface map).
- A brush that does not move with `sample_grid` (or with `brush_center` on a
  sample) changes nothing, bit for bit: the picked up cells equal the
  terrain, and a move toward an equal value is no move.
- Material smudge's value of a sample is its eight weights as smooth reads
  them (`get_surface_weights()` with the dab's rule, snow height and
  `set_entries`, at the sample's normal and height; an entry without a
  material counts as the rule's weights and is never spread), interpolated
  per weight. Weights that do not move leave the sample bit for bit; moved
  weights are written by `encode_surface_weights()` with the dither of
  spray.
- A dab whose `smudge_push_rate * time_step` is not positive changes
  nothing. The dabs capture their tiles into the record as the other dabs
  do and allocate nothing beyond the patch's first growth.

### Chunk meshes

- Chunk (cx, cz) covers quads 64 * cx .. 64 * cx + 63 and holds samples 64
  * cx .. 64 * cx + 64. Since region sizes are multiples of 64, a chunk
  exists (`chunk_has_quads()`) exactly when the region of its first sample
  is allocated; `get_region_chunk_rectangle()` lists a region's chunks.
- `get_dirty_chunk_rectangle(changed)` returns the chunks that hold a
  changed sample or one of its neighbours (whose normals change): chunks
  floor((min - 2) / 64) .. floor(max / 64) on each axis, `max` exclusive.
- `build_chunk_mesh(terrain, chunk, settings, out)` clears `out` and fills
  it; it returns false, with empty buffers, for a chunk without a quad. It
  reuses the buffers' capacity and allocates nothing once they have grown.
  - The drawn quads: by the chunk existence rule, an existing chunk always
    has its 63 x 63 first quads; column 63 exists when sample column 64 is
    allocated (`x_end` 64, else 63), row 63 when sample row 64 is (`z_end`),
    and the corner quad (63, 63) when both do and sample (64, 64) is
    allocated too.
  - Vertices: 65 x 65 grid vertices (index b * 65 + a), then four skirt
    edges of 65 vertices (index 4225 + edge * 65 + t; edge 0 under b = 0,
    1 under a = `x_end`, 2 under b = `z_end`, 3 under a = 0), then one
    skirt vertex (index 4485) under sample (63, 63). Positions are relative
    to `origin`, the local position of the chunk's first sample. A sample
    that is not allocated is referenced by no index; its vertex gets the
    chunk's lowest height and an up normal. `surface_min_height` and
    `surface_max_height` are the extremes over the vertices the surface
    triangles use, for the mesh's bounds.
  - Normals are `make_sample_normal()` of the sample, so they match across
    chunk and region borders.
  - Color, `get_terrain_color()`: grass green to rock grey by slope between
    25 and 45 degrees, blended to snow white over the 10 m below
    `Chunk_build_settings::snow_height`; the two mix factors are
    `get_ramp_factors()`, which the rule shares ("Surface map"). The ramp
    colors are linear values.
  - Tint: every vertex color's RGB is multiplied by its sample's tint
    ("Color layer"), each byte over 255 as a linear factor, with and without
    surface weights; a placeholder vertex reads the neutral sample, and a
    white tint multiplies by exactly 1, so an untinted chunk is the same bit
    for bit. Without surface weights the alpha is 1.
  - Surface weights: with `Chunk_build_settings::surface_weights` at
    `Chunk_surface_weights::emit`, each vertex gets
    `quantize_surface_weights()` of `get_surface_weights()` of its sample
    (with the vertex normal and height, `surface_rule` and `set_entries`), entries 0 .. 3 in
    `surface_weights_low` and 4 .. 7 in `surface_weights_high`, and the
    vertex color is white times the tint, its alpha the sample's wetness / 255
    (0 for a dry sample), which a layered material with the vertex alpha
    wetness reads (`doc/erhe/primitive.md` "Layer materials"). Placeholder vertices get the rule's weights at
    their placeholder normal and height. With `none` (the default) both
    buffers stay empty and the other buffers are those the builder writes
    without weights.
  - Walkability: with `Chunk_build_settings::walkability` at
    `Chunk_walkability::emit`, each grid vertex gets
    `get_walkability_overlay()` of its sample's walkability value and score
    (`compute_walkability_field()` over the chunk's samples with
    `walkability_parameters`, "Navigation triangles"): unorm8 x 4 of
    walkable (score above 0), steep, blocked and painted, one of the first
    three 255; a placeholder vertex gets zero and a skirt vertex its grid
    vertex's. The parameters must pass `is_valid_walkability_parameters()`.
    With `none` (the default) the buffer stays empty. A height change
    changes the class of the samples within `get_walkability_reach()` plus
    one of it, so a caller widens the changed rectangle by the reach before
    `get_dirty_chunk_rectangle()`.
  - Texcoords: the terrain UV of the sample, its local (x, z) in region
    sizes: the sample coordinate divided by the region size, so (0, 0) at
    sample (0, 0), region (i, j) spanning i .. i + 1 along local x (u) and
    j .. j + 1 along local z (v), continuous over region borders (a sample on
    a border has one coordinate in both chunks). Times the region size in
    metres it is the local (x, z), which a material's `terrain_uv` texgen mode
    samples at (`doc/erhe/primitive.md` "Texgen modes"). With texture
    displacements the sample's displacement is added, read from wherever the
    sample is stored. A terrain without displacements writes the terrain UV
    alone, bit for bit.
    Placeholder vertices get the UV of their sample too, with zero
    displacement where no region is allocated.
  - Levels: level k (k = 0 .. 4) has stride s = 2^k. Its cells span
    multiples of s along each axis, the last cell of a row or column
    clamped to `x_end` / `z_end` (cells 48 .. 63 at stride 16), so every
    cell is whole, neighbour cells share whole edges and no level has a
    T-junction. Each cell is two triangles split by its diagonal from its
    first corner. When the corner quad is missing, the corner cell (s >= 2)
    is the cell less the notch, a fan of four triangles from its first
    corner over (64, b0), (64, 63), (63, 63), (63, 64), (a0, 64); at level
    0 the missing quad is left out. Every level covers exactly the quads
    that exist, so all five levels exist and are non-empty while the chunk
    exists.
  - Shape: after a build that returns true, `Chunk_mesh_buffers::shape`
    is the `Chunk_shape` of the built chunk, the drawn quads and borders
    above; after one that returns false it holds no meaning. The surface triangles of
    every level depend on the shape alone, so chunks of equal shape have
    equal surface index lists. `is_valid_chunk_shape()` accepts the shapes
    a build reports: `x_end` and `z_end` each 63 or 64, `corner_missing`
    only with both at 64, `split_low_z` only with `x_end` 64 and
    `split_low_x` only with `z_end` 64 (13 shapes).
  - Edge lists: `make_chunk_edge_list(shape, out)` clears `out` and fills
    it with the unique edges of each level's surface triangles, level k at
    `out.levels[k]` (`first`, `count`) in the one list `out.edges`. It runs
    the builder's level triangulation for the shape, without heights, so
    its edges are those of the triangles `build_chunk_mesh()` writes; it
    allocates and is meant to run once per shape. A `Chunk_edge` is four
    32-bit vertex indices (16 bytes, one `uvec4` in a std430 block): `a`,
    `b`, `third_a` and `third_b`. Triangle A, one of the edge's
    triangles, winds a -> b -> `third_a`, so its up facing
    normal is cross(b - a, `third_a` - a); triangle B winds b -> a ->
    `third_b`, its normal cross(a - b, `third_b` - b). An edge of one
    triangle has `third_b` = `chunk_edge_no_vertex` (0xffffffff). No
    skirt vertex appears. Level 0 of the full shape has 64 * 65 * 2 + 64 * 64 edges.
  - `Chunk_level::indices` holds `surface_index_count` surface indices
    (the cut for edge lines, wireframes and collision), then
    `skirt_index_count` skirt indices; every skirt triangle uses a skirt
    vertex and no surface triangle does.
  - Errors: level 0 has error 0. The error of level k > 0 is the largest
    vertical distance between its triangles and the level 0 surface. The
    difference of the two piecewise linear surfaces is linear between the
    vertices of their overlay, so it is measured at the samples inside each
    triangle and where the triangle's edges cross the level 0 grid lines
    and quad diagonals: a true bound also for the clamped cells, whose
    diagonals do not follow the quad diagonals. The error is then raised to
    at least the larger of the previous level's error plus 0.001 * sample
    spacing and the next float above it, so levels 1 .. 4 satisfy
    `validate_stored_lod_chain()` (`doc/erhe/meshoptimizer_integration.md`
    "Stored chains": the stored levels are those after level 0).
  - Shared borders: two neighbour chunks draw their shared border with the
    same vertices at the same level, so a crack between them opens only
    between different levels, where the skirts cover it. Where one of them
    draws the border to sample 64 and the other only to 63 (an L of three
    regions), the shorter one ends at 63: when the longer one is the chunk
    on the low side, its corner cell is the notch fan above; when it is the
    chunk on the high side (its b = 0 border beside a chunk without column
    63, `split_low_z`, or its a = 0 border beside one without row 63,
    `split_low_x`), its last border cell at s >= 2 is a fan of three
    triangles from the cell's inner corner that puts a vertex at 63 on the
    border.
  - Skirts: the skirt vertices lie `skirt_depth` (twice level 4's error
    plus one sample spacing) below their grid vertices, with their normals,
    colors, texcoords and surface weights. Skirts cover every outer side of the drawn quads: each drawn
    cell on the borders b = 0, a = `x_end`, b = `z_end` and a = 0 adds, per
    border segment, two triangles down to the skirt, facing away from the
    chunk, and the notch of a missing corner quad adds its two sides. On a
    border shared with a neighbour chunk the skirt covers the crack between
    two levels: both chunks hold the border's samples and draw a level's
    border with the same vertices ("Shared borders"), so each chunk's level
    errors bound the border polyline of either chunk at that level, the two
    polylines differ by at most twice the chunk's level 4 error, and the
    skirt of the chunk whose border is the higher one reaches below the
    other. On the
    edge of the allocated area, where no neighbour exists, it closes the
    terrain's side down to the skirt depth.

## Surface map

- A `Surface_sample` is the model of Terrain3D's control map: `base` and
  `overlay` palette entries (0 .. 7, `surface_entry_count`), a `blend` of
  0 .. 255 from base to overlay, and `flags` with bit 0
  `surface_flag_painted`. An unpainted sample is all zero, and the rule
  covers it.
- A surface map holds canonical samples only (`is_canonical_surface_sample()`):
  unpainted all zero; painted with entries below 8, a blend below 255, and
  the overlay equal to the base exactly when the blend is 0, so one look has
  one bit pattern. The dabs write only such samples; the writers
  `Region::set_surface_sample()`, `Terrain_data::set_surface_sample()`
  (false where no region is allocated) and `write_surface()` refuse any
  other with `ERHE_VERIFY`, and no mutable view of the map is public.
- The surface map is allocated with the region, zero filled: 4 bytes per
  sample, as much as the heights (64 KB for a region of 128, 256 KB for
  256, 4 MB for 1024). `Region::is_surface_unpainted()` scans for a non-zero
  sample, so a store can skip an all-unpainted map.
- `apply_surface_dab(terrain, dab, scratch, record)` changes the allocated
  samples within the radius, with the weight of the height dabs, and returns
  the rectangle of samples whose value changed; with a
  `Surface_stroke_record` it captures the tiles first, as `apply_dab()`
  does. `is_valid_surface_dab()` is its precondition (`ERHE_VERIFY`): the
  dab shape valid, the entry and the rule's set entries below 8, the snow
  height and the centre height finite, the shape and the patch anchor values
  of their enums. A material smudge dab is `apply_surface_smudge_dab()`'s
  ("Smudge"). The heights
  are gathered with a border of two samples, so the normals of the 3 x 3
  neighbourhood of every sample are those of the terrain.
  - `paint`: a sample whose weight is above one half becomes painted with
    the entry as base and overlay, blend 0.
  - `unpaint`: a sample whose weight is above one half becomes zero.
  - `smooth` treats a sample's material assignment as its eight
    weights, `get_surface_weights()` with the dab's rule, snow height and
    `set_entries` at the sample's normal and height (a painted share of an
    entry that holds no material counts as the rule's weights, so such an
    entry is never spread). A sample with a positive weight moves its
    weights by the share `weight * min(1, strength * time_step)` toward the
    mean of the allocated samples of its 3 x 3 neighbourhood, read before
    the dab (each sample's own weights plus the mean of the neighbours'
    differences from them, so equal neighbours give exactly no move). Weights that do not move leave the sample bit
    for bit, also an unpainted one; moved weights are written by
    `encode_surface_weights()` with the dither of spray, and a sample
    becomes painted exactly when its weights moved and the encoding differs
    from it. A dab whose `strength * time_step` is not positive changes nothing.
  - `spray`: a sample with a positive weight takes `spray_surface_sample()`
    of `get_spray_units()` = floor(min(strength * weight * time_step * 255,
    510) + dither) blend units (strength in full blends per second). The
    dither, `get_spray_dither(sample, dab.sequence)`, is in [0, 1) from an
    integer hash of the sample coordinate and the dab's `sequence` (the
    stroke numbers its dabs), so the mean rate is exact also below one unit
    per dab, the falloff edge progresses, integral units are exact, and the
    same stroke gives the same result. A dab whose `strength * time_step` is
    not positive changes nothing. Paint and unpaint ignore strength and time
    step.
- `spray_surface_sample(sample, entry, units, start)`:
  - An unpainted sample first becomes `start`, which the dab takes from
    `get_spray_start_sample()` of the rule's weights at the sample: the
    largest weight's entry as base, the second largest as overlay (ties to
    the lower entry), blend round(255 * w2 / (w1 + w2)), and the overlay
    equal to the base when that blend is 0. Each entry's weight differs from
    the rule's by at most the third rule entry's share plus half a unit, so
    where the rule mixes two entries one sprayed unit moves no weight by
    more than one and a half units.
  - Spraying the base lowers the blend by the units, to at least 0.
  - Spraying the overlay raises the blend; a blend that reaches 255 makes
    the overlay the base, with blend 0.
  - Spraying a third entry fades the lesser of base and overlay out first:
    when the overlay's share is the larger (blend above 127), base and
    overlay swap and the blend becomes 255 - blend, the same look; the blend
    then falls by the units, and the units left when it reaches 0 make the
    sprayed entry the overlay at that blend. The look changes continuously,
    with no reset of the blend.
- `encode_surface_weights(weights, previous, dither)` writes eight weights as
  one painted sample:
  - The two largest entries are kept, ties to the lower entry. The weight of
    every other entry is lost, and it comes out of the second: the pair is
    (w1, w2 - rest), as a sprayed third entry fades the lesser share out
    first, so an entry that grows from third place takes over the second in
    later dabs instead of being dropped at every dab. Where three entries
    meet, the third is lost and the second weakened (4/9, 3/9, 2/9 gives the
    first and second at 4 : 1); where w2 - rest is not positive (equal
    thirds), the first entry alone is written.
  - The base is the larger of the two, unless `previous` is painted with the
    other one as base: then the roles are kept, so a sample whose two
    weights cross or tie does not flip between equivalent encodings.
  - The blend is floor(255 * overlay / (base + overlay) + dither), a number
    within 1e-3 of a whole number taken as that number (the dither cannot
    add a unit to an unmoved blend); a blend of 0 writes the base alone, one
    of 255 the overlay alone. The result is canonical; the same input gives
    the same sample.
- The rule: `get_ramp_factors(normal, height, snow_height)` gives the slope
  factor (smoothstep from 25 to 45 degrees) and the snow factor (smoothstep
  over the 10 m below the snow height); `get_rule_weights(rule, ramp)` gives
  `(1 - slope) * (1 - snow)` to the flat entry, `slope * (1 - snow)` to the
  steep entry and `snow` to the snow entry, summed where two of them are
  one entry: the color ramp's mix with entries in place of colors.
- `get_surface_weights(sample, rule, normal, height, snow_height,
  set_entries)`: a painted sample gives `1 - blend / 255` to its base and
  `blend / 255` to its overlay, an unpainted one the rule's weights; they sum
  to 1. `set_entries` (`Surface_entry_mask`, bit e for palette entry e;
  `all_surface_entries` for all) names the entries that hold a material: the
  share of a base or overlay outside it takes the rule's weights, so a
  sample painted with an entry the palette lost draws by the rule.
  `quantize_surface_weights()` scales them to 8 bytes that sum to exactly
  255 by the largest remainder (ties to the lower entry); a painted sample
  quantizes to exactly (255 - blend, blend).
- `get_surface_weights_at(terrain, rule, snow_height, set_entries, position)`
  interpolates the corner samples' weights with `locate_quad()`, as
  `get_height()` interpolates the heights, so it is the mix the chunk mesh
  draws before quantization; empty where no quad exists.
- `get_surface_dirty_chunk_rectangle(changed)` returns the chunks that hold
  a changed surface sample: chunks floor((min - 1) / 64) .. floor((max - 1)
  / 64) on each axis, `max` exclusive. Weights read no neighbour sample, so
  the rectangle is narrower than the height rule's.

## Walkability layer

The painted part of a terrain's walkability for the navigation mesh
(`doc/plans/navigation_walkable_paint.md` A5); the slope decides the rest
("Navigation triangles").

- A `Walkability` value per sample: `automatic` (the slope decides),
  `walkable` or `blocked`. The layer is allocated with the region, all
  `automatic`, 1 byte per sample (64 KB for a region of 256);
  `Region::is_walkability_automatic()` scans for a painted sample, so a store
  skips a region without one. The writers `Region::set_walkability_sample()`,
  `Terrain_data::set_walkability_sample()` (false where no region is
  allocated) and `write_walkability()` refuse a value outside the enum with
  `ERHE_VERIFY` (`is_valid_walkability()`).
- The layer is part of the `Region`, so it follows the region through
  `remove_region()` and `insert_region()`, and a resample carries it
  ("Resampling").
- `apply_walkability_dab(terrain, dab, scratch, record)` writes the dab's
  value to every allocated sample the shape covers: `get_shape_weight()` with
  falloff 0 positive, so the samples within the radius, the radius included,
  by the 3D distance for `Brush_shape::sphere` and the horizontal one for
  `circle` ("Brush dabs"). It has no strength and no falloff. It returns the
  rectangle of samples whose value changed and, with a
  `Walkability_stroke_record`, captures their tiles first, as `apply_dab()`
  does. `is_valid_walkability_dab()` is its precondition (`ERHE_VERIFY`):
  centre, radius and centre height finite, the radius in [0,
  `get_max_dab_radius()`], the shape and the value of their enums.

## Color layer

A painted tint and wetness per sample, the data of
`doc/plans/terrain_materials.md` F1 and F2 (D1, D2).

- A `Color_sample` per sample: `tint`, three unorm8 factors of the base
  color, and `wetness`, unorm8. The neutral sample is white and dry, the
  look of an unpainted terrain; every bit pattern is a valid sample. The
  layer is allocated with the region, all neutral, 4 bytes per sample (256 KB
  for a region of 256); `Region::is_color_neutral()` scans for another
  sample, so a store skips a region without one. The writers
  `Region::set_color_sample()`, `Terrain_data::set_color_sample()` (false
  where no region is allocated) and `write_color()` take any sample.
- The layer is part of the `Region`, so it follows the region through
  `remove_region()` and `insert_region()`, and a resample carries it
  ("Resampling"). A sample reads no neighbour, so a changed rectangle dirties
  the chunks of `get_surface_dirty_chunk_rectangle()`.
- `apply_color_dab(terrain, dab, scratch, record)` changes the allocated
  samples with a positive `get_shape_weight()` (shape, falloff, centre
  height: "Brush dabs") and returns the rectangle of samples whose value
  changed; with a `Color_stroke_record` it captures their tiles first, as
  `apply_dab()` does. A sample of weight w takes `strength * w * time_step *
  255` units, strength in full ranges per second as spray's, dithered by
  `get_spray_dither(sample, dab.sequence)`, so a weak dab keeps its mean rate
  and the same stroke gives the same result. A dab whose `strength *
  time_step` is not positive changes nothing. `is_valid_color_dab()` is its
  precondition (`ERHE_VERIFY`): the dab shape valid (`is_valid_dab_shape()`),
  the centre height finite, the operation and the shape values of their
  enums.
  - `tint`: `move_tint(tint, dab.color, units, dither)`. The channel
    farthest from the target steps floor(units + dither) toward it; each other
    channel steps to the nearest whole point of the line from the tint to the
    target at that step (round half up of span * step / distance), so the
    color stays within half a unit of the line it started on and never
    passes the target. Units at least the farthest distance give the target
    exactly; a weak dab steps no channel until its dither carries a unit.
    Painting white takes a tint off. The wetness is left as it is.
  - `wet` and `dry`: the wetness rises or falls by `get_spray_units()` of
    the units, saturating at 255 and 0. The tint is left as it is.

## Navigation triangles

The terrain's input to the navigation mesh
(`doc/plans/navigation_walkable_paint.md` A4): the level 0 surface split
along the zero line of a per sample score, so the automatic border (the slope
limit) and a painted border are straight segments across the quads.

- `compute_walkability_field(terrain, parameters, scratch, out)` fills a
  `Walkability_field` over `get_allocated_bounds()` (empty without regions):
  - Smoothing: with a smoothing radius r of at least one sample spacing s,
    the heights are convolved with a plan Gaussian of standard deviation r,
    truncated at ceil(3 r / s) samples and normalized over the allocated
    samples, so an unallocated sample takes no part (separable: a pass along
    x of the weighted heights and the weights, then one along z, then the
    division). A radius under one spacing leaves the heights as they are.
  - Slope: the length of the gradient of the smoothed heights by central
    differences, one sided where a neighbour is not allocated (as
    `make_sample_normal()`).
  - Score g, `get_walkability_score()`: +1 for a sample painted `walkable`,
    -1 for `blocked`, else clamp((tan(limit) - slope) / tan(limit), -1, 1).
  - `is_valid_walkability_parameters()` is the precondition (`ERHE_VERIFY`):
    the limit in (0, pi / 2), the radius finite in [0,
    `max_walkability_smoothing_samples` (64) spacings].
  - `get_walkability_reach()`: how many samples beyond a sample its smoothed
    height reads, 0 under one spacing, else ceil(3 r / s).
  - The overload with a sample rectangle fills the field over the rectangle
    grown by the reach and one sample, within the allocated bounds; within
    the rectangle its slopes and scores are those of the field over the
    allocated bounds bit for bit (the same terms in the same order), so a
    chunk build reads its samples' class without the whole terrain
    (`Terrain_walkability.field_over_a_rectangle_is_that_of_the_whole_terrain`).
- `make_navigation_triangles(terrain, parameters, scratch, out)` clears `out`
  and writes, in the terrain's local frame, the two triangles (00, 01, 11)
  and (00, 11, 10) of every drawn quad in row order (the split of
  "Coordinates", the triangles level 0 of the chunk mesh draws, without
  skirts), with the same winding, front faces up:
  - A triangle with corners of g > 0 and of g < 0 is split along g = 0, g
    linear along its edges: each side is the triangle clipped to it (a
    corner with g = 0 belongs to both), a triangle or a convex quadrilateral,
    written as a fan from its first vertex. A triangle without such a pair is
    written whole, on the g > 0 side when a corner has g > 0, else on the g <
    0 side (every corner 0 included).
  - The area of a piece is a function of the corner states of its triangle:
    on the g > 0 side `forced_walkable` when a corner is painted `walkable`,
    else `walkable`; on the g < 0 side `blocked` when a corner is painted
    `blocked`, else `steep`. A painted corner's score is +1 or -1, so it lies
    on its own side: this is "a corner on that side" of the plan. Ground
    painted `blocked` beside steep ground has no zero line between them, so
    `blocked` reaches over the whole triangle beside a painted sample.
  - The output is welded: one vertex per grid point and one per crossing of a
    grid edge (x, z or diagonal), so the two triangles beside an edge and the
    two pieces of a split triangle share their vertices, and every directed
    edge occurs once. The crossing on an edge is its first endpoint (lower j,
    then lower i) plus t = g0 / (g0 - g1) of the edge. The vertices are kept
    in rolling rows of the bounds' width; the output and the field are
    caller-owned and keep their capacity.
  - `Walkability_area` has the values of the editor's navigation input:
    `blocked` 0, `steep` 1, `forced_walkable` 2, `walkable` 3.
  - One thread and a fixed order: the same input gives the same output bit
    for bit.

### Border accuracy

A ring of slope 2 tan(30 degrees) from 8 m to 22 m around an off-grid centre
on one region of 64 samples at 1 m, the limit 30 degrees: the slope is the
limit at the ring's two border circles, g is -1 on the ring and +1 off it.
Distance of the zero line's vertices from the nearer circle, in sample
spacings (`Terrain_walkability.ring_border_lies_on_the_analytic_circles`):

| Smoothing radius | Largest | Largest on x and z edges | Root mean square |
|---|---|---|---|
| 0 | 0.146 | 0.050 | 0.036 |
| 1 m | 0.111 | 0.087 | 0.048 |
| 1.5 m | 0.151 | 0.143 | 0.086 |
| 2 m | 0.236 | 0.213 | 0.140 |

- Without smoothing, central differences across a straight kink give a
  slope linear in the distance from it over a band of s |n_x| and s |n_z|
  on either side, n the kink's normal, and the limit at the kink itself. An x
  or z edge across the kink lies within that band, so its crossing is exact
  up to the kink's curvature; a quad diagonal spans as much of the distance
  as the whole band and reaches the constant slope beyond it, so a crossing
  on a diagonal where the gradient runs along it is off by up to 0.15 s.
- Smoothing widens the band, and the zero line moves toward the inside of a
  curved kink by a share of r^2 / R (R the circle's radius): the larger
  figures above sit on the inner circle of 8 m.


`make_resampled_terrain(terrain, direction)` (`terrain_resample.hpp`) makes a
new `Terrain_data` at twice (`Resample_direction::upsample`) or half
(`downsample`) the sample resolution along both axes. The regions keep their
coordinates and their extent in the local frame: the sample spacing halves
or doubles and the region size doubles or halves, so new region R holds the
samples of old region R. `get_resample_problem()` names a new spacing or
region size outside the limits of "Key Types" (`Resample_problem::
sample_spacing`, `region_size`), which `make_resampled_terrain()` asserts
with `ERHE_VERIFY`; `get_resampled_sample_spacing()`, `get_resampled_region_size()`
and `get_resampled_sample_count()` give the new values, so a caller checks
its own sample limit.

- Upsample: new sample (2i, 2j) is old sample (i, j). New samples (2i + 1,
  2j), (2i, 2j + 1) and (2i + 1, 2j + 1) are the means of old (i, j) and its
  partner (i + 1, j), (i, j + 1) or (i + 1, j + 1); where the partner is not
  allocated (the edge of the allocated area, the missing corner where three
  of four regions exist) the new sample is old (i, j) itself. Old (i, j) is
  always allocated, since it lies in the new sample's region. The quad split
  of "Coordinates" runs along the diagonal (i, j) .. (i + 1, j + 1), so the
  four new quads of an old quad lie in its two triangles and the drawn
  surface stays where old quads exist; the new region reaches half an old
  spacing past the old one's last sample, so beside an unallocated region
  the terrain gains a strip whose samples are copies of the old edge.
- The mean is `(a + b) * 0.5f`: the sum rounds once and the halving is exact
  (no height is subnormal), so a new sample is the correctly rounded value
  of the old surface at its position, and the same in either order. The new
  `get_height()` interpolates other weights over these rounded samples than
  the old one: the two agree to a few units of rounding of the quad's
  largest height (the test allows 8 epsilon and measures about 2).
- Downsample: new sample (i, j) is old sample (2i, 2j), so a downsample
  after an upsample is the original bit for bit, heights and surface map.
- The surface map follows the heights: upsample gives new samples (2i + a,
  2j + b), a and b in {0, 1}, the surface sample of old (i, j); downsample
  keeps that of old (2i, 2j). The walkability and color layers follow the
  same rule: each new sample takes the nearest old sample, the tie between
  two old samples going to old (i, j).
  Region sizes are even (64 to 1024), so every new region has exactly the
  samples of its old one; a painted border moves by a quarter of an old
  spacing toward +x and +z in an upsample.
- Texture displacements follow the heights in region units, which a
  resample keeps (the region keeps its extent): upsample gives new sample
  (2i, 2j) old (i, j)'s displacement and the three others the mean of each
  component with the height rule's partner, `(a + b) * 0.5f`, or old (i, j)'s
  without one; downsample keeps old (2i, 2j)'s. The even samples are
  copies, so a downsample after an upsample gives the displacements back
  bit for bit whatever the rounding of the means. The new data's record is
  the old one with `out_of_date` freshness: the heights the map was solved
  for are gone.
- The new data is built once, region by region; it holds 13 bytes per new
  sample (heights, surface, walkability and color layers; 208 MiB at 4096 x
  4096 samples), 8 more with texture displacements, beside the source.

## Area transport

The map of `doc/plans/terrain_area_preserving_uv.md` "The method": from the
rectangle onto itself, it gives each cell texture area in proportion to its
surface area, as the gradient of a convex u (optimal transport), solved
coarse to fine.

- `make_terrain_density(terrain, out)` (`terrain_density.hpp`): over the
  bounding rectangle of the regions (`get_allocated_bounds()`), whose samples
  are the grid points, a quad drawn by the chunk mesh gets the area of its
  two triangles (the split of "Coordinates") over its plan area; any other
  quad, unallocated or beside an unallocated sample, gets 1 (flat). The sum
  of the densities times the cell area is the drawn surface area plus the
  plan area of the undrawn quads. `make_terrain_density(grid, out)` computes
  the same from a `Height_grid` of `make_height_grid()` ("Isotropic map"),
  the formula of both (the terrain form makes the grid and calls it), so the
  two give the same densities bit for bit.
- `solve_area_transport(densities, cells_x, cells_z, parameters)`
  (`area_transport.hpp`) takes any positive grid (`is_valid_density_grid()`,
  `ERHE_VERIFY`) and returns a `Transport_result`: the displacement of each
  grid point in grid spacings ((cells_x + 1) x (cells_z + 1), row major with
  z as the row), the area error of the zero displacement and of the result,
  a `Transport_level_report` per level (size, iterations, inner iterations,
  defect corrections, the cells the relaxation changed and the last resort's
  scale ("Relaxation"), error at start and end, whether the tolerance was
  reached, seconds), `relaxed_cells` (over all levels), `last_resort_used`,
  `tolerance_reached` and `cancelled`. A cancelled result has no
  displacements; any other result keeps every triangle over the floor of
  "Relaxation", so its `folded_triangle_count` is always 0 and its errors
  are finite.
- `Area_error` over the triangles: each triangle of a quad is due half the
  quad's share of the texture area (the density's resolution is the quad);
  `max_abs_log` and `rms_log` of log(image area / due area), infinity when
  a triangle folds, with `folded_triangle_count`; `max_abs_quad_log` is the
  same per quad. `measure_area_error()` measures any displacements.
- `Transport_parameters`: `tolerance` (largest triangle error, default 0.1),
  `max_iterations_per_level` (50), `coarsest_cells` (32), `iteration`
  (`Transport_iteration::newton`, the default, or `fixed_point`) and
  `cancel_requested`, a `std::function` called on the solving thread at
  the start of each level and before each iteration with a
  `Transport_progress` (level, level count, iteration); true cancels. The library holds no flag of its own: the
  caller's function reads whatever its thread shares.

### Discretization

- u = (x^2 + z^2) / 2 + v, v at the cell centres in cell units. The map of
  grid point (a, b) is its position plus the gradient of v there: the mean
  of the two differences of v across the point along each axis, with even
  reflection of v at the sides (v of the ghost cell is v of the cell
  inside). The reflection makes the normal displacement exactly zero on
  every side, so each side maps to itself and the corners stay, for any v.
- The equation of a cell: det(H) = target, H the cell Hessian of u from
  compact second differences and the mixed difference over the diagonals,
  with the same reflection; the targets are the densities scaled to sum to
  the cell count. This discretization does not conserve the sum of det, so
  the residual is taken against the targets scaled to the sum of det.
- The exact image area of a quad, the determinant of the 2 x 2 averaged
  Hessian, is not the equation: its kernel holds the hourglass modes (grid
  points alternating along the quad diagonal), which do not change any quad
  area, so a solve of it builds a zig-zag map that folds when prolonged.
- Defect correction: once the equation is solved, each cell's target is
  scaled by its due area over the area of its image quad (by at most 2 per
  round), the targets are renormalized and the equation is solved again;
  rounds go on while the largest triangle error falls, and the best v is
  kept.
- The Poisson solves (L v = r, L the five point Laplacian with the
  reflection) are diagonal in the cosine basis of the cells: a DCT-II along
  each axis (`Cosine_transform`, from a complex transform of twice the
  length; `Fourier_transform` is radix 2 for powers of two and Bluestein
  over a power of two otherwise), so every grid size works.

### Levels

- The densities are restricted while both sides have more than
  `coarsest_cells` cells. A side of n cells coarsens to m = (n + 1) / 2
  cells (3 x 5 regions of 128: 383 x 639 cells, then 192 x 320, 96 x 160,
  48 x 80, 24 x 40) that cover it exactly: coarse cell k spans [k r, (k + 1)
  r] fine cells, r = n / m, and its density is the mean over that span
  weighted by the overlap of each fine cell. An even side has r = 2: the
  2 x 2 means.
- The coarsest level starts from v = 0, the identity map. A finer level
  starts from the quadratic B-spline whose control points are the coarse v
  at the coarse cell centres (reflected at the sides), evaluated at the fine
  cell centres and scaled by rx rz (u scales with the square of the cell
  size). The B-spline's second derivative is continuous, so every fine
  cell gets the curvature of the coarse cells around it; a linear
  interpolation at a ratio other than 2 puts it into some fine cells only
  and folds them where the map compresses strongly.
- The prolonged start then passes the relaxation ("Relaxation").
- A level ends when the triangle error is under the tolerance, at the
  iteration limit, or when the equation is solved to a tenth of the
  tolerance and a correction round no longer lowers the error.

### Iteration

- Newton: the step solves J d = r, J the derivative of det(H) (cofactor of
  H applied to the second differences of d) projected to zero mean, by
  BiCGStab to a relative residual of 0.01 with the Poisson solve as
  preconditioner; the step halves until H stays positive definite in every
  cell, the residual falls and every triangle stays over the floor of
  "Relaxation", the test the result is measured by (the same grid point
  map and triangles); no such step ends the level's iteration.
- Fixed point of Benamou, Froese and Oberman: L v_new = sqrt(H_xx^2 + H_zz^2
  + 2 H_xz^2 + 2 target) - 2, one Poisson solve per step; a step that leaves
  a triangle at or under the floor is not taken and ends the iteration.
- Measured (`Area_transport.DISABLED_benchmark_small`, the table below):
  both reach the same map to three digits. Newton takes 2 to 9 iterations
  per level with 2 to 3 inner iterations each; the fixed point takes 6 to
  36, and 50 (the limit) on the finest level of the rough noise. Newton is
  faster on the noise fields (256: 0.37 s against 0.63 s) and as fast on
  the others, so it is the default.

### Relaxation

- The floor: a triangle is valid when twice its image area is over 0.1 times
  the lesser of its cell's target and 1 (a tenth of its due area, or of its
  plan area where it is due more than that). The identity map gives every
  triangle twice area 1, so it is valid for every density grid.
- Where a map can go under the floor: only at a level's start. The
  coarsest level starts from the identity; the Newton and fixed point
  guards ("Iteration") keep every accepted v valid; the defect correction
  changes the targets, not v; the best v kept is one of those; the result's
  grid point map is the guard's map. The prolongation is the one step that
  can produce an invalid map.
- The relaxation of a level's start: when a triangle is under the floor,
  rounds with a neighbourhood radius of 1, 2, 4 .. 32 cells replace v, over
  the cells within the radius of a cell with an invalid triangle (in both
  axes), by 2 radius Jacobi sweeps of the mean of its four neighbours (the
  sides reflected, the cells outside fixed); each round marks the cells
  again. The cells it changed are the level's `relaxed_cells`; v outside
  them is untouched.
- The last resort, when a triangle is still under the floor: v scaled by
  one factor t. A triangle's twice area is 1 + b t + c t^2 (b, c from its
  displacement differences), over the floor at t = 0; t is 0.9 times the
  least first crossing of the floor over all triangles, capped at 1, then
  halved while the map is not valid. Every halving is finite and t = 0 is
  the identity, so it ends with a valid map. The level reports t as
  `relaxation_scale`, the result `last_resort_used`; the level's iteration
  then starts from the scaled map.
- So the start of every level is valid, every iteration keeps it valid,
  and every result keeps every triangle over the floor.
- Diagnosis (2026-11-29): the solver before the fix returned folds where the
  finest level's prolonged start folded; from a folded start the Newton
  guard rejects every step, so the start was returned. Two causes: an odd
  side's coarse grid covered one fine cell more, so the coarse map did not
  keep the fine side, and the reflection then put the whole mismatch into
  the last row or column of cells, which folded where the edge is less dense
  than the mean (a user's terrain of one region of 64 with a 44 m plateau
  rim: 115 folded triangles, all but one in the last row and column); and,
  rarely, an interior cell where the coarse map compresses strongly. The
  exact coverage and the B-spline ("Levels") remove both on every fixture
  of the tests; the relaxation remains the guarantee.
- Measured once over 3300 random grids (sizes 2 to 96 per side, log-uniform
  densities up to 10^4 per cell, in blocks, as sparse spikes or as lines;
  some with the fixed point or a coarsest size of 4 to 15): no fold and no
  triangle under the floor; 57 needed the relaxation, 8 of them the last
  resort, after which the level's iteration brought the rms error under the
  planar one in each.

### Measured (U4.2)

One thread, Release build; Newton, default parameters. Fields over square terrains of 64 sample regions: smooth noise
(10 m, 64 m features, 3 octaves), rough noise (12 m, 40 m, 5 octaves: the
finest octave has 2.5 m features and slopes near 2), a wavy cliff of 25 m
height over 4 m (about 80 degrees, density near 6) over half that noise.
Errors are the largest / rms triangle |log|; iterations per level coarsest
first.

| Samples | Field | Time | Iterations | Planar error | Error | Reached |
|---|---|---|---|---|---|---|
| 64 | smooth noise | 0.010 s | 3, 1 | 0.57 / 0.18 | 0.065 / 0.016 | yes |
| 64 | rough noise | 0.024 s | 4, 6 | 0.99 / 0.34 | 0.34 / 0.088 | no |
| 64 | cliff | 0.025 s | 5, 4 | 1.48 / 0.52 | 0.19 / 0.050 | no |
| 128 | smooth noise | 0.031 s | 3, 3, 1 | 0.62 / 0.18 | 0.078 / 0.015 | yes |
| 128 | rough noise | 0.075 s | 3, 4, 6 | 1.00 / 0.33 | 0.35 / 0.089 | no |
| 128 | cliff | 0.060 s | 8, 3, 3 | 1.62 / 0.39 | 0.27 / 0.052 | no |
| 256 | smooth noise | 0.092 s | 3, 4, 3, 1 | 0.76 / 0.18 | 0.087 / 0.016 | yes |
| 256 | rough noise | 0.37 s | 4, 6, 4, 7 | 1.07 / 0.33 | 0.41 / 0.089 | no |
| 256 | cliff | 0.42 s | 5, 6, 4, 5 | 1.77 / 0.32 | 0.22 / 0.050 | no |

The times are those of the linear prolongation on an idle machine; the
B-spline prolongation costs nine products per fine cell once per level,
which does not change them measurably. None of these fields needs the
relaxation.

- 1024 and 4096 samples per side are not measured yet
  (`Area_transport.DISABLED_benchmark_1024` runs 1024). The cost per
  iteration is a few Poisson solves of O(n log n) per level.
- Where it degrades: the map is smooth, so density that varies at the
  sample scale (the rough noise, the cliff's edges) leaves an error no
  gradient map at the grid points removes: about 0.2 to 0.4 largest and 0.05
  to 0.09 rms, against 1 to 1.8 and 0.3 to 0.5 for the planar map. The
  start error of a finer level is up to about 4 times the tolerance on the
  smooth noise and up to 9.4 times on the rough fields, where the finer
  level adds density detail the coarser one did not see.
- Memory: about 20 doubles and 2 bytes per finest cell (v twice, the best v, the
  equation targets, the transform scratch, two grid point maps, seven inner
  solve vectors, the level targets and the result, and the relaxation's two
  marks): about 2.7 GB at 4096 x 4096, allocated once per solve.
- The same input gives the same result bit for bit on one machine: one
  thread and a fixed order of every sum.

## Isotropic map

The second map of `doc/plans/terrain_area_preserving_uv.md` "Increment 2":
texture coordinates close to area preserving and isotropic where the surface
is not curved. Its domain is free: the texture border follows the surface,
and the map is fixed only against translation and rotation (R11).

- `make_height_grid(terrain, out)` (`height_grid.hpp`): over
  `get_allocated_bounds()`, the heights in metres at the grid points (0 at an
  unallocated sample, which takes no part), the sample spacing, and per quad
  whether the chunk mesh draws it (its four samples allocated). Tests build a
  `Height_grid` directly (`is_valid_height_grid()`).
- `compute_curvature(grid, parameters, out)` (`terrain_curvature.hpp`): pass
  1, "Curvature pass".
- `solve_isotropic_map(grid, parameters)` (`isotropic_map.hpp`; the grid
  passes `is_valid_height_grid()` and the parameters
  `is_valid_isotropic_map_parameters()`, `ERHE_VERIFY`) returns an
  `Isotropic_map_result`: the displacement of each grid point from its planar
  position in grid spacings, in the layout of `Transport_result::displacements`,
  so `make_texture_displacements()` takes it as it is; the `Curvature_field`
  of pass 1; the `Texture_map_quality` of the planar map and of the result;
  an `Isotropic_level_report` per level (size, iterations, conjugate gradient
  iterations, energy per square metre at start and end, `repair_scale`,
  `converged`, `stalled`, seconds); `pinning_rotation`, `pinning_residual`;
  `converged` (on every level) and `cancelled`. A cancelled result has no
  displacements; any other has no folded triangle.
- `measure_texture_map(grid, flatness, displacements)`: the
  `Texture_map_quality` of any grid point displacements in grid spacings, over
  the drawn triangles, each against its true shape on the surface: the area
  error |log(texture area share / surface area share)| (shares of the totals
  over the drawn triangles), the anisotropy log(s1 / s2) of the two stretches,
  each as the largest and the root mean square over the triangles, the
  largest flatness * log(s1 / s2) and the root mean square of log(s1 / s2)
  weighted by the flatness (the triangle's flatness is the mean of its three
  grid points'), and `folded_triangle_count` (all figures infinite when it is
  not 0). It measures the area transport map's displacements as they are, so
  the planar map, the transport map and this map compare by one metric; it
  differs from `Area_error`, which compares each triangle with half its
  quad's density.

### Curvature pass

- The angle defect of an interior grid point whose six triangles are drawn:
  2 pi less the sum of the angles of its triangles on the surface (the split
  of "Coordinates"); its area share is a third of the area of those
  triangles. A border point and a point beside an undrawn quad have no defect
  (`Curvature_field::defined` 0).
- Smoothing, a normalized diffusion along the surface: the defects and the
  area shares (both 0 where no defect is defined) each take ceil(4 r^2 / s^2)
  Jacobi sweeps x <- (x + sum c x_neighbour) / (1 + sum c) over the four grid
  neighbours, r the smoothing radius and s the spacing, c = (s / L)^2 / 4 for
  an edge of length L on the surface (the plan length where neither quad
  beside it is drawn); the curvature is the smoothed defect over the smoothed
  area (0 where that is 0). A sweep spreads a value by a variance of about
  s^2 / 4 measured along the surface, so the sweeps are a Gaussian of standard
  deviation r along the surface: across a steep wall the coupling is weak, so
  the top rim of a mesa (positive) and its foot (negative) do not cancel,
  while along a straight crease the defects of the grid's zig-zag, which
  alternate in sign, do. A border point takes the curvature of its
  neighbourhood.
- The signed curvature is smoothed and the flatness takes its magnitude:
  flatness = floor + (1 - floor) / (1 + |K| R^2), R the turning radius.
- `Curvature_parameters`: `smoothing_radius` 3 m, `turning_radius` 16 m (a
  sphere of radius 16 m has the flatness halfway to the floor),
  `flatness_floor` 0.05. The smoothing radius is 3 m because at 2 m a straight
  crease of slope 0.7 at 37 degrees to the grid keeps 0.005 / m^2 of its
  zig-zag, which reads as curved at the turning radius; at 3 m it keeps
  0.0016 / m^2 (flatness 0.73).
- Noise at the sample scale bends every sample in its own direction; the
  smoothing does not cancel it, so the flatness of such a field is near the
  floor (mean 0.27 for white noise of 1.5 m per sample) and the map there
  tends to the area term alone.

### Energy

Per triangle, J is the map from the rest triangle in its own plane to the
texture triangle, s1 >= s2 its two stretches, n = |J|^2 = s1^2 + s2^2 and d =
det J = s1 s2. The energy is the sum over the triangles of

A w ((log d)^2 + lambda f (n / d - 2) + log(m / 50)^2 where m > 50)

- A the area of the rest triangle: the true triangle on the surface for a
  drawn quad, the plan triangle for an undrawn one; w 1 for a drawn quad and
  0.001 for an undrawn one.
- The area term (log(s1 s2))^2 is zero where the texture area equals the
  surface area: texture coordinates are metres at scale 1, an isometric
  unfolding where one exists.
- The isotropy term (s1 - s2)^2 / (s1 s2) = n / d - 2 is zero where the map
  is isotropic; f is the mean flatness of the triangle's three grid points and
  lambda the balance of R10 (`isotropy_weight`, default 0.3).
- The barrier log(m / 50)^2 for m = (1 / s1^2 + 1 / s2^2) / 2 = n / (2 d^2)
  over 50 (s2 under about 0.1) grows without bound as s2 tends to 0, also for
  a sliver whose area stays; the area term does as d tends to 0. The energy
  is infinite at every fold, so a step that crosses one is never taken.
- An undrawn quad keeps its plan shape (no height of an unallocated sample is
  used, so no cliff appears at the border of the allocated area) and holds
  the grid together as one sheet; at weight 0.001 it bends the unfolding of a
  plane beside it by under 0.3 % (an L of three regions on a plane of 50
  degrees: largest |log s| 0.0024).
- Where an isometry exists (a plane, a crease along a grid line) it is the
  minimum for any weights; the weights decide where the stretch goes where
  none exists.
- lambda 0.3 is the default because on the user's terrain ("Measured") the map
  then beats the area transport map in all six figures, where at lambda 1 its
  area error exceeds the transport map's.

### Levels

- While both sides have more than `coarsest_cells` (16) cells, a side of n
  cells coarsens to m = (n + 1) / 2; every coarse level is built from the
  finest one, coarse cell k covering finest cells [k n / m, (k + 1) n / m]
  exactly, so an odd side's coarse grid ends where the fine grid ends.
- The metric of a coarse cell keeps the length of fine detail: per finest
  triangle the length per plan length along the coarse cell's x, z and
  diagonal, sqrt(1 + (g . u)^2) for its height gradient g (0 where not
  drawn), averaged over the coarse cell with the overlap shares; the coarse
  triangles are the triangles with those three side lengths (means of side
  lengths keep the triangle inequality). Subsampled heights would lose the
  length of a fold narrower than a coarse cell; here a cliff one sample wide
  counts in full, spread over its coarse cell (a wall of 44 m in a coarse
  cell of 2 samples makes a cell about 45 m long across it). The drawn weight
  and the flatness of a coarse cell are overlap means of the finest cells'.
- The coarsest level starts from the planar map (zero displacement): with a
  free domain the area transport map, which keeps the rectangle, gives no
  better start.
- A finer level starts from the coarse map evaluated at its grid points,
  linear on each coarse triangle; this is exact for an affine map, so a plane
  starts converged. Where a fine triangle across coarse triangles folds under
  a strong compression of the coarse map, the start is scaled toward the
  planar map, which is always valid: t times the displacements, t 0.9 of the
  least first crossing of zero area over the triangles and halved until no
  triangle folds (`repair_scale`; the levels are pinned, so the scale is
  toward the plan).

### Minimizer

- Projected Newton: per triangle the 4 x 4 Hessian of its energy in the
  entries of J (from the derivatives in n and d), its negative eigenvalues set
  to 0 (cyclic Jacobi rotations, skipped where a Cholesky test passes), mapped
  to the triangle's six coordinates and summed into 2 x 2 blocks per grid
  point (diagonal, +x, +z, +x+z); each diagonal block is regularized by 1e-8 of
  its mean eigenvalue.
- The step: conjugate gradients preconditioned by a symmetric block
  Gauss-Seidel sweep in row order, to a relative residual of 0.1, 400
  iterations, or once the predicted decrease is negligible against the
  convergence test. Every iterate is a descent direction; the null space
  (translation and rotation) needs no constraint, as the gradient is
  orthogonal to it.
- Step control: the largest step that keeps every triangle unfolded is exact,
  per triangle the first root of det(T + a dT), a quadratic in a; the line
  search starts at the lesser of 1 and 0.9 of it and halves, up to 40 times,
  until the energy falls by 1e-4 of the predicted decrease. No such step ends
  the level (`stalled`).
- A level converges when the predicted decrease -g . step is under
  `tolerance` (1e-6) times (E + 1e-4 W), E the energy and W the level's
  weighted surface area, so the test stays relative on a terrain and still
  ends on an isometry where E tends to 0; `max_iterations_per_level` is 100.
- `cancel_requested`: as `Transport_parameters::cancel_requested`, called
  at the start of each level and before each iteration with the level, the
  level count and the iteration.
- One thread and a fixed order of every sum: the same input gives the same
  result bit for bit.

### Pinning

After each level the map is fitted onto the planar positions by the rigid
motion of least squares over the grid points of drawn quads (rotation from
the weighted sums of the cross and dot products of the centred positions, no
reflection; translation to the weighted mean), applied to the displacements
so that zero stays exactly zero: a flat field gives zero displacement bit for
bit. `pinning_rotation` is the finest level's rotation; `pinning_residual`
the root mean square distance from the planar positions after the fit, in
grid spacings: the domain's growth (a plane of 60 degrees over 64 samples:
about 19).

### Measured

One thread, Release build, processor time; default parameters. Area error
and anisotropy are largest / rms over the drawn triangles by
`measure_texture_map()`; flat is the flatness weighted anisotropy;
iterations are per level, coarsest first.

The user's terrain (2026-11-29): one region of 64 samples at 1 m, a flat
field with a plateau of 44 m whose rim drops in one sample.

| Map | Area error | Anisotropy | Flat | Time | Iterations |
|---|---|---|---|---|---|
| planar | 3.29 / 0.909 | 4.06 / 0.677 | 3.80 / 0.623 | - | - |
| area transport | 2.59 / 0.266 | 4.83 / 1.127 | 3.58 / 1.040 | 0.15 s | 21, 20 |
| isotropic, lambda 0.3 | 1.69 / 0.181 | 3.46 / 0.830 | 1.55 / 0.715 | 0.21 s | 18, 25, 53 |
| isotropic, lambda 1 | 4.45 / 0.431 | 4.08 / 0.579 | 2.33 / 0.471 | 0.41 s | 33, 28, 100 (limit) |

The finest level of lambda 0.3 starts from a repaired prolongation (scale
0.80). The largest figures of the isotropic map sit at the plateau's corners
("Limits").

`Isotropic_map.DISABLED_benchmark`, square grids of 1 m: a plane of 60
degrees, a mesa (radius 0.3 of the side, a wall of 15 m over 3 m), the smooth
and rough noise and the wavy cliff of "Measured (U4.2)".

| Samples | Field | Map | Area error | Anisotropy | Flat | Time |
|---|---|---|---|---|---|---|
| 64 | plane 60 | planar | 0 / 0 | 0.693 / 0.693 | 0.693 / 0.693 | - |
| 64 | plane 60 | transport | 0 / 0 | 0.693 / 0.693 | 0.693 / 0.693 | 0.001 s |
| 64 | plane 60 | isotropic | 0 / 0 | 0 / 0 | 0 / 0 | 0.015 s |
| 64 | mesa | planar | 1.36 / 0.465 | 1.65 / 0.464 | 1.51 / 0.423 | - |
| 64 | mesa | transport | 0.56 / 0.055 | 1.10 / 0.431 | 0.90 / 0.402 | 0.045 s |
| 64 | mesa | isotropic | 0.27 / 0.077 | 1.10 / 0.347 | 0.44 / 0.309 | 0.052 s |
| 256 | mesa | planar | 1.55 / 0.237 | 1.63 / 0.235 | 1.60 / 0.211 | - |
| 256 | mesa | transport | 0.53 / 0.024 | 1.26 / 0.140 | 0.81 / 0.133 | 0.66 s |
| 256 | mesa | isotropic | 0.19 / 0.028 | 0.53 / 0.101 | 0.37 / 0.097 | 1.13 s |
| 256 | smooth noise | transport | 0.13 / 0.017 | 0.84 / 0.277 | 0.78 / 0.283 | 0.055 s |
| 256 | smooth noise | isotropic | 0.24 / 0.035 | 0.99 / 0.173 | 0.44 / 0.166 | 1.00 s |
| 256 | rough noise | planar | 1.21 / 0.368 | 1.95 / 0.764 | 1.63 / 0.795 | - |
| 256 | rough noise | transport | 0.83 / 0.137 | 1.73 / 0.685 | 1.42 / 0.704 | 0.39 s |
| 256 | rough noise | isotropic | 0.50 / 0.081 | 2.23 / 0.456 | 0.86 / 0.425 | 2.32 s |
| 256 | cliff | planar | 1.79 / 0.330 | 2.21 / 0.478 | 2.18 / 0.535 | - |
| 256 | cliff | transport | 0.42 / 0.073 | 2.08 / 0.376 | 1.90 / 0.390 | 0.41 s |
| 256 | cliff | isotropic | 0.32 / 0.046 | 1.27 / 0.213 | 0.47 / 0.204 | 1.52 s |

- Time: 0.015 to 0.13 s at 64 samples per side, 0.03 to 0.47 s at 128, 0.08
  to 2.3 s at 256: 1.2 to 18 times the transport map's on the curved fields; about 60 % in the
  conjugate gradients and 30 % in the Hessians. Larger grids are not measured.
- Memory: about 70 doubles per finest grid point at the peak (the work
  vectors and the Hessian blocks of the Newton step, the finest and coarse
  rest triangles, the fine cells while the coarse levels are built, the
  curvature field and the result): about 36 MB at 256 x 256, 9 GB at 4096 x
  4096, allocated once per solve.

### Limits

- A steep wall around a curved top pushes the ground out when it is
  unfolded, and the ground's anisotropy falls with the distance from it, not
  at once: a mesa of top radius 10 m and a wall of 12 m over 3 m has 0.99 at
  the foot, 0.59 at 4 to 8 m, under 0.2 beyond 20 m and under 0.1 beyond 30 m.
  The curvature sits in the rims, but the stretch it forces reaches as far as
  the unfolded wall is wide. The flatness weighting moves the anisotropy
  toward the rim and lowers the area error (0.99 at the rim against 0.87 with
  one isotropy weight everywhere, area rms 0.048 against 0.063), the far
  ground unchanged.
- The corners of a plateau with a sheer wall are points of concentrated
  curvature whose stretch does not fall with the distance within the wall's
  height: on the user's terrain the ground at the two lower corners carries
  the largest anisotropy and area error.
- Sample scale noise tends to the area term: the rms anisotropy halves, the
  largest can exceed the planar map's (rough noise at 256: 2.23 against 1.95).
- On fields far outside a terrain's range (a spike of 350 m on one sample, a
  needle of 5000 m) the map does not fold, but the area term gives the tall
  walls their texture area at the cost of the ground, and the rms area error
  over the triangles exceeds the planar map's.
- A straight crease not aligned with the grid is not developable on the
  grid's zig-zag: its triangles within a sample of the crease take an
  anisotropy of up to 0.24 (a ridge of slope 0.7), and the stretch beyond 2 m
  stays under 0.03.

## Texture displacements

The coordinates of `doc/plans/terrain_area_preserving_uv.md` are stored as
the displacement of each sample's texture coordinate from its terrain UV, in
region units (a displacement of 1 moves the coordinate one region size).
Region units keep the value through a resample and make the chunk build an
addition.

- Presence is per terrain: `Terrain_data::has_texture_displacements()` is
  true while the terrain holds a `Texture_map_record`, and then every region
  holds region size squared displacements; without one no region holds
  any. `insert_region()` takes only a region whose presence matches
  (`ERHE_VERIFY`); `add_region()` makes the new region with zero
  displacements when the terrain has them.
- `make_texture_displacements(terrain, grid_displacements, record)`
  (`terrain_texture_map.hpp`): the solver's result, one value per sample of
  `get_allocated_bounds()` in sample spacings, divided by the region size
  into a `Texture_displacements` of every allocated region; samples of
  unallocated regions inside the rectangle are dropped. Both solvers'
  displacements have this layout.
- The record: `method` (`Texture_map_method::area_transport` or
  `isotropic`; `c_str()` gives the identifiers `area_transport` and
  `isotropic`, `parse_texture_map_method()` reads them), `max_abs_log` and
  `rms_log` (the area error), `anisotropy` (`max_log`, `rms_log` of
  log(s1 / s2), `flat_max_log`, `flat_rms_log` of the flatness weighted
  figures) and `planar` (the planar map's area error and anisotropy). All of
  them are `measure_texture_map()` figures of the map and of the planar map
  ("Isotropic map"), one metric for both methods;
  `make_texture_map_record(method, quality, planar_quality)` makes a current
  record of the two `Texture_map_quality` values. `anisotropy` and `planar`
  are optional: empty means unknown, the record of a container written before
  the figures, whose area error is the transport solver's own `Area_error`.
  A resample carries the whole record.
- `swap_texture_displacements(other)` exchanges the terrain's record and
  values with `other`, which holds a record with exactly the terrain's
  region coordinates and region size squared values each, or no record and
  no region (`ERHE_VERIFY`); `other` then holds what the terrain held in the
  same form. An empty `Texture_displacements` clears; a record with no
  region applied to a terrain without regions gives a terrain whose
  inserted regions carry displacements (the load and the resample use it).
- `set_texture_map_freshness()` changes the record's freshness;
  `find_texture_displacement()` and `gather_texture_displacements()` read
  them (nullptr, or zero, where no region is allocated or the terrain has
  none); `hash_texture_displacements()` is XXH3-128 over every region in
  `Region_map` order, its coordinate (two 64-bit little endian integers)
  and its displacements as little endian float pairs (u, v).
- Every chunk reads the displacements, so a change of them dirties every
  chunk.

## Region byte form

`write_region_bytes()` writes, all little endian: the magic `ERTR` (u32
0x52545245), the version (u32, 1), the region size (u32), then the heights
as IEEE-754 floats in row order. `read_region_bytes(bytes,
expected_region_size, region)` writes the region only when the result is
`Region_read_result::ok`; it rejects a payload that is `truncated`, has a
`bad_magic`, an `unsupported_version`, a `size_mismatch` with the expected
region size, `trailing_bytes` or a `non_finite_height` (NaN or infinity),
and logs the reason at debug level.

## Surface byte form

The surface map of a region is a block of its own beside the height block,
so the height block's format and version are unchanged.
`write_surface_bytes()` writes, all little endian: the magic `ERSF` (u32
0x46535245), the version (u32, 1), the region size (u32), then per sample in
row order its base, overlay, blend and flags bytes. `read_surface_bytes(bytes,
expected_region_size, region)` writes the region's surface map only when the
result is `Surface_read_result::ok`; it rejects a payload that is
`truncated`, has a `bad_magic` (a height block among them), an
`unsupported_version`, a `size_mismatch`, `trailing_bytes`, an
`entry_out_of_range` (a painted sample's base or overlay of 8 or more),
`unknown_flags` (a bit other than painted; a later version that adds flags
raises the version), an `unpainted_not_zero` sample or a `non_canonical`
one (a painted sample with blend 255, or with blend 0 and another overlay,
or with the base as overlay and a blend: "Surface map"), and logs the
reason at debug level.

## Walkability byte form

The walkability layer of a region is a block of its own beside the height,
surface and displacement blocks. `write_walkability_bytes()` writes, all little endian: the
magic `ERWK` (u32 0x4b575245), the version (u32, 1), the region size (u32),
then one byte per sample in row order. `read_walkability_bytes(bytes,
expected_region_size, region)` writes the region's layer only when the result
is `Walkability_read_result::ok`; it rejects a payload that is `truncated`,
has a `bad_magic`, an `unsupported_version`, a `size_mismatch`,
`trailing_bytes` or an `unknown_value` (a byte of 3 or more), and logs the
reason at debug level.

## Color byte form

The color layer of a region is a block of its own beside the other blocks.
`write_color_bytes()` writes, all little endian: the magic `ERCL` (u32
0x4c435245), the version (u32, 1), the region size (u32), then per sample in
row order its red, green, blue and wetness bytes. `read_color_bytes(bytes,
expected_region_size, region)` writes the region's layer only when the result
is `Color_read_result::ok`; it rejects a payload that is `truncated`, has a
`bad_magic`, an `unsupported_version`, a `size_mismatch` or `trailing_bytes`
(every sample byte is valid), and logs the reason at debug level.

## Displacement byte form

The texture displacements of a region are a block of their own beside the
height and surface blocks. `write_displacement_bytes()` writes, all little
endian: the magic `ERUV` (u32 0x56555245), the version (u32, 1), the region
size (u32), then per sample in row order u and v as IEEE-754 floats.
`read_displacement_bytes(bytes, expected_region_size, region)` writes into a
region that holds displacements only when the result is
`Displacement_read_result::ok`; it rejects a payload that is `truncated`,
has a `bad_magic`, an `unsupported_version`, a `size_mismatch`,
`trailing_bytes` or a `non_finite_displacement`, and logs the reason at
debug level.

## Dependencies

- `glm` (public), `erhe::hash` (public, `Content_hash`), `erhe::log`
  (public, the `erhe.terrain` logger of `initialize_logging()`),
  `erhe::verify`.

## Tests

`erhe_terrain_tests` (`src/erhe/terrain/test/`) covers region lookup with
negative coordinates, quad existence at region borders, the fills and the
noise across a region border, every dab operation with its rectangle,
the brush shapes (sphere equal to circle on flat ground with the centre on
it, the sphere leaving out a cliff above and below the centre that the circle
reaches, for the height and the surface dabs; the centre height and shape
checks), dabs over a region border and over unallocated samples, smudge
(a still brush changing nothing bit for bit over noise, with both anchors
on a sample; a bump dragged along a row moving its peak with its shape kept;
both anchors equal with the centre on samples, a move of 0.4 samples
changing nothing with `sample_grid` and carrying the bump with
`brush_center`, half a sample per dab moving the bump at every dab; cells
over unallocated samples picked up when they come over allocated ones and
samples whose cells are invalid not pushed, with both anchors; a patch
across a region seam; a patch far beyond the terrain kept; the record round
trip; the pickup share frame rate independent), the stroke record
round trip, captures over unallocated tiles, the dab limits, height and
normal on a plane, a pinned value of `hash_heights()`, the noise limits,
the surface map (new regions unpainted, paint and unpaint at the half
weight, the spray rule's arithmetic with saturation, promotion, the third
entry and the start from the rule, entries 0 and 7, dabs outside the
allocated area and across a region seam, the dithered rate of a weak
spray, its falloff edge and its determinism, the spray start from a two
entry rule mix, material smooth (no change bit for bit on uniform painted
and unpainted areas and at a zero rate, a straight boundary widened
symmetrically with each row's total weight kept, every sample the mean of
the state before the dab, three entries meeting, an entry without a
material not spread), material smudge (a still brush changing nothing bit
for bit on uniform areas and over a mixed surface on noise with an entry
without a material, at sample and off-sample centres; an entry boundary
dragged four samples kept sharp, half a sample with `brush_center` giving
the half mix; a patch across a region seam and at the allocated edge; the
record round trip with the heights untouched), the encoding (the tie
rule, the roles, the share of a third entry, whole blends and the dither,
canonical results), the refusal of non-canonical samples, the surface stroke
record round trip with the heights untouched, quantized weights summing to
255, the rule weights against the ramp's factors and colors, the weights
option leaving positions, normals, texcoords, indices and skirts as without
it with colors that follow the ramp, the weights against the sample weights,
skirt weights, the surface dirty chunk rule against rebuilt chunks, the
surface byte form and its rejections, `hash_surface()`, the painted shares
of unset entries taking the rule in the weights, the chunk build and the
position query, the weights query
on both triangles, and scratch buffers kept over repeated dabs), the chunk
build (counts per level, normals, terrain UV texcoords continuous over region borders, error floor, clamped cells and
the missing corner quad without T-junctions and with errors that bound
the deviation, negative chunk coordinates, a known bump, skirts, the
surface indices ending where the skirt begins, the edge list of every
reachable shape and level against the edges of a built chunk of that
shape), the dirty
chunk rule, the region byte form, resampling (a downsample of an upsample
is the original bit for bit, a downsample keeps every second sample,
`get_height()` of the upsample at 8 x 8 positions of every quad and its
edges, region borders and the edge beside unallocated regions included,
the samples without a partner at an edge, a three-of-four corner and a
diagonal neighbour region, the surface map, the limits), area transport
(the Fourier and cosine transforms against their sums, the density of a
plane and of undrawn quads, zero displacement for flat and tilted fields,
the normalized arc length of a field varying along x, smooth noise on 3 x 5
regions of 64 reaching the tolerance without a fold with the sides kept,
each finer level starting under 5 times the tolerance and a second solve
equal bit for bit, the cliff unfolded and below its planar error, cancel,
fields that folded before the fix without fold or triangle under the floor,
relaxation or last resort and with the sides kept (a user's plateau rim,
vertical steps, a spike, a pit, one extreme quad, terraces with Newton and
the fixed point, a rim), a grid whose relaxation stays local and one that
needs the last resort, each deterministic), the curvature pass (zero on
planes, a sphere's integral and smoothed value, a saddle negative, a straight
crease under the turning radius's curvature after smoothing), the isotropic
map (zero displacement for a flat field, planes of 10 to 80 degrees in three
directions and creases along grid lines unfolded without stretch, creases
across the grid without stretch away from them, a dome and a mesa with an
isotropic top, ground whose anisotropy falls with the distance and a rim that
takes more than with one isotropy weight, the fields that folded the
transport map without fold, sample scale noise near the floor of the
flatness, an L of regions, odd sizes and a long thin strip, determinism,
cancel, the measure of a planar map and a fold), texture displacements (written in region units from a grid field
over an L of regions, cleared and swapped back bit for bit, the freshness,
zero displacements for a region added to a terrain that has them and a
region taken out and inserted back, chunk texcoords as the terrain UV plus
the sample's displacement with a shared border sample equal in both chunks,
placeholder vertices planar and skirts as their edge vertex, zero
displacements drawing as none bit for bit, the solver's result keeping the
corners and the sides, the upsample's mean rule and partner rule, a
downsample of the upsample bit for bit and the record out of date with its
method and figures, the record of a measured transport map, the density of
a height grid equal to the terrain's, the method identifiers, the
displacement byte form and its rejections), the walkability layer (new
regions automatic and the layer kept through remove and insert, the dab
writing the samples within the radius across a region seam and the sphere
leaving out a cliff, a dab of the value already there changing nothing, the
stroke record round trip with the heights and the surface map untouched, the
byte form and its rejections, `hash_walkability()`, the upsample's four
copies, a downsample of the upsample bit for bit and a downsample keeping
every second sample), the color layer (new regions neutral and the layer
kept through remove and insert, the tint step's arithmetic, a full range in
60 dabs at strength 1, a weak tint keeping its mean rate, monotone and
reaching its target exactly, the tint within half a unit of its line,
falloff and a zero rate, wet and dry saturating and leaving the tint, the
sphere leaving out a cliff, a dab across a region seam and beyond the
allocated samples, determinism, the stroke record round trip with the other
layers untouched, the byte form and its rejections, `hash_color()`, the
upsample's four copies and the downsample), the navigation triangles (the score's arithmetic, the
slope of a plane with and without smoothing, smoothing removing sample scale
noise, the zero line on a ring of constant slope against the analytic
circles, the triangle areas summing to the surface over an L of noise
regions with every area present, front faces up, each directed edge once and
a second run bit for bit, a painted disc of `blocked` on flat ground and of
`walkable` on steep ground giving a closed border within a sample of the
circle with the painted area inside it, no regions, and the refusals), and the ray query (flat hits, the back
face, the maximum distance and invalid input, rays on grid lines and far
edges, a ray entering from outside, unallocated quads and the corner quad,
sparse regions, the quad diagonal, a plane at negative coordinates, and
agreement with `get_height()` and a brute force over every triangle for
some hundreds of rays on a noise terrain, from above, from below, parallel
to the grid lines and vertical).

## Future work

- [plans/terrain_implementation.md](../plans/terrain_implementation.md)
- [plans/terrain.md](../plans/terrain.md)
- [plans/terrain_edge_lines.md](../plans/terrain_edge_lines.md)
- [plans/terrain_resample.md](../plans/terrain_resample.md)
- [plans/navigation_walkable_paint.md](../plans/navigation_walkable_paint.md)
