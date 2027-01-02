# Power Deluxe Classic 2x terrain

Stability: experimental

## Compare a change on the map

Work from the checkout that supplies the running game's resources. Use Python 3
with Pillow. The input is `res/power_deluxe/tilesets/classic/terrain_1.png`.
Edit `scripts/power_deluxe_tileset/classic_2x.py` and regenerate from the root.

```sh
python3 scripts/power_deluxe_tileset/classic_2x.py
```

On Windows use `py -3` for Python. The generator copies scale 1, writes the
manifest when needed and replaces `classic_2x/terrain_2.png` after the complete
PNG is ready. Keep the generator and its generated image in the same commit.

- Start Power Deluxe once with the set present. Select **Menu > Settings >
  Tile Set > Classic 2x**. In **Map Editor**, zoom to 2x or higher and press
  **Space** to alternate between Classic and Classic 2x at the same location.
  In a game Space skips a unit. Below 2x both sets draw the same scale 1 map.
- Keep the window, map and zoom in place for the person reviewing the art.
  Regenerate one family at a time. PNG changes load in the running game.
  [Drawing the map](power_deluxe.md#drawing-the-map) covers discovery, watched
  files and scale selection. If a change is missing, check the selected set,
  zoom, working directory and log. A scripted view reports `tile_set`,
  `tile_set_reload_count` and `map_window.terrain_scale`.
- On a Linux desktop with a systemd user session, the following launch keeps
  the interactive window independent of a short-lived command session.
  Check the existing unit first and launch only when a window is needed.

```sh
systemctl --user is-active power-deluxe-tiles-preview.service
systemd-run --user --collect --unit=power-deluxe-tiles-preview --working-directory="$PWD" --setenv=DISPLAY --setenv=WAYLAND_DISPLAY "$PWD/build_ninja_linux_vulkan/bin/power_deluxe"
```

For a nearest-neighbor comparison with the corrected hex mask, use
`nearest_hex(tile)` in a preview. The command-line `--baseline` option replaces
the **live** scale 2 sheet for every tile. Run the normal command again to
restore the artwork. Space compares against the original Classic set.

## Locate the artwork

Indices are zero-based, eight tiles across. At scale S the top left of tile
i is `((i % 8) * 14 * S, (i // 8) * 12 * S)`. The first seven rows are base
tiles. Each group occupies eight rows. Add a six-bit neighbor mask to the
group start. Bits 0 through 5 run clockwise from north. The source definitions
are in `res/power_deluxe/terrain_groups_v1.json`.

| Indices | Terrain | What to preserve |
| --- | --- | --- |
| 0-55 | Base tiles | Inspect repeated terrain at map scale. Plains 36 and 37 have different densities of fine marks. Special cases below take precedence. |
| 11-13 | Bridges | Vertical and mirrored diagonal decks share the road arms. Keep one-pixel rails, regular center dashes and the offset water shadow. |
| 14 | Bridge brush | Three arms mark the connecting bridge in the palette. Tiles 11-13 keep their fixed direction. |
| 15-18 | Cities | Black streets form a connected rectangular grid. Join adjacent building cells, light NW corners and offset shadows one pixel SE. Treat the gray-green outskirts separately. |
| 19 | Fortress | Follow all six edges with a continuous wall. Light the NW battlements, shade the SE face and keep a grass border around the dithered courtyard. |
| 56-119 | Roads | Combine the six `ROAD_ARMS` over the refined terrain. Keep the isolated stub, straight through roads, curved two-arm turns and center dash at junctions. |
| 120-183 | Peaks | Preserve snowfields, warm glints, pale blue shading and the intermediate gray at the snowline. |
| 184-247 | Forest | Separate canopy flecks from open grass. Preserve orange trunks on the south-facing fringe and the depth they give the crown. |
| 248-311 | Mountains meeting plains | Follow the NW light, ridge lines, rock tints and dark-green SE cast shadows. |
| 312-375 | Coast | The general isolated-pixel rule applies. Inspect both land and water sides of the shoreline. |
| 376-439, 440-503 | Shallow/medium and medium/deep water | Keep uniform interiors solid. Use only the source blues and round corners at the transition. |
| 504-567 | Connecting bridges | Use the road exits, rails and a shadow over water. Masks 9, 18 and 36 use the fixed bridge artwork. |

## Decide what a pixel means

Start with `nearest_hex`. Each source pixel supplies a 2x2 quad. The mask is
sampled at destination pixel centers. Newly covered pixels take the nearest
opaque color on the row. Use only colors present in that particular source
tile from the original 16-color palette, with binary alpha.

- **Texture.** A lone fleck surrounded by another color keeps one sample
  in its quad. Protect it from neighboring fills. For ordinary base terrain
  `redistribute` restores four times each source color count with local
  placement and repulsion. `match_texture` compares the fraction of horizontal
  and vertical neighbors with different colors. Inspect diagonal pairs too,
  since a checkerboard can raise that fraction artificially.
- **Dithering.** Two matching diagonals of alternating colors indicate a
  possible checkerboard. Exchange samples locally to bring the pattern back
  to one-pixel spacing. On rock, keep tints near their original gray tones.
  A dark-green checkerboard and a solid cast shadow need different treatment.
- **Contours.** Check the source in grayscale as well as color. A crest can
  continue through a hue change while brightness drops on both sides.
  `ridge_samples` follows that feature. `contour_sample` looks for an
  intermediate shade supported by patches on opposite sides, including the
  plain-to-rock edge. Keep these samples on the contour and out of the
  general redistribution pass.
- **Structures.** A sequence of isolated marks can be a center line, a row
  of buildings or battlements. Use the geometry and spacing of the whole
  structure. Exact color counts are a texture target. Wall thickness, road
  width, clear streets and connected highlights determine the counts for
  constructed features.

## Check a revision

Preview a crop of the source, the current 2x tile and the candidate side by
side with nearest-neighbor magnification. Also inspect a joined map at 2x.
At scale 2 the six neighbor offsets in pixels are `(0,-24)`, `(22,-12)`,
`(22,12)`, `(0,24)`, `(-22,12)`, `(-22,-12)`. Include isolated features,
repeated spans, bends, dense interiors and transitions to another family.

The generator asserts sheet dimensions, tile palette membership, water color
limits and 528 opaque pixels per destination tile. For focused checks, import
the generator from the repository root and call `enlarge` without writing any
files. This example compares the working generator with the saved sheet
**before** regeneration. It prints the changed indices.

```python
from PIL import Image
from scripts.power_deluxe_tileset import classic_2x as gen

source = Image.open(gen.SETS / "classic/terrain_1.png").convert("RGBA")
saved = Image.open(gen.SETS / "classic_2x/terrain_2.png").convert("RGBA")
changed = []
for i in range(568):
    x, y = i % 8 * 14, i // 8 * 12
    tile = source.crop((x, y, x + 14, y + 12))
    old = saved.crop((2*x, 2*y, 2*x + 28, 2*y + 24))
    new = gen.enlarge(tile, i, baseline=False)
    assert new.getchannel("A").tobytes() == gen.nearest_hex(tile).getchannel("A").tobytes(), i
    assert {c for _, c in new.getcolors()} <= {c for _, c in tile.getcolors()}, i
    if new.tobytes() != old.tobytes():
        changed.append(i)
print(changed)
```

Check every mask of the affected group. For texture-only edits compare the
outermost opaque pixels with the saved version. For roads check that pavement
is connected and reaches exactly the enabled exits. Pair each mask with each
neighbor mask in six directions and with the corresponding bridge. A curved
road can pass beside the tile center, so start a connectivity check on an
actual pavement pixel. After regeneration the example should print `[]`.
