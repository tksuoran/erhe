# Terrain: area preserving texture coordinates

Status: in progress

The plan for an operation that generates texture coordinates for a terrain
in which every part of the surface gets texture area in proportion to its
surface area, by optimal transport (the Monge-Ampere equation), solved from
a low resolution version of the height field toward the full resolution. It
extends `doc/editor/terrain.md` and `doc/erhe/terrain.md`.

This document states the rulings, where the code stands, the method, the
requirements (U-numbers) and the build order. Step 1, the solver, is built
(`doc/erhe/terrain.md` "Area transport"); step 2, the data, is built
(`doc/erhe/terrain.md` "Texture displacements", `doc/editor/terrain.md`
"Texture coordinates"); step 3, the background operation with Properties
and MCP, is built (`doc/editor/terrain.md` "Texture coordinates",
"Properties", "MCP"); step 4, the texture source of the palette materials,
is built (`doc/editor/terrain.md` "Surface materials", "Properties");
their review and the user test are next. Increment 2 step 1, the isotropic
map, is built (`doc/erhe/terrain.md` "Isotropic map"); increment 2 step 2,
the method as a choice of the generate, is built (`doc/editor/terrain.md`
"Texture coordinates", "Properties", "MCP"); their review and the user test
of the two methods are next.

## Rulings

User, 2026-11-29: "make a plan to add operation which generates of area
preserving texture coordinates for terrain regions, based ons Optimal
transport / Monge-Ampere - start with low resolution version of
heighfield, iterate, move towards full resolution."

User, 2026-11-29, on the questions of the first version of this plan:

- R1 One map for the whole terrain, over its bounding rectangle of
  regions and in units of regions: texture coordinates are continuous over
  region borders and texture density is the same everywhere; a region with
  much relief covers more than one unit and a flat one less.
- R2 A region that is not allocated inside the bounding rectangle counts
  as flat (density 1).
- R3 The Terrain Checker reads the coordinates, as today. "Later we will
  use it for terrain material texture sampling": step 4 below.
- R4 "We start with 2 x float per sample (future work: see if we can use
  scaled unorm16 - depends on content)": two 32-bit floats of displacement
  per sample in the region, present only after the operation ran.
- R5 After the heights change, the coordinates stay as generated (still a
  valid map, no longer area preserving where the heights changed), the
  Properties row says they are out of date, and the user runs the
  operation again. Upsample and Downsample resample the displacements with
  the heights.
- R6 The operation runs as a background task with progress and cancel and
  is applied as one undo step when it completes; the terrain stays
  editable meanwhile and a height change before completion discards the
  result.

User, 2026-11-29, step 4:

- R7 "Wire the terrain texcoord into the terrain shader so that we can
  sample textures using it as texcoord source - as a new option for UV0,
  UV1, World XZ etc."

User, 2026-11-29, on step 3's test: "The Terrain texture coord generation
can fail with folds - Can make make the generation always pass, add some
sort of relaxation for / near folds?" Built: the solver keeps every
triangle over a floor and never returns a fold; a fold came from the
prolongation of an odd grid side, which now covers the side exactly; a
relaxation near the folds, with a scale toward the identity as the last
resort, is the guarantee (`doc/erhe/terrain.md` "Relaxation"). The
generate job has no `failed` outcome.

## Where the code stands

- Texcoord 0 of a chunk vertex is the terrain UV of its sample, the local
  (x, z) in region sizes, continuous over region borders
  (`doc/erhe/terrain.md` "Chunk meshes"). Without generated coordinates it
  is a planar projection: a slope of angle a gets 1 / cos(a) times the
  surface area per texture area of flat ground.
- The Terrain Checker debug view reads texcoord 0. The palette's layer
  materials sample at the terrain's texture source: World XZ (the world
  position, the same planar projection) by default, or Terrain UV,
  texcoord 0 in metres (`doc/editor/terrain.md` "Surface materials").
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
  test terrains in less time. Choice: the damped Newton iteration; both
  reach the same map, Newton in 2 to 9 iterations per level where the fixed
  point needs 6 to 50, and in less time on the noise fields
  (`doc/erhe/terrain.md` "Area transport" has the measurements). A defect
  correction of the targets follows the solve of each level.
