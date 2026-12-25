# ID renderer coverage

Status: proposed

This plan extends `doc/editor/rendering.md` ("ID renderer") with the coverage
its picking path still lacks.

`scripts/foliage_wind_verify.py` drives `src/editor/renderers/id_renderer.{hpp,cpp}`
through the MCP tool `pick_at`: it compares the ID hits of a swaying tree with
those of the CPU raytrace. A click that selects, the readback ring and the
primitive and triangle ids have no automated check. The failure modes to look for are mouse picking that returns no hit, a wrong
hit or random IDs, and an abort on the first picking attempt.

Acceptance: a left click on a mesh in the 3D viewport selects it; the readback
ring (4 entries) cycles without stalling; the primitive index and triangle ID
match the picked surface.
