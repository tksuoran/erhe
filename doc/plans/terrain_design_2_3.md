# Terrain: design and build order of increments 2 and 3

Status: in progress

The design of increments 2 (building on the terrain) and 3 (surface
materials) of `doc/plans/terrain.md` (T-numbers, rulings G1 - G12), on top
of the minimum viable product (`doc/plans/terrain_design.md`, D1 - D10;
as built: `doc/erhe/terrain.md`, `doc/editor/terrain.md`). Where a
requirement's open point is not ruled, the design follows the proposal
stated there; the choices this design adds are listed in "For the user to
rule on".

E-labels are cited from the code and the briefs and keep their meaning.

## Increment 2: building on the terrain

### E1 Ray query (T7.2)

- `erhe::terrain` gains a ray intersection over the heights: the ray is
  walked through the quads it crosses in (x, z) and tested against the two
  triangles each quad is drawn with, so a ray hit, a height query and the
  level 0 chunk mesh agree. It returns the nearest front or back hit with
  its distance, position and normal, and takes local positions.
- `Terrain` wraps it for world rays; MCP `terrain_raycast` takes a world
  origin and direction and replies with the hit or "no hit".

### E2 Collision (T6.1, T6.2)

- Every chunk is one static body of the scene's physics world: a triangle
  mesh shape (`ICollision_shape::create_mesh_shape_shared`) built from the
  chunk's vertices and the index list of the terrain's collision level,
  without the skirt triangles, set on the chunk node through
  `Node_physics_system`. Per chunk bodies keep a stroke's collision cost
  to the chunks it changed; the shape API is the one both backends
  implement (G6).
- The collision level is a per terrain setting, 0 (the sample grid,
  default) to 4, edited in Properties and with `terrain_set_surface`,
  stored in the terrain's record.
- The bodies follow the heights when a stroke ends, and on every other
  height change (an operation's execute and undo, a region add and
  remove): the chunks rebuilt since the last collision build get a new
  shape. During a stroke the collision surface is the one of the stroke's
  start.
- Chunk nodes stay `session_only` parts: no physics attachment of a
  terrain reaches the scene file, and the body tools keep refusing the
  parts.
- `terrain_get` reports the number of collision bodies; the time of the
  collision build is logged, and measured at open and at a stroke's end.

### E3 Content on the terrain (T8.1)

- Kit pieces land on the terrain (built with the minimum viable product).
- Shapes placed by the brush tool outside kit mode land on the terrain
  surface under the pointer, oriented by the surface normal as on a mesh.
- The foliage paint tool paints, erases and undoes on a terrain. What it
  places is scene content of the scene's own file and never a child of a
  terrain part: foliage painted on a terrain is hosted as foliage with no
  support mesh is, in world space, and stays where it is when chunks are
  rebuilt. Following a sculpted height is future work
  (`doc/plans/terrain.md` "Later").

### E4 Navigation input (T8.2)

The navigation mesh build admits the chunk meshes of terrains as walkable
input although they are `session_only`, reading the resident triangle soup
of each chunk's level 0 without its skirts.

## Increment 3: surface materials

### E5 Palette (T5.1)

- A terrain has a palette of up to 8 surface materials. A palette entry
  is a material of the scene's material library. The texture scale of an
  entry is the UV scale of the material's own base color texture
  transform, applied to the terrain's world (x, z) in metres.
- An empty palette draws the terrain as the minimum viable product does
  (the vertex color ramp).
- The palette is edited in Properties (one material reference row per
  entry: drop, pick, clear) and with MCP `terrain_set_palette`; each edit
  is one undoable operation. Removing an entry that samples use leaves
  those samples drawn by the rule (E7).
- The palette holds its materials as scene-hosted references
  (`doc/editor/coding_rules.md`), and is stored in the terrain's record
  the way the scene's other features persist a material reference (by
  material name; the scene file writes every palette material, also one no
  mesh uses); an entry whose material is not found at open is reported and
  left empty. The palette is scene content like a mesh's material: a
  palette material deleted from the library keeps its entry and the look,
  and the scene file still writes it.

### E6 Surface map (T5.2)