- Result: per sample the texture coordinate phi(sample position), stored
  as its displacement from the planar coordinate, so a terrain without the
  data is one with zero displacement.

## Requirements

### U1 The solver (`erhe::terrain`)

- U1.1 Input: a grid of densities over a rectangle; output: the map's
  displacement per grid point, the area error reached (largest and root
  mean square of log(texture area share / surface area share) over the
  triangles) and the iteration counts per level. No editor type.
- U1.2 Coarse to fine as in "The method"; double precision for u; the same
  input gives the same output bit for bit on one machine.
- U1.3 The map has no folded triangle (none under the floor of
  `doc/erhe/terrain.md` "Relaxation", for any valid density grid), keeps the
  four corners and maps each side to itself.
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
  heights, runs the solver (R6), and applies the result as one undo step
  that rebuilds every chunk; Clear Texture Coordinates removes the
  displacements, one undo step.
- U3.2 Properties: the two buttons, progress and cancel, the area error of
  the stored coordinates, and the out of date state (R5). MCP: a tool for
  each, and `terrain_get` reports the state and the area error.

### U4 Verification

- U4.1 `erhe_terrain_tests`: a flat and a uniformly tilted field give zero
  displacement; a field that varies along one axis only gives the closed
  form (the normalized arc length along that axis); a noise field reaches
  the tolerance, without a folded triangle, corners and sides kept; each
  finer level starts under a stated multiple of the tolerance; the result
  is the same for the same input.
- U4.2 The time and iteration counts for 256, 1024 and 4096 samples per
  side, written into `doc/erhe/terrain.md`.
- U4.3 `scripts/terrain_verify.py --only-uv`: generate on a noise terrain
  over MCP, the reported area error under the tolerance where the planar
  one is far above it, checker images before and after (cells on slopes
  shrink in the plan view), undo, redo, clear, save and reload, cancel,
  the out of date state after a stroke, no error in the log.

## Build order

1. U1 with U4.1 and U4.2: the solver alone, and the choice of iteration.
   Built; U4.2 measured up to 256 samples per side, 1024 and 4096 not yet.
   The default tolerance is 0.1: the triangle error has a floor of 0.2 to
   0.4 where the density varies at the sample scale.
2. U2: the data, the chunk build, storage, resample
   (after `doc/plans/terrain_resample.md` is built). Built, with a
   synchronous MCP generate and clear for its checks
   (`scripts/terrain_verify.py --only-uv`); "State of step 2".
3. U3 with U4.3: the operation, Properties and MCP. Built; "State of
   step 3".
4. R7: the texture source of the palette materials. Built; "State of
   step 4".

Each step: an Opus coder and a review of the diff; a step runs its own
checks only.

## State of step 2

Built; the review is next. Where the requirements were silent the coder
chose, each written into the document that holds the behavior:

- Presence is per terrain (the record in `Terrain_data`), every region
  holding displacements exactly then; a region's presence is fixed at
  construction and `insert_region()` verifies it; an added region gets zero
  displacements.
- The stored unit is region units, which a resample keeps and the chunk
  build adds as is; the solver's sample spacings are divided by the region
  size once, in `make_texture_displacements()`.
- Applying and clearing are one swap (`swap_texture_displacements()`), the
  operation keeping the other side, so undo is bit for bit with no copy.
