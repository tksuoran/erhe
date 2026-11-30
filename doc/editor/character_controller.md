# Character controller

Stability: experimental

The character controller moves a game character, the player's or a bot's,
through a scene's physics world. It is the game-facing layer over
`erhe::physics::ICharacter` (`doc/erhe/physics.md` "Characters"): it turns a
`Character_input` into the velocity the character is given at each fixed
step. The code lives in `src/editor/game/`.

## Types

All in namespace `editor`. They depend on `erhe::physics`, glm and the
standard library only, so `editor_game_tests` (`src/editor/game/test/`)
builds them without the rest of the editor.

- `Character_input` (`character_input.hpp`): what a driver asks for one
  fixed step.
  - `move_direction`: the wanted move direction in world space on the
    ground plane; its y is ignored and a length over 1 is clamped to 1, so a
    shorter vector walks slower.
  - `facing_yaw`: the wanted facing in radians; empty keeps the facing.
  - `speed_scale`: 1 walks at `walk_speed`; clamped to
    `[0, max_speed_scale]`.
  - `jump_pressed`: true on the one step the jump is asked for. It is an
    edge: a driver whose button is held sets it on the step the button goes
    down, and a held button gives one jump.
- `direction_of_yaw()` / `yaw_of_direction()`: yaw 0 faces -Z, and a
  positive yaw turns counterclockwise seen from above (about +Y).
- `Character_settings` (`character_settings.hpp`): the values of one
  character ("Settings").