- `erhe::terrain` regions gain a surface map beside the height map: per
  sample a base entry, an overlay entry, a blend of 0 .. 255 from base to
  overlay, and a painted flag (the model of Terrain3D's control map, G5).
  A sample that is not painted is covered by the rule (E7).
- Brush operations on the surface map, with the dab of D4:
  - `paint`: samples inside the brush whose weight passes one half get
    the selected entry as base with blend 0, and become painted.
  - `spray`: samples inside the brush get the selected entry as overlay
    and their blend raised by strength, weight and time; a blend that
    reaches full makes the overlay the base. Spraying the base lowers the
    blend. Spraying a third entry first fades the lesser of base and
    overlay out (swapping the two, same look, when the overlay's share is
    the larger), then fades the sprayed entry in, so the look never jumps.
    An unpainted sample starts from the rule's two largest entries at
    their relative shares. The blend rises by a dithered whole number of
    units per dab (seeded by the sample and the dab's number in its
    stroke), so weak sprays keep their rate.
  - `unpaint`: samples whose weight passes one half lose the painted flag
    and become zero.
- The surface map is allocated with its region (4 bytes per sample, as
  much as the heights).
- A surface stroke is one undo step with the tile record of D4, holding
  surface samples instead of heights. It is the live edit of a height
  stroke (the same stroke class over the two layers); its dabs rebuild the
  chunk meshes holding the changed samples and no collision body.
- The surface map is stored one item per painted region beside the
  region's heights, written when the session changed it (a dirty set of its
  own, so a height stroke writes no surface item and a surface stroke no
  height item), in the save's transaction (T9.3); a map that became all
  unpainted loses its item. A container without surface items opens as all
  samples unpainted. A region whose surface item does not read is an unread
  region, as one whose heights do not read: the container is unreadable for
  the session and its saves are refused. The surface block has its own magic and version, so the
  height block is unchanged; unknown flag bits, entries of 8 or more and
  samples the dabs never write (unpainted not zero, blend 255, blend 0
  with another overlay, the base as overlay with a blend) are rejected.

### E7 Rule (T5.3)

The rule is the ramp of the minimum viable product with palette entries
in place of colors: three entries the terrain names (flat, steep, snow),
mixed by slope between 25 and 45 degrees and by the snow height over
10 m. A rule entry that is not set draws as palette entry 0.

### E8 Drawing (T5.4)

- With a palette, the chunk builder writes per vertex the weights of the
  8 palette entries (two 4-channel unorm8 custom attributes): a painted
  sample gives `1 - blend` to its base and `blend` to its overlay, a rule
  sample the rule's mix. The triangle interpolates the weights, which is
  the linear mix of T5.4; the vertex color is white.
- `erhe::primitive::Material` gains a list of layer materials (generic:
  up to 8 materials mixed by vertex weights). The terrain's own material
  lists the palette's materials. The material record names the layer
  materials' record indices, and the material set keeps a layer material
  and its textures resident while the layered material is drawn.
- `standard.frag`, under a new shader variant derived from "the material
  has layers and the mesh has the weight attributes": the shading inputs
  are the weighted sum over the layers of base color (factor times the
  base color texture sampled at the world (x, z) UV of E5), roughness and
  metallic; the lighting, shadows and the debug modes run once on the
  mix. The other texture slots of a layer material (normal, occlusion,
  emissive) are not read.
- The Terrain Checker debug mode keeps reading the terrain material's
  own record.
- The layer list is runtime state of the material, not a registered
  property; the material set makes a layer material a member while a
  layered one is (its record and textures written), and the record names
  the layers' slots, 0xffffffff for an empty entry, which contributes the
  layered material's own factors. The chunk builder gives the painted share
  of an empty entry the rule's weights (E5), so only a rule entry naming an
  empty entry draws the layered material's own factors.

### E9 Tool and MCP (T11.1)

- The terrain tool's operation list gains paint, spray and unpaint, with
  the selected palette entry in Tool Properties (a list of the entries of
  the terrain the brush was last on, by material name). The brush, the radius
  binding, the stroke as a live edit, Escape and the right drag rules are
  those of the sculpt operations; a right drag strokes nothing for the
  surface operations. Paint and spray need a palette entry that holds a
  material: otherwise Tool Properties says why and a press begins no stroke.
  Spray strength is in full blends per second, 0.01 .. 10, default 1; paint
  and unpaint take none. An open stroke keeps its layer and keeps its entry
  when the newly selected one holds no material.
