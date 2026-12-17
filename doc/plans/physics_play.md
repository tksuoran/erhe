# Physics play proposals

Status: proposed

The current play controls, edit gate and animation exclusivity are in
`doc/editor/physics.md` "Play", "Controls" and "Animation and physics on one node".
Backend work is in `doc/plans/physics.md`.

- Combine animation and physics on one node. Candidate uses include animated
  platforms, blending a dynamic body with a clip, handing an animated pose to
  a ragdoll, posing a character with a clip, and channels on physics values.
  Allowing an expression on a physics-driven transform also needs a rule for
  how its result combines with the simulated pose.
- Add pause and single step to a physics play.
- Restore enough simulation state for exact replay after Revert. The current
  Revert restores authored poses and places bodies at rest. Jolt's
  `IWorld::save_state()` and `restore_state()` can carry activation and
  contact state.
- Scope the edit gate to the playing scene or to edits that affect simulation.
  The former requires each edit to identify its scene. The latter requires
  operations and properties to declare their effects on simulation.
- Offer a shared transport for physics and the scene sequence. A shared Play
  starts both transports, and Revert would need a defined playhead destination.

## Verification follow-ups

- In a USD-enabled build, check stopped body and joint placement after a save
  and reload, the keep and revert paths on a node with an authored xformOp
  stack, and a loaded node that has both a rigid body and animation.
- Check why the cairn in `scripts/creations/creation_17_rock_piles.py` slumps
  from its fifth course. Compare with a baseline that can build the cairn.
