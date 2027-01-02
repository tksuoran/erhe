# erhe_physics

Stability: stable

## Purpose
Thin abstraction layer over physics engines (Jolt Physics and Box3D, plus a null
backend). Provides interfaces for worlds, rigid bodies, collision shapes, constraints,
and debug drawing, allowing the rest of erhe to use physics without depending on
a specific engine.

## Key Types
- `IWorld` -- physics world: manages rigid bodies and constraints, steps simulation, debug draws;
  trigger (sensor) overlap callbacks via `set_on_trigger_enter()` / `set_on_trigger_exit()`
  (`Trigger_event`, dispatched at the end of `update_fixed_step()`; it names the characters that own the sensor
  or the other body, "Characters"); per-pair collision
  enable/disable via `set_collision_enabled()` (joint enableCollision = false); a new world's
  gravity is (0, -9.81, 0) on every backend, and `get_gravity()` reports the gravity the steps use
- `IRigid_body` -- rigid body with mass, velocity, damping, motion mode, transform, shared
  physics material / collision filter assignment
- `IRigid_body_create_info` -- parameters for creating a rigid body (shape, mass, physics material,
  initial velocities, gravity factor, sensor flag, shared material / filter, etc.); explicit mass 0
  means infinite mass (KHR_physics_rigid_bodies convention); without an explicit mass the body's
  mass is its shape volume times the material density
- `ICollision_shape` -- factory for shapes: box, sphere, capsule, tapered capsule, cylinder,
  tapered cylinder, convex hull, triangle mesh (static/kinematic bodies only), compound,
  uniform scaling, non-uniform scaled and center-of-mass offset wrappers; introspection for
  serialization/export: `get_shape_type()`, primitive parameters (`get_half_extents()`,
  `get_radius()`, `get_axis()`, `get_length()`, ...), wrapper `get_inner_shape()` /
  `get_scale()` / `get_offset()`, compound `get_children()`. `get_hull_reach()` of a convex hull
  is how far it reaches along a direction, and `get_hull_point_count()` how many points it has;
  equal hulls share both whatever points they were made of. The null backend keeps no hull and
  has neither. A box collides as it is authored:
  the Jolt backend creates it with no convex radius (Jolt's default 0.05 m would round its
  edges, so two boxes that meet would leave a groove along the seam and a ledge's top edge would
  sit below its face; touching box pairs take Jolt's EPA penetration path instead of the
  convex-radius one), and Box3D's box is a sharp hull. Convex hulls, cylinders and tapered
  shapes keep Jolt's default convex radius. `get_penetration_depth()`, the
  greatest penetration depth of two shapes at node-space transforms without a world or a body
  (0 when apart or touching). The Jolt backend runs `CollisionDispatch::sCollideShapeVsShape()`
  and the Box3D backend its own separation test (`doc/erhe/box3d_physics.md` "Overlap queries").
  Neither has an answer for two shapes that both hold a triangle surface (mesh, height field),
  which the engines do not collide; against one triangle mesh the depth is the deepest penetration
  through one of its triangles. The null backend has no answer for any pair
- `IConstraint` -- joint constraints: point-to-point and the generic six-DOF constraint
  (`Six_dof_constraint_settings`: per-axis limits incl. translation soft limits, position /
  velocity motors; frames in body node space, axes 0..2 translation, 3..5 rotation).
  `Point_to_point_constraint_settings` with `frequency` 0 is rigid (Jolt: zero-length distance
  constraint; Box3D: spherical joint); `frequency` > 0 is a spring pulling the pivots together
  with at most `max_force` (Jolt: six-DOF with free axes and translation position motors whose
  force limits clamp each axis; Box3D: motor joint linear spring with `maxSpringForce` clamping
  the magnitude). `solver_velocity_iterations` / `solver_position_iterations` raise Jolt's
  iteration counts for the constraint's whole island while it lives (Box3D ignores them)
- `Physics_material` -- shared material item, the carrier of how a kind of matter behaves:
  static/dynamic friction, restitution, the combine modes, linear/angular damping, wind
  receptivity and density are registered `erhe::property` properties (doc/erhe/property_system.md
  section 4.12), read through the typed accessors; a body without a material uses the
  `c_default_*` values; `IRigid_body::set_physics_material()` applies the damping to the body and
  re-derives a density-based mass; KHR_physics_rigid_bodies precedence in `combine()`
- `Collision_filter` -- shared collision-system filter item (allowlist / denylist of free-form
  system strings; Jolt backend interns at most 64 system names per world into uint64 bitsets).
  The three lists are registered `string[]` properties (`doc/erhe/property_system.md`
  section 4.21), read through `get_collision_systems()` and the two other getters; the
  editor's `Node_physics_system` observes the filter, so an edit from any writer recompiles the
  backend's snapshot