- `terrain_stroke` takes the surface operations and a palette entry;
  `terrain_get` reports the palette, the rule entries, a hash of the
  surface maps and the painted sample count; `terrain_get_height` adds the
  entry weights at the position.

## Build order

One step is one commit and one coder brief
(`doc/agents/orchestration_harness.md`); each diff is reviewed before the
commit. A step is checked with its own test cases and verify group only;
the whole suites, the validation run and the measurements at working size
run once, after both increments are built and the user has tested them
(`AGENTS.md` "When to run the slow test suites"). A done step is removed
from this list and what it built is described in `doc/erhe/terrain.md`
and `doc/editor/terrain.md`.

7. Final pass: the whole suites, the validation run, collision and
   surface measurements at the working size of T1.4, the Box3D build. It
   runs after `doc/plans/terrain_height_blend.md` is built and tested by
   the user, once for both (user, 2026-11-29).

What no step has checked, for the final pass to cover:

- The Vulkan validation run with a palette, painting and height blending
  on (the shader, the layer weight vertex format and the material record
  changed without one).
- The Box3D build: `IRigid_body::get_world_bounds()` and
  `IWorld::activate_bodies_in_box()` of the Box3D backend have never been
  compiled.
- Height blending: no editor-driven check exists (H6.2 of
  `doc/plans/terrain_height_blend.md`), the store round trip of its three
  settings and the one-undo-entry-per-edit of its Properties rows have not
  been run, and the last slider rework (the preview writes the material
  only) has not been reviewed. A toggle of the layer height blend switch
  re-registering the draw identity has no test.
- The Properties palette rows, rule combos and the Tool Properties widgets
  during an open stroke: the headless layout shows none of them, so they
  were never driven.
- The ID renderer's hover normal on a chunk
  (`Scene_view::get_raytrace_normal()`): headless ID queries return no
  id, so it needs a windowed run with `id_renderer.enabled`.
- Changes made after their last review: the collision lift rule (a body
  rises only when the new surface is above its underside) and the wake
  area grown by one collision cell, the navigation job's
  `ERHE_VERIFY(chunk != nullptr)`, the Properties palette candidates
  copied under the library lock, the pixel width leaving fading layers
  out.
- `scripts/terrain_verify.py --only-save` once stopped on a 10 s
  `list_scenes` timeout after `load_scene` and passed on the rerun; watch
  for it.
- Known limits to state or fix: a stack of bodies taller than a rise is
  lifted only as far as the new surface reaches; a body on a platform
  above a stroke is woken though not moved; undoing a region add leaves a
  navigation mesh stale; the open of a 1024 x 1024 sample terrain takes
  about 2.2 s on the main thread (1.7 s chunks, 0.46 s collision bodies).

## State on 2026-11-29

The handoff of the session of 2026-11-29: what is on `main` (unpushed),
who has looked at it, what is open. Each feature's own state is in its
plan.

Tested windowed by the user and accepted:

- Increments 2 and 3, and height blending with per material heights
  (since replaced by the shared height map).
- Edge lines on terrain (`doc/plans/terrain_edge_lines.md`).
- The crease shadow lines: a preset combination removes them
  (`doc/plans/open_items.md` "Rendering features").

Built, each diff reviewed by the orchestrator or a reviewer and run in a
worktree at its own checks; the user's windowed test is open:

- The edge line depth bias and ribbon depth, every mesh
  (`doc/erhe/scene_renderer.md` "Edge line depth").
- Upsample and Downsample (`doc/plans/terrain_resample.md`).
- Generated texture coordinates by the area transport map, the background
  job, the fold fix (`doc/plans/terrain_area_preserving_uv.md`).
- The Terrain UV texture source (the same plan, step 4).
- One shared height map per terrain, palette order blend
  (`doc/plans/terrain_height_blend.md` R6 - R8).
- The isotropic map solver, library only (the same plan as the texture
  coordinates, increment 2 step 1).
