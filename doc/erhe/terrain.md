# erhe_terrain

Stability: experimental

## Purpose

`erhe::terrain` is a height map terrain as data and arithmetic: the sample
grid and its regions, region fills, brush dabs and the stroke record, height
and normal queries, the chunk mesh builder and the byte form of a region. It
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

- `Region` -- region size squared `float` heights in metres, row major with
  j as the row.
- `Terrain_data` -- sample spacing (0.25 to 16 m, default 1) and region size
  (64, 128, 256, 512 or 1024, default 256), both fixed at construction, and
  a `Region_map` (a `std::map` ordered by j, then i).
- `Region_fill` -- `Fill_kind::flat` at `height`, or `Fill_kind::noise`:
  `height` plus octaves of `glm::simplex` over the local position
  (`Noise_parameters`: amplitude and feature size of the first octave in
  metres, octave count, seed; each octave halves both). The seed picks a
  per octave offset of the noise input. The noise is a function of the
  local position, so regions filled with the same parameters join
  continuously.
- `Brush_dab` -- operation (`Brush_operation::raise`, `lower`, `smooth`,
  `flatten`), centre, radius, strength, falloff, time step and the
  reference height of flatten.
- `Dab_scratch` -- caller-owned buffers of `apply_dab()`.
- `Stroke_record` -- the heights before and after one stroke, per tile of
  32 x 32 samples.
- `Chunk_mesh_buffers` -- caller-owned output and scratch of
  `build_chunk_mesh()`.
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
- `gather_heights()`, `read_heights()`, `write_heights()`: copy a
  rectangle of samples between the regions and a row major buffer.
- `fill_region(terrain, region, fill)` writes every sample of an allocated
  region; `sample_noise()` is the noise of one local position. The fill
  height is finite and the noise parameters pass
  `is_valid_noise_parameters()` (octave count 1 .. 16, amplitude within
  +-1e5 m, feature size 0.01 m to 1e6 m), checked with `ERHE_VERIFY`;
  callers taking outside input test them first.

### Brush dabs

- `get_brush_weight(distance, radius, falloff)` is 1 inside radius * (1 -
  falloff), 0 at and beyond the radius, and falls by smoothstep between;
  falloff 0 is a hard edge that includes the radius.
- `is_valid_brush_dab(terrain, dab)` is the precondition of `apply_dab()`,
  which asserts it with `ERHE_VERIFY`; callers taking outside input (the
  terrain tool, MCP) test it first: every field finite and the radius in
  (0, `get_max_dab_radius(spacing)`], 256 sample spacings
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
  the rectangle of samples whose value changed and allocates nothing.
- With a record, the dab first hands the changed rectangle to
  `Stroke_record::capture_before()`, which copies each allocated tile it
  does not hold yet (the only allocation of a stroke, one tile the first
  time the stroke touches it). Region sizes are multiples of 32, so a tile
  lies in one region.
- `Stroke_record::finish()` copies the tiles' heights after the stroke and
  drops the tiles whose bits did not change; `is_empty()` is then true for
  a stroke that changed no sample. `apply_before()` and `apply_after()`
  write one side back bit for bit and list one rectangle per tile.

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
    `Chunk_build_settings::snow_height`.
  - Texcoords: the region UV of the sample, (0, 0) at the first sample of the
    chunk's region (the region of its first sample) and 1 one region size
    further along local x (u) and z (v); the samples of column or row 64 on
    the region's far border get 1, where the next region's chunks start at 0.
    Placeholder vertices get the UV of their sample too.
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
    colors and texcoords. Skirts cover every outer side of the drawn quads: each drawn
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

## Region byte form

`write_region_bytes()` writes, all little endian: the magic `ERTR` (u32
0x52545245), the version (u32, 1), the region size (u32), then the heights
as IEEE-754 floats in row order. `read_region_bytes(bytes,
expected_region_size, region)` writes the region only when the result is
`Region_read_result::ok`; it rejects a payload that is `truncated`, has a
`bad_magic`, an `unsupported_version`, a `size_mismatch` with the expected
region size, `trailing_bytes` or a `non_finite_height` (NaN or infinity),
and logs the reason at debug level.

## Dependencies

- `glm` (public), `erhe::hash` (public, `Content_hash`), `erhe::log`
  (public, the `erhe.terrain` logger of `initialize_logging()`),
  `erhe::verify`.

## Tests

`erhe_terrain_tests` (`src/erhe/terrain/test/`) covers region lookup with
negative coordinates, quad existence at region borders, the fills and the
noise across a region border, every dab operation with its rectangle,
dabs over a region border and over unallocated samples, the stroke record
round trip, captures over unallocated tiles, the dab limits, height and
normal on a plane, a pinned value of `hash_heights()`, the noise limits,
the chunk build (counts per level, normals, region UV texcoords, error floor, clamped cells and
the missing corner quad without T-junctions and with errors that bound
the deviation, negative chunk coordinates, a known bump, skirts, the
surface indices ending where the skirt begins), the dirty
chunk rule, the region byte form, and the ray query (flat hits, the back
face, the maximum distance and invalid input, rays on grid lines and far
edges, a ray entering from outside, unallocated quads and the corner quad,
sparse regions, the quad diagonal, a plane at negative coordinates, and
agreement with `get_height()` and a brute force over every triangle for
some hundreds of rays on a noise terrain, from above, from below, parallel
to the grid lines and vertical).

## Future work

- [plans/terrain_implementation.md](../plans/terrain_implementation.md)
- [plans/terrain.md](../plans/terrain.md)