- The record (freshness, the solver's largest and rms error) lives in
  `Terrain_data`, so a resample's swap carries it; the height change sites
  (stroke and region operations) mark it out of date at each execute and
  their undo restores the replaced freshness; a resample sets it out of
  date in the new data.
- Storage: a `terrain_texcoord` item per region (asset store kind 13) and
  the record in the terrain meta; a third dirty set; the meta without the
  record and items present (a build without the kind) opens without
  coordinates with a warning, and the next save removes the items.
- The MCP tools `terrain_generate_texture_coordinates` and
  `terrain_clear_texture_coordinates` run the solve synchronously; step 3
  moves it to a background task and adds Properties, keeping the tool names
  and `Terrain_texture_coordinates_operation`.

## State of step 3

Built; the review is next, then the user test. Where the requirements were
silent the coder chose, each written into `doc/editor/terrain.md` "Texture
coordinates":

- The job follows `Kit_thumbnails`: a shared job object, one task on the
  background executor, a mutex for the shared members, the result taken on
  the main thread through `Scene_commit_queue` (no per-frame poll), a
  `Background_work_owner`.
- The snapshot is the density, made on the main thread at the start; the
  discard rule is a height serial of the terrain, checked at the commit and
  again at the operation's first execute.
- A second generate while a job runs is refused with the reason; a clear
  while a job runs is applied.
- The MCP generate starts the job and returns; a caller reads
  `terrain_get` `texture_coordinates_job`; no synchronous form stays. The
  `hold` argument and `terrain_release_texture_coordinates_hold` are the
  test hook that keeps a job running for the cancel, discard, close and
  exit checks.
- The Properties window exposes no solver parameter; MCP takes the
  tolerance and the iteration limit.
- A solve estimated above 2 GiB (160 bytes per cell) is refused.
- The Properties rows' texts are not readable over MCP (text runs are not
  recorded items); the verify script drives the buttons by label and keeps
  a screenshot of the rows.

## State of step 4

- A new texgen mode `terrain_uv` ("Terrain UV"): texcoord 0 times the
  material's terrain UV scale, which the terrain sets to its region size in
  metres (`doc/erhe/primitive.md` "Texgen modes"). The layer mix samples
  each layer at the layered material's own base color texgen mode
  (`doc/erhe/shader_variants.md` "Layer materials"); World XZ draws as
  before.
- The chunk texcoords became continuous over region borders (region (i, j)
  spans i .. i + 1): with the region UV restarting at 0 in each region, a
  texture whose tile does not divide the region size would draw a seam
  along every region border under the terrain UV. The checker draws as
  before (n even).
- The terrain owns the choice: the Texture Source field of its surface look
  (`Terrain_surface_operation`, the Properties row, the terrain meta,
  `terrain_get` and `terrain_set_surface`).
- `scripts/terrain_verify.py --only-uv` draws a textured palette at World
  XZ, at the terrain UV without and with generated coordinates, and checks
  equality, the absence of seams, undo, redo, storage and an old container.

## User test

Windowed build, a new scene (File > New Scene or the Create window).

1. Create window > Nodes > Terrain: Fill Noise, Amplitude 16 m, Feature
   Size 80 m, Region Count 2 x 2, Region Size 128; Create Terrain.
2. Select the terrain; in Properties open the Terrain group. The Texture
   Coordinates row reads "none: the planar terrain UV", Generate is
   enabled, Clear disabled with "Clear: no generated texture coordinates".
3. Turn on the Terrain Checker shader debug view of the viewport (the
   shader debug combo of the viewport toolbar, which reads None) and look down
   at the terrain from above: the planar checker has square cells in the
   plan view, and the cell edges run straight along the region borders.
4. Click Generate. The Texture Job row shows the progress bar with the
   level and iteration and a Cancel button for a moment, then "last
   generate applied: 16 chunks rebuilt". The Texture Coordinates row reads
   "current, area error ..." with both numbers well under the planar ones.
   In the checker view, cells on slopes shrink in the plan view and cells
   on flat ground grow; no line of cell edges follows a region or chunk
   border. Edit > Undo returns the planar checker, Redo the generated one.
5. Sculpt a raise stroke with the Terrain tool: the row reads "out of date
   (the heights changed since)", the checker keeps its look; undo the
   stroke and it reads "current" again.
6. Click Generate and, while the bar shows, sculpt a stroke: the job row
   reads "last generate discarded: the heights or the regions ... changed
   while the solve ran" (on a small terrain the solve may finish before the
   stroke; a terrain of 4 x 4 regions of 256 takes long enough).