- The brush shape (Sphere, the default, or Circle) with the sphere drawn
  at the cursor, and Smudge and Material Smudge carrying a brush-sized
  patch of samples with the "Anchor Smudge Patch to Samples" option
  (`doc/editor/terrain.md` "Terrain tool", `doc/erhe/terrain.md`
  "Smudge"). `--only-sculpt` passes in the worktree; the cursor drawing
  has not been looked at.

Built on the user's instruction "skip testing, I'll test myself": the
editor compiles (the merged `main` was built once in the headless tree),
unit tests ran where the change has them, no editor run, no verify group,
and the commits were cherry-picked without a review of the diff:

- Three shader debug modes: Terrain Height Map, Terrain Layer Weights,
  Terrain Layer Blend Weights (`doc/erhe/shader_variants.md` "Terrain
  layer debug modes"). Their shader code has never been compiled.
- A scene save keeps every library texture and material
  (`doc/editor/scene_serialization.md`).
- The Terrain tool: an operation and a palette entry per mouse button;
  Smudge, Material Smooth, Material Smudge (`doc/editor/terrain.md`
  "Terrain tool").
- The isotropic map as a method of Generate Texture Coordinates, the
  default (`doc/plans/terrain_area_preserving_uv.md` increment 2 step 2).

Choices the orchestrator made that the user has not ruled on:

- Height blend order: a later palette entry shows first where the height
  map is low (`doc/plans/terrain_height_blend.md`); the polarity is one
  function.
- The isotropic map is the default method and its balance defaults to
  0.3; the method and the balance are remembered for the session only.
- The area error floor of the area transport map on rough terrain
  (largest 0.2 to 0.4 per triangle) is accepted or measured over small
  neighbourhoods instead.
- A solve estimated above 2 GiB is refused: a 4096 x 4096 terrain with
  either method, smaller ones with the isotropic method (560 bytes per
  sample).
- Smudge pushes at a fixed 10 per second; Material Smooth and Material
  Smudge read Spray Strength.
- Upsample subdivides the drawn triangles; Downsample keeps every second
  sample (`doc/plans/terrain_resample.md` C1 - C3).
- The sphere's centre is the terrain under the brush centre at each dab;
  the single carried value of the smudges is removed, not kept as a
  mode; a smudge's pickup covers the whole patch square; MCP
  `terrain_stroke` defaults to the sphere.

For the final pass, besides the list under "Build order":

- Nothing was run on `main` after the cherry-picks; every verify group
  and unit test of the list above ran in a worktree at the commit's own
  state, or not at all.
- Verify checks written and never run: the three debug modes
  (`--only-surface`), the right button's own operation and entry and the
  three new operations (`--only-sculpt`, `--only-surface`), the generate
  methods (`--only-uv`); their numeric thresholds are estimates.
- `--only-regions` after the Method combo and the Isotropy slider went
  into the Texture Coordinates row.
- `--only-surface` fails 5 of 79 checks (worktree run of 2026-11-29),
  none about the brush shape or the smudges: a scene saved after a
  palette material was deleted reopens with "palette entry 2 names
  material 'Surface Snow', which the scene does not have" (3 checks and
  the log check), and "material smooth blends the boundary on both
  sides" (entry 3 at sample -39 falls below one half after 30 dabs).
- The layered shader variant compile test with the three debug modes.
- The Vulkan validation run with edge lines on (the indexed ribbon
  variants), with the Terrain UV source, with a height map, and with each
  debug mode.
- Solver times and memory above 256 samples per side, both methods; the
  frame time of height blending (H4.4) and of the edge line vertex shader.
- The skinned and wind variants of the edge line shader with the new
  depth code: compiled at start-up, drawn by no test.
- `terrain_generate_texture_coordinates` does not report the relaxed cell
  counts of the area transport solver.
- A USD save drops library textures no material slot names
  (`doc/plans/open_items.md`); a texture without retained source bytes (a
  texture graph bake) is dropped by a glTF save with a warning.

## User test

Everything of increments 2 and 3 to look at by hand, windowed, before the
final pass.

- E1, the ray query (no user interface): with a terrain in the scene, MCP
  `terrain_raycast` (`scripts/mcp_call.py`) with a ray straight down meets
  the surface at the height `terrain_get_height` reports and where the
  Terrain tool's brush circle lies; a ray from below reports `face` back; a
  ray beside the terrain, or over a region removed in the Properties grid,
  reports no hit; after the terrain is moved with the transform tool, the
  same world ray follows it.
