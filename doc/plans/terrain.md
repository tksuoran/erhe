# Terrain: requirements

Status: in progress

Requirements for terrain in the erhe editor: a height map surface the user
creates, sculpts, textures and builds a level on, drawn with level of detail
and saved with the scene. The reference is Terrain3D
(https://github.com/TokisanGames/Terrain3D, MIT license; referred to below
as `<Terrain3D>`, record your own clone location in `memory-bank/local/`).

This revision is rough: it states the rulings, the terms, the high level
requirements (T-numbers) and the increments they are delivered in. A
statement that no ruling carries is the planner's proposal; "For the user
to rule on" lists the open points, and the build follows their proposed
choices until they are ruled. The design of increment 1 is
`doc/plans/terrain_design.md` and its build order
`doc/plans/terrain_implementation.md`; a later increment is designed when
the user starts it. The
document extends `doc/editor/scene.md` (scene content),
`doc/editor/tools.md` (viewport tools) and `doc/editor/level_tools.md`
(placing content on surfaces).

## Rulings

User, 2026-11-28:

- G1 The first terrains are small; the data model and the interfaces are
  prepared for a larger world later (T1.3, T1.4).
- G2 Terrain runs on every platform and backend erhe supports. Desktop
  Vulkan is the one tested at first; verifying every other one is future
  work (T3.3).
- G3 Terrain data is stored in an SQLite asset container, and the scene's
  glTF file gains no `ERHE_*` extension for terrain (T9).
- G4 The terrain is drawn by the draw list renderer; every other renderer
  that would see a terrain is future work the user promotes (T3.2,
  "Later").
- G5 The surface material model is Terrain3D's, with palette entries that
  are editor materials. It starts very simple and grows only when the user
  asks (T5).
- G6 The terrain collides on both physics backends, Jolt and Box3D; a
  triangle mesh shape is enough. The world is small, so collision covers
  the whole terrain and nothing is streamed (T6).
- G7 Foliage and kit shapes are placed on top of a terrain and stay
  features of their own: the terrain stores and draws no foliage (T8).
- G8 Procedural terrain is wanted eventually; at first it is absent or
  very simple (T1.5, "Later").
- G9 Height map import is future work the user promotes; the minimum
  viable product has none ("Later").

User, 2026-11-28, on the first rendered terrain:

- G10 Shadow acne on the terrain is acceptable in the minimum viable
  product; removing it is future work ("Later").
- G11 Visible faceting of chunks at the coarser levels of detail at mid
  distance is acceptable in the minimum viable product; smoother level
  transitions are future work ("Later").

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
| Sparse grid of square regions (64 - 2048 samples), at most 32 x 32 regions; one file per region (`docs/introduction.md`) | T1, T9.3 |
| Height map of 32-bit float metres; one sample per vertex at the finest level; `vertex_spacing` 0.25 - 100 m (`docs/system_architecture.md`) | T1 |
| Geomorphing geometry clipmap centred on the camera, 1 - 10 levels (`src/terrain_3d_mesher.h`, `src/shaders/main.glsl`) | T3 |
| Normals computed in the fragment shader from neighbour heights, no stored normal map (`docs/shader_design.md`) | T3 |
| Control map: per sample base texture id, overlay texture id, blend, UV angle and scale, hole, navigation and autoshader bits (`docs/controlmap_format.md`) | T5, T10 |
| 32 texture sets in two texture arrays, height blending between base and overlay (`docs/texture_prep.md`) | T5; height blending "Later" |
| Automatic texturing by slope and height ("autoshader") | T5.3 |
| Color map (tint) with wetness in alpha | "Later" |
| Macro variation, dual scaling, detiling, projection on steep slopes, displacement | "Later" |
| Sculpt: raise, lower, smooth, flatten, set height, slope between two points (`docs/keyboard_shortcuts.md`) | T4 |
| Paint base texture, spray overlay texture, paint autoshader | T5 |
| Brush settings: size, strength, alpha mask image, slope range filter (`src/terrain_3d_editor.cpp`) | T4 |
| Undo by region snapshots (`src/terrain_3d_editor.cpp`) | T4.5 |
| Heightmap import: EXR, r16 / raw, any image; position, scale, offset; export (`docs/import_export.md`) | "Later" (G9) |
| Collision: full, or dynamic around the camera; holes apply to collision (`docs/collision.md`) | T6 (full) |
| Queries: height, normal and ray intersection at a position (`Terrain3DData`) | T7 |
| Holes | T10 |
| Instancer: per region, per 32 m cell instance transforms drawn as multimeshes with LODs (`docs/instancer.md`) | Outside terrain (G7) |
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
  removes regions. Memory and stored size follow the allocated regions.
  Every terrain interface (tools, queries, MCP) takes world positions, so
  that a later revision can load regions by camera distance behind the
  same interfaces (G1).