7. Click Generate and then Cancel while the bar shows: "last generate
   cancelled: cancelled by the user", the coordinates as before.
8. Save the scene, close it, open it: the row reads as before the save and
   the checker shows the generated coordinates. Click Clear: the planar
   checker returns as one undo entry.
9. Start a Generate on the large terrain of step 6 and close the scene, and
   again and exit the editor while the bar shows: no crash, no error in
   `logs/log.txt`.
10. On a terrain with generated coordinates, give the palette a material
    with a base color texture (Material properties: a texture, Wrap Repeat,
    UV Scale 0.1) and turn the Shader Debug back to None. The Terrain
    group's Texture Source row reads World XZ: the texture tiles evenly in
    the plan view, stretched on slopes. Pick Terrain UV: on slopes the
    texture keeps its size along the surface, on flat ground it grows; no
    line follows a region or chunk border. Edit > Undo returns World XZ.
    On a terrain without generated coordinates the two sources draw the
    same texture at the same size, shifted by the terrain's position. Save, close and open the scene: the row keeps Terrain UV.
11. The two methods (increment 2). On the terrain of step 1, in the Texture
    Coordinates row, the Method combo reads Isotropic and the Isotropy
    slider 0.30. Click Generate: the row reads "current, Isotropic" and
    three lines of figures, each largest / rms with the planar map's in
    parentheses: area error, anisotropy, and flat anisotropy (weighted by
    the flatness, the figure the isotropic map lowers). Pick Area Transport
    (the slider hides) and Generate: the area error falls further, the
    anisotropy stays near the planar one. Edit > Undo returns the
    isotropic record and figures, Redo the transport ones.
12. Compare the two in the Terrain Checker view from above and from a
    low angle: on a slope the transport map's cells are long along the
    fall line as the planar ones; the isotropic map's cells stay square on
    slopes and on flat ground, and stretch only near peaks, pits and bends
    of a cliff line. Then with a textured palette at Texture Source
    Terrain UV (step 10): the texture keeps its shape on slopes under the
    isotropic map and stretches along them under the transport map.
13. Isotropic with the slider at 0, then at 2, Generate each: at 0 the
    figures approach the transport map's area error with more anisotropy;
    at 2 the flat anisotropy is lowest and the area error highest. Save,
    close and open the scene: the row reads the same method and figures.

## Increment 2: isotropy where the surface is not curved

User, 2026-11-29: "Even when the texture coordinate generation succeeds,
the resulting coordnates can be quite anisotropic." and "Add first pass
which computes local curvature and then our goal would be to do something
like option 2 but: We want to 1) focus getting better isotropy where
surface is not curved (planar, either horizontal or wall/cliff -like) -
2) allow more anisotropy where surface is curved."

Why the map of increment 1 is anisotropic: it starts from the planar
projection, which stretches a slope along its fall line by 1 / cos(slope),
and optimal transport moves area by the least displacement without
reducing that stretch; and it maps the terrain's rectangle onto the same
rectangle, which leaves no room to give a slope its true length.

The method (step 1 below is built; `doc/erhe/terrain.md` "Isotropic map"
states it as built):

