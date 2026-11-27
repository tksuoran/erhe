# Shadows

Working notes for shadow work; the design is in `doc/erhe/shadows.md`.

## Verify script and GPU test traps

- The floor's indirect light under a caster depends on the caster's
  height (0 under a slab 1 m up, about 18 % of the open value 1.5 m up
  and higher, in the scene of `scripts/shadow_tint_verify.py`). A check
  that compares the light under two casters keeps them at the same
  height, or measures the occluded value per height.
- A mesh built from a triangle soup without a color attribute has
  all-zero vertex colors. Any shader variant that reads the material
  color multiplies by them: test meshes carry a white color attribute
  (`shadow_gpu_test_fixture.cpp` `make_box_mesh()`).
- `standard.frag` and its includes are loaded from `res/shaders` at run
  time: a shader edit needs no rebuild of the tests or the editor.
