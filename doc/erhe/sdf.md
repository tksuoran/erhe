# erhe_sdf

Stability: experimental

## Purpose
Signed distance function (SDF) library: a function object per primitive or
operation, a descriptor table that drives the geometry graph node and the
GLSL emitter, and the GLSL source emitter for the raymarched preview.
Always built (not gated by `ERHE_VOXEL_LIBRARY`). The design and the unit
plan are in doc/plans/geometry_graph/sdf3d.md.

## Key Types
Built in unit 1b: `Sdf_function`, `Sdf_scratch`, the descriptor record and
table, the GLSL emitter. Source files are listed in `CMakeLists.txt`; the
files of later units are empty until their unit fills them.

## Dependencies
- erhe::math (PUBLIC)
- glm (PUBLIC)

## Third-party material
`material_maker_license.txt` holds the MIT license of Material Maker, whose
SDF GLSL functions are ported (D12 of the plan).