- E2, collision: with physics on (the Physics window), drop a dynamic box
  (Create, a box with a dynamic body) on the terrain: it rests on the
  surface; sculpt the ground under it lower and release: it falls onto the
  new surface at the release, not during the stroke; undo pushes it back
  up. Remove a region in the Properties grid under a resting box: it
  falls. Move the terrain with the transform tool: dropped boxes land on
  it where it is. Change Collision Level in Properties: bodies on the
  terrain keep resting (within the coarser level's error on slopes).
- E3, content on the terrain: with a palette brush chosen in the Brush tool
  (not kit mode), hover the flat terrain, a sculpted plateau's top and its
  slope: the preview sits on the surface under the pointer, tilted onto the
  slope; a click places it there, under the scene root. Paint foliage with
  the Foliage Paint tool on the terrain: the items stand on the surface and
  are listed at the scene root in the Scene Hierarchy, not under the
  terrain; a sculpt stroke beside them leaves them in place; the erase
  stroke removes them and undo brings them back; Save Scene, close and open
  the file: the foliage is there.
- E4, navigation: mark a node standing on the terrain as the navigation
  seed and build the navigation mesh (Mesh > Build Navigation Mesh): the
  visualization covers the terrain; sculpt a steep plateau, build again:
  its wall has no polygons, its top is drawn unreachable (magenta) and the
  ground around it reachable (green).

- E5, E7, E8, palette and rule: make three materials of distinct colors
  (Create > Material) and, for one, a base color texture with a UV scale;
  select a terrain with a sculpted plateau and a peak above the snow height:
  in Properties drop the materials onto Palette rows 0, 1 and 2 (the first
  one turns the terrain into entry 0's material), pick Flat 0, Steep 1, Snow 2
  in Surface Rule: flat ground, slopes and the snow area take the materials,
  blended over the slope band and the 10 m below the snow height, the
  textured one tiling in world metres by its UV scale; change row 0 to
  another material: the ground changes at once; undo and redo each edit;
  clear every row: the terrain draws the height and slope color ramp again;
  Terrain Checker still draws the checker; delete a palette material from
  the library: its row and its area stay as they are, and undo of the delete
  lists it in the library again; Save Scene, close and open: the palette and the rule
  are there.
- E6, E9, painting: with that palette, pick the Terrain tool and in Tool
  Properties choose Paint and a Palette Entry (the combo lists the hovered
  terrain's entries by material name): a left drag paints the entry under
  the brush circle, the release is one undo entry, undo and redo take it off
  and put it back; Escape during a drag takes the paint of that drag off;
  Spray with a low Spray Strength fades the entry in over a few seconds of
  holding, a second drag further; Unpaint returns the ground to the rule's
  look; a right drag with a surface operation does nothing (the camera stays);
  choose an empty entry: Tool Properties says it holds no material and a drag
  paints nothing; a sculpt stroke across painted ground keeps the paint on
  the new shape; a box resting on the terrain stays asleep while painting
  under it; clear the painted entry's row in Properties: that ground takes
  the rule's look, undo brings the paint back; remove a painted region in the
  grid and undo: the paint is back; Save Scene, close and open: the painting
  is there.

## For the user to rule on

- The palette holds 8 entries (T5.1 proposes 32). More entries need the
  surface map as a texture read in the fragment shader in place of vertex
  weights.
- The texture scale of a palette entry is the material's own base color
  UV scale (T5.1 proposes a scale per entry).
- A layer contributes base color, roughness and metallic; normal maps of
  palette materials are not read.
- Collision is one body per chunk, built at a stroke's end; during a
  stroke bodies rest on the surface of the stroke's start.
- Spray strength is 0.01 .. 10 full blends per second, default 1, a value of
  its own beside the sculpt strength.
- Foliage painted on a terrain is not parented to it and does not move
  with a terrain that is moved.
- A stored navigation mesh over a terrain opens stale: the saved item names
  its input meshes by uid, and the chunks are new meshes at the open. Naming
  a chunk input by the terrain's storage id and the chunk coordinate would
  keep it current.
