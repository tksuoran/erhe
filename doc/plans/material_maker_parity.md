# Material Maker parity

Status: in progress

erhe's texture graph renders a Material Maker graph the way Material Maker
renders it, node by node, on the same device. The tooling is
`doc/editor/texture_graph.md` "Parity export": `scripts/material_maker_parity.py`
pairs erhe's export with Material Maker's `--export-nodes` export (the
Material Maker fork) and reports the root mismatches.

## Scope

- The target is a match on the machine running both programs. Differences
  between drivers (Metal, KosmicKrisp, the references of
  `scripts/texture_graph_node_verify.py`) are out of scope; the user handles
  them separately (user, 2026-12-11).
- A difference is significant when the script reports a root mismatch at
  its default tolerance (1% of texels over 0.03).

## Running it

1. Material Maker export (the fork, built from source):
   `<Godot 4.7 binary> --path <material-maker clone> --export-nodes <file.ptex> -o <dir> --size 512`.
   It is not headless (the dummy renderer has no compute); it opens a small
   window. On the NVIDIA machine it crashes at teardown with exit code 134
   after writing everything: success is `manifest.json` present and
   "Done: <n> outputs" on stdout. Delete the old `manifest.json` first.
2. A running erhe editor (MCP on port 3743), then
   `python3 scripts/material_maker_parity.py <file.ptex> --out <dir> --mm-dir <dir of step 1>`.
3. `<out>/report.html`: the roots first, with both images, the difference,
   seeds, differing parameters and links to both GLSL files. Material
   Maker's export also writes the buffer passes an output samples
   (`<path>.buffer.glsl`, listed under `buffers` in its manifest).

## Fixed

- The hashes are Material Maker's text (`doc/erhe/texgen.md`): every FBM
  and Voronoi output of `02008_cracked_clay.ptex` differed before.
- rgb / rgba to grayscale conversion is the channel average, as Material
  Maker's `io_types.mmt` (it was the red channel).
- A buffer fed from its grayscale input stores one channel, as Material
  Maker's buffer (`doc/editor/texture_graph.md` "Buffer node"); a node
  sampling its texture directly reads (r, 0, 0, 1) there.

With these, all 31 outputs of `02008_cracked_clay.ptex` match.

The material preview sphere maps textures as Material Maker's preview
sphere: upright (erhe's UV spheres showed images rotated 180 degrees) and
tiled 4 x 2 (`doc/erhe/geometry.md` "Shape texture coordinates").

## Next

- Run the script on more of `res/editor/assets/material_maker/material/*.ptex`
  and fix the root mismatches one at a time, checking each fix with the
  script on the file that showed it.
- The user tests the cracked clay material in the editor against Material
  Maker.
- The user compares `00791_cobblestones.ptex` against Material Maker: its
  normal map looked inverted, fixed by the tangent convention
  (`doc/erhe/geometry.md` "Shape texture coordinates", bitangent at the
  image's top); compare on a new sphere (Curved Shapes, or Create UV Sphere
  at UV Scale 4 x 2), since spheres in saved scenes keep their old
  tangents.
- Render check not yet run (a headless editor in a scratch work directory
  was refused by the permission prompt while the user's editor ran): the
  default scene's floor now has texture coordinates, one tile per meter,
  and a Create Box box shows an image unmirrored and upright on its sides.
- Shape follow-ups: the material preview's 4 x 2 tiling and the Create
  window's faceted UV sphere preview (`Primitive_renderer::add_uv_sphere`)
  are unchecked on screen; the 8-vertex `make_box()` overloads (USD Cube
  import, voxel tests) still write no texture coordinate 0.
