# Geogram in erhe

Stability: mostly stable

erhe uses [Geogram](https://github.com/BrunoLevy/geogram) as the backend of
`erhe::geometry`. Geogram's algorithms carry two constraints that erhe has to
satisfy from the outside: its process-global thread state permits only one
algorithm at a time, and its exact predicates require a compiler that does not
fuse their arithmetic. This document states both contracts, the guard erhe puts
in front of degenerate convex-hull input, and the infrastructure that names
where a thread is stuck when one of them is violated.

The upstream request that would let the first contract be relaxed is drafted in
`doc/reference/geogram_thread_safety_issue.md`.

## Build contract: no FMA contraction in Geogram

Geogram's geometric predicates use Shewchuk-style error-free transformations
plus exact orientation tests. A fused multiply-add (`a*b+c` with a single
rounding) changes the sign of a near-zero orientation determinant and breaks
them. Geogram states this itself: its Linux platform files set
`-frounding-math -ffp-contract=off` to disable automatic generation of FMAs,
which "would break exact predicates", and `delaunay_3d.cpp` carries the comment
`// locate_inexact() loops forever !`.

Geogram's `Android-generic` and `Darwin` platform configs are empty and omit
the flag, so erhe restores it for every non-MSVC compiler in the top-level
`CMakeLists.txt` right after the geogram `CPMAddPackage`:

```cmake
if (NOT MSVC)
    foreach (geo_target geogram geogram_third_party geogram_num_3rdparty)
        if (TARGET ${geo_target})
            target_compile_options(${geo_target} PRIVATE -ffp-contract=off)
        endif ()
    endforeach ()
endif ()
```

Without it, clang (arm64 in particular) contracts the predicate arithmetic and
Geogram's Delaunay `locate_inexact()` point-location walk never terminates on
degenerate input - a brush cone's coplanar base ring is enough. The failure is
a pure userspace spin: no crash, no memory error, no log line, and it is
intermittent because Geogram randomizes Delaunay insertion order (BRIO) per
process, so only some orders build the cycle-triggering tetrahedralization.
MSVC does not contract by default, so x86 desktop builds never showed it; the
headless reproduction ran ~25% spin on an arm64 phone and 0/100 with the flag
restored. Any new build configuration that compiles Geogram must keep this
flag, and the GLSL and remesh sources `erhe::geometry` emits for other tools to
build repeat the requirement in a comment.

## Threading contract: one geogram algorithm at a time

Geogram's Windows thread-pool manager
(`WindowsThreadPoolManager::run_concurrent_threads`, `process_win.cpp`) resets
a **static** `threadCounter_` shared by all invocations, so two threads
entering `GEO::parallel_for` simultaneously corrupt each other's thread-id
assignment and some worker slices never run. It surfaced as
`GEO::Geom::colocate()` leaving `old2new` entries at `NO_INDEX` (assert at
`colocate.cpp:254`) when two deferred glTF finalize tasks converted triangle
soups concurrently. `ParallelDelaunay3d` refuses the situation outright
(`CellStatusArray::resize` asserts `!Process::is_running_threads()`). Upstream
tracks the general problem - global static state in CVT / LBFGS, "Delaunay on
two meshes in parallel" unsupported - as BrunoLevy/geogram#68.

erhe therefore serializes every entry into a geogram *algorithm* on one
process-wide recursive mutex, `erhe::geometry::geogram_lock()` (`geometry.hpp`).
Geogram still parallelizes each call internally across cores, so the throughput
cost is small. Lock order: it is the innermost lock - never acquire a scene
(`Item_host`) or `Primitive_shape` mutex while holding it.

Guarded choke points (each takes the lock internally):

- `erhe::primitive::mesh_from_triangle_soup()`: only its `GEO::Geom::colocate()`
  call; the rest of the conversion is element and attribute construction and
  runs unlocked, so conversions of different soups overlap
- `erhe::geometry::make_convex_hull()` (Delaunay branch)
- `operation::Repair/Weld/Remesh/Smooth::build()` (mesh_repair,
  MeshSurfaceIntersection, CVT remesh/smooth)
- `Geometry_operation::run_mesh_boolean_operation()` (mesh_boolean_operation;
  MeshSurfaceIntersection for meshes with facet tags, `doc/erhe/geometry.md`
  "Facet tags")
- `operation::extrude_faces()` with `Extrude_inward::cut` (MeshSurfaceIntersection, and the constrained Delaunay
  of a piece with a hole; `doc/erhe/geometry.md` "Extrude cut")
- `Facet_tag_locator` (the facet tree of `assign_nearest_facet_tags()`)
- `operation::generate_mesh_atlas_texture_coordinates()` - only its
  Geogram-parameterizer branch (mesh_make_atlas / pack_atlas_only_
  normalize_charts); the per_facet branch reaches no Geogram algorithm
  (mesh-local loops + attribute binds; mesh.cpp `connect()`/`copy()` are
  serial at the pin) and runs UNLOCKED, so per-facet unwraps of different
  meshes parallelize across workers
- `region_triangulate()`: the constrained Delaunay `GEO::CDT2d`, which runs on
  the calling thread alone but takes random numbers from
  `GEO::Numeric::random_int32()`, one generator for the whole process
- `Json_library` polyhedron load (mesh_repair) in the editor
- editor `Mesh_operation::make_entries` additionally wraps the whole
  geometry-operation callback (belt and suspenders for operations not listed
  above); an operation whose implementation locks internally exactly where
  Geogram is involved opts out via `m_callback_requires_geogram_lock = false`
  (currently only `Make_atlas_operation`)

NOT guarded (mesh-local, no geogram algorithm): element/attribute
construction, `facets.connect()`, `geometry_from_flat_data`,
`compute_mesh_tangents`, plain mesh reads (buffer-mesh and raytrace builds),
`operation::bake_transform()` and `operation::clip_by_tile_tree()` (pure
per-invocation clipping state), and `Geometry::process()`: its steps are erhe
code plus `GEO::MeshFacets::connect` / `delete_elements` / `create_polygon`
(`mesh.cpp`: no `parallel_for`, progress task or `Process::` use),
`GEO::Geom::mesh_facet_normal` and attribute access (`attributes.cpp`:
per-store spinlocks only), so `process()` of different meshes runs in parallel
on worker threads; its atlas step is the `generate_mesh_atlas_texture_coordinates()`
choke point above. The audit holds at the geogram pin `erhe-2027-01-02b`; repeat
it when a `process()` step is added or the pin moves. Geogram's `parallel_for`
users at that pin: `delaunay`, `periodic_delaunay_3d`, `boxes_intersections`,
`mesh_AABB`, `mesh_baking`, `mesh_reorder`, `mesh_repair`,
`mesh_surface_intersection`, `colocate`, `kd_tree`, `RVD`.

`make_convex_hull()` uses the sequential `"BDEL"` Delaunay for the same
reason: it runs on async operation workers while other geogram work may be in
flight, and hull inputs are small enough that the parallel build buys nothing.

When the fork gains a reentrant thread manager (per-invocation context instead
of the static counter) and upstream #68 lands, this contract can be relaxed.

## Input check

Geogram checks its input with assertions, most of them in debug builds only:
in a release build a NaN position leads to an index outside of an array. Every
entry into an algorithm that takes a mesh therefore calls
`check_geogram_input()` (`erhe_geometry/geogram_input.hpp`) first, which reads
the mesh once and throws `Geogram_input_error`, whose text is for the user:

- **Refused**: a position that is not finite, and a facet that names no vertex
  of the mesh.
- **Refused by the booleans and the frame field only**
  (`check_no_repeated_vertices()`): a facet with a vertex at two corners in a
  row. The booleans refuse it from four corners on, as Geogram's tessellation
  of it can read outside of its arrays; the frame field always, as
  `Geometry::build_edges()` verifies that there is none.
- **Taken**: such facets elsewhere, a facet or a point twice, a triangle
  without area, open and non-manifold meshes. `mesh_repair()` and the
  intersection code drop or join these, which is the work of `repair()`. For a
  facet with a repeated vertex, a debug build of Geogram asserts in the
  booleans and remesh, where a release build gives the result.
- **Kept from Geogram by the extrude cut**: facets of the solid that go through each other or lie on each other
  (`Extrude_cut_state::crossing_source`, `doc/erhe/geometry.md` "Extrude cut"). Two faces of one operand on each
  other make the radial sort of the intersection fail ("Did not manage to sort a bundle"), which is an assertion
  in every build. Two triangles of two operands that overlap in one plane are allowed.
- **Coordinates are put on a grid by the extrude cut** (`put_on_grid()`, 30 bits). The exact numbers of Geogram
  (`expansion_nt`) are sums of doubles, and their products go under the least double where one mesh has coordinates of
  very different size, such as 1e-16 (the sine of a half turn) beside 1. The signs are then wrong, and the intersection
  throws (`orient2d(v1,v2,v3) != ZERO`, `!Q.empty()`) or does not end. `difference()` and the other Booleans give
  Geogram their coordinates as they are.
- **Kept from Geogram by the atlas** (`Atlas_input` in `make_atlas.cpp`): a
  facet without area, and a corner that repeats the vertex before it.
  Geogram's `ParamValidator` divides by the size of a chart, which is zero for
  such a facet alone (https://github.com/BrunoLevy/geogram/issues/423).
  `generate_mesh_atlas_texture_coordinates()` keeps all facets and corners of
  the mesh: a repeated corner has the texture coordinate of the corner it
  repeats, and a facet without area has one texture coordinate at all its
  corners, so it covers nothing in the atlas. `make_atlas()` then leaves out
  the facets with a repeated vertex, as every operation does (`sanitize()`).

| Entry | On a refusal |
|---|---|
| `operation::repair()`, `remesh()`, `generate_frame_field_tangents()` | throws, the destination is untouched |
| `operation::union_()`, `intersection()`, `difference()` | throws, and names the first or the second mesh |
| `operation::make_atlas()`, `generate_mesh_atlas_texture_coordinates()`, except `per_facet`, which has no Geogram algorithm | throws, the attributes are bound |
| `operation::extrude_faces()` with `Extrude_inward::cut` | throws, the destination holds the walls |
| `make_convex_hull()` | false and a warning, as for points without volume; it reads the positions only |
| `Json_library` polyhedron load | false and an error in the log |

`mesh_from_triangle_soup()` calls `colocate()` on points; the glTF and USD
importers leave out positions that are not finite. `smooth()` holds
the lock but runs code of erhe alone. `weld()` does too, and has the check for
its octree, which divides a box of infinite size without end.

The editor turns the exception into a refusal where the operation runs:
a graph node shows it as its evaluation problem and gives no output
(`doc/editor/geometry_nodes.md`), a mesh operation is refused with it
(`doc/editor/operations.md` "Refused geometry operations"). A new caller of a
Geogram algorithm calls the check, and a new caller of these operations catches
`Geogram_input_error`.

## Degenerate convex hull input

Geogram's Delaunay has no usable answer for a point set that spans no volume,
and its behavior differs per implementation: `"BDEL"` (sequential, the one
`erhe::geometry::make_convex_hull()` uses) logs `Warning: All the points are
coplanar` and returns a triangulation that is not a hull, while `"PDEL"`
(parallel) never returns from `set_vertices()` for the same input. Neither is
reportable to the caller.

`make_convex_hull()` therefore classifies its input with
`erhe::math::classify_affine_span()` - the O(n), allocation-free far-point /
far-from-line / far-from-plane search - and refuses anything but a volumetric
set before Geogram is reached, returning false and logging the reason. Every
caller treats false as "no hull for this geometry": the collision shape stays
absent and the MCP `create_shape` convex hull tool answers with an
`isError` reply naming the reason.

## Naming a thread that spins inside Geogram

A thread spinning inside a Geogram walk never returns to a logging point, so it
cannot report where it is. Two mechanisms stand in for it, and they are kept as
general infrastructure rather than as diagnostics of one past defect.

### Breadcrumbs

`erhe::log::set_breadcrumb(std::string_view)` records the most recent named
execution phase plus a ring of the last 32 phases, each with thread id and a
monotonic timestamp (declared in `src/erhe/log/erhe_log/log.hpp`). It costs one
uncontended mutex lock, reuses the current-text buffer, and is safe from any
thread. Breadcrumbs are set at:

- The editor's frame phase steps, on the main thread (M1 and M2:
  `tick: wait_for_frame_start`, `tick: xr wait_frame`,
  `tick: fixed_step (physics)`, `tick: acquire_frame_slot`,
  `tick: draw_imgui_windows`, ...) and on the render thread (R:
  `tick: xr begin_frame`, `tick: thumbnails update`,
  `tick: rendergraph execute`, `tick: submit + end_frame`, ...) in
  `src/editor/editor.cpp` (`doc/editor/editor.md` "Frame phases and the
  render thread").
- Each rendergraph node before it executes, breadcrumb = node name
  (`src/erhe/rendergraph/erhe_rendergraph/rendergraph.cpp`).
- `Geometry::process()` sub-steps (`geometry: facets.connect`,
  `geometry: update_connectivity + build_edges`,
  `geometry: compute_smooth_vertex_normals`, ...).
- `Primitive_builder::build()` sub-steps (`primitive: build_polygon_fill`,
  `primitive: build_edge_lines`, `primitive: build_centroid_points`).
- `Brush_preview::render_preview`, naming the brush whose preview primitive is
  being built lazily.

A phase that sets no breadcrumb of its own is reported under the last one set,
so a breadcrumb naming a step is evidence of where the thread entered, not
proof of which call it is inside.

### Main-loop watchdog

The editor's main-loop stall watchdog reports the newest breadcrumb of the
main and the render thread when a frame stops progressing for 5 s; its report
and how to read it are in `doc/agents/debugging.md` "Main-loop stall
watchdog". On Quest keep `scripts/quest_logcat.sh` streaming to disk
beforehand (the in-memory ring rolls over); on desktop grep `logs/log.txt`
for `Main loop STALLED`.

### Structural mesh validation

`erhe::geometry::validate_mesh_structure()` (`geometry.hpp`) is a bounded,
allocation-free structural check of a `GEO::Mesh`: absurd facet / vertex /
corner counts, and facets whose corner range is wrong. It is pure (no logging)
so callers format their own context, and it checks the counts first so an
absurd facet count cannot make the check itself spin. It exists so a mesh
corrupted during concurrent processing can be named the moment it happens
rather than when some later unbounded per-facet walk trips over it.
`ERHE_DEBUG_VALIDATE_GEOMETRY` (off by default) runs it right after
`Geometry::process()` on the worker thread; leave it off for normal runs, since
validating there perturbs any race being hunted.

### Soak harnesses

`src/geogram_soak/` is a headless executable, built on desktop and Android,
that mirrors `Scene_builder::make_brushes()` with no rendering, SDL, Vulkan or
headset: N taskflow workers each build a brush shape on their own `GEO::Mesh`,
run the same `Geometry::process()` flags, and validate after the join. It can
also build all ~92 Johnson solids (`--johnson <johnson.json>`) exactly as the
editor does - one shared parsed `rapidjson::Document` read concurrently, and
per solid the `Json_library::make_geometry` body including `GEO::mesh_repair()`.
`--convex-hull` exercises the Delaunay path that FMA contraction breaks.
Knobs: `--workers N` (1 = sequential), `--multithread on|off` (Geogram
`sys:multithread`), `--johnson PATH`, `--iters`, `--batch`, `--detail`.

It links only `erhe::geometry` and taskflow, and it is built for Android
deliberately, because the predicate defect is ARM-only:
`scripts/run_geogram_soak.py` pushes the arm64 ELF and runs it over
`adb shell`, with no headset or controllers involved.
`scripts/soak_quest.py` soaks the full editor instead, cold-starting it
repeatedly on a device (`--flavor mobile|quest`) and watching the log for
`Main loop: completed frame 10` (pass), `Main loop STALLED` (the watchdog's
authoritative signal) and `MESH CORRUPT`.

## Repeatable booleans

`operation::union_()`, `intersection()` and `difference()` take a
`Boolean_mode`. `fast` runs on geogram's workers, whose vertices, facets and
triangulation can differ from run to run. `repeatable` gives equal meshes for
equal inputs, to the bit: one thread, elements sorted, 2 to 3 times slower.
`geogram_lock()` also guards `GEO::Process::set_max_threads()`, which is global.
