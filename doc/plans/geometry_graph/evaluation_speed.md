# Geometry graph: faster tests, evaluation and loading, less memory

Status: in progress

Extends `doc/editor/geometry_nodes.md` and `doc/editor/geometry_graph_mesh.md` "Stored mesh bakes". Approved by the user on 2026-12-22.

## What the geometry graph lacks

- **Tests:** no times per section, no `--jobs`, very heavy meshes. 39 s on 2026-12-14, now over 8.5 minutes, mostly from the group tests added on 2026-12-22.
- **Profile:** nothing shows where evaluation time goes, or how many bytes a graph holds. Heavy code runs unoptimized in Debug.
- **Stored results:** both graphs store finished results, but a stored texture is ready to use, while a stored mesh still has its render mesh, ray tracing shape and collision hull built again at load.
- **Undo:** the texture graph finds its compiled program again; the geometry graph computes the changed nodes, and all nodes after them, again.
- **Reopening a graph:** one that was released from memory, or loaded from a stored result, evaluates every node when first shown.
- **Memory:** the texture graph reuses intermediate textures after their last reader (peak 2441 -> 501 MiB). The geometry graph holds every intermediate mesh until the run ends, and each shown node keeps a second full copy for its preview.
- Left out: running several graphs at once (risky with Geogram), and sharing results between equal graphs (the texture graph does not do it at run time either).

## Rules

- One step at a time, measured before and after in Debug. A step without gain is reverted. E1 decides the order of the steps after it.
- Published meshes stay bit-identical. No atomics or lock-free code.

## Steps

- **T0 Crash first.** Done: `cbbec3157`. The render thread held a viewport while its scene closed; `Rendergraph::remove_node()` takes it out of later frames.
- **T1 Lighter tests.** Done. Whole script, one editor: 498 s -> 107 s (`group_incremental` 275 -> 17 s, `bake_input_key_in_flight` 48 -> 3 s, `group_ungroup` 42 -> 24 s, now the longest). Seconds per section are in `logs/geometry_nodes_smoke_group_seconds.json`; `--stress` measures five and six subdivisions of a box (2.5 s and 11.4 s before E2).
- **T2 `--jobs`.** Done. `--jobs 3`: the same 925 checks, 54 - 64 s against 107 s in one editor. The script writes to `logs/geometry_smoke/`.
- **E1 Profile of time and bytes.** Done (`doc/editor/geometry_nodes.md` "Profile"). Sphere 24 x 6, five levels of Subdivide (135168 quads), output; one edit, Debug / Release: 11.8 s / 2.5 s in all; Subdivide 2.3 / 0.6 s; its preview 3.7 / 0.7 s (process 2.0 / 0.4, mesh 1.5 / 0.2); output 5.6 / 1.2 s (copy 0.2 / 0.1, process 2.0 / 0.4, mesh 2.6 / 0.6 of which the optimizer 0.2 / 0.1, ray tracing 0.75 / 0.08). Bytes: node results 136 MB (about 1000 per quad), preview 136 CPU + 150 GPU, product 136 CPU + 212 GPU + 23 ray tracing, peak of the run 272 MB of node results.
- **E2 `-O2` in Debug.** Done: `ERHE_OPTIMIZE_GEOMETRY_IN_DEBUG` (`doc/cmake_conventions.md`), on by default. The graph of E1, Debug, shown: 9.1 -> 4.3 s; the meshes are unchanged. Not with MSVC, sanitizers or precompiled headers.
- **E3 One prepared mesh, fewer previews.** Done (`doc/editor/geometry_nodes.md` "Render geometry"). The graph of E1, Debug: 11.8 -> 9.1 s when shown, 11.1 -> 7.4 s when only read (no previews); the previews keep no CPU copy (136 MB -> 0). The sharing ends with the run, so tools that edit a bound mesh in place are not concerned; an output that evaluates again for a material or physics edit prepares its mesh again. For M1: the prepared geometries of all nodes of a run live until its evaluation ends, and `run_peak_bytes` does not count them.
- **E4 Faster `process()`, renderable mesh, Subdivide,** in this order: tangents and normals of `process()` (the output's processing takes five times that of Subdivide, which makes no tangents), `make_renderable_mesh()`, then `cc_quads` and the edge map. (opus)
- **C1 Stored results ready to use.** Store the render mesh and ray tracing shape too. Only if E1 shows that rebuilding them dominates a load. (opus)
- **M1 Release intermediates early.** When no window shows the graph, a mesh goes after its last reader. Only if E1 shows a high peak. Risks: groups, ghost and display nodes; graphs driven by a drag keep theirs. (opus)
- **C2 Fast undo and redo.** Each node of a shown graph keeps its previous result, within one byte budget over all graphs: the oldest results go first, a result larger than the budget is not kept, and all go when the graph is released. The budget is 256 MB: about two results of the size measured in E1, or dozens of ordinary ones (9 MB at 8448 quads). Only if heavy nodes still take seconds after E2 and E4. (opus)
- **E5 End outdated runs early,** between nodes and subdivision levels. Risks: undo, failed runs, groups; nodes not reached must stay marked for evaluation, an open bug today. Never two runs in a row, so a drag still shows every second result. Only if runs still take seconds after E2 - E4. (opus)
- **C3 More graphs get stored results.** Today one `material` or SDF node beside the mesh output prevents it. First count such graphs in the user's scenes; none means dropped. (opus)
- **T4 Overlap and detail of the tests** (asked by the user, 2026-12-22). After E1. A list of what each section checks, against the other sections, `mcp_server_tests` and the geometry unit tests; and the mesh size at every site, from E1's figures, not only the slow ones. A check goes only when another one fails for the same fault; the list names that check, and the user sees it before anything is removed. Smaller meshes need no question as long as the check still proves its point. (opus)
- **T3 Compare meshes by hash** instead of reading every vertex, only if T1 shows those sections are slow. (sonnet)

## Harness

- One coder at a time; the orchestrator reviews, measures, commits and reports after each step. Fable (medium) reviews after E3, M1 and E5.
- Final pass: both graph scripts, the geometry one also with `--jobs 3`, the SDF and stored mesh checks, `ctest`, time and bytes before and after, then the documents.

## Decisions (the user, 2026-12-22)

- E2: yes, with the CMake option.
- E5: as described in the step.
- C1: asset files may grow for faster loads.
- C2: yes, but memory stays within a reasonable budget (256 MB over all graphs, set after E1).
