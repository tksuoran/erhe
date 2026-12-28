# Open items: Texture graph, Material Maker, block compression

Status: in progress

One topic of `doc/plans/open_items.md`, which states the rules of the list.

Read first: `doc/editor/texture_graph.md`,
`doc/plans/texture_graph_memory.md`; the texture graph tests run on an Opus
model.

## An agent can close

- A scene closed while its texture graph encodes bakes: the scene-close check
  finds about 145 items (its textures) alive 60 frames later; they are gone at
  the exit. Find the holder: section `compression` of `scripts/texture_graph_smoke_test.py`.

- `scripts/texture_graph_node_verify.py` non-finite results: since
  `count_nonfinite` tests the float values on the CPU, NVIDIA reports cases
  its shader compiler hid before. Not finite at a parameter's end and in no
  exception list: `bezier_curve` and `polycurve` width, `scale` scale_x and
  scale_y (NVIDIA and Intel), `crop` y1 and y2 (NVIDIA). One to some texels,
  by driver: `gaussian_blur_x_hq` and `_y_hq` size, `dilate_dilate_pass_1`
  and `fill2_dilate_pass_1` d. Compare each with Material Maker's code, then
  fix the port or list it. `NONFINITE_OK` is two-sided, and these entries are
  finite here: `tones` in_mid and
  in_max, `fill_to_uv2` (NVIDIA); decide whether an entry may name its
  drivers.
- Two imports of `00061_forest_ground.ptex` (1199 nodes, about 6.6 GB of
  VRAM each) in one scene exhaust a 12 GB GPU and the editor aborts with
  `VK_ERROR_OUT_OF_DEVICE_MEMORY` instead of refusing the import or the
  bakes (2026-12-07, Material Maker groups final pass).
- mango is held at upstream 6fd95d49 (root `CMakeLists.txt`). Newer versions rewrite the BC7 kernel and record into a
  `BlockBatch`: port the fork's kernel headers and the Vulkan and Metal block encoders; #72, #73 and #75 are upstream.
- **36.** mango GPU texture compression, on `main`: the open points and the
  worktree cleanup (`doc/plans/mango_texture_compression.md` "Remaining").
- astc-encoder: `astcenc_context_alloc()` rewrites global tables that other
  encodes read at the same time (nine ThreadSanitizer reports of the graph
  bake encodes, 2026-12-13; the glTF decode workers can meet it too). The
  values written are the same, so the output does not change; it needs a
  change in the library, or contexts made once.

## Needs another platform or hardware

- **48.** Block compression on native Metal: built, CPU and GPU; what remains is the
  user's windowed check, the Windows build, then the BC7 quality
  experiments (`doc/plans/metal_block_compression.md` "What remains").
- The Material Maker import survey times out on the largest site graphs
  (site ids 1105, 1181) in the Debug Metal build: frames are
  GPU-bound (`wait_for_frame_gpu_completion`, 5 s main loop stalls), not
  hung; not yet measured in Release.
- A `Graph_texture` destroyed on the render thread (the main-thread VERIFY of
  `Asset_manager`, seen in a `scene_roundtrip_verify.py` run on Windows) does
  not reproduce on macOS (Metal headless, glTF + USD legs, editor exit);
  re-check on Windows.
- `scripts/texture_graph_node_verify.py` check 5: the references in
  `scripts/texture_graph_reference/` are recorded on Metal. The hashes are
  Material Maker's text (`doc/erhe/texgen.md`), whose result depends on the
  driver, so seeded nodes differ from them on other drivers. The user
  handles the cross-driver references separately (2026-12-11). On Metal all
  1469 checks pass. On NVIDIA 12 of the 15 generators miss check 5,
  `shard_fbm` by one block; the Linux sweep of 2026-12-14 (283 of 1473 checks
  fail, 254 of them check 5) ran against older references.

- `texture_graph_smoke_test.py`, section `stored_bakes`, failed 2 of 1176 checks in one whole run on Windows ("that load stores
  nothing", "and stores them": 63 -> 65 items); the section alone passed twice, another editor's whole run once. The cause is
  not known. Supposed: the editor stored two items after the script had read the keys of the save.
- `texture_graph_node_verify.py --only-nodes shape`, check 5, Shape = Rays: the mean is 0.460 on AMD (Windows), 0.400 in the
  reference recorded on Metal; it fails on NVIDIA (Linux) too. The node has no seed, so it is not the known difference of the hashes; the cause is not known.

## Needs the user

- **40.** Material Maker parity, node by node: cracked clay matches; the user's
  cobblestones normal-map comparison and a floor / box render check are
  pending; then more .ptex files (`doc/plans/material_maker_parity.md` "Next").
- **38.** Material Maker groups kept on import, parameter expressions, graph
  time: built; the `.usda` round trips (a USD build tree) and the user's
  windowed test remain (`doc/plans/material_maker_import_groups.md`
  "State").
- **37.** Material Maker materials in the Asset Browser: built; the user's
  windowed test is deferred, and one MCP test failure to settle
  (`doc/plans/material_maker_asset_browser.md` "State").
- Texture graph, windowed: the point-list widgets (drag, double-click add
  and remove, lattice size; `doc/editor/texture_graph.md` "Point-list
  parameters") and a lit `normal_map` (the handedness of Material Maker's
  normal convention, "Material output"; the tangent convention was fixed
  2026-12-11, `doc/plans/material_maker_parity.md` "Next").
- Compressed texture graph bakes at a distance, on a hardware GPU
  (`doc/editor/graph_texture.md` "The mip settings", "Normal variance into
  roughness"): the look of each mip filter, and of "Normal to roughness" at 0,
  1 and 2. The Windows / MSVC and Android builds of the mip filters
  (LANCIR's SSE2 and AVX paths) are not done either.
- Texture graph, for the user to review (`doc/editor/texture_graph.md`):
  closing a group asset open in the window (Close, Scene Graph, a new
  target) drops its unsaved edits without asking; an iteration zone in
  16-bit float drifts on Metal, whose float16 writes round toward zero (50
  iterations of +0.1 give 4.96; 32-bit float is exact); the image node
  samples an sRGB texture decoded to linear, as a material slot reads it,
  where Material Maker reads the stored values; an image node whose texture
  comes back to the content library while the node is not drawn stays
  unresolved until it is drawn or edited (the library announces no
  additions); a new buffer defaults to mipmap off where Material Maker
  defaults it on; the buffer node's own preview uses linear filtering,
  which a device without 32-bit float filtering does not allow.
