# Terrain: requirements

Status: proposed

Requirements for terrain in the erhe editor: a height map surface the user
imports, sculpts, textures and builds a level on, drawn with level of detail
and saved with the scene. The reference is Terrain3D
(https://github.com/TokisanGames/Terrain3D, MIT license; referred to below
as `<Terrain3D>`, record your own clone location in `memory-bank/local/`).

This is the first, rough revision: it states the terms, the high level
requirements (T-numbers) and the increments they are delivered in. Every
statement is the planner's proposal until the user rules on it; "For the
user to rule on" lists the points that shape the rest. The design and the
build order are written after the user approves the requirements. The
document extends `doc/editor/scene.md` (scene content),
`doc/editor/tools.md` (viewport tools) and `doc/editor/level_tools.md`
(placing content on surfaces).

## Terms

- Terrain: one height map surface of a scene, a function from a horizontal
  position (x, z) to a height y.
- Sample: one stored value of a terrain map. Samples lie on a square grid.
- Sample spacing: the horizontal distance between two neighbour samples, in
  metres.
- Height map: the heights of a terrain, one per sample, in metres.
- Surface map: the per sample data that picks the terrain's surface
  materials (T5).
- Region: a square block of samples that is allocated, stored and loaded as
  a unit. A terrain is a sparse grid of regions.
- Terrain brush: the circular area of a terrain tool's effect, with a
  radius, a strength and a falloff.

## What Terrain3D has

The reference's feature set, each with the requirement that takes it up or
the section that sets it aside. Documentation file names (`docs/`) are relative to `<Terrain3D>/doc`,
source file names (`src/`) to `<Terrain3D>`.

