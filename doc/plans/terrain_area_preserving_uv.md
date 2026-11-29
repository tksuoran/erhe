# Terrain: area preserving texture coordinates

Status: proposed

The plan for an operation that generates texture coordinates for a terrain
in which every part of the surface gets texture area in proportion to its
surface area, by optimal transport (the Monge-Ampere equation), solved from
a low resolution version of the height field toward the full resolution. It
extends `doc/editor/terrain.md` and `doc/erhe/terrain.md`.

This document states the ruling, where the code stands, the method, the
questions for the user (Q-numbers, each with a recommendation), the
requirements as they follow from the recommendations (U-numbers) and the
build order. Nothing is built.

## Ruling

User, 2026-11-29: "make a plan to add operation which generates of area
preserving texture coordinates for terrain regions, based ons Optimal
transport / Monge-Ampere - start with low resolution version of
heighfield, iterate, move towards full resolution."

## Where the code stands

- Texcoord 0 of a chunk vertex is the region UV of its sample: (0, 0) at
  the region's first sample, 1 one region size further along local x and z
  (`doc/erhe/terrain.md` "Chunk meshes"). It is a planar projection: a
  slope of angle a gets 1 / cos(a) times the surface area per texture area
  of flat ground.
- The Terrain Checker debug view reads texcoord 0. The palette's layer
  materials do not: each samples its textures at the world (x, z)
  (`doc/editor/terrain.md` "Surface materials"), the same planar
  projection.
- A region holds heights and surface samples, 4 bytes each per sample.
- `doc/plans/terrain_resample.md` adds the half resolution copy of a
  terrain's data.

## The method

- Density: f(x, z) = sqrt(1 + h_x^2 + h_z^2), the surface area per plan
  area, from the height field h; its mean over the domain D is F.
- The map: phi from D onto D with det(D phi) = f / F, so a plan area dA
  around a point gets texture area (f / F) dA, in proportion to its
  surface area. Among such maps optimal transport picks the one that moves
  points least (in the mean square): phi = grad u with u convex, the
  solution of the Monge-Ampere equation det(D^2 u) = f / F in D with
  grad u mapping D onto D. On a rectangle the boundary condition is that
  each side maps to itself: u_x = x on the two sides of constant x, u_z =
  z on the two of constant z. Corners stay; points slide along the sides.
- Properties that come with it: the map is unique, has no fold (u is
  convex), is the identity for a flat or uniformly tilted terrain, and
  changes smoothly with the heights.
- What it does not do: it equalizes area, not shape. A uniformly tilted
  plane keeps its planar coordinates and their stretch along the slope; a
  cliff in flat ground gets more texture area, taken from the ground
  around it, and textures near it shear. Stretch free coordinates do not
  exist for a surface that is not developable; triplanar sampling
  (`doc/plans/terrain_height_blend.md` "Later") addresses stretch by other
  means.
- Coarse to fine: the density is computed at full resolution and averaged
  down level by level (2 x 2 means, which keep the total surface area; the
  slopes of a downsampled height field would lose the area of fine
  detail). The equation is solved on the coarsest level (about 32 x 32)
  from u = (x^2 + z^2) / 2, the identity map; each finer level starts from
  the interpolated solution of the level below and iterates until the area
  error is under the tolerance. Most of the work is done on coarse grids,
  and the fine levels need few iterations.
- Iteration: the first choice is the fixed point of Benamou, Froese and
  Oberman, laplace(u) = sqrt((laplace u)^2 + 2 (f / F - det(D^2 u))), each
  step one Poisson solve with the boundary condition above, done by a
  cosine transform. Step 1 measures it against a damped Newton iteration
  on the same grids and keeps the one that reaches the tolerance on the
  test terrains in less time; the choice is written here.
- Result: per sample the texture coordinate phi(sample position), stored
  as its displacement from the planar coordinate, so a terrain without the
  data is one with zero displacement.

## Questions for the user

- Q1 One map for the whole terrain, or one per region? Recommended: one
  map over the terrain's bounding rectangle of regions, in units of
  regions, so texture coordinates are continuous over region borders and
  texture density is the same everywhere; a region with much relief then
  covers more than one unit and a flat one less. One map per region keeps
  each region on its own unit square, but two neighbour regions disagree
  along their shared border (each slides points along its sides on its
  own), and regions of different relief get different texture densities.
  A per region map with matching borders is not a gradient map and needs
  a different method.
