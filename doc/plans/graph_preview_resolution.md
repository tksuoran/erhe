# Graph node previews: sharp at every zoom, from a texture pool

Status: implemented

Extends `doc/editor/geometry_nodes.md` "Node previews" and `doc/editor/graph_texture.md`. Approved by the user on 2026-12-22, with the texture graph in scope.

## What exists and the gap

- A default node's preview is `180 * zoom` framebuffer pixels wide; the zoom goes from 0.1 to 8. Its texture is 64, 128, 256 or 512 (`get_preview_desired_texture_size()` of `Geometry_graph_node` and `Texture_graph_node`), so from zoom 2.85 up it is stretched, up to 2.8x.
- The image is sampled without mipmaps. The geometry graph generates them, the texture graph does not use any.
- Every node draws its preview each frame, off screen too, so every node takes the size of the current zoom, and every switch frees one texture and allocates another size.

## Decisions

- Size classes: powers of two, 64 to 2048, within the device limit (the user's go-ahead covers 2048).
- Grow as soon as the displayed size exceeds the texture. Shrink only when it is below 0.4 of the texture, to the smallest class that is not stretched.
- A preview outside the canvas clip rectangle plus a 25 % margin never grows, and drops to 256 when it is larger.
- The size is decided in `draw_preview()`, which knows the box. The old texture stays on the node until its replacement is rendered.
- The hovered node renders first, then nodes that grow, then nodes that shrink, within the existing budgets.
- Previews are sampled with mipmaps.
- One pool of textures, keyed by size and format, serves both graphs. A texture is reused when neither a node nor an ImGui draw data copy or reference names it. Free textures are kept up to 64 MiB (32 MiB evicts the one 2048 texture at every zoom out), largest evicted first; all go when no graph is shown.
- Only a preview that `uses_display_scaled_preview()` follows the zoom and uses the pool. Bakes, buffers, iteration results and material outputs keep their configured resolution and their own pool (`Texture_target_pool`), and what a downstream node samples never depends on the zoom.
- Edge lines keep their displayed width at zoom 1 and above (the user, 2026-12-22, on lines that grew with the zoom: "become wider and bluerry") and shrink with the zoom below 1. Brush thumbnails keep their width.

## Steps

- S1 (done) Size rule: `graph_editor/preview_texture_size.{hpp,cpp}`, used by `draw_preview()` of both graphs. Check: a deviceless unit test of thresholds, hysteresis and the off-screen limit.
- S2 (done) Pool, geometry graph: `preview/preview_texture_pool.{hpp,cpp}`, `Geometry_graph_window::update_node_previews()`, residency trims it, mipmap sampling, counts in `query_geometry_graph_memory`. Check: smoke `--only residency`.
- S3 (done) Depth texture per size in `Scene_preview::update_rendertarget()`; edge line scale. Check: captures on both sides of a switch; brush and material thumbnails still render.
- S4 (done) Pool, texture graph: display-scaled previews of all node types, mipmaps, render order, counts in the texture graph's memory query. Check: the texture smoke sections that cover previews and residency; bake output byte-identical.
- S5 (done) Smoke checks for both graphs (no visible preview is stretched once settled; a second zoom sweep creates no texture; the off-screen and free limits hold) and the documentation: `--only preview_textures` of both smoke scripts.
- Final pass (2026-12-22): both graph smoke scripts pass, the geometry one after the fix of a crash it met (`Rendergraph::remove_node()`, `doc/erhe/rendergraph.md` "Node lifetime"). `ctest`: 254 of 257; the failures are `Kit_texcoords.limits` (known), the transform handle drag (fails with the user's snap options on) and three replay animation cases of `hextiles_play_tests`, whose sources had uncommitted edits of another session.

## Harness

- Coders: S1, S3, S5 `sonnet`; S2, S4 `opus`. One at a time; the orchestrator reviews each diff, re-runs the riskiest check and commits.
- Fable medium review after S2 and after S4.
- Final pass: both graph smoke scripts, `ctest`.
- The user looked at the windowed editor on 2026-12-22, after the edge line fix: "Looks good now".
