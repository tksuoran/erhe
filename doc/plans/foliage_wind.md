# Foliage wind animation

Status: in progress
Harness: none stated; the session that resumes this plan assigns the coding model of each unit (`doc/agents/orchestration_harness.md`).

Idle and wind animation of vegetation kit shapes (`nature.tree`,
`nature.bush`, `nature.palm`, `nature.palm_clump`, `nature.palm_shrub`,
`nature.leaf_plant`, `nature.succulent`, `nature.grass_tuft`,
`nature.bamboo`, `nature.blocky_tree`), as vertex displacement in
`res/shaders/standard.vert`.
The method follows Ralf Habel, "Real-time Rendering and Animation of
Vegetation" (PhD thesis, TU Wien, 2009), chapter 4 "Physically Guided
Animation of Trees" and section 2.3.2 "Grass Animation"; equation and
section numbers below are the thesis's. The document extends
`doc/editor/level_tools.md` "Foliage paint" and `doc/erhe/scene_renderer.md`.

One step is one commit and one coder brief
(`doc/agents/orchestration_harness.md`). A step marked "visual" changes what
the viewport shows; the user looks at it before the next step starts being
reviewed. A done step is removed from "Steps" and what it built is described
in the owning document.

## Method

The shader keeps no state between frames: the displaced position of a
vertex is a function of its rest position, its wind data and the wind
state of the frame (thesis 4.3, "hierarchical vertex displacement"). The
wind state holds one accumulated phase per gust and leaf wave, which the
editor integrates per scene (D3).

- W1 Hierarchy. A vegetation shape has three levels: level 0 is the trunk
  (or the whole plant where there is no trunk), level 1 a branch (limb,
  frond, spray, blade), and the leaf level. The shader deforms level 0
  first, then level 1, then the leaf, each on the result of the one before
  (4.6); the shader computes this as level 0 applied to the level 1
  result, which is the same motion and keeps a limb's root on the trunk
  exactly. A level deforms everything attached to it as one continuum around
  its axis: a vertex at coordinate x along the axis and at offset q from it
  moves with the deflected axis point and turns with the axis tangent there,
  so limbs and clumps tilt with the trunk that carries them. The level 0
  axis is the node's +Y axis through the node origin, so the level 0
  coordinate is the vertex's node-space height over the plant height and
  needs no vertex data; the thesis's vector w (figure 4.6) reduces to the
  level 1 coordinate w1.
- W2 Beam. A branch bends as a tapered Euler-Bernoulli beam fixed at its
  root. The deflection of the unit beam is `u(x) = c2 x^2 + c4 x^4` (4.8),
  with c2 and c4 from the taper ratio (table 4.1), normalized so `u(1) = 1`.
  The deflected vertex is length corrected: it moves along the tangent by
  `d(x) = (u / u') (s - 1)`, `s = sqrt(1 + u'^2)`, so a strong bend turns
  the branch instead of stretching it (4.9 - 4.11, 4.23).
- W3 Motion. Each branch is an independent damped harmonic oscillator
  driven by turbulent wind (4.5). Its amplitude spectrum is the wind
  spectrum `P(f) ~ vm / (1 + f / vm)^(5/3)` (4.15) times the oscillator
  response `1 / sqrt((fh^2 - f^2)^2 + (f gamma)^2)` (4.16), with the
  resonance `fh = 2.55 L^-0.59` Hz of a leafy branch of length L (4.20),
  at most 4 Hz: the fit is for branches, and a higher value makes small
  plants buzz.
  The CPU samples that spectrum at K frequencies per level and the shader
  sums K sinusoids per deflection axis, with a phase per branch. The thesis
  stores the inverse Fourier transform in 2D motion textures (4.5.3); erhe
  evaluates the same spectrum directly because its vertex shaders bind no
  textures ("Later" has the texture form).
- W4 Wind direction. The turbulent amplitude of a branch is offset by the
  wind vector projected on the branch's two deflection axes (4.21, 4.22), so
  strong wind leans the plant downwind. The lean and the turbulent sway are
  each limited to a share of the level's largest deflection, so a plant in
  strong wind leans and still moves. The wind strength is modulated by a
  low-frequency gust field (2.3.2): a pattern fixed in the world that the
  wind carries along, so a meadow shows gust patches moving downwind.