- Q2 Regions that are not allocated inside the bounding rectangle.
  Recommended: they count as flat (density 1); nothing draws there.
- Q3 Who reads the coordinates? Recommended: the Terrain Checker as today,
  and the palette's layer materials, which change from the world (x, z) to
  texcoord 0 scaled to metres, so a terrain without generated coordinates
  draws as today. Without this the operation changes the debug view only.
- Q4 Storage per sample. Recommended: two 32-bit floats of displacement
  per sample in the region, present only after the operation ran (a
  region grows from 8 to 16 bytes per sample). A coarser stored grid
  (the map is smooth) or 16-bit values are later optimizations.
- Q5 After the heights change (a stroke, a region added or removed).
  Recommended: the coordinates stay as generated (still a valid map,
  no longer area preserving where the heights changed), the Properties
  row says they are out of date, and the user runs the operation again.
  Upsample and Downsample resample the displacements with the heights.
- Q6 Where it runs. Recommended: a background task with progress and
  cancel (a 4096 x 4096 terrain is 16 million unknowns on the finest
  level), applied as one undo step when it completes; the terrain stays
  editable meanwhile and a height change before completion discards the
  result.

## Requirements

### U1 The solver (`erhe::terrain`)

- U1.1 Input: a grid of densities over a rectangle; output: the map's
  displacement per grid point, the area error reached (largest and root
  mean square of log(texture area share / surface area share) over the
  triangles) and the iteration counts per level. No editor type.
- U1.2 Coarse to fine as in "The method"; double precision for u; the same
  input gives the same output bit for bit on one machine.
- U1.3 The map has no folded triangle, keeps the four corners and maps
  each side to itself.
- U1.4 A tolerance and an iteration limit per level are parameters; the
  result reports whether the tolerance was reached.
- U1.5 The solver takes a cancel request between iterations.

### U2 The data

- U2.1 `Region` optionally holds the displacements; `build_chunk_mesh()`
  writes texcoord 0 as the planar coordinate plus the displacement, in
  units of regions, for grid, skirt and placeholder vertices.
- U2.2 Storage, undo of strokes and regions, Upsample and Downsample carry
  the displacements.

### U3 The operation

- U3.1 Generate Texture Coordinates: computes the density from the
  heights, runs the solver (Q6), and applies the result as one undo step
  that rebuilds every chunk; Clear Texture Coordinates removes the
  displacements, one undo step.
- U3.2 Properties: the two buttons, progress and cancel, the area error of
  the stored coordinates, and the out of date state (Q5). MCP: a tool for
  each, and `terrain_get` reports the state and the area error.

### U4 Drawing

- U4.1 The layer materials sample at texcoord 0 scaled to metres (Q3);
  a terrain without displacements draws as before, image for image.

### U5 Verification

- U5.1 `erhe_terrain_tests`: a flat and a uniformly tilted field give zero
  displacement; a field that varies along one axis only gives the closed
  form (the normalized arc length along that axis); a noise field reaches
  the tolerance, without a folded triangle, corners and sides kept; each
  finer level starts under a stated multiple of the tolerance; the result
  is the same for the same input.
- U5.2 The time and iteration counts for 256, 1024 and 4096 samples per
  side, written into `doc/erhe/terrain.md`.
- U5.3 `scripts/terrain_verify.py --only-uv`: generate on a noise terrain
  over MCP, the reported area error under the tolerance where the planar
  one is far above it, checker images before and after (cells on slopes
  shrink in the plan view), undo, redo, clear, save and reload, cancel,
  the out of date state after a stroke, no error in the log.

## Build order

1. U1 with U5.1 and U5.2: the solver alone, and the choice of iteration.
2. U2: the data, the chunk build, storage, resample.
3. U3 with U5.3: the operation, Properties and MCP.
4. U4: the layer materials.

Each step: an Opus coder and a review of the diff; a step runs its own
checks only.

## Later

- An update of the map near a stroke only.
- A stored grid coarser than the samples, 16-bit displacements.
- A weight on the density (more texture area where the camera goes).