- T1.4 Working size (proposed): a terrain of 1024 x 1024 samples at 1 m
  spacing is sculpted and drawn at the editor's normal frame rate on the
  desktop machines, with every region loaded (G1).
- T1.5 A new region starts flat at a height the user gives, or filled
  from a fractal noise with an amplitude, a feature size and a seed
  (proposed; G8).

### T3 Rendering

- T3.1 A terrain is drawn with level of detail that follows the camera:
  triangle size on screen stays bounded from the camera to the far edge of
  the terrain, and neighbour levels meet without cracks or popping.
- T3.2 A terrain is drawn through the draw list renderer
  (`doc/erhe/draw_list_renderer.md`), in the color passes and the shadow
  map passes it serves: the terrain is lit by the scene's lights like a
  mesh, receives and casts shadows, and takes the scene's ambient and sky
  lighting (G4).
- T3.3 Terrain rendering uses the graphics features every backend and
  platform of erhe has (Vulkan, Metal, OpenGL; desktop, Quest, Android),
  and draws in every viewport, the headset views included. Desktop Vulkan
  is the backend each increment is verified on (G2).
- T3.4 Surface normals are derived from the height map; a terrain stores
  none.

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

- T5.1 A terrain has a palette of surface materials (proposed: up to 32);
  a palette entry is an editor material and a texture scale (G5).
- T5.2 The surface map states, per sample, which palette materials cover
  the terrain there and in what mix; the terrain tool paints it with a
  brush, with the same undo as T4.5.
- T5.3 A rule assigns surface materials from slope and height where the
  user has not painted.
- T5.4 The boundary between two surface materials is a linear mix (G5).

### T6 Physics

- T6.1 A terrain is a static collision surface of the scene's physics
  world on both physics backends, Jolt and Box3D: rigid bodies rest and
  slide on it. The surface is a triangle mesh shape
  (`ICollision_shape::create_mesh_shape`) over the whole terrain, at the
  sample grid's resolution or a coarser one the user sets (G6).
- T6.2 The collision surface follows a sculpt stroke when the stroke ends.
- T6.3 A hole (T10) is absent from the collision surface.

### T7 Queries and picking