- W5 Leaves. A leaf samples a turbulence field that moves through the plant
  along the wind direction, so nearby leaves flutter together (4.7.2); its
  spectrum is the wind's alone, without an oscillator. A leaf vertex
  carries its leaf coordinate, 0 where the leaf is attached and 1 at its
  tip. The flutter has the thesis's two parts (4.7.1): a linear deflection
  `u = A x` in the leaf coordinate x, and a torsion. erhe has no leaf frame
  per vertex, so both use the frame of the branch that carries the leaf:
  the deflection is along the branch's two deflection axes, and the
  torsion turns the vertex about the branch's axis by an angle that grows
  with x. A leaf on the trunk uses the node's axes.
- W6 Normals. Normal and tangent turn with the geometry: each level turns
  them by the rotation it gives a carried offset, the tangent of the length
  corrected axis curve at the vertex's coordinate, and the leaf by its
  torsion. The thesis uses the Jacobian of the uncorrected deflection
  (4.14, 4.25, 4.26); the rotation keeps the frame orthonormal and follows
  the corrected curve.

## Design

- D1 Wind state. `Wind_config` (codegen, `src/editor/config/definitions/`)
  holds `enabled`, `direction_deg` (degrees in the xz plane, the heading
  the wind blows toward), `speed` (mean wind speed in m/s; a low speed is
  the idle animation), `turbulence` (a factor on the turbulent amplitude),
  the gust strength and the gust size (the length of a gust front along the
  wind, in metres). The editor settings hold the default and
  `Scene_settings` an optional per-scene override, as for `Sky_config`. The
  Settings window shows it; `get_scene_settings` / `set_scene_settings`
  read and write it.
- D2 Wind time is the editor's simulation time plus the remainder of its
  fixed-step accumulator, so it advances smoothly with the frame time; it
  reaches the render thread in the frame's render settings copy. Paused
  time freezes the foliage and MCP `advance_time` steps it.
- D3 Shader inputs. `Wind_parameters` travels with the render parameters
  of each pass into the camera block, as `Sky_parameters` does,
  in every pass that draws scene meshes (forward, depth prepass, every
  shadow pass, ID): the wind vector, the turbulence factor, the wind time and
  per level K (frequency ratio, amplitude) pairs of W3. A frequency ratio is
  a sinusoid's frequency over the level's resonance fh, so one table serves
  branches of every length: the shader multiplies by the branch's own fh
  (4.5.3 "Branch frequencies"). The wind time is sent wrapped to a period of
  1024 s (computed in double precision) and the shader rounds every
  frequency to a whole number of cycles per period, so the motion is
  continuous across the wrap and a long session keeps full precision. The
  spectrum sampling is a function of `Wind_config` alone and runs when the
  config changes. The gust and leaf waves have fixed world wave vectors and
  carry an advected phase `k0 . D` that the editor integrates each frame as
  `k0 . v dt` in double precision (`Wind_advection`), so an edit of the wind
  config changes no phase; only the branch sinusoids use the wrapped wind
  time. An edit of the gust size rescales the gust waves.
- D4 Which meshes sway. An authored item flag, foliage animation, says
  whether an item is animated (user, 2026-11-27). It is saved, loaded,
  copied, shown in the Properties window and set over MCP as the `foliage`
  flag is, and a piece of a shape whose `Kit_shape_definition` states wind
  values is placed with it set (user, 2026-11-27). `Level_kits` gives the piece's
  `erhe::scene::Mesh` a wind response (the level 0 length, flexibility and
  taper coefficients, the level 1 flexibility and the leaf flutter
  amplitude) while the flag is set and the shape states wind values, and
  takes it away when the flag is cleared; the flag's edit is the change
  site. `Shader_key` has a `USE_WIND` axis that follows the wind response,
  copied into the depth, shadow and ID keys beside `USE_SKINNING`; the
  response values go into the primitive record. A mesh without a wind
  response draws with the shader it has today, at its rest pose.
- D4.1 Static and dynamic content. An item with the flag set is dynamic
  content: the PVS bake, the lightmap baker and the world-space bake of
  prepared assets leave it out, and at run time the PVS draws it as it
  draws other dynamic entries (user, 2026-11-27). An item with the flag
  cleared is static content: the three bakes include it. One predicate
  over the mesh (no skin, no wind response) is what they ask.
