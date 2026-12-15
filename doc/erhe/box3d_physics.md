# Box3D physics backend

Stability: experimental

`ERHE_PHYSICS_LIBRARY=box3d` selects a third physics backend
([erincatto/box3d](https://github.com/erincatto/box3d)), alongside `jolt` and
`none`. The editor builds, links and runs on it.

This document describes that backend: how it is built and verified, the
behaviors of Box3D that erhe's mapping has to respect, and the capabilities
erhe deliberately does not map. The reference material lives elsewhere and is
not duplicated here:

- `doc/erhe/physics.md` -- the library's own document, including the
  deferred / unsupported table and the backend design decisions.
- The header comment block in
  `src/erhe/physics/erhe_physics/box3d/box3d_world.hpp` -- the authoritative
  copy of that table. Keep the two in sync.

## Building and verifying

```bat
scripts\configure_ninja_win_vulkan_box3d.bat -DERHE_BUILD_TESTS=ON
scripts\build_ninja_win_vulkan_box3d.bat editor
build_ninja_win_vulkan_box3d\bin\erhe_physics_tests.exe
```

On macOS (Metal 4):

```bash
scripts/configure_xcode_metal4_box3d.sh
cmake --build build_xcode_metal4_box3d --target erhe_physics_tests --config Debug
build_xcode_metal4_box3d/bin/Debug/erhe_physics_tests
```

Build whose `editor --headless` serves MCP-driven verification and `capture_screenshot`:

```bat
scripts\configure_vs2026_vulkan_box3d.bat
cmake --build build_vs2026_vulkan_box3d --target editor --config Debug
```

On macOS (headless Metal 4):

```bash
scripts/configure_xcode_metal4_box3d.sh
cmake --build build_xcode_metal4_box3d --target editor --config Debug
python3 scripts/character_verify.py --editor build_xcode_metal4_box3d/bin/Debug/editor
```

Kill any stale `editor.exe` before launching: it holds the MCP port and
silently eats MCP calls. Follow the `erhe-headless-verify` skill for the loop
itself.

`erhe_physics_tests` builds only for a backend that simulates (the gate is at
the bottom of `src/erhe/physics/CMakeLists.txt`); a box3d tree adds this
backend's own cases to the suite. They cover the pure logic (hull builder,
shape descriptors, collision filter table, six-DOF classifier) and world-level
behavior that steps a real `Box3d_world` (activation and sensor events,
trial-placement overlap queries). The character and scene query tests, and
`editor_game_tests` (`doc/editor/character_controller.md` "Verification"), run
on this backend as on Jolt.

## Deferred by decision -- do NOT treat these as bugs

- **`IWorld::debug_draw` is a no-op for box3d.** Its signature names
  `erhe::renderer::Jolt_debug_renderer`, so making it backend-neutral was
  deferred. Box3D does have `b3World_Draw` plus `b3DebugDraw`, so this is a
  wiring gap, not a capability gap. Doing it would mean: a neutral signature
  taking `erhe::renderer::Debug_renderer&` plus a settings struct, moving
  `jolt_debug_renderer` out of `erhe::renderer` into `erhe_physics/jolt/`
  (dropping `erhe::renderer`'s Jolt dependency), and deleting
  `App_context::jolt_debug_renderer` plus the `ERHE_PHYSICS_LIBRARY_JOLT`
  guards in `editor.cpp` and `debug_visualizations.cpp`. Around 11 files.
- **`save_state` / `restore_state`.** Box3D exposes no world snapshot API. They
  warn and do nothing, deliberately, rather than returning an empty `State`
  that appears to succeed and hands a future caller silent data loss.
- **Static friction is ignored.** `b3SurfaceMaterial` carries a single
  friction, so erhe's dynamic friction is the one that acts.

## Box3D behaviors worth knowing

Each of these cost a debugging session to find. They are grouped by where they
bite.

### Shapes and hulls

- **Box3D has no standalone shape object.** Shapes are created onto a body, and
  `b3CreateBakedCompoundShape` is rejected for anything but a static,
  non-sensor body. erhe's `ICollision_shape` is created before any body exists
  and is shared between bodies, so the backend's shapes are DESCRIPTORS that
  materialize onto a body via `attach_to_body()`.
- **The hull binding limit is EDGES, not vertices.** `b3CreateHull` rejects a
  hull whose half-edge count exceeds `2 * B3_MAX_HULL_EDGES` (256) long before
  the 128-vertex limit applies. For a UV sphere, E = L * (2A + 1); the
  tessellation constants are chosen against that formula with margin.
- **Latitude ring counts must be ODD** so a ring lands exactly on the equator.
  With an even count the widest sampled ring sits off the equator and every
  generated sphere and capsule comes out about 5% too thin.
- **Scale is applied before rotation**: p' = R * (S * p) + t, as
  `b3CloneAndTransformHull` does it, so `compose_placement()` stretches each
  child axis by the parent scale along that axis' direction in the parent
  frame. That is exact when the parent scale is uniform or the child rotation
  maps the axes onto axes, as an `Axis` X or Z rotation does (a cylinder X
  scaled (2, 1, 1) is twice as long along X, as on Jolt). A non-uniform scale
  over any other child rotation is a shear, which no rigid body engine
  represents; the per-axis stretch approximates it, between the smallest and
  the largest scale. Jolt has the same limitation.
- **A shape's creation transform and scale are BAKED into the shape** at create
  time (see the comment in `b3CreateTransformedHullShape`). So
  `b3Shape_GetHull` and friends return geometry already in the body frame,
  which is why the overlap queries read the live shapes instead of keeping a
  parallel list.
- A tapered capsule is the convex hull of its two cap spheres. `b3CreateCone`
  is a different shape (flat caps) and asserts both radii are positive, so it
  cannot express the zero-radius cone erhe uses.

### Bodies and lifetime

- **`b3CreateBody` puts the body in the world immediately**, while erhe creates
  and adds as two steps. Bodies are created with `isEnabled = false` and
  enabled by `add_rigid_body()`.
- **Box3D destroys a body's joints along with the body.** Purge any joint
  bookkeeping BEFORE `b3DestroyBody`, or a later re-enable passes a dangling
  `b3JointId`.
- Both erhe kinematic modes are Box3D kinematic bodies; they differ only in
  motion. `e_kinematic_physical` uses `b3Body_SetTargetTransform` (converts a
  pose delta into a velocity, Box3D's equivalent of Jolt's `MoveKinematic`);
  `teleport()` always uses `b3Body_SetTransform` and never induces a velocity.
- **Box3D has no `b3ComputeMeshMass`**, so a dynamic body containing a triangle
  mesh is reported and created static instead of simulating with no inertia.
- **Box3D damps every awake body, kinematic ones included**, while Jolt damps
  only dynamic bodies. A non-dynamic body gets zero Box3D damping and keeps the
  material's values for `get_linear_damping()` / `get_angular_damping()`;
  `set_motion_mode()` applies them again, so a kinematic platform keeps its
  velocity.

### Filtering and materials

- **erhe's filter semantics are NOT expressible with Box3D's `b3Filter`
  category / mask.** That test is "the pair must share a bit"; erhe's deny list
  is the opposite. They agree only while every body belongs to a single
  collision system. The counter-example, which is a test: a body in {debris,
  terrain} versus a filter denying debris must not collide, but any mask that
  gets the single-system cases right says it should.
- **`enableCustomFiltering` is a creation-time shape flag with NO runtime
  setter**, so every shape opts in. A body created without it could never be
  given a collision filter later without destroying and recreating its shapes.
- **`b3Shape_SetFilter` early-returns when the bits are unchanged**, and only a
  real change resets the shape proxy and re-evaluates existing contact pairs.
  `categoryBits` therefore encodes the compiled filter's identity, so assigning
  a different filter to a live body takes effect regardless of whether the
  contact pair formed before or after the assignment.
- **Box3D consults the custom filter only for awake dynamic bodies.** The proxy
  reset that `b3Shape_SetFilter` performs wakes them, which is what makes the
  change land.
- **The friction / restitution mixing callbacks take NO context pointer**
  ("this is called from a worker thread"), so the material lookup runs through
  a process-global registry keyed by `b3SurfaceMaterial::userMaterialId`. The
  custom FILTER callback, unlike those, does take a context.

### Joints

- **Joints require two valid bodies** (`src/joint.c` rejects `b3_nullBodyId`),
  so "constrain to world" anchors to a lazily created static, shapeless body at
  the origin. Joint frames are body-origin relative, so a world-space frame
  passes through it unchanged.
- **`b3JointDef` carries a `B3_SECRET_COOKIE`** in `internalValue` that
  `b3Default*JointDef()` sets and Box3D validates at joint creation. Building a
  local `b3JointDef` and assigning it over `joint_def.base` wipes that cookie
  and kills the process silently: no exception, no minidump, the log just
  stops. Apply common fields ONTO the already-initialized base.
- **Frame conventions differ per joint type**: revolute rotates about frame Z,
  prismatic slides along frame X, the spherical joint twists about frame B's Z
  with its cone about frame A's Z. The joint frames must be rotated to carry
  the selected erhe axis onto the axis Box3D expects. This is the easiest
  thing here to get silently wrong.
- **Box3D fixes an axis at zero only.** A fixed axis authored at another
  value is folded into frame A before classification
  (`fold_fixed_axis_values`, `joint_limits.hpp`), which is exact for a
  translation and for a rotation while every translation axis is fixed.
- **A slack distance joint needs the spring enabled at zero hertz.** With
  `enableSpring == false` the distance joint is rigid at `length` and ignores
  its limits (`distance_joint.c`); with the spring on and `hertz == 0` the
  spring applies nothing and `minLength` / `maxLength` act alone. That is
  how a per-axis translation range with free rotation is simulated.
- **Box3D's springs are frequency and damping ratio**, which is the
  KHR_physics_rigid_bodies acceleration mode: `hertz = sqrt(k) / (2 pi)`,
  `ratio = c / (2 sqrt(k))`, no mass involved. A force mode stiffness needs
  the effective mass of the axis: the reduced mass along a translation axis,
  `1 / (a . (I_A^-1 + I_B^-1) . a)` about a rotation axis
  (`b3Body_GetWorldInverseRotationalInertia`, zero for a static body).
- **Box3D motors are velocity constraints clamped to a force**, while a
  KHR velocity drive is `damping * (target - v)`: with the target at zero and
  a large cap the motor locks the joint, which is what the `WaterWheel`
  sample's light brake became. `Box3d_constraint::prepare_step()`, called by
  the world before every `b3World_Step`, sets the cap to `damping * |target - v|`
  (times the effective mass in acceleration mode). The spherical joint's
  `motorVelocity` is a world space relative angular velocity, re-expressed
  there from body A space each step.
- Point-to-point softness comes from `b3JointDef::constraintHertz` /
  `constraintDampingRatio`, NOT from `b3SphericalJointDef`'s spring, which
  aligns the two frames' rotations rather than their positions.
- `b3CreateFilterJoint` exists precisely to disable collision between two
  bodies, a direct mapping where the Jolt backend needs a collision sub-group
  hack.

### Events

- **Box3D buffers events in the world rather than calling listeners**, so
  `update_fixed_step()` reads them back after the step. It single-threads the
  step, so the callbacks are invoked straight out of Box3D's arrays: no
  pending / dispatch marshalling like the Jolt backend needs, and no per-frame
  allocation.
- **There is no activation listener at all.** Activation is synthesized by
  diffing a per-body awake flag against `b3World_GetBodyEvents()`: only bodies
  that MOVED appear, and each carries `fellAsleep`. A body woken WITHOUT moving
  is therefore reported on its first moving step.
- **A disabled body has no velocity state.** Bodies are created disabled (erhe
  adds them to the world as a separate step), and Box3D keeps velocity only in
  the awake set's body state, so `b3BodyDef` velocities and
  `b3Body_SetLinearVelocity` on a disabled body are silently dropped.
  `Box3d_rigid_body` holds the velocity of a body outside the world and applies
  it on entry; `b3Body_Enable` wakes every non-static body, so a body at rest is
  put back to sleep there to enter the world asleep as `IWorld` requires.
- **Sensor touches are reported per SHAPE pair**, so a compound-shaped visitor
  produces one begin event per child shape. They are counted per BODY pair and
  only the 0 -> 1 and 1 -> 0 edges are emitted, matching Jolt. The count check
  is load-bearing: with it removed, the compound test sees 3 events instead
  of 2.
- **`enableSensorEvents` must be set on BOTH shapes** and defaults to false
  even for sensors, so every shape opts in or triggers silently never fire.
- Sensor END events may name already-destroyed shapes; guard with
  `b3Shape_IsValid`. Removal is the ordered path: disabling a body ends its
  overlaps, but Box3D only reports that on the NEXT step, when the wrapper the
  `Trigger_event` names may be gone, so `remove_rigid_body()` emits the exits
  itself and drops the entries.

### Queries

- **No Box3D query answers "would this penetrate by more than X".**
  `b3Body_OverlapShape` and the `b3Overlap*` family are boolean, and
  `b3ShapeDistance` reports distance 0 for ANY overlap however deep
  (`b3DistanceOutput::distance`, "zero if overlapped"). See "Overlap queries".
- **The mover queries report less than a contact.** `b3World_CollideMover()`
  reports only shapes within the capsule's radius (separation at most zero)
  and `b3World_CastMover()` returns a fraction with no normal and ignores
  shapes the capsule starts deeply inside, so `Box3d_character` gathers its
  contacts with a capsule grown by its contact margin and classifies the
  ground from those planes.
- **`b3SolvePlanes()` allows `B3_LINEAR_SLOP` of penetration** and the mover
  cast stops `B3_LINEAR_SLOP` into the hit shape. The character adds the slop
  to each plane offset, so it rests touching, and resolves the cast's overlap
  with a zero move after a floor stick or a stair step. The shape cast's
  distance error is in `doc/erhe/physics.md` "Box3D backend".
- **Queries return sensor shapes.** The ray, shape and mover callbacks skip
  them (`Box3d_world::get_query_body()`), along with the ignored body and the
  bodies the collision filter test rejects.
- A ray that starts inside a hull hits it at fraction 0 with a zero normal,
  which meets the `IWorld::cast_ray()` contract (fraction 0, undefined
  normal).
- A `b3ShapeProxy` holds up to `B3_MAX_SHAPE_CAST_POINTS` points, which is
  `B3_MAX_HULL_VERTICES` (128), so every hull fits its proxy.

### Overlap queries

`get_separation()` (`box3d_overlap_query.hpp`) gives the signed separation of
two shapes; the trial-placement queries compare it against their tolerance and
`ICollision_shape::get_penetration_depth()` returns its negation.

- **The pairwise manifold functions are not a depth query.** `b3CollideHulls()`
  and `b3CollideTriangleAndHull()` clip and reduce contact points for the
  solver: at deep or edge-on poses the points carry less than the real depth,
  or there is no point at all while the shapes overlap by 10 cm
  (`Penetration_depth.random_boxes*` in `test/test_penetration_depth.cpp`
  compares against the separating axis depth).
- A shape is a convex core and a radius (a sphere is a point, a capsule a
  segment). Cores that are apart are measured with `b3ShapeDistance()`,
  overlapping ones with the separating axis theorem over the faces and edge
  pairs; the radii are subtracted.
- A mesh is tested triangle by triangle (`b3QueryMesh()`), from either side of
  the triangle. A shape wholly inside a closed mesh touches no triangle and does
  not overlap it, as on Jolt.
- `get_penetration_depth()` has no body, so it places the pieces of the two
  shape descriptors itself (`append_cast_proxies()`, `append_meshes()`), with
  the hull transform `b3CreateTransformedHullShape()` uses.

## Solver configuration

`b3World_Step` runs with 4 solver sub-steps (Box2D v3's documented default,
stable for stacking at 60 Hz) and `workerCount = 1`. Single-threaded on
purpose: driving Box3D's task callbacks would need a scheduler shared with
erhe's, and the editor steps physics on the main thread.

## Future work

- [plans/physics.md](../plans/physics.md) - the end-to-end and interactive
  verification sweeps this backend still needs.