- `Physics_joint_settings` -- shared joint settings item, 1:1 with
  KHR_physics_rigid_bodies physicsJoints entries. It states one limit and one drive per degree
  of freedom as eleven registered properties per axis over the closed axis set `trans_x`,
  `trans_y`, `trans_z`, `rot_x`, `rot_y`, `rot_z` (66 in all,
  `doc/erhe/property_system.md` section 4.22), read through `get_axis_limits()` and
  `get_axis_drives()` as the `Constraint_axis_limit` / `Constraint_axis_drive` arrays
  `Six_dof_constraint_settings` is made of; the editor's `Joint_system` observes the item, so
  an edit from any writer rebuilds the live constraint
- `Physics_material`, `Collision_filter` and `Physics_joint_settings` are typed prims
  (`erhe::Typed`, `doc/erhe/item.md` "Prim classes"), each with its erhe class name as
  its fixed `typeName` token
- **The joint contract** (`joint_limits.hpp`): a joint is six per-axis limits
  (`Six_dof_constraint_settings::limits`, 0..2 translation, 3..5 rotation) in the D6 joint
  convention (PhysX D6, UsdPhysics rotX / rotY / rotZ): translation k is the offset of frame
  B from frame A along frame A's axis k, a fixed axis holding its authored value; rotation X
  is the twist about frame A's X axis; rotation Y and Z are the swing, each swing angle
  limited on its own (the pyramid form, half-angle `atan2(q_k, q_w)`); a free axis is not
  limited. This is what the settings mean on every backend. `get_contract_joint_limits()`
  states it as a `Joint_limit_shape`, so the contract is measured and drawn without a
  backend. A backend simulates the contract exactly or approximates it:
  `get_enforced_joint_limits()` below reports how, and
  `describe_box3d_incompatibility()` (`box3d_six_dof_classifier.hpp`, compiled into every
  build) says why Box3D would not simulate given limits exactly - the editor's Properties
  window shows it on joint settings and joints whatever backend it is built with.