- D5 Wind vertex data. A wind vertex format (a variant of the unskinned
  format, as the skinned format is) adds one stream of 12 bytes per vertex,
  three attributes of four 8-bit unorm components each:

  | Attribute | Components | Decoded as |
  |---|---|---|
  | `wind_branch_origin` | level 1 root x, y, z; w1 | root = `wind_extent * (v.x - 0.5, v.y, v.z - 0.5)` (node space); w1 as stored, 0 at the root and 1 at the tip, by arc length |
  | `wind_branch_axis` | axis direction, octahedral (2); length; phase | direction from the octahedral pair; length = `wind_extent * v^2`; phase = v turns |
  | `wind_leaf` | leaf x; reserved; level 1 flexibility; level 1 resonance | leaf x as stored (0 where the leaf is attached and on wood, 1 at the leaf's tip); flexibility as a factor on the shape's level 1 flexibility; resonance = `4 Hz * v`, stored from the branch's node-space length so the shader takes no power per vertex |

  `wind_extent` is one length per primitive: the edge of the smallest cube
  that stands on the node's xz plane, is centred on its +Y axis and holds
  every branch root and the longest branch. The primitive builder computes
  it from the mesh it encodes and it travels in the primitive record beside
  the D4 values, which take two vec4 of the record in all. A kit shape
  states whether its generator emits branch data; only such a shape is
  built with the wind vertex format. A vertex of level 0
  (trunk) has length 0, which skips level 1. Why 8 bits are enough: every
  vertex of a branch stores the same root, axis, length and phase, so the
  quantization moves the whole branch's pivot or bend plane a little
  (at most half a step: 2 mm per metre of the box, 1 - 2 degrees) and
  opens no cracks; the squared length keeps short twigs within 5 %; a
  vertex at w1 = 0 has zero deflection and zero tangent change, so a limb
  stays joined to its trunk whatever the root's rounding. The thesis reads
  the per-branch values from a branch data texture by branch index (table
  4.2); erhe stores them per vertex of the wind stream, which only
  vegetation meshes have. `Kit_mesh_builder` takes the values from the
  generators and writes them as Geogram vertex attributes;
  `extract_kit_slot_mesh` copies them. A wind mesh whose format lacks the
  stream has level 0 motion only.
- D6 Bounds. `Mesh::get_render_aabb_world()` is the world bounding box
  padded by the largest displacement the wind response gives under the
  configured wind; culling, shadow fitting and the draw lists use it, and a
  change of the wind config refreshes it. `Mesh::get_aabb_world()`, CPU
  and GPU ray tracing and the level tools keep the rest pose. The viewport
  pointer picks a mesh with a wind response through the ID render, at its
  drawn pose, as it picks a skinned mesh: the CPU raytrace leaves it out
  (`doc/editor/rendering.md` "ID renderer"; user, 2026-11-28).
- D7 Phase per piece. The level 0 phase and the gust sample are smooth
  functions of the node's world position (`world_from_node[3]`), so pieces
  that share one mesh move differently and a piece that is dragged keeps a
  continuous motion.

## Steps

Step 1, the wind state in the settings and the camera block, is built
(`doc/erhe/scene_renderer.md` and
`doc/editor/settings_codegen_scene_reference.md` "Wind"). Step 2, the
whole-plant sway, is built (`doc/erhe/scene_renderer.md` "Wind response",
`doc/erhe/shadows.md` "Shadow map cache", `scripts/foliage_wind_verify.py
--only-sway`). Step 3, the spectral motion and wind meshes as dynamic PVS
content, is built (`doc/erhe/scene_renderer.md` "Wind spectrum",
`doc/editor/pvs.md`, `--only-spectrum`). Step 4a, the wind vertex
stream from the kit mesh builder to the shader's decode functions, is built
(`doc/erhe/scene_renderer.md`, `doc/erhe/mesh_memory.md`,
`doc/erhe/primitive.md`); no generator emits the data yet. Step 4b, the foliage
animation flag and static content, is built (`doc/editor/level_tools.md`,
`doc/editor/lightmap_baking.md`, `doc/editor/pvs.md`, `--only-flag`). Step 4c,
the branch level for `nature.tree` and `nature.bush`, is built
(`doc/erhe/scene_renderer.md` "Branch level", `--only-branches`). Step 5, the
branch level for the other vegetation shapes and the cluster form of
`nature.blocky_tree`, is built (`doc/editor/level_tools.md`). Step 6, the wind
direction lean and the gusts, is built (`doc/erhe/scene_renderer.md`
"Gusts", `--only-direction`, `--only-gusts`). Step 7, the leaf flutter, is
built (`doc/erhe/scene_renderer.md` "Leaf flutter", `--only-flutter`). Step 7b,
the render bounds following the configured wind, is built
(`doc/erhe/scene_renderer.md` "Wind response", `--only-bounds`). Step 8,
the normals following the deformation, is built
(`doc/erhe/scene_renderer.md` "Normals", `--only-normals`). Step 9's build
work is built: the world-space bake of prepared assets asks the D4.1
predicate (`doc/editor/world_space_bake.md`, `--only-bake`), and under
GPU-generated commands a swaying plant flags only the shadow passes its
render bounds reach (`doc/erhe/shadows.md` "Shadow map cache",
`--only-shadow-passes`). The edge lines and the selection outline of a swaying
plant draw at its swayed pose (`doc/erhe/scene_renderer.md` "Wind edge lines",
`--only-lines`).

## User test

Every step is built and the final gates pass. What remains is the user's
test of the whole feature in a windowed Vulkan build
(`build/Ninja_Vulkan_Release`), then the push.

- To check: an edit of wind speed or direction changes the motion smoothly
  (`--only-continuity`; the gust and leaf waves carry advected phases, D3).
  The user saw the jump before that change and has not looked since.
- To check: the look of the leaf flutter and of the gusts with the advected
  phases ("Later" has the flutter frequency window).
- To check: the pointer hovers and selects a swaying plant where it is
  drawn (D6).
- To rule on: "For the user to review".
- Verification state: `editor_level_tests`, `ctest -L editor`,
  `scripts/level_tools_verify.py` and `scripts/foliage_wind_verify.py`
  pass whole on headless Vulkan (RADV). The Vulkan validation layer run of
  `scripts/foliage_wind_verify.py` predates step 9 and the ID render
  picking. Nothing is pushed.

## Later

- CPU and GPU ray tracing of the swayed pose, so picking rays, the level
  tools and GPU ray traced shadows and lighting see the plant where it is
  drawn (user, 2026-11-28: deferred, too expensive for now).
- The OpenGL tree: built and run with the wind animation (user,
  2026-11-27: skipped for now).
- 2D motion textures (4.5.3): the spectra as inverse-FFT textures sampled
  in the vertex shader along one trajectory per branch, when the sinusoid
  sum shows up in a frame profile.
- Shape detail for flutter: tree and bush crowns built from leaf cards
  where the clump solids hide the flutter (the user allows shape changes,
  2026-11-27).
- A third hierarchy level, so that what a branch carries bends on its own:
  the crown fronds of a palm clump stem, a reed's leaves, a bamboo culm's
  sprays. They ride rigidly on their branch today.
- A branch that bends along its own curve: a strongly curved blade or
  crozier bends about the straight line from its root to its tip.
- Normals of parts far from the trunk axis: the level 0 turn changes with
  height across a wide limb or clump, which one rotation per vertex does
  not carry; they are 11 - 21 degrees off the deformed surface in strong
  wind. The refinement is the term of the turn's change along the axis
  times the offset.
- Leaf flutter frequency follows the wind speed (a leaf wave's frequency
  is its wave vector times the wind velocity): below 2 Hz at the default
  breeze, and up to 12 - 28 Hz at 30 m/s, where the 8 Hz roll-off leaves
  much of the weight on a 12 Hz wave. A frequency window to tune.
- Leaf flutter follow-ups: a frond's base ring has a leaf coordinate above
  zero at the crown where its base taper is above zero; crown clumps
  outside a branch flutter along the node axes without torsion, unlike
  limb clumps; the breeze shimmer is 1 - 2 cm on a tree.
- Conifer tiers built from separate boughs, each rooted on the trunk: a
  tier is one closed skirt today, whose columns share a resonance and join
  the trunk at its caps, so it ripples where boughs would swing.
- A wind response on meshes that are no kit piece (imported vegetation the
  user flags as foliage), with level 0 motion.
- The physical damping and mass of 4.5.1 per shape, in place of one damping
  value per level.

## For the user to review

- The sinusoid sum in place of motion textures (W3).
- Per-branch data in a 12 byte vertex stream in place of a branch data
  texture, and its encoding (D5).
- Leaf flutter in the frame of the carrying branch in place of the leaf's
  own tangent frame (W5).
- The values that set the look: the 4 Hz resonance ceiling (W3), the lean
  and sway shares of 0.6 and 0.4 (W4), the gust defaults (strength 0.5,
  size 20 m), each shape's flexibility and leaf amplitude
  (`doc/editor/level_tools.md`).
- A flagged plant casts no shadow into the lightmap bake, as a skinned mesh
  does not (D4.1).
- Wind is on by default at a low speed (D1).
- A swaying plant shares the raytrace mask of skinned meshes (D6): the
  level tool rays (snap to surface, support report, height map) pass
  through it, so a piece does not snap onto its crown, and mesh component
  selection does not work on it. Its own mask bit would keep both.