- Pass 1, curvature: the Gaussian curvature of the drawn surface per
  sample (the angle defect, 2 pi less the sum of the triangle angles at
  the sample, over the sample's share of the surface area), smoothed over
  a stated radius. Gaussian curvature is the measure of what cannot be
  flattened: a plane, horizontal or a wall, and a straight crease between
  two planes (the foot or the rim of a straight cliff) have none and
  unfold without stretch; a cliff line that bends in plan, a peak, a pit
  and a saddle have it. The flatness weight of a sample falls from 1
  where the curvature is zero toward a floor where it is large.
- Pass 2, the map: two coordinates per sample, minimizing over the
  triangles, each measured against its true shape in space, an area term
  (texture area against surface area, weighted everywhere) plus an
  isotropy term (the ratio of the two stretches, weighted by the flatness
  of pass 1) plus a barrier that grows without bound as a triangle
  degenerates, so no step can fold a triangle. Where the surface is flat
  the map approaches an unfolding; the stretch a curved surface forces is
  left to the curved places.
- The domain is free: the coordinates of the terrain's border follow the
  surface, and the map is fixed only against translation and rotation
  (one corner and the direction of one side). Palette textures tile, so
  the texture domain need not be the terrain's rectangle (R1).
- Coarse to fine as in increment 1, starting on each level from the
  level below, and on the coarsest from the planar map or from increment
  1's map.

Rulings (user, 2026-11-29: "proceed with your suggestions"):

- R9 Pass 1 measures Gaussian curvature, so creases cost nothing.
- R10 Area is weighted everywhere and isotropy by flatness, one user
  value setting the balance; the result is close to area preserving, not
  exactly.
- R11 The texture domain is free.
- R12 It is a second method beside the optimal transport map, chosen per
  generate, until the two are compared on real terrains; then the weaker
  one goes.
- R13 The smoothing radius of the curvature and the weight's falloff are
  fixed defaults in metres, exposed over MCP only.

Build order of increment 2:

1. The curvature pass and the solver in `erhe::terrain`, with unit tests:
   a plane at any tilt and a straight crease unfold without stretch, a
   dome and a round mesa keep their stretch at the curved parts, no
   triangle folds on the fields that fold the optimal transport map, the
   same input gives the same output.
2. The method as a choice of the generate job, Properties and MCP, the
   area and anisotropy figures of the result, and the verify group.

### State of increment 2 step 1

Built in `erhe::terrain` with unit tests.
Where the rulings were silent the coder chose, each stated with its reason in
`doc/erhe/terrain.md` "Isotropic map":

- The input is a `Height_grid` (heights, spacing, drawn quads) made from a
  terrain by `make_height_grid()`; an undrawn quad keeps its plan shape at
  weight 0.001, so the grid is one sheet and no height of an unallocated
  sample is used.
- Pass 1 smooths the signed angle defect along the surface (3 m) and takes
  the magnitude for the flatness (turning radius 16 m, floor 0.05).
- The energy: (log s1 s2)^2 + lambda f (s1 - s2)^2 / (s1 s2) + a barrier in
  1 / s2, weighted by the true triangle area; lambda defaults to 0.3.
- Levels as increment 1's exact coverage of odd sides, each coarse level from
  the finest one with the mean edge lengths per cell; the coarsest starts
  from the planar map; a folded prolongation is scaled toward the plan.
- Projected Newton with conjugate gradients (symmetric Gauss-Seidel) and an
  exact largest unfolded step; pinning by a rigid fit onto the plan after each
  level.
- The figures of `measure_texture_map()` measure the planar, the transport and
  the isotropic map by one metric; the user's terrain compares in
  "Measured".

### State of increment 2 step 2

Built and compiled, cherry-picked without a review of the diff; the user
test is next. The verify checks of
`scripts/terrain_verify.py --only-uv` for the methods are written and not
yet run. Where the rulings were silent the coder chose, each written into
`doc/editor/terrain.md` "Texture coordinates" and "Properties":

- One job code path: the snapshot is the height grid for both methods; the
  worker makes the transport map's density from it, and each method has its
  solve step; the commit, the apply, the discard rule, cancel and the hold
  are shared.
- The isotropic map is the default method (the orchestrator's choice for the
  user to overrule).
- The stored and shown figures are `measure_texture_map()` of the map and of
  the planar map for both methods; the transport map's flatness uses the
  default curvature parameters. A record from an older container reads as
  the transport method with unknown anisotropy and planar figures.
- The method and the isotropy weight are Properties window members for the
  session (as the Create window's terrain form); the slider spans 0 .. 2.
- MCP takes each method's own tolerance and iteration limit; the isotropic
  arguments with the transport method are refused.
- A steep tilted plane is not in the verify group: no cheap way to make one.

## Later

- Displacements as scaled unorm16 (R4; depends on the content's range), a
  stored grid coarser than the samples.
- An update of the map near a stroke only.
- A weight on the density (more texture area where the camera goes).