- `get_enforced_joint_limits()` (`joint_limits.hpp`) -- the six-DOF limits the backend the
  library is built with actually enforces, as a `Joint_limit_shape`: per-axis translation
  ranges, the twist axis and range, and the swing model - `pyramid` (a range per swing axis,
  the swing half-angle `atan2(q_k, q_w)` clamped) or `cone` (a symmetric half-angle about the
  twist axis), and the translation model - `box` (a range per axis) or `sphere` (the
  distance between the frame origins confined to `distance`, the per-axis entries its
  bounding box). Both backends fix an axis at zero only, so a fixed axis authored at another
  value is first folded into frame A by `fold_fixed_axis_values()` (a translation always; a
  rotation while every translation axis is fixed, as the contract's `q_swing * q_twist` of
  the fixed angles) and the enforced shape reports the authored value
  (`restore_folded_fixed_values()`). Jolt: twist about X, pyramid swing about Y / Z, rotation
  ranges clamped to [-pi, pi], a range inside +-0.5 degrees locked at zero, one wider than
  +-179.5 degrees free. Box3D: the classified joint (weld; revolute twisting about its axis;
  prismatic; distance, a sphere of the inscribed translation reach with rotation free;
  spherical twisting about the classified twist axis with a cone of the widest limited swing
  reach about it, a universal joint's twist locked at zero; filter). `none`: the authored
  limits. `is_exact` is false where the enforced shape differs from the authored limits (the
  Box3D classification is not exact, a fixed rotation that could not fold). Implemented next
  to each backend's six-DOF factory, so a joint not built yet and a live one read the same
  shape.
  `measure_joint_coordinates(frame_a, frame_b, shape)` decomposes the relative pose of two world
  anchor frames the same way (translation in frame A and its length, twist about the twist
  axis, the pyramid swing angles and the cone angle of `q = inverse(q_a) * q_b = q_swing * q_twist`);
  `check_joint_range()` tests the coordinates against the shape with a tolerance;
  `pyramid_swing_direction()` is the twist axis turned by a pair of pyramid swing angles. The
  editor's joint constraint visualization draws with them (`doc/editor/tools.md`).
- `Joint_reach` -- pure projection of a target position onto the positions a point of a jointed
  body can reach while one six-DOF joint to a fixed anchor frame holds (`Joint_side` names the
  moving body's side; shapes point / circle / sphere / box, or unprojected for combinations it does
  not handle; a limited hinge range is narrowed by a configured angular margin); `step_toward()`
  moves a reachable point along the reach (circle arc inside the range, sphere great circle,
  straight line otherwise); used by the editor's interactive physics drags; tests in
  `test/test_joint_reach.cpp`, and `scripts/physics_drag_joint_sweep.py` checks the drags end to end
  against a running editor
- `ICharacter` -- a kinematic upright capsule moved by a wanted velocity, created by
  `IWorld::create_character()` from a `Character_create_info`; "Characters" below
- `Scene_query_filter` / `Scene_query_hit` -- the filter and the caller-owned result of
  `IWorld::cast_ray()` and `cast_shape()`; "Scene queries" below
- `IDebug_draw` -- line sink for `IWorld::debug_draw(IDebug_draw&, camera_position)`, implemented by
  the application over its line renderer (the editor's `Debug_visualizations`). The Jolt backend
  adapts `JPH::DebugRenderer` to it (`jolt/jolt_debug_renderer.hpp`, one process-wide instance
  because Jolt allows one; built with `JPH_DEBUG_RENDERER`), drawing bodies, constraints and
  constraint limits as wireframe lines; the camera position selects the shape level of detail
- `Transform` -- basis (mat3) + origin (vec3) transform representation
- `Motion_mode` -- enum: `e_none`, static, kinematic (non-physical/physical), dynamic.
  `e_none` is the default of the editor's `Node_physics.motion_mode` key property and
  means the prim simulates nothing, so a node carries a rigid body exactly while its
  effective mode is another one (`doc/erhe/property_system.md` section 4.26)

## Public API
- Factory pattern: `IWorld::create()`, `ICollision_shape::create_box_shape_shared()`, etc.
- `IWorld::add_rigid_body()`, `remove_rigid_body()`, `update_fixed_step(dt)`
- `IRigid_body::set_world_transform()`, `teleport()`, `set_linear_velocity()`, `set_motion_mode()`
  (Jolt: the body's object layer follows the motion mode, so a static body made dynamic
  collides with static bodies)
- `IRigid_body::set_collision_shape()` replaces a body's shape in place, outside
  `update_fixed_step()`: the broadphase bounds follow and constraints stay; an explicit mass
  is kept with the new shape's inertia, an implicit one is re-derived (Jolt: `SetShape()` plus
  new mass properties, a dynamic body is woken; Box3D: the shapes are destroyed and attached
  again, an inertia override is dropped). The editor swaps a node's scaled shape this way when
  the node's world scale changes (`doc/editor/physics.md`)
- `IRigid_body::clear_forces()` drops the forces and torques applied since the last step (Jolt:
  `MotionProperties::ResetForce()` and `ResetTorque()`; Box3D has no such call, so the body sums
  what was applied since the last step and applies the opposite). The editor calls it where it
  puts a body at rest
- `IRigid_body::get_world_bounds()`: the world space bounds of the body's shape at its current
  transform as an `erhe::math::Aabb` (Jolt: `Body::GetWorldSpaceBounds()`; Box3D: the union of
  its shapes' bounds at the body transform; null and a body without a shape: an invalid box)
- `IWorld::activate_bodies_in_box(world_box)`: wakes the sleeping dynamic bodies whose bounds
  overlap the box, outside `update_fixed_step()`. On Jolt a static body that moves, changes its
  shape or leaves the world does not wake what rests on it; on Box3D a shape change or a removal
  wakes every body touching the static body (`b3DestroyShape()` and `b3DestroyBody()` always
  do), a sleeping body woken that way without moving. A caller that changes a static body calls
  this with the body's old and new bounds (Jolt: `BodyInterface::ActivateBodiesInAABox()`
  over every layer; Box3D: `b3World_OverlapAABB()` collects the bodies, then each sleeping dynamic
  one gets `b3Body_SetAwake()`; null: nothing). The Box3D implementation is built only in a Box3D
  tree.
- `ICollision_shape::is_valid_scale()` / `make_scale_valid()`: whether the backend represents
  the shape under a scale exactly, and the nearest scale it does. Jolt answers with
  `Shape::IsValidScale()` / `MakeScaleValid()` (a sphere or capsule takes only a uniform scale,
  a cylinder only an equal scale across its axis, a compound no non-uniform scale of a rotated
  child, no shape a zero component); Box3D and the null backend take every scale (Box3D
  promotes a non-uniformly scaled sphere or capsule to a convex hull itself)
- The implicit mass (no explicit mass) is the shape volume times the material density on every
  backend: Jolt's shape mass properties, computed at Jolt's own density, are scaled to the
  shape volume first (`get_unit_density_mass_properties()` in `jolt/jolt_rigid_body.cpp`)
- `ICollision_shape` static factories for all primitive shapes plus convex hull and compound
- The convex hull factories return null for a point set the backend refuses (Jolt: an initial
  triangle too small, a hull error beyond its tolerance), with the backend's reason logged;
  callers leave the body without that shape (`test/test_convex_hull_jolt.cpp`)
- `initialize_physics_system()` -- one-time initialization

## Characters

`ICharacter` (`icharacter.hpp`) is a kinematic character: an upright (Y up) capsule that the
world does not simulate. It moves by the velocity its owner sets and collides with the bodies of
its world.

- `Character_create_info`: `radius`, `height` (feet to the top of the capsule, more than twice
  the radius), `max_slope_angle` (radians from up), `max_climb`, `mass`, `max_push_force`,
  `position` and an optional `collision_filter`.
- The position is the feet, the bottom point of the capsule, in world space. The capsule stays
  upright; facing is the owner's.
- The owner composes the velocity, gravity included (`set_linear_velocity()`): on walkable ground
  along the floor (no part along `find_walkable_floor()`'s normal), elsewhere with gravity; a
  velocity with a part out of the floor's normal faster than 1e-3 m/s is a jump. It calls
  `update(dt)` once per fixed step, before `IWorld::update_fixed_step(dt)` of the same step,
  outside it and never concurrently with it. `update()` sweeps the capsule by the
  velocity, slides it along what it hits, steps it up ledges up to `max_climb` while it walks
  into them - a stair walk lifts by `max_climb`, moves forward and down, and is undone when the
  point it then stands on (a nosing its forward test accepts included) lies more than
  `max_climb` (within 1e-3 m, a contact point's precision) above the feet at the step's start, so
  the highest ledge climbed is `max_climb` (ruling G9 of `doc/plans/simple_game.md`); the lift starts at the feet, so a ledge met while walking
  up a slope counts from the feet, which stand lower than the foot of its face - and keeps it on the floor (floor sticking) walking down slopes and steps of up to
  `max_climb` and over crests, whenever the set velocity, relative to the ground's velocity before
  the update, has no part out of the floor's normal before it (a jump has); a stick that lands
  on ground too steep to walk with no floor below is undone, so the character falls off an edge
  above a steep face instead of following the face down. An
  impulse it gives a dynamic body is integrated by the world step that follows.
- `get_linear_velocity()` returns the velocity that was set. `get_achieved_velocity()` is the
  displacement of the last `update()` divided by its `dt`, the velocity the character actually
  moved at; it is zero before the first `update()` and after a teleport.
- `set_position()` teleports: it places the feet without sweeping and refreshes the ground state
  at the new place.
- The ground state (`Character_ground_state`, after Jolt's) is `on_ground` (standing on ground
  no steeper than `max_slope_angle`), `on_steep_ground` (supported only by steeper ground; the
  owner keeps applying gravity there so the character slides down), `not_supported` (touching
  something that does not hold it up) or `in_air`. `is_supported()` is true for the first two.
  `get_ground_normal()`, `get_ground_velocity()` and `get_ground_body()` describe the touched
  ground; `get_ground_body()` is null when nothing is touched or the body has left the world.
  Steep contacts the character cannot slide off (the two edges of a slot narrower than the
  capsule) support it: `on_ground`, as in Jolt. `find_walkable_floor()` is the floor's normal: on
  walkable ground the average of the walkable contacts' normals (the ground normal also averages
  steep ones), on steep ground that of walkable ground within `max_climb` below the feet, cast
  from the bottom sphere's center (a stair nosing, the foot of a slope), none otherwise.
- Collision: the character collides with every non-sensor body that a body carrying its
  `collision_filter` would collide with ("Scene queries" states the test). Sensors never block
  it. The filter is compiled when it is assigned, at creation and by `set_collision_filter()`,
  which is how an edit of the filter reaches the character, as for `IRigid_body`. Dynamic bodies do not push the character.
- Pushing (`character_push.hpp`, the same on both simulating backends): after its move, each
  `update()` gives every dynamic body it touches the impulse that brings the body's velocity at
  the contact, along the contact normal, up to the character's set velocity (with the body's
  effective mass at that point), at most `max_push_force * dt` per body over all of that body's
  contacts (`Character_push_budget`, 64 bodies). A dynamic body it stands on also gets
  `mass * gravity * dt` at the ground point, and the push on that body loses its part along
  gravity, so the ground carries the weight and nothing more in that direction. Sensors and bodies the collision filter rejects are
  never pushed.
- Its bodies (`character_bodies.hpp`, `Character_bodies`, the same code on both simulating backends):
  `get_body()` is a kinematic capsule at the character's capsule, made with
  `IRigid_body_create_info::character` and `character_role` `body`; with
  `Character_create_info::touch_sensor_margin` a sensor capsule that much larger, role `touch_sensor`
  (`get_touch_sensor()`), comes with it. Both are placed at the feet by `teleport()` after every `update()` and
  `set_position()`, and never sleep. `do_character_bodies_interact()` decides every pair with a character's
  body, for contacts and sensor overlaps alike, whatever the bodies' motion types: a character's body interacts only
  with a sensor that is no character's and with another character's touch sensor; a touch sensor only with another character's body. So
  nothing collides with a character's body (no dynamic body rests on it or is pushed by it, no character is
  stopped by it), a sensor reports it with the character in `Trigger_event::other_character` (a touch sensor's
  events name its own character in `sensor_character`), and a character's moves, stair walks and floor casts
  never see a character's body (`Query_characters::ignore`). Scene queries hit a character's body unless
  `Scene_query_filter::characters` is `ignore` or it is the `ignored_body`. Trial placement
  (`IWorld::would_body_intersect_world()`) counts neither a character's body nor any sensor as an obstacle. The null
  backend's character has no bodies.
