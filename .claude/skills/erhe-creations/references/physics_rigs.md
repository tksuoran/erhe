# Physics rigs: joints, ragdolls, load-bearing motors

Joint plumbing and motor-driven standing rigs. Reference code:
creations 7-8 (ragdoll rumble, glass audience) and 14 (spider
sentinel - motor-held STANDING ragdoll). Plant sway rigs live in
references/vegetation.md; deterministic settling in
references/settling_rock_piles.md.

## Physics (creations 7-8 carry reference code)

- Shapes with `motion_mode="dynamic"`; per joint create TWO coincident
  anchor child nodes (`common.anchor`, world positions), `settle()`,
  then `create_joint node=anchorA connected=anchorB
  settings_name=<library settings>`. Limits: lock linear = all axes
  0..0; hinge = lock 2 angular + range on one; ball = range on all 3;
  weld = everything locked; pendulum-to-world = no connected node.
- A scene simulates only while it plays: `c.play_physics()`
  (`physics_play`) starts a play and wakes every dynamic body;
  `c.stop_physics()` (`physics_stop` keep) ends it with the nodes where
  the simulation put them, `c.stop_physics("revert")` puts them back.
  A playing scene refuses edits (a camera move, a new node) and a stopped
  scene refuses `wake_physics()` and `apply_physics_force`: stop, edit,
  play again. Save only a stopped scene (the aftermath pose is kept).
- Pure-visual child parts: `strip_physics(node_id)`.
- `apply_physics_force` pokes a dynamic body (force / torque / impulse +
  optional world `point`). Impulses act immediately; forces last one
  fixed step (re-apply for a sustained push).
- `edit_physics_body` initial-velocity gotcha: `linear_velocity` only
  stores into the create info, and a shape edit in the SAME call
  recreates the body BEFORE it lands. Two calls: first
  `{linear_velocity, mass, ...}`, then `{shape, ...}` to trigger the
  recreation that applies it.

- A SAVED joint needs a body on both sides: glTF cannot store a
  world-anchored joint (the exporter skips it with a warning), so hang
  test pendulums from a static post body (creation 23).
- `create_physics_joint_settings` axis lists are booleans; 0 / 1 integers
  make the handler throw a JSON type error.
- The physics export log's "N shapes" counts implicit shapes only; a convex
  hull collider rides the mesh and round-trips fine with 0 shapes reported.
- Jolt at its default solver iterations (10 velocity / 2 position): a ball
  joint with swing AND twist limited separates at the pivot where both
  limits engage together - ~15 mm at 2.6 m/s, ~28 mm at 3.7 m/s on a 1 kg
  box on a 0.55 m arm (hinges hold within ~2 mm); stress impulses in
  scripted checks stay near 1.3 m/s.

## Load-bearing motor rigs (creation 14 carries reference code)

Rest-pose motor drives are strong enough to act as MUSCLES, not just
sway springs: creation 14's 50-part ragdoll spider STANDS under full
gravity on motorized leg joints (and staggers + recovers from an
apply_physics_force shove).

- Explicit masses are essential for motor sizing. Create every part
  `motion_mode="none"`, pose it, then attach the body with
  `create_physics_body shape="auto" mass=<explicit>` (gravity_factor
  stays 1 - the point is to carry the weight). (`edit_physics_body`
  mass edits DO rescale inertia since 2026-08-08, so post-hoc mass
  tuning is safe too.)
- Size stiffness per joint from its static hold torque = (weight share
  at the contact point) x (horizontal lever from joint to contact), for
  ~0.02 rad of sag; graduate along the limb (spider hip 2400 -> toe 100
  Nm/rad). `max_force` ~5x hold torque makes a real shove yield the
  motors visibly before recovery. Drives on all 3 angular axes,
  position_target 0, limits ~+/-0.45 rad, linear locked.
- Feet/contact ends: place the authored pose so free-end tips just touch
  the floor (compute the drop analytically from the limb tables); the
  closed contact chain makes the stance much stiffer than open-chain
  spring sag suggests (measured: 24 mm sag on a 0.46 m stance).
- Pose probes: "tilt from world up" is useless for capsules rotated off
  +Y (reads 90 deg forever). Gate standing on height + drift from the
  REST rotation, and gate recovery on the body axis ELEVATION only
  (yaw-insensitive) - a shoved creature legitimately re-plants facing a
  new heading. A shove also slides it 1-2 m: re-frame the aftermath
  camera on the body's actual position, not the build position.

## Collision chains: Newton's cradle (creation 21 carries reference code)

Momentum passed ball to ball needs each collision solved on its own.

- Rig per ball: dynamic node with `create_physics_body shape="sphere"`
  (a hull of the faceted render mesh deflects contacts), explicit equal
  mass, and a hinge (linear locked, angular x/y locked, z free) from a
  "Hinge" anchor under the ball to a "Pivot" node under the frame
  (`c.joint(hinge, connected_node_id=pivot)`).
- **A world-anchored joint needs a connected node that stays put.**
  A joint re-captures both frames whenever its constraint is
  rebuilt (a viewport drag of the body rebuilds it), and without a
  connected node the world-side frame is the joint node's own world
  pose. With the anchor under the dragged body, the pivot travels with
  the drag (measured: the pivot went from z 0 to z 0.037 and the ball
  settled out of the row plane). Point `connected_node_id` at a node
  with no rigid body on its ancestor chain (it then anchors to the world
  at that node's frame) or at a node under the static frame body.
  Creations 7-8 still use the anchor-only form. Visual threads/caps are
  motion_mode "none" children of the ball.
- One shared physics material: restitution 1 with combine maximum,
  friction 0, linear and angular damping 0.
- Jolt (default backend) solves every contact inside its speculative
  contact distance (2 cm, Jolt default, not overridden by erhe) in the
  same velocity solve, so touching balls share the impulse: with a
  0.5 mm gap balls 2-5 all swung off together to 0.16 m and ball 1
  bounced back. The gap must exceed that distance plus one fixed step
  of travel (steps are 240 Hz): 2.2 cm gap -> far ball reaches 0.408 m
  of the 0.410 m lift.
- Box3D transfers cleanly with the 0.5 mm gap (far ball 0.406 m;
  creation 21 picks the gap with `--jolt` / `--box3d`); the
  2.2 cm gap also works there (0.400 m, middle balls follow through
  about 4 cm).
- Jolt applies restitution only above 1 m/s approach speed (Jolt default
  `mMinVelocityForRestitution`); lift the first ball high enough that
  impact speed stays well above it (40 deg on a 0.64 m pendulum gives
  about 1.7 m/s).
- Verify transfer numerically, not by eye: under the manual clock step
  0.02 s at a time and print every ball's row-axis displacement
  (`capture_far_ball_peak` in creation 21); the step where the far ball
  stops rising is also the action screenshot.
- Drags of a jointed ball must not pull its hinge apart:
  `scripts/physics_drag_joint_sweep.py [--box3d]` rebuilds the cradle per
  case and fails when a hinge separates by more than 1 mm.