| Terrain3D | Here |
|---|---|
| Sparse grid of square regions (64 - 2048 samples), at most 32 x 32 regions; one file per region (`docs/introduction.md`) | T1, T9 |
| Height map of 32-bit float metres; one sample per vertex at the finest level; `vertex_spacing` 0.25 - 100 m (`docs/system_architecture.md`) | T1 |
| Geomorphing geometry clipmap centred on the camera, 1 - 10 levels (`src/terrain_3d_mesher.h`, `src/shaders/main.glsl`) | T3 |
| Normals computed in the fragment shader from neighbour heights, no stored normal map (`docs/shader_design.md`) | T3 |
| Control map: per sample base texture id, overlay texture id, blend, UV angle and scale, hole, navigation and autoshader bits (`docs/controlmap_format.md`) | T5, T10 |
| 32 texture sets in two texture arrays, height blending between base and overlay (`docs/texture_prep.md`) | T5 |
| Automatic texturing by slope and height ("autoshader") | T5 |
| Color map (tint) with wetness in alpha | "Later" |
| Macro variation, dual scaling, detiling, projection on steep slopes, displacement | "Later" |
| Sculpt: raise, lower, smooth, flatten, set height, slope between two points (`docs/keyboard_shortcuts.md`) | T4 |
| Paint base texture, spray overlay texture, paint autoshader | T5 |
| Brush settings: size, strength, alpha mask image, slope range filter (`src/terrain_3d_editor.cpp`) | T4 |
| Undo by region snapshots (`src/terrain_3d_editor.cpp`) | T4.5 |
| Heightmap import: EXR, r16 / raw, any image; position, scale, offset; export (`docs/import_export.md`) | T2 |
| Collision: full, or dynamic around the camera; holes apply to collision (`docs/collision.md`) | T6 |
| Queries: height, normal and ray intersection at a position (`Terrain3DData`) | T7 |
| Holes | T10 |
| Instancer: per region, per 32 m cell instance transforms drawn as multimeshes with LODs (`docs/instancer.md`) | T8 |
| Navigation: paint navigable area, bake a navigation mesh (`docs/navigation.md`) | T8 |
| World background outside the regions: none, flat, noise | "Later" |
| Region streaming, GPU sculpting, non-destructive layers, a terrain generator (the reference's own roadmap) | "Later" |

## Requirements

### T1 Terrain data

- T1.1 A terrain is scene content: an item of the scene the user creates,
  selects, names, hides and deletes like a mesh or a light, and that is
  listed in the scene's item tree.
- T1.2 A terrain holds a height map of 32-bit float metres on a square
  sample grid with a sample spacing the user sets per terrain (proposed
  range 0.25 m to 16 m, default 1 m).
- T1.3 A terrain is a sparse grid of square regions; the user adds and
  removes regions. Memory and file size follow the allocated regions.
- T1.4 Working size (proposed): a terrain of 4096 x 4096 samples is
  sculpted and drawn at the editor's normal frame rate on the desktop
  machines; a terrain of 16384 x 16384 samples opens and draws.

### T2 Import and export

- T2.1 A height map imports from an image file: 16-bit and 32-bit float EXR
  (heights in metres), 16-bit PNG and raw 16-bit (`.r16`, `.raw`) with a
  height range the user gives.
- T2.2 The import takes a position on the terrain, a height scale and a
  height offset, and allocates the regions the image covers.
- T2.3 The height map of a terrain, or of a rectangle of it, exports to
  32-bit float EXR.

### T3 Rendering

- T3.1 A terrain is drawn with level of detail that follows the camera:
  triangle size on screen stays bounded from the camera to the far edge of
  the terrain, and neighbour levels meet without cracks or popping.
- T3.2 A terrain is lit and shaded by the scene's lights like a mesh: it
  receives and casts shadows, and takes the scene's ambient and sky
  lighting.
- T3.3 A terrain draws in every viewport of the editor, in the headset
  views included, on the Vulkan backend. (The other backends:
  "For the user to rule on" Q2.)
- T3.4 Surface normals are derived from the height map at shading time.

### T4 Sculpting

- T4.1 A terrain tool with a terrain brush edits the height map under the
  pointer. The brush is drawn on the terrain surface while the tool is
  active.
- T4.2 Height operations: raise, lower, smooth, flatten to the height under
  the first click, set to a typed height.
- T4.3 Brush settings: radius, strength, falloff. The radius is set with
  shift and the wheel, as in the foliage paint tool
  (`doc/plans/foliage_paint_tool.md` G10).
- T4.4 The drawn terrain follows a stroke on the frame the stroke changes
  it.
- T4.5 One stroke is one undo step; undo and redo restore the samples the
  stroke changed.
- T4.6 A slope operation sets a linear ramp between two picked points.
- T4.7 A brush shape from an image (an alpha mask), and a slope range that
  limits where the brush applies.

### T5 Surface materials

- T5.1 A terrain has a palette of surface materials (proposed: up to 32),
  each with base color, normal and roughness textures and a texture scale.
- T5.2 The surface map states, per sample, which palette materials cover
  the terrain there and in what mix; the terrain tool paints it with a
  brush, with the same undo as T4.5.
- T5.3 The boundary between two surface materials is height blended
  (`doc/plans/detail_blend_weight.md` B3.2 is the method the editor has).
- T5.4 A rule assigns surface materials from slope and height where the
  user has not painted.

### T6 Physics

- T6.1 A terrain is a static collision surface of the scene's physics
  world: rigid bodies rest and slide on it.
- T6.2 The collision surface follows a sculpt stroke when the stroke ends.

### T7 Queries and picking

- T7.1 The pointer hits a terrain: hover, selection by click, and the
  surface ray of the placement tools (`doc/editor/level_tools.md` "Surface
  placement") all see the terrain as a surface.
- T7.2 Code and MCP read the height and the normal at a horizontal
  position, and intersect a ray with the terrain.

### T8 Content on the terrain

- T8.1 Kit pieces, brush placed shapes and the foliage paint tool place
  onto a terrain as onto a mesh surface (T7.1).
- T8.2 The navigation mesh build (`doc/editor/navigation.md`) takes the
  terrain as walkable input.
- T8.3 Content placed on a terrain follows the terrain when the height
  under it is sculpted.
- T8.4 Dense foliage (grass and the like at tens of thousands of instances
  and more) is stored per region and drawn instanced with level of detail.

### T9 Persistence

- T9.1 A terrain saves and loads with its scene, and a saved scene with a
  terrain opens with the same heights bit for bit.
- T9.2 The terrain maps are stored per region, so that a save writes the
  regions a session changed. (Where the region data lives:
  "For the user to rule on" Q3.)

### T10 Holes

- T10.1 The terrain tool marks samples as holes; a hole is absent from
  rendering, collision, picking and queries, so a cave or a tunnel mesh
  can pass through the surface.

### T11 Scripting and verification

- T11.1 Every terrain operation of the UI (create, add and remove region,
  import, export, each brush operation as a stroke given by positions,
  surface material assignment) is an MCP tool, and the terrain's state
  reads back over MCP.
- T11.2 A verify script (`doc/testing.md` "Verify scripts") covers each
  increment, with a group per increment.

## Increments

Each increment ends with a windowed test by the user; the next one starts
after the user's rulings on it.

1. Minimum viable product: a terrain item with one region grid (T1.1 -
   T1.3), height map import from EXR and 16-bit PNG (T2.1, T2.2), drawing
   with level of detail and scene lighting on Vulkan (T3), one material for
   the whole terrain shaded by slope and height (the rule of T5.4 with a
   fixed two color ramp), pointer hit (T7.1), raise, lower, smooth and
   flatten with undo (T4.1 - T4.5), save and load (T9), the MCP tools and
   the verify group of these (T11).
2. Building on the terrain: collision (T6), queries (T7.2), placement of
   kit pieces and foliage (T8.1), navigation input (T8.2).
3. Surface materials: the palette, the surface map and its painting,
   height blending, the slope and height rule (T5).
4. More sculpting and data: set height, slope, brush masks and the slope
   range (T4.2 set, T4.6, T4.7), export (T2.3), raw import, the working
   size of T1.4 measured and met.
5. Holes (T10) and content that follows the terrain (T8.3).
6. Dense foliage (T8.4).

## For the user to rule on

- Q1 Scale. Which world is the target: a level of a few hundred metres to
  a few kilometres (the working size of T1.4), or an open world of tens of
  kilometres (Terrain3D reaches 65 km)? The second makes region streaming
  and view-relative precision part of the requirements.
- Q2 Platforms. Does the terrain have to run on the Quest, on Metal and on
  OpenGL, and from which increment? Proposed: Vulkan desktop for increments
  1 - 3, Metal and the Quest as a later increment, OpenGL only if it comes
  for free.
- Q3 Storage. A scene is one glTF file with no sidecar
  (`doc/editor/scene_serialization.md`). A 4096 x 4096 height map is 64 MB
  uncompressed. Proposed: the terrain is an `ERHE_*` extension of the scene
  file that names per region files in a directory beside it, the one
  exception to "no sidecar"; the alternative is region data inside the
  `.glb`.
- Q4 Transform and count. Proposed: a scene holds any number of terrains,
  and a terrain has a position but stays axis aligned with y up (no
  rotation, no scale; the sample spacing is its scale). Terrain3D has one
  terrain at the world origin.
- Q5 Which renderers see the terrain beyond the forward pass and the
  shadow maps (T3.2): the ray traced paths, DDGI, lightmap baking, PVS and
  occlusion culling each need the terrain as geometry. Proposed: none of
  them in increments 1 - 6; each is an item of "Later" the user promotes.
- Q6 Surface material model. Terrain3D's (per sample base id, overlay id
  and blend, drawn from two texture arrays) or one built on the editor's
  own materials and the detail blend weight. Proposed: Terrain3D's model
  for the data, with palette entries that are editor materials.
- Q7 Physics backend. The editor builds with Jolt or Box3D. Proposed: the
  terrain collides with Jolt (a height field shape); the Box3D build draws
  and edits the terrain without collision.
- Q8 Dense foliage. The foliage paint tool places scene nodes at a working
  size of 1,000 items (`doc/plans/foliage_paint_tool.md` G12). Is T8.4 a
  wanted increment, and is it a terrain feature or a growth of the foliage
  paint tool?
- Q9 Procedural terrain. Is generating heights (noise, erosion, a node
  graph feeding the height map) wanted, and before or after painting?
- Q10 The minimum viable product. Is increment 1 the right first cut:
  import and sculpt and look, with no collision and one material? The
  alternative first cut is import and draw only, with sculpting second.

## Later

Taken up when the user promotes them into an increment:

- Color map (tint) and wetness painting.
- Macro variation, detiling, dual scaling, projection on steep slopes,
  displacement and tessellation.
- A world background outside the regions (flat or noise).
- Region streaming by camera distance.
- Sculpting on the GPU.
- Non-destructive layers; stamps; erosion; a terrain generator.
- Terrain in the ray traced paths, DDGI, lightmap baking, PVS and
  occlusion culling (Q5).
- Mesh export of a terrain (glTF, USD).
- Sculpting in the headset with the controllers.
- Roads, rivers and curves that shape the terrain (`doc/plans/curves.md`).