- The character is destroyed before its world.

Backends:

- Jolt: `JPH::CharacterVirtual` and the steps of its `ExtendedUpdate()`, run by erhe between
  `StartTrackingContactChanges()` and `FinishTrackingContactChanges()` for the floor sticking
  rule above (`jolt/jolt_character.cpp`), with stair stepping up `max_climb`, stick to floor down
  `max_climb`, a supporting volume of the
  bottom hemisphere, Jolt's active-edge test for triangle meshes, and no `mEnhancedInternalEdgeRemoval`:
  with it on, at a convex edge between two steep triangles (a terrain ramp's foot corner) a face hit drops the
  neighbouring triangle's edge contact, leaving only the face plane, and the sweep that validates each move then
  meets that edge and cuts every slide to zero, so the character stops dead. With it off, internal edges are
  removed only by the active-edge test within one welded triangle mesh: a ghost contact at the seam between the
  sub-shapes of one compound body, or at an edge of a mesh with unwelded vertices, is not removed (the flat seam
  of a compound of two abutting boxes is walked level, see the tests below). The character uses the world's
  temporary allocator, so a steady-state `update()` allocates nothing of its own. The character
  is created with zero `mMass` and `mMaxStrength`, since `CharacterVirtual` pushes once per contact
  in each of its moves (up to three times the bound per step, through the stair
  walk's moves), and erhe pushes from `GetActiveContacts()` after the update. A stair
  walk is undone with `SetPosition()` and `RefreshContacts()`, as a stick is. Two runs of the same inputs
  give bit-equal positions (Jolt is built with `CROSS_PLATFORM_DETERMINISTIC`). The bodies are
  `Jolt_rigid_body`s in the object layer `CHARACTER` (a broad phase layer of its own), which pairs with
  `NON_MOVING` and `MOVING` (the layers that hold sensors; `Jolt_world::OnContactValidate()` rejects the pairs the
  rule above does not keep, and Jolt pairs a kinematic body with no static body but a sensor) and
  with `CHARACTER` (touch sensors); `set_motion_mode()` keeps a body of the `CHARACTER` layer there; the character's own queries run in the query layer `CHARACTER_MOVER`, which
  pairs with `NON_MOVING` and `MOVING` only. They are placed as `JPH::CharacterVirtual`'s inner body is
  (`SetPositionAndRotation()` without activation) but are not that inner body, whose user data is the
  character's: the world reads every body's user data as its `Jolt_rigid_body`.
- Box3D: `Box3d_character` (`box3d/box3d_character.cpp`), erhe's update on Box3D's mover
  queries after Box3D's mover sample. It gathers the planes of the shapes within 0.02 m of the
  capsule (`b3World_CollideMover()` with the capsule grown by that margin), solves the rest of
  the move against them (`b3SolvePlanes()`), casts the solved move (`b3World_CastMover()`) and
  repeats, at most five times; a solved move shorter than 1e-5 m is not made, so a character at
  rest keeps its exact position and the slowest it moves is 1e-5 m / `dt`. At most 64 contacts
  are kept; past that a deeper contact replaces the shallowest one. Box3D gives one plane per
  touched triangle or shape with the normal of its closest feature, so each contact also gets
  its face's normal (the triangle's of a mesh, the hull face's that holds the point) and is a face
  contact when the two agree within 0.8 degrees. An edge or vertex contact lying on another contact's face,
  its boundary included (the shared edge of two triangles, the seam where two pieces meet, a
  piece's edge on another's coplanar face), is dropped, as Jolt's active-edge test
  does; with no face contact at a crease the edge contacts stay, with their own normals. The slope of a contact is judged by its face's normal, or by its own when
  that points more up (a convex edge, a stair nosing). Ground steeper than `max_slope_angle`
  adds a vertical plane, placed before the contact's own plane so the solver removes the move
  toward the slope before the slope can turn it upward, so walking into it does not climb it
  while gravity still slides the character down; off walkable ground the move first loses its
  part toward steep contacts, as `CancelVelocityTowardsSteepSlopes()` does on Jolt. The ground
  state follows `JPH::CharacterVirtual`: the gathered planes are the contacts, those below the
  center of the bottom sphere support the character unless it moves away from them (faster than
  1e-4 m/s along the normal, relative to the body), and the ground normal and ground velocity
  average the supporting contacts up to 85 degrees from up; sliding contacts support it when a
  unit move down solved against them as touching planes gets less than 0.6 of a step's worth
  (Jolt's test). Floor sticking (the rule above) casts down `max_climb` and lands, and supports
  there without the moving-away test; an undone landing reads its contacts without that test
  too, as Jolt's `RefreshContacts()` does. Stairs: a supported
  character short of its horizontal move and moving into a contact too steep to walk moves up
  `max_climb`, forward by the missing part (at least 0.02 m) and down, and keeps that when it
  lands at least 0.01 m higher on walkable ground, or on a nosing with walkable ground 0.15 m
  further ahead, and the point it stands on is within the climb rule above. It pushes from the
  contacts it ends the update with. Only mesh and hull contacts get a face normal
  of their own; erhe creates no height-field or compound-mesh shapes on Box3D. The contacts sit in fixed-capacity arrays and Box3D steps single-threaded, so a
  steady-state `update()` allocates nothing and two runs of the same inputs give bit-equal
  positions. The world's custom filter callback applies the bodies' rule above to contacts and sensor
  overlaps, and the character's mover queries and floor cast skip every character's body
  (`Box3d_world::get_query_body()` with `Query_characters::ignore`).
- null: `Non_colliding_character` (`non_colliding_character.hpp`), which moves by velocity
  times `dt`, touches nothing and reports `in_air`.

Tests: `test/test_character.cpp`, run on both simulating backends (standing, slopes under and
over the limit, sticking to a slope walking down, sliding down steep ground, a wall, a ceiling, pushing within the force bound, the collision filter, a
sensor, falling off an edge, falling at g off an edge above a steep face at 240 Hz, a triangle mesh floor,
a tessellated flat mesh floor, two abutting boxes, the seam of a compound of two abutting boxes and a
box edge ending on another box's coplanar top walked at a constant feet height and on the ground every
step, a tessellated 30 degree mesh slope walked up and down diagonally across its edges at 240 and
60 Hz on the ground every step with the capsule's gap to the plane within the 0.02 m contact distance
(Jolt's character padding, Box3D's contact margin), a tessellated 50 degree mesh
ramp not climbed, a ledge of `max_climb` climbed and one 0.02 m higher not, a sweep of ledges climbed
from 0.05 m to `max_climb` and none from 0.02 m above it to the capsule's height, the ground body leaving the world and being
destroyed, the achieved velocity, teleport, determinism, the push bound per update and per body,
a dynamic body too heavy to move, standing on a dynamic body, rising off the floor, more contacts
than the Box3D character keeps, a sensor reporting the character's body entering and leaving where the capsule
meets it, its body holding up no dynamic body and stopping no other character, a touch sensor reporting the other
characters' bodies only, scene queries hitting its body unless it is ignored, a static sensor reporting it, trial
placement seeing no character's body and no sensor, a sleeping dynamic box its body passes through staying asleep
and in place, sliding past the foot corner of a 50 degree ramp of a terrain-like mesh).

## Scene queries

`IWorld::cast_ray(origin, translation, filter, hit)` and
`IWorld::cast_shape(shape, start, translation, filter, hit)` report the closest hit along the
translation into the caller-owned `Scene_query_hit` and return its `has_hit`. `start` is the
shape's node-space transform, as for a body. A hit carries the fraction of the translation, the
distance, the world space contact point on the hit body, the hit body's unit surface normal and
the body; a miss carries fraction 1 and the translation length as the distance. A cast that
starts inside a convex body hits it at fraction 0, with an undefined normal; a cast that starts
inside a triangle mesh body does not hit that mesh from within. Both are called outside
`update_fixed_step()`.

`Scene_query_filter` selects the bodies: never a sensor, never `ignored_body`, no character's body
when `characters` is `Query_characters::ignore` ("Characters"), and only the
bodies that a body carrying `collision_filter` collides with in the simulation (the same
allow-list / deny-list test and layers; no filter collides like a body without one). The filter
is held by `shared_ptr`, as bodies hold theirs. The world compiles it at its first use, which
allocates once, and re-reads its lists at each cast, so an edit is seen by the next cast.

- Jolt: `NarrowPhaseQuery::CastRay()` / `CastShape()` with a closest-hit collector, the broad phase and object layer filters of the query layer
  `MOVING` (`CHARACTER_MOVER` when the filter ignores characters) and `Jolt_query_body_filter` (sensor, ignored
  body and the collision group test of `Jolt_group_filter`). Triangle back faces are not hit.
- Box3D: `b3World_CastRay()` / `b3World_CastShape()` with a callback that skips sensors, the
  ignored body and the bodies the filter test rejects, and keeps the closest hit. The cast shape
  becomes convex proxies placed as its body shapes would be (`append_cast_proxies()`): a
  compound casts each child, a triangle mesh casts nothing. Triangle back faces are not hit. A
  sphere or capsule ends 3.75 to 5 mm into the surface along the hit normal, a hull 5 to 6.25 mm
  short of it ("Box3D backend" table).
- null: no hit.

Tests: `test/test_scene_queries.cpp`, run on both simulating backends.

## Dependencies
- External: glm, Jolt Physics (when `ERHE_PHYSICS_LIBRARY=jolt`), Box3D (when
  `ERHE_PHYSICS_LIBRARY=box3d`)
- erhe::geometry, erhe::item, erhe::log, erhe::math (`Aabb`), erhe::primitive, erhe::profile; no rendering library (debug draw goes through `IDebug_draw`)

## Notes
- Backend selected at CMake time: `jolt/` directory has Jolt implementations, `box3d/` has
  Box3D implementations, `null/` has no-op stubs.
- All interfaces use virtual dispatch with static factory methods returning raw/shared/unique pointers.
- `Transform` uses `mat3 basis + vec3 origin` (not quaternion) to match Jolt's internal representation.
- `set_world_transform()` vs `teleport()`: `set_world_transform()` is motion-mode aware -- for
  `e_kinematic_physical` bodies it uses Jolt `MoveKinematic()`, which turns the position delta into a
  velocity (intended for interactive dragging that should push other bodies). `teleport()` always sets
  the pose directly (`SetPositionAndRotation`, `DontActivate`) with no induced velocity, regardless of
  motion mode. Use `teleport()` to snap a body to a newly authored pose (joint create/flip, editor
  move) so the simulation does not react with a corrective impulse or kinematic velocity injection.
- Rigid body ownership is managed externally; the world does not own bodies.
- Joints in a hit (Jolt): a hit can pull a joint apart for a few steps. Jolt collects the active joints at the start
  of a step, so the joints of a sleeping body that a hit wakes are not solved in that step: the body moves freely for
  one step (11.5 mm at 2.8 m/s). A hit whose direction is close to the joint's own leaves a smaller error, since contacts
  and joints share the solver's iterations. The position solver closes both within about 6 steps.
- Activation on entry to the world: a body at rest is added asleep, so opening a scene does not set
  its contents in motion; a body that already holds a non-zero linear or angular velocity is moving
  and is added active. Both cases are decided in `IWorld::add_rigid_body()` from the body's own
  velocity, so a velocity taken from a create info, from a `set_linear_velocity()` call made before
  the body joined the world, or from a body that left and re-entered the world is treated the same.
  Jolt requires this: a sleeping non-static body holding a velocity trips `Body::ValidateMotion()`
  in an asserts-enabled build, and a body added asleep is never integrated, so its velocity is
  silently dropped. Assigning a non-zero velocity to a sleeping body that is already in the world
  wakes it (Jolt's `BodyInterface` does this itself). The Box3D backend enables a body on
  `add_rigid_body()` (which wakes it) and puts a body at rest back to sleep; a disabled Box3D body
  has no velocity state, so `Box3d_rigid_body` holds the velocity of a body outside the world and
  applies it on entry. The null backend never simulates and has no activation state: its
  `is_active()` is always false.
- Unit tests live in `test/` (`-DERHE_BUILD_TESTS=ON` -> `erhe_physics_tests`). The suite
  builds for the simulating backends (`jolt`, `box3d`). Every build runs the
  backend-neutral tests, which step a real `IWorld` through the interface (body
  activation, trial-placement overlap queries, six-DOF joints: the fold of a fixed
  translation, a distance range, acceleration-mode position and velocity drives, the
  character, the scene queries). A
  `box3d` build adds the Box3D-specific
  tests: pure logic (hull builder, shape descriptors, collision filter table, six-DOF
  classifier) and the activation / sensor events `Box3d_world` synthesizes. A `jolt`
  build adds the `*_jolt.cpp` tests: convex hulls, enforced joint limits, penetration
  depth, shape scale.
- KHR_physics_rigid_bodies support, its design and its known limitations are described in
  `doc/erhe/khr_physics_rigid_bodies_support.md`. Jolt-imposed limits: triangle mesh shapes are
  static/kinematic only; sensors must be non-static to detect static bodies (callers create
  static triggers as kinematic non-physical); six-DOF angular soft limits fall back to hard
  limits. A drive's `Drive_force_mode` is honored by both backends: Jolt's
  `MassNormalizedStiffnessAndDamping` springs are the acceleration mode, and Box3D's
  frequency / damping ratio springs are that mode already, a force mode drive being converted
  with the effective mass of its axis. A velocity drive is a finite-gain viscous coupling
  (`damping * (target - v)`) while both engines' motors are velocity constraints bounded by a
  force, so each backend's constraint re-derives the bound from the current velocity error
  before every step (`prepare_step()`, called by the world; `velocity_drive_gain()`). Box3D's
  own limits are in the table below.

## Box3D backend

Selected with `ERHE_PHYSICS_LIBRARY=box3d`; sources in `box3d/`. The authoritative
deferred/unsupported list is the header comment block in `box3d_world.hpp` -- reproduced
here, and to be kept in sync with it.

`doc/erhe/box3d_physics.md` describes this backend: how it is built and verified, and the
Box3D behaviors the mapping has to respect (hull edge budgets, the baked shape transform,
the joint def cookie, filter change detection, the event model). Read it before doing
anything non-trivial here.

| Feature                              | Status                    | Why |
| ------------------------------------ | ------------------------- | --- |
| `IWorld::debug_draw`                 | no-op                     | `b3World_Draw` and its `b3DebugDraw` callbacks are not wired to `IDebug_draw` (a wiring gap, not a capability gap) |
| `save_state` / `restore_state`       | not implemented, warns    | Box3D exposes no world snapshot API |
| static friction                      | ignored, dynamic used     | `b3SurfaceMaterial` carries a single friction |
| independent 6-DOF joints             | approximated              | Box3D has no generic six-DOF joint |
| universal joints (2 rotational DOF)  | spherical, twist locked   | no equivalent; a locked swing-twist twist admits every swing, a Hooke joint does not |
| multi-axis translation limits        | distance joint, warns     | with rotation free: the sphere inscribed in the ranges; otherwise a prismatic joint along the widest axis |
| independent swing limits             | one cone, warns           | the cone spans both swing axes with the widest reach |
| rotation limits beyond +/-0.99 pi    | clamped                   | Box3D range limit |
| soft limits                          | weld only, warns          | the other joints' limits are hard; the base constraint softness would soften the anchor too |
| position drive max force             | dropped, warns            | the revolute / prismatic / spherical springs are unbounded |
| velocity drive gain                  | per-step motor force cap  | Box3D motors are velocity constraints; `prepare_step()` sets the cap to `damping * abs(target - v)` |
| nested offset-center-of-mass         | ignored, errors           | Box3D carries the center of mass on the body |
| rotated mesh inside a compound       | rotation ignored, warns   | `b3CreateMeshShape` takes a scale but no transform |
| mesh on a dynamic body               | forced static, errors     | Box3D has no `b3ComputeMeshMass` |
| non-uniform scale on sphere/capsule  | inscribed hull            | an ellipsoid is not representable |
| non-uniform scale over a rotation    | approximated, warns       | the exact result is a shear; same as Jolt |
| collision systems per world          | 64                        | interned into a uint64 bitset |
| body woken without moving            | reported on first move    | synthesized from `b3BodyMoveEvent` |
| resting body added with joints       | enters awake              | sleeping a body sleeps its whole island |
| six-DOF joint softness               | stiffest the step allows  | `constraintHertz` asks for more than Box3D's clamp (a quarter of the substep rate); Box3D's soft joints are stiff relative to the effective mass at the joint, which is tiny across the swing plane of a body hanging far from its joint, so the 60 Hz default gave way ~2 mm per newton there |
| static shape change or removal       | wakes the touching bodies | `b3DestroyShape()` and `b3DestroyBody()` always wake them, so a terrain stroke wakes every body resting on a rebuilt chunk |
| height fields                        | not exposed               | erhe has no height field shape type |
| `ICharacter`                         | `Box3d_character`         | Box3D has mover queries and no character; stair stepping, floor sticking, the ground state and pushing are erhe's ("Characters") |
| character contacts per update        | 64                        | fixed capacity, so `update()` does not allocate |
| `cast_shape` of a triangle mesh      | no hit                    | Box3D casts convex proxies only |
| `cast_shape` distance                | one-sided, 1.25 mm wide   | `b3ShapeCast()` advances to a core separation of `max(B3_LINEAR_SLOP, total radius - B3_LINEAR_SLOP)` (slop 5 mm) and stops within a quarter slop above it: a sphere or capsule ends 3.75 to 5 mm into the surface along the hit normal, a zero-radius hull 5 to 6.25 mm short of it |

Backend-specific design notes:
- **Collision shapes are descriptors.** Box3D has no standalone shape object -- shapes are
  created onto a body -- while an erhe `ICollision_shape` exists before any body and is shared
  between bodies. So `Box3d_collision_shape` owns what Box3D resources it can (`b3HullData`,
  `b3MeshData`) and materializes shapes onto a body on demand via `attach_to_body()`. A
  compound attaches each child to the same body, which is what Box3D recommends for runtime
  compounds.
- **Events are synthesized per step.** Box3D buffers events in the world rather than calling
  listeners, so `update_fixed_step()` reads them back after the step. Activation has no
  listener at all and is diffed out of the `b3BodyMoveEvent` stream; sensor touches are
  reported per shape pair and are counted per body pair so a compound visitor produces one
  enter and one exit, as with Jolt.
- **Materials resolve per contact pair.** A combine mode belongs to the pair, so friction and
  restitution are mixed in the world's friction / restitution callbacks from immutable
  per-material snapshots (`Box3d_material_registry`, looked up by `userMaterialId`); a body
  without a material is stamped with the default-material snapshot. The material's density
  is the shape density, so Box3D's mass from shapes is the density-derived mass;
  `set_physics_material()` updates density and damping and, while the body has no explicit
  mass, re-derives the mass.
- **Collision filtering runs through the custom filter callback**, not Box3D category/mask
  bits, since erhe's collision-system allow/deny lists cannot be expressed as bits. Per-pair
  collision exclusion (joint `enableCollision = false`) uses Box3D filter joints, which exist
  for exactly that.
- **Trial-placement queries and `get_penetration_depth()` measure the separation themselves**
  (`box3d_overlap_query.hpp`, `doc/erhe/box3d_physics.md` "Overlap queries").
- **Shape geometry is read back from the live shapes** (`b3Shape_GetHull` and friends) rather
  than kept alongside: Box3D bakes a shape's creation transform and scale into the shape, so
  the getters return geometry already in the body frame.
- KHR_physics_rigid_bodies six-DOF constraints are mapped onto Box3D's concrete joint types by
  `box3d_six_dof_classifier.{hpp,cpp}` (weld / revolute / prismatic / spherical / filter),
  which is pure logic and unit tested; it sits outside `box3d/` and is compiled into every
  build, so any build can report Box3D compatibility.