- `Character_state` (`character_state.hpp`): the character after its last
  step - the feet position, the achieved velocity (`ICharacter`'s), the
  facing yaw, `ICharacter`'s ground state, ground normal, ground velocity
  and ground body, and `steps_since_grounded` ("Ground"). `is_grounded()`
  is `steps_since_grounded == 0`, `is_airborne()` its negation.
- `Character_driver` (`character_driver.hpp`): the interface of who drives
  a character, with one call, `update(const Character_state&,
  Character_input&)`.
- `Character_controller` (`character_controller.hpp`): constructed from an
  `IWorld`, a `Character_settings`, the start feet position and yaw, and an
  optional collision filter; it owns the `ICharacter` it creates in that
  world and must be destroyed before the world. `update_fixed_step(input,
  dt)` runs one step; its precondition is `dt > 0`, `teleport(position, yaw)` places the feet without
  sweeping and stops the character, `get_state()`, `get_settings()` and
  `get_character()` read it.

## Step order

Each fixed step of length `dt`, under the scene's physics step:

1. Each driver's `update()` fills its character's `Character_input` from
   the character's state.
2. Each controller's `update_fixed_step(input, dt)` composes the velocity,
   calls `ICharacter::set_linear_velocity()` and `ICharacter::update(dt)`,
   and refreshes its `Character_state`.
3. `IWorld::update_fixed_step(dt)` steps the world, which integrates the
   pushes the characters gave dynamic bodies.

Every value the controller keeps between steps is a member, so a step
holds no container and allocates nothing. The ground probe's query filter
carries the character's collision filter, which the world compiled when it
created the character; a cast re-reads it without allocating ("Ground").
Two controllers fed the same inputs in two equal worlds end in bit-equal
states.

## Ground

The controller is grounded after a step when its own vertical velocity is
not upward and either `ICharacter` reports `on_ground`, or it reports
`on_steep_ground` and a ray from the feet straight down by `max_climb`
(`IWorld::cast_ray()` with the character's collision filter) hits ground no
steeper than `max_slope`. The second case is the round bottom rolling over a
stair nosing or resting at the foot of a steep slope with walkable ground
within the climb below, which the navigation mesh also counts as walkable.
The walkable normal is `ICharacter`'s ground normal in the first case and
the ray hit's normal in the second.

`steps_since_grounded` is 0 while grounded and counts the steps since the
last grounded step; it is `c_character_never_grounded` after construction or
a teleport away from walkable ground.

## Velocity model

Gravity is `IWorld::get_gravity()`, taken to point along -Y: its magnitude
`g` is `-get_gravity().y`, and the ground plane math treats +Y as up.

The controller keeps its own horizontal velocity and vertical velocity,
both relative to the ground it stands on. Each step:

- Facing: the yaw turns toward `facing_yaw` by at most `turn_rate * dt`,
  the short way round.
- Target: `move_direction` (y dropped, clamped to length 1) times
  `walk_speed` times the clamped `speed_scale`.
- Horizontal velocity: grounded, it moves toward the target by at most
  `ground_acceleration * dt` while there is a target and by at most
  `ground_braking * dt` toward rest without one. Airborne, it moves toward
  a target by at most `air_control * ground_acceleration * dt` and keeps its
  value without one.
- Steep ground: `ICharacter` (`doc/erhe/physics.md` "Characters") cancels
  the part of the given velocity that walks up steep ground, so the
  character slides down and does not walk up; the air rules below reset the
  own horizontal velocity to the achieved one once it leaves that ground.
- Jump: a request stays live for `jump_buffer_time` (rounded to steps) after
  the step it was pressed. It fires while live when the character is no more
  than `coyote_time` (rounded to steps) past its last grounded step and has
  not jumped since; the vertical velocity becomes `sqrt(2 * g *
  jump_height) - g * dt / 2`. The half step of gravity on the jump step
  keeps the apex at `jump_height` for any step length (within 0.005 m at
  30, 60 and 240 Hz).
- Vertical velocity: standing (grounded and `ICharacter` reports
  `on_ground`) it is 0; otherwise gravity lowers it by `g * dt` per step,
  down to `-terminal_fall_speed`.
- Composed velocity, standing: the horizontal velocity turned into the
  ground plane with its direction seen from above and its speed kept, so
  the speed along the surface is the walk speed uphill, downhill and
  across a slope, plus the ground velocity, plus `g * dt` into the ground along the walkable normal, which
  keeps the contact without creeping down a slope. Otherwise: the horizontal
  velocity plus the vertical velocity, plus the ground velocity while
  grounded.

After `ICharacter::update(dt)`:

- Landing (grounded after an airborne step): the new ground's velocity is
  subtracted from the own velocities, so they are relative to it.
- Grounded on `on_ground`: the vertical velocity becomes 0.
- Leaving the ground: the ground velocity is added to the own velocities,
  so the character keeps the motion of what it stood on.
- Airborne and not on steep ground: a vertical velocity the move did not
  achieve was taken by a ceiling or a floor, so the vertical velocity drops
  to the achieved one (never changing its sign); a horizontal velocity
  faster than the achieved one drops to the achieved one, the part a wall
  took.

## Settings

`Character_settings`, meters, seconds and degrees unless named otherwise.
Radius, height, maximum slope and maximum climb default to the navigation
settings' agent values (`doc/editor/navigation.md` "Settings").

| Setting | Default | Meaning |
|---|---|---|
| `radius` | 0.3 | Capsule radius |
| `height` | 1.8 | Feet to the top of the capsule |
| `max_slope` | 45 | Steepest walkable ground, degrees from up |
| `max_climb` | 0.4 | Highest ledge stepped up, deepest step stuck to walking down, ground probe length |
| `mass` | 70 | kg; presses on what the character stands on |
| `max_push_force` | 100 | N; the most it pushes a dynamic body with |
| `walk_speed` | 4 | m/s at speed scale 1 |
| `max_speed_scale` | 2 | Upper clamp of `speed_scale` (running) |
| `ground_acceleration` | 20 | m/s^2 toward the target speed while grounded |
| `ground_braking` | 30 | m/s^2 toward rest while grounded without input |
| `air_control` | 0.25 | Fraction of `ground_acceleration` while airborne |
| `jump_height` | 1.0 | Apex of a jump from level ground |
| `coyote_time` | 0.1 | Seconds after leaving the ground a jump still fires |
| `jump_buffer_time` | 0.1 | Seconds a jump request waits for the ground |
| `turn_rate` | 720 | Degrees per second toward `facing_yaw` |
| `terminal_fall_speed` | 50 | m/s; the fastest fall |

## Verification

`editor_game_tests` (`src/editor/game/test/test_character_controller.cpp`)
runs the controller on the backend's character at the editor's 240 Hz fixed
step on shapes built in the test; it is built when `ERHE_PHYSICS_LIBRARY` is
`jolt` or `box3d`, and both backends pass the same cases. Its cases:
acceleration to the walk speed and braking to rest, the speed scale and its
clamp, the move direction clamp, walking up and down a
ramp under the limit at the walk speed along the surface, stopping at a
ramp over the limit, sliding down steep ground and leaving it without
uphill velocity, standing on a ramp without creeping (ground normal and
ground body), stepping up a ledge, staying grounded walking down a ramp and
down stairs, falling off an edge at `g` and landing, the terminal fall
speed, the jump height at 30, 60 and 240 Hz, no second jump in the air, one
jump per press with the landing inside the buffer, coyote time and jump
buffering at their exact step counts, reduced air control, the horizontal
velocity kept in the air without input, a wall stopping and sliding the
character on the ground and taking its velocity in the air, a ceiling
ending a jump, the turn rate, pushing a dynamic box, a moving kinematic
platform (carried along, jumping from it and landing at rest on it, walking
off it with its velocity), a triangle mesh floor, teleport, and two runs of
the same inputs giving bit-equal states.

## Future work

- [../plans/simple_game.md](../plans/simple_game.md)