- T7.1 The pointer hits a terrain: hover, selection by click, and the
  surface ray of the placement tools (`doc/editor/level_tools.md` "Surface
  placement") all see the terrain as a surface.
- T7.2 Code and MCP read the height and the normal at a horizontal
  position, and intersect a ray with the terrain.

### T8 Content on the terrain

- T8.1 Kit pieces, brush placed shapes and the foliage paint tool place
  onto a terrain as onto a mesh surface (T7.1). What they place is scene
  content of those tools; the terrain holds none of it (G7).
- T8.2 The navigation mesh build (`doc/editor/navigation.md`) takes the
  terrain as walkable input.

### T9 Persistence

- T9.1 A terrain saves and loads with its scene, and a saved scene with a
  terrain opens with the same heights bit for bit.
- T9.2 Everything of a terrain (its item record, its settings, its
  palette, its maps) is stored in an `erhe::asset_store` container
  (`doc/erhe/asset_store.md`) beside the scene's file; the glTF file states
  nothing about terrain (G3). Which container: Q3.
- T9.3 The maps are stored one item per region, and a save writes the
  regions the session changed, in one transaction.
- T9.4 Terrain data is authoring data: no editor action that drops or
  rebuilds derived data removes it, and a container whose terrain format
  the build does not read is left untouched and reported.

### T10 Holes

- T10.1 The terrain tool marks samples as holes; a hole is absent from
  rendering, collision, picking and queries, so a cave or a tunnel mesh
  can pass through the surface.

### T11 Scripting and verification

- T11.1 Every terrain operation of the UI (create, add and remove region,
  each brush operation as a stroke given by positions,
  surface material assignment) is an MCP tool, and the terrain's state
  reads back over MCP.
- T11.2 A verify script (`doc/testing.md` "Verify scripts") covers each
  increment, with a group per increment.

## Increments

Each increment ends with a windowed test by the user; the next one starts
after the user's rulings on it.

1. Minimum viable product: a terrain item with a region grid, created flat
   or from noise (T1), drawn with level of detail, scene lighting and
   shadows through the draw list renderer on Vulkan (T3), one material for
   the whole terrain shaded by a fixed slope and height color ramp, pointer
   hit (T7.1), raise, lower, smooth and flatten with undo (T4.1 - T4.5),
   save and load (T9), the MCP tools and the verify group of these (T11).
2. Building on the terrain: collision on Jolt and Box3D (T6.1, T6.2),
   queries (T7.2), placement of kit pieces and foliage (T8.1), navigation
   input (T8.2).
3. Surface materials: the palette, the surface map and its painting, the
   slope and height rule (T5).
4. More sculpting: set height, slope, brush masks and the slope range
   (T4.2 set, T4.6, T4.7).
5. Holes (T10, T6.3).

## For the user to rule on

- Q3 Which container (T9.2). The editor asset of a scene
  (`<stem>.erhe_editor`, `doc/editor/prepared_assets.md` "Locations") is
  the SQLite database the editor has, and by
  `doc/plans/prepared_assets.md` R1.1 it holds derived data only: the
  editor recreates it empty when its format version changes (R5.2), "Drop
  All Items" empties it, an unwritable directory moves it to a fallback
  under `cache/`, and `.gitignore` excludes it. Sculpted heights cannot be
  made again. Proposed: a container of its own for authoring data,
  `<stem>.erhe_terrain` beside the scene file, built on the same
  `erhe::asset_store` library and found by the scene file's name, under
  the rules of T9.4. The alternative is the editor asset itself with R1.1,
  R5.2 and the drop actions amended to spare terrain items.
- Q4 Transform and count. Proposed: a scene holds any number of terrains,
  and a terrain has a position but stays axis aligned with y up (no
  rotation, no scale; the sample spacing is its scale). Terrain3D has one
  terrain at the world origin.
- Q11 Height blending at material boundaries
  (`doc/plans/detail_blend_weight.md` B3.2) is left out by G5 (T5.4).
  Proposed: it is the first surface material improvement offered after
  increment 3.

## Later

Taken up when the user promotes them into an increment:

- Height map import (EXR, 16-bit PNG, raw 16-bit; position, height scale
  and offset) and export (G9).
- Verification on Metal, OpenGL, the Quest and Android (G2).
- Terrain in the ray traced paths, DDGI, lightmap baking, PVS and
  occlusion culling (G4).
- A larger world: region streaming by camera distance, collision around
  the camera, view-relative precision (G1).
- Procedural terrain beyond T1.5: a node graph feeding the height map,
  erosion, stamps, non-destructive layers (G8).
- Height blended material boundaries, color map (tint) and wetness
  painting, macro variation, detiling, dual scaling, projection on steep
  slopes, displacement and tessellation (G5).
- Content placed on a terrain follows the terrain when the height under
  it is sculpted (`doc/plans/level_kit_surface_attachment.md`).
- Shadow acne on lit terrain slopes (G10).
- Level of detail without visible faceting or switches: geomorphing, a
  terrain specific error threshold, normals from a height texture (G11).
- A world background outside the regions (flat or noise).
- Sculpting on the GPU.
- Mesh export of a terrain (glTF, USD).
- Sculpting in the headset with the controllers.
- Roads, rivers and curves that shape the terrain (`doc/plans/curves.md`).
