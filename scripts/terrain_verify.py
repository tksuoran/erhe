#!/usr/bin/env python3
"""Verify the terrain item and its chunks (doc/editor/terrain.md, doc/plans/terrain_implementation.md).

Launches a headless editor (ERHE_AI_DRIVER=1, stopped by its own pid) and checks over MCP:

- create: a 2 x 2 region noise terrain made by terrain_create reports its settings, 512 x 512
  samples and 64 chunks; a second terrain made with the same arguments in another scene has the
  same hash; undo removes the terrain and redo restores it with the same hash; the terrain is
  listed in the scene's items (show_in_ui, the Scene Hierarchy window row) and its chunks are not;
  terrain_create refuses arguments outside the library's limits; a chunk id selects the terrain and is
  refused by delete, reparent and copy, the terrain refuses a child and a copy; deleting the terrain
  removes it with its chunks as one undo entry, undo and redo restore the hash; the group logs no
  warning or error;
- render: in linear renders (render_scene_image output linear, the shader's values) with shader debug 39 (the terrain
  checker): a camera above the noise terrain sees it over most of the image, in near-gray checker tones with a green
  and a warm tint both present, and the frame's LOD selection (lod_nodes) has the chunk under the camera at level 0 and
  the far corner chunk at a higher level; hiding the terrain gives the empty scene's image; on a flat terrain seen
  straight down, every cell of a block around the corner of four regions has the tone of its region UV parity, each
  tone the shader's (0.75 and 0.45 over the V.N shade) and the tone changes across a region border as inside a region;
  at 64 checker cells (terrain_set_surface) two points of one 16-cell cell show the two tones as one undo entry that
  rebuilds no chunk, undo restores the 16-cell image, a snow height change rebuilds every chunk once, and the pattern
  stays continuous over the borders at 256 and 2 cells; the image is the same with the sun off and with a red sun (V.N
  shading only); the steep side of a sculpted plateau is darker than its flat top; a far band of higher level chunks
  seen at a grazing angle has a small pixel deviation (no aliasing); with shader debug 0 (the default look) the flat
  terrain covers the view with the ramp's grass as its base color and is lit in that color, differs from the checker,
  darkens with the sun off and reddens with a red sun, and a box above it shadows it;
- pick: raycast straight down at three positions hits a chunk of the terrain at the height
  terrain_get_height reports, within 1 mm; outside the terrain terrain_get_height reports outside;
  a click on a chunk in the scene's viewport selects the terrain item;
- query: terrain_raycast on a flat terrain hits straight down and obliquely at the known world positions and distances,
  from below on the back face; it misses beside the terrain, beyond its far edge, pointing away, from below pointing down
  and beyond max_distance; 40 rays at points of a noise terrain (10 from below) hit at the terrain_get_height height
  within 1 mm, those from above at the distance of raycast on the chunk meshes; a removed region takes its quads out
  of the ray and undo brings them back; a moved terrain is hit at its new place and not at the old one; the tool
  refuses invalid arguments; the group logs no warning or error;
- collision: the scene is edited while stopped and plays to show the bodies. A new terrain has one static body per
  chunk, which the body tools refuse; a dynamic box dropped on the
  flat terrain rests at the surface and sleeps, one beside it falls; a box on a raised plateau rests on it; after a stroke
  lowers the ground under the box the play brings it onto the lowered surface, undo and redo of both give each side back,
  and ground raised back into it pushes it up; the play after a 3 m rise lifts a resting box onto it, a stack as one;
  boxes a stroke does not bury keep their positions; collision levels 1 and 4
  rebuild every body and no chunk, the boxes keep resting, a small box under the higher level 4 surface is lifted, also
  when a redo writes the level in the frame of the play's start, undo restores the level; removing a region drops the box resting on it while the box beside keeps resting; a moved
  terrain carries its collision, also moved down under a sleeping box; a box on a deleted static slab falls; deleting
  the terrain drops its box and its undo restores the bodies; the terrain item refuses a rigid body; the glTF file holds no chunk and only the box's physics; the opened terrain has its level and bodies and
  holds a dropped box; closing the scene releases its items; the group logs no warning or error;
- regions: terrain_add_region beside the noise terrain raises the sample and chunk counts and draws the quads across
  the border (raycast and terrain_get_height); its heights and hash equal those of a reference terrain made at once
  over the same region set with the same fill; a flat region changes the hash and the kept height range, which equals
  a pass over the samples after each change; the corner quad of four regions follows the diagonal region; removing
  the region restores the hash and takes the border quads out of the ray; undo and redo of both restore the hashes
  and the quads; the tools refuse invalid arguments (types included) with replies of their own and the last region;
  the Create window's Terrain form makes a terrain of its defaults; the Properties window with the terrain selected
  shows the Terrain group (a capture_screenshot whose allocated region cells are drawn in their color), its grid
  submits a few dozen cells with a region 3000 regions away, a click on a + cell adds a region, two clicks on it
  remove it, a selection change and an MCP add drop an armed removal, a drag of Snow Height and a pick of Checker
  Cells record one undo entry each;
  the group logs no warning or error;
- sculpt: on a flat terrain one raise dab raises the centre sample by strength times the time step and leaves a
  sample outside the radius unchanged, a lower dab mirrors it; smooth lowers the peak of a raised bump; flatten brings
  the samples of a noise area to the height under the first point; raycast after a stroke meets the new surface; a
  stroke across a chunk border leaves the shared samples at one height in terrain_get_height and in rays on both
  chunks; terrain_stroke refuses invalid arguments (types included) and changes nothing; a stroke beside the terrain
  records nothing; a smudge drag from a 5 m plateau into flat ground carries height beyond the plateau but not to the
  end, as one undo entry of the heights only, and undo restores it; the Terrain tool: set_active_tool terrain, a held left drag over the terrain changes the heights
  while held (terrain_get answers during the live edit, terrain_stroke is refused), the release records one undo
  entry, Escape during a drag restores the heights and records nothing, a held right drag with the right operation lower lowers
  the height while held and records one lower entry at the release with the camera unmoved, a right drag whose
  operation the terrain refuses changes nothing, smudge on the left and on the right button records one smudge entry
  each, material smooth on the right without a palette begins nothing, a left press while that right button is held begins nothing, Escape before the first
  motion of a left press cancels its stroke, Alt + right drag moves the camera, a right drag beside the terrain turns the camera and
  begins no stroke, a capture_screenshot with the tool active shows the brush circle in the brush color, after the
  cancelled strokes no chunk is collision dirty and a dropped box stays on the surface; the group logs no warning or
  error (besides the box generator's normal fallback);
- undo: one undo after a stroke of many dabs restores the hash from before it, redo the hash after it, each stroke is
  one undo entry; the group logs no warning or error;
- save: a never-saved scene's first Save Scene writes the terrain container `<file name>.erhe_terrain` with the terrain
  item and every region; the glTF file names no terrain and no chunk mesh; a save after one stroke rewrites only
  the region it touched (the items' save serial); stroke, save, undo, save stores the content of before the stroke,
  redo and save the stroked one; removing a region or a terrain and saving removes their items, undo and a save write
  them back as they were; a save to a second path writes a complete container there; close and reopen give the
  same hash and settings (non-default checker cells included), a container whose terrain meta lacks checker_cells
  opens with 16, and the reopened terrain is hit by a ray and takes a stroke; a scene without terrain makes
  no container; col.glb and col.gltf keep apart; a read-only container fails the store in the save_scene reply; thirteen
  unreadable containers (not a container, no asset tables, a terrain item of another format version, sample spacing or
  checker cell count,
  the terrain.items record deleted or short of a key, another scene's container, a region meta naming another storage
  id, region or format version, two region payloads swapped, a payload byte changed) are named at the open with their
  unread regions, and two saves refuse them in the reply (with a terrain made where none loads) and leave them byte for
  byte; a reopen after the fix clears the mark; a 0-byte container opens as none; a truncated region loads as an
  unread region that a save to another path reports; a save back to the first path writes whole; two open scenes of
  one file and a container restored under an open scene are written whole and reopen with that scene's hash; a hot
  journal is rolled back at the open; a schema-only container opens as none and stores; a first save onto another
  scene's container (also in WAL mode) and a Save As onto an older container holding an unknown terrain are refused
  with the bytes kept; deleting every terrain leaves an empty terrain.items that reopens clean; terrain_create is
  refused in a prepared run; the save and open times of a 512 x 512 sample terrain of 16 regions are printed; the group logs no
  warning or error outside the unreadable cases;
- place: a Block row dragged from the Level Kit window (module and surface snap on) over a flat terrain 3.5 m above the
  editor grid, over a sculpted plateau and, after the drag crossed the grid, over both and over a terrain at height 0
  previews with its base at terrain_get_height under it and x / z the pointer's rounded to the module, on a slope of
  the plateau with a surface found and its position within the block's size of the terrain; the release places one block at the shown pose as one undo entry;
  the cube palette brush outside kit mode over the flat terrain, the plateau's top and its slope previews with the hover
  point on the terrain and the brush's centre along the triangle's normal, and a click places it there under the scene
  root; with Snap to Polygon off a cube on a translated box previews above the hovered point; foliage strokes on the
  terrain place grass on its surface at the scene root, an erase stroke removes what lies inside its radius and undo
  brings it back, undo and redo of a stroke, a chunk rebuild keeps it, and a save and reopen keeps it (in the scene file,
  no chunk there);
- navigation: a navigation mesh over a flat terrain reads its chunk's surface triangles without the skirts and covers
  it; after sculpting, a steep plateau wall is not walkable while its top and a gentle mound are, the top is another
  island, a path across the terrain is found; moving, hiding, deleting the terrain and a region add make the mesh stale
  (the first three undone current), a build after a move follows it; a stored mesh reopens stale; a control scene without the terrain has no
  polygon over its area; the plateau's wall has steep polygons; over a bell the walkable border lies within 1.5 cells plus the library's
  border accuracy of the slope-limit circles, the flank is steep polygons drawn orange with navigation_mesh all and no orange with
  reachable, and a terrain_slope_radius edit makes the mesh stale until it is set back; a build with nothing changed
  floods alone and one after a walkability stroke rebuilds; a mark_blocked line cuts the flat terrain's walkable area
  in two with the agent radius beside the painted border, its undo joins it again, save, close, open keep the line for
  the next build; a mark_walkable stroke up the bell's 60 degree flank joins its top to the ground and
  clear_walkability separates them again;
- surface: a flat terrain with a 30 m plateau (a steep wall, a snow top above the snow height of 20 m) and three
  materials of distinct base colors as palette with rule entries; along a row and a column of pixels the resolved base color (shader debug 37) is the mix of the palette
  colors by the terrain_get_height weights at each pixel's world position (flat ground, the wall, the snow top and a
  mid slope all sampled, the weights summing to 1), and lit (shader debug 0) the flat ground is red, the wall green,
  the top blue; a first palette rebuilds every chunk, changing an entry's material rebuilds none and changes the
  pixels, a rule change rebuilds every chunk and no body; undo and redo of the edits, and undoing the first palette
  renders exactly as before any palette; Terrain Checker keeps the checker's tone ratio; deleting a palette material
  from the library keeps the entry and the look, and its undo lists the material in the library again; the refusals;
  save and reopen keep the palette and the rule and draw them; a textured palette material no mesh uses (a texture of
  an imported glTF file) tiles the flat terrain by world (x, z) with its UV scale (10 m at 0.1, 4 m at 0.25) without a
  seam at a chunk border; the group logs no warning or error; then the height map: with one height texture the
  boundary between two textured palette entries follows the height (the upper entry gains among low heights and loses
  among high ones), Height Influence 0, Height Blend off and no height map draw the linear mix, swapping the entries
  inverts which fills the low parts, the height map's scale and rotation and the texture source move the pattern, the
  materials' own height textures change nothing, undo and redo, the refusals, a click on the Properties Height Blend
  checkbox and a drag of its Blend Width and Height Influence sliders each record one undo entry, save and open keep the
  height map and those three settings (Height Blend off too); then painting: terrain_stroke refuses paint with an empty
  palette or an entry that holds no material (with the reason) and bad entries; paint gives the entry weight 1 inside the
  brush (weights and base color pixels), changes the surface hash only and rebuilds no body; spray at 0.05 per second
  blends to 0.2 in 4 s and 0.4 with a second stroke, a weak spray of 1/60 s dabs reaches 0.2 too; unpaint gives the rule
  back; undo and redo of each restore the surface hash; material smooth and material smudge are refused with an empty
  palette, at strength 20 and (smudge) off the terrain, material smooth blends an entry boundary on both sides and
  material smudge dragged from one entry into another leaves the first entry's weight falling along the drag, each as
  one undo entry of the surface map only; the Terrain tool refuses an empty entry, runs material smudge on the left
  and material smooth on the right button as one entry each, strokes nothing on a
  right drag, Escape restores the surface, a release records one paint entry; a cleared palette entry draws its
  samples by the rule; region remove and undo keep the painting; a height stroke keeps the surface hash; painting under
  a sleeping box leaves it asleep; saves write surface items by their own dirty set, remove the item of an unpainted
  region, and reopen with the same surface hash and image; an unreadable surface block is an unread region with the
  save refused; a container saved before painting opens unpainted;
- edges: every chunk's primitive refers to one of a handful of shared edge lists, and a second flat terrain in the
  scene adds no list (the scene count stays below the two terrains' counts summed); set_viewport_style sets a magenta
  line color and width and refuses non-finite, zero and out-of-range values without applying them; in viewport
  screenshots, a view down on the terrain has no line-colored pixel with edge lines off and line pixels in every
  quarter with them on; a low view across the terrain draws levels above 0 with LOD selection on and level 0 only
  with it off, the far half holds at most 0.8 of its level 0 line pixels with LOD, every quarter keeps at least 0.1
  and the near quarter at least 0.7; after a stroke the rebuilt chunks still share their shape's list and the lines
  change where the surface rose; both styles' edge lines, color and width are restored; the log has no warning or
  error, and the whole run none of the indexed ribbon variants;
- resample: on a painted noise terrain of 2 x 2 regions of 128 at 1 m with a flat fifth region, terrain_resample
  upsample after a paint stroke undoes before the stroke's undo, and redo brings both back; an upsample halves the
  spacing, doubles the region size, keeps the regions, quadruples samples, chunks and painted
  samples as one undo entry, builds every body, marks every region dirty for the store, keeps the kept height range,
  terrain_get_height at 15 points and the world positions a view draws (a downsample's positions, the control, differ);
  a stroke works on it; a box asleep on the flat region stays at rest; undo and redo restore the states; a downsample
  after the upsample is the original bit for bit; a downsample of the original clamps the checker cells and its undo
  restores them; the refusals (spacing, region size, direction, unknown argument, a chunk id; the sample limit with --only-resample-limit, which a whole run leaves out) change
  nothing; the Properties buttons are disabled where refused and a click upsamples; a save after the upsample rewrites
  every region at 256 and reopens as the upsampled terrain, and save, undo, save at 128 reopens as the original; the log
  has no warning or error;
- uv: on a noise terrain of 2 x 2 regions of 128, terrain_generate_texture_coordinates stores coordinates as one undo
  entry with an area error far below the planar one; the checker image changes and has no discontinuity line along
  chunk or region borders (the planar image, the control, has a cell edge on every border); undo draws the planar
  image bit for bit and redo the generated one; a stroke and a region add or remove set out of date and their undos
  clear it with the coordinates bit for bit; Upsample then Downsample keeps them bit for bit; save, undo, save, redo,
  save writes, removes and writes the items; the reopened terrain has them bit for bit and draws the same image, and a
  save of it writes nothing; clear and the refusals; the generate returns with the job solving and the job applies;
  jobs held at the first iteration (the hold argument): a second generate is refused, a cancel finishes cancelled with
  nothing recorded, a stroke before the release discards the result; the two methods: the isotropic map (the default)
  below the planar and the transport map in flatness weighted anisotropy and below the planar in area error, each
  record's method and figures by one metric, undo and redo between them, save and reopen, the refusals of the method
  arguments; the Properties buttons (Generate, Clear, the job row's Cancel), the Method combo and the Isotropy slider
  by item label; a scene closed and the editor exited (request_exit) with a held job; the log has no
  warning or error;
- walkability: on a flat terrain of 2 regions of 64 at 1 m with a sculpted plateau, terrain_stroke mark_walkable,
  mark_blocked and clear_walkability change terrain_get_walkability's value and score under the brush and not beside
  it, one undo entry each, undo and redo restore the walkability hash bit for bit, the heights, the surface map and a
  sleeping box stay, no chunk or body is rebuilt; the refusals of the arguments the operations do not take; region
  remove and its undo, Upsample (each painted sample a 2 x 2 block) and Downsample (the original bit for bit) keep the
  layer; a save of the never painted terrain writes no walkability item, a painted one writes one per painted region,
  a cleared region's item is removed, and save, close, open keeps the layer; a navigation mesh built before a stroke
  is stale after it, current after its undo and stale again after its redo; the log has no warning or error;
- follow: on a flat terrain a raise under a resting box, a static box, a box sunk into the ground in the brush's
  falloff band and a child of the resting box (on the ground beside it) moves the three boxes by the rise under each
  origin and the child once with its parent, in the stroke's one undo entry (moved_content 3); a box hovering 2.5 m
  above the ground, a resting box with lock_translation_y, a box locked by lock_items (its unlocked child on the ground
  follows), a box beyond the stroke and an empty stay; joined blocks and a row of three joined walls move rigidly with
  their first piece, joins kept, and a raise under the middle wall alone moves none; a prefab instance with an empty
  root follows as one node with its parts' local transforms unchanged; the static box's
  body follows its node; a dynamic box stays until a play's start lifts it; undo and redo put the heights and every pose
  back together; a lower moves the same boxes back; move_content false and a walkability stroke move nothing; the
  Terrain tool's release follows, its Escape and Move Content off move nothing; the walk over about 2,000 meshes is
  logged with its time; the log has no warning or error besides the GPU timer pool warning;
- tint: on the same flat terrain, terrain_stroke tint gives the samples under the brush the color (terrain_get_height's
  color) and leaves those beyond it, the base color render is the capture before the stroke times the tint without a
  palette and the flat entry's color times the tint with one, painting white gives the neutral hash and the image
  back, one undo entry per stroke with undo and redo restoring hash and image, a weak stroke repeated converges on the
  color, the heights, surface map, walkability, a sleeping box and a built navigation mesh stay; region remove and
  undo, Upsample and Downsample keep the layer; the Terrain tool's Tint (settings, the Tint Color row, a drag, Escape);
  a never tinted terrain stores no color item, a tinted region one, a region painted white loses it, and save, close,
  open keeps the layer;
- (in create) closing the scene of the second terrain logs that all its tracked items were released.

Usage: python3 scripts/terrain_verify.py [--editor <binary>] [--only-create] [--only-render] [--only-pick] [--only-query]
       [--only-collision] [--only-regions] [--only-sculpt] [--only-undo] [--only-save] [--only-place] [--only-navigation] [--only-surface] [--only-edges] [--only-resample] [--only-uv] [--only-walkability] [--only-walkability-tool] [--only-follow] [--only-tint] [--only-wetness] [--only-macro] [--keep]
(default editor: scripts/editor_build.py)
"""

import argparse
import contextlib
import json
import math
import re
import os
import shutil
import sqlite3
import struct
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import editor_build  # noqa: E402
import prepared_asset_verify as pav  # noqa: E402
from prepared_asset_verify import Editor, check  # noqa: E402
from mcp_viewport_isolation import isolate_viewport  # noqa: E402
import verify_jobs  # noqa: E402
from verify_window_layout import Window_layout  # noqa: E402

DEFAULT_EDITOR = editor_build.default_editor()
OUTPUT_DIR     = ""  # the work directory main() makes

TERRAIN_NAME = "Verify Terrain"
# 2 x 2 regions of 256 samples at 1 m: local 0 .. 511 m, placed so the terrain is centred on the origin.
TERRAIN_ORIGIN = [-256.0, 0.0, -256.0]
TERRAIN_ARGS = {
    "name":           TERRAIN_NAME,
    "position":       TERRAIN_ORIGIN,
    "sample_spacing": 1.0,
    "region_size":    256,
    "region_min":     [0, 0],
    "region_count":   [2, 2],
    "fill":           {"kind": "noise", "height": 10.0, "amplitude": 40.0, "feature_size": 200.0, "octave_count": 7, "seed": 7}
}
IMAGE_SIZE = (320, 180)


def create_scene(editor):
    before = set(editor.scene_names())
    editor.call("create_scene")
    deadline = time.monotonic() + 60.0
    while time.monotonic() < deadline:
        added = sorted(set(editor.scene_names()) - before)
        if added:
            editor.wait_idle()
            editor.window_layout.close_floating()
            return added[0]
    raise RuntimeError("create_scene made no scene")


def add_sun(editor, scene):
    editor.call("create_light", {"scene_name": scene, "name": "Sun", "type": "directional", "intensity": 3.0, "position": [0.0, 300.0, 0.0]})
    editor.wait_idle()
    # Tilted 50 degrees about x and 30 degrees about y, so slopes shade and hills cast shadows.
    ax = math.radians(-50.0) * 0.5
    ay = math.radians(30.0) * 0.5
    qx = (math.sin(ax), 0.0, 0.0, math.cos(ax))
    qy = (0.0, math.sin(ay), 0.0, math.cos(ay))
    # qy * qx
    x = qy[3] * qx[0] + qy[0] * qx[3] + qy[1] * qx[2] - qy[2] * qx[1]
    y = qy[3] * qx[1] - qy[0] * qx[2] + qy[1] * qx[3] + qy[2] * qx[0]
    z = qy[3] * qx[2] + qy[0] * qx[1] - qy[1] * qx[0] + qy[2] * qx[3]
    w = qy[3] * qx[3] - qy[0] * qx[0] - qy[1] * qx[1] - qy[2] * qx[2]
    editor.call("set_node_transform", {"scene_name": scene, "node_name": "Sun", "rotation_xyzw": [x, y, z, w]})
    editor.wait_idle()


def create_terrain(editor, scene, arguments=None):
    reply = editor.call("terrain_create", dict(TERRAIN_ARGS if arguments is None else arguments, scene_name=scene))
    editor.wait_idle()
    return reply


def terrain_get(editor, scene):
    return editor.call("terrain_get", {"scene_name": scene, "terrain_name": TERRAIN_NAME})


# Shader debug modes (erhe::scene_renderer::Shader_debug): the default lit look, world position, resolved base color and
# the terrain checker (doc/erhe/shader_variants.md "Terrain checker").
SHADER_DEBUG_NONE            = 0
SHADER_DEBUG_WORLD_POSITION  = 36
SHADER_DEBUG_BASE_COLOR      = 37
SHADER_DEBUG_TERRAIN_CHECKER = 39
SHADER_DEBUG_TERRAIN_HEIGHT_MAP          = 40
SHADER_DEBUG_TERRAIN_LAYER_WEIGHTS       = 41
SHADER_DEBUG_TERRAIN_LAYER_BLEND_WEIGHTS = 42


def height_at(editor, scene, x, z):
    return editor.call("terrain_get_height", {"scene_name": scene, "terrain_name": TERRAIN_NAME, "x": x, "z": z})


def read_linear(path):
    """(width, height, pixels) of an RGB float PFM, pixels flat RGBA (alpha 1) with the top row first."""
    with open(path, "rb") as handle:
        data = handle.read()
    parts = data.split(b"\n", 3)
    width, height = (int(t) for t in parts[1].split())
    endian = "<" if float(parts[2]) < 0.0 else ">"
    floats = struct.unpack(f"{endian}{width * height * 3}f", parts[3][:width * height * 12])
    pixels = []
    for y in range(height):
        row = (height - 1 - y) * width * 3
        for x in range(width):
            pixels.extend((floats[row + 3 * x], floats[row + 3 * x + 1], floats[row + 3 * x + 2], 1.0))
    return width, height, pixels


def render_camera(editor, scene, name, camera, lod_nodes=None, shader_debug=SHADER_DEBUG_TERRAIN_CHECKER):
    """A linear render (the scene color before post-processing, read back as rgba32f): a debug mode writes its color
    after the exposure, so the pixels are the shader's values. A name ending in .png is the post-processed image."""
    path = os.path.join(OUTPUT_DIR, name)
    full = dict({"fov_y_degrees": 60.0, "near": 0.1, "far": 2000.0}, **camera)
    arguments = {"scene": scene, "camera": full, "width": IMAGE_SIZE[0], "height": IMAGE_SIZE[1], "output": "linear",
                 "color_format": "rgba32f", "msaa_samples": 0, "path": path, "shader_debug": shader_debug}
    if name.endswith(".png"):
        arguments["output"] = "png"
        del arguments["color_format"]
    if lod_nodes is not None:
        arguments["lod_nodes"] = lod_nodes
    return path, editor.call("render_scene_image", arguments)


def render(editor, scene, name, eye, target, lod_nodes=None):
    return render_camera(editor, scene, name, {"eye": eye, "target": target}, lod_nodes=lod_nodes)


# --- create -------------------------------------------------------------------------------------

def run_create(editor, scene, created):
    check("create: terrain_create reports the settings",
          (created.get("name") == TERRAIN_NAME) and (created.get("sample_spacing") == 1.0) and (created.get("region_size") == 256)
          and (created.get("region_count") == 4) and (created.get("regions") == [[0, 0], [1, 0], [0, 1], [1, 1]])
          and (created.get("position") == TERRAIN_ORIGIN),
          f"name {created.get('name')}, spacing {created.get('sample_spacing')}, region size {created.get('region_size')}, "
          f"regions {created.get('regions')}, position {created.get('position')}")
    bounds = created.get("sample_bounds", {})
    check("create: 512 x 512 samples", (created.get("sample_count") == 512 * 512) and (bounds.get("min") == [0, 0]) and (bounds.get("max") == [512, 512]),
          f"sample_count {created.get('sample_count')}, bounds {bounds}")
    check("create: 64 chunks", (created.get("chunk_count") == 64) and (len(created.get("chunks", [])) == 64), f"chunk_count {created.get('chunk_count')}")
    low, high = created.get("height_min"), created.get("height_max")
    check("create: the noise fill varies the heights", (low is not None) and (high is not None) and (high - low > 10.0), f"heights {low} .. {high}")
    first_hash = created.get("hash", "")
    check("create: terrain_get reads back the hash terrain_create reported", terrain_get(editor, scene).get("hash") == first_hash, first_hash)

    nodes = {node["id"]: node for node in editor.call("get_scene_nodes", {"scene_name": scene})["nodes"]}
    terrain_node = nodes.get(created["id"], {})
    check("create: the terrain is listed in the scene's items (Terrain, show_in_ui, content)",
          (terrain_node.get("type") == "Terrain") and terrain_node.get("show_in_ui") and terrain_node.get("content"), str(terrain_node)[:300])
    chunk_ids = [chunk["id"] for chunk in created["chunks"]]
    listed_chunks = [chunk_id for chunk_id in chunk_ids if nodes.get(chunk_id, {}).get("show_in_ui", True)]
    chunk_root = next((node["id"] for node in nodes.values() if (node.get("parent_id") == created["id"]) and (node.get("name") == "chunks")), None)
    parented = [chunk_id for chunk_id in chunk_ids if (chunk_root is not None) and (nodes.get(chunk_id, {}).get("parent_id") == chunk_root)]
    check("create: the chunks are under the terrain's chunk root, content, and not listed",
          (listed_chunks == []) and (len(parented) == 64) and all(nodes[chunk_id].get("content") for chunk_id in parented),
          f"{len(listed_chunks)} listed, {len(parented)} under the terrain")
    layout = editor.window_layout
    for name in [name for name in layout.titles if name.startswith(layout.HIERARCHY)]:  # titled by slot, not by scene
        layout.ensure(name, declared=True)
    editor.wait_idle()
    rows = editor.call("get_imgui_items", {"label_contains": TERRAIN_NAME, "visible_only": False, "limit": 200}).get("items", [])
    labels = [row.get("display_label", "") for row in rows if row.get("window", "").startswith(layout.HIERARCHY)]
    check("create: the Hierarchy window has a row of the terrain and none of a chunk",
          (TERRAIN_NAME in labels) and not any("chunk" in label for label in labels), str(labels)[:300])

    editor.call("undo")
    editor.wait_idle()
    nodes_after_undo = {node["id"] for node in editor.call("get_scene_nodes", {"scene_name": scene})["nodes"]}
    refusal = editor.refusal("terrain_get", {"scene_name": scene, "terrain_name": TERRAIN_NAME})
    check("create: undo removes the terrain and its chunks",
          (refusal is not None) and (created["id"] not in nodes_after_undo) and not any(chunk_id in nodes_after_undo for chunk_id in chunk_ids),
          refusal or "terrain_get still answers")
    editor.call("redo")
    editor.wait_idle()
    redone = terrain_get(editor, scene)
    check("create: redo restores the terrain with the same hash and chunks",
          (redone.get("hash") == first_hash) and (redone.get("chunk_count") == 64) and ([c["id"] for c in redone.get("chunks", [])] == chunk_ids),
          f"{redone.get('hash')}, {redone.get('chunk_count')} chunks")

    second_scene = create_scene(editor)
    second = create_terrain(editor, second_scene)
    check("create: a second terrain made with the same arguments has the same hash", second.get("hash") == first_hash and first_hash != "",
          f"{first_hash} / {second.get('hash')}")
    check_close_released(editor, second_scene)

    for label, arguments in (
        ("a sample spacing of 0.1 m", dict(TERRAIN_ARGS, name="bad", sample_spacing=0.1)),
        ("a region size of 100",      dict(TERRAIN_ARGS, name="bad", region_size=100)),
        ("an octave count of 0",      dict(TERRAIN_ARGS, name="bad", fill={"kind": "noise", "octave_count": 0})),
        ("a duplicate name",          dict(TERRAIN_ARGS)),
        ("a position out of float range", dict(TERRAIN_ARGS, name="bad", position=[1.0e300, 0.0, 0.0]))
    ):
        check(f"create: terrain_create refuses {label}", editor.refusal("terrain_create", dict(arguments, scene_name=scene)) is not None)

    run_structure(editor, scene, created, chunk_ids, first_hash)


def chunk_parent_ids(editor, scene, chunk_ids):
    nodes = {node["id"]: node for node in editor.call("get_scene_nodes", {"scene_name": scene})["nodes"]}
    return [nodes.get(chunk_id, {}).get("parent_id") for chunk_id in chunk_ids]


def run_structure(editor, scene, created, chunk_ids, first_hash):
    """A terrain is one unit: its parts are never selected, edited, deleted, moved or copied on their own."""
    terrain_id = created["id"]
    chunk_id   = chunk_ids[9]
    nodes      = editor.call("get_scene_nodes", {"scene_name": scene})["nodes"]
    children   = {node["name"]: node["id"] for node in nodes if node.get("parent_id") == terrain_id}
    chunk_root = children.get("chunks")
    material   = children.get("Terrain material")
    check("structure: the terrain's children are its material and the chunk root",
          (chunk_root is not None) and (material is not None) and (len(children) == 2), str(children))
    expected_parents = [chunk_root] * len(chunk_ids)

    for label, part in (("a chunk", chunk_id), ("the material", material), ("the chunk root", chunk_root)):
        editor.call("select_items", {"scene_name": scene, "ids": [part]})
        editor.wait_idle()
        selected = [item.get("id") for item in editor.call("get_selection").get("items", [])]
        check(f"structure: select_items with {label} selects the terrain", selected == [terrain_id], str(selected))
        editor.call("select_items", {"scene_name": scene, "ids": []})
        editor.wait_idle()
        refusals = {
            "delete":    editor.refusal("delete_nodes", {"scene_name": scene, "ids": [part]}),
            "reparent":  editor.refusal("reparent_item", {"scene_name": scene, "item_id": part, "parent_id": 0}),
            "copy":      editor.refusal("clipboard_copy_nodes", {"scene_name": scene, "node_ids": [part]}),
            "rename":    editor.refusal("set_item_property", {"item_id": part, "property": "name", "value": "renamed"}),
            "hide":      editor.refusal("set_item_property", {"item_id": part, "property": "visible", "value": "false"}),
            "unseal":    editor.refusal("set_item_property", {"item_id": part, "property": "lock_edit", "value": "false"}),
            "flags":     editor.refusal("set_item_flags", {"scene_name": scene, "ids": [part], "flags": ["lock_edit"], "enabled": False}),
            "unlock":    editor.refusal("unlock_items", {"scene_name": scene, "ids": [part]}),
            "transform": editor.refusal("set_node_transform", {"scene_name": scene, "node_id": part, "translation": [1.0, 2.0, 3.0]})
        }
        editor.wait_idle()
        accepted = [name for name, refusal in refusals.items() if refusal is None]
        check(f"structure: {label} refuses delete, reparent, copy, rename, hide, unseal, flags, unlock and transform", accepted == [], f"accepted {accepted}")
    check("structure: assign_mesh_material on a chunk is refused",
          editor.refusal("assign_mesh_material", {"scene_name": scene, "mesh_id": chunk_id, "material_id": material}) is not None)
    check("structure: merge_static_subtree of the terrain, a chunk or the scene root holding it is refused",
          all(editor.refusal("merge_static_subtree", {"scene_name": scene, "node_id": node_id}) is not None for node_id in (terrain_id, chunk_id, chunk_root)))
    check("structure: reparent_item of another item under the terrain is refused",
          editor.refusal("reparent_item", {"scene_name": scene, "item_name": "Sun", "parent_id": terrain_id}) is not None)
    check("structure: clipboard_copy_nodes of the terrain is refused",
          editor.refusal("clipboard_copy_nodes", {"scene_name": scene, "node_ids": [terrain_id]}) is not None)
    editor.wait_idle()
    after = terrain_get(editor, scene)
    check("structure: after the refusals the terrain is unchanged",
          (after.get("hash") == first_hash) and (after.get("chunk_count") == 64) and (chunk_parent_ids(editor, scene, chunk_ids) == expected_parents)
          and ([c["name"] for c in after.get("chunks", [])] == [c["name"] for c in created["chunks"]]))

    # A group holding a terrain is not copied (a clone would silently leave the terrain out).
    editor.call("create_node", {"scene_name": scene, "name": "Terrain group"})
    editor.wait_idle()
    group = next(node["id"] for node in editor.call("get_scene_nodes", {"scene_name": scene})["nodes"] if node["name"] == "Terrain group")
    editor.call("reparent_item", {"scene_name": scene, "item_id": terrain_id, "parent_id": group})
    editor.wait_idle()
    check("structure: clipboard_copy_nodes of a group holding the terrain is refused",
          editor.refusal("clipboard_copy_nodes", {"scene_name": scene, "node_ids": [group]}) is not None)
    editor.call("undo")
    editor.call("undo")
    editor.wait_idle()

    # Ctrl+X on the selected terrain is refused (nothing deleted, clipboard unchanged), so Ctrl+V pastes no terrain.
    editor.call("select_items", {"scene_name": scene, "ids": [terrain_id]})
    editor.wait_idle()
    log_start = len(pav.read_log())
    editor.call("key_press", {"key": "x", "modifiers": ["ctrl"]})
    editor.wait_idle()
    editor.call("key_press", {"key": "v", "modifiers": ["ctrl"]})
    editor.wait_idle()
    log = pav.read_log()[log_start:]
    alive = terrain_get(editor, scene)
    copies = [node["name"] for node in editor.call("get_scene_nodes", {"scene_name": scene})["nodes"] if node["name"].startswith(TERRAIN_NAME + " Copy")]
    check("structure: Cut of the terrain is refused, Paste pastes no terrain and the editor and terrain survive",
          ("Cut refused" in log) and (alive.get("hash") == first_hash) and (alive.get("chunk_count") == 64) and (copies == []),
          f"cut refused logged {'Cut refused' in log}, copies {copies}")
    editor.call("select_items", {"scene_name": scene, "ids": []})
    editor.wait_idle()

    editor.call("delete_nodes", {"scene_name": scene, "ids": [terrain_id]})
    editor.wait_idle()
    part_ids = chunk_ids + [chunk_root, material]
    present = {node["id"] for node in editor.call("get_scene_nodes", {"scene_name": scene})["nodes"]}
    check("structure: delete_nodes of the terrain removes it with its parts",
          (terrain_id not in present) and not any(c in present for c in part_ids)
          and (editor.refusal("terrain_get", {"scene_name": scene, "terrain_name": TERRAIN_NAME}) is not None))
    stack = editor.call("get_undo_redo_stack").get("undo", [])
    check("structure: the delete is one undo entry with one remove", bool(stack) and (stack[-1]["description"].count("Item_remove") == 1),
          stack[-1]["description"][:300] if stack else "")
    editor.call("undo")
    editor.wait_idle()
    restored = terrain_get(editor, scene)
    check("structure: undo of the delete restores the terrain, its chunks under it and its hash",
          (restored.get("hash") == first_hash) and (restored.get("chunk_count") == 64)
          and (chunk_parent_ids(editor, scene, chunk_ids) == expected_parents), f"{restored.get('hash')}, {restored.get('chunk_count')} chunks")
    editor.call("redo")
    editor.wait_idle()
    present = {node["id"] for node in editor.call("get_scene_nodes", {"scene_name": scene})["nodes"]}
    check("structure: redo of the delete removes the terrain and its parts again", (terrain_id not in present) and not any(c in present for c in part_ids))
    editor.call("undo")
    editor.wait_idle()
    check("structure: undo again restores the same hash", terrain_get(editor, scene).get("hash") == first_hash)


# --- render -------------------------------------------------------------------------------------

# Mirrors of the shader and ramp constants the checks derive their thresholds from: standard.frag
# terrain_checker_color() and erhe::terrain get_terrain_color().
CHECKER_LIGHT       = 0.75
CHECKER_DARK        = 0.45
CHECKER_V_DOT_N_MIN = 0.30
CHECKER_TINT        = 0.25
CHECKER_SLOPE_HUE   = (1.20, 0.98, 0.78)
RAMP_GRASS          = (0.20, 0.40, 0.10)
RAMP_ROCK           = (0.40, 0.38, 0.35)


def luminance(rgb):
    return (0.2126 * rgb[0]) + (0.7152 * rgb[1]) + (0.0722 * rgb[2])


def checker_tint(hue):
    """mix(1, hue, tint) of the checker for a hue of luminance 1."""
    return tuple(1.0 + CHECKER_TINT * (h - 1.0) for h in hue)


def ramp_hue(color):
    lum = luminance(color)
    return tuple(min(c / lum, 2.0) for c in color)


# The checker writes tone * shade * tint; the tint of a hue has luminance 1, so a pixel's luminance over its V.N shade
# is the tone itself, and the light over dark ratio is the tones' ratio.
TONE_RATIO     = CHECKER_LIGHT / CHECKER_DARK
TONE_RATIO_MIN = 1.0 + 0.5 * (TONE_RATIO - 1.0)   # halfway between one tone and two
TONE_GAP       = CHECKER_LIGHT - CHECKER_DARK
GRASS_TINT     = checker_tint(ramp_hue(RAMP_GRASS))
WARM_TINT      = checker_tint(CHECKER_SLOPE_HUE)


def classify_terrain_pixel(r, g, b):
    """The checker's tint: 'green' (the ramp's grass), 'warm' (steep slopes), 'neutral' (rock, snow, the blends) for
    near-gray pixels; None for dark and for strongly colored pixels (the lit ramp, the sky). Each threshold is halfway
    between gray and the tint's channel ratio."""
    if (max(r, g, b) < 0.05) or not is_near_gray((r, g, b)):
        return None
    green_g_over_r = 1.0 + 0.5 * ((GRASS_TINT[1] / GRASS_TINT[0]) - 1.0)
    green_g_over_b = 1.0 + 0.5 * ((GRASS_TINT[1] / GRASS_TINT[2]) - 1.0)
    warm_r_over_b  = 1.0 + 0.5 * ((WARM_TINT[0] / WARM_TINT[2]) - 1.0)
    if (g >= green_g_over_r * r) and (g >= green_g_over_b * b):
        return "green"
    if (r >= g) and (r >= warm_r_over_b * b):
        return "warm"
    return "neutral"


def differs(a, b, i, epsilon=1.0e-3):
    """Pixel i of two linear images differs; the background without a sky reads NaN, which differs from any value."""
    if math.isnan(a[i]) or math.isnan(b[i]):
        return math.isnan(a[i]) != math.isnan(b[i])
    return sum(abs(a[i + c] - b[i + c]) for c in range(3)) > epsilon


def image_difference(first, second):
    """Mean and largest channel difference of two linear images."""
    diffs = [abs(first[i] - second[i]) for i in range(0, len(first)) if (i % 4) != 3]
    return sum(diffs) / max(len(diffs), 1), max(diffs, default=0.0)


def run_render(editor, scene, created, baseline_path):
    editor.call("set_graphics_preset", {"lod_enabled": True})
    editor.wait_idle()
    # The camera stands 4 m above the surface in the first chunk and looks across the terrain, down.
    eye_x, eye_z = TERRAIN_ORIGIN[0] + 40.0, TERRAIN_ORIGIN[2] + 40.0
    ground = height_at(editor, scene, eye_x, eye_z)["height"]
    eye    = [eye_x, ground + 4.0, eye_z]
    target = [eye_x + 120.0, ground - 40.0, eye_z + 120.0]
    chunk_ids = [chunk["id"] for chunk in created["chunks"]]
    path, reply = render(editor, scene, "terrain_low.pfm", eye, target, lod_nodes=chunk_ids)

    width, height, pixels = read_linear(path)
    _, _, empty = read_linear(baseline_path)
    covered = 0
    counts = {"green": 0, "warm": 0, "neutral": 0, None: 0}
    for i in range(0, len(pixels), 4):
        if differs(pixels, empty, i):
            covered += 1
            counts[classify_terrain_pixel(pixels[i], pixels[i + 1], pixels[i + 2])] += 1
    total = width * height
    gray = counts["green"] + counts["warm"] + counts["neutral"]
    check("render checker: the terrain covers most of the image (differs from the empty scene's image)", covered > 0.6 * total, f"{covered} / {total} pixels")
    check("render checker: most covered pixels are near gray, with a green and a warm tint both present",
          (gray > 0.9 * max(covered, 1)) and (counts["green"] > 0.02 * covered) and (counts["warm"] > 0.02 * covered),
          f"green {counts['green']}, warm {counts['warm']}, neutral {counts['neutral']}, other {counts[None]} of {covered}")

    selection = reply.get("lod_selection", {})
    columns   = selection.get("columns", [])
    # The capture's own color column is the one at the camera; an open viewport of the scene adds its own.
    color_columns = sorted(
        (index for index, column in enumerate(columns) if column.get("purpose") == "color"),
        key=lambda index: sum((a - b) ** 2 for a, b in zip(columns[index].get("origin", [0.0, 0.0, 0.0]), eye))
    )
    levels_by_name = {}
    for entry in selection.get("entries", []):
        if entry.get("purpose") != "color" or not color_columns:
            continue
        level = entry.get("levels", [0])[color_columns[0]]
        name = entry.get("node_name", "")
        levels_by_name[name] = max(level, levels_by_name.get(name, 0))
    chunk_names = {tuple(chunk["chunk"]): chunk["name"] for chunk in created["chunks"]}
    near_level = levels_by_name.get(chunk_names[(0, 0)])
    far_level  = levels_by_name.get(chunk_names[(7, 7)])
    check("render: every chunk carries a five level chain", all(entry.get("level_count") == 5 for entry in selection.get("entries", [])) and len(levels_by_name) > 0,
          f"{len(levels_by_name)} chunks reported, level counts {sorted({entry.get('level_count') for entry in selection.get('entries', [])})}")
    check("render: the chunk under the camera draws level 0 and the far corner chunk a higher level",
          (near_level == 0) and (far_level is not None) and (far_level > 0), f"near {near_level}, far {far_level}, levels {sorted(set(levels_by_name.values()))}")

    # Hidden, the terrain and its chunks leave the image.
    editor.call("set_item_property", {"item_id": created["id"], "property": "visible", "value": "false"})
    editor.wait_idle()
    hidden_path, _ = render(editor, scene, "terrain_hidden.pfm", eye, target)
    _, _, hidden = read_linear(hidden_path)
    differing = sum(1 for i in range(0, len(hidden), 4) if differs(hidden, empty, i))
    check("render: hiding the terrain hides its chunks (the image is the empty scene's)", differing < 0.01 * total, f"{differing} pixels differ")
    editor.call("set_item_property", {"item_id": created["id"], "property": "visible", "value": "true"})
    editor.wait_idle()

    # An overview from high above, for reading by eye: the checker, the tint, no holes between chunks.
    overview, _ = render_camera(editor, scene, "terrain_overview.png", {"eye": [0.0, 450.0, 380.0], "target": [0.0, 0.0, 0.0]})
    print(f"images: {path}, {overview}", flush=True)
    run_render_checker(editor)
    run_render_lit(editor)


# The terrain checker (doc/editor/terrain.md "The terrain item"): 16 cells per region side.
CHECKER_NAME  = "Checker Terrain"
CHECKER_CELLS = 16
CHECKER_ARGS  = {
    "name":           CHECKER_NAME,
    "position":       [-256.0, 0.0, -256.0],
    "sample_spacing": 1.0,
    "region_size":    256,
    "region_min":     [0, 0],
    "region_count":   [2, 2],
    "fill":           {"kind": "flat", "height": 0.0}
}
CHECKER_CELL_SIZE = 256.0 / CHECKER_CELLS   # metres; the four regions meet at the world origin
TOP_DOWN_HEIGHT   = 60.0
PLATEAU_CENTRE    = [-144.0, -96.0]   # a cell corner: the flat top holds both tones
PLATEAU_HEIGHT    = 20.0
PLATEAU_RADIUS    = 30.0


def pixel_rgb(image, x, y):
    width, height, pixels = image
    xi = min(max(int(round(x)), 0), width - 1)
    yi = min(max(int(round(y)), 0), height - 1)
    i = 4 * ((yi * width) + xi)
    return pixels[i], pixels[i + 1], pixels[i + 2]


def is_near_gray(rgb):
    return (max(rgb) - min(rgb)) <= 0.3 * max(max(rgb), 1.0e-6)


def project_down(eye, point):
    """Image position of a world point under a straight-down camera at eye (up -z, so +x is right and +z is down)."""
    depth = eye[1] - point[1]
    tan_half = math.tan(math.radians(30.0))
    aspect = IMAGE_SIZE[0] / IMAGE_SIZE[1]
    ndc_x = (point[0] - eye[0]) / (depth * tan_half * aspect)
    ndc_y = (point[2] - eye[2]) / (depth * tan_half)
    return (ndc_x + 1.0) * 0.5 * IMAGE_SIZE[0] - 0.5, (ndc_y + 1.0) * 0.5 * IMAGE_SIZE[1] - 0.5


def down_camera(eye):
    # The shadow fit radius covers the view.
    return {"eye": eye, "target": [eye[0], eye[1] - 10.0, eye[2]], "up": [0.0, 0.0, -1.0], "shadow_range": 2.0 * eye[1]}


def render_down(editor, scene, name, eye, shader_debug=SHADER_DEBUG_TERRAIN_CHECKER):
    path, _ = render_camera(editor, scene, name, down_camera(eye), shader_debug=shader_debug)
    return path, read_linear(path)


def flat_tone(image, eye, point):
    """The checker tone at a point of a flat terrain at height 0 seen by a down camera: the luminance over the V.N shade."""
    v_dot_n = eye[1] / math.dist(eye, point)
    shade = CHECKER_V_DOT_N_MIN + (1.0 - CHECKER_V_DOT_N_MIN) * v_dot_n
    return luminance(pixel_rgb(image, *project_down(eye, point))) / shade


def light_cell(x, z, cell_size=CHECKER_CELL_SIZE):
    """True for a light checker cell: even parity of the cell's region UV index (u along x, v along z)."""
    return ((math.floor(x / cell_size) + math.floor(z / cell_size)) % 2) == 0


def set_surface(editor, scene, **values):
    reply = editor.call("terrain_set_surface", dict({"scene_name": scene, "terrain_name": CHECKER_NAME}, **values))
    editor.wait_idle()
    return reply


def block_tones(image, eye, cell_size, kx_range, kz_range):
    """The tones at the cell centres of a block of cells around the world origin, split by parity."""
    lights, darks = [], []
    for kx in kx_range:
        for kz in kz_range:
            x, z = (kx + 0.5) * cell_size, (kz + 0.5) * cell_size
            (lights if light_cell(x, z, cell_size) else darks).append(flat_tone(image, eye, [x, 0.0, z]))
    return lights, darks


def tones_match(lights, darks, count):
    """Every cell has its parity's tone: the counts, the ratio of the tones and each tone within a quarter gap of the shader's."""
    return ((len(lights) == count) and (len(darks) == count) and (min(lights) > TONE_RATIO_MIN * max(darks))
            and all(abs(t - CHECKER_LIGHT) < 0.25 * TONE_GAP for t in lights) and all(abs(t - CHECKER_DARK) < 0.25 * TONE_GAP for t in darks))


def run_checker_cells(editor, scene, top, eye, chunk_count):
    """The Checker Cells setting: a denser count splits a 16-cell cell, undo restores the image, borders stay continuous."""
    state = editor.call("terrain_get", {"scene_name": scene, "terrain_name": CHECKER_NAME})
    check("render checker: a new terrain has 16 checker cells per region side, cells of 16 m",
          (state.get("checker_cells") == 16) and (state.get("checker_cell_size") == 16.0), f"{state.get('checker_cells')}, {state.get('checker_cell_size')}")
    # Two points in one 16 m cell, in two cells of different parity at 64 cells per region (4 m).
    dense = 256.0 / 64
    a_point, b_point = [0.5 * dense, 0.0, 0.5 * dense], [1.5 * dense, 0.0, 0.5 * dense]
    same_16 = abs(flat_tone(top, eye, a_point) - flat_tone(top, eye, b_point)) < 0.25 * TONE_GAP
    depth = undo_depth(editor)
    reply = set_surface(editor, scene, checker_cells=64)
    _, dense_image = render_down(editor, scene, "checker_64.pfm", eye)
    a_tone, b_tone = flat_tone(dense_image, eye, a_point), flat_tone(dense_image, eye, b_point)
    light_tone, dark_tone = (a_tone, b_tone) if light_cell(a_point[0], a_point[2], dense) else (b_tone, a_tone)
    check("render checker: at 64 cells two points of one 16-cell cell show the two tones, as one undo entry",
          same_16 and reply.get("recorded") and (reply.get("checker_cells") == 64) and (undo_depth(editor) == depth + 1)
          and (light_cell(a_point[0], a_point[2], dense) != light_cell(b_point[0], b_point[2], dense))
          and tones_match([light_tone], [dark_tone], 1),
          f"same at 16 {same_16}, light {light_tone:.3f}, dark {dark_tone:.3f}, depth {undo_depth(editor) - depth}")
    check("render checker: a checker cells change rebuilds no chunk", reply.get("rebuilt_chunks") == 0, f"rebuilt_chunks {reply.get('rebuilt_chunks')}")
    editor.call("undo")
    editor.wait_idle()
    _, undone = render_down(editor, scene, "checker_undo_64.pfm", eye)
    mean, largest = image_difference(top[2], undone[2])
    check("render checker: undo of the checker cell change restores 16 cells and the 16-cell image",
          (editor.call("terrain_get", {"scene_name": scene, "terrain_name": CHECKER_NAME}).get("checker_cells") == 16)
          and (largest < 1.0e-3), f"mean {mean:.5f}, max {largest:.5f}")

    # A snow height change rebuilds every chunk once (the ramp is vertex data); its undo rebuilds them again.
    snow = set_surface(editor, scene, snow_height=-20.0)
    check("render checker: a snow height change rebuilds every chunk once, as one undo entry",
          snow.get("recorded") and (snow.get("rebuilt_chunks") == chunk_count) and (snow.get("snow_height") == -20.0) and (undo_depth(editor) == depth + 1),
          f"rebuilt_chunks {snow.get('rebuilt_chunks')} of {chunk_count}, snow {snow.get('snow_height')}")
    unchanged = set_surface(editor, scene, snow_height=-20.0, checker_cells=16)
    check("render checker: terrain_set_surface with the current values records nothing and rebuilds nothing",
          (not unchanged.get("recorded")) and (unchanged.get("rebuilt_chunks") == 0) and (undo_depth(editor) == depth + 1),
          f"recorded {unchanged.get('recorded')}, rebuilt {unchanged.get('rebuilt_chunks')}")
    editor.call("undo")
    editor.wait_idle()
    restored = editor.call("terrain_get", {"scene_name": scene, "terrain_name": CHECKER_NAME})
    check("render checker: undo of the snow height restores it and keeps the checker cells",
          (restored.get("snow_height") == 120.0) and (restored.get("checker_cells") == 16), f"snow {restored.get('snow_height')}, cells {restored.get('checker_cells')}")

    # Continuity over the four regions' borders at the largest count (one cell per sample quad) and at 2.
    for cells, eye_height, kx_range, kz_range in ((256, 10.0, range(-3, 3), range(-2, 2)), (2, 500.0, range(-2, 2), range(-2, 2))):
        set_surface(editor, scene, checker_cells=cells)
        cell_size = 256.0 / cells
        block_eye = [0.0, eye_height, 0.0]
        _, image = render_down(editor, scene, f"checker_{cells}.pfm", block_eye)
        lights, darks = block_tones(image, block_eye, cell_size, kx_range, kz_range)
        check(f"render checker: at {cells} cells per region the pattern is continuous over the four regions' borders",
              tones_match(lights, darks, len(kx_range) * len(kz_range) // 2),
              f"light cells {min(lights):.3f} .. {max(lights):.3f}, dark cells {min(darks):.3f} .. {max(darks):.3f}")
    refused = editor.refusal("terrain_set_surface", {"scene_name": scene, "terrain_name": CHECKER_NAME, "checker_cells": 512})
    refused_odd = editor.refusal("terrain_set_surface", {"scene_name": scene, "terrain_name": CHECKER_NAME, "checker_cells": 48})
    check("render checker: terrain_set_surface refuses checker cells above the region size and a count that is not a power of two",
          (refused is not None) and (refused_odd is not None), f"{refused}; {refused_odd}")
    set_surface(editor, scene, checker_cells=16)


def run_render_checker(editor):
    scene = create_scene(editor)
    add_sun(editor, scene)
    created = editor.call("terrain_create", dict(CHECKER_ARGS, scene_name=scene))
    editor.wait_idle()
    eye = [0.0, TOP_DOWN_HEIGHT, 0.0]
    top_path, top = render_down(editor, scene, "checker_top_down.pfm", eye)

    # Two world points in adjacent cells on either side of the shared edge of regions (0, *) and (1, *).
    half = 0.5 * CHECKER_CELL_SIZE
    a_point, b_point = [-half, 0.0, half], [half, 0.0, half]
    a_rgb = pixel_rgb(top, *project_down(eye, a_point))
    b_rgb = pixel_rgb(top, *project_down(eye, b_point))
    a_light, b_light = light_cell(a_point[0], a_point[2]), light_cell(b_point[0], b_point[2])
    a_tone, b_tone = flat_tone(top, eye, a_point), flat_tone(top, eye, b_point)
    light_tone, dark_tone = (a_tone, b_tone) if a_light else (b_tone, a_tone)
    check("render checker: adjacent cells across a region border have the shader's two checker tones, both near gray",
          (a_light != b_light) and tones_match([light_tone], [dark_tone], 1) and is_near_gray(a_rgb) and is_near_gray(b_rgb),
          f"light tone {light_tone:.3f} (shader {CHECKER_LIGHT}), dark tone {dark_tone:.3f} (shader {CHECKER_DARK}), rgb {a_rgb}, {b_rgb}")

    # Every cell centre of a 6 x 4 block around the corner of the four regions has the tone of its parity.
    lights, darks = block_tones(top, eye, CHECKER_CELL_SIZE, range(-3, 3), range(-2, 2))
    check("render checker: the pattern is continuous over the four regions' borders (each cell's tone is its parity's)",
          tones_match(lights, darks, 12), f"light cells {min(lights):.3f} .. {max(lights):.3f}, dark cells {min(darks):.3f} .. {max(darks):.3f}")
    # Two pixels beside the region border x = 0, one each side, inside one cell row.
    left  = pixel_rgb(top, project_down(eye, [0.0, 0.0, half])[0] - 3.0, project_down(eye, [0.0, 0.0, half])[1])
    right = pixel_rgb(top, project_down(eye, [0.0, 0.0, half])[0] + 3.0, project_down(eye, [0.0, 0.0, half])[1])
    tone_gap = luminance(a_rgb if a_light else b_rgb) - luminance(b_rgb if a_light else a_rgb)
    check("render checker: on the region border the tone changes from one cell to the next as inside a region",
          (abs(luminance(left) - luminance(a_rgb)) < 0.25 * tone_gap) and (abs(luminance(right) - luminance(b_rgb)) < 0.25 * tone_gap),
          f"left {left} (cell {a_rgb}), right {right} (cell {b_rgb})")

    run_checker_cells(editor, scene, top, eye, created.get("chunk_count"))

    # V.N only: the image is the same without the sun and with a red sun four times as bright.
    editor.call("edit_light", {"scene_name": scene, "light_name": "Sun", "intensity": 0.0})
    editor.wait_idle()
    _, dark_sun = render_down(editor, scene, "checker_no_sun.pfm", eye)
    editor.call("edit_light", {"scene_name": scene, "light_name": "Sun", "intensity": 12.0, "color": [1.0, 0.2, 0.1]})
    editor.wait_idle()
    _, red_sun = render_down(editor, scene, "checker_red_sun.pfm", eye)
    editor.call("edit_light", {"scene_name": scene, "light_name": "Sun", "intensity": 3.0, "color": [1.0, 1.0, 1.0]})
    editor.wait_idle()
    no_sun_mean, no_sun_max = image_difference(top[2], dark_sun[2])
    red_mean, red_max = image_difference(top[2], red_sun[2])
    check("render checker: the image is the same with the sun off and with a bright red sun (V.N shading only)",
          (no_sun_max < 1.0e-3) and (red_max < 1.0e-3),
          f"sun off: mean {no_sun_mean:.5f}, max {no_sun_max:.5f}; red sun: mean {red_mean:.5f}, max {red_max:.5f}")

    # A steep plateau side, seen from above at a grazing angle, is darker than the flat top seen head on.
    # Level 0 everywhere: a coarser level draws the plateau's side on fewer vertices than the sampled points.
    editor.call("set_graphics_preset", {"lod_enabled": False})
    editor.wait_idle()
    raised = editor.call("terrain_stroke", {"scene_name": scene, "terrain_name": CHECKER_NAME, "operation": "raise", "points": [PLATEAU_CENTRE],
                                           "radius": PLATEAU_RADIUS, "strength": PLATEAU_HEIGHT, "falloff": 0.4, "time_step": 1.0})
    editor.wait_idle()
    plateau_eye = [PLATEAU_CENTRE[0], PLATEAU_HEIGHT + TOP_DOWN_HEIGHT, PLATEAU_CENTRE[1]]
    plateau_path, plateau = render_down(editor, scene, "checker_plateau.pfm", plateau_eye)
    # Per tone: [light, dark] samples, compared like against like.
    steep, flat = ([], []), ([], [])
    for step in range(16):
        angle = 2.0 * math.pi * step / 16.0
        for r in [float(r) for r in range(0, 6)] + [16.0 + float(r) for r in range(0, 14)]:
            x = PLATEAU_CENTRE[0] + r * math.cos(angle)
            z = PLATEAU_CENTRE[1] + r * math.sin(angle)
            reply = editor.call("terrain_get_height", {"scene_name": scene, "terrain_name": CHECKER_NAME, "x": x, "z": z})
            if reply.get("outside"):
                continue
            normal = reply.get("normal", [0.0, 1.0, 0.0])
            value = luminance(pixel_rgb(plateau, *project_down(plateau_eye, [x, reply["height"], z])))
            tone = 0 if light_cell(x, z) else 1
            # A sample on an antialiased cell edge has neither tone.
            if min(x % CHECKER_CELL_SIZE, -x % CHECKER_CELL_SIZE, z % CHECKER_CELL_SIZE, -z % CHECKER_CELL_SIZE) < 1.0:
                continue
            if (r < 6.0) and (normal[1] > 0.999):
                flat[tone].append(value)
            elif normal[1] < 0.5:
                steep[tone].append(value)
    check("render checker: a steep side of a sculpted plateau, seen at a grazing angle, is darker than the flat top seen head on",
          raised.get("recorded") and all((len(steep[t]) >= 8) and (len(flat[t]) >= 8) and (max(steep[t]) < min(flat[t])) for t in (0, 1)),
          "; ".join(f"{('light', 'dark')[t]}: {len(steep[t])} steep samples up to {max(steep[t], default=-1):.3f}, "
                    f"{len(flat[t])} top samples from {min(flat[t], default=-1):.3f}" for t in (0, 1)))

    # Far chunks at a higher level of detail: the checker fades to its mean tone instead of aliasing.
    editor.call("set_graphics_preset", {"lod_enabled": True})
    editor.wait_idle()
    far_eye = [-250.0, 30.0, 0.0]
    chunk_ids = [chunk["id"] for chunk in created.get("chunks", [])]
    editor.call("set_item_property", {"item_id": created["id"], "property": "visible", "value": "false"})
    editor.wait_idle()
    far_empty_path, _ = render_camera(editor, scene, "checker_far_empty.pfm", {"eye": far_eye, "target": [256.0, 0.0, 0.0]})
    editor.call("set_item_property", {"item_id": created["id"], "property": "visible", "value": "true"})
    editor.wait_idle()
    far_path, far_reply = render_camera(editor, scene, "checker_far.pfm", {"eye": far_eye, "target": [256.0, 0.0, 0.0]}, lod_nodes=chunk_ids)
    width, height, far_pixels = read_linear(far_path)
    _, _, far_empty = read_linear(far_empty_path)
    def is_terrain(x, y):
        return differs(far_pixels, far_empty, 4 * (y * width + x), epsilon=0.02)
    edge_row = next((y for y in range(height) if is_terrain(width // 2, y)), None)
    band = []
    if edge_row is not None:
        for y in range(edge_row + 2, min(edge_row + 8, height)):
            for x in range(width // 4, (3 * width) // 4):
                if is_terrain(x, y):
                    i = 4 * (y * width + x)
                    band.append(luminance(far_pixels[i:i + 3]))
    mean = sum(band) / max(len(band), 1)
    deviation = math.sqrt(sum((v - mean) ** 2 for v in band) / max(len(band), 1))
    selection = far_reply.get("lod_selection", {})
    far_levels = [max(entry.get("levels", [0])) for entry in selection.get("entries", []) if entry.get("purpose") == "color"]
    check("render checker: the far band of chunks at a higher level shows no strong aliasing (small pixel deviation)",
          (len(band) > 500) and (deviation < 0.1 * tone_gap) and (max(far_levels, default=0) > 0),
          f"edge row {edge_row}, {len(band)} band pixels, deviation {deviation:.4f} (tone gap {tone_gap:.4f}), highest level {max(far_levels, default=0)}")
    print(f"images: {top_path}, {plateau_path}, {far_path}", flush=True)
    # Each open scene's viewport holds about 30 GPU timers of the device's 128; the later groups open scenes of their own.
    editor.close(scene)


# The default look (Shader Debug None): the lit material times the ramp's vertex colors, with shadows received.
LIT_NAME      = "Lit Terrain"
LIT_EYE       = [0.0, TOP_DOWN_HEIGHT, 0.0]
CASTER_HEIGHT = 25.0
CASTER_SIZE   = 8.0


def run_render_lit(editor):
    scene = create_scene(editor)
    add_sun(editor, scene)
    created = editor.call("terrain_create", dict(CHECKER_ARGS, name=LIT_NAME, scene_name=scene))
    editor.wait_idle()
    total = IMAGE_SIZE[0] * IMAGE_SIZE[1]
    _, lit = render_down(editor, scene, "lit.pfm", LIT_EYE, shader_debug=SHADER_DEBUG_NONE)
    _, base = render_down(editor, scene, "lit_base_color.pfm", LIT_EYE, shader_debug=SHADER_DEBUG_BASE_COLOR)
    _, checker = render_down(editor, scene, "lit_checker.pfm", LIT_EYE)
    editor.call("set_item_property", {"item_id": created["id"], "property": "visible", "value": "false"})
    editor.wait_idle()
    _, empty = render_down(editor, scene, "lit_empty.pfm", LIT_EYE, shader_debug=SHADER_DEBUG_NONE)
    editor.call("set_item_property", {"item_id": created["id"], "property": "visible", "value": "true"})
    editor.wait_idle()

    # The whole view is terrain: every pixel differs from the empty scene, has the grass color as its resolved base
    # color, and is lit in that color: its green over red and green over blue are past halfway from gray to the grass's.
    covered = sum(1 for i in range(0, 4 * total, 4) if differs(lit[2], empty[2], i))
    grass = sum(1 for i in range(0, 4 * total, 4) if all(abs(base[2][i + c] - RAMP_GRASS[c]) < 0.01 for c in range(3)))
    green_over_red  = 1.0 + 0.5 * ((RAMP_GRASS[1] / RAMP_GRASS[0]) - 1.0)
    green_over_blue = 1.0 + 0.5 * ((RAMP_GRASS[1] / RAMP_GRASS[2]) - 1.0)
    in_ramp_color = 0
    for i in range(0, 4 * total, 4):
        r, g, b = lit[2][i:i + 3]
        if (r > 0.0) and (b > 0.0) and (g > green_over_red * r) and (g > green_over_blue * b):
            in_ramp_color += 1
    check("render lit: the terrain covers the view, its base color is the ramp's grass and it is lit in that color",
          (covered > 0.99 * total) and (grass > 0.99 * total) and (in_ramp_color > 0.99 * total),
          f"covered {covered}, grass base {grass}, lit in the ramp color {in_ramp_color} of {total}; centre lit {pixel_rgb(lit, 160, 90)}, base {pixel_rgb(base, 160, 90)}")
    checker_mean, _ = image_difference(lit[2], checker[2])
    check("render lit: the default look is not the checker", checker_mean > 0.05, f"mean difference {checker_mean:.4f}")

    # The sun lights it: off, the terrain darkens; red, it turns red.
    lit_lum = sum(luminance(lit[2][i:i + 3]) for i in range(0, 4 * total, 4)) / total
    editor.call("edit_light", {"scene_name": scene, "light_name": "Sun", "intensity": 0.0})
    editor.wait_idle()
    _, no_sun = render_down(editor, scene, "lit_no_sun.pfm", LIT_EYE, shader_debug=SHADER_DEBUG_NONE)
    editor.call("edit_light", {"scene_name": scene, "light_name": "Sun", "intensity": 3.0, "color": [1.0, 0.2, 0.1]})
    editor.wait_idle()
    _, red_sun = render_down(editor, scene, "lit_red_sun.pfm", LIT_EYE, shader_debug=SHADER_DEBUG_NONE)
    editor.call("edit_light", {"scene_name": scene, "light_name": "Sun", "intensity": 3.0, "color": [1.0, 1.0, 1.0]})
    editor.wait_idle()
    no_sun_lum = sum(luminance(no_sun[2][i:i + 3]) for i in range(0, 4 * total, 4)) / total
    centre = (IMAGE_SIZE[0] // 2, IMAGE_SIZE[1] // 2)
    white_rgb, red_rgb = pixel_rgb(lit, *centre), pixel_rgb(red_sun, *centre)
    white_r_over_g = white_rgb[0] / max(white_rgb[1], 1.0e-6)
    red_r_over_g   = red_rgb[0] / max(red_rgb[1], 1.0e-6)
    # Coarse bounds: the sun is the scene's main light, and the red sun's own r / g is far above 2.
    check("render lit: the sun lights the terrain (off it is less than half as bright, a red sun reddens it)",
          (no_sun_lum < 0.5 * lit_lum) and (red_r_over_g > 2.0 * white_r_over_g),
          f"mean luminance {lit_lum:.4f}, sun off {no_sun_lum:.4f}; r / g white {white_r_over_g:.3f}, red {red_r_over_g:.3f}")

    # A box above the terrain casts its shadow on it: terrain pixels (world y 0, not the box) darken, 80 % to 150 % of the
    # pixels of the box's top face seen at the ground's distance (the shadow falls beside the box), the rest keeps its color.
    editor.call("create_shape", {"scene_name": scene, "shape": "box", "name": "Caster", "size": [CASTER_SIZE, 1.0, CASTER_SIZE],
                                 "position": [0.0, CASTER_HEIGHT, 0.0], "motion_mode": "none"})
    editor.wait_idle()
    _, shadowed = render_down(editor, scene, "lit_shadowed.pfm", LIT_EYE, shader_debug=SHADER_DEBUG_NONE)
    _, world = render_down(editor, scene, "lit_world.pfm", LIT_EYE, shader_debug=SHADER_DEBUG_WORLD_POSITION)
    caster_pixels, darkened, kept, terrain_pixels = 0, 0, 0, 0
    for i in range(0, 4 * total, 4):
        y = world[2][i + 1]
        if y > 1.0:
            caster_pixels += 1
            continue
        if abs(y) > 0.05:
            continue
        terrain_pixels += 1
        before, after = luminance(lit[2][i:i + 3]), luminance(shadowed[2][i:i + 3])
        if after < 0.6 * before:
            darkened += 1
        elif abs(after - before) < 0.02 * before:
            kept += 1
    caster_top = CASTER_HEIGHT + 0.5
    shadow_pixels = caster_pixels * ((LIT_EYE[1] - caster_top) / LIT_EYE[1]) ** 2
    check("render lit: a box above the terrain shadows it (terrain pixels of the shadow's size darken, the rest keeps its color)",
          (caster_pixels > 50) and (0.8 * shadow_pixels <= darkened <= 1.5 * shadow_pixels) and (kept > 0.95 * (terrain_pixels - darkened)),
          f"box {caster_pixels} pixels, its shadow {shadow_pixels:.0f}, terrain {terrain_pixels}, darkened {darkened}, unchanged {kept}")
    editor.close(scene)


# --- pick ---------------------------------------------------------------------------------------

def run_pick(editor, scene, created):
    chunk_ids = {chunk["id"] for chunk in created["chunks"]}
    for x, z in ((-200.25, -150.5), (0.3, 0.7), (190.0, 230.125)):
        expected = height_at(editor, scene, x, z)
        hit = editor.call("raycast", {"scene_name": scene, "origin": [x, 1000.0, z], "direction": [0.0, -1.0, 0.0], "max_distance": 5000.0})
        ok = hit.get("hit") and not expected.get("outside") and (hit.get("mesh_id") in chunk_ids) \
            and (abs(hit["position"][1] - expected["height"]) <= 1.0e-3)
        check(f"pick: a ray straight down at ({x}, {z}) hits a terrain chunk at the terrain_get_height height within 1 mm", ok,
              f"ray {hit.get('position')} on {hit.get('mesh_name')}, height {expected.get('height')}")
    outside = height_at(editor, scene, 300.0, 0.0)
    check("pick: terrain_get_height reports outside beyond the terrain", outside.get("outside") is True, str(outside))

    # A click on a chunk in the scene's viewport selects the terrain item.
    viewport = isolate_viewport(editor.call, scene_name=scene)
    camera_name = viewport.get("camera")
    half = math.radians(-90.0) * 0.5
    editor.call("set_node_transform", {"scene_name": scene, "node_name": camera_name, "translation": [12.0, 150.0, 7.0],
                                       "rotation_xyzw": [math.sin(half), 0.0, 0.0, math.cos(half)]})
    editor.call("edit_camera", {"scene_name": scene, "camera_name": camera_name, "z_far": 1000.0})
    editor.call("select_items", {"scene_name": scene, "ids": []})
    editor.wait_idle()
    editor.call("mouse_click", {"x": viewport["x"] + viewport["width"] * 0.5, "y": viewport["y"] + viewport["height"] * 0.5})
    editor.wait_idle()
    selection = editor.call("get_selection")
    selected_ids = [item.get("id") for item in selection.get("items", selection.get("selection", []))]
    check("pick: a click on a chunk in the viewport selects the terrain item", selected_ids == [created["id"]], str(selection)[:300])


# --- query --------------------------------------------------------------------------------------

QUERY_FLAT_NAME     = "Query Flat"
QUERY_FLAT_ORIGIN   = [100.0, 3.5, 200.0]
QUERY_FLAT_HEIGHT   = 2.0  # the fill; the world surface is QUERY_FLAT_ORIGIN[1] above it
QUERY_FLAT_ARGS     = {"name": QUERY_FLAT_NAME, "position": QUERY_FLAT_ORIGIN, "sample_spacing": 1.0, "region_size": 64,
                       "region_min": [0, 0], "region_count": [2, 2], "fill": {"kind": "flat", "height": QUERY_FLAT_HEIGHT}}
QUERY_NOISE_NAME    = "Query Noise"
QUERY_NOISE_ORIGIN  = [-300.0, 1.0, 50.0]
# Short features on a 0.5 m grid: the two diagonals of a quad give heights far apart, so the split is seen.
QUERY_NOISE_ARGS    = {"name": QUERY_NOISE_NAME, "position": QUERY_NOISE_ORIGIN, "sample_spacing": 0.5, "region_size": 64,
                       "region_min": [0, 0], "region_count": [2, 1],
                       "fill": {"kind": "noise", "height": 0.0, "amplitude": 8.0, "feature_size": 4.0, "octave_count": 3, "seed": 11}}


def terrain_ray(editor, scene, name, origin, direction, max_distance=None):
    arguments = {"scene_name": scene, "terrain_name": name, "origin": origin, "direction": direction}
    if max_distance is not None:
        arguments["max_distance"] = max_distance
    return editor.call("terrain_raycast", arguments)


def near(a, b, tolerance=1.0e-3):
    return (a is not None) and (b is not None) and (len(a) == len(b)) and all(abs(x - y) <= tolerance for x, y in zip(a, b))


def check_ray(label, reply, distance, position, normal, face):
    ok = (reply.get("hit") is True) and (abs(reply.get("distance", -1.0) - distance) <= 1.0e-3) and near(reply.get("position"), position) \
        and near(reply.get("normal"), normal, 1.0e-4) and (reply.get("face") == face)
    check(f"query: {label}", ok, f"{reply} (expected distance {distance}, position {position}, normal {normal}, {face})")


def run_query(editor):
    """terrain_raycast (doc/editor/terrain.md "MCP"): hits at known positions on a flat terrain, agreement with
    terrain_get_height and the chunk meshes' raycast on a noise terrain, back faces, misses, a removed region and a
    moved terrain."""
    import random
    scene = create_scene(editor)
    for arguments in (QUERY_FLAT_ARGS, QUERY_NOISE_ARGS):
        editor.call("terrain_create", dict(arguments, scene_name=scene))
        editor.wait_idle()
    ox, oy, oz = QUERY_FLAT_ORIGIN
    surface = oy + QUERY_FLAT_HEIGHT
    up = [0.0, 1.0, 0.0]

    # Known hits on the flat terrain, its translation applied.
    check_ray("a ray straight down on the flat terrain hits its surface at the known world position",
              terrain_ray(editor, scene, QUERY_FLAT_NAME, [ox + 10.25, 50.0, oz + 20.5], [0.0, -2.0, 0.0]),
              50.0 - surface, [ox + 10.25, surface, oz + 20.5], up, "front")
    check_ray("an oblique ray (1, -1, 0.5) hits the flat terrain at its distance in metres along the ray",
              terrain_ray(editor, scene, QUERY_FLAT_NAME, [ox, surface + 14.5, oz + 64.0], [1.0, -1.0, 0.5]),
              14.5 * 1.5, [ox + 14.5, surface, oz + 64.0 + 7.25], up, "front")
    check_ray("a ray from below hits the back face",
              terrain_ray(editor, scene, QUERY_FLAT_NAME, [ox + 30.5, surface - 7.0, oz + 90.0], [0.0, 1.0, 0.0]),
              7.0, [ox + 30.5, surface, oz + 90.0], up, "back")
    # Each miss has a control ray beside it that hits, so the miss is the terrain's edge or the ray's direction.
    down = [0.0, -1.0, 0.0]
    misses = (
        # Local (20, -80): beside the terrain, and on it if the translation were dropped.
        ("beside the terrain",              ([ox + 20.0, 50.0, oz - 80.0], down, None),             ([ox + 20.0, 50.0, oz + 0.5], down, None)),
        ("beyond the far edge",             ([ox + 127.5, 50.0, oz + 20.5], down, None),            ([ox + 126.5, 50.0, oz + 20.5], down, None)),
        ("pointing away from the surface",  ([ox + 10.25, 50.0, oz + 20.5], up, None),              ([ox + 10.25, 50.0, oz + 20.5], down, None)),
        ("from below pointing down",        ([ox + 10.25, surface - 1.0, oz + 20.5], down, None),   ([ox + 10.25, surface - 1.0, oz + 20.5], up, None)),
        ("whose surface lies beyond max_distance",
         ([ox + 10.25, 50.0, oz + 20.5], down, 50.0 - surface - 0.5), ([ox + 10.25, 50.0, oz + 20.5], down, 50.0 - surface + 0.5))
    )
    for label, miss, control in misses:
        miss_reply = terrain_ray(editor, scene, QUERY_FLAT_NAME, *miss)
        control_reply = terrain_ray(editor, scene, QUERY_FLAT_NAME, *control)
        check(f"query: a ray {label} misses, its control ray hits", (miss_reply.get("hit") is False) and (control_reply.get("hit") is True),
              f"miss {miss_reply}, control {control_reply}")

    # The noise terrain: rays at surface points from above and below hit where terrain_get_height and the chunk mesh say.
    generator = random.Random(5)
    agreements = []
    for n in range(40):
        lx, lz = generator.uniform(2.0, 61.0), generator.uniform(2.0, 29.5)
        tx, tz = QUERY_NOISE_ORIGIN[0] + lx, QUERY_NOISE_ORIGIN[2] + lz
        ty = named_height(editor, scene, QUERY_NOISE_NAME, tx, tz)
        elevation = math.radians(generator.uniform(25.0, 80.0))
        azimuth = generator.uniform(0.0, 2.0 * math.pi)
        below = (n % 4) == 3
        sign = -1.0 if below else 1.0
        offset = [30.0 * math.cos(elevation) * math.cos(azimuth), sign * 30.0 * math.sin(elevation), 30.0 * math.cos(elevation) * math.sin(azimuth)]
        origin = [tx + offset[0], ty + offset[1], tz + offset[2]]
        direction = [-offset[0], -offset[1], -offset[2]]
        reply = terrain_ray(editor, scene, QUERY_NOISE_NAME, origin, direction)
        if not reply.get("hit"):
            agreements.append((n, False, f"no hit toward the surface point ({tx:.3f}, {ty:.3f}, {tz:.3f})"))
            continue
        hx, hy, hz = reply["position"]
        height = named_height(editor, scene, QUERY_NOISE_NAME, hx, hz)
        good = (height is not None) and (abs(height - hy) <= 1.0e-3) and (reply.get("face") == ("back" if below else "front")) \
            and (reply.get("distance") <= 30.0 * 1.0001)
        detail = f"hit ({hx:.4f}, {hy:.4f}, {hz:.4f}) {reply.get('face')}, height there {height}"
        if not below:
            mesh_hit = editor.call("raycast", {"scene_name": scene, "origin": origin, "direction": direction, "max_distance": 100.0})
            good = good and str(mesh_hit.get("mesh_name", "")).startswith("chunk ") and (abs(mesh_hit.get("distance", -1.0) - reply["distance"]) <= 1.0e-3)
            detail += f", chunk mesh ray {mesh_hit.get('distance')} on {mesh_hit.get('mesh_name')}"
        agreements.append((n, good, detail))
    bad = [f"ray {n}: {detail}" for n, good, detail in agreements if not good]
    check("query: 40 rays at noise surface points (10 from below, back faces) hit at the terrain_get_height height within 1 mm, "
          "and those from above at the chunk mesh's raycast distance within 1 mm",
          (len(agreements) == 40) and not bad, "; ".join(bad[:4])[:600])

    # A removed region takes its quads out of the ray; undo brings them back.
    removed_point = [ox + 100.25, 50.0, oz + 100.75]
    kept_point = [ox + 100.25, 50.0, oz + 30.75]
    before = terrain_ray(editor, scene, QUERY_FLAT_NAME, removed_point, [0.0, -1.0, 0.0])
    editor.call("terrain_remove_region", {"scene_name": scene, "terrain_name": QUERY_FLAT_NAME, "region": [1, 1]})
    editor.wait_idle()
    after = terrain_ray(editor, scene, QUERY_FLAT_NAME, removed_point, [0.0, -1.0, 0.0])
    kept = terrain_ray(editor, scene, QUERY_FLAT_NAME, kept_point, [0.0, -1.0, 0.0])
    check("query: a ray over a region hits it, misses after the region is removed, while the region beside it still hits",
          (before.get("hit") is True) and (after.get("hit") is False) and (kept.get("hit") is True), f"before {before}, after {after}, beside {kept}")
    editor.call("undo")
    editor.wait_idle()
    restored = terrain_ray(editor, scene, QUERY_FLAT_NAME, removed_point, [0.0, -1.0, 0.0])
    check("query: undo of the removal gives the ray its hit back", restored.get("hit") is True, str(restored))

    # A moved terrain: the ray follows the new translation.
    moved = [ox + 50.0, oy + 10.0, oz - 20.0]
    editor.call("set_node_transform", {"scene_name": scene, "node_name": QUERY_FLAT_NAME, "translation": moved})
    editor.wait_idle()
    position = terrain_get_named(editor, scene, QUERY_FLAT_NAME).get("position")
    moved_surface = moved[1] + QUERY_FLAT_HEIGHT
    check_ray("after the terrain moved by (50, 10, -20), a ray straight down hits at the moved surface",
              terrain_ray(editor, scene, QUERY_FLAT_NAME, [moved[0] + 10.25, 50.0, moved[2] + 20.5], [0.0, -1.0, 0.0]),
              50.0 - moved_surface, [moved[0] + 10.25, moved_surface, moved[2] + 20.5], up, "front")
    old_place = terrain_ray(editor, scene, QUERY_FLAT_NAME, [ox + 2.0, 50.0, oz + 110.0], [0.0, -1.0, 0.0])
    check("query: the moved terrain reports its translation and a ray at a point it left misses",
          near(position, moved) and (old_place.get("hit") is False), f"position {position}, ray {old_place}")

    for label, expected, arguments in (
        ("a zero direction",        "non-zero",                 {"origin": [0.0, 10.0, 0.0], "direction": [0.0, 0.0, 0.0]}),
        ("a missing direction",     "give the world ray",       {"origin": [0.0, 10.0, 0.0]}),
        ("an origin of 2 numbers",  "'origin' must be an array of 3 numbers", {"origin": [0.0, 10.0], "direction": [0.0, -1.0, 0.0]}),
        ("a direction of strings",  "'direction' must be an array of 3 finite numbers", {"origin": [0.0, 10.0, 0.0], "direction": ["0", "-1", "0"]}),
        ("a negative max_distance", "must not be negative",     {"origin": [0.0, 10.0, 0.0], "direction": [0.0, -1.0, 0.0], "max_distance": -1.0}),
        ("an unknown argument",     "unknown argument 'bogus'", {"origin": [0.0, 10.0, 0.0], "direction": [0.0, -1.0, 0.0], "bogus": 1}),
        ("an unknown terrain",      "no terrain named",         {"origin": [0.0, 10.0, 0.0], "direction": [0.0, -1.0, 0.0], "terrain_name": "No Such Terrain"})
    ):
        merged = dict({"scene_name": scene, "terrain_name": QUERY_FLAT_NAME}, **arguments)
        refusal = editor.refusal("terrain_raycast", merged)
        check(f"query: terrain_raycast refuses {label} ('{expected}')", (refusal is not None) and (expected in refusal), str(refusal)[:200])
    editor.close(scene)


# --- collision ----------------------------------------------------------------------------------

COLLISION_NAME   = "Collision Terrain"
COLLISION_ORIGIN = [0.0, 1.0, 0.0]
COLLISION_FILL   = 2.0  # the flat fill; the world surface is COLLISION_ORIGIN[1] above it
COLLISION_ARGS   = {"name": COLLISION_NAME, "position": COLLISION_ORIGIN, "sample_spacing": 1.0, "region_size": 64,
                    "region_min": [0, 0], "region_count": [2, 2], "fill": {"kind": "flat", "height": COLLISION_FILL}}
BOX_HALF         = 0.5
# Far from the plateau, so even the cells of collision level 4 around it are flat.
FLAT_POINT       = (12.0, 100.0)
RAISE_POINT      = (44.0, 100.0)
# A gentle hill in chunk (1, 1), clear of the boxes of the region checks.
SLOPE_POINT      = (88.0, 80.0)
# A box woken by a play: frames per poll, the bound on frames until it sleeps again and how far it may move meanwhile.
SLOPE_POLL_FRAMES     = 6
SLOPE_RESLEEP_FRAMES  = 120
SLOPE_TOLERANCE       = 1.0e-3
# In the level 4 cell (32 .. 48, 96 .. 112) whose corner (48, 96) the rise lifts by 3 m, outside the rise itself:
# the level 4 surface there is 3 * (u - v) = 3 * (4 - 1) / 16 above the sample grid.
LEVEL_POINT      = (36.0, 97.0)
LEVEL_RISE       = 3.0 * 3.0 / 16.0
LEVEL_BOX_HALF   = 0.2
# Raise, undo and redo under a box and a stack of two in chunk (1, 0), clear of the other boxes; then a stroke in the
# same chunk away from them.
REDO_CENTRE          = (106.0, 48.0)
REDO_POINT           = (104.5, 48.0)
REDO_STACK_POINT     = (107.5, 48.0)
REDO_RISE            = 2.0
REDO_UNRELATED_POINT = (80.0, 24.0)
# How far from the surface a resting box may be: it settles up to 0.004 m in (Jolt), 0.005 m above (Box3D).
RESTING_CONTACT_DEPTH = 0.02


def settle(editor, seconds):
    """Runs `seconds` of simulation on the manual clock, waiting on the reported pending time."""
    editor.call("advance_time", {"seconds": seconds})
    deadline = time.monotonic() + 120.0
    while editor.call("advance_time", {}).get("pending_seconds", 0.0) > 0.0:
        if time.monotonic() > deadline:
            raise RuntimeError("advance_time did not run its seconds")
    editor.wait_idle()


@contextlib.contextmanager
def playing(editor, scene, end="keep"):
    """The scene plays inside the block. `end`: "keep" records the moved nodes as one undo entry, "revert" puts them
    back and records nothing."""
    editor.wait_idle()
    editor.call("physics_play", {"scene_name": scene})
    try:
        yield
    finally:
        editor.call("physics_stop", {"scene_name": scene, "result": end})
        editor.wait_idle()


def play_for(editor, scene, seconds, end="keep"):
    with playing(editor, scene, end):
        settle(editor, seconds)


def play_until_asleep(editor, scene, node_id, end="keep"):
    """Plays until the box sleeps, at most 40 s; returns its state at the end of the play."""
    with playing(editor, scene, end):
        state = {}
        for _ in range(40):
            settle(editor, 1.0)
            state = body_state(editor, scene, node_id)
            if state.get("is_active") is False:
                break
    return state


def moved_by(state, reference):
    return max(abs(p - q) for p, q in zip(state.get("position", [math.inf] * 3), reference.get("position", [0.0] * 3)))


def rests_again(state, reference):
    """A play wakes every body: it sleeps again where it lay."""
    return (state.get("is_active") is False) and (moved_by(state, reference) <= SLOPE_TOLERANCE)


def drop_box(editor, scene, name, x, y, z, half=BOX_HALF):
    reply = editor.call("create_shape", {"scene_name": scene, "shape": "box", "size": [2.0 * half] * 3, "position": [x, y, z],
                                         "motion_mode": "dynamic", "name": name})
    editor.wait_idle()
    node_id = reply.get("node_id", reply.get("id"))
    if node_id is None:
        node_id = next(n["id"] for n in editor.call("get_scene_nodes", {"scene_name": scene})["nodes"] if n["name"] == name)
    return node_id


def body_state(editor, scene, node_id):
    return editor.call("get_physics_state", {"scene_name": scene, "node_id": node_id})


def body_y(editor, scene, node_id):
    return body_state(editor, scene, node_id).get("position", [0.0, None, 0.0])[1]


def collision_counts(editor, scene):
    state = terrain_get_named(editor, scene, COLLISION_NAME)
    return state.get("collision_body_count"), state.get("chunk_count"), state.get("collision_dirty_count"), state


def check_rest(label, y, expected, tolerance=0.05):
    check(f"collision: {label}", (y is not None) and (abs(y - expected) <= tolerance), f"y {y}, expected {expected} +- {tolerance}")


def run_collision(editor):
    """Chunk collision bodies (doc/editor/terrain.md "Collision"): in the plays between the edits, dynamic boxes rest on
    the terrain surface and follow strokes, undo, region removal, a moved terrain, the collision level and a save and open."""
    scene = create_scene(editor)
    editor.call("terrain_create", dict(COLLISION_ARGS, scene_name=scene))
    editor.wait_idle()
    surface = COLLISION_ORIGIN[1] + COLLISION_FILL
    terrain_id = terrain_get_named(editor, scene, COLLISION_NAME).get("id")
    for label, tool, arguments in (
        ("create_physics_body", "create_physics_body", {"node_id": terrain_id, "motion_mode": "dynamic", "shape": "box", "half_extents": [1.0, 1.0, 1.0]}),
        ("edit_physics_body", "edit_physics_body", {"node_id": terrain_id, "motion_mode": "dynamic"}),
        ("set_item_property Node_physics.motion_mode", "set_item_property", {"item_id": terrain_id, "property": "Node_physics.motion_mode", "value": "Dynamic"})
    ):
        refusal = editor.refusal(tool, dict({"scene_name": scene}, **arguments))
        check(f"collision: {label} on the terrain item is refused: a terrain carries no rigid body",
              (refusal is not None) and ("carries no rigid body" in refusal), str(refusal)[:200])
    check("collision: the refused calls left the terrain item without a body",
          editor.refusal("get_physics_state", {"scene_name": scene, "node_id": terrain_id}) is not None)
    bodies, chunks, dirty, state = collision_counts(editor, scene)
    check("collision: a new terrain has one static body per chunk, collision level 0 and nothing dirty",
          (bodies == chunks == 4) and (dirty == 0) and (state.get("collision_level") == 0), f"bodies {bodies}, chunks {chunks}, dirty {dirty}")
    chunk_ids = [c["id"] for c in state.get("chunks", [])]
    chunk_body = body_state(editor, scene, chunk_ids[0]) if chunk_ids else {}
    refusal = editor.refusal("edit_physics_body", {"scene_name": scene, "node_id": chunk_ids[0], "gravity_factor": 0.5}) if chunk_ids else None
    check("collision: a chunk's body is static and the body tools refuse the chunk",
          (chunk_body.get("motion_mode") == "static") and (refusal is not None), f"body {chunk_body}, refusal {str(refusal)[:160]}")

    editor.call("advance_time", {"mode": "manual"})
    try:
        flat_box = drop_box(editor, scene, "flat box", FLAT_POINT[0], surface + 5.0, FLAT_POINT[1])
        beside_box = drop_box(editor, scene, "beside box", -10.0, surface + 5.0, 20.0)
        play_for(editor, scene, 3.0)
        check_rest("a box dropped on the flat terrain rests at the surface plus its half size", body_y(editor, scene, flat_box), surface + BOX_HALF)
        beside_y = body_y(editor, scene, beside_box)
        check("collision: a box dropped beside the terrain falls past its surface", (beside_y is not None) and (beside_y < surface - 10.0), f"y {beside_y}")
        flat_state = body_state(editor, scene, flat_box)
        check("collision: the resting box has gone to sleep", flat_state.get("is_active") is False, str(flat_state))

        # A raised plateau: its stroke builds the collision at its end.
        rise = 4.0
        stroke(editor, scene, COLLISION_NAME, "raise", [[40.0, 40.0]], radius=12.0, strength=rise, falloff=0.25, time_step=1.0)
        bodies, chunks, dirty, _ = collision_counts(editor, scene)
        check("collision: after a stroke every chunk has its body and none is dirty", (bodies == chunks) and (dirty == 0), f"{bodies}, {chunks}, {dirty}")
        plateau_box = drop_box(editor, scene, "plateau box", 40.0, surface + rise + 5.0, 40.0)
        play_for(editor, scene, 3.0)
        check_rest("a box dropped on the raised plateau rests on the plateau", body_y(editor, scene, plateau_box), surface + rise + BOX_HALF)

        # Bodies a stroke does not bury stay untouched: a box on a static slab under the terrain and a box on a gentle
        # slope, each in a chunk that a stroke away from them rebuilds.
        slab_under = editor.call("create_shape", {"scene_name": scene, "shape": "box", "size": [4.0, 0.5, 4.0], "position": [20.0, surface - 12.0, 30.0],
                                                  "motion_mode": "static", "name": "slab under"})
        editor.wait_idle()
        slab_under_id = slab_under.get("node_id", slab_under.get("id"))
        # On the slab from the start: a body below the surface that rests on nothing is lifted at a play's start.
        under_box = drop_box(editor, scene, "under box", 20.0, surface - 12.0 + 0.25 + BOX_HALF, 30.0)
        platform = editor.call("create_shape", {"scene_name": scene, "shape": "box", "size": [4.0, 0.5, 4.0], "position": [55.0, surface + 20.0, 55.0],
                                                "motion_mode": "static", "name": "platform"})
        editor.wait_idle()
        platform_id = platform.get("node_id", platform.get("id"))
        platform_box = drop_box(editor, scene, "platform box", 55.0, surface + 22.0, 55.0)
        stroke(editor, scene, COLLISION_NAME, "raise", [list(SLOPE_POINT)], radius=15.0, strength=3.0, falloff=1.0, time_step=1.0)
        slope_box = drop_box(editor, scene, "slope box", SLOPE_POINT[0] + 6.0, surface + 4.0, SLOPE_POINT[1])
        play_for(editor, scene, 4.0)
        under_before = body_state(editor, scene, under_box)
        platform_before = body_state(editor, scene, platform_box)
        slope_before = body_state(editor, scene, slope_box)
        stroke(editor, scene, COLLISION_NAME, "raise", [[55.0, 55.0]], radius=3.0, strength=1.0, falloff=0.25, time_step=1.0)
        stroke(editor, scene, COLLISION_NAME, "lower", [[115.0, 115.0]], radius=3.0, strength=0.2, falloff=0.25, time_step=1.0)
        under_after = body_state(editor, scene, under_box)
        slope_after = body_state(editor, scene, slope_box)
        platform_after = body_state(editor, scene, platform_box)
        with playing(editor, scene, "revert"):
            settle(editor, SLOPE_RESLEEP_FRAMES / 60.0)
            under_played, slope_played, platform_played = [body_state(editor, scene, box) for box in (under_box, slope_box, platform_box)]
        check("collision: a sleeping box on a static platform 20 m above the terrain keeps its position through a raise right below it, and through the play after it",
              (platform_before.get("is_active") is False)
              and (platform_after.get("position") == platform_before.get("position")) and (abs(platform_before["position"][1] - (surface + 20.0 + 0.25 + BOX_HALF)) <= 0.05)
              and rests_again(platform_played, platform_before),
              f"before {platform_before.get('position')} {platform_before.get('is_active')}, after {platform_after.get('position')} {platform_after.get('is_active')}, "
              f"played {platform_played.get('position')} {platform_played.get('is_active')}")
        check("collision: a sleeping box on a static slab 12 m under the terrain keeps its position and sleeps through a raise 42 m away in its chunk, and stays there in the play after it",
              (under_before.get("is_active") is False) and (under_after.get("is_active") is False)
              and (under_after.get("position") == under_before.get("position")) and (abs(under_before["position"][1] - (surface - 12.0 + 0.25 + BOX_HALF)) <= 0.05)
              and rests_again(under_played, under_before),
              f"before {under_before.get('position')} {under_before.get('is_active')}, after {under_after.get('position')} {under_after.get('is_active')}, "
              f"played {under_played.get('position')} {under_played.get('is_active')}")
        # The collision build wakes over the chunk's bounds.
        slope_library = slope_before.get("physics_library")
        check(f"collision: a sleeping box on a slope ({slope_library}) keeps its exact position through an unrelated stroke in its chunk, "
              f"and in the play after it sleeps again within {SLOPE_RESLEEP_FRAMES} frames and stays within {SLOPE_TOLERANCE} m",
              (slope_before.get("is_active") is False)
              and (slope_after.get("position") == slope_before.get("position")) and (slope_before["position"][1] > surface + BOX_HALF + 0.2)
              and rests_again(slope_played, slope_before),
              f"before {slope_before.get('position')} {slope_before.get('is_active')}, after {slope_after.get('position')} {slope_after.get('is_active')}, "
              f"played {slope_played.get('position')} {slope_played.get('is_active')}")
        editor.call("delete_nodes", {"scene_name": scene, "ids": [slab_under_id, under_box, slope_box, platform_id, platform_box]})
        editor.wait_idle()

        # Lowering the ground under the resting flat box: the box comes to rest on the new surface.
        sink = 0.4
        lowered = stroke(editor, scene, COLLISION_NAME, "lower", [list(FLAT_POINT)], radius=10.0, strength=sink, falloff=0.25, time_step=1.0)
        play_for(editor, scene, 3.0)
        check_rest("after a stroke lowers the ground under the resting box, it rests on the lowered surface",
                   body_y(editor, scene, flat_box), surface - sink + BOX_HALF)
        # The undo of the play and of the stroke: the box is back on the old surface, which the bodies follow.
        editor.call("undo")
        editor.call("undo")
        editor.wait_idle()
        with playing(editor, scene, "revert"):
            settle(editor, 3.0)
            undone_y = body_y(editor, scene, flat_box)
        check_rest("after the undo of the play and of that stroke the box rests on the old surface", undone_y, surface + BOX_HALF)
        editor.call("redo")
        editor.call("redo")
        editor.wait_idle()
        check_rest("after the redo of both it is back on the lowered surface", body_y(editor, scene, flat_box), surface - sink + BOX_HALF)
        # Ground raised into the box by less than half its height: the solver pushes it up onto the surface.
        stroke(editor, scene, COLLISION_NAME, "raise", [list(FLAT_POINT)], radius=10.0, strength=sink, falloff=0.25, time_step=1.0)
        play_for(editor, scene, 3.0)
        check_rest("after a stroke raises the ground back into the box, the play pushes it up onto the surface", body_y(editor, scene, flat_box), surface + BOX_HALF)
        check("collision: the lowering stroke was one recorded entry", lowered.get("recorded") is True, str(lowered.get("recorded")))

        run_collision_redo(editor, scene, surface)

        # A rise larger than the box under a resting box: the box is lifted onto the raised surface, not buried.
        rise_box = drop_box(editor, scene, "rise box", RAISE_POINT[0], surface + 5.0, RAISE_POINT[1])
        top_box = drop_box(editor, scene, "top box", RAISE_POINT[0], surface + 7.0, RAISE_POINT[1])
        # Beside the rise, where collision level 4 lies 0.56 m above the sample grid (a cell corner is raised): more
        # than this box's height, so the box would end below that surface.
        level_box = drop_box(editor, scene, "level box", LEVEL_POINT[0], surface + 5.0, LEVEL_POINT[1], LEVEL_BOX_HALF)
        play_for(editor, scene, 3.0)
        check_rest("a box dropped where the rise will be rests on the flat ground", body_y(editor, scene, rise_box), surface + BOX_HALF)
        stroke(editor, scene, COLLISION_NAME, "raise", [list(RAISE_POINT)], radius=8.0, strength=3.0, falloff=0.25, time_step=1.0)
        play_for(editor, scene, 3.0)
        check_rest("after a 3 m rise under the resting box it rests on the raised surface", body_y(editor, scene, rise_box), surface + 3.0 + BOX_HALF)
        check_rest("the box stacked on it stays stacked, one box higher", body_y(editor, scene, top_box), surface + 3.0 + 3.0 * BOX_HALF)

        # Collision level 1 on the plateau, level 4 on the flat ground, then back.
        for level, tolerance in ((1, 0.1), (4, 0.05)):
            reply = editor.call("terrain_set_surface", {"scene_name": scene, "terrain_name": COLLISION_NAME, "collision_level": level})
            editor.wait_idle()
            with playing(editor, scene, "revert"):
                settle(editor, 2.0)
                flat_y, level_y, plateau_y = [body_y(editor, scene, box) for box in (flat_box, level_box, plateau_box)]
            check(f"collision: collision level {level} rebuilds every body and no chunk mesh",
                  (reply.get("rebuilt_bodies") == reply.get("chunk_count")) and (reply.get("rebuilt_chunks") == 0) and (reply.get("collision_level") == level),
                  f"bodies {reply.get('rebuilt_bodies')}, chunks {reply.get('rebuilt_chunks')} / {reply.get('chunk_count')}, level {reply.get('collision_level')}")
            check_rest(f"at collision level {level} the flat box still rests on the flat ground", flat_y, surface + BOX_HALF, 0.05)
            if level == 4:
                check_rest("at collision level 4, whose surface lies above the box, the box is lifted and rests on it",
                           level_y, surface + LEVEL_RISE + LEVEL_BOX_HALF, 0.15)
            if level == 1:
                check_rest("at collision level 1 the plateau box rests on the plateau within the level's error",
                           plateau_y, surface + rise + BOX_HALF, tolerance)
        editor.call("undo")
        editor.wait_idle()
        check("collision: undo of the collision level gives level 1 back", terrain_get_named(editor, scene, COLLISION_NAME).get("collision_level") == 1)
        # A level that a redo writes in the frame of the play's start: its bodies are built before the start lifts.
        terrain_id = terrain_get_named(editor, scene, COLLISION_NAME)["id"]
        editor.call("set_item_property", {"scene_name": scene, "item_id": terrain_id, "property": "collision_level", "value": 4})
        editor.wait_idle()
        editor.call("undo")
        editor.wait_idle()
        replies = editor.call("batch", {"calls": [{"tool": "redo"}, {"tool": "physics_play", "arguments": {"scene_name": scene}}]})
        level_start_y = body_y(editor, scene, level_box)
        editor.call("physics_stop", {"scene_name": scene, "result": "revert"})
        editor.wait_idle()
        check("collision: a play started in the frame of a redo of collision level 4 lifts the box onto the level 4 surface",
              (replies.get("error_count") == 0) and (abs(level_start_y - (surface + LEVEL_RISE + LEVEL_BOX_HALF)) <= 0.05), f"y {level_start_y}, errors {replies.get('error_count')}")
        editor.call("undo")
        editor.wait_idle()

        # A removed region takes its bodies; a box resting there falls, a box on the region beside keeps resting.
        removed_box = drop_box(editor, scene, "removed box", 100.0, surface + 5.0, 100.0)
        kept_box = drop_box(editor, scene, "kept box", 100.0, surface + 5.0, 30.0)
        play_for(editor, scene, 3.0)
        check_rest("a box dropped on region (1, 1) rests on it", body_y(editor, scene, removed_box), surface + BOX_HALF)
        region_call_named = editor.call("terrain_remove_region", {"scene_name": scene, "terrain_name": COLLISION_NAME, "region": [1, 1]})
        editor.wait_idle()
        play_for(editor, scene, 2.0)
        removed_y = body_y(editor, scene, removed_box)
        bodies, chunks, dirty, _ = collision_counts(editor, scene)
        check("collision: after region (1, 1) is removed the box on it falls, the box on region (1, 0) rests, one body per chunk",
              (removed_y is not None) and (removed_y < surface - 10.0) and (abs(body_y(editor, scene, kept_box) - (surface + BOX_HALF)) <= 0.05)
              and (bodies == chunks == 3) and (region_call_named.get("chunk_count") == 3), f"fallen y {removed_y}, bodies {bodies}, chunks {chunks}")
        editor.call("delete_nodes", {"scene_name": scene, "ids": [flat_box, beside_box, plateau_box, removed_box, kept_box, rise_box, top_box, level_box]})
        editor.wait_idle()

        # A moved terrain carries its collision.
        lift = 10.0
        editor.call("set_node_transform", {"scene_name": scene, "node_name": COLLISION_NAME, "translation": [0.0, COLLISION_ORIGIN[1] + lift, 0.0]})
        editor.wait_idle()
        moved_box = drop_box(editor, scene, "moved box", 20.0, surface + lift + 5.0, 50.0)
        play_for(editor, scene, 3.0)
        check_rest("after the terrain moved up by 10 m, a box dropped on it rests on the moved surface", body_y(editor, scene, moved_box), surface + lift + BOX_HALF)
        lift = 5.0
        editor.call("set_node_transform", {"scene_name": scene, "node_name": COLLISION_NAME, "translation": [0.0, COLLISION_ORIGIN[1] + lift, 0.0]})
        editor.wait_idle()
        play_for(editor, scene, 3.0)
        check_rest("after the terrain moved down by 5 m, the sleeping box on it follows down onto it", body_y(editor, scene, moved_box), surface + lift + BOX_HALF)

        # A static slab removed from under a resting box: the box falls.
        slab = editor.call("create_shape", {"scene_name": scene, "shape": "box", "size": [4.0, 0.5, 4.0], "position": [-200.0, 50.0, 0.0],
                                            "motion_mode": "static", "name": "slab"})
        editor.wait_idle()
        slab_id = slab.get("node_id", slab.get("id"))
        slab_box = drop_box(editor, scene, "slab box", -200.0, 52.0, 0.0)
        play_for(editor, scene, 3.0)
        check_rest("a box dropped on a static slab rests on it", body_y(editor, scene, slab_box), 50.25 + BOX_HALF)
        editor.call("delete_nodes", {"scene_name": scene, "ids": [slab_id]})
        editor.wait_idle()
        play_for(editor, scene, 2.0)
        slab_y = body_y(editor, scene, slab_box)
        check("collision: the sleeping box falls when the static slab under it is deleted", (slab_y is not None) and (slab_y < 40.0), f"y {slab_y}")
        editor.call("delete_nodes", {"scene_name": scene, "ids": [slab_box]})
        editor.wait_idle()

        # Deleting the terrain takes its collision; undo brings it back.
        terrain_id = terrain_get_named(editor, scene, COLLISION_NAME).get("id")
        editor.call("delete_nodes", {"scene_name": scene, "ids": [terrain_id]})
        editor.wait_idle()
        with playing(editor, scene, "revert"):
            settle(editor, 2.0)
            fallen_y = body_y(editor, scene, moved_box)
        check("collision: deleting the terrain drops the box resting on it", (fallen_y is not None) and (fallen_y < surface + lift - 5.0), f"y {fallen_y}")
        editor.call("undo")
        editor.wait_idle()
        editor.call("delete_nodes", {"scene_name": scene, "ids": [moved_box]})
        editor.wait_idle()
        saved_box = drop_box(editor, scene, "saved box", 20.0, surface + lift + 5.0, 50.0)
        play_for(editor, scene, 3.0)
        bodies, chunks, dirty, _ = collision_counts(editor, scene)
        check_rest("after the undo of the delete a box dropped on the terrain rests on it", body_y(editor, scene, saved_box), surface + lift + BOX_HALF)
        check("collision: after the undo of the delete every chunk has its body", (bodies == chunks == 3) and (dirty == 0), f"{bodies}, {chunks}, {dirty}")

        # Save and open: the collision level is stored and the bodies are built at the open.
        path = os.path.join(OUTPUT_DIR, "collision.gltf")
        editor.save(scene, path)
        with open(path, "r", encoding="utf-8") as handle:
            gltf = json.load(handle)
        node_names = [node.get("name", "") for node in gltf.get("nodes", [])]
        physics_nodes = [node.get("name", "") for node in gltf.get("nodes", [])
                         if "Node_physics.motion_mode" in node.get("extensions", {}).get("ERHE_node", {}).get("properties", {})]
        check("collision: the glTF file holds no chunk node and the saved box is its one physics node",
              (not any(name.startswith("chunk ") for name in node_names)) and (physics_nodes == ["saved box"]), f"physics nodes {physics_nodes}")
        editor.close(scene)
        scene = editor.load(path)
        bodies, chunks, dirty, state = collision_counts(editor, scene)
        check("collision: the opened terrain has its collision level 1 and one body per chunk",
              (state.get("collision_level") == 1) and (bodies == chunks == 3) and (dirty == 0), f"level {state.get('collision_level')}, {bodies}, {chunks}, {dirty}")
        reopened_box = drop_box(editor, scene, "reopened box", 20.0, surface + lift + 5.0, 20.0)
        play_for(editor, scene, 3.0)
        check_rest("on the opened terrain a dropped box rests on the surface", body_y(editor, scene, reopened_box), surface + lift + BOX_HALF)
    finally:
        editor.call("advance_time", {"mode": "wall_clock"})
        editor.wait_idle()
    check_close_released_named(editor, scene, "collision")


def resleep(editor, scene, node_id):
    """Plays until the body sleeps again or SLOPE_RESLEEP_FRAMES pass, and reverts; returns its state and the frames run."""
    frames = 0
    with playing(editor, scene, "revert"):
        state = body_state(editor, scene, node_id)
        while (state.get("is_active") is not False) and (frames < SLOPE_RESLEEP_FRAMES):
            settle(editor, SLOPE_POLL_FRAMES / 60.0)
            frames += SLOPE_POLL_FRAMES
            state = body_state(editor, scene, node_id)
    return state, frames


def run_collision_redo(editor, scene, surface):
    """The lift of a play's start through raise, undo and redo (doc/editor/terrain.md "Collision"): the bodies keep their
    places while the scene is stopped, and a redo that gives back both the raise and the lift leaves nothing to lift."""
    rise = REDO_RISE
    single = drop_box(editor, scene, "redo box", REDO_POINT[0], surface + 5.0, REDO_POINT[1])
    bottom = drop_box(editor, scene, "stack bottom", REDO_STACK_POINT[0], surface + 5.0, REDO_STACK_POINT[1])
    top = drop_box(editor, scene, "stack top", REDO_STACK_POINT[0], surface + 7.0, REDO_STACK_POINT[1])
    play_for(editor, scene, 3.0)
    nodes = {"single": single, "bottom": bottom, "top": top}
    ground_ys = {name: body_y(editor, scene, node_id) for name, node_id in nodes.items()}
    stroke(editor, scene, COLLISION_NAME, "raise", [list(REDO_CENTRE)], radius=9.0, strength=rise, falloff=0.25, time_step=1.0)
    raised = surface + rise

    def rests(label):
        ys = {name: body_y(editor, scene, node_id) for name, node_id in nodes.items()}
        expected = {"single": raised + BOX_HALF, "bottom": raised + BOX_HALF, "top": raised + 3.0 * BOX_HALF}
        off = {name: abs(ys[name] - expected[name]) for name in ys}
        check(f"collision: {label}: the box and the stack of two rest on the raised surface within the resting contact depth",
              all(value <= RESTING_CONTACT_DEPTH for value in off.values()), f"y {ys}, expected {expected}")

    stroke_ys = {name: body_y(editor, scene, node_id) for name, node_id in nodes.items()}
    check("collision: a 2 m raise under a box and a stack of two moves none of them while the scene is stopped", stroke_ys == ground_ys, f"{ground_ys} -> {stroke_ys}")
    with playing(editor, scene):
        rests("at the start of the play after a 2 m raise, no simulation yet")
        settle(editor, 3.0)
        rests("after 3 s of that play (the stack stays a stack)")
    for tool in ("undo", "undo", "redo", "redo"):
        editor.call(tool)
        editor.wait_idle()
    rests("after the undo and the redo of the raise and of the play, stopped")
    with playing(editor, scene):
        rests("at the start of the next play, not lifted a second time")
        settle(editor, 3.0)
        rests("after 3 s of that play (the stack stays a stack)")

    before = body_state(editor, scene, single)
    stroke(editor, scene, COLLISION_NAME, "raise", [list(REDO_UNRELATED_POINT)], radius=3.0, strength=0.5, falloff=0.25, time_step=1.0)
    after = body_state(editor, scene, single)
    settled, frames = resleep(editor, scene, single)
    library = before.get("physics_library")
    # The collision build wakes over the chunk's bounds.
    check(f"collision: the lifted box ({library}) is not lifted again by an unrelated stroke in its chunk: it keeps its exact position, "
          f"and in the play after it sleeps again within {SLOPE_RESLEEP_FRAMES} frames and stays within {SLOPE_TOLERANCE} m",
          (before.get("is_active") is False) and (after.get("position") == before.get("position"))
          and rests_again(settled, before),
          f"before {before.get('position')} {before.get('is_active')}, after {after.get('position')} {after.get('is_active')}, "
          f"played {frames} frames {settled.get('position')} {settled.get('is_active')}")
    editor.call("delete_nodes", {"scene_name": scene, "ids": [single, bottom, top]})
    editor.wait_idle()


# The box generator's own normal fallback (the dropped boxes).
BOX_NORMAL_WARNING = "Used fallback smooth normal"


def log_warnings(log_start):
    """The warning and error lines since log_start."""
    return [line for line in pav.read_log()[log_start:].splitlines() if ("] [W] [" in line) or ("] [E] [" in line)]


def group_warnings(log_start):
    """log_warnings() without the box generator's."""
    return [line for line in log_warnings(log_start) if BOX_NORMAL_WARNING not in line]


def check_close_released_named(editor, scene, group):
    log_start = len(pav.read_log())
    editor.close(scene)
    pattern = re.compile(r"scene-close (check: all \d+ tracked items of closed scene '" + re.escape(scene) + r"' released.*|leak: .*)")
    found = None
    for _ in range(240):
        match = pattern.search(pav.read_log()[log_start:])
        if match:
            found = match.group(0)
            break
        editor.wait_frames(5)
    check(f"{group}: closing the scene releases all its items", (found is not None) and found.startswith("scene-close check: all"), str(found))


# --- regions ------------------------------------------------------------------------------------

def region_call(editor, tool, scene, region, **extra):
    arguments = {"scene_name": scene, "terrain_name": TERRAIN_NAME, "region": region}
    arguments.update(extra)
    reply = editor.call(tool, arguments)
    editor.wait_idle()
    return reply


def undo_depth(editor):
    return len(editor.call("get_undo_redo_stack").get("undo", []))


def ray_on_terrain(editor, scene, local_x, local_z):
    """(True, height) when a ray straight down at the local position hits a chunk of a terrain, else (False, None)."""
    x, z = TERRAIN_ORIGIN[0] + local_x, TERRAIN_ORIGIN[2] + local_z
    hit = editor.call("raycast", {"scene_name": scene, "origin": [x, 1000.0, z], "direction": [0.0, -1.0, 0.0], "max_distance": 5000.0})
    if hit.get("hit") and str(hit.get("mesh_name", "")).startswith("chunk "):
        return True, hit["position"][1]
    return False, None


def check_quads(editor, scene, label, points, present):
    """Each point's quad is drawn (present) or not: the ray and terrain_get_height agree with that."""
    details = []
    ok = True
    for local_x, local_z in points:
        on_chunk, ray_height = ray_on_terrain(editor, scene, local_x, local_z)
        height = height_at(editor, scene, TERRAIN_ORIGIN[0] + local_x, TERRAIN_ORIGIN[2] + local_z)
        if present:
            good = on_chunk and (height.get("outside") is False) and (abs(ray_height - height["height"]) <= 1.0e-3)
        else:
            good = (not on_chunk) and (height.get("outside") is True)
        ok = ok and good
        details.append(f"({local_x}, {local_z}): ray {'hit ' + format(ray_height, '.3f') if on_chunk else 'miss'}, outside {height.get('outside')}")
    check(f"regions: {label}", ok, "; ".join(details))


def check_kept_range(editor, scene, label):
    state = terrain_get(editor, scene)
    kept = state.get("kept_height_range")
    check(f"regions: {label}: the kept height range equals a full pass over the heights",
          (kept is not None) and (kept == [state.get("height_min"), state.get("height_max")]), f"kept {kept}, full {state.get('height_min')} .. {state.get('height_max')}")


# Local positions in the quad strip between region (1, 0) and region (2, 0), and of the corner quad of regions (1, 1) .. (2, 2).
SEAM_POINTS   = ((511.5, 100.25), (511.25, 3.5), (511.75, 250.5))
CORNER_POINTS = ((511.5, 511.5),)


def run_regions(editor, scene):
    noise_fill = TERRAIN_ARGS["fill"]
    before = terrain_get(editor, scene)
    hash0 = before.get("hash")
    check("regions: the terrain starts with 4 regions, 512 x 512 samples and 64 chunks",
          (before.get("region_count") == 4) and (before.get("sample_count") == 512 * 512) and (before.get("chunk_count") == 64), str(before.get("regions")))
    check_kept_range(editor, scene, "at the start")
    check_quads(editor, scene, "before the add the quads beyond the border are not drawn", SEAM_POINTS, False)

    added = region_call(editor, "terrain_add_region", scene, [2, 0], fill=noise_fill)
    hash1 = added.get("hash")
    check("regions: terrain_add_region beside the terrain raises the sample and chunk counts",
          (added.get("region_count") == 5) and (added.get("sample_count") == 512 * 512 + 256 * 256) and (added.get("chunk_count") == 80)
          and ([2, 0] in added.get("regions", [])) and (hash1 not in (None, hash0)),
          f"{added.get('region_count')} regions, {added.get('sample_count')} samples, {added.get('chunk_count')} chunks")
    check_quads(editor, scene, "after the add the quads across the border are drawn (the neighbour chunk was rebuilt)", SEAM_POINTS, True)
    check_kept_range(editor, scene, "after the add")

    # The heights at and across the border, for the comparison with a reference terrain below.
    probe_points = ((511.0, 0.0), (512.0, 17.0), (512.0, 255.0), (600.25, 100.75), (767.0, 255.0), (511.5, 128.5))
    added_heights = [height_at(editor, scene, TERRAIN_ORIGIN[0] + x, TERRAIN_ORIGIN[2] + z).get("height") for x, z in probe_points]

    # The control: a flat region far below the noise is a different surface, and the kept range follows it.
    flat = region_call(editor, "terrain_add_region", scene, [0, 2], fill={"kind": "flat", "height": -100.0})
    check("regions: a flat region at -100 m makes another hash and lowers the kept height range to -100",
          (flat.get("hash") not in (hash0, hash1)) and ((flat.get("kept_height_range") or [0.0])[0] == -100.0), str(flat.get("kept_height_range")))
    check_kept_range(editor, scene, "with the flat region")
    editor.call("undo")
    editor.wait_idle()
    check("regions: undo of the flat region gives the hash after the first add", terrain_get(editor, scene).get("hash") == hash1)
    check_kept_range(editor, scene, "after the undo of the flat region")

    # The corner quad of regions (1, 1), (2, 1), (1, 2), (2, 2) exists only while all four do.
    region_call(editor, "terrain_add_region", scene, [2, 1], fill=noise_fill)
    region_call(editor, "terrain_add_region", scene, [1, 2], fill=noise_fill)
    check_quads(editor, scene, "without the diagonal region the corner quad is not drawn", CORNER_POINTS, False)
    region_call(editor, "terrain_add_region", scene, [2, 2], fill=noise_fill)
    check_quads(editor, scene, "the diagonal region draws the corner quad", CORNER_POINTS, True)
    region_call(editor, "terrain_remove_region", scene, [2, 2])
    check_quads(editor, scene, "removing the diagonal region removes the corner quad", CORNER_POINTS, False)
    for _ in range(4):
        editor.call("undo")
        editor.wait_idle()
    check("regions: undo of the corner sequence gives the hash after the first add", terrain_get(editor, scene).get("hash") == hash1)

    removed = region_call(editor, "terrain_remove_region", scene, [2, 0])
    check("regions: terrain_remove_region restores the earlier hash and counts",
          (removed.get("hash") == hash0) and (removed.get("sample_count") == 512 * 512) and (removed.get("chunk_count") == 64)
          and ([c["chunk"] for c in removed.get("chunks", [])] == [c["chunk"] for c in before.get("chunks", [])]),
          f"{removed.get('hash')}, {removed.get('chunk_count')} chunks")
    check_quads(editor, scene, "after the remove the quads across the border are gone from the chunk meshes", SEAM_POINTS, False)
    check_kept_range(editor, scene, "after the remove")
    expected = (("undo of the remove", "undo", hash1, 80, True), ("undo of the add", "undo", hash0, 64, False),
                ("redo of the add", "redo", hash1, 80, True), ("redo of the remove", "redo", hash0, 64, False))
    for label, tool, expected_hash, expected_chunks, present in expected:
        editor.call(tool)
        editor.wait_idle()
        state = terrain_get(editor, scene)
        check(f"regions: {label} restores the hash and {expected_chunks} chunks",
              (state.get("hash") == expected_hash) and (state.get("chunk_count") == expected_chunks), f"{state.get('hash')}, {state.get('chunk_count')} chunks")
        check_quads(editor, scene, f"{label}: the border quads are {'drawn' if present else 'not drawn'}", SEAM_POINTS[:1], present)

    # Continuity, sharply: a reference terrain made at once with the same fill over the same region set has the same heights.
    reference_offset = 5000.0
    reference = editor.call("terrain_create", {
        "scene_name": scene, "name": "Reference Terrain", "position": [TERRAIN_ORIGIN[0] + reference_offset, 0.0, TERRAIN_ORIGIN[2]],
        "region_size": 256, "region_min": [0, 0], "region_count": [3, 2], "fill": noise_fill})
    editor.wait_idle()
    reference = editor.call("terrain_remove_region", {"scene_name": scene, "terrain_name": "Reference Terrain", "region": [2, 1]})
    editor.wait_idle()
    mismatches = []
    for (local_x, local_z), ours in zip(probe_points, added_heights):
        theirs = editor.call("terrain_get_height", {"scene_name": scene, "terrain_name": "Reference Terrain",
                                                    "x": TERRAIN_ORIGIN[0] + reference_offset + local_x, "z": TERRAIN_ORIGIN[2] + local_z}).get("height")
        if (ours is None) or (ours != theirs):
            mismatches.append(f"({local_x}, {local_z}): {ours} / {theirs}")
    check("regions: the added region equals the same region of a terrain made at once with the same fill (hash and heights at and across the border)",
          (reference.get("hash") == hash1) and (reference.get("regions") == added.get("regions")) and not mismatches,
          f"hash {reference.get('hash')} / {hash1}; {'; '.join(mismatches)}")
    editor.call("delete_nodes", {"scene_name": scene, "ids": [reference["id"]]})
    editor.wait_idle()

    for label, tool, arguments in (
        ("an allocated region",              "terrain_add_region",    {"region": [0, 0]}),
        ("an out-of-range coordinate",       "terrain_add_region",    {"region": [1 << 21, 0]}),
        ("an octave count of 0",             "terrain_add_region",    {"region": [3, 0], "fill": {"kind": "noise", "octave_count": 0}}),
        ("a fill kind that is not a string", "terrain_add_region",    {"region": [3, 0], "fill": {"kind": 3}}),
        ("an unknown argument",              "terrain_add_region",    {"region": [3, 0], "bogus": 1}),
        ("a terrain_name that is not a string", "terrain_add_region", {"region": [3, 0], "terrain_name": 5}),
        ("a negative terrain_id",            "terrain_remove_region", {"region": [0, 0], "terrain_id": -1, "terrain_name": None}),
        ("a scene_name that is not a string", "terrain_remove_region", {"region": [0, 0], "scene_name": 7}),
        ("an unallocated region",            "terrain_remove_region", {"region": [5, 5]})
    ):
        merged = dict({"scene_name": scene, "terrain_name": TERRAIN_NAME}, **arguments)
        merged = {key: value for key, value in merged.items() if value is not None}
        refusal = editor.refusal(tool, merged)
        check(f"regions: {tool} refuses {label} with a reply of its own", (refusal is not None) and ("threw" not in refusal), str(refusal)[:200])
    for label, arguments in (("a name that is not a string", {"name": 5}), ("a fill kind that is not a string", {"name": "bad", "fill": {"kind": []}})):
        refusal = editor.refusal("terrain_create", dict({"scene_name": scene}, **arguments))
        check(f"regions: terrain_create refuses {label} with a reply of its own", (refusal is not None) and ("threw" not in refusal), str(refusal)[:200])
    single = editor.call("terrain_create", {"scene_name": scene, "name": "Single Region", "region_size": 64, "position": [0.0, -500.0, 0.0]})
    editor.wait_idle()
    last = editor.refusal("terrain_remove_region", {"scene_name": scene, "terrain_name": "Single Region", "region": [0, 0]})
    check("regions: terrain_remove_region refuses the last region of a terrain", (last is not None) and ("last region" in last), str(last))
    editor.call("delete_nodes", {"scene_name": scene, "ids": [single["id"]]})
    editor.wait_idle()
    check("regions: the terrain is unchanged after the refusals", terrain_get(editor, scene).get("hash") == hash0)

    run_regions_ui(editor, scene, hash0)


def region_cells(editor, window):
    """The region grid cells the window submitted in the recorded frame, by coordinate."""
    items = editor.call("get_imgui_items", {"window": window, "limit": 5000, "visible_only": False, "label_contains": "region "}).get("items", [])
    cells = {}
    for item in items:
        match = re.search(r"region (-?\d+) (-?\d+)$", item.get("display_label", ""))
        if match:
            cells[(int(match.group(1)), int(match.group(2)))] = item
    return cells


def click_cell(editor, window, region):
    cell = region_cells(editor, window).get(region)
    if cell is None:
        return False
    editor.call("imgui_click", {"window": window, "label": cell["display_label"]})
    editor.wait_idle()
    return True


def item_by_label(editor, window, label):
    items = editor.call("get_imgui_items", {"window": window, "limit": 3000, "visible_only": False, "label_contains": label}).get("items", [])
    # "* " marks a property row whose value differs from the default.
    names = [(item, item.get("display_label", "").removeprefix("* ")) for item in items]
    return next((item for item, name in names if (item.get("label") == label) or (name == label) or name.startswith(label + ".")), None)


def open_terrain_groups(editor, window):
    """Opens the groups of the selected terrain: its settings' property rows and the hand-written rows."""
    for group in ("Terrain Surface", "Terrain"):
        headers = [i for i in editor.call("get_imgui_items", {"window": window, "limit": 3000, "visible_only": False, "label_contains": group}).get("items", [])
                   if (i.get("display_label") == group) and i.get("status", {}).get("openable")]
        if headers and not headers[-1].get("status", {}).get("opened"):
            editor.call("imgui_scroll_to_item", {"window": window, "id": headers[-1]["id"]})
            editor.call("imgui_click", {"window": window, "id": headers[-1]["id"]})
            editor.wait_idle()


def pick_in_combo(editor, window, label, entry):
    """Opens the combo of the labelled row and clicks the entry; False when either is not listed."""
    item = item_by_label(editor, window, label)
    if item is None:
        return False
    editor.call("imgui_scroll_to_item", {"window": window, "id": item["id"], "align": "center"})
    editor.wait_frames(2)
    editor.call("imgui_click", {"window": window, "id": item["id"]})
    editor.wait_frames(2)
    popups = [w.get("name") for w in editor.call("get_imgui_windows").get("windows", []) if w.get("name", "").startswith("##Combo") and not w.get("hidden", True)]
    picked = item_by_label(editor, popups[0], entry) if popups else None
    if picked is None:
        return False
    # The popup may list more entries than it shows.
    editor.call("imgui_scroll_to_item", {"window": popups[0], "id": picked["id"]})
    editor.wait_frames(2)
    editor.call("imgui_click", {"window": popups[0], "id": picked["id"]})
    editor.wait_idle()
    return True


def run_regions_ui(editor, scene, hash0):
    terrain_id = terrain_get(editor, scene)["id"]
    editor.call("select_items", {"scene_name": scene, "ids": [terrain_id]})
    editor.wait_idle()

    # The Create window's Terrain entry: its form with the defaults makes a 1 x 1 region terrain under the scene root.
    editor.call("set_window_visibility", {"title": "Create", "visible": True, "focus": True})
    editor.wait_idle()
    editor.call("imgui_click", {"window": "Create", "label": "Terrain"})
    editor.wait_idle()
    editor.call("imgui_click", {"window": "Create", "label": "Create Terrain"})
    editor.wait_idle()
    made = editor.call("terrain_get", {"scene_name": scene, "terrain_name": "Terrain"}) if editor.refusal(
        "terrain_get", {"scene_name": scene, "terrain_name": "Terrain"}) is None else {}
    check("regions: the Create window's Terrain form makes a terrain with the defaults (1 region of 256, 16 chunks, flat)",
          (made.get("region_count") == 1) and (made.get("region_size") == 256) and (made.get("sample_spacing") == 1.0)
          and (made.get("chunk_count") == 16) and (made.get("height_min") == 0.0) and (made.get("height_max") == 0.0), str(made)[:300])
    if made:
        editor.call("undo")
        editor.wait_idle()
    editor.call("set_window_visibility", {"title": "Create", "visible": False})
    editor.wait_idle()

    properties = "Properties"
    editor.call("set_window_visibility", {"title": properties, "visible": True, "focus": True})
    editor.call("select_items", {"scene_name": scene, "ids": [terrain_id]})
    editor.wait_idle()
    open_terrain_groups(editor, properties)
    cells = region_cells(editor, properties)
    if (0, 0) in cells:
        editor.call("imgui_scroll_to_item", {"window": properties, "label": cells[(0, 0)]["display_label"], "align": "center"})
        editor.wait_idle()
    image_path = os.path.join(OUTPUT_DIR, "terrain_properties.png")
    editor.call("capture_screenshot", {"path": image_path})
    print(f"image: {image_path}", flush=True)
    # The read-only rows draw text, which the item recorder does not list; the screenshot shows them.
    rows = [label for label in ("Snow Height", "Checker Cells", "New Region Fill") if item_by_label(editor, properties, label) is not None]
    cells = region_cells(editor, properties)
    colored = False
    if ((1, 1) in cells) and os.path.isfile(image_path):
        width, _, pixels = pav.decode_png(image_path)
        x, y = int(cells[(1, 1)]["center_x"]), int(cells[(1, 1)]["center_y"])
        offset = (y * width + x) * 4
        r, g, b = pixels[offset], pixels[offset + 1], pixels[offset + 2]
        colored = (g > r + 20) and (g > b + 20) and (g > 60)
    ring = {(i, j) for i in range(-1, 3) for j in range(-1, 3)}
    check("regions: the Properties window shows the Terrain group's rows and the region grid (4 regions and their ring), the allocated cells in their color",
          (len(rows) == 3) and (set(cells) == ring) and colored, f"rows {rows}, cells {sorted(cells)}, colored {colored}")

    # A far region: the grid draws the visible cells of its compressed layout only, and both groups stay reachable.
    region_call(editor, "terrain_add_region", scene, [3000, 300], fill={"kind": "flat", "height": 0.0})
    editor.wait_frames(2)
    far_cells = region_cells(editor, properties)
    check("regions: with a region 3000 regions away the grid submits a few dozen cells, the far region and the near ones among them",
          (len(far_cells) <= 64) and ((3000, 300) in far_cells) and ((1, 1) in far_cells), f"{len(far_cells)} cells")
    editor.call("undo")
    editor.wait_idle()

    depth = undo_depth(editor)
    click_cell(editor, properties, (2, 0))
    state = terrain_get(editor, scene)
    check("regions: a click on the + cell of region (2, 0) adds it with the section's fill (flat 0) as one undo entry",
          ([2, 0] in state.get("regions", [])) and (state.get("chunk_count") == 80) and (undo_depth(editor) == depth + 1), str(state.get("regions")))
    click_cell(editor, properties, (2, 0))
    check("regions: one click on an allocated cell only arms its removal", [2, 0] in terrain_get(editor, scene).get("regions", []))
    click_cell(editor, properties, (2, 0))
    state = terrain_get(editor, scene)
    check("regions: a second click on the cell removes the region and restores the hash",
          ([2, 0] not in state.get("regions", [])) and (state.get("hash") == hash0) and (undo_depth(editor) == depth + 2), str(state.get("regions")))

    # An armed removal is dropped by a selection change and by a change of the region set.
    click_cell(editor, properties, (1, 1))
    editor.call("select_items", {"scene_name": scene, "ids": []})
    editor.wait_idle()
    editor.call("select_items", {"scene_name": scene, "ids": [terrain_id]})
    editor.wait_idle()
    click_cell(editor, properties, (1, 1))
    check("regions: a selection change disarms: after it one click on the armed cell removes nothing",
          [1, 1] in terrain_get(editor, scene).get("regions", []))
    region_call(editor, "terrain_add_region", scene, [3, 0], fill={"kind": "flat", "height": 0.0})
    click_cell(editor, properties, (1, 1))
    check("regions: a region set change disarms: after an MCP add one click on the armed cell removes nothing",
          [1, 1] in terrain_get(editor, scene).get("regions", []))
    editor.call("undo")
    editor.wait_idle()
    check("regions: undo of the MCP add restores the hash", terrain_get(editor, scene).get("hash") == hash0)
    editor.call("select_items", {"scene_name": scene, "ids": [terrain_id]})
    editor.wait_idle()

    depth = undo_depth(editor)
    snow = item_by_label(editor, properties, "Snow Height")
    if snow is not None:
        editor.call("imgui_scroll_to_item", {"window": properties, "id": snow["id"]})
        rect = editor.call("get_imgui_item_rect", {"window": properties, "id": snow["id"]})
        x, y = rect["center_x"], rect["center_y"]
        editor.call("mouse_drag", {"from": [x, y], "to": [x - 40.0, y], "frames": 10})
        editor.wait_idle()
    after = terrain_get(editor, scene)
    check("regions: a drag of Snow Height records one entry and lowers the snow height, the heights unchanged",
          (after.get("snow_height", 120.0) < 120.0) and (after.get("hash") == hash0) and (undo_depth(editor) == depth + 1), f"snow {after.get('snow_height')}")
    editor.call("undo")
    editor.wait_idle()
    check("regions: undo of the snow height edit gives 120 m back", terrain_get(editor, scene).get("snow_height") == 120.0)

    # The Checker Cells combo lists the powers of two; a pick is one entry, the heights unchanged.
    depth = undo_depth(editor)
    picked = pick_in_combo(editor, properties, "Checker Cells", "32")
    after = terrain_get(editor, scene)
    cells = after.get("checker_cells", 16)
    check("regions: a pick of 32 in Checker Cells records one entry, the snow height and the heights unchanged",
          picked and (cells == 32) and (after.get("snow_height") == 120.0)
          and (after.get("hash") == hash0) and (undo_depth(editor) == depth + 1), f"cells {cells}, depth {undo_depth(editor) - depth}")
    editor.call("undo")
    editor.wait_idle()
    check("regions: undo of the checker cells edit gives 16 back", terrain_get(editor, scene).get("checker_cells") == 16)


# --- sculpt -------------------------------------------------------------------------------------

# A flat terrain of 2 x 2 regions of 64 samples at 1 m: chunk and region borders at local x = 64 and z = 64.
SCULPT_NAME   = "Sculpt Terrain"
SCULPT_ORIGIN = [1000.0, 0.0, 0.0]
SCULPT_ARGS   = {"name": SCULPT_NAME, "position": SCULPT_ORIGIN, "sample_spacing": 1.0, "region_size": 64, "region_min": [0, 0],
                 "region_count": [2, 2], "fill": {"kind": "flat", "height": 0.0}}


def ensure_sculpt_terrain(editor, scene):
    if editor.refusal("terrain_get", {"scene_name": scene, "terrain_name": SCULPT_NAME}) is not None:
        editor.call("terrain_create", dict(SCULPT_ARGS, scene_name=scene))
        editor.wait_idle()
    return editor.call("terrain_get", {"scene_name": scene, "terrain_name": SCULPT_NAME})


def sculpt_world(local_x, local_z):
    return [SCULPT_ORIGIN[0] + local_x, SCULPT_ORIGIN[2] + local_z]


def named_height(editor, scene, name, x, z):
    reply = editor.call("terrain_get_height", {"scene_name": scene, "terrain_name": name, "x": x, "z": z})
    return None if reply.get("outside") else reply["height"]


def height_at_named_normal(editor, scene, name, x, z):
    reply = editor.call("terrain_get_height", {"scene_name": scene, "terrain_name": name, "x": x, "z": z})
    return None if reply.get("outside") else reply.get("normal")


def sculpt_height(editor, scene, local_x, local_z):
    x, z = sculpt_world(local_x, local_z)
    return named_height(editor, scene, SCULPT_NAME, x, z)


def stroke(editor, scene, name, operation, points, **extra):
    arguments = {"scene_name": scene, "terrain_name": name, "operation": operation, "points": points}
    arguments.update(extra)
    reply = editor.call("terrain_stroke", arguments)
    editor.wait_idle()
    return reply


def ray_down(editor, scene, x, z):
    hit = editor.call("raycast", {"scene_name": scene, "origin": [x, 1000.0, z], "direction": [0.0, -1.0, 0.0], "max_distance": 5000.0})
    if hit.get("hit") and str(hit.get("mesh_name", "")).startswith("chunk "):
        return hit
    return None


def undo_entries(editor):
    return editor.call("get_undo_redo_stack").get("undo", [])


def run_sculpt(editor, scene):
    created = ensure_sculpt_terrain(editor, scene)
    check("sculpt: the flat sculpt terrain has 128 x 128 samples at height 0 and 4 chunks",
          (created.get("sample_count") == 128 * 128) and (created.get("height_min") == 0.0) and (created.get("height_max") == 0.0)
          and (created.get("chunk_count") == 4), f"{created.get('sample_count')} samples, {created.get('chunk_count')} chunks")
    one_dab = {"radius": 5.0, "strength": 2.0, "falloff": 1.0, "time_step": 0.5}  # centre weight 1: 2 m/s * 0.5 s = 1 m

    depth = len(undo_entries(editor))
    raised = stroke(editor, scene, SCULPT_NAME, "raise", [sculpt_world(32.0, 32.0)], **one_dab)
    centre, near_centre, outside = sculpt_height(editor, scene, 32.0, 32.0), sculpt_height(editor, scene, 34.0, 32.0), sculpt_height(editor, scene, 40.0, 32.0)
    check("sculpt: a raise stroke of one dab raises the centre by strength times the time step (1 m), a sample 2 m out less, "
          "and leaves a sample outside the radius at 0",
          raised.get("recorded") and (raised.get("dab_count") == 1) and (abs(centre - 1.0) <= 1.0e-5) and (0.0 < near_centre < 1.0) and (outside == 0.0)
          and (len(undo_entries(editor)) == depth + 1),
          f"centre {centre}, 2 m out {near_centre}, outside {outside}, recorded {raised.get('recorded')}")
    lowered = stroke(editor, scene, SCULPT_NAME, "lower", [sculpt_world(96.0, 32.0)], **one_dab)
    centre_low, near_low, outside_low = sculpt_height(editor, scene, 96.0, 32.0), sculpt_height(editor, scene, 98.0, 32.0), sculpt_height(editor, scene, 104.0, 32.0)
    check("sculpt: a lower stroke of one dab mirrors it (-1 m at the centre, the same share 2 m out, 0 outside)",
          lowered.get("recorded") and (abs(centre_low + 1.0) <= 1.0e-5) and (abs(near_low + near_centre) <= 1.0e-5) and (outside_low == 0.0),
          f"centre {centre_low}, 2 m out {near_low}, outside {outside_low}")

    x, z = sculpt_world(32.0, 32.0)
    hit = ray_down(editor, scene, x, z)
    check("sculpt: raycast after the stroke meets the raised surface (1 m) on a chunk of the terrain",
          (hit is not None) and (abs(hit["position"][1] - 1.0) <= 1.0e-3), str(hit)[:200])

    smoothed = stroke(editor, scene, SCULPT_NAME, "smooth", [sculpt_world(32.0, 32.0)], radius=5.0, strength=30.0, falloff=0.5, time_step=1.0 / 60.0)
    peak = sculpt_height(editor, scene, 32.0, 32.0)
    check("sculpt: smooth lowers the peak of the raised bump", smoothed.get("recorded") and (peak < centre - 1.0e-3) and (peak > 0.0), f"peak {centre} -> {peak}")

    # Flatten on the noise terrain: every sample within the hard-edged radius goes to the height under the first point.
    first = [TERRAIN_ORIGIN[0] + 100.0, TERRAIN_ORIGIN[2] + 100.0]
    reference = height_at(editor, scene, first[0], first[1])["height"]
    probes = [(dx, dz) for dx in range(-2, 3) for dz in range(-2, 3)]
    far_probe = (first[0] + 8.0, first[1])
    before = [height_at(editor, scene, first[0] + dx, first[1] + dz)["height"] for dx, dz in probes]
    far_before = height_at(editor, scene, far_probe[0], far_probe[1])["height"]
    flattened = stroke(editor, scene, TERRAIN_NAME, "flatten", [first, [first[0] + 2.0, first[1]]], radius=4.0, strength=100.0, falloff=0.0, time_step=0.1, shape="circle")
    after = [height_at(editor, scene, first[0] + dx, first[1] + dz)["height"] for dx, dz in probes]
    far_after = height_at(editor, scene, far_probe[0], far_probe[1])["height"]
    check("sculpt: flatten brings a noise area to the reference height (the height under the first point) and leaves a sample outside unchanged",
          flattened.get("recorded") and (max(before) - min(before) > 0.01) and all(abs(h - reference) <= 1.0e-4 for h in after) and (far_after == far_before),
          f"reference {reference}, before {min(before):.3f} .. {max(before):.3f}, after {min(after):.4f} .. {max(after):.4f}, outside {far_before} -> {far_after}")
    editor.call("undo")
    editor.wait_idle()

    # Smudge: a 5 m plateau dragged out into flat ground; the carried height follows the ground, so it does not reach the end.
    plateau = stroke(editor, scene, SCULPT_NAME, "raise", [sculpt_world(24.0, 96.0)], radius=10.0, strength=5.0, falloff=0.0, time_step=1.0)
    start_height, end_before = sculpt_height(editor, scene, 24.0, 96.0), sculpt_height(editor, scene, 100.0, 96.0)
    before_smudge = terrain_get_named(editor, scene, SCULPT_NAME)
    depth = len(undo_entries(editor))
    drag = [sculpt_world(24.0 + float(k), 96.0) for k in range(0, 77)]
    smudged = stroke(editor, scene, SCULPT_NAME, "smudge", drag, radius=4.0, strength=5.0, falloff=0.5, time_step=1.0 / 60.0, shape="circle")
    after_smudge = terrain_get_named(editor, scene, SCULPT_NAME)
    beyond, end_after = sculpt_height(editor, scene, 38.0, 96.0), sculpt_height(editor, scene, 100.0, 96.0)
    entries = undo_entries(editor)
    check("sculpt: a smudge drag from a 5 m plateau into flat ground carries height beyond the plateau and not to the end: the end stays "
          "nearer its own height than the start's; it changes the height hash only, as one undo entry",
          plateau.get("recorded") and smudged.get("recorded") and (abs(start_height - 5.0) <= 1.0e-4) and (beyond > 0.5)
          and (abs(end_after - end_before) < abs(end_after - start_height)) and (after_smudge["hash"] != before_smudge["hash"])
          and (after_smudge["surface_hash"] == before_smudge["surface_hash"]) and (len(entries) == depth + 1)
          and ("Terrain stroke smudge" in entries[-1].get("description", "")),
          f"start {start_height}, 14 m beyond the start {beyond}, end {end_before} -> {end_after}, depth {len(entries)} / {depth + 1}")
    editor.call("undo")
    editor.wait_idle()
    check("sculpt: undo of the smudge restores the height hash", terrain_get_named(editor, scene, SCULPT_NAME).get("hash") == before_smudge["hash"])
    editor.call("undo")
    editor.wait_idle()

    # Smudge carries a patch of samples: a 4 m bump at local (24, 96) dragged six samples with a full push (time step
    # 0.1 s at weight 1) and almost no pickup keeps its shape and moves its peak to 30, where one carried height would
    # leave the brush at one level.
    bump = stroke(editor, scene, SCULPT_NAME, "raise", [sculpt_world(24.0, 96.0)], radius=6.0, strength=4.0, falloff=1.0, time_step=1.0)
    row_before = [sculpt_height(editor, scene, float(x), 96.0) for x in range(16, 41)]
    carried = stroke(editor, scene, SCULPT_NAME, "smudge", [sculpt_world(24.0 + float(k), 96.0) for k in range(0, 7)],
                     radius=8.0, strength=0.01, falloff=0.0, time_step=0.1, shape="circle", patch_anchor="sample_grid")
    row_after = [sculpt_height(editor, scene, float(x), 96.0) for x in range(16, 41)]
    peak_before, peak_after = 16 + row_before.index(max(row_before)), 16 + row_after.index(max(row_after))
    check("sculpt: a smudge drag of six samples carries a 4 m bump's shape six samples: the peak moves from 24 to 30 at its height, "
          "the sample 3 m beyond the new peak keeps the bump's height there (not one level), as one undo entry",
          bump.get("recorded") and carried.get("recorded") and (peak_before == 24) and (peak_after == 30)
          and (abs(row_after[30 - 16] - row_before[24 - 16]) <= 0.02) and (abs(row_after[33 - 16] - row_before[27 - 16]) <= 0.02)
          and (row_after[30 - 16] - row_after[33 - 16] > 1.0),
          f"peak {peak_before} -> {peak_after}, heights at 24..36 before {[round(h, 3) for h in row_before[8:21]]}, after {[round(h, 3) for h in row_after[8:21]]}")
    editor.call("undo")
    editor.wait_idle()
    # A move of 0.4 samples: the sample grid patch waits for a sample crossing, the brush centre patch carries the bump.
    still = stroke(editor, scene, SCULPT_NAME, "smudge", [sculpt_world(24.0, 96.0), sculpt_world(24.4, 96.0)],
                   radius=8.0, strength=0.01, falloff=0.0, time_step=0.1, shape="circle", patch_anchor="sample_grid")
    moved = stroke(editor, scene, SCULPT_NAME, "smudge", [sculpt_world(24.0, 96.0), sculpt_world(24.4, 96.0)],
                   radius=8.0, strength=0.01, falloff=0.0, time_step=0.1, shape="circle", patch_anchor="brush_center")
    ahead, behind = sculpt_height(editor, scene, 25.0, 96.0), sculpt_height(editor, scene, 23.0, 96.0)
    check("sculpt: a 0.4 sample move changes nothing with patch_anchor sample_grid and carries the bump forward with brush_center",
          (still.get("recorded") is False) and moved.get("recorded") and (ahead > behind + 0.1) and (abs(row_before[25 - 16] - row_before[23 - 16]) <= 1.0e-5),
          f"recorded {still.get('recorded')} / {moved.get('recorded')}, 25 m {ahead}, 23 m {behind}")
    for reply in (moved, still):
        if reply.get("recorded"):
            editor.call("undo")
            editor.wait_idle()
    editor.call("undo")
    editor.wait_idle()

    # Brush shape: a 6 m plateau of radius 6 at local (96, 96), a raise of radius 4 centred on the ground at (105, 96). The
    # plateau's sample (102, 96) is 3 m from the centre horizontally and more than the radius away in 3D.
    step = stroke(editor, scene, SCULPT_NAME, "raise", [sculpt_world(96.0, 96.0)], radius=6.0, strength=6.0, falloff=0.0, time_step=1.0)
    rim_before, ground_before = sculpt_height(editor, scene, 102.0, 96.0), sculpt_height(editor, scene, 106.0, 96.0)
    shape_heights = {}
    for shape in ("sphere", "circle"):
        shaped = stroke(editor, scene, SCULPT_NAME, "raise", [sculpt_world(105.0, 96.0)], radius=4.0, strength=2.0, falloff=0.0, time_step=0.5, shape=shape)
        shape_heights[shape] = (shaped.get("recorded"), sculpt_height(editor, scene, 102.0, 96.0), sculpt_height(editor, scene, 106.0, 96.0))
        editor.call("undo")
        editor.wait_idle()
    editor.call("undo")
    editor.wait_idle()
    check("sculpt: a sphere raise leaves a plateau sample inside the horizontal radius but more than a radius above the centre unchanged, "
          "the circle raise changes it; both raise the ground beside the centre by 1 m",
          step.get("recorded") and (abs(rim_before - 6.0) <= 1.0e-4) and (ground_before == 0.0)
          and shape_heights["sphere"][0] and (shape_heights["sphere"][1] == rim_before) and (abs(shape_heights["sphere"][2] - 1.0) <= 1.0e-5)
          and shape_heights["circle"][0] and (abs(shape_heights["circle"][1] - (rim_before + 1.0)) <= 1.0e-5) and (abs(shape_heights["circle"][2] - 1.0) <= 1.0e-5),
          f"rim {rim_before}, ground {ground_before}, (recorded, rim, ground) {shape_heights}")

    # A stroke across the chunk border at local x = 64: both chunks are rebuilt and draw the shared samples at one height.
    border = stroke(editor, scene, SCULPT_NAME, "raise", [sculpt_world(64.0, 32.0)], radius=6.0, strength=2.0, falloff=1.0, time_step=0.5)
    shared = sculpt_height(editor, scene, 64.0, 32.0)
    left, right = ray_down(editor, scene, *sculpt_world(64.0 - 1.0e-3, 32.0)), ray_down(editor, scene, *sculpt_world(64.0 + 1.0e-3, 32.0))
    off_left, off_right = ray_down(editor, scene, *sculpt_world(63.5, 32.25)), ray_down(editor, scene, *sculpt_world(64.5, 32.25))
    expected_left, expected_right = sculpt_height(editor, scene, 63.5, 32.25), sculpt_height(editor, scene, 64.5, 32.25)
    check("sculpt: a stroke across a chunk border leaves the shared sample at one height in terrain_get_height and in rays on both chunks",
          border.get("recorded") and (abs(shared - 1.0) <= 1.0e-5) and (left is not None) and (right is not None)
          and (left.get("mesh_name") != right.get("mesh_name")) and (abs(left["position"][1] - shared) <= 1.0e-3) and (abs(right["position"][1] - shared) <= 1.0e-3)
          and (off_left is not None) and (off_right is not None) and (abs(off_left["position"][1] - expected_left) <= 1.0e-3)
          and (abs(off_right["position"][1] - expected_right) <= 1.0e-3) and (expected_left > 0.1) and (expected_right > 0.1),
          f"shared {shared}, rays {left and left['mesh_name']} {left and left['position'][1]} / {right and right['mesh_name']} {right and right['position'][1]}, "
          f"off-border {off_left and off_left['position'][1]} / {expected_left}, {off_right and off_right['position'][1]} / {expected_right}")

    # A stroke that changes no sample records nothing.
    depth = len(undo_entries(editor))
    beside = stroke(editor, scene, SCULPT_NAME, "raise", [[SCULPT_ORIGIN[0] - 500.0, 0.0]], **one_dab)
    check("sculpt: a stroke beside the terrain changes no sample and records nothing",
          (beside.get("recorded") is False) and (len(undo_entries(editor)) == depth), f"recorded {beside.get('recorded')}")

    fine = editor.call("terrain_create", {"scene_name": scene, "name": "Fine Terrain", "position": [0.0, -800.0, 3000.0], "sample_spacing": 0.25, "region_size": 64})
    editor.wait_idle()
    hash_before = terrain_get_named(editor, scene, SCULPT_NAME).get("hash")
    good = {"operation": "raise", "radius": 5.0, "points": [sculpt_world(20.0, 20.0)]}
    for label, arguments in (
        ("an empty point list",                 {"points": []}),
        ("4097 points",                         {"points": [sculpt_world(20.0, 20.0)] * 4097}),
        ("a radius below 0 m",                  {"radius": -0.2}),
        ("a radius above 200 m",                {"radius": 250.0}),
        ("an unknown operation",                {"operation": "dig"}),
        ("an operation that is not a string",   {"operation": 5}),
        ("a point that is not an array",        {"points": [5.0]}),
        ("a point of three numbers",            {"points": [[1.0, 2.0, 3.0]]}),
        ("a point with a string",               {"points": [["a", 2.0]]}),
        ("a strength that is not a number",     {"strength": "x"}),
        ("a falloff of 2",                      {"falloff": 2.0}),
        ("a time step of 0",                    {"time_step": 0.0}),
        ("an unknown shape",                    {"shape": "cube"}),
        ("an unknown patch anchor",             {"patch_anchor": "corner"}),
        ("an unknown argument",                 {"bogus": 1}),
        ("points that is not an array",         {"points": "here"}),
        ("a flatten whose first point has no quad", {"operation": "flatten", "points": [[SCULPT_ORIGIN[0] - 500.0, 0.0]]}),
        ("a smudge whose first point has no quad", {"operation": "smudge", "points": [[SCULPT_ORIGIN[0] - 500.0, 0.0]]}),
        ("a material smooth on a terrain with an empty palette", {"operation": "material_smooth"}),
        ("a material smudge on a terrain with an empty palette", {"operation": "material_smudge"}),
        ("no radius",                           {"radius": None}),
        ("a radius above 256 sample spacings (64 m at 0.25 m)", {"terrain_name": "Fine Terrain", "radius": 100.0, "points": [[1.0, 3001.0]]})
    ):
        merged = dict({"scene_name": scene, "terrain_name": SCULPT_NAME}, **good)
        merged.update(arguments)
        merged = {key: value for key, value in merged.items() if value is not None}
        refusal = editor.refusal("terrain_stroke", merged)
        check(f"sculpt: terrain_stroke refuses {label} with a reply of its own", (refusal is not None) and ("threw" not in refusal), str(refusal)[:200])
    editor.wait_idle()
    check("sculpt: the terrain is unchanged after the refusals", terrain_get_named(editor, scene, SCULPT_NAME).get("hash") == hash_before)
    editor.call("delete_nodes", {"scene_name": scene, "ids": [fine["id"]]})
    editor.wait_idle()

    run_tool(editor, scene)
    run_edge_lines(editor, scene)


def terrain_get_named(editor, scene, name):
    return editor.call("terrain_get", {"scene_name": scene, "terrain_name": name})


def color_bytes(color):
    """The 8-bit sRGB form of a linear color the overlay lines draw with."""
    def encode(c):
        c = min(max(c, 0.0), 1.0)
        return 255.0 * ((12.92 * c) if (c <= 0.0031308) else (1.055 * (c ** (1.0 / 2.4)) - 0.055))
    return [encode(c) for c in color[:3]]


def brush_pixels(path, viewport, color):
    """The pixels of the viewport within a small distance of the brush color (read from terrain_get_tool_settings)."""
    target = color_bytes(color)
    width, height, pixels = pav.decode_png(path)
    count = 0
    for y in range(max(0, int(viewport["y"])), min(height, int(viewport["y"] + viewport["height"]))):
        for x in range(max(0, int(viewport["x"])), min(width, int(viewport["x"] + viewport["width"]))):
            offset = (y * width + x) * 4
            if all(abs(pixels[offset + i] - target[i]) <= 24.0 for i in range(3)):
                count += 1
    return count


def tool_state(editor):
    return editor.call("terrain_get_tool_settings")


def wait_tool(editor, predicate, frames=120):
    """The tool's state once the predicate holds (read each frame), else the last state read."""
    state = tool_state(editor)
    for _ in range(frames):
        if predicate(state):
            return state
        editor.wait_frames(1)
        state = tool_state(editor)
    return state


TOOL_SETTINGS = {"operation": "raise", "radius": 10.0, "strength": 5.0, "falloff": 0.5, "shape": "circle"}


def run_tool(editor, scene):
    """The Terrain tool through the input drivers (the path of the level tools verify script): hover, Shift + wheel, a
    held left drag, the release, Escape, the brush-centre rule; its values set through terrain_set_tool_settings, so the
    run does not depend on the editor settings file."""
    viewport = isolate_viewport(editor.call, scene_name=scene)
    title, camera_name = viewport.get("title"), viewport.get("camera")
    half = math.radians(-90.0) * 0.5
    down = [math.sin(half), 0.0, 0.0, math.cos(half)]

    def look(translation, rotation):
        editor.call("set_node_transform", {"scene_name": scene, "node_name": camera_name, "translation": translation, "rotation_xyzw": rotation})
        editor.call("edit_camera", {"scene_name": scene, "camera_name": camera_name, "z_far": 1000.0})
        editor.wait_idle()
        return next(v for v in editor.call("get_viewports")["viewports"] if v.get("title") == title)

    x0, z0 = -100.0, -120.0
    viewport = look([x0, 150.0, z0], down)
    cx, cy = viewport["x"] + viewport["width"] * 0.5, viewport["y"] + viewport["height"] * 0.5
    editor.call("select_items", {"scene_name": scene, "ids": []})
    editor.wait_idle()

    def hover_centre():
        editor.call("mouse_wheel", {"x": cx, "y": cy, "dy": 0.0})

    def camera_transform():
        local = editor.call("get_node_details", {"scene_name": scene, "node_name": camera_name}).get("local_transform") or {}
        return [round(v, 6) for v in list(local.get("translation", [])) + list(local.get("rotation_xyzw", []))]

    saved = tool_state(editor)
    reply = editor.call("set_active_tool", {"tool": "terrain"})
    check("tool: set_active_tool terrain makes the Terrain tool active",
          (reply.get("active_tool") == "terrain") and (editor.call("get_input_state").get("active_tool") == "terrain") and tool_state(editor).get("tool_active"),
          f"{reply.get('active_tool')}")
    try:
        written = editor.call("terrain_set_tool_settings", TOOL_SETTINGS)
        refusals = {label: editor.refusal("terrain_set_tool_settings", arguments) for label, arguments in (
            ("radius 300", {"radius": 300.0}), ("operation dig", {"operation": "dig"}), ("strength as text", {"strength": "x"}),
            ("an unknown argument", {"size": 3.0}), ("falloff -1 with a valid radius", {"radius": 12.0, "falloff": -1.0}))}
        check("tool: terrain_set_tool_settings writes the values and refuses invalid ones with nothing changed",
              all(written.get(key) == value for key, value in TOOL_SETTINGS.items()) and all(refusals.values()) and (tool_state(editor).get("radius") == 10.0),
              json.dumps({k: (v or "")[:80] for k, v in refusals.items()}))

        hover_centre()
        state = wait_tool(editor, lambda r: r.get("brush") is not None)
        brush = state.get("brush") or {}
        centre = brush.get("center", [0.0, 0.0, 0.0])
        ground = height_at(editor, scene, centre[0], centre[2]).get("height")
        check("tool: the brush is the point under the pointer at the terrain's height, its circle drawn at the radius",
              (brush.get("terrain_id") == terrain_get(editor, scene).get("id")) and (abs(centre[0] - x0) < 0.5) and (abs(centre[2] - z0) < 0.5)
              and (ground is not None) and (abs(centre[1] - ground) <= 1.0e-3) and (abs(brush.get("circle_radius", 0.0) - 10.0) <= 1.0e-3),
              json.dumps(brush))

        editor.call("mouse_wheel", {"x": cx, "y": cy, "dy": 1.0, "modifiers": ["shift"]})
        state = wait_tool(editor, lambda r: abs(r.get("radius", 0.0) - 10.0) > 1.0e-3)
        brush = state.get("brush") or {}
        check("tool: Shift + wheel up scales the radius by 1.1 and the brush circle follows",
              (abs(state.get("radius", 0.0) - 11.0) <= 1.0e-4) and (abs(brush.get("radius", 0.0) - 11.0) <= 1.0e-4)
              and (abs(brush.get("circle_radius", 0.0) - 11.0) <= 1.0e-3), f"radius {state.get('radius')}, brush {json.dumps(brush)}")
        editor.call("mouse_wheel", {"x": cx, "y": cy, "dy": -1.0, "modifiers": ["shift"]})
        state = wait_tool(editor, lambda r: abs(r.get("radius", 0.0) - 11.0) > 1.0e-3)
        check("tool: Shift + wheel down gives the radius back", abs(state.get("radius", 0.0) - 10.0) <= 1.0e-4, str(state.get("radius")))
        sphere_state = editor.call("terrain_set_tool_settings", {"shape": "sphere"})
        sphere_brush = sphere_state.get("brush") or {}
        editor.call("terrain_set_tool_settings", {"shape": "circle"})
        check("tool: with the sphere shape the outer outline lies where the sphere cuts the noise terrain: within the radius horizontally, "
              "and back at the radius with the circle shape",
              (sphere_state.get("shape") == "sphere") and (0.0 < sphere_brush.get("circle_radius", 0.0) <= 10.0 + 1.0e-3)
              and (abs((tool_state(editor).get("brush") or {}).get("circle_radius", 0.0) - 10.0) <= 1.0e-3),
              f"sphere brush {json.dumps(sphere_brush)}")

        brush_path = os.path.join(OUTPUT_DIR, "terrain_brush.png")
        editor.call("capture_screenshot", {"path": brush_path})
        print(f"image: {brush_path}", flush=True)
        editor.call("set_active_tool", {"tool": None})
        hover_centre()
        wait_tool(editor, lambda r: r.get("brush") is None)
        plain_path = os.path.join(OUTPUT_DIR, "terrain_no_brush.png")
        editor.call("capture_screenshot", {"path": plain_path})
        color = state.get("brush_color", [1.0, 1.0, 1.0, 1.0])
        with_brush, without_brush = brush_pixels(brush_path, viewport, color), brush_pixels(plain_path, viewport, color)
        check("tool: a capture_screenshot with the tool active shows the brush circles in the brush color, which the image without the tool lacks",
              (with_brush > 200) and (with_brush > 4 * without_brush), f"{with_brush} pixels of {[round(c, 2) for c in color]} with the tool, {without_brush} without")
        editor.call("set_active_tool", {"tool": "terrain"})
        hover_centre()
        wait_tool(editor, lambda r: r.get("brush") is not None)

        hash0 = terrain_get(editor, scene).get("hash")
        h0 = height_at(editor, scene, x0, z0)["height"]
        depth = len(undo_entries(editor))
        editor.call("mouse_drag", {"from": [cx, cy], "to": [cx + 30.0, cy], "frames": 20, "hold": True})
        held = terrain_get(editor, scene).get("hash")
        held_state = editor.call("get_input_state")
        held_depth = len(undo_entries(editor))
        blocked = editor.refusal("terrain_stroke", {"scene_name": scene, "terrain_name": TERRAIN_NAME, "operation": "raise", "radius": 5.0, "points": [[x0, z0]]})
        # The held stroke dabs every frame, so the ray's height lies between the heights read before and after it.
        held_before = height_at(editor, scene, x0, z0).get("height")
        held_ray = terrain_ray(editor, scene, TERRAIN_NAME, [x0, 1000.0, z0], [0.0, -1.0, 0.0])
        held_after = height_at(editor, scene, x0, z0).get("height")
        check("tool: terrain_raycast answers during the held stroke, at a raised height between the terrain_get_height reads around it",
              (held_ray.get("hit") is True) and (held_before is not None) and (held_after is not None) and (held_before > h0)
              and ((held_before - 1.0e-3) <= held_ray["position"][1] <= (held_after + 1.0e-3)),
              f"ray {held_ray}, heights {h0} -> {held_before} -> {held_after}")
        check("tool: during a held left drag the heights have changed already, nothing is recorded yet and terrain_stroke is refused",
              (held != hash0) and (held_depth == depth) and (held_state.get("active_mouse_command") == "Terrain_tool.stroke") and tool_state(editor).get("stroke_open")
              and (blocked is not None) and ("terrain stroke is in progress" in blocked),
              f"hash changed {held != hash0}, depth {held_depth} / {depth}, command {held_state.get('active_mouse_command')}, refusal {str(blocked)[:120]}")
        editor.call("mouse_release", {})
        editor.wait_idle()
        after = terrain_get(editor, scene).get("hash")
        entries = undo_entries(editor)
        h1 = height_at(editor, scene, x0, z0)["height"]
        check("tool: the release records one undo entry, a raise stroke, and the height under the pointer rose",
              (len(entries) == depth + 1) and ("Terrain stroke raise" in entries[-1].get("description", "")) and (after != hash0) and (h1 > h0 + 0.1),
              f"depth {len(entries)} / {depth + 1}, last {entries[-1].get('description', '')[:120] if entries else None}, height {h0} -> {h1}")

        editor.call("mouse_drag", {"from": [cx, cy], "to": [cx - 20.0, cy], "frames": 10, "hold": True})
        changed = terrain_get(editor, scene).get("hash")
        editor.call("key_press", {"key": "escape"})
        editor.call("mouse_release", {})
        editor.wait_idle()
        check("tool: Escape during a drag writes the heights from before the stroke back and records nothing",
              (changed != after) and (terrain_get(editor, scene).get("hash") == after) and (len(undo_entries(editor)) == depth + 1),
              f"changed while held {changed != after}")
        editor.call("undo")
        editor.wait_idle()
        check("tool: undo of the tool's stroke restores the hash from before it", terrain_get(editor, scene).get("hash") == hash0)

        # The right drag: the right button's own operation; the camera stays, Alt + right still moves it.
        editor.call("terrain_set_tool_settings", {"right_operation": "lower"})
        camera0 = camera_transform()
        depth = len(undo_entries(editor))
        editor.call("mouse_drag", {"from": [cx, cy], "to": [cx + 30.0, cy], "frames": 20, "hold": True, "button": "right"})
        held_height = height_at(editor, scene, x0, z0)["height"]
        held_state = editor.call("get_input_state")
        held_tool = tool_state(editor)
        held_depth = len(undo_entries(editor))
        check("tool: during a held right drag with the right operation lower a lower stroke is open, the height under the pointer has sunk and nothing is recorded yet",
              (held_height < h0 - 0.1) and (held_depth == depth) and (held_state.get("active_mouse_command") == "Terrain_tool.right_stroke")
              and held_tool.get("stroke_open") and (held_tool.get("stroke_button") == "right") and (held_tool.get("stroke_operation") == "lower"),
              f"height {h0} -> {held_height}, depth {held_depth} / {depth}, command {held_state.get('active_mouse_command')}, "
              f"stroke {held_tool.get('stroke_button')} {held_tool.get('stroke_operation')}")
        editor.call("mouse_release", {"button": "right"})
        editor.wait_idle()
        entries = undo_entries(editor)
        h1 = height_at(editor, scene, x0, z0)["height"]
        camera1 = camera_transform()
        check("tool: the right release records one undo entry, a lower stroke, the height under the pointer sank and the camera did not move",
              (len(entries) == depth + 1) and ("Terrain stroke lower" in entries[-1].get("description", "")) and (h1 < h0 - 0.1)
              and (camera1 == camera0) and (tool_state(editor).get("stroke_open") is False),
              f"depth {len(entries)} / {depth + 1}, last {entries[-1].get('description', '')[:120] if entries else None}, height {h0} -> {h1}, "
              f"camera {camera0} -> {camera1}")
        editor.call("undo")
        editor.wait_idle()

        # A right operation the terrain refuses (paint without a palette) begins no stroke.
        editor.call("terrain_set_tool_settings", {"operation": "smooth", "right_operation": "paint"})
        depth = len(undo_entries(editor))
        editor.call("mouse_drag", {"from": [cx, cy], "to": [cx + 30.0, cy], "frames": 20, "button": "right", "hold": True})
        held_open = tool_state(editor).get("stroke_open")
        editor.call("mouse_release", {"button": "right"})
        editor.wait_idle()
        camera1 = camera_transform()
        check("tool: a right drag whose operation the terrain refuses (paint, no palette) begins no stroke, changes no height, records nothing and leaves the camera",
              (held_open is False) and (len(undo_entries(editor)) == depth) and (terrain_get(editor, scene).get("hash") == hash0) and (camera1 == camera0),
              f"stroke open while held {held_open}, depth {len(undo_entries(editor))} / {depth}, camera {camera0} -> {camera1}")

        # Smudge on the left and on the right button; material smooth needs a palette, which this terrain lacks.
        for button, settings in (("left", {"operation": "smudge"}), ("right", {"right_operation": "smudge"})):
            editor.call("terrain_set_tool_settings", settings)
            depth = len(undo_entries(editor))
            drag_arguments = {"from": [cx, cy], "to": [cx + 30.0, cy], "frames": 20, "hold": True}
            if button == "right":
                drag_arguments["button"] = "right"
            editor.call("mouse_drag", drag_arguments)
            held_tool = tool_state(editor)
            editor.call("mouse_release", {"button": button} if (button == "right") else {})
            editor.wait_idle()
            entries = undo_entries(editor)
            changed = terrain_get(editor, scene).get("hash")
            check(f"tool: a {button} drag with smudge opens a {button} smudge stroke and its release records one smudge entry that changed the heights",
                  held_tool.get("stroke_open") and (held_tool.get("stroke_button") == button) and (held_tool.get("stroke_operation") == "smudge")
                  and (len(entries) == depth + 1) and ("Terrain stroke smudge" in entries[-1].get("description", "")) and (changed != hash0),
                  f"stroke {held_tool.get('stroke_button')} {held_tool.get('stroke_operation')}, depth {len(entries)} / {depth + 1}")
            editor.call("undo")
            editor.wait_idle()
            check(f"tool: undo of the {button} smudge restores the hash", terrain_get(editor, scene).get("hash") == hash0)
        editor.call("terrain_set_tool_settings", {"operation": "smooth", "right_operation": "material_smooth"})
        depth = len(undo_entries(editor))
        editor.call("mouse_drag", {"from": [cx, cy], "to": [cx + 30.0, cy], "frames": 20, "button": "right", "hold": True})
        held_open = tool_state(editor).get("stroke_open")
        editor.call("mouse_release", {"button": "right"})
        editor.wait_idle()
        check("tool: a right drag with material smooth on a terrain without a palette begins no stroke and records nothing",
              (held_open is False) and (len(undo_entries(editor)) == depth) and (terrain_get(editor, scene).get("hash") == hash0),
              f"stroke open while held {held_open}, depth {len(undo_entries(editor))} / {depth}")
        editor.call("terrain_set_tool_settings", {"right_operation": "paint"})

        # A left press while the right button is held without a stroke is the tool's and begins nothing; the
        # motion after it ends nothing either.
        editor.call("inject_input_events", {"events": [
            {"type": "mouse_move", "frame": 0, "x": cx, "y": cy},
            {"type": "mouse_button", "frame": 1, "button": "right", "pressed": True},
            {"type": "mouse_button", "frame": 2, "button": "left", "pressed": True}]})
        after_press = tool_state(editor)
        editor.call("inject_input_events", {"events": [{"type": "mouse_move", "frame": i, "x": cx + 3.0 * (i + 1), "y": cy} for i in range(6)]})
        after_motion = tool_state(editor)
        motion_depth = len(undo_entries(editor))
        editor.call("inject_input_events", {"events": [
            {"type": "mouse_button", "frame": 0, "button": "left", "pressed": False},
            {"type": "mouse_button", "frame": 1, "button": "right", "pressed": False}]})
        editor.wait_idle()
        camera1 = camera_transform()
        check("tool: with the right button held without a stroke, a left press begins no stroke, the motion records nothing "
              "and the releases record nothing, the camera unmoved",
              (after_press.get("stroke_open") is False) and (after_motion.get("stroke_open") is False) and (motion_depth == depth)
              and (len(undo_entries(editor)) == depth) and (terrain_get(editor, scene).get("hash") == hash0) and (camera1 == camera0),
              f"open after press {after_press.get('stroke_open')} ({after_press.get('stroke_button')} {after_press.get('stroke_operation')}), "
              f"after motion {after_motion.get('stroke_open')}, depth {motion_depth} / {len(undo_entries(editor))} / {depth}, camera {camera0} -> {camera1}")

        # Escape right after the press, before any pointer motion, cancels the stroke.
        editor.call("terrain_set_tool_settings", {"operation": "raise"})
        editor.call("inject_input_events", {"events": [
            {"type": "mouse_move", "frame": 0, "x": cx, "y": cy},
            {"type": "mouse_button", "frame": 1, "button": "left", "pressed": True}]})
        editor.wait_frames(3)
        pressed = tool_state(editor)
        pressed_hash = terrain_get(editor, scene).get("hash")
        editor.call("inject_input_events", {"events": [
            {"type": "key", "frame": 0, "keycode": "escape", "pressed": True},
            {"type": "key", "frame": 1, "keycode": "escape", "pressed": False}]})
        escaped = tool_state(editor)
        escaped_hash = terrain_get(editor, scene).get("hash")
        editor.call("inject_input_events", {"events": [{"type": "mouse_move", "frame": i, "x": cx + 3.0 * (i + 1), "y": cy} for i in range(4)]
                                            + [{"type": "mouse_button", "frame": 4, "button": "left", "pressed": False}]})
        editor.wait_idle()
        check("tool: Escape after a left press with no pointer motion yet cancels the stroke: the heights from before it, nothing recorded",
              pressed.get("stroke_open") and (pressed_hash != hash0) and (escaped.get("stroke_open") is False) and (escaped_hash == hash0)
              and (terrain_get(editor, scene).get("hash") == hash0) and (len(undo_entries(editor)) == depth),
              f"open after press {pressed.get('stroke_open')}, changed {pressed_hash != hash0}, open after Escape {escaped.get('stroke_open')}, "
              f"restored {escaped_hash == hash0}, depth {len(undo_entries(editor))} / {depth}")
        editor.call("terrain_set_tool_settings", {"operation": "smooth"})
        editor.call("mouse_drag", {"from": [cx, cy], "to": [cx + 30.0, cy], "frames": 20, "button": "right", "modifiers": ["menu"]})
        editor.wait_idle()
        camera1 = camera_transform()
        check("tool: Alt + right drag still moves the camera while the tool has a brush, and sculpts nothing",
              (camera1 != camera0) and (terrain_get(editor, scene).get("hash") == hash0) and (len(undo_entries(editor)) == depth),
              f"camera {camera0} -> {camera1}")
        editor.call("terrain_set_tool_settings", {"operation": "raise"})

        # The brush-centre rule: a hit whose (x, z) has a quad gives a brush at the terrain's height there, one whose
        # (x, z) has none gives none. Beside the terrain: no brush and no stroke.
        ensure_sculpt_terrain(editor, scene)
        sculpt_before = terrain_get_named(editor, scene, SCULPT_NAME)
        viewport = look([SCULPT_ORIGIN[0] + 32.0, 150.0, SCULPT_ORIGIN[2] - 60.0], down)
        cx, cy = viewport["x"] + viewport["width"] * 0.5, viewport["y"] + viewport["height"] * 0.5
        hover_centre()
        editor.wait_frames(3)
        state = tool_state(editor)
        depth = len(undo_entries(editor))  # the camera moves of look() are undo entries of their own
        editor.call("mouse_drag", {"from": [cx, cy], "to": [cx + 10.0, cy], "frames": 5})
        editor.wait_idle()
        check("tool: a pointer beside the terrain, where no quad is, gives no brush and a drag there no stroke",
              (state.get("brush") is None) and (len(undo_entries(editor)) == depth)
              and (terrain_get_named(editor, scene, SCULPT_NAME).get("hash") == sculpt_before.get("hash")),
              f"brush {json.dumps(state.get('brush'))}, depth {len(undo_entries(editor))} / {depth}")
        camera0 = camera_transform()
        editor.call("mouse_drag", {"from": [cx, cy], "to": [cx + 30.0, cy], "frames": 10, "button": "right"})
        editor.wait_idle()
        camera1 = camera_transform()
        check("tool: a right drag beside the terrain begins no stroke and turns the camera as it does without the tool",
              (not any("Terrain stroke" in e.get("description", "") for e in undo_entries(editor)[depth:]))
              and (terrain_get_named(editor, scene, SCULPT_NAME).get("hash") == sculpt_before.get("hash")) and (camera1 != camera0),
              f"entries {[e.get('description', '')[:60] for e in undo_entries(editor)[depth:]]}, camera {camera0} -> {camera1}")

        # On an outer skirt wall the hit's (x, z) lies on the terrain's edge: a brush there or none are both the rule;
        # a stroke started there changes allocated samples only and records at most one entry.
        wall_eye = [SCULPT_ORIGIN[0] + 32.0, -0.5, SCULPT_ORIGIN[2] - 12.0]
        wall_hit = editor.call("raycast", {"scene_name": scene, "origin": wall_eye, "direction": [0.0, 0.0, 1.0], "max_distance": 100.0})
        viewport = look(wall_eye, [0.0, 1.0, 0.0, 0.0])  # looking along +z, at the wall
        cx, cy = viewport["x"] + viewport["width"] * 0.5, viewport["y"] + viewport["height"] * 0.5
        hover_centre()
        editor.wait_frames(3)
        state = tool_state(editor)
        brush = state.get("brush")
        depth = len(undo_entries(editor))
        editor.call("mouse_drag", {"from": [cx, cy], "to": [cx + 10.0, cy], "frames": 5})
        editor.wait_idle()
        after = terrain_get_named(editor, scene, SCULPT_NAME)
        added = len(undo_entries(editor)) - depth
        on_edge = (brush is None) or ((abs(brush["center"][2] - SCULPT_ORIGIN[2]) < 0.01) and (abs(brush["center"][1]) < 1.0e-3))
        check("tool: a pointer on an outer skirt wall gives no brush or one on the terrain's edge at the terrain's height, and a stroke "
              "started there changes allocated samples only and records at most one entry",
              wall_hit.get("hit") and str(wall_hit.get("mesh_name", "")).startswith("chunk ") and (abs(wall_hit["position"][1] + 0.5) < 1.0e-3)
              and on_edge and (added <= 1) and (after.get("regions") == sculpt_before.get("regions"))
              and (after.get("sample_count") == sculpt_before.get("sample_count")) and ((added == 1) or (after.get("hash") == sculpt_before.get("hash"))),
              f"wall hit {wall_hit.get('position')}, brush {json.dumps(brush)}, entries added {added}")
        if added == 1:
            editor.call("undo")
            editor.wait_idle()

        # Far from the origin every interior pointer position gives a brush: the rule has no tolerance a float ulp exceeds.
        far = editor.call("terrain_create", {"scene_name": scene, "name": "Far Terrain", "position": [100000.0, 0.0, 100000.0], "sample_spacing": 0.25,
                                             "region_size": 256, "fill": {"kind": "noise", "height": 0.0, "amplitude": 4.0, "feature_size": 20.0}})
        editor.wait_idle()
        centre_x, centre_z = 100000.0 + 32.0, 100000.0 + 32.0
        missing = []
        positions = 0
        for label, translation, rotation in (
            ("straight down", [centre_x, 40.0, centre_z], down),
            ("at 45 degrees", [centre_x, 30.0, centre_z + 30.0], [math.sin(math.radians(-45.0) * 0.5), 0.0, 0.0, math.cos(math.radians(-45.0) * 0.5)])
        ):
            viewport = look(translation, rotation)
            for i in range(-3, 4):
                for j in range(-3, 4):
                    x = viewport["x"] + viewport["width"] * (0.5 + 0.04 * i)
                    y = viewport["y"] + viewport["height"] * (0.5 + 0.04 * j)
                    editor.call("mouse_wheel", {"x": x, "y": y, "dy": 0.0})
                    state = wait_tool(editor, lambda r: (r.get("brush") or {}).get("terrain_id") == far["id"], frames=10)
                    positions += 1
                    if (state.get("brush") or {}).get("terrain_id") != far["id"]:
                        missing.append(f"{label} ({i}, {j})")
        check("tool: on a terrain at 100 km with 0.25 m spacing every one of 98 interior pointer positions gives a brush (down and at 45 degrees)",
              (positions == 98) and not missing, f"{len(missing)} of {positions} without a brush: {', '.join(missing[:6])}")
        editor.call("delete_nodes", {"scene_name": scene, "ids": [far["id"]]})
        editor.wait_idle()

        # The strokes cancelled above left no chunk collision dirty, and the bodies hold a box on the surface.
        cancel_dirty = terrain_get(editor, scene).get("collision_dirty_count")
        editor.call("advance_time", {"mode": "manual"})
        try:
            cancel_box = drop_box(editor, scene, "cancel box", x0, height_at(editor, scene, x0, z0)["height"] + 2.0, z0)
            cancel_state = play_until_asleep(editor, scene, cancel_box)
            position = cancel_state.get("position")
        finally:
            editor.call("advance_time", {"mode": "wall_clock"})
            editor.wait_idle()
        ground = height_at(editor, scene, position[0], position[2]) if position else {}
        check("tool: after the cancelled strokes no chunk is collision dirty and a box dropped 2 m above the ground stays on the surface (asleep with its centre 0.4 m to 1.2 m above the ground under it)",
              (cancel_dirty == 0) and (cancel_state.get("is_active") is False) and (ground.get("height") is not None) and (0.4 <= (position[1] - ground["height"]) <= 1.2),
              f"dirty {cancel_dirty}, box {position}, ground {ground.get('height')}")
        editor.call("delete_nodes", {"scene_name": scene, "ids": [cancel_box]})
        editor.wait_idle()
    finally:
        for button in editor.call("get_input_state").get("buttons", []):
            editor.call("mouse_release", {"button": button})
        editor.call("set_active_tool", {"tool": None})
        editor.call("terrain_set_tool_settings", {key: saved[key] for key in ("operation", "radius", "strength", "falloff")})
        editor.wait_idle()


def find_key(value, key):
    """The first value of the key anywhere in a JSON reply, else None."""
    if isinstance(value, dict):
        if key in value:
            return value[key]
        value = list(value.values())
    if isinstance(value, list):
        for item in value:
            found = find_key(item, key)
            if found is not None:
                return found
    return None


def chunk_facets(editor, scene, chunk_ids):
    """Facet count per chunk: the Geometry a full build makes (0 while a chunk has none)."""
    return [(editor.call("get_node_details", {"scene_name": scene, "node_id": chunk_id}).get("mesh") or {}).get("facet_count") for chunk_id in chunk_ids]


def run_edge_lines(editor, scene):
    """Edge lines on in a viewport style queue no full build of a terrain chunk (they draw their shape's shared list),
    and a chunk a stroke rebuilds afterwards is like its neighbours: no Geometry."""
    state = terrain_get(editor, scene)
    chunk_ids = [chunk["id"] for chunk in state["chunks"]]
    saved = editor.call("set_viewport_style", {})  # changes nothing; replies with the current style
    log_start = len(pav.read_log())
    reply = editor.call("set_viewport_style", {"edge_lines": True})
    try:
        editor.wait_idle()
        lines = [line for line in pav.read_log()[log_start:].splitlines() if "full build tasks queued" in line]
        queued = [int(re.search(r"(\d+) full build tasks queued", line).group(1)) for line in lines]
        facets = chunk_facets(editor, scene, chunk_ids)
        check("edge lines: turning edge lines on queues no full build task (the scenes hold no prepared mesh) and no chunk gains a Geometry",
              reply.get("full_builds_queued") and (len(queued) >= 1) and all(count == 0 for count in queued) and (len(chunk_ids) > 0) and all(f == 0 for f in facets),
              f"full_builds_queued {reply.get('full_builds_queued')}, logged {queued}, chunks {len(chunk_ids)}, chunks with facets {sum(1 for f in facets if f)}")
        first = [TERRAIN_ORIGIN[0] + 96.0, TERRAIN_ORIGIN[2] + 96.0]  # inside chunk (1, 1)
        stroked = stroke(editor, scene, TERRAIN_NAME, "raise", [first], radius=5.0, strength=2.0, time_step=0.5)
        facets = chunk_facets(editor, scene, chunk_ids)
        check("edge lines: a chunk a stroke rebuilds afterwards is like its neighbours (no Geometry)",
              stroked.get("recorded") and (stroked.get("rebuilt_chunks", 0) >= 1) and (len(chunk_ids) > 0) and all(f == 0 for f in facets),
              f"rebuilt {stroked.get('rebuilt_chunks')}, chunks {len(chunk_ids)}, chunks with facets {sum(1 for f in facets if f)}")
        editor.call("undo")
        editor.wait_idle()
    finally:
        editor.call("set_viewport_style", {"edge_lines": bool(find_key(saved, "edge_lines"))})
        editor.wait_idle()


# --- edges --------------------------------------------------------------------------------------

# Magenta: no ramp, palette or checker tone of the terrain is a saturated red-blue with no green.
EDGE_LINE_COLOR = [1.0, 0.0, 1.0, 1.0]
EDGE_LINE_WIDTH = -1.0
EDGES_FLAT_NAME = "Edges Flat Terrain"
# The near quarter of the low view draws levels 0 and 1 with LOD on: 45629 of 59257 line pixels when measured.
EDGES_NEAR_QUARTER_MIN_SHARE = 0.7
EDGES_VIEWPORT_HEIGHT = 1360  # of that measurement; the LOD threshold, in pixels, is scaled to the viewport of the run


def is_line_pixel(r, g, b):
    return (r >= 120) and (b >= 120) and (g * 2 <= min(r, b))


def line_mask(path, viewport):
    """The indices (row-major within the viewport) of the viewport's line-colored pixels, and the viewport's pixel count."""
    width, height, pixels = pav.decode_png(path)
    x0, y0 = max(0, int(viewport["x"])), max(0, int(viewport["y"]))
    x1, y1 = min(width, int(viewport["x"] + viewport["width"])), min(height, int(viewport["y"] + viewport["height"]))
    mask = set()
    for y in range(y0, y1):
        for x in range(x0, x1):
            o = (y * width + x) * 4
            if is_line_pixel(pixels[o], pixels[o + 1], pixels[o + 2]):
                mask.add(((y - y0) * (x1 - x0)) + (x - x0))
    return mask, (x1 - x0), (y1 - y0)


def band_count(mask, width, height, low, high):
    """Mask pixels in the rows [low, high) of the height (fractions, 0 the top)."""
    return sum(1 for i in mask if (low * height) <= (i // width) < (high * height))


def lod_levels(editor):
    """The entries per level of the last frame's draw-list color passes."""
    stats = editor.call("get_lod_stats")
    return [level.get("entries", 0) for level in (stats.get("levels") or [])]


def run_edges(editor, scene):
    """Edge lines on terrain chunks (doc/plans/terrain_edge_lines.md L4.3), through viewport screenshots."""
    import curve_verify as cv  # noqa: E402 - the scene camera helper
    shots = [0]

    def shot(label):
        shots[0] += 1
        path = os.path.join(OUTPUT_DIR, f"edges_{shots[0]:02d}_{label}.png")
        editor.call("capture_screenshot", {"path": path})
        return path

    def style(edges):
        for which in ("not_selected", "selected"):
            reply = editor.call("set_viewport_style", {"style": which, "polygon_fill": True, "edge_lines": edges, "corner_points": False,
                                                       "polygon_centroids": False, "solid_wireframe": False,
                                                       "line_color": EDGE_LINE_COLOR, "line_width": EDGE_LINE_WIDTH})
        editor.wait_idle()
        return reply

    def counts():
        state = terrain_get(editor, scene)
        return state.get("chunk_count", 0), state.get("chunks_with_edge_lines"), state.get("edge_list_count")

    gizmo = editor.call("set_gizmo_visibility", {})
    editor.call("set_gizmo_visibility", {"translate": False, "rotate": False, "scale": False})
    # The viewport camera's default 64 m far plane clips a view over the whole terrain.
    camera = editor.call("get_scene_cameras", {"scene_name": scene})["cameras"][0]
    clip = next(v for v in editor.call("get_viewports")["viewports"] if v.get("scene") == scene)
    editor.call("edit_camera", {"scene_name": scene, "camera_id": camera["id"], "z_near": 0.1, "z_far": 2000.0})
    saved = editor.call("set_viewport_style", {})
    saved_selected = editor.call("set_viewport_style", {"style": "selected"})
    lod_threshold = find_key(editor.call("set_graphics_preset", {}), "lod_threshold_pixels")
    try:
        chunk_count, with_lines, list_count = counts()
        check("edges: every chunk's primitive refers to a shared edge list, a handful of lists for all chunks (R2)",
              (chunk_count > 16) and (with_lines == chunk_count) and (list_count is not None) and (1 <= list_count <= 4),
              f"{chunk_count} chunks, {with_lines} with edge lines, {list_count} distinct lists")
        # A second terrain of other extent in the scene: its chunks share the lists of equal shapes.
        flat = editor.call("terrain_create", {"scene_name": scene, "name": EDGES_FLAT_NAME, "position": [2000.0, 0.0, 2000.0],
                                              "sample_spacing": 1.0, "region_size": 256, "region_min": [0, 0], "region_count": [1, 1],
                                              "fill": {"kind": "flat", "height": 0.0}})
        editor.wait_idle()
        flat_lists, scene_lists = flat.get("edge_list_count"), flat.get("scene_edge_list_count")
        check("edges: a second terrain's chunks share the lists of equal shapes across terrains",
              (flat.get("chunk_count", 0) > 0) and (flat.get("chunks_with_edge_lines") == flat.get("chunk_count")) and (flat_lists is not None) and
              (scene_lists is not None) and (list_count is not None) and (scene_lists == max(list_count, flat_lists)) and (scene_lists < list_count + flat_lists),
              f"flat terrain {flat.get('chunk_count')} chunks, {flat_lists} lists; scene {scene_lists} lists (noise terrain {list_count})")
        editor.call("undo")
        editor.wait_idle()

        # Straight down over the middle of the terrain: the surface fills the viewport.
        cv.set_camera(editor, scene, [0.0, 220.0, 40.0], [0.0, 0.0, 0.0])
        viewport = cv.viewport_of(editor, scene)
        print(f"  edges: viewport {viewport['title']} {viewport['width']}x{viewport['height']}")
        reply = style(False)
        check("edges: set_viewport_style sets the line color and width",
              (reply.get("line_color") == EDGE_LINE_COLOR) and (reply.get("line_width") == EDGE_LINE_WIDTH), f"{reply.get('line_color')} {reply.get('line_width')}")
        refused = [(arguments, editor.refusal("set_viewport_style", arguments)) for arguments in (
            {"line_width": 1e39}, {"line_width": 0.0}, {"line_width": "wide"}, {"line_color": [-5.0, 7.0, 1e39, 2.0]},
            {"line_color": [0.5, 0.5, 1.5, 1.0]}, {"line_color": [1.0, 0.0, 1.0]}, {"line_color": [1.0, 0.0, 1.0, 1.0], "line_width": 1e39})]
        kept = editor.call("set_viewport_style", {})
        check("edges: set_viewport_style refuses a non-finite or zero width and a color outside [0, 1] or of three components, applying nothing",
              all(reason is not None for _, reason in refused) and (kept.get("line_color") == EDGE_LINE_COLOR) and (kept.get("line_width") == EDGE_LINE_WIDTH),
              "; ".join(f"{a}: {r}" for a, r in refused if r is None)[:300] + f" kept {kept.get('line_color')} {kept.get('line_width')}")
        off, width, height = line_mask(shot("down_off"), viewport)
        style(True)
        on_path = shot("down_on")
        on, _, _ = line_mask(on_path, viewport)
        total = width * height
        check("edges: with edge lines off no viewport pixel has the line color", (total > 0) and (len(off) == 0), f"{len(off)} of {total} pixels")
        check("edges: with edge lines on the terrain holds line-colored pixels over the whole view",
              (total > 0) and (len(on) >= 0.05 * total) and all(band_count(on, width, height, k / 4.0, (k + 1) / 4.0) >= 0.01 * total for k in range(4)),
              f"{len(on)} of {total} pixels, by quarter {[band_count(on, width, height, k / 4.0, (k + 1) / 4.0) for k in range(4)]}")

        # A low view across the terrain: near chunks at level 0, far chunks coarser with LOD selection on.
        cv.set_camera(editor, scene, [0.0, 45.0, 250.0], [0.0, 0.0, -150.0])
        editor.call("set_graphics_preset", {"lod_enabled": False})
        editor.wait_idle()
        full, _, _ = line_mask(shot("far_level0"), viewport)
        full_levels = lod_levels(editor)
        editor.call("set_graphics_preset", {"lod_enabled": True})
        editor.wait_idle()
        editor.call("set_graphics_preset", {"lod_threshold_pixels": lod_threshold * viewport["height"] / EDGES_VIEWPORT_HEIGHT})
        editor.wait_idle()
        levels = lod_levels(editor)
        for _ in range(120):
            if sum(levels[1:]) > 0:
                break
            editor.wait_frames(1)
            levels = lod_levels(editor)
        lod_path = shot("far_lod")
        lod, _, _ = line_mask(lod_path, viewport)
        print(f"  edges: entries per level, LOD off {full_levels}, on {levels}")
        check("edges: with LOD selection on the viewport draws chunks at levels above 0, with it off at level 0 only",
              (sum(levels[1:]) > 0) and (sum(full_levels) > 0) and (sum(full_levels[1:]) == 0), f"off {full_levels}, on {levels}")
        # Which chunk draws which level depends on the noise; the far half is where the coarse levels are.
        far_full, far_lod = band_count(full, width, height, 0.0, 0.5), band_count(lod, width, height, 0.0, 0.5)
        check("edges: the lines follow the drawn level: the far half holds clearly fewer line pixels at the coarser levels",
              (far_full > 0) and (far_lod > 0) and (far_lod <= 0.8 * far_full), f"far half {far_full} at level 0, {far_lod} with LOD")
        quarters_full = [band_count(full, width, height, k / 4.0, (k + 1) / 4.0) for k in range(4)]
        quarters_lod  = [band_count(lod,  width, height, k / 4.0, (k + 1) / 4.0) for k in range(4)]
        check("edges: at the coarser levels the lines still cover the terrain: every quarter with lines at level 0 has lines with LOD",
              any(quarters_full) and all((q_lod >= 0.1 * q_full) for q_full, q_lod in zip(quarters_full, quarters_lod)),
              f"by quarter, level 0 {quarters_full}, with LOD {quarters_lod}")
        check("edges: the near quarter, at the finest levels the view draws, keeps most of its level 0 line pixels",
              (quarters_full[3] > 0) and (quarters_lod[3] >= EDGES_NEAR_QUARTER_MIN_SHARE * quarters_full[3]),
              f"near quarter {quarters_full[3]} at level 0, {quarters_lod[3]} with LOD")
        editor.call("set_graphics_preset", {"lod_enabled": False})
        editor.wait_idle()

        # A stroke with lines on: the rebuilt chunks refer to the shape's list again and the lines follow the surface.
        cv.set_camera(editor, scene, [0.0, 220.0, 40.0], [0.0, 0.0, 0.0])
        before, _, _ = line_mask(shot("down_before_stroke"), viewport)
        stroked = stroke(editor, scene, TERRAIN_NAME, "raise", [[0.0, 0.0], [20.0, 10.0]], radius=30.0, strength=20.0, time_step=0.5)
        after_path = shot("down_after_stroke")
        after, _, _ = line_mask(after_path, viewport)
        chunk_count_after, with_lines_after, list_count_after = counts()
        check("edges: after a stroke the rebuilt chunks still share their shape's list",
              stroked.get("recorded") and (stroked.get("rebuilt_chunks", 0) >= 1) and (chunk_count_after == chunk_count) and
              (with_lines_after == chunk_count_after) and (list_count_after == list_count),
              f"rebuilt {stroked.get('rebuilt_chunks')}, {with_lines_after} of {chunk_count_after} chunks with lines, {list_count_after} lists (before {list_count})")
        changed = len(before ^ after)
        check("edges: after a stroke the lines still draw and follow the raised surface",
              (len(after) >= 0.05 * total) and (changed >= 200), f"{len(after)} line pixels, {changed} changed by the stroke")
        editor.call("undo")
        editor.wait_idle()
        print(f"  edges: images {on_path}, {lod_path}, {after_path}")
    finally:
        editor.call("set_graphics_preset", {"lod_threshold_pixels": lod_threshold})
        restore = {key: bool(find_key(saved, key)) for key in ("polygon_fill", "edge_lines", "corner_points", "polygon_centroids", "solid_wireframe")}
        editor.call("set_viewport_style", dict(restore, line_color=find_key(saved, "line_color"), line_width=find_key(saved, "line_width")))
        restore = {key: bool(find_key(saved_selected, key)) for key in ("polygon_fill", "edge_lines", "corner_points", "polygon_centroids", "solid_wireframe")}
        editor.call("set_viewport_style", dict(restore, style="selected", line_color=find_key(saved_selected, "line_color"), line_width=find_key(saved_selected, "line_width")))
        editor.call("set_gizmo_visibility", {key: bool(gizmo.get(key)) for key in ("translate", "rotate", "scale")})
        editor.call("edit_camera", {"scene_name": scene, "camera_id": camera["id"], "z_near": clip["camera_z_near"], "z_far": clip["camera_z_far"]})
        editor.call("set_graphics_preset", {"lod_enabled": False})
        editor.wait_idle()
    restored = (editor.call("set_viewport_style", {}), editor.call("set_viewport_style", {"style": "selected"}))
    check("edges: the group restores both styles' edge lines, line color and width",
          all((now.get(key) == before.get(key)) for now, before in zip(restored, (saved, saved_selected)) for key in ("edge_lines", "line_color", "line_width")) and
          (restored[0].get("line_color") != EDGE_LINE_COLOR),
          f"not selected {restored[0].get('line_color')} {restored[0].get('line_width')}, selected {restored[1].get('line_color')} {restored[1].get('line_width')}")


def check_edges_log(log_start):
    """The edges group's log: no warning or error. The indexed ribbon variants log no success line at info; a failed
    build logs an error naming its shader, and the lines run_edges sees drawn are drawn by that variant alone."""
    log = pav.read_log()
    warnings = group_warnings(log_start)
    check("edges: the group logs no warning or error", warnings == [], "; ".join(warnings[:3])[:400])
    failed = [line for line in log.splitlines() if (("] [E] [" in line) or ("] [W] [" in line)) and
              (("content_line_ribbon" in line) or ("no valid indexed shader variant" in line))]
    check("edges: the whole run logs no error of the indexed ribbon variants (no failed build, no 'no valid indexed shader variant')",
          (len(log) > 0) and (failed == []), "; ".join(failed[:2])[:300])


# --- save ---------------------------------------------------------------------------------------

def container_of(scene_path):
    return scene_path + ".erhe_terrain"


def store_reply(job):
    return job.get("terrain_store", {})


def read_container(container):
    """{name: (storage id, meta, save)} of the terrain items and {(storage id, (i, j)): (payload, save)} of the region
    items, with the records."""
    items, records = pav.read_store(container)
    terrains = {}
    regions = {}
    for key, (kind, _target, _stamp, meta, payload, info) in items.items():
        save = json.loads(info).get("save") if info else None
        if kind == 10:
            parsed = json.loads(meta)
            terrains[parsed["name"]] = (parsed["storage_id"], parsed, save)
        elif kind == 11:
            parsed = json.loads(meta)
            regions[(parsed["storage_id"], tuple(parsed["region"]))] = (bytes(payload), save)
    return terrains, regions, records


def save_scene(editor, scene, path):
    job = editor.client.save("save_scene", {"scene_name": scene, "path": path})
    if job.get("state") != "done":
        raise RuntimeError(f"save_scene {path} failed: {json.dumps(job)[:400]}")
    return job


def region_set(regions, storage_id, save=None):
    return sorted(region for (owner, region), (_payload, saved) in regions.items() if (owner == storage_id) and ((save is None) or (saved == save)))


def terrain_settings(state):
    return {field: state.get(field) for field in ("name", "storage_id", "position", "sample_spacing", "region_size", "snow_height", "checker_cells", "visible", "regions", "hash")}


def log_problems(log_start):
    return [line for line in pav.read_log()[log_start:].splitlines() if ("] [W] [" in line) or ("] [E] [" in line)]


def last_log_match(log_start, pattern):
    matches = re.findall(pattern, pav.read_log()[log_start:])
    return matches[-1] if matches else None


# The extent and the region borders of TERRAIN_ARGS with a quarter of its samples and chunks: the group loads it 30 times.
SAVE_ARGS = dict(TERRAIN_ARGS, sample_spacing=2.0, region_size=128)


def run_save(editor):
    scene = create_scene(editor)
    log_start = len(pav.read_log())
    created = create_terrain(editor, scene, SAVE_ARGS)
    storage_id = terrain_get(editor, scene).get("storage_id")
    stroke(editor, scene, TERRAIN_NAME, "raise", [[TERRAIN_ORIGIN[0] + 300.0, TERRAIN_ORIGIN[2] + 300.0]], radius=30.0, strength=4.0, time_step=0.5)
    path_a = os.path.join(OUTPUT_DIR, "save_a.glb")
    container_a = container_of(path_a)

    # A never-saved scene: the first save writes its terrain whole.
    save_scene(editor, scene, path_a)
    terrains, regions, records = read_container(container_a)
    all_regions = [(0, 0), (0, 1), (1, 0), (1, 1)]
    check("save: a never-saved scene's first save writes the terrain item and every region",
          (list(terrains) == [TERRAIN_NAME]) and (terrains[TERRAIN_NAME][0] == storage_id) and (region_set(regions, storage_id, 1) == all_regions)
          and (json.loads(records.get("terrain.items", "[]")) != []),
          f"terrains {list(terrains)}, regions {region_set(regions, storage_id)}, records {sorted(records)}")
    document = json.dumps(pav.glb_document(path_a))
    check("save: the glTF file names no terrain and no chunk mesh",
          (TERRAIN_NAME not in document) and ("chunk " not in document) and ("Terrain material" not in document) and ("erhe_terrain" not in document.lower()),
          f"{len(document)} characters")

    # One stroke inside region (0, 0): the next save rewrites that region alone.
    stroke(editor, scene, TERRAIN_NAME, "raise", [[TERRAIN_ORIGIN[0] + 128.0, TERRAIN_ORIGIN[2] + 128.0]], radius=5.0, strength=2.0, time_step=0.5)
    save_scene(editor, scene, path_a)
    terrains, regions, _ = read_container(container_a)
    check("save: a second save after one stroke rewrites only the region the stroke touched",
          (region_set(regions, storage_id, 2) == [(0, 0)]) and (terrains[TERRAIN_NAME][2] == 2) and (region_set(regions, storage_id) == all_regions),
          f"rewritten {region_set(regions, storage_id, 2)}, terrain item save {terrains[TERRAIN_NAME][2]}")
    region_11_saved = regions[(storage_id, (1, 1))][0]

    # Undo and redo across a save: stroke, save, undo, save gives the first content back.
    stroke(editor, scene, TERRAIN_NAME, "lower", [[TERRAIN_ORIGIN[0] + 384.0, TERRAIN_ORIGIN[2] + 384.0]], radius=8.0, strength=3.0, time_step=0.5)
    save_scene(editor, scene, path_a)
    _, regions, _ = read_container(container_a)
    stroked_11 = regions[(storage_id, (1, 1))][0]
    editor.call("undo")
    editor.wait_idle()
    save_scene(editor, scene, path_a)
    _, regions, _ = read_container(container_a)
    check("save: stroke, save, undo, save stores the region's content of the save before the stroke",
          (stroked_11 != region_11_saved) and (regions[(storage_id, (1, 1))][0] == region_11_saved) and (region_set(regions, storage_id, 4) == [(1, 1)]),
          f"rewritten at the last save {region_set(regions, storage_id, 4)}")
    editor.call("redo")
    editor.wait_idle()
    save_scene(editor, scene, path_a)
    _, regions, _ = read_container(container_a)
    check("save: redo and save stores the stroked content again", regions[(storage_id, (1, 1))][0] == stroked_11)

    # Removing a region and saving removes its item; undo of the removal and a save write it back as it was.
    region_10_saved = regions[(storage_id, (1, 0))][0]
    region_call(editor, "terrain_remove_region", scene, [1, 0])
    save_scene(editor, scene, path_a)
    terrains, regions, _ = read_container(container_a)
    check("save: removing a region and saving removes its item",
          (region_set(regions, storage_id) == [(0, 0), (0, 1), (1, 1)]) and (terrains[TERRAIN_NAME][1]["regions"] == [[0, 0], [0, 1], [1, 1]]),
          f"regions {region_set(regions, storage_id)}")
    editor.call("undo")
    editor.wait_idle()
    save_scene(editor, scene, path_a)
    _, regions, _ = read_container(container_a)
    check("save: undo of the region removal and a save store the region with its heights",
          ((storage_id, (1, 0)) in regions) and (regions[(storage_id, (1, 0))][0] == region_10_saved), f"regions {region_set(regions, storage_id)}")

    # A second terrain; deleting it and saving removes its items; undo of the delete and a save write it whole.
    second_args = dict(TERRAIN_ARGS, name="Second Terrain", position=[2000.0, 0.0, 2000.0], region_count=[1, 1], region_size=64)
    second = create_terrain(editor, scene, second_args)
    second_id = editor.call("terrain_get", {"scene_name": scene, "terrain_name": "Second Terrain"}).get("storage_id")
    save_scene(editor, scene, path_a)
    terrains, regions, _ = read_container(container_a)
    second_region = regions.get((second_id, (0, 0)), (None, None))[0]
    check("save: a second terrain is stored beside the first", (sorted(terrains) == sorted([TERRAIN_NAME, "Second Terrain"])) and (second_region is not None),
          f"terrains {sorted(terrains)}")
    editor.call("delete_nodes", {"scene_name": scene, "ids": [second["id"]]})
    editor.wait_idle()
    save_scene(editor, scene, path_a)
    terrains, regions, records = read_container(container_a)
    check("save: deleting a terrain and saving removes its items",
          (list(terrains) == [TERRAIN_NAME]) and (region_set(regions, second_id) == []) and (len(json.loads(records["terrain.items"])) == 1),
          f"terrains {list(terrains)}, its regions {region_set(regions, second_id)}")
    editor.call("undo")
    editor.wait_idle()
    save_scene(editor, scene, path_a)
    terrains, regions, _ = read_container(container_a)
    check("save: undo of the terrain delete and a save store the terrain whole again",
          ("Second Terrain" in terrains) and (regions.get((second_id, (0, 0)), (None, None))[0] == second_region), f"terrains {sorted(terrains)}")

    # A save to a second path writes a complete container there.
    path_b = os.path.join(OUTPUT_DIR, "save_b.glb")
    save_scene(editor, scene, path_b)
    terrains_a, regions_a, _ = read_container(container_a)
    terrains_b, regions_b, _ = read_container(container_of(path_b))
    check("save: a save to a second path writes a complete container there",
          (sorted(terrains_b) == sorted(terrains_a)) and ({key: value[0] for key, value in regions_b.items()} == {key: value[0] for key, value in regions_a.items()}),
          f"{len(regions_b)} regions there, {len(regions_a)} in the first")

    # Close and reopen: the same heights and settings; the reopened terrain is sculptable and pickable.
    editor.call("terrain_set_surface", {"scene_name": scene, "terrain_name": TERRAIN_NAME, "checker_cells": 64})
    editor.wait_idle()
    before = terrain_settings(terrain_get(editor, scene))
    second_before = terrain_settings(editor.call("terrain_get", {"scene_name": scene, "terrain_name": "Second Terrain"}))
    back = store_reply(save_scene(editor, scene, path_a))
    check("save: a save back to the first path after the second writes every region there (the terrains were last stored to the second)",
          (back.get("outcome") == "stored") and (back.get("written_region_count") == 5) and (back.get("terrain_count") == 2), json.dumps(back)[:300])
    check("save: the group logs no warning or error before the reopen", log_problems(log_start) == [], "; ".join(log_problems(log_start)[:3])[:400])
    editor.close(scene)
    log_start = len(pav.read_log())
    reopened = editor.load(path_a)
    after = terrain_settings(terrain_get(editor, reopened))
    second_after = terrain_settings(editor.call("terrain_get", {"scene_name": reopened, "terrain_name": "Second Terrain"}))
    check("save: the terrain item's meta stores the checker cells", read_container(container_a)[0][TERRAIN_NAME][1].get("checker_cells") == 64)
    check("save: close and reopen give the same hash and settings, the non-default checker cells included",
          (after == before) and (second_after == second_before) and (after.get("checker_cells") == 64),
          f"before {json.dumps(before)[:200]}, after {json.dumps(after)[:200]}")
    hit = ray_down(editor, reopened, TERRAIN_ORIGIN[0] + 200.0, TERRAIN_ORIGIN[2] + 60.0)
    expected = height_at(editor, reopened, TERRAIN_ORIGIN[0] + 200.0, TERRAIN_ORIGIN[2] + 60.0).get("height")
    check("save: a ray on the reopened terrain hits a chunk at its height", (hit is not None) and (abs(hit["position"][1] - expected) < 0.001),
          f"hit {hit and hit['position']}, height {expected}")
    stroked = stroke(editor, reopened, TERRAIN_NAME, "raise", [[TERRAIN_ORIGIN[0] + 200.0, TERRAIN_ORIGIN[2] + 60.0]], radius=10.0, strength=2.0, time_step=0.5)
    check("save: the reopened terrain takes a stroke", stroked.get("recorded") and (terrain_get(editor, reopened).get("hash") != after["hash"]), str(stroked)[:200])
    editor.call("undo")
    editor.wait_idle()
    check("save: the reopen logs no warning or error", log_problems(log_start) == [], "; ".join(log_problems(log_start)[:3])[:400])

    # A container written before the checker cells field: its terrain opens with 16.
    path_legacy = os.path.join(OUTPUT_DIR, "legacy_cells.glb")
    shutil.copyfile(path_a, path_legacy)
    edit_terrain_meta(container_a, container_of(path_legacy), TERRAIN_NAME, lambda meta: {k: v for k, v in meta.items() if k != "checker_cells"})
    legacy_meta = read_container(container_of(path_legacy))[0][TERRAIN_NAME][1]
    log_start = len(pav.read_log())
    legacy = editor.load(path_legacy)
    legacy_state = terrain_get_named(editor, legacy, TERRAIN_NAME)
    # A third open scene exhausts the GPU timer slots, which warns outside the terrain.
    terrain_problems = [line for line in log_problems(log_start) if "terrain" in line.lower()]
    check("save: a container whose terrain meta lacks checker_cells opens with 16, no terrain warning or error",
          ("checker_cells" not in legacy_meta) and (legacy_state.get("checker_cells") == 16) and (legacy_state.get("hash") == after["hash"])
          and (terrain_problems == []), f"{legacy_state.get('checker_cells')}; {'; '.join(terrain_problems[:2])[:300]}")
    editor.close(legacy)

    # A scene without terrain makes no container.
    empty = create_scene(editor)
    path_c = os.path.join(OUTPUT_DIR, "save_c.glb")
    save_scene(editor, empty, path_c)
    check("save: a scene without terrain makes no container", os.path.isfile(path_c) and not os.path.exists(container_of(path_c)))
    editor.close(empty)

    # Two scene files of one stem have two containers; a scene without terrains touches neither.
    collide = create_scene(editor)
    create_terrain(editor, collide, dict(TERRAIN_ARGS, name="Collide Terrain", region_count=[1, 1], region_size=64))
    path_glb = os.path.join(OUTPUT_DIR, "col.glb")
    save_scene(editor, collide, path_glb)
    collide_before = read_container(container_of(path_glb))[1]
    empty_y = create_scene(editor)
    reply_y = store_reply(save_scene(editor, empty_y, os.path.join(OUTPUT_DIR, "col.gltf")))
    check("save: col.glb and col.gltf have containers of their own, and the terrain-less one makes none and removes nothing",
          (reply_y.get("outcome") == "nothing_to_store") and not os.path.exists(container_of(os.path.join(OUTPUT_DIR, "col.gltf")))
          and (read_container(container_of(path_glb))[1] == collide_before) and (len(collide_before) == 1), json.dumps(reply_y)[:200])
    editor.close(empty_y)

    # A failed write is reported in the reply; the next save after it writes every region.
    os.chmod(container_of(path_glb), 0o444)
    try:
        stroke(editor, collide, "Collide Terrain", "raise", [[TERRAIN_ORIGIN[0] + 30.0, TERRAIN_ORIGIN[2] + 30.0]], radius=5.0, strength=2.0, time_step=0.5)
        log_start = len(pav.read_log())
        failed = store_reply(save_scene(editor, collide, path_glb))
        errors = [line for line in log_problems(log_start) if "[E]" in line and "Terrain store" in line]
    finally:
        os.chmod(container_of(path_glb), 0o644)
    check("save: a read-only container fails the terrain store; the save_scene reply and an error line say so",
          (failed.get("outcome") == "failed") and bool(failed.get("reason")) and (len(errors) >= 1), json.dumps(failed)[:300])
    retried = store_reply(save_scene(editor, collide, path_glb))
    check("save: the save after a failed store writes the terrain whole", (retried.get("outcome") == "stored") and (retried.get("written_region_count") == 1), json.dumps(retried)[:200])
    editor.close(collide)

    # Containers that are not this scene's, or do not read: the open names them and Save Scene leaves them as they are.
    other_scene = create_scene(editor)
    create_terrain(editor, other_scene, dict(TERRAIN_ARGS, name="Other Terrain", region_count=[1, 1], region_size=64))
    path_other = os.path.join(OUTPUT_DIR, "other.glb")
    save_scene(editor, other_scene, path_other)
    editor.close(other_scene)

    def write_bytes(data):
        return lambda path: open(path, "wb").write(data)

    def drop_record(path, keep):
        shutil.copyfile(container_a, path)
        connection = sqlite3.connect(path)
        try:
            listed = json.loads(connection.execute("SELECT value FROM asset WHERE name = 'terrain.items'").fetchone()[0])
            if keep is None:
                connection.execute("DELETE FROM asset WHERE name = 'terrain.items'")
            else:
                connection.execute("UPDATE asset SET value = ? WHERE name = 'terrain.items'", (json.dumps(listed[:keep]),))
            connection.commit()
        finally:
            connection.close()

    def foreign_tables(path):
        connection = sqlite3.connect(path)
        try:
            connection.execute("CREATE TABLE other (a)")
            connection.commit()
        finally:
            connection.close()

    def region_meta(change, region):
        return lambda path: edit_region_meta(container_a, path, storage_id, region, change)

    cases = (
        # label, make the container, the terrains the open loads, the unread regions of the first terrain
        ("a non-container file", write_bytes(b"this is not an SQLite database, only some text long enough"), [], None),
        ("an SQLite file without the asset tables", foreign_tables, [], None),
        ("a terrain item of another format version", lambda path: tweak_terrain_version(container_a, path), ["Second Terrain"], None),
        ("a terrain item whose sample spacing is not an allowed value",
         lambda path: edit_terrain_meta(container_a, path, TERRAIN_NAME, lambda meta: dict(meta, sample_spacing=1000.0)), ["Second Terrain"], None),
        ("a terrain item whose checker cells are not a power of two",
         lambda path: edit_terrain_meta(container_a, path, TERRAIN_NAME, lambda meta: dict(meta, checker_cells=48)), ["Second Terrain"], None),
        ("a container whose terrain.items record is deleted", lambda path: drop_record(path, None), [TERRAIN_NAME, "Second Terrain"], []),
        ("a container whose terrain.items record lost one key", lambda path: drop_record(path, 1), [TERRAIN_NAME, "Second Terrain"], []),
        ("the container of another scene copied beside the file", lambda path: shutil.copyfile(container_of(path_other), path), [], None),
        ("a region item whose meta names another storage id",
         region_meta(lambda meta: dict(meta, storage_id="0123456789abcdef"), (0, 1)), [TERRAIN_NAME, "Second Terrain"], [[0, 1]]),
        ("a region item whose meta names another region", region_meta(lambda meta: dict(meta, region=[5, 5]), (0, 1)), [TERRAIN_NAME, "Second Terrain"], [[0, 1]]),
        ("a region item whose meta has format version 99", region_meta(lambda meta: dict(meta, format_version=99), (1, 0)), [TERRAIN_NAME, "Second Terrain"], [[1, 0]]),
        ("two region payloads of one size swapped",
         lambda path: swap_region_payloads(container_a, path, storage_id, (0, 0), (1, 1)), [TERRAIN_NAME, "Second Terrain"], [[0, 0], [1, 1]]),
        ("a region payload with one byte changed", lambda path: flip_region_byte(container_a, path, storage_id, (1, 0)), [TERRAIN_NAME, "Second Terrain"], [[1, 0]]),
    )
    fix_path = None
    for index, (label, make, loads, unread_expected) in enumerate(cases):
        path_d = os.path.join(OUTPUT_DIR, f"unread_{index}.glb")
        shutil.copyfile(path_a, path_d)
        make(container_of(path_d))
        with open(container_of(path_d), "rb") as handle:
            original = handle.read()
        log_start = len(pav.read_log())
        unread = editor.load(path_d)
        loaded = [name for name in (TERRAIN_NAME, "Second Terrain") if editor.refusal("terrain_get", {"scene_name": unread, "terrain_name": name}) is None]
        errors = [line for line in log_problems(log_start) if "Terrain container" in line]
        unreadable = None
        unread_regions = None
        if loaded:
            loaded_storage = editor.call("terrain_get", {"scene_name": unread, "terrain_name": loaded[0]}).get("storage", {})
            unreadable = loaded_storage.get("container_unreadable")
            unread_regions = sorted(loaded_storage.get("unread_regions", []))
        check(f"save: {label}: the open loads {loaded or 'no terrain'} and names the problem at error",
              (loaded == loads) and (len(errors) >= 1) and ((not loaded) or bool(unreadable)) and ((unread_expected is None) or (unread_regions == unread_expected)),
              f"errors {errors[:2]}, unread regions {unread_regions}")
        problem = open_problem(editor, unread) or {}
        check(f"save: {label}: list_scenes names the container and the reason",
              (problem.get("container") == os.path.basename(container_of(path_d))) and bool(problem.get("reason")), json.dumps(problem)[:200])
        path_copy = os.path.join(OUTPUT_DIR, f"unread_{index}_copy.glb")
        log_start = len(pav.read_log())
        copy_reply = store_reply(save_scene(editor, unread, path_copy))
        warnings = [line for line in log_problems(log_start) if "is saved without the terrain data of" in line]
        check(f"save: {label}: a save to another path is done, and its reply and one warning name the container that did not read",
              (os.path.basename(container_of(path_d)) in copy_reply.get("not_read_at_open", "")) and (len(warnings) == 1)
              and (copy_reply.get("outcome") == ("stored" if loads else "nothing_to_store")), f"{json.dumps(copy_reply)[:300]}; {warnings[:2]}")
        if not loads:
            # A terrain made in the scene: the store is refused, not skipped for having nothing to store.
            create_terrain(editor, unread, dict(TERRAIN_ARGS, name="Fresh Terrain", region_count=[1, 1], region_size=64))
        replies = [store_reply(save_scene(editor, unread, path_d)) for _ in range(2)]
        with open(container_of(path_d), "rb") as handle:
            kept = handle.read()
        check(f"save: {label}: two Save Scenes refuse the terrain store in the reply and leave the container byte for byte",
              (kept == original) and all(reply.get("outcome") == "refused" for reply in replies), json.dumps(replies)[:300])
        editor.close(unread)
        if unread_expected:
            fix_path = path_d

    # The unreadable mark belongs to the open scene: a reopen after the file is fixed reads it and stores to it.
    shutil.copyfile(container_a, container_of(fix_path))
    log_start = len(pav.read_log())
    fixed = editor.load(fix_path)
    fixed_storage = terrain_get(editor, fixed).get("storage", {})
    fixed_reply = store_reply(save_scene(editor, fixed, fix_path))
    check("save: a reopen after the container is fixed clears the unreadable mark and the save stores",
          (fixed_storage.get("container_unreadable") is None) and (fixed_storage.get("unread_regions") == []) and (fixed_reply.get("outcome") == "stored")
          and (log_problems(log_start) == []), f"{json.dumps(fixed_storage)[:200]}; {json.dumps(fixed_reply)[:200]}; {log_problems(log_start)[:2]}")
    editor.close(fixed)

    # A 0-byte container at the open means no terrains, and no error.
    path_zero = os.path.join(OUTPUT_DIR, "zero.glb")
    shutil.copyfile(path_c, path_zero)
    open(container_of(path_zero), "wb").close()
    log_start = len(pav.read_log())
    zero = editor.load(path_zero)
    zero_reply = store_reply(save_scene(editor, zero, path_zero))
    check("save: a 0-byte container opens as no terrains without an error and a save without terrains leaves it",
          (log_problems(log_start) == []) and (zero_reply.get("outcome") == "nothing_to_store") and (os.path.getsize(container_of(path_zero)) == 0),
          "; ".join(log_problems(log_start)[:2])[:300])
    editor.close(zero)

    # A terrain that loaded without one region says so, and a save to another path reports it stored without it.
    path_part = os.path.join(OUTPUT_DIR, "part.glb")
    shutil.copyfile(path_a, path_part)
    truncate_region(container_a, container_of(path_part), storage_id, (1, 1))
    log_start = len(pav.read_log())
    part = editor.load(path_part)
    part_state = terrain_get(editor, part)
    check("save: a terrain with a truncated region loads its other regions and lists the unread one",
          (part_state.get("region_count") == 3) and (part_state.get("storage", {}).get("unread_regions") == [[1, 1]])
          and bool(part_state.get("storage", {}).get("container_unreadable")), json.dumps(part_state.get("storage"))[:300])
    part_reply = store_reply(save_scene(editor, part, os.path.join(OUTPUT_DIR, "part_copy.glb")))
    check("save: its save to another path is reported as stored without the region",
          (part_reply.get("outcome") == "stored") and any("(1, 1)" in text for text in part_reply.get("incomplete_terrains", [])), json.dumps(part_reply)[:300])
    editor.close(part)

    # Creating a terrain is refused where Save Scene stores none: a USD-backed scene needs a USD build (this tree has none).
    run_save_integrity(editor, path_c, path_other)

    # Timing on 512 x 512 samples in 16 regions (doc/editor/terrain.md has the times of 1024 x 1024): all regions dirty, then one region, then the open.
    timing_log_start = len(pav.read_log())
    timing = create_scene(editor)
    big_args = dict(SAVE_ARGS, name="Big Terrain", region_count=[4, 4])
    create_terrain(editor, timing, big_args)
    path_t = os.path.join(OUTPUT_DIR, "timing.glb")
    log_start = len(pav.read_log())
    first = save_scene(editor, timing, path_t)
    first_store = last_log_match(log_start, r"Terrain store of scene '[^']*': [^\n]*")
    stroke(editor, timing, "Big Terrain", "raise", [[TERRAIN_ORIGIN[0] + 128.0, TERRAIN_ORIGIN[2] + 128.0]], radius=5.0, strength=2.0, time_step=0.5)
    log_start = len(pav.read_log())
    second_save = save_scene(editor, timing, path_t)
    second_store = last_log_match(log_start, r"Terrain store of scene '[^']*': [^\n]*")
    editor.close(timing)
    log_start = len(pav.read_log())
    editor.load(path_t)
    loaded = last_log_match(log_start, r"Terrain store of scene '[^']*': loaded [^\n]*")
    print(f"timing: save all {first.get('save_ms')} ms ({first_store}); save one region {second_save.get('save_ms')} ms ({second_store}); open: {loaded}", flush=True)
    check("save: the timing saves wrote 16 regions, then 1", (first_store is not None) and ("16 regions, 0 surface maps, 0 texture displacement maps, 0 walkability layers and 0 color layers written" in first_store) and (second_store is not None) and ("1 regions, 0 surface maps, 0 texture displacement maps, 0 walkability layers and 0 color layers written" in second_store),
          f"{first_store}; {second_store}")
    check("save: the timing saves and open log no warning or error", log_problems(timing_log_start) == [], "; ".join(log_problems(timing_log_start)[:3])[:400])


def truncate_region(source, destination, storage_id, region):
    shutil.copyfile(source, destination)
    connection = sqlite3.connect(destination)
    try:
        for row_id, meta in connection.execute("SELECT id, meta FROM item WHERE kind = 11").fetchall():
            parsed = json.loads(meta)
            if (parsed.get("storage_id") == storage_id) and (tuple(parsed.get("region")) == tuple(region)):
                connection.execute("UPDATE item_payload SET payload = substr(payload, 1, 100) WHERE id = ?", (row_id,))
                connection.execute("UPDATE item SET payload_size = 100 WHERE id = ?", (row_id,))
        connection.commit()
    finally:
        connection.close()


def tweak_terrain_version(source, destination):
    shutil.copyfile(source, destination)
    connection = sqlite3.connect(destination)
    try:
        rows = connection.execute("SELECT id, meta FROM item WHERE kind = 10").fetchall()
        for row_id, meta in rows:
            parsed = json.loads(meta)
            if parsed.get("name") == TERRAIN_NAME:
                parsed["format_version"] = 99
                connection.execute("UPDATE item SET meta = ? WHERE id = ?", (json.dumps(parsed), row_id))
        connection.commit()
    finally:
        connection.close()


def edit_terrain_meta(source, destination, name, change):
    shutil.copyfile(source, destination)
    connection = sqlite3.connect(destination)
    try:
        for row_id, meta in connection.execute("SELECT id, meta FROM item WHERE kind = 10").fetchall():
            parsed = json.loads(meta)
            if parsed.get("name") == name:
                connection.execute("UPDATE item SET meta = ? WHERE id = ?", (json.dumps(change(parsed)), row_id))
        connection.commit()
    finally:
        connection.close()


def region_rows(connection, storage_id):
    """{(i, j): (row id, meta)} of a terrain's region items."""
    rows = {}
    for row_id, meta in connection.execute("SELECT id, meta FROM item WHERE kind = 11").fetchall():
        parsed = json.loads(meta)
        if parsed.get("storage_id") == storage_id:
            rows[tuple(parsed["region"])] = (row_id, parsed)
    return rows


def edit_region_meta(source, destination, storage_id, region, change):
    shutil.copyfile(source, destination)
    connection = sqlite3.connect(destination)
    try:
        row_id, parsed = region_rows(connection, storage_id)[tuple(region)]
        connection.execute("UPDATE item SET meta = ? WHERE id = ?", (json.dumps(change(parsed)), row_id))
        connection.commit()
    finally:
        connection.close()


def swap_region_payloads(source, destination, storage_id, first, second):
    shutil.copyfile(source, destination)
    connection = sqlite3.connect(destination)
    try:
        rows = region_rows(connection, storage_id)
        first_id, second_id = rows[tuple(first)][0], rows[tuple(second)][0]
        first_payload = connection.execute("SELECT payload FROM item_payload WHERE id = ?", (first_id,)).fetchone()[0]
        second_payload = connection.execute("SELECT payload FROM item_payload WHERE id = ?", (second_id,)).fetchone()[0]
        if (len(first_payload) != len(second_payload)) or (first_payload == second_payload):
            raise RuntimeError("the swapped payloads must differ and have one size")
        connection.execute("UPDATE item_payload SET payload = ? WHERE id = ?", (second_payload, first_id))
        connection.execute("UPDATE item_payload SET payload = ? WHERE id = ?", (first_payload, second_id))
        connection.commit()
    finally:
        connection.close()


def flip_region_byte(source, destination, storage_id, region):
    """One bit of a height in the middle of the payload: the heights stay finite and the size stays."""
    shutil.copyfile(source, destination)
    connection = sqlite3.connect(destination)
    try:
        row_id = region_rows(connection, storage_id)[tuple(region)][0]
        payload = bytearray(connection.execute("SELECT payload FROM item_payload WHERE id = ?", (row_id,)).fetchone()[0])
        payload[(len(payload) // 2) & ~3] ^= 0x01
        connection.execute("UPDATE item_payload SET payload = ? WHERE id = ?", (bytes(payload), row_id))
        connection.commit()
    finally:
        connection.close()


def open_problem(editor, scene):
    return next(entry for entry in editor.call("list_scenes")["scenes"] if entry["name"] == scene).get("terrain_open_problem")


def leave_hot_journal(source, destination):
    """destination and destination-journal as a writer killed inside its transaction leaves them: copied while an
    uncommitted transaction has spilled pages into the file (a small page cache makes it spill)."""
    work = destination + ".writer"
    shutil.copyfile(source, work)
    connection = sqlite3.connect(work, isolation_level=None)
    try:
        connection.execute("PRAGMA cache_size = 1")
        connection.execute("BEGIN IMMEDIATE")
        connection.execute("UPDATE item_payload SET payload = zeroblob(length(payload))")
        connection.execute("DELETE FROM asset WHERE name = 'terrain.scene_id'")
        with open(source, "rb") as handle:
            committed = handle.read()
        with open(work, "rb") as handle:
            spilled = handle.read() != committed
        shutil.copyfile(work, destination)
        shutil.copyfile(work + "-journal", destination + "-journal")
        connection.execute("ROLLBACK")
    finally:
        connection.close()
    os.remove(work)
    return spilled


def wal_mode(path):
    connection = sqlite3.connect(path)
    try:
        mode = connection.execute("PRAGMA journal_mode = WAL").fetchone()[0]
    finally:
        connection.close()
    return mode == "wal"


def schema_only(source, destination):
    """The file a first save leaves when it dies before its commit: the asset tables, no terrain item, no scene id."""
    shutil.copyfile(source, destination)
    connection = sqlite3.connect(destination)
    try:
        connection.execute("DELETE FROM item_payload")
        connection.execute("DELETE FROM item")
        connection.execute("DELETE FROM asset WHERE name LIKE 'terrain.%'")
        connection.commit()
    finally:
        connection.close()


def file_bytes(path):
    with open(path, "rb") as handle:
        return handle.read()


def error_lines(log_start):
    return [line for line in log_problems(log_start) if "] [E] [" in line]


REGION_00_POINT = [TERRAIN_ORIGIN[0] + 128.0, TERRAIN_ORIGIN[2] + 128.0]
REGION_10_POINT = [TERRAIN_ORIGIN[0] + 384.0, TERRAIN_ORIGIN[2] + 128.0]


def terrain_hash(editor, scene):
    return terrain_get(editor, scene).get("hash")


def raise_at(editor, scene, point):
    stroke(editor, scene, TERRAIN_NAME, "raise", [point], radius=6.0, strength=3.0, time_step=0.5)


def reopened_hash(editor, path):
    scene = editor.load(path)
    value = terrain_hash(editor, scene)
    editor.close(scene)
    return value


def run_save_integrity(editor, path_c, path_other):
    """The container changed under an open scene, the hot journal, the schema-only file, the write-phase refusals,
    a refusal that leaves a WAL-mode file as it is, a scene whose terrains all left, and the prepared run."""
    # Two open scenes on one file: the second store of the first scene finds another scene's token and writes whole.
    path_two = os.path.join(OUTPUT_DIR, "two.glb")
    first = create_scene(editor)
    create_terrain(editor, first, SAVE_ARGS)
    save_scene(editor, first, path_two)
    second = editor.load(path_two)
    raise_at(editor, second, REGION_00_POINT)
    save_scene(editor, second, path_two)
    raise_at(editor, first, REGION_10_POINT)
    first_reply = store_reply(save_scene(editor, first, path_two))
    first_hash, second_hash = terrain_hash(editor, first), terrain_hash(editor, second)
    editor.close(second)
    editor.close(first)
    two_hash = reopened_hash(editor, path_two)
    check("save: two open scenes of one file: the later save writes whole and the reopen gives that scene's hash",
          (first_reply.get("outcome") == "stored") and (first_reply.get("written_region_count") == 4) and (two_hash == first_hash) and (first_hash != second_hash),
          f"reply {json.dumps(first_reply)[:200]}, reopened {two_hash}, first {first_hash}, second {second_hash}")

    # The container replaced under the open scene (a backup restored): the next save writes whole.
    path_restore = os.path.join(OUTPUT_DIR, "restore.glb")
    restore = create_scene(editor)
    create_terrain(editor, restore, SAVE_ARGS)
    save_scene(editor, restore, path_restore)
    backup = container_of(path_restore) + ".backup"
    shutil.copyfile(container_of(path_restore), backup)
    raise_at(editor, restore, REGION_00_POINT)
    incremental = store_reply(save_scene(editor, restore, path_restore))
    shutil.copyfile(backup, container_of(path_restore))
    raise_at(editor, restore, REGION_10_POINT)
    restored_reply = store_reply(save_scene(editor, restore, path_restore))
    restore_hash = terrain_hash(editor, restore)
    editor.close(restore)
    check("save: a container replaced under the open scene is written whole and reopens with both strokes",
          (incremental.get("written_region_count") == 1) and (restored_reply.get("written_region_count") == 4) and (reopened_hash(editor, path_restore) == restore_hash),
          f"incremental {json.dumps(incremental)[:120]}, after the restore {json.dumps(restored_reply)[:160]}")

    # A hot journal: the open rolls it back to the last commit (warned, naming the file) and loads the terrain.
    path_hot = os.path.join(OUTPUT_DIR, "hot.glb")
    shutil.copyfile(path_restore, path_hot)
    spilled = leave_hot_journal(container_of(path_restore), container_of(path_hot))
    log_start = len(pav.read_log())
    hot = editor.load(path_hot)
    hot_state = terrain_get(editor, hot)
    warnings = log_problems(log_start)
    check("save: a container with a hot journal is rolled back at the open: the terrain loads with its committed hash, the journal is gone",
          spilled and (hot_state.get("hash") == restore_hash) and (hot_state.get("storage", {}).get("container_unreadable") is None)
          and not os.path.exists(container_of(path_hot) + "-journal")
          and (len(warnings) == 1) and ("[W]" in warnings[0]) and (container_of(path_hot) in warnings[0]),
          f"spilled {spilled}, hash {hot_state.get('hash')}, lines {warnings[:3]}")
    hot_reply = store_reply(save_scene(editor, hot, path_hot))
    check("save: the rolled-back container stores", hot_reply.get("outcome") == "stored", json.dumps(hot_reply)[:200])
    editor.close(hot)

    # Windows deletes no file that a program holds open: the rollback fails, and no save touches the container and its journal.
    if os.name == "nt":
        path_held = os.path.join(OUTPUT_DIR, "held.glb")
        shutil.copyfile(path_restore, path_held)
        leave_hot_journal(container_of(path_restore), container_of(path_held))
        with open(container_of(path_held) + "-journal", "rb"):
            held = editor.load(path_held)
        # The failed rollback has written the committed pages into the container: the bytes to keep are those after the open.
        kept = (file_bytes(container_of(path_held)), file_bytes(container_of(path_held) + "-journal"))
        problem = open_problem(editor, held) or {}
        check("save: a hot journal that cannot be deleted: the scene opens without its terrains, and the reason has the SQLite code and says to keep the journal",
              ("SQLite code 2570" in problem.get("reason", "")) and ("held.glb.erhe_terrain-journal" in problem.get("reason", "")), json.dumps(problem)[:300])
        empty_reply = store_reply(save_scene(editor, held, path_held))
        create_terrain(editor, held, dict(TERRAIN_ARGS, name="Fresh Terrain", region_count=[1, 1], region_size=64))
        fresh_reply = store_reply(save_scene(editor, held, path_held))
        check("save: Save Scene without a terrain and with a new one leaves that container and its journal byte for byte",
              (kept == (file_bytes(container_of(path_held)), file_bytes(container_of(path_held) + "-journal")))
              and (empty_reply.get("outcome") == "nothing_to_store") and (fresh_reply.get("outcome") == "refused"),
              f"{json.dumps(empty_reply)[:150]}; {json.dumps(fresh_reply)[:200]}")
        editor.close(held)
        check("save: the next open rolls the container back and loads the terrain with its committed hash",
              (reopened_hash(editor, path_held) == restore_hash) and not os.path.exists(container_of(path_held) + "-journal"))

    # A finished journal (empty, or a zeroed header as a persisting journal mode leaves it) is not hot: no warning.
    for label, journal_bytes in (("empty", b""), ("zeroed", bytes(512))):
        path_cold = os.path.join(OUTPUT_DIR, f"cold_{label}.glb")
        shutil.copyfile(path_restore, path_cold)
        shutil.copyfile(container_of(path_restore), container_of(path_cold))
        with open(container_of(path_cold) + "-journal", "wb") as handle:
            handle.write(journal_bytes)
        log_start = len(pav.read_log())
        cold = editor.load(path_cold)
        cold_state = terrain_get(editor, cold)
        cold_problems = log_problems(log_start)
        check(f"save: {'an' if label == 'empty' else 'a'} {label} journal beside the container is not hot: no warning, the terrain loads with its hash",
              (cold_state.get("hash") == restore_hash) and (cold_problems == []), f"hash {cold_state.get('hash')}, lines {cold_problems[:3]}")
        editor.close(cold)

    # The asset tables alone, no scene id, no item: no terrains and no error; a terrain made then is stored.
    path_schema = os.path.join(OUTPUT_DIR, "schema.glb")
    shutil.copyfile(path_c, path_schema)
    schema_only(container_of(path_restore), container_of(path_schema))
    log_start = len(pav.read_log())
    schema = editor.load(path_schema)
    schema_problems = log_problems(log_start)
    no_terrain = editor.refusal("terrain_get", {"scene_name": schema, "terrain_name": TERRAIN_NAME}) is not None
    create_terrain(editor, schema, SAVE_ARGS)
    schema_reply = store_reply(save_scene(editor, schema, path_schema))
    check("save: a container of the asset tables alone opens as no terrains without an error, and a terrain made then is stored whole",
          no_terrain and (schema_problems == []) and (schema_reply.get("outcome") == "stored") and (schema_reply.get("written_region_count") == 4),
          f"{schema_problems[:2]}; {json.dumps(schema_reply)[:200]}")
    editor.close(schema)

    # Write-phase refusals: a first save to a path whose container is another scene's, as it is and in WAL mode.
    keeper = editor.load(path_restore)
    for label, convert in (("", None), (" in WAL mode", wal_mode)):
        path_foreign = os.path.join(OUTPUT_DIR, f"foreign{len(label)}.glb")
        shutil.copyfile(container_of(path_other), container_of(path_foreign))
        converted = (convert is None) or convert(container_of(path_foreign))
        original = file_bytes(container_of(path_foreign))
        log_start = len(pav.read_log())
        reply = store_reply(save_scene(editor, keeper, path_foreign))
        errors = error_lines(log_start)
        # A read-only open of a WAL-mode file leaves an empty -wal and a -shm beside it (doc/erhe/asset_store.md).
        side_files = [suffix for suffix in ("-wal", "-shm", "-journal") if os.path.exists(container_of(path_foreign) + suffix)]
        expected_side_files = [] if convert is None else ["-wal", "-shm"]
        empty_wal = (convert is None) or (os.path.getsize(container_of(path_foreign) + "-wal") == 0)
        check(f"save: a first save onto another scene's container{label} is refused with one error line carrying the reason, the file byte for byte",
              converted and (reply.get("outcome") == "refused") and ("another scene" in reply.get("reason", "")) and (file_bytes(container_of(path_foreign)) == original)
              and (side_files == expected_side_files) and empty_wal and (len(errors) == 1) and (reply.get("reason", "") in errors[0]),
              f"{json.dumps(reply)[:200]}; errors {errors[:3]}; side files {side_files}")

    # An older container of the same scene that holds a terrain the scene no longer knows: Save As onto it is refused.
    third = create_terrain(editor, keeper, dict(TERRAIN_ARGS, name="Third Terrain", position=[3000.0, 0.0, 3000.0], region_count=[1, 1], region_size=64))
    save_scene(editor, keeper, path_restore)
    path_older = os.path.join(OUTPUT_DIR, "older.glb")
    shutil.copyfile(path_restore, path_older)
    shutil.copyfile(container_of(path_restore), container_of(path_older))
    editor.call("delete_nodes", {"scene_name": keeper, "ids": [third["id"]]})
    editor.wait_idle()
    save_scene(editor, keeper, path_restore)
    editor.close(keeper)
    keeper = editor.load(path_restore)
    original = file_bytes(container_of(path_older))
    older_reply = store_reply(save_scene(editor, keeper, path_older))
    check("save: Save As onto an older container of the scene holding a terrain the reopened scene does not know is refused, the file byte for byte",
          (older_reply.get("outcome") == "refused") and ("did not load or store" in older_reply.get("reason", "")) and (file_bytes(container_of(path_older)) == original),
          json.dumps(older_reply)[:300])
    editor.close(keeper)

    # Every terrain deleted: the container keeps an empty list, reopens clean and stores a terrain made later.
    path_gone = os.path.join(OUTPUT_DIR, "gone.glb")
    gone = create_scene(editor)
    made = create_terrain(editor, gone, SAVE_ARGS)
    save_scene(editor, gone, path_gone)
    editor.call("delete_nodes", {"scene_name": gone, "ids": [made["id"]]})
    editor.wait_idle()
    gone_reply = store_reply(save_scene(editor, gone, path_gone))
    terrains, regions, records = read_container(container_of(path_gone))
    editor.close(gone)
    log_start = len(pav.read_log())
    gone = editor.load(path_gone)
    gone_problems = log_problems(log_start)
    create_terrain(editor, gone, SAVE_ARGS)
    again = store_reply(save_scene(editor, gone, path_gone))
    check("save: a save after every terrain is deleted leaves an empty terrain.items; the reopen is clean and a new terrain stores",
          (gone_reply.get("outcome") == "stored") and (gone_reply.get("removed_item_count") == 5) and (terrains == {}) and (regions == {})
          and (json.loads(records.get("terrain.items", "null")) == []) and (gone_problems == []) and (again.get("outcome") == "stored") and (again.get("written_region_count") == 4),
          f"{json.dumps(gone_reply)[:160]}; records {sorted(records)}; {gone_problems[:2]}; {json.dumps(again)[:160]}")
    editor.close(gone)

    # A prepared run stores no terrain, so terrain_create is refused there.
    path_prepared = os.path.join(OUTPUT_DIR, "prep.glb")
    shutil.copyfile(path_c, path_prepared)
    prepared_source = editor.load(path_prepared)
    status = editor.export(prepared_source)
    editor.close(prepared_source)
    away = os.path.join(OUTPUT_DIR, "away")
    os.makedirs(away, exist_ok=True)
    shutil.move(path_prepared, os.path.join(away, "prep.glb"))
    run = editor.load(os.path.join(OUTPUT_DIR, "prep.pc.erhe_prepared"))
    refusal = editor.refusal("terrain_create", dict(TERRAIN_ARGS, scene_name=run))
    check("save: terrain_create is refused in a prepared run", (status.get("state") == "done") and (refusal is not None) and ("prepared run" in refusal),
          f"export {status.get('state')}, scene {run}, refusal {(refusal or '')[:160]}")
    editor.close(run)


# --- undo ---------------------------------------------------------------------------------------

def wait_kit_thumbnails(editor):
    deadline = time.monotonic() + 300.0
    while time.monotonic() < deadline:
        editor.wait_frames(5)
        if editor.call("get_executor_status").get("background_idle") and (sum(editor.call("level_get_kit_thumbnails").get(key, 0) for key in ("queued_count", "building_count")) == 0):
            return
    raise RuntimeError("the Level Kit thumbnails did not finish")


def settle_viewport_hover(editor, scene):
    """The first hover of a scene's viewport starts the Level Kit window's thumbnails for that scene; they are built
    before a group's log scan starts, so the scan reads the group's own lines."""
    viewport = isolate_viewport(editor.call, scene_name=scene)
    editor.call("mouse_wheel", {"x": viewport["x"] + viewport["width"] * 0.5, "y": viewport["y"] + viewport["height"] * 0.5, "dy": 0.0})
    deadline = time.monotonic() + 300.0
    while time.monotonic() < deadline:
        editor.wait_frames(5)
        if editor.call("get_executor_status").get("background_idle") and (sum(editor.call("level_get_kit_thumbnails").get(key, 0) for key in ("queued_count", "building_count")) == 0):
            return
    raise RuntimeError("the background work after the first viewport hover did not finish")


def run_undo(editor, scene):
    ensure_sculpt_terrain(editor, scene)
    hash_a = terrain_get_named(editor, scene, SCULPT_NAME).get("hash")
    depth = len(undo_entries(editor))
    points = [sculpt_world(10.0 + 2.5 * i, 96.0) for i in range(40)]
    first = stroke(editor, scene, SCULPT_NAME, "raise", points, radius=5.0, strength=2.0, time_step=1.0 / 60.0)
    hash_b = first.get("hash")
    entries = undo_entries(editor)
    check("undo: a raise stroke of 40 dabs changes the hash and is one undo entry",
          (first.get("dab_count") == 40) and first.get("recorded") and (hash_b != hash_a) and (len(entries) == depth + 1)
          and ("Terrain stroke raise" in entries[-1].get("description", "")), entries[-1].get("description", "")[:160] if entries else "")
    # The dabs run with nothing drawn between them: the two chunks they dirty (row 1, columns 0 and 1) are rebuilt once.
    check("undo: the MCP stroke rebuilds the chunks it dirtied once each, after its last dab",
          first.get("rebuilt_chunks") == 2, f"rebuilt_chunks {first.get('rebuilt_chunks')}")
    editor.call("undo")
    editor.wait_idle()
    check("undo: one undo restores the hash from before the stroke", terrain_get_named(editor, scene, SCULPT_NAME).get("hash") == hash_a)
    editor.call("redo")
    editor.wait_idle()
    check("undo: redo restores the hash after the stroke", terrain_get_named(editor, scene, SCULPT_NAME).get("hash") == hash_b)
    check_kept_range_named(editor, scene, SCULPT_NAME, "after the redo")

    second = stroke(editor, scene, SCULPT_NAME, "lower", [sculpt_world(30.0 + 3.0 * i, 100.0) for i in range(10)], radius=8.0, strength=4.0, time_step=1.0 / 60.0)
    entries = undo_entries(editor)
    check("undo: a second stroke is a second undo entry",
          second.get("recorded") and (len(entries) == depth + 2) and all("Terrain stroke" in e.get("description", "") for e in entries[-2:]),
          "; ".join(e.get("description", "")[:80] for e in entries[-2:]))
    editor.call("undo")
    editor.wait_idle()
    check("undo: undo of the second stroke gives the hash after the first", terrain_get_named(editor, scene, SCULPT_NAME).get("hash") == hash_b)
    editor.call("undo")
    editor.wait_idle()
    check("undo: undo of the first stroke gives the hash from before both", terrain_get_named(editor, scene, SCULPT_NAME).get("hash") == hash_a)
    check_kept_range_named(editor, scene, SCULPT_NAME, "after both undos")


# --- place --------------------------------------------------------------------------------------

PLACE_NAME   = "Place Terrain"
# One region of 64 x 64 samples at 1 m, flat at 3.5 m: x and z -32 .. 31 m. The editor grid at y = 0 lies under it,
# so a ray that reaches the grid has passed the terrain.
PLACE_ORIGIN = [-32.0, 0.0, -32.0]
PLACE_HEIGHT = 3.5
PLACE_ARGS   = {"name": PLACE_NAME, "position": PLACE_ORIGIN, "sample_spacing": 1.0, "region_size": 64, "region_min": [0, 0],
                "region_count": [1, 1], "fill": {"kind": "flat", "height": PLACE_HEIGHT}}
# A second terrain flat at 0, on the editor grid's plane: x 44 .. 107 m, z -16 .. 47 m.
ZERO_NAME    = "Place Terrain Zero"
ZERO_ARGS    = {"name": ZERO_NAME, "position": [44.0, 0.0, -16.0], "sample_spacing": 1.0, "region_size": 64, "region_min": [0, 0],
                "region_count": [1, 1], "fill": {"kind": "flat", "height": 0.0}}
# The grid between the two terrains: a drag passes it before it reaches a terrain.
GRID_POINT   = [37.55, 0.0, 0.35]
# The raised plateau: a raise of 4 m with a hard core of radius 9 m (radius 12, falloff 0.25).
PLATEAU      = [10.0, 10.0]
PLATEAU_RISE = 4.0


def run_place(editor):
    """A Level Kit shape row dragged from the Level Kit window over a terrain previews and lands on the terrain surface
    (doc/editor/terrain.md "Chunks", doc/editor/level_tools.md "Dragging a kit item"): on flat ground above the editor
    grid, on a sculpted plateau and on a terrain in the grid's plane, each also after the drag crossed the grid; the
    drive is the one of level_tools_verify.py --only-kit-drag."""
    import level_tools_verify as ltv  # noqa: E402 - the Level Kit window and placement preview helpers
    import curve_verify as cv  # noqa: E402 - frames the camera from the viewport's real size
    scene = create_scene(editor)
    for arguments in (PLACE_ARGS, ZERO_ARGS):
        editor.call("terrain_create", dict(arguments, scene_name=scene))
        editor.wait_idle()
    # Level 0 everywhere: a coarser level draws the plateau's side on fewer vertices than the sampled points.
    editor.call("set_graphics_preset", {"lod_enabled": False})
    editor.wait_idle()
    raised = editor.call("terrain_stroke", {"scene_name": scene, "terrain_name": PLACE_NAME, "operation": "raise", "points": [PLATEAU],
                                           "radius": 12.0, "strength": PLATEAU_RISE, "falloff": 0.25, "time_step": 1.0})
    editor.wait_idle()
    plateau_height = named_height(editor, scene, PLACE_NAME, PLATEAU[0], PLATEAU[1])
    check("place: the flat terrain stands at 3.5 m, the stroke raised a plateau 4 m above it, the second terrain is at 0 m",
          raised.get("recorded") and (named_height(editor, scene, PLACE_NAME, -15.0, -12.0) == PLACE_HEIGHT)
          and (plateau_height is not None) and (abs(plateau_height - (PLACE_HEIGHT + PLATEAU_RISE)) < 1.0e-4)
          and (named_height(editor, scene, ZERO_NAME, 60.0, 0.0) == 0.0)
          and (named_height(editor, scene, PLACE_NAME, GRID_POINT[0], GRID_POINT[2]) is None)
          and (named_height(editor, scene, ZERO_NAME, GRID_POINT[0], GRID_POINT[2]) is None), f"plateau {plateau_height}")

    viewport = cv.frame_camera(editor, scene, [20.0, 40.0, 45.0], [20.0, 0.0, 0.0],
                               [[x, 0.0, z] for x in (-16.0, 64.0) for z in (-14.0, 14.0)])
    ltv.hover(editor, viewport, [0.0, PLACE_HEIGHT, 0.0])  # the Level Kit window acts on the last hovered viewport
    check("place setup: the Level Kit window is open", ltv.open_window(editor, ltv.WINDOW), "")
    # Opening the window builds its row thumbnails, whose apply can log a frame-time warning: the scan starts after them.
    wait_kit_thumbnails(editor)
    log_start = len(pav.read_log())
    saved_checks = {label: ltv.is_checked(editor, label) for label in ("Snap To Module", "Snap To Surface", "Orient To Surface", "Place As Layout")}
    saved_distance = editor.call("get_surface_snap_settings", {}).get("connector_snap_distance", 0.0)
    try:
        settings_ok = (ltv.set_checkbox(editor, "Snap To Module", True) and ltv.set_checkbox(editor, "Snap To Surface", True)
                       and ltv.set_checkbox(editor, "Orient To Surface", False) and ltv.set_checkbox(editor, "Place As Layout", False))
        editor.call("set_surface_snap_settings", {"connector_snap_distance": 0.0})
        check("place setup: module and surface snap on, orient and Place As Layout off", settings_ok, "")

        def pixel(point):
            x, y = ltv.window_point(viewport, point)
            return float(round(x)), float(round(y))

        def held_at(point):
            return ltv.wait_preview(editor, lambda r: ltv.close(r.get("hover_position") or [99, 99, 99], point, 0.15)
                                    and ((r.get("kit_item_drag") or {}).get("visible") is True))

        def drag_block(label, terrain, aim, via=None, slope=False):
            """Drags the Block row to the aimed point (through the via point first), reads the preview while held, releases;
            checks the preview and the placed piece against terrain_get_height and returns the shown position."""
            known = {p["id"] for p in ltv.pieces(editor, scene)}
            depth = undo_depth(editor)
            rect = ltv.item_rect(editor, ltv.WINDOW, "Block")
            first = via if via is not None else aim
            editor.call("mouse_drag", {"from": [rect["center_x"], rect["center_y"]], "to": list(pixel(first)), "frames": 12, "hold": True})
            crossed = None
            if via is not None:
                crossed = (held_at(via).get("kit_item_drag") or {}).get("position")
                x, y = pixel(aim)
                editor.call("mouse_wheel", {"x": x, "y": y, "dy": 0.0})
            held = held_at(aim)
            drag = held.get("kit_item_drag") or {}
            editor.call("mouse_release", {})
            editor.wait_idle()
            added = ltv.new_pieces(editor, scene, known)
            placed = added[0] if len(added) == 1 else {}
            position = drag.get("position") or [99.0, 99.0, 99.0]
            ground = named_height(editor, scene, terrain, position[0], position[2])
            hover = held.get("hover_position") or [99.0, 99.0, 99.0]  # the aim, moved to the center of its pixel
            if slope:
                # On a slope the base is offset along the surface normal: the shown position is bounded by the block's size.
                aabb = drag.get("world_aabb") or {}
                size = max((aabb.get("max", [0, 0, 0])[i] - aabb.get("min", [0, 0, 0])[i]) for i in range(3)) if aabb else 0.0
                check(f"place: dragging the Block row over {label} shows the preview with a surface found, its position within the "
                      f"block's size of the pointer's surface point",
                      bool(drag.get("visible")) and (drag.get("surface_found") is True) and (0.0 < size < 10.0)
                      and (math.dist(position, hover) <= size),
                      f"hover {hover}, shown {position}, size {size}, surface_found {drag.get('surface_found')}")
            else:
                check(f"place: dragging the Block row over {label} previews it on the terrain surface under the pointer: its base at "
                      f"terrain_get_height under its position within 1 mm, x and z the pointer's rounded to the module",
                      bool(drag.get("visible")) and drag.get("surface_found") and (ground is not None)
                      and (abs(position[1] - ground) <= 1.0e-3) and (abs(drag.get("world_aabb", {}).get("min", [0, 99, 0])[1] - ground) <= 1.0e-3)
                      and all((abs(hover[i] - aim[i]) <= 0.15) and (abs(position[i] - round(hover[i])) < 1.0e-4) for i in (0, 2)),
                      f"crossed the grid at {crossed}, hover {held.get('hover_position')}, shown {position} {drag.get('world_aabb')}, ground {ground}")
            check(f"place: the release over {label} places one block at the shown pose, one undo entry",
                  (len(added) == 1) and (placed.get("shape") == "basic.block") and ltv.close(placed.get("position", [9, 9, 9]), position, 1.0e-5)
                  and (undo_depth(editor) == depth + 1),
                  f"added {[(p.get('shape'), p.get('position')) for p in added]}, depth {depth} -> {undo_depth(editor)}")
            return position

        flat = drag_block("the flat terrain 3.5 m above the grid", PLACE_NAME, [-10.3, PLACE_HEIGHT, -7.8])
        check("place: the flat terrain's block stands at 3.5 m, not on the grid at 0", abs(flat[1] - PLACE_HEIGHT) <= 1.0e-3, str(flat))
        top = drag_block("the sculpted plateau", PLACE_NAME, [PLATEAU[0] + 0.3, PLACE_HEIGHT + PLATEAU_RISE, PLATEAU[1] - 0.4])
        check("place: the plateau's block stands at the raised height", abs(top[1] - (PLACE_HEIGHT + PLATEAU_RISE)) <= 1.0e-3, str(top))
        # The plateau's falloff band (9 .. 12 m from its centre) slopes.
        slope_x, slope_z = PLATEAU[0] + 10.3, PLATEAU[1] + 0.2
        slope_y = named_height(editor, scene, PLACE_NAME, slope_x, slope_z)
        slope_normal = height_at_named_normal(editor, scene, PLACE_NAME, slope_x, slope_z)
        check("place setup: the aimed point lies on a slope of the plateau",
              (slope_y is not None) and (PLACE_HEIGHT + 0.5 < slope_y < PLACE_HEIGHT + PLATEAU_RISE - 0.5) and (slope_normal is not None) and (slope_normal[1] < 0.95),
              f"height {slope_y}, normal {slope_normal}")
        drag_block("a slope of the plateau", PLACE_NAME, [slope_x, slope_y if slope_y is not None else PLACE_HEIGHT, slope_z], slope=True)
        drag_block("the flat terrain after crossing the grid", PLACE_NAME, [24.4, PLACE_HEIGHT, -10.3], via=GRID_POINT)
        drag_block("the plateau after crossing the grid", PLACE_NAME, [PLATEAU[0] - 0.6, PLACE_HEIGHT + PLATEAU_RISE, PLATEAU[1] + 1.4], via=GRID_POINT)
        drag_block("the terrain in the grid's plane after crossing the grid", ZERO_NAME, [60.3, 0.0, -3.4], via=GRID_POINT)
    finally:
        editor.call("set_surface_snap_settings", {"connector_snap_distance": saved_distance})
        for label, value in saved_checks.items():
            ltv.set_checkbox(editor, label, value)
    run_place_brush(editor, scene, viewport)
    run_place_snap_off(editor, scene, viewport)
    run_place_foliage(editor, scene)  # closes the scene
    # Two warnings of other subsystems: a kit item drag's preview material (R5.2b) and the hovered view's Hotbar quad
    # material in the glTF export.
    unrelated = "Material 'Kit Stone' on mesh 'brush-Block' entered scene"
    warnings = [line for line in group_warnings(log_start) if unrelated not in line]
    check("place: the group logs no warning or error besides the unrelated one", warnings == [], "; ".join(warnings[:3])[:400])


def terrain_ray_down(editor, scene, name, x, z):
    reply = editor.call("terrain_raycast", {"scene_name": scene, "terrain_name": name, "origin": [x, 500.0, z], "direction": [0.0, -1.0, 0.0]})
    return reply if reply.get("hit") else None


def root_child_ids(editor, scene):
    nodes = editor.call("get_scene_nodes", {"scene_name": scene})["nodes"]
    return nodes, {n["id"] for n in nodes if n.get("parent") == "root"}


def run_place_brush(editor, scene, viewport):
    """A palette brush (the Brush tool outside kit mode) over a terrain previews and lands on the surface under the pointer,
    turned by the surface normal: the hovered point is on the terrain and the brush's centre lies along the triangle's
    normal from it (doc/editor/terrain.md "Content on the terrain", doc/editor/brushes.md)."""
    import level_tools_verify as ltv  # noqa: E402
    editor.call("set_active_tool", {"tool": "brush"})
    brushes = editor.call("get_scene_brushes", {"scene_name": scene}).get("brushes", [])
    cube = next((b for b in brushes if b.get("name", "").lower() == "cube"), None)
    check("place brush setup: the scene's content library has the cube brush", cube is not None, json.dumps([b.get("name") for b in brushes])[:200])
    if cube is None:
        return
    editor.call("set_tool_asset", {"tool": "brush", "scene_name": scene, "name": cube["name"]})
    editor.wait_idle()
    insert_button = ltv.binding_input(editor, "Brush_tool.insert", "mouse_button")
    slope_x, slope_z = PLATEAU[0] + math.sqrt(10.3 * 10.3 - 3.6 * 3.6), PLATEAU[1] + 3.6
    slope_y = named_height(editor, scene, PLACE_NAME, slope_x, slope_z)
    aims = (("the flat terrain", [27.0, PLACE_HEIGHT, -4.0], False),
            ("the plateau's top", [7.2, PLACE_HEIGHT + PLATEAU_RISE, 7.1], False),
            ("a slope of the plateau", [slope_x, slope_y if slope_y is not None else PLACE_HEIGHT, slope_z], True))
    for label, aim, sloped in aims:
        ltv.hover(editor, viewport, [aim[0] + 0.4, aim[1], aim[2] + 0.4])
        ltv.hover(editor, viewport, aim)
        state = ltv.wait_preview(editor, lambda r: (r.get("preview_position") is not None) and ltv.close(r.get("hover_position") or [99, 99, 99], aim, 0.2))
        hover_point = state.get("hover_position") or [99.0, 99.0, 99.0]
        shown = state.get("preview_position")
        ray = terrain_ray_down(editor, scene, PLACE_NAME, hover_point[0], hover_point[2])
        normal = ray["normal"] if ray else [0.0, 0.0, 0.0]
        offset = [(shown[i] - hover_point[i]) for i in range(3)] if shown else [0.0, 0.0, 0.0]
        length = math.sqrt(sum(c * c for c in offset))
        along = (sum(offset[i] * normal[i] for i in range(3)) / length) if length > 0.0 else 0.0
        check(f"place brush: a Cube over {label} previews on the terrain surface under the pointer, turned by its normal: the hover "
              f"point at terrain_raycast's height within 1 mm and the brush's centre along that triangle's normal from it",
              (shown is not None) and (ray is not None) and (abs(hover_point[1] - ray["position"][1]) <= 1.0e-3)
              and (0.05 < length < 2.0) and (along > 0.9999) and ((normal[1] < 0.95) == sloped),
              f"hover {hover_point}, preview {shown}, ray {ray and ray.get('position')} normal {normal}, offset {offset}")
        nodes, before_ids = root_child_ids(editor, scene)
        known = {n["id"] for n in nodes}
        depth = undo_depth(editor)
        x, y = ltv.window_point(viewport, aim)
        editor.call("mouse_click", {"x": x, "y": y, "button": insert_button})
        editor.wait_idle()
        nodes, root_ids = root_child_ids(editor, scene)
        added = [n for n in nodes if (n["id"] not in known) and n.get("content") and not n.get("name", "").startswith("brush-")]
        placed = editor.call("get_node_details", {"scene_name": scene, "node_id": added[0]["id"]}).get("world_position") if len(added) == 1 else None
        check(f"place brush: the click over {label} places one Cube at the preview's position under the scene root, one undo entry",
              (placed is not None) and (shown is not None) and ltv.close(placed, shown, 1.0e-3) and (added[0]["id"] in root_ids)
              and (undo_depth(editor) == depth + 1),
              f"added {[(n.get('name'), n.get('parent')) for n in added]}, placed {placed}, preview {shown}, depth {depth} -> {undo_depth(editor)}")
        if added:
            editor.call("undo")
            editor.wait_idle()
    editor.call("set_active_tool", {"tool": None})
    editor.wait_idle()


def run_place_snap_off(editor, scene, viewport):
    """Snap to Polygon off on a mesh with Geometry, translated: the preview stands on the hovered point of the face, not
    on the face's centroid (the hover point in the mesh's node space, doc/editor/brushes.md "Placement frame")."""
    import level_tools_verify as ltv  # noqa: E402
    center = [26.0, PLACE_HEIGHT + 0.5, 8.0]
    editor.call("create_shape", {"scene_name": scene, "shape": "box", "name": "snap off box", "size": [3.0, 1.0, 3.0], "position": center, "motion_mode": "none"})
    editor.wait_idle()
    box = [n["id"] for n in editor.call("get_scene_nodes", {"scene_name": scene})["nodes"] if n.get("name") == "snap off box"]
    editor.call("set_active_tool", {"tool": "brush"})
    cube = next((b for b in editor.call("get_scene_brushes", {"scene_name": scene}).get("brushes", []) if b.get("name", "").lower() == "cube"), None)
    def tool_window_shown():
        return any((w.get("display_name") == "Tool Properties") and w.get("active") and not w.get("hidden")
                   for w in editor.call("get_imgui_windows").get("windows", []))

    was_shown = tool_window_shown()
    # Docked as a tab: focused to the front, so its checkbox takes a click.
    editor.call("set_window_visibility", {"title": "Tool Properties", "visible": True, "focus": True})
    editor.wait_frames(3)
    window_shown = tool_window_shown()
    if (cube is None) or not box or not window_shown:
        check("place snap off setup: the box, the cube brush and the Tool Properties window", False, f"box {box}, cube {cube is not None}, window {window_shown}")
        return
    editor.call("set_tool_asset", {"tool": "brush", "scene_name": scene, "name": cube["name"]})
    editor.wait_idle()
    top = center[1] + 0.5
    aim = [center[0] + 0.7, top, center[2] + 0.6]

    def snapped():
        return ltv.is_checked_in(editor, "Tool Properties", "Snap to Polygon")

    def shown_at():
        ltv.hover(editor, viewport, [aim[0] - 0.3, aim[1], aim[2] - 0.3])
        ltv.hover(editor, viewport, aim)
        return ltv.wait_preview(editor, lambda r: (r.get("preview_position") is not None) and ltv.close(r.get("hover_position") or [99, 99, 99], aim, 0.2))

    was_snapped = snapped()
    if not was_snapped:
        editor.call("imgui_click", {"window": "Tool Properties", "label": "Snap to Polygon"})
    on = shown_at()
    editor.call("imgui_click", {"window": "Tool Properties", "label": "Snap to Polygon"})
    off_ok = not snapped()
    off = shown_at()
    if snapped() != was_snapped:
        editor.call("imgui_click", {"window": "Tool Properties", "label": "Snap to Polygon"})
    p_on, p_off, h_off = on.get("preview_position"), off.get("preview_position"), off.get("hover_position") or [99.0, 99.0, 99.0]
    h_on = on.get("hover_position") or [99.0, 99.0, 99.0]
    check("place snap off: on a translated box with Snap to Polygon on the cube previews over the hovered facet's centre, away from "
          "the hovered point; with it off over the hovered point, its centre straight above it on the face's normal",
          off_ok and (p_on is not None) and (p_off is not None) and (math.dist([p_on[0], p_on[2]], [h_on[0], h_on[2]]) > 0.05)
          and ltv.close([p_off[0], p_off[2]], [h_off[0], h_off[2]], 1.0e-3) and (abs(h_off[1] - top) < 1.0e-3) and (p_off[1] > top + 0.05),
          f"snap on {p_on}, snap off {p_off} at hover {h_off}, box centre {center}")
    if not was_shown:
        editor.call("set_window_visibility", {"title": "Tool Properties", "visible": False})
    editor.call("delete_nodes", {"scene_name": scene, "ids": box})
    editor.wait_idle()
    editor.call("set_active_tool", {"tool": None})
    editor.wait_idle()


def run_place_foliage(editor, scene):
    """Foliage painted on a terrain (doc/editor/terrain.md "Content on the terrain"): on the surface, at the scene root (never
    under a terrain part), found by erase, undone and redone, kept by a chunk rebuild and by a save and reopen."""
    import level_tools_verify as ltv  # noqa: E402
    grass = [{"shape": "nature.grass_tuft"}]
    flat_center = [-18.0, PLACE_HEIGHT, -2.0]
    slope_x = PLATEAU[0] - 10.5
    slope_center = [slope_x, named_height(editor, scene, PLACE_NAME, slope_x, PLATEAU[1]) or PLACE_HEIGHT, PLATEAU[1]]

    def paint(center, radius, seed):
        reply = editor.call("level_foliage_paint", {"scene_name": scene, "stamps": [{"center": center, "normal": [0.0, 1.0, 0.0]}],
                                                    "palette": grass, "radius": radius, "density": 2.0, "seed": seed})
        editor.wait_idle()
        return reply

    def on_terrain_problems(reference, ids):
        problems = []
        for node_id in ids:
            item = reference.get(node_id)
            if item is None:
                problems.append(f"{node_id} is no foliage piece")
                continue
            p = item["position"]
            ground = named_height(editor, scene, PLACE_NAME, p[0], p[2])
            if (ground is None) or (abs(p[1] - ground) > 1.0e-3):
                problems.append(f"{node_id} at {fmt_point(p)}, terrain height {ground}")
            if item["parent"] is not None:
                problems.append(f"{node_id} parent {item['parent']}, not the scene root")
        return problems

    depth = undo_depth(editor)
    flat = paint(flat_center, 2.5, 3)
    slope = paint(slope_center, 1.2, 4)
    ids = [i["id"] for i in flat.get("items", [])] + [i["id"] for i in slope.get("items", [])]
    reference = ltv.foliage_reference(editor, scene)
    slope_heights = [reference[i["id"]]["position"][1] for i in slope.get("items", []) if i["id"] in reference]
    problems = on_terrain_problems(reference, ids)
    check("place foliage: strokes on the flat terrain and on a slope of the plateau place grass on the terrain surface "
          "(terrain_get_height within 1 mm), each a child of the scene root, two undo entries",
          (flat.get("placed", 0) > 0) and (slope.get("placed", 0) > 0) and (len(ids) == flat["placed"] + slope["placed"]) and not problems
          and (max(slope_heights or [0.0]) - min(slope_heights or [0.0]) > 0.1) and (undo_depth(editor) == depth + 2),
          f"placed {flat.get('placed')} + {slope.get('placed')}, slope heights {fmt_point(slope_heights[:4])}, depth {depth} -> {undo_depth(editor)}; "
          + "; ".join(problems[:4]) + json.dumps(flat)[:200])
    if not ids:
        editor.close(scene)
        return
    poses = {node_id: reference[node_id]["position"] for node_id in ids if node_id in reference}

    # The erase brush is smaller than the painted disc: what lies inside it goes, what lies beyond it stays.
    erase_radius = 1.2
    flat_ids = {i["id"] for i in flat["items"]}
    inside = {i for i in flat_ids if (i in poses) and (math.dist(poses[i], flat_center) <= erase_radius)}
    removed = editor.call("level_foliage_remove", {"scene_name": scene, "stamps": [{"center": flat_center}], "radius": erase_radius, "density": 1.0, "seed": 1})
    editor.wait_idle()
    after_remove = ltv.foliage_reference(editor, scene)
    check("place foliage: an erase stroke smaller than the flat stroke finds and removes the grass inside its radius and keeps the "
          "grass beyond it and on the slope",
          removed.get("recorded") and bool(inside) and (len(inside) < len(flat_ids)) and (set(removed.get("removed_ids", [])) == inside)
          and not (inside & set(after_remove)) and ((flat_ids - inside) <= set(after_remove)) and all(i["id"] in after_remove for i in slope["items"]),
          f"removed {sorted(removed.get('removed_ids', []))[:6]}, inside {sorted(inside)[:6]} ({len(inside)} of {len(flat_ids)})")
    editor.call("undo")
    editor.wait_idle()
    back = ltv.foliage_reference(editor, scene)
    check("place foliage: the erase's undo brings the grass back at its positions", bool(inside) and all((i in back) and ltv.close(back[i]["position"], poses.get(i, [99, 99, 99]), 1.0e-5) for i in flat_ids), "")
    editor.call("undo")
    editor.wait_idle()
    undone = ltv.foliage_reference(editor, scene)
    editor.call("redo")
    editor.wait_idle()
    redone = ltv.foliage_reference(editor, scene)
    slope_ids = {i["id"] for i in slope["items"]}
    check("place foliage: undo of the slope stroke removes its grass, redo puts it back at its positions",
          not (slope_ids & set(undone)) and all((i in redone) and ltv.close(redone[i]["position"], poses.get(i, [99, 99, 99]), 1.0e-5) for i in slope_ids), "")

    # The terrain is one region of 64 samples: one chunk, which a stroke elsewhere rebuilds.
    rebuilt = stroke(editor, scene, PLACE_NAME, "raise", [[-25.0, 20.0]], radius=3.0, strength=1.0, time_step=1.0)
    kept = ltv.foliage_reference(editor, scene)
    check("place foliage: a stroke elsewhere in the same chunk rebuilds it and leaves every grass item where it was, at the scene root",
          (rebuilt.get("rebuilt_chunks", 0) >= 1) and all((i in kept) and ltv.close(kept[i]["position"], poses.get(i, [99, 99, 99]), 1.0e-6) and (kept[i]["parent"] is None) for i in ids)
          and not ltv.foliage_index_problems(editor, scene, kept),
          f"rebuilt {rebuilt.get('rebuilt_chunks')}")

    grass_names = {n["name"] for n in editor.call("get_scene_nodes", {"scene_name": scene})["nodes"] if n["id"] in set(ids)}
    path = os.path.join(OUTPUT_DIR, "place_foliage.gltf")
    save_scene(editor, scene, path)
    with open(path, "r", encoding="utf-8") as handle:
        document = json.load(handle)
    names = [n.get("name", "") for n in document.get("nodes", [])]
    grass_in_file = sum(1 for name in names if name in grass_names)
    editor.close(scene)
    reopened = editor.load(path)
    loaded = ltv.foliage_reference(editor, reopened)
    loaded_positions = sorted(tuple(round(c, 4) for c in item["position"]) for item in loaded.values())
    saved_positions = sorted(tuple(round(c, 4) for c in kept[i]["position"]) for i in ids if i in kept)
    check("place foliage: the scene file holds the grass and no chunk; the reopened scene has every grass item at its position at the scene root",
          (not any(name.startswith("chunk ") for name in names)) and (grass_in_file == len(ids)) and (len(loaded) == len(ids))
          and (loaded_positions == saved_positions)
          and all(item["parent"] is None for item in loaded.values()) and not ltv.foliage_index_problems(editor, reopened, loaded),
          f"{len(loaded)} loaded of {len(ids)}, {grass_in_file} grass nodes ({sorted(grass_names)}) of {len(names)} in the file")
    editor.close(reopened)


# --- navigation ---------------------------------------------------------------------------------

NAV_NAME   = "Nav Terrain"
# One region of 64 x 64 samples at 1 m, flat at 2 m: x and z -32 .. 31 m, one chunk of 63 x 63 quads.
NAV_ORIGIN = [-32.0, 0.0, -32.0]
NAV_HEIGHT = 2.0
NAV_ARGS   = {"name": NAV_NAME, "position": NAV_ORIGIN, "sample_spacing": 1.0, "region_size": 64, "region_min": [0, 0],
              "region_count": [1, 1], "fill": {"kind": "flat", "height": NAV_HEIGHT}}
NAV_SURFACE_TRIANGLES = 2 * 63 * 63
NAV_SKIRT_TRIANGLES   = 2 * 4 * 63
# A plateau 6 m high with a wall about one sample wide, and a gentle mound beside it.
NAV_PLATEAU = [10.0, 10.0]
NAV_RISE    = 6.0
NAV_MOUND   = [-14.0, 12.0]
NAV_SEED    = [-20.0, NAV_HEIGHT, -20.0]
# A terrain move within the seed's search height of the seed.
NAV_LIFT    = 1.0


def navigation_build(editor, scene, timeout=600.0):
    job_id = editor.call("navigation_build", {"scene_name": scene})["job_id"]
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        job = editor.call("get_save_status", {"job_id": job_id})
        if job.get("state") in ("done", "failed"):
            editor.wait_idle()
            return job
        editor.wait_frames()
    raise RuntimeError(f"navigation_build job {job_id} did not finish")


def is_walkable_polygon(polygon):
    return polygon.get("area_type", "walkable") == "walkable"


def navigation_vertices(editor, scene):
    """The mesh and the vertices of its walkable polygons."""
    mesh = editor.call("get_navigation_mesh", {"scene_name": scene, "max_polygons": 100000})
    return mesh, [v for polygon in mesh.get("polygons", []) if is_walkable_polygon(polygon) for v in polygon["vertices"]]


def navigation_scene(editor, with_terrain):
    """A scene with export settings and a seed node at NAV_SEED; with the terrain, or with a 10 m box floor at x 100 alone."""
    scene = create_scene(editor)
    if with_terrain:
        editor.call("terrain_create", dict(NAV_ARGS, scene_name=scene))
        seed = NAV_SEED
    else:
        editor.call("create_shape", {"scene_name": scene, "shape": "box", "name": "nav control floor", "size": [10.0, 0.2, 10.0],
                                     "position": [100.0, -0.1, 0.0], "motion_mode": "none"})
        seed = [100.0, 0.0, 0.0]
    editor.wait_idle()
    editor.set_export_settings(scene, {})
    editor.call("create_node", {"scene_name": scene, "name": "nav seed", "position": seed})
    editor.wait_idle()
    editor.call("navigation_set_seed", {"scene_name": scene, "node": "nav seed"})
    editor.wait_idle()
    return scene


def run_navigation(editor):
    """The navigation mesh build reads a terrain's chunks as walkable input, their level 0 surface without the skirts
    (doc/editor/terrain.md "Navigation", doc/editor/navigation.md "Input")."""
    scene = navigation_scene(editor, with_terrain=True)
    lo, hi = NAV_ORIGIN[0], NAV_ORIGIN[0] + 63.0
    job = navigation_build(editor, scene)
    status = editor.call("get_navigation_status", {"scene_name": scene})
    mesh, vertices = navigation_vertices(editor, scene)
    xs, ys, zs = [v[0] for v in vertices], [v[1] for v in vertices], [v[2] for v in vertices]
    check("navigation: a build over the flat terrain reads its chunk as one input mesh of the surface's triangles alone (no skirt), current",
          (job.get("state") == "done") and (status.get("input_mesh_count") == 1) and (status.get("input_triangle_count") == NAV_SURFACE_TRIANGLES)
          and (status.get("skipped_mesh_count") == 0) and not status.get("stale"),
          f"job {job.get('state')} {job.get('error', '')[:200]}, meshes {status.get('input_mesh_count')}, triangles {status.get('input_triangle_count')} "
          f"(surface {NAV_SURFACE_TRIANGLES}, skirts would add {NAV_SKIRT_TRIANGLES}), stale {status.get('stale_reasons')}")
    covered = bool(vertices) and (min(xs) < lo + 1.0) and (max(xs) > hi - 1.0) and (min(zs) < lo + 1.0) and (max(zs) > hi - 1.0)
    check("navigation: the walkable area covers the terrain: polygons reach within 1 m of all four edges, the area within 5 % of the "
          "terrain's 63 x 63 m less the agent's border, every polygon at the surface's height and none beyond the edge or below the surface",
          covered and (min(xs) >= lo) and (max(xs) <= hi) and (min(zs) >= lo) and (max(zs) <= hi) and all(abs(y - NAV_HEIGHT) < 0.25 for y in ys)
          and (abs(status.get("total_area", 0.0) - (63.0 - 0.9) ** 2) <= 0.05 * (63.0 - 0.9) ** 2),
          f"{len(mesh.get('polygons', []))} polygons, x {min(xs or [0]):.2f} .. {max(xs or [0]):.2f}, z {min(zs or [0]):.2f} .. {max(zs or [0]):.2f}, "
          f"y {min(ys or [0]):.2f} .. {max(ys or [0]):.2f}, area {status.get('total_area')}")

    plateau = stroke(editor, scene, NAV_NAME, "raise", [NAV_PLATEAU], radius=10.0, strength=NAV_RISE, falloff=0.1, time_step=1.0)
    mound = stroke(editor, scene, NAV_NAME, "raise", [NAV_MOUND], radius=8.0, strength=2.5, falloff=1.0, time_step=1.0)
    stale = editor.call("get_navigation_status", {"scene_name": scene})
    check("navigation: sculpting the terrain makes the navigation mesh stale (geometry changed)",
          plateau.get("recorded") and mound.get("recorded") and stale.get("stale") and ("geometry changed" in (stale.get("stale_reasons") or [])),
          json.dumps(stale.get("stale_reasons")))
    top = NAV_HEIGHT + NAV_RISE
    job = navigation_build(editor, scene)
    _, vertices = navigation_vertices(editor, scene)

    def in_band(v, center, inner, outer):
        d = math.dist([v[0], v[2]], center)
        return inner <= d <= outer

    wall = [v for v in vertices if in_band(v, NAV_PLATEAU, 7.0, 12.0) and (NAV_HEIGHT + 0.5 < v[1] < top - 0.5)]
    on_top = [v for v in vertices if in_band(v, NAV_PLATEAU, 0.0, 7.0) and (abs(v[1] - top) < 0.25)]
    mound_side = [v for v in vertices if in_band(v, NAV_MOUND, 2.0, 7.0) and (NAV_HEIGHT + 0.5 < v[1] < NAV_HEIGHT + 2.0)]
    check("navigation: on the sculpted terrain the plateau's steep wall is not walkable (no walkable polygon vertex at its middle "
          "heights) while its top and the gentle mound's sides are",
          (job.get("state") == "done") and not wall and bool(on_top) and bool(mound_side),
          f"wall vertices {wall[:3]}, top vertices {len(on_top)}, mound side vertices {len(mound_side)}")
    sculpted_mesh = editor.call("get_navigation_mesh", {"scene_name": scene, "max_polygons": 100000})
    sculpted_status = editor.call("get_navigation_status", {"scene_name": scene})
    steep_wall = [p for p in sculpted_mesh.get("polygons", []) if (p.get("area_type") == "steep")
                  and any(in_band(v, NAV_PLATEAU, 7.0, 12.0) and (NAV_HEIGHT + 0.5 < v[1] < top - 0.5) for v in p["vertices"])]
    check("navigation: the plateau's wall has steep polygons, and get_navigation_status reports the steep polygons",
          bool(steep_wall) and (sculpted_status.get("steep_polygon_count", 0) >= len(steep_wall)) and (sculpted_status.get("steep_area", 0.0) > 0.0),
          f"{len(steep_wall)} steep polygons on the wall, status steep {sculpted_status.get('steep_polygon_count')} "
          f"of {sculpted_status.get('steep_area')} m2")
    top_point = editor.call("navigation_find_point", {"scene_name": scene, "position": [NAV_PLATEAU[0], top + 0.5, NAV_PLATEAU[1]]})
    ground_point = editor.call("navigation_find_point", {"scene_name": scene, "position": [-25.0, NAV_HEIGHT + 0.5, 25.0]})
    check("navigation: navigation_find_point finds the plateau's top (not reachable from the seed) and the ground (reachable)",
          top_point.get("found") and (abs(top_point.get("point", [0, 0, 0])[1] - top) < 0.25) and (top_point.get("reachable") is False)
          and ground_point.get("found") and (abs(ground_point.get("point", [0, 0, 0])[1] - NAV_HEIGHT) < 0.25) and ground_point.get("reachable"),
          f"top {json.dumps(top_point)[:200]}, ground {json.dumps(ground_point)[:200]}")
    start, end = [-25.0, NAV_HEIGHT, -25.0], [25.0, NAV_HEIGHT, 25.0]
    path = editor.call("navigation_find_path", {"scene_name": scene, "start": start, "end": end})
    up = editor.call("navigation_find_path", {"scene_name": scene, "start": start, "end": [NAV_PLATEAU[0], top, NAV_PLATEAU[1]]})
    check("navigation: a path across the terrain past the plateau is found and complete, longer than the straight line; a path onto "
          "the plateau's top is not (different islands)",
          path.get("found") and path.get("complete") and (path.get("length", 0.0) >= math.dist(start, end) - 0.5)
          and (not up.get("found")) and (up.get("reason") == "different islands"),
          f"path {path.get('found')} {path.get('complete')} {path.get('length')}, up {up.get('found')} {up.get('reason')}")
    def reasons():
        return editor.call("get_navigation_status", {"scene_name": scene}).get("stale_reasons") or []

    def staleness(label, edit, undo_current):
        before = reasons()
        edit()
        editor.wait_idle()
        raised = reasons()
        editor.call("undo")
        editor.wait_idle()
        ended = reasons()
        check(f"navigation: {label} makes the navigation mesh stale (geometry changed)"
              + (" and its undo makes it current again" if undo_current else ""),
              (before == []) and (raised == ["geometry changed"]) and ((ended == []) if undo_current else True),
              f"before {before}, after the edit {raised}, after the undo {ended}")
        return ended

    terrain_id = editor.call("terrain_get", {"scene_name": scene, "terrain_name": NAV_NAME})["id"]
    staleness("moving the terrain", lambda: editor.call("set_node_transform", {"scene_name": scene, "node_id": terrain_id, "translation": [NAV_ORIGIN[0], NAV_LIFT, NAV_ORIGIN[2]]}), True)
    staleness("hiding the terrain", lambda: editor.call("set_item_property", {"scene_name": scene, "item_id": terrain_id, "property": "visible", "value": False}), True)
    staleness("deleting the terrain", lambda: editor.call("delete_nodes", {"scene_name": scene, "ids": [terrain_id]}), True)
    # The staleness compares the terrain's content, not its chunk meshes: the undo's heights are the built ones.
    staleness("adding a region", lambda: editor.call("terrain_add_region", {"scene_name": scene, "terrain_name": NAV_NAME, "region": [1, 0],
                                                                              "fill": {"kind": "flat", "height": NAV_HEIGHT}}), True)
    staleness("a sculpt stroke", lambda: stroke(editor, scene, NAV_NAME, "raise", [NAV_MOUND], radius=4.0, strength=1.0, falloff=1.0, time_step=1.0), True)
    navigation_build(editor, scene)
    editor.call("set_node_transform", {"scene_name": scene, "node_id": terrain_id, "translation": [NAV_ORIGIN[0], NAV_LIFT, NAV_ORIGIN[2]]})
    editor.wait_idle()
    moved = navigation_build(editor, scene)
    _, vertices = navigation_vertices(editor, scene)
    lifted = editor.call("navigation_find_point", {"scene_name": scene, "position": [-25.0, NAV_HEIGHT + NAV_LIFT + 0.5, 25.0]})
    lowest = min((v[1] for v in vertices), default=0.0)
    check(f"navigation: a build after the terrain moved {NAV_LIFT} m up lays the ground's polygons that much higher",
          (moved.get("state") == "done") and lifted.get("found") and (abs(lifted.get("point", [0, 0, 0])[1] - (NAV_HEIGHT + NAV_LIFT)) < 0.25)
          and (abs(lowest - (NAV_HEIGHT + NAV_LIFT)) < 0.25),
          f"ground point {lifted.get('point')}, lowest vertex {lowest:.3f}")
    editor.call("undo")
    editor.wait_idle()
    navigation_build(editor, scene)

    run_navigation_content(editor, scene)

    # The saved item names a terrain by its storage id and its content hash; the chunks made at the open are not entries.
    saved_path = os.path.join(OUTPUT_DIR, "navigation_terrain.glb")
    save_scene(editor, scene, saved_path)
    stored = navigation_build(editor, scene)
    editor.close(scene)
    reopened = editor.load(saved_path)
    reopened_status = editor.call("get_navigation_status", {"scene_name": reopened})
    check("navigation: a stored navigation mesh over a terrain reopens available and current (the terrain's storage id, transform and content hash match)",
          (stored.get("state") == "done") and reopened_status.get("available") and not reopened_status.get("stale"),
          json.dumps({k: reopened_status.get(k) for k in ("available", "stale", "stale_reasons", "polygon_count")}))
    raised = stroke(editor, scene=reopened, name=NAV_NAME, operation="raise", points=[NAV_MOUND], radius=4.0, strength=1.0, falloff=1.0, time_step=1.0)
    opened_stale = editor.call("get_navigation_status", {"scene_name": reopened}).get("stale_reasons") or []
    editor.call("undo")
    editor.wait_idle()
    opened_undone = editor.call("get_navigation_status", {"scene_name": reopened}).get("stale_reasons") or []
    check("navigation: on the reopened scene a sculpt stroke makes the loaded mesh stale (geometry changed) and its undo current again",
          raised.get("recorded") and (opened_stale == ["geometry changed"]) and (opened_undone == []),
          f"after the stroke {opened_stale}, after the undo {opened_undone}")
    editor.close(reopened)

    control = navigation_scene(editor, with_terrain=False)
    job = navigation_build(editor, control)
    status = editor.call("get_navigation_status", {"scene_name": control})
    _, vertices = navigation_vertices(editor, control)
    on_terrain_area = [v for v in vertices if (lo <= v[0] <= hi) and (lo <= v[2] <= hi)]
    check("navigation: a control scene without the terrain (a box floor at x 100) builds polygons there and none over the terrain's area",
          (job.get("state") == "done") and bool(vertices) and not on_terrain_area and (status.get("input_mesh_count") == 1),
          f"{len(vertices)} vertices, {len(on_terrain_area)} over the terrain area, meshes {status.get('input_mesh_count')}")
    editor.close(control)
    run_navigation_border(editor)
    run_navigation_blocked(editor)
    run_navigation_walkable(editor)


def run_navigation_content(editor, scene):
    """The staleness of a terrain is its navigation content (doc/editor/navigation.md "Staleness"): a region removal and its
    undo, and chunk mesh rebuilds that change no content (the walkability overlay's slope limit set and set back, a palette,
    a surface paint stroke) leave the mesh current."""
    def reasons():
        return editor.call("get_navigation_status", {"scene_name": scene}).get("stale_reasons") or []

    editor.call("terrain_add_region", {"scene_name": scene, "terrain_name": NAV_NAME, "region": [1, 0], "fill": {"kind": "flat", "height": NAV_HEIGHT}})
    editor.wait_idle()
    navigation_build(editor, scene)
    before = reasons()
    editor.call("terrain_remove_region", {"scene_name": scene, "terrain_name": NAV_NAME, "region": [1, 0]})
    editor.wait_idle()
    removed = reasons()
    editor.call("undo")
    editor.wait_idle()
    restored = reasons()
    check("navigation: removing a region makes the navigation mesh stale (geometry changed) and its undo current again",
          (before == []) and (removed == ["geometry changed"]) and (restored == []), f"before {before}, removed {removed}, undone {restored}")

    editor.set_export_settings(scene, {"navigation": {"agent_max_slope": 70.0}})
    editor.wait_idle()
    relaxed = reasons()
    editor.set_export_settings(scene, {"navigation": {"agent_max_slope": 45.0}})
    editor.wait_idle()
    strict = reasons()
    check("navigation: an agent_max_slope edit, which rebuilds every chunk mesh for the overlay, is settings changed alone, and setting it back current",
          (relaxed == ["settings changed"]) and (strict == []), f"edited {relaxed}, set back {strict}")

    names = ["Nav Flat", "Nav Steep"]
    for name, color in zip(names, ((0.3, 0.6, 0.2), (0.5, 0.4, 0.3))):
        editor.call("create_material", {"scene_name": scene, "name": name, "base_color": list(color), "roughness": [0.7, 0.7], "metallic": 0.0})
        editor.wait_idle()
    palette = editor.call("terrain_set_palette", {"scene_name": scene, "terrain_name": NAV_NAME, "entries": names, "rule": {"flat": 0, "steep": 1}})
    editor.wait_idle()
    after_palette = reasons()
    paint = stroke(editor, scene, NAV_NAME, "paint", [[-20.0, -20.0], [0.0, 0.0]], entry=1, radius=6.0)
    after_paint = reasons()
    check("navigation: a palette and a surface paint stroke rebuild chunk meshes and leave the navigation mesh current",
          palette.get("recorded") and (palette.get("rebuilt_chunks", 0) > 0) and paint.get("recorded") and (paint.get("rebuilt_chunks", 0) > 0)
          and (after_palette == []) and (after_paint == []),
          f"palette {palette.get('recorded')} {palette.get('rebuilt_chunks')} -> {after_palette}, paint {paint.get('recorded')} {paint.get('rebuilt_chunks')} -> {after_paint}")
    editor.call("undo")
    editor.wait_idle()
    editor.call("undo")
    editor.wait_idle()
    editor.call("terrain_remove_region", {"scene_name": scene, "terrain_name": NAV_NAME, "region": [1, 0]})
    editor.wait_idle()
    navigation_build(editor, scene)


# A mark_blocked line along x = 0 across the flat terrain: samples |x| <= 1 blocked, the zero line at |x| = 1.5.
NAV_CUT_RADIUS = 1.5
NAV_CUT_EDGE   = 1.5
NAV_AGENT_RADIUS = 0.3
NAV_FAR        = [20.0, NAV_HEIGHT + 0.5, 20.0]  # beyond the line from the seed at x -20


def navigation_counts(editor, scene):
    status = editor.call("get_navigation_status", {"scene_name": scene})
    return status, status.get("build_count", 0), status.get("flood_count", 0)


def cut_border_figures(editor, scene):
    """The |x| of the walkable polygon vertices near the cut, per side: (lowest, highest) on -x and on +x."""
    _, vertices = navigation_vertices(editor, scene)
    near_cut = [v for v in vertices if (abs(v[0]) < 3.0) and (abs(v[2]) < 28.0)]
    sides = []
    for sign in (-1.0, 1.0):
        side = [abs(v[0]) for v in near_cut if (v[0] * sign) > 0.0]
        sides.append((min(side), max(side), len(side)) if side else (0.0, 0.0, 0))
    return sides, [v for v in near_cut if abs(v[0]) < NAV_CUT_EDGE]


def run_navigation_blocked(editor):
    """A painted Blocked line cuts the walkable area in two with the agent radius margin on each side (W4), a build after
    a walkability stroke rebuilds (not the flood alone), its undo joins the area again, and save, close, open keep the
    layer for the next build (doc/plans/navigation_walkable_paint.md step 3)."""
    scene = navigation_scene(editor, with_terrain=True)
    navigation_build(editor, scene)
    joined, builds, floods = navigation_counts(editor, scene)
    again = navigation_build(editor, scene)
    _, builds_again, floods_again = navigation_counts(editor, scene)
    # Control for the next check: an unchanged input is flooded again, not rebuilt.
    check("navigation blocked: a build with nothing changed floods the installed mesh again without a rebuild",
          (again.get("state") == "done") and (builds_again == builds) and (floods_again == floods + 1),
          f"builds {builds} -> {builds_again}, floods {floods} -> {floods_again}")

    far_before = editor.call("navigation_find_point", {"scene_name": scene, "position": NAV_FAR})
    line = [[0.0, float(z)] for z in range(-31, 32)]
    cut = stroke(editor, scene, NAV_NAME, "mark_blocked", line, radius=NAV_CUT_RADIUS, shape="circle")
    stale = editor.call("get_navigation_status", {"scene_name": scene})
    job = navigation_build(editor, scene)
    split, builds_cut, floods_cut = navigation_counts(editor, scene)
    far_cut = editor.call("navigation_find_point", {"scene_name": scene, "position": NAV_FAR})
    # A build's install counts a build and a flood, a flood alone's a flood.
    check("navigation blocked: a build after a walkability stroke rebuilds the mesh (build count up), not the flood alone",
          cut.get("recorded") and stale.get("stale") and (job.get("state") == "done") and (builds_cut == builds_again + 1)
          and (floods_cut == floods_again + 1) and not split.get("stale"),
          f"stroke {cut.get('recorded')}, stale {stale.get('stale_reasons')}, job {job.get('state')} {job.get('error', '')[:200]}, "
          f"builds {builds_again} -> {builds_cut}, floods {floods_again} -> {floods_cut}")
    check("navigation blocked: a mark_blocked line across the flat terrain cuts the walkable area in two islands, the far side "
          "found but not reachable from the seed, the reachable area about half the area before",
          far_before.get("found") and far_before.get("reachable") and far_cut.get("found") and (far_cut.get("reachable") is False)
          and (joined.get("island_count") == 1) and (split.get("island_count") == 2) and (split.get("reachable_island_count") == 1)
          and (0.4 * joined.get("reachable_area", 0.0) < split.get("reachable_area", 0.0) < 0.6 * joined.get("reachable_area", 0.0)),
          f"far before {far_before.get('reachable')}, after {far_cut.get('reachable')}, islands {joined.get('island_count')} -> "
          f"{split.get('island_count')} ({split.get('reachable_island_count')} reachable), reachable area {joined.get('reachable_area')} -> "
          f"{split.get('reachable_area')}")
    sides, inside = cut_border_figures(editor, scene)
    expected = NAV_CUT_EDGE + NAV_AGENT_RADIUS
    tolerance = NAV_CELL_SIZE
    print(f"INFO: navigation blocked: walkable vertices by the cut at |x| {sides[0][0]:.3f} .. {sides[0][1]:.3f} ({sides[0][2]}) on -x, "
          f"{sides[1][0]:.3f} .. {sides[1][1]:.3f} ({sides[1][2]}) on +x; the painted border at {NAV_CUT_EDGE} m", flush=True)
    check(f"navigation blocked: on each side of the line the walkable border keeps the agent radius from the painted border "
          f"(every walkable vertex by the cut at |x| {expected:.2f} m within one cell), none within the painted band",
          all((count >= 4) and (abs(lowest - expected) <= tolerance) and (abs(highest - expected) <= tolerance) for lowest, highest, count in sides)
          and not inside,
          f"-x {sides[0]}, +x {sides[1]}, vertices in the band {inside[:3]}")
    cut_status = split

    editor.call("undo")
    editor.wait_idle()
    navigation_build(editor, scene)
    rejoined, _, _ = navigation_counts(editor, scene)
    far_undone = editor.call("navigation_find_point", {"scene_name": scene, "position": NAV_FAR})
    check("navigation blocked: the undo of the line and a build join the area again: one island, the far side reachable, the area before the line",
          (rejoined.get("island_count") == 1) and far_undone.get("reachable")
          and (abs(rejoined.get("reachable_area", 0.0) - joined.get("reachable_area", 0.0)) <= 1.0e-3 * joined.get("reachable_area", 1.0)),
          f"islands {rejoined.get('island_count')}, far {far_undone.get('reachable')}, area {rejoined.get('reachable_area')} / {joined.get('reachable_area')}")

    editor.call("redo")
    editor.wait_idle()
    navigation_build(editor, scene)
    redone, _, _ = navigation_counts(editor, scene)
    saved_hash = terrain_get_named(editor, scene, NAV_NAME)["walkability_hash"]
    path = os.path.join(OUTPUT_DIR, "navigation_blocked.glb")
    save_scene(editor, scene, path)
    editor.close(scene)
    reopened = editor.load(path)
    opened_hash = terrain_get_named(editor, reopened, NAV_NAME)["walkability_hash"]
    opened_job = navigation_build(editor, reopened)
    opened, _, _ = navigation_counts(editor, reopened)
    far_opened = editor.call("navigation_find_point", {"scene_name": reopened, "position": NAV_FAR})
    check("navigation blocked: save, close and open keep the painted line: the same walkability hash, and a build gives the reachable "
          "area and islands of the build before the save, not those of the unpainted terrain",
          (opened_hash == saved_hash) and (opened_job.get("state") == "done") and (opened.get("island_count") == 2) and (far_opened.get("reachable") is False)
          and (abs(opened.get("reachable_area", 0.0) - redone.get("reachable_area", 0.0)) <= 1.0e-3 * redone.get("reachable_area", 1.0))
          and (abs(redone.get("reachable_area", 0.0) - cut_status.get("reachable_area", 0.0)) <= 1.0e-3 * cut_status.get("reachable_area", 1.0)),
          f"hash kept {opened_hash == saved_hash}, job {opened_job.get('state')} {opened_job.get('error', '')[:200]}, islands {opened.get('island_count')}, "
          f"far {far_opened.get('reachable')}, area {opened.get('reachable_area')} / before the save {redone.get('reachable_area')} "
          f"(unpainted {joined.get('reachable_area')})")
    editor.close(reopened)


def run_navigation_walkable(editor):
    """A mark_walkable stroke up the bell's 60 degree flank (steeper than agent_max_slope, under the 68 degree connect
    limit) joins the top to the ground; clear_walkability over it separates them again (doc/editor/navigation.md "Areas")."""
    scene = create_scene(editor)
    editor.call("terrain_create", dict(NAV_ARGS, name=NAV_BELL_NAME, scene_name=scene))
    editor.wait_idle()
    editor.set_export_settings(scene, {})
    editor.call("create_node", {"scene_name": scene, "name": "nav seed", "position": NAV_SEED})
    editor.wait_idle()
    editor.call("navigation_set_seed", {"scene_name": scene, "node": "nav seed"})
    editor.wait_idle()
    stroke(editor, scene, NAV_BELL_NAME, "raise", [NAV_BELL_CENTER], radius=NAV_BELL_RADIUS, strength=NAV_BELL_HEIGHT,
           falloff=1.0, time_step=1.0, shape="circle")
    peak = editor.call("terrain_get_height", {"scene_name": scene, "terrain_name": NAV_BELL_NAME, "x": NAV_BELL_CENTER[0], "z": NAV_BELL_CENTER[1]})["height"]
    top_position = [NAV_BELL_CENTER[0], peak + 0.5, NAV_BELL_CENTER[1]]

    def top():
        return editor.call("navigation_find_point", {"scene_name": scene, "position": top_position})

    navigation_build(editor, scene)
    apart = top()
    apart_status, builds, _ = navigation_counts(editor, scene)
    ramp = [[NAV_BELL_CENTER[0] + float(t), NAV_BELL_CENTER[1]] for t in range(0, 23)]
    marked = stroke(editor, scene, NAV_BELL_NAME, "mark_walkable", ramp, radius=2.0, shape="circle")
    job = navigation_build(editor, scene)
    joined = top()
    joined_status, builds_joined, _ = navigation_counts(editor, scene)
    check("navigation walkable: a mark_walkable stroke up the bell's 60 degree flank joins its top to the ground after a build: "
          "the top, another island before, is reachable from the seed on the ground",
          apart.get("found") and (apart.get("reachable") is False) and marked.get("recorded") and (job.get("state") == "done")
          and (builds_joined == builds + 1) and joined.get("found") and joined.get("reachable")
          and (abs(joined.get("point", [0, 0, 0])[1] - peak) < 0.5)
          and (joined_status.get("reachable_area", 0.0) > apart_status.get("reachable_area", 0.0)),
          f"peak {peak:.2f}, top before {json.dumps(apart)[:160]}, after {json.dumps(joined)[:160]}, job {job.get('state')} "
          f"{job.get('error', '')[:200]}, reachable area {apart_status.get('reachable_area')} -> {joined_status.get('reachable_area')}")
    cleared = stroke(editor, scene, NAV_BELL_NAME, "clear_walkability", ramp, radius=2.5, shape="circle")
    navigation_build(editor, scene)
    separated = top()
    separated_status, _, _ = navigation_counts(editor, scene)
    check("navigation walkable: clear_walkability over the stroke and a build separate the top from the ground again, the reachable "
          "area that of the build before the stroke",
          cleared.get("recorded") and separated.get("found") and (separated.get("reachable") is False)
          and (abs(separated_status.get("reachable_area", 0.0) - apart_status.get("reachable_area", 0.0)) <= 1.0e-3 * apart_status.get("reachable_area", 1.0)),
          f"top {json.dumps(separated)[:160]}, reachable area {separated_status.get('reachable_area')} / {apart_status.get('reachable_area')}")
    editor.close(scene)


# A bell on a flat terrain of one region of 64 samples at 1 m: one raise dab (shape circle, falloff 1) gives
# h(d) = NAV_BELL_HEIGHT * (1 - smoothstep(d / NAV_BELL_RADIUS)), whose slope is the 45 degree limit at two circles.
NAV_BELL_NAME   = "Nav Bell"
NAV_BELL_CENTER = [0.37, -0.29]
NAV_BELL_RADIUS = 20.0
NAV_BELL_HEIGHT = 23.0  # largest slope 1.5 * 23 / 20, 60 degrees: the steep spans still connect (doc/editor/navigation.md "Areas")
NAV_CELL_SIZE   = 0.15
# doc/erhe/terrain.md "Border accuracy": the largest distance of the zero line from the circle, in sample spacings.
NAV_LIBRARY_BORDER_ACCURACY = 0.146
NAV_TILE_SIZE   = 19.2


def bell_circles():
    """The two distances from the centre at which the bell's slope is tan(45 degrees) = 1."""
    # slope(d) = H / R * 6 t (1 - t), t = d / R
    product = NAV_BELL_RADIUS / (6.0 * NAV_BELL_HEIGHT)
    root = math.sqrt(1.0 - 4.0 * product)
    return (0.5 * (1.0 - root) * NAV_BELL_RADIUS, 0.5 * (1.0 + root) * NAV_BELL_RADIUS)


def bell_height(d):
    t = min(1.0, d / NAV_BELL_RADIUS)
    return NAV_HEIGHT + NAV_BELL_HEIGHT * (1.0 - t * t * (3.0 - 2.0 * t))


def walkable_border_vertices(mesh, terrain_lo, terrain_hi, margin):
    """The vertices of walkable polygon edges no other walkable polygon shares, away from the terrain's outer edge and
    off the tile seams (where the polygons of two tiles split an edge differently)."""
    def key(v):
        return (round(v[0], 3), round(v[2], 3))

    def on_seam(a, b):
        for axis in (0, 1):
            for k in range(-10, 11):
                seam = terrain_lo + k * NAV_TILE_SIZE
                if (abs(a[axis] - seam) < 1e-3) and (abs(b[axis] - seam) < 1e-3):
                    return True
        return False

    counts = {}
    for polygon in mesh.get("polygons", []):
        if not is_walkable_polygon(polygon):
            continue
        corners = [key(v) for v in polygon["vertices"]]
        for i in range(len(corners)):
            edge = tuple(sorted((corners[i], corners[(i + 1) % len(corners)])))
            counts[edge] = counts.get(edge, 0) + 1
    vertices = set()
    for (a, b), count in counts.items():
        if (count != 1) or on_seam(a, b):
            continue
        for v in (a, b):
            if (terrain_lo + margin <= v[0] <= terrain_hi - margin) and (terrain_lo + margin <= v[1] <= terrain_hi - margin):
                vertices.add(v)
    return sorted(vertices)


def border_figures(vertices):
    """Per border vertex the distance from the nearer slope-limit circle, in cells: (largest, rms, count per circle)."""
    inner, outer = bell_circles()
    errors, near = [], [0, 0]
    for x, z in vertices:
        d = math.dist([x, z], NAV_BELL_CENTER)
        circle = 0 if abs(d - inner) < abs(d - outer) else 1
        near[circle] += 1
        errors.append(min(abs(d - inner), abs(d - outer)) / NAV_CELL_SIZE)
    if not errors:
        return 0.0, 0.0, near
    return max(errors), math.sqrt(sum(e * e for e in errors) / len(errors)), near


def is_orange(pixels, i):
    r, g, b = pixels[i], pixels[i + 1], pixels[i + 2]
    return (r > g + 20) and (g > b + 20)


def run_navigation_border(editor):
    """Over a bell the walkable border follows the slope-limit circles, the steep flank is steep polygons, drawn orange
    with navigation_mesh all; terrain_slope_radius is a build setting (doc/editor/navigation.md "Input", "Areas")."""
    scene = create_scene(editor)
    editor.call("terrain_create", dict(NAV_ARGS, name=NAV_BELL_NAME, scene_name=scene))
    editor.wait_idle()
    editor.set_export_settings(scene, {})
    editor.call("create_node", {"scene_name": scene, "name": "nav seed", "position": NAV_SEED})
    editor.wait_idle()
    editor.call("navigation_set_seed", {"scene_name": scene, "node": "nav seed"})
    editor.wait_idle()
    bell = stroke(editor, scene, NAV_BELL_NAME, "raise", [NAV_BELL_CENTER], radius=NAV_BELL_RADIUS, strength=NAV_BELL_HEIGHT,
                  falloff=1.0, time_step=1.0, shape="circle")
    peak = editor.call("terrain_get_height", {"scene_name": scene, "terrain_name": NAV_BELL_NAME, "x": NAV_BELL_CENTER[0], "z": NAV_BELL_CENTER[1]})
    job = navigation_build(editor, scene)
    status = editor.call("get_navigation_status", {"scene_name": scene})
    mesh = editor.call("get_navigation_mesh", {"scene_name": scene, "max_polygons": 100000})
    lo, hi = NAV_ORIGIN[0], NAV_ORIGIN[0] + 63.0
    vertices = walkable_border_vertices(mesh, lo, hi, 2.0)
    largest, rms, near = border_figures(vertices)
    inner, outer = bell_circles()
    limit = 1.5 + NAV_LIBRARY_BORDER_ACCURACY * 1.0 / NAV_CELL_SIZE
    print(f"INFO: navigation border over the bell: circles {inner:.3f} m and {outer:.3f} m, {len(vertices)} border vertices "
          f"({near[0]} inner, {near[1]} outer), largest {largest:.3f} cells, rms {rms:.3f} cells", flush=True)
    check(f"navigation: over a bell the walkable border lies within 1.5 cells plus the library's border accuracy ({limit:.2f} cells) "
          "of the analytic slope-limit circles, with border vertices on both circles",
          bell.get("recorded") and (job.get("state") == "done") and (near[0] >= 8) and (near[1] >= 30) and (largest <= limit),
          f"peak {peak}, job {job.get('state')} {job.get('error', '')[:200]}, {len(vertices)} vertices ({near}), largest {largest:.3f}, "
          f"rms {rms:.3f} cells")

    # The steep polygons cover the flank between the circles (their area is of the sloped surface, above the plan's) and
    # reach no further than the border's tolerance beyond it.
    steep = [p for p in mesh.get("polygons", []) if p.get("area_type") == "steep"]
    tolerance = limit * NAV_CELL_SIZE
    outside_flank = [v for p in steep for v in p["vertices"]
                     if not (inner - tolerance <= math.dist([v[0], v[2]], NAV_BELL_CENTER) <= outer + tolerance)]
    steep_area = sum(p["area"] for p in steep)
    plan_area = math.pi * (outer ** 2 - inner ** 2)
    check("navigation: the bell's flank is steep polygons and nothing else is, none reachable, and get_navigation_status reports "
          "their count and area apart from the walkable totals",
          (len(steep) > 0) and (steep_area >= plan_area) and not outside_flank and not any(p.get("reachable") for p in steep)
          and (status.get("steep_polygon_count") == len(steep)) and (abs(status.get("steep_area", 0.0) - steep_area) < 0.01)
          and (status.get("polygon_count") == len(mesh.get("polygons", [])) - len(steep)),
          f"{len(steep)} steep polygons of {steep_area:.1f} m2 (plan area of the flank {plan_area:.1f} m2), vertices outside the flank "
          f"{outside_flank[:3]}, status {json.dumps({k: status.get(k) for k in ('polygon_count', 'steep_polygon_count', 'steep_area')})}")

    # Straight down onto the bell; a pixel is orange when red exceeds green and green blue by 20 of 255.
    eye_height = 80.0
    fov = 60.0
    size = 256
    camera = {"eye": [NAV_BELL_CENTER[0], eye_height, NAV_BELL_CENTER[1]], "target": [NAV_BELL_CENTER[0], 0.0, NAV_BELL_CENTER[1]],
              "up": [0.0, 0.0, -1.0], "fov_y_degrees": fov, "near": 0.1, "far": 200.0}
    images = {}
    for mode in ("all", "reachable"):
        images[mode] = os.path.join(OUTPUT_DIR, f"navigation_bell_{mode}.png")
        editor.call("render_scene_image", {"scene": scene, "camera": camera, "width": size, "height": size, "output": "png",
                                           "path": images[mode], "navigation_mesh": mode})
    band, orange = [], {}
    for mode in images:
        width, _, pixels = pav.decode_png(images[mode])
        orange[mode] = [i // 4 for i in range(0, len(pixels), 4) if is_orange(pixels, i)]
    for step in range(48):
        angle = 2.0 * math.pi * step / 48.0
        for d in (inner + 2.0, 0.5 * (inner + outer), outer - 2.0):
            x, z = NAV_BELL_CENTER[0] + d * math.cos(angle), NAV_BELL_CENTER[1] + d * math.sin(angle)
            half = math.tan(math.radians(fov) / 2.0) * (eye_height - bell_height(d))
            column = int(((x - NAV_BELL_CENTER[0]) / half + 1.0) * 0.5 * size)
            row = int(((z - NAV_BELL_CENTER[1]) / half + 1.0) * 0.5 * size)
            band.append(row * size + column)
    orange_all = set(orange["all"])
    band_orange = [p for p in band if p in orange_all]
    check("navigation: render_scene_image with navigation_mesh all draws the bell's flank orange, with reachable no pixel is orange",
          (len(band_orange) >= 0.8 * len(band)) and (len(orange["reachable"]) == 0),
          f"{len(band_orange)} of {len(band)} flank samples orange with all, {len(orange['reachable'])} orange pixels with reachable "
          f"({images['all']}, {images['reachable']})")

    def stale_reasons():
        return editor.call("get_navigation_status", {"scene_name": scene}).get("stale_reasons") or []

    before = stale_reasons()
    editor.set_export_settings(scene, {"navigation": {"terrain_slope_radius": 2.0}})
    editor.wait_idle()
    raised = stale_reasons()
    editor.set_export_settings(scene, {"navigation": {"terrain_slope_radius": 0.3}})
    editor.wait_idle()
    ended = stale_reasons()
    check("navigation: a terrain_slope_radius edit makes the navigation mesh stale (settings changed) and setting it back ends that",
          (before == []) and (raised == ["settings changed"]) and (ended == []), f"before {before}, edited {raised}, set back {ended}")
    editor.close(scene)


def fmt_point(values):
    return "[" + ", ".join(f"{v:.4f}" for v in values) + "]"


def check_kept_range_named(editor, scene, name, label):
    state = terrain_get_named(editor, scene, name)
    kept = state.get("kept_height_range")
    check(f"undo: {label}: the kept height range equals a full pass over the heights",
          (kept is not None) and (kept == [state.get("height_min"), state.get("height_max")]), f"kept {kept}, full {state.get('height_min')} .. {state.get('height_max')}")


def check_close_released(editor, scene):
    """Closing a terrain's scene releases every item of it, the terrain's parts and the undo history's included."""
    log_start = len(pav.read_log())
    editor.close(scene)
    pattern = re.compile(r"scene-close (check: all \d+ tracked items of closed scene '" + re.escape(scene) + r"' released.*|leak: .*)")
    found = None
    for _ in range(240):
        match = pattern.search(pav.read_log()[log_start:])
        if match:
            found = match.group(0)
            break
        editor.wait_frames(5)
    check("create: closing a terrain's scene releases all its items", (found is not None) and found.startswith("scene-close check: all"), str(found))



# --- surface ------------------------------------------------------------------------------------

SURFACE_NAME        = "Surface Terrain"
SURFACE_ARGS        = dict(CHECKER_ARGS, name=SURFACE_NAME, position=[-128.0, 0.0, -128.0], region_count=[1, 1])
SURFACE_EYE         = [0.0, 100.0, 0.0]
SURFACE_SNOW_HEIGHT = 20.0
# A 30 m plateau of radius 40 m at the centre: a flat top above the snow height, a steep wall and a gentle foot.
SURFACE_PLATEAU     = {"operation": "raise", "points": [[0.0, 0.0]], "radius": 40.0, "strength": 30.0, "falloff": 0.6, "time_step": 1.0}
SURFACE_MATERIALS   = {
    "Surface Flat":  (0.8, 0.1, 0.1),
    "Surface Steep": (0.1, 0.8, 0.1),
    "Surface Snow":  (0.1, 0.1, 0.8),
    "Surface Other": (0.8, 0.8, 0.1)
}
TERRAIN_MATERIAL_BASE_COLOR = (1.0, 1.0, 1.0)


def surface_call(editor, scene, tool, **arguments):
    reply = editor.call(tool, dict({"scene_name": scene, "terrain_name": SURFACE_NAME}, **arguments))
    editor.wait_idle()
    return reply


def surface_line(editor, scene, name, shader_debug, eye=SURFACE_EYE):
    """A linear render of the down camera over the plateau."""
    _, image = render_down(editor, scene, name, eye, shader_debug=shader_debug)
    return image


def surface_samples(editor, scene, world):
    """The pixels of the middle row and column whose world position is on the terrain: (x, y, world position, weights)."""
    samples = []
    width, height = IMAGE_SIZE
    pixels = [(x, height // 2) for x in range(40, width - 40)] + [(width // 2, y) for y in range(4, height - 4)]
    for (x, y) in pixels:
        position = pixel_rgb(world, x, y)
        reply = editor.call("terrain_get_height", {"scene_name": scene, "terrain_name": SURFACE_NAME, "x": position[0], "z": position[2]})
        if reply.get("outside", True) or (abs(reply["height"] - position[1]) > 0.05):
            continue
        samples.append((x, y, position, reply["surface_weights"]))
    return samples


def with_weights(editor, scene, samples):
    """The samples with the weights of the terrain's current rule at their positions."""
    return [(x, y, position, height_at_surface(editor, scene, position)) for (x, y, position, _weights) in samples]


def expected_color(weights, palette_colors):
    return tuple(sum(w * (palette_colors[e] if palette_colors[e] is not None else TERRAIN_MATERIAL_BASE_COLOR)[c] for e, w in enumerate(weights)) for c in range(3))


def color_error(image, samples, palette_colors):
    worst = 0.0
    worst_at = None
    for (x, y, _position, weights) in samples:
        rgb = pixel_rgb(image, x, y)
        error = max(abs(a - b) for a, b in zip(rgb, expected_color(weights, palette_colors)))
        if error > worst:
            worst, worst_at = error, (x, y, rgb, expected_color(weights, palette_colors))
    return worst, worst_at


def images_equal(first, second):
    return max(abs(a - b) for a, b in zip(first[2], second[2])) if len(first[2]) == len(second[2]) else math.inf


def run_surface(editor):
    log_start = len(pav.read_log())
    scene = create_scene(editor)
    add_sun(editor, scene)
    created = editor.call("terrain_create", dict(SURFACE_ARGS, scene_name=scene))
    editor.wait_idle()
    chunk_count = created["chunk_count"]
    surface_call(editor, scene, "terrain_set_surface", snow_height=SURFACE_SNOW_HEIGHT)
    surface_call(editor, scene, "terrain_stroke", **SURFACE_PLATEAU)
    ids = {}
    for name, color in SURFACE_MATERIALS.items():
        reply = editor.call("create_material", {"scene_name": scene, "name": name, "base_color": list(color), "roughness": [0.7, 0.7], "metallic": 0.0})
        editor.wait_idle()
        ids[name] = reply.get("id", reply.get("material_id"))

    # The empty palette draws as before: the images taken before any palette is set.
    lit_before  = surface_line(editor, scene, "surface_lit_before.pfm",  SHADER_DEBUG_NONE)
    base_before = surface_line(editor, scene, "surface_base_before.pfm", SHADER_DEBUG_BASE_COLOR)
    world       = surface_line(editor, scene, "surface_world.pfm",       SHADER_DEBUG_WORLD_POSITION)
    samples     = surface_samples(editor, scene, world)

    names = list(SURFACE_MATERIALS.keys())
    palette_reply = surface_call(editor, scene, "terrain_set_palette", entries=[names[0], names[1], names[2]], rule={"flat": 0, "steep": 1, "snow": 2})
    check("surface: a first palette is one recorded change that rebuilds every chunk (the vertex format)",
          palette_reply.get("recorded") and (palette_reply.get("rebuilt_chunks") == chunk_count),
          f"recorded {palette_reply.get('recorded')}, rebuilt {palette_reply.get('rebuilt_chunks')} of {chunk_count}")
    state = terrain_get_named(editor, scene, SURFACE_NAME)
    check("surface: terrain_get reports the palette and the rule",
          [e["material_name"] for e in state["palette"][:4]] == [names[0], names[1], names[2], None] and
          state["palette"][0]["material_id"] == ids[names[0]] and state["surface_rule"] == {"flat": 0, "steep": 1, "snow": 2},
          json.dumps({"palette": state["palette"][:4], "rule": state["surface_rule"]})[:300])

    palette_colors = [SURFACE_MATERIALS[names[0]], SURFACE_MATERIALS[names[1]], SURFACE_MATERIALS[names[2]]] + [None] * 5
    samples = with_weights(editor, scene, samples)
    base = surface_line(editor, scene, "surface_base.pfm", SHADER_DEBUG_BASE_COLOR)
    lit  = surface_line(editor, scene, "surface_lit.pfm",  SHADER_DEBUG_NONE)
    flat  = [s for s in samples if s[3][0] > 0.99]
    steep = [s for s in samples if s[3][1] > 0.9]
    snow  = [s for s in samples if s[3][2] > 0.99]
    mixed = [s for s in samples if (s[3][0] > 0.2) and (s[3][1] > 0.2)]
    sums  = [abs(sum(s[3]) - 1.0) for s in samples]
    check("surface: terrain_get_height weights sum to 1 and the flat ground, the wall, the snow top and a mid slope are sampled",
          samples and (max(sums) < 1.0e-4) and flat and steep and snow and mixed,
          f"{len(samples)} samples, sum error {max(sums) if sums else None}, flat {len(flat)}, steep {len(steep)}, snow {len(snow)}, mixed {len(mixed)}")
    worst, worst_at = color_error(base, samples, palette_colors)
    check("surface: every sampled base color pixel is the weighted mix of the palette colors (flat, steep, snow, a mid slope)",
          worst < 0.03, f"worst error {worst:.4f} at {worst_at}")
    dominant = {0: flat, 1: steep, 2: snow}
    # Wall pixels facing away from the sun in its shadow are black (no ambient light): only lit pixels have a hue.
    lit_pixels = {channel: [s for s in group if luminance(pixel_rgb(lit, s[0], s[1])) > 1.0e-3] for channel, group in dominant.items()}
    lit_wrong = [(channel, s[0], s[1], pixel_rgb(lit, s[0], s[1]), s[3]) for channel, group in lit_pixels.items() for s in group
                 if max(range(3), key=lambda c: pixel_rgb(lit, s[0], s[1])[c]) != channel]
    check("surface: lit (shader debug 0), flat ground is red, the wall green and the snow top blue",
          all(lit_pixels.values()) and not lit_wrong,
          f"lit pixels {[len(g) for g in lit_pixels.values()]}, {len(lit_wrong)} of the wrong hue, first {lit_wrong[:2]}")

    # An entry's material changed: the record only.
    other = surface_call(editor, scene, "terrain_set_palette", entries=[names[3], names[1], names[2]])
    other_colors = [SURFACE_MATERIALS[names[3]]] + palette_colors[1:]
    base_other = surface_line(editor, scene, "surface_base_other.pfm", SHADER_DEBUG_BASE_COLOR)
    worst_other, at_other = color_error(base_other, samples, other_colors)
    check("surface: changing entry 0's material changes the pixels and rebuilds no chunk",
          other.get("recorded") and (other.get("rebuilt_chunks") == 0) and (worst_other < 0.03) and (images_equal(base, base_other) > 0.3),
          f"rebuilt {other.get('rebuilt_chunks')}, worst error {worst_other:.4f} at {at_other}")

    # A rule change rebuilds every chunk mesh and no body.
    collision_before = terrain_get_named(editor, scene, SURFACE_NAME)["collision_body_count"]
    rule_log_start = len(pav.read_log())
    swapped = surface_call(editor, scene, "terrain_set_palette", rule={"flat": 1, "steep": 0})
    after_rule = terrain_get_named(editor, scene, SURFACE_NAME)
    flat_weights = height_at_surface(editor, scene, flat[0][2]) if flat else None
    check("surface: a rule change rebuilds every chunk mesh and no collision body, and the flat ground takes the new flat entry",
          (swapped.get("rebuilt_chunks") == chunk_count) and (after_rule["collision_dirty_count"] == 0) and
          (after_rule["collision_body_count"] == collision_before) and ("collision of" not in pav.read_log()[rule_log_start:]) and
          (flat_weights is not None) and (flat_weights[1] > 0.99),
          f"rebuilt {swapped.get('rebuilt_chunks')}, bodies {after_rule['collision_body_count']} / {collision_before}, flat weights {flat_weights}")

    # Undo and redo of palette edits.
    editor.call("undo")
    editor.wait_idle()
    undone_rule = terrain_get_named(editor, scene, SURFACE_NAME)["surface_rule"]
    editor.call("undo")
    editor.wait_idle()
    base_undone = surface_line(editor, scene, "surface_base_undone.pfm", SHADER_DEBUG_BASE_COLOR)
    editor.call("redo")
    editor.wait_idle()
    base_redone = surface_line(editor, scene, "surface_base_redone.pfm", SHADER_DEBUG_BASE_COLOR)
    check("surface: undo restores the rule and then entry 0's material, redo the change",
          (undone_rule == {"flat": 0, "steep": 1, "snow": 2}) and (images_equal(base_undone, base) < 1.0e-5) and (images_equal(base_redone, base_other) < 1.0e-5),
          f"rule {undone_rule}, undone vs first {images_equal(base_undone, base):.6f}, redone vs changed {images_equal(base_redone, base_other):.6f}")
    editor.call("undo")
    editor.wait_idle()
    editor.call("undo")
    editor.wait_idle()
    empty_state = terrain_get_named(editor, scene, SURFACE_NAME)
    lit_empty  = surface_line(editor, scene, "surface_lit_empty.pfm",  SHADER_DEBUG_NONE)
    base_empty = surface_line(editor, scene, "surface_base_empty.pfm", SHADER_DEBUG_BASE_COLOR)
    check("surface: undoing the first palette gives the empty palette, which renders exactly as before any palette was set",
          all(e["material_name"] is None for e in empty_state["palette"]) and
          (images_equal(lit_empty, lit_before) == 0.0) and (images_equal(base_empty, base_before) == 0.0),
          f"lit difference {images_equal(lit_empty, lit_before)}, base difference {images_equal(base_empty, base_before)}")
    editor.call("redo")
    editor.wait_idle()

    # Terrain Checker keeps drawing the checker over a palette: adjacent flat cells keep the tone ratio 0.75 / 0.45.
    checker = surface_line(editor, scene, "surface_checker.pfm", SHADER_DEBUG_TERRAIN_CHECKER)
    probe_a, probe_b = [-88.0, 0.0, 40.0], [-72.0, 0.0, 40.0]  # two adjacent 16 m cells on the flat ground
    tone_a, tone_b = flat_tone(checker, SURFACE_EYE, probe_a), flat_tone(checker, SURFACE_EYE, probe_b)
    light_tone, dark_tone = (tone_a, tone_b) if light_cell(probe_a[0], probe_a[2]) else (tone_b, tone_a)
    ratio = light_tone / max(dark_tone, 1.0e-6)
    check("surface: Terrain Checker over a palette draws the checker (light over dark tone of adjacent cells about 0.75 / 0.45)",
          abs((ratio / TONE_RATIO) - 1.0) < 0.05, f"tones {tone_a:.4f}, {tone_b:.4f}, ratio {ratio:.4f}")

    # The palette is scene content like a mesh's material: deleting a palette material from the library keeps the
    # entry and the look; undo lists the material in the library again.
    editor.call("delete_nodes", {"scene_name": scene, "ids": [ids[names[0]]]})
    editor.wait_idle()
    deleted_state = terrain_get_named(editor, scene, SURFACE_NAME)
    in_library = [m.get("name") for m in editor.call("get_scene_materials", {"scene_name": scene}).get("materials", [])]
    base_deleted = surface_line(editor, scene, "surface_base_deleted.pfm", SHADER_DEBUG_BASE_COLOR)
    worst_deleted, at_deleted = color_error(base_deleted, samples, palette_colors)
    check("surface: deleting entry 0's material from the library keeps the entry and the look",
          (names[0] not in in_library) and (deleted_state["palette"][0]["material_name"] == names[0]) and (worst_deleted < 0.03),
          f"in library {names[0] in in_library}, palette {[e['material_name'] for e in deleted_state['palette'][:3]]}, worst error {worst_deleted:.4f} at {at_deleted}")
    kept = surface_call(editor, scene, "terrain_set_palette", entries=[names[0], names[1], names[2]], rule={"snow": 2})
    check("surface: a palette call naming the deleted material of an unchanged entry records nothing",
          (not kept.get("recorded")) and (kept["palette"][0]["material_name"] == names[0]), f"recorded {kept.get('recorded')}")
    editor.call("undo")
    editor.wait_idle()
    restored = terrain_get_named(editor, scene, SURFACE_NAME)
    materials = [m.get("name") for m in editor.call("get_scene_materials", {"scene_name": scene}).get("materials", [])]
    check("surface: undo of the delete lists the material in the library again, the entry unchanged",
          (names[0] in materials) and (restored["palette"][0]["material_name"] == names[0]),
          f"library has it {names[0] in materials}, entry 0 {restored['palette'][0]['material_name']}")
    surface_call(editor, scene, "terrain_set_palette", entries=[names[0], names[1], names[2]])

    # Refusals.
    refusals = [
        ("an unknown material", {"entries": ["No Such Material"]}),
        ("nine entries", {"entries": [None] * 9}),
        ("a rule entry of 8", {"rule": {"flat": 8}}),
        ("an unknown rule key", {"rule": {"cliff": 1}}),
        ("an entry of another type", {"entries": [1.5]})
    ]
    refused = [label for label, arguments in refusals if editor.refusal("terrain_set_palette", dict({"scene_name": scene, "terrain_name": SURFACE_NAME}, **arguments)) is not None]
    check("surface: terrain_set_palette refuses bad arguments", len(refused) == len(refusals), f"refused {refused}")

    # Save and reopen keep the palette and the rule; a palette material deleted from the library is written with the
    # scene file and is in the library again after the open.
    editor.call("delete_nodes", {"scene_name": scene, "ids": [ids[names[2]]]})
    editor.wait_idle()
    path = os.path.join(OUTPUT_DIR, "surface.glb")
    saved_state = terrain_get_named(editor, scene, SURFACE_NAME)
    save_scene(editor, scene, path)
    editor.close(scene)
    reopened = editor.load(path)
    opened_state = editor.call("terrain_get", {"scene_name": reopened, "terrain_name": SURFACE_NAME})
    check("surface: save and reopen keep the palette (by material name) and the rule",
          [e["material_name"] for e in opened_state["palette"]] == [e["material_name"] for e in saved_state["palette"]] and
          opened_state["surface_rule"] == saved_state["surface_rule"],
          json.dumps({"saved": [e["material_name"] for e in saved_state["palette"][:3]], "opened": [e["material_name"] for e in opened_state["palette"][:3]], "rule": opened_state["surface_rule"]}))
    opened_materials = [m.get("name") for m in editor.call("get_scene_materials", {"scene_name": reopened}).get("materials", [])]
    check("surface: a palette material deleted from the library before the save is in the reopened scene's library",
          names[2] in opened_materials, f"{names[2]} in library {names[2] in opened_materials}")
    base_opened = surface_line(editor, reopened, "surface_base_opened.pfm", SHADER_DEBUG_BASE_COLOR)
    worst_opened, at_opened = color_error(base_opened, samples, palette_colors)
    check("surface: the reopened terrain draws its palette", worst_opened < 0.03, f"worst error {worst_opened:.4f} at {at_opened}")
    editor.close(reopened)
    run_surface_texture(editor)
    run_surface_height_blend(editor)
    # Three open scenes exhaust the GPU timer pool (doc/plans/open_items.md "GPU timer slot pool exhausted").
    warnings = [line for line in log_problems(log_start) if "GPU timer slot pool exhausted" not in line]
    check("surface: the group logs no warning or error besides the GPU timer pool warning", warnings == [], "; ".join(warnings[:3])[:400])
    run_surface_paint(editor)


TEXTURE_SOURCE = "res/editor/assets/SM_Deccer_Cubes_Textured.glb"
TEXTURE_EYE    = [64.0, 30.0, 0.0]  # over the chunk border at world x 64, beside the imported meshes


def row_period_difference(image, world, period, straddle=None):
    """Mean color difference of the middle row's pixels and the pixel `period` metres further along world x; with
    straddle, only pairs on the two sides of that world x."""
    width, height = IMAGE_SIZE
    y = height // 2
    xs = [pixel_rgb(world, x, y)[0] for x in range(width)]
    total, count = 0.0, 0
    for x in range(width):
        target = xs[x] + period
        if (target > xs[-1]) or ((straddle is not None) and not (xs[x] < straddle < target)):
            continue
        # The pixel whose world x is nearest to the target (x grows with the pixel on a down camera).
        other = min(range(x, width), key=lambda i: abs(xs[i] - target))
        if abs(xs[other] - target) > 0.5 * abs(xs[1] - xs[0]):
            continue
        a, b = pixel_rgb(image, x, y), pixel_rgb(image, other, y)
        total += sum(abs(a[c] - b[c]) for c in range(3)) / 3.0
        count += 1
    return (total / count) if count else math.inf, count


def run_surface_texture(editor):
    scene = create_scene(editor)
    add_sun(editor, scene)
    editor.call("import_gltf", {"scene_name": scene, "path": os.path.realpath(TEXTURE_SOURCE)})
    editor.wait_idle()
    # The imported meshes stay around the origin, outside the view; the material made below uses no mesh.
    textures = editor.call("get_scene_textures", {"scene_name": scene}).get("textures", [])
    check("surface texture: the imported file gives library textures", len(textures) > 0, f"{len(textures)} textures")
    if not textures:
        editor.close(scene)
        return
    texture = textures[0].get("name")
    editor.call("terrain_create", dict(SURFACE_ARGS, scene_name=scene))
    editor.wait_idle()
    reply = editor.call("create_material", {"scene_name": scene, "name": "Surface Textured", "base_color": [1.0, 1.0, 1.0],
                                            "texture_samplers": {"base_color": {"texture": texture, "wrap": "repeat", "scale": [0.1, 0.1]}}})
    editor.wait_idle()
    material_id = reply.get("id", reply.get("material_id"))
    surface_call(editor, scene, "terrain_set_palette", entries=["Surface Textured"])
    world = surface_line(editor, scene, "texture_world.pfm", SHADER_DEBUG_WORLD_POSITION, eye=TEXTURE_EYE)
    results = {}
    for scale, period, other in ((0.1, 10.0, 4.0), (0.25, 4.0, 10.0)):
        editor.call("edit_material", {"scene_name": scene, "material_id": material_id,
                                      "texture_samplers": {"base_color": {"scale": [scale, scale]}}})
        editor.wait_idle()
        image = surface_line(editor, scene, f"texture_base_{scale}.pfm", SHADER_DEBUG_BASE_COLOR, eye=TEXTURE_EYE)
        same, same_count = row_period_difference(image, world, period)
        wrong, _ = row_period_difference(image, world, other)
        seam, seam_count = row_period_difference(image, world, period, straddle=64.0)
        results[scale] = (same, wrong, seam, same_count, seam_count)
        check(f"surface texture: UV scale {scale} tiles the terrain every {period:g} m of world x and not every {other:g} m, also across a chunk border",
              (same_count > 50) and (seam_count > 5) and (same < 0.25 * wrong) and (seam < 0.25 * wrong) and (wrong > 0.02),
              f"difference at {period:g} m {same:.4f} ({same_count} pairs), at {other:g} m {wrong:.4f}, across the border {seam:.4f} ({seam_count} pairs)")
    editor.close(scene)


# --- surface height blend -----------------------------------------------------------------------

HB_NAME  = "Height Blend Terrain"
# Four flat regions of 64 samples at 1 m: world x and z -64 .. 63.
HB_ARGS  = {"name": HB_NAME, "position": [-64.0, 0.0, -64.0], "sample_spacing": 1.0, "region_size": 64,
            "region_min": [0, 0], "region_count": [2, 2], "fill": {"kind": "flat", "height": 0.0}}
HB_EYE   = [0.0, 60.0, 0.0]
HB_SCALE = 0.1   # the layer textures and the height map repeat every 10 m of world x and z
HB_SIZE  = 64    # texels per side of the written textures
# The height map's shade per texel: sine stripes along u, so a rotation by 90 degrees turns them.
HB_HEIGHT_TEXTURE = "hb_height"
HB_LAYERS = ("HB Lower", "HB Upper")
HB_HEIGHT_MATERIAL = "HB Height"


def hb_write_source(directory):
    """hb_source.gltf: two textured layer materials of distinct tints and a material whose base color is the height
    texture, no mesh; the height texture is used by no mesh, so a Save Scene writes it for the terrain alone."""
    def write(name, shade):
        rows = [[c for x in range(HB_SIZE) for c in (shade(x, y),) * 3 + (255,)] for y in range(HB_SIZE)]
        with open(os.path.join(directory, f"{name}.png"), "wb") as handle:
            handle.write(pav.png_bytes(HB_SIZE, HB_SIZE, rows))
    write("hb_layer_lower", lambda x, y: 230 if (((x // 8) + (y // 8)) % 2) == 0 else 150)
    write("hb_layer_upper", lambda x, y: 220 if (((x + y) // 6) % 2) == 0 else 130)
    write(HB_HEIGHT_TEXTURE, lambda x, y: int(round(255.0 * (0.5 + (0.5 * math.sin((2.0 * math.pi * x) / HB_SIZE))))))
    names = ["hb_layer_lower", "hb_layer_upper", HB_HEIGHT_TEXTURE]
    document = {
        "asset":     {"version": "2.0"},
        "scene":     0,
        "scenes":    [{"nodes": []}],
        "images":    [{"name": name, "uri": f"{name}.png"} for name in names],
        "samplers":  [{"wrapS": 10497, "wrapT": 10497}],
        "textures":  [{"name": name, "source": i, "sampler": 0} for i, name in enumerate(names)],
        "materials": [
            {"name": HB_LAYERS[0], "pbrMetallicRoughness": {"baseColorFactor": [1.0, 0.35, 0.3, 1.0], "baseColorTexture": {"index": 0}}},
            {"name": HB_LAYERS[1], "pbrMetallicRoughness": {"baseColorFactor": [0.3, 1.0, 0.35, 1.0], "baseColorTexture": {"index": 1}}},
            {"name": HB_HEIGHT_MATERIAL, "pbrMetallicRoughness": {"baseColorFactor": [1.0, 1.0, 1.0, 1.0], "baseColorTexture": {"index": 2}}}
        ]
    }
    path = os.path.join(directory, "hb_source.gltf")
    with open(path, "w", encoding="utf-8") as handle:
        json.dump(document, handle)
    return path


def hb_call(editor, scene, tool, **arguments):
    reply = editor.call(tool, dict({"scene_name": scene, "terrain_name": HB_NAME}, **arguments))
    editor.wait_idle()
    return reply


def hb_image(editor, scene, name):
    return render_down(editor, scene, name, HB_EYE, shader_debug=SHADER_DEBUG_BASE_COLOR)[1]


def hb_pixels(world):
    """The pixel indices whose world position is on the terrain, 2 m inside its border."""
    width, height, values = world
    inside = []
    for i in range(width * height):
        x, z = values[4 * i], values[4 * i + 2]
        if not (math.isnan(x) or math.isnan(z)) and (-62.0 < x < 61.0) and (-62.0 < z < 61.0):
            inside.append(i)
    return inside


def hb_share(image, lower, upper, pixels):
    """Per pixel, the share of the upper reference in the image: the projection of image - lower on upper - lower;
    None where the references are within 0.05 of each other."""
    result = {}
    for i in pixels:
        d = [upper[2][4 * i + c] - lower[2][4 * i + c] for c in range(3)]
        n = sum(v * v for v in d)
        if n < 0.0025:
            continue
        result[i] = sum((image[2][4 * i + c] - lower[2][4 * i + c]) * d[c] for c in range(3)) / n
    return result


def hb_mean_difference(first, second, pixels):
    return sum(abs(first[2][4 * i + c] - second[2][4 * i + c]) for i in pixels for c in range(3)) / max(3 * len(pixels), 1)


def hb_largest_difference(first, second, pixels):
    return max((abs(first[2][4 * i + c] - second[2][4 * i + c]) for i in pixels for c in range(3)), default=math.inf)


def hb_follow(share, linear, heights, pixels):
    """(mean of share - linear over the mixed pixels of low height, over those of high height, the two counts): the
    upper entry gains where the height is low and loses where it is high when the boundary follows the height."""
    low, high = [], []
    for i in pixels:
        if (i not in share) or (i not in linear) or not (0.15 < linear[i] < 0.85):
            continue
        h = heights[2][4 * i]
        if h < 0.3:
            low.append(share[i] - linear[i])
        elif h > 0.7:
            high.append(share[i] - linear[i])
    mean = lambda values: (sum(values) / len(values)) if values else 0.0  # noqa: E731
    return mean(low), mean(high), len(low), len(high)


def run_surface_height_blend(editor):
    """The terrain's height map (doc/editor/terrain.md "Surface materials"): the palette entries meet by one height map
    in palette order; Height Influence 0, Height Blend off and no height map draw the linear mix; the order, the
    height map's transform and the texture source move the pattern; undo, redo, save and open; a palette material's
    own height texture takes no part."""
    log_start = len(pav.read_log())
    source = hb_write_source(OUTPUT_DIR)
    scene = editor.open_foreign(source)
    add_sun(editor, scene)
    textures = [t.get("name") for t in editor.call("get_scene_textures", {"scene_name": scene}).get("textures", [])]
    check("height blend: the written file gives the layer and height textures", HB_HEIGHT_TEXTURE in textures, str(textures))
    if HB_HEIGHT_TEXTURE not in textures:
        editor.close(scene)
        return
    created = editor.call("terrain_create", dict(HB_ARGS, scene_name=scene))
    editor.wait_idle()
    check("height blend: a new terrain has no height map, Height Blend on",
          (created.get("height_map", {}).get("texture") is None) and (created.get("height_blend") is True)
          and all(abs(v - HB_SCALE) < 1.0e-6 for v in created.get("height_map", {}).get("scale", [])) and (len(created.get("height_map", {}).get("scale", [])) == 2),
          json.dumps(created.get("height_map")))
    for name in HB_LAYERS + (HB_HEIGHT_MATERIAL,):
        editor.call("edit_material", {"scene_name": scene, "material_name": name, "texture_samplers": {"base_color": {"scale": [HB_SCALE, HB_SCALE]}}})
        editor.wait_idle()
    hb_call(editor, scene, "terrain_set_palette", entries=list(HB_LAYERS), rule={"flat": 0})
    # Entry 1 sprayed in with a falloff brush: its weight falls from 0.9 at the centre to 0 at 56 m.
    hb_call(editor, scene, "terrain_stroke", operation="spray", entry=1, points=[[0.0, 0.0]], radius=56.0, falloff=1.0, strength=0.9, time_step=1.0)

    world  = render_down(editor, scene, "hb_world.pfm", HB_EYE, shader_debug=SHADER_DEBUG_WORLD_POSITION)[1]
    pixels = hb_pixels(world)
    # References: each layer alone (both entries the same material) and the height texture as a base color.
    hb_call(editor, scene, "terrain_set_palette", entries=[HB_LAYERS[0], HB_LAYERS[0]])
    lower = hb_image(editor, scene, "hb_lower.pfm")
    hb_call(editor, scene, "terrain_set_palette", entries=[HB_LAYERS[1], HB_LAYERS[1]])
    upper = hb_image(editor, scene, "hb_upper.pfm")
    hb_call(editor, scene, "terrain_set_palette", entries=[HB_HEIGHT_MATERIAL, HB_HEIGHT_MATERIAL])
    heights = hb_image(editor, scene, "hb_heights.pfm")
    hb_call(editor, scene, "terrain_set_palette", entries=list(HB_LAYERS))

    linear_image = hb_image(editor, scene, "hb_linear.pfm")
    linear = hb_share(linear_image, lower, upper, pixels)
    mixed = [i for i in pixels if (i in linear) and (0.15 < linear[i] < 0.85)]
    height_values = [heights[2][4 * i] for i in pixels]
    check("height blend: (control) the view holds mixed pixels and the height reference spans low and high heights",
          (len(mixed) > 2000) and (min(height_values) < 0.1) and (max(height_values) > 0.9),
          f"{len(pixels)} terrain pixels, {len(mixed)} mixed, heights {min(height_values):.3f} .. {max(height_values):.3f}")

    # The height map: one undo entry that rebuilds nothing; the boundary follows the height pattern.
    depth = undo_depth(editor)
    set_map = hb_call(editor, scene, "terrain_set_surface", height_map=HB_HEIGHT_TEXTURE)
    check("height blend: terrain_set_surface height_map is one undo entry that rebuilds nothing and terrain_get reports it",
          set_map.get("recorded") and (set_map.get("rebuilt_chunks") == 0) and (set_map.get("rebuilt_bodies") == 0) and (undo_depth(editor) == depth + 1)
          and (set_map.get("height_map", {}).get("texture") == HB_HEIGHT_TEXTURE) and (set_map.get("height_map", {}).get("channel") == "r"),
          json.dumps({"recorded": set_map.get("recorded"), "chunks": set_map.get("rebuilt_chunks"), "height_map": set_map.get("height_map")}))
    blended = hb_image(editor, scene, "hb_blended.pfm")
    print(f"height blend images: {render_camera(editor, scene, 'hb_blended.png', down_camera(HB_EYE), shader_debug=SHADER_DEBUG_BASE_COLOR)[0]}", flush=True)
    share = hb_share(blended, lower, upper, pixels)
    on_off = hb_mean_difference(blended, linear_image, pixels)
    low, high, low_count, high_count = hb_follow(share, linear, heights, mixed)
    check("height blend: with the height map the image differs from the linear mix",
          on_off > 0.01, f"mean difference {on_off:.4f}")
    check("height blend: the boundary follows the height map: the upper entry gains among mixed pixels of low height and loses among those of high height",
          (low > 0.1) and (high < -0.1) and (low_count > 200) and (high_count > 200),
          f"upper share minus linear: low height {low:+.3f} ({low_count}), high height {high:+.3f} ({high_count})")

    # The debug modes: the height map as the blend reads it, and the entries' colors (entry 0 red, entry 1 green)
    # mixed by the weights before and after the height blend.
    debug_height  = render_down(editor, scene, "hb_debug_height.pfm", HB_EYE, shader_debug=SHADER_DEBUG_TERRAIN_HEIGHT_MAP)[1]
    debug_raw     = render_down(editor, scene, "hb_debug_weights.pfm", HB_EYE, shader_debug=SHADER_DEBUG_TERRAIN_LAYER_WEIGHTS)[1]
    debug_blended = render_down(editor, scene, "hb_debug_blend_weights.pfm", HB_EYE, shader_debug=SHADER_DEBUG_TERRAIN_LAYER_BLEND_WEIGHTS)[1]
    for name, mode in (("hb_debug_height.png", SHADER_DEBUG_TERRAIN_HEIGHT_MAP), ("hb_debug_weights.png", SHADER_DEBUG_TERRAIN_LAYER_WEIGHTS),
                       ("hb_debug_blend_weights.png", SHADER_DEBUG_TERRAIN_LAYER_BLEND_WEIGHTS)):
        print(f"height blend debug image: {render_camera(editor, scene, name, down_camera(HB_EYE), shader_debug=mode)[0]}", flush=True)
    mean = lambda values: (sum(values) / len(values)) if values else math.inf  # noqa: E731
    height_error = mean([abs(debug_height[2][4 * i] - heights[2][4 * i]) for i in pixels])
    gray_error   = max((abs(debug_height[2][4 * i] - debug_height[2][4 * i + c]) for i in pixels for c in (1, 2)), default=math.inf)
    check("debug modes: Terrain Height Map draws the height map the blend reads, as gray (mean error against the height reference under 0.02)",
          (height_error < 0.02) and (gray_error < 1.0e-6) and (len(pixels) > 2000),
          f"mean error {height_error:.4f}, largest channel difference {gray_error:.3g}")
    raw_error     = mean([abs(debug_raw[2][4 * i + 1] - linear[i]) for i in mixed])
    raw_sum_error = max((abs(debug_raw[2][4 * i] + debug_raw[2][4 * i + 1] - 1.0) for i in pixels), default=math.inf)
    raw_blue      = max((abs(debug_raw[2][4 * i + 2]) for i in pixels), default=math.inf)
    check("debug modes: Terrain Layer Weights mixes red (entry 0) and green (entry 1) by the painted weights, the height map taking no part",
          (raw_error < 0.02) and (raw_sum_error < 0.01) and (raw_blue < 1.0e-6) and (len(mixed) > 2000),
          f"green against the linear share: mean error {raw_error:.4f}; red + green - 1 at most {raw_sum_error:.3g}; blue at most {raw_blue:.3g}")
    blended_pixels = [i for i in mixed if i in share]
    blend_error    = mean([abs(debug_blended[2][4 * i + 1] - share[i]) for i in blended_pixels])
    blend_against_raw = mean([abs(debug_blended[2][4 * i + 1] - debug_raw[2][4 * i + 1]) for i in mixed])
    check("debug modes: Terrain Layer Blend Weights mixes the colors by the height blended weights: green follows the upper entry's share of the image and differs from the raw weights",
          (blend_error < 0.03) and (blend_against_raw > 0.05) and (len(blended_pixels) > 2000),
          f"green against the image's share: mean error {blend_error:.4f}; against the raw weights: mean difference {blend_against_raw:.4f}")

    # Height Influence 0 and Height Blend off: the linear mix.
    hb_call(editor, scene, "terrain_set_surface", height_influence=0.0)
    zero = hb_image(editor, scene, "hb_influence_zero.pfm")
    hb_call(editor, scene, "undo")
    hb_call(editor, scene, "terrain_set_surface", height_blend=False)
    off = hb_image(editor, scene, "hb_off.pfm")
    off_height  = render_down(editor, scene, "hb_debug_height_off.pfm", HB_EYE, shader_debug=SHADER_DEBUG_TERRAIN_HEIGHT_MAP)[1]
    off_blended = render_down(editor, scene, "hb_debug_blend_weights_off.pfm", HB_EYE, shader_debug=SHADER_DEBUG_TERRAIN_LAYER_BLEND_WEIGHTS)[1]
    check("debug modes: with Height Blend off Terrain Height Map is black and Terrain Layer Blend Weights equals Terrain Layer Weights",
          (max((abs(off_height[2][4 * i + c]) for i in pixels for c in range(3)), default=math.inf) < 1.0e-6)
          and (hb_largest_difference(off_blended, debug_raw, pixels) < 1.0e-6),
          f"height at most {max((abs(off_height[2][4 * i + c]) for i in pixels for c in range(3)), default=math.inf):.3g}, "
          f"blend weights against raw {hb_largest_difference(off_blended, debug_raw, pixels):.3g}")
    hb_call(editor, scene, "undo")
    check("height blend: Height Influence 0 draws the linear mix, as Height Blend off does (largest difference under 2e-3)",
          (hb_largest_difference(zero, linear_image, pixels) < 2.0e-3) and (hb_largest_difference(off, linear_image, pixels) < 1.0e-6),
          f"influence 0 {hb_largest_difference(zero, linear_image, pixels):.3g}, off {hb_largest_difference(off, linear_image, pixels):.3g}")

    # The order: the palette entries swapped, the painted weights kept; the upper material is now HB Lower.
    hb_call(editor, scene, "terrain_set_palette", entries=[HB_LAYERS[1], HB_LAYERS[0]])
    swapped = hb_image(editor, scene, "hb_swapped.pfm")
    print(f"height blend swapped image: {render_camera(editor, scene, 'hb_swapped.png', down_camera(HB_EYE), shader_debug=SHADER_DEBUG_BASE_COLOR)[0]}", flush=True)
    swapped_share = hb_share(swapped, lower, upper, pixels)          # the share of HB Upper, now entry 0
    swapped_linear = {i: 1.0 - v for i, v in linear.items()}       # HB Upper's linear share, now 1 - the painted weight
    swapped_low, swapped_high, swapped_low_count, swapped_high_count = hb_follow(swapped_share, swapped_linear, heights, mixed)
    check("height blend: swapping the two palette entries inverts which material fills the low parts: HB Upper loses among low heights and gains among high ones",
          (swapped_low < -0.1) and (swapped_high > 0.1) and (swapped_low_count > 200) and (swapped_high_count > 200),
          f"HB Upper share minus linear: low height {swapped_low:+.3f} (unswapped {low:+.3f}), high height {swapped_high:+.3f} (unswapped {high:+.3f})")
    hb_call(editor, scene, "undo")

    # The height map's scale and rotation change the pattern; each is one undo entry.
    scaled_reply = hb_call(editor, scene, "terrain_set_surface", height_map_scale=[2.0 * HB_SCALE, 2.0 * HB_SCALE])
    scaled = hb_image(editor, scene, "hb_scaled.pfm")
    hb_call(editor, scene, "undo")
    rotated_reply = hb_call(editor, scene, "terrain_set_surface", height_map_rotation=0.5 * math.pi)
    rotated = hb_image(editor, scene, "hb_rotated.pfm")
    hb_call(editor, scene, "undo")
    restored = hb_image(editor, scene, "hb_restored.pfm")
    check("height blend: the height map's scale and its rotation each change the pattern; undo restores it bit for bit",
          (hb_mean_difference(scaled, blended, pixels) > 0.01) and (hb_mean_difference(rotated, blended, pixels) > 0.01)
          and (hb_largest_difference(restored, blended, pixels) == 0.0) and all(abs(v - (2.0 * HB_SCALE)) < 1.0e-6 for v in scaled_reply.get("height_map", {}).get("scale", [0.0]))
          and (abs(rotated_reply.get("height_map", {}).get("rotation", 0.0) - (0.5 * math.pi)) < 1.0e-6),
          f"scaled {hb_mean_difference(scaled, blended, pixels):.4f}, rotated {hb_mean_difference(rotated, blended, pixels):.4f}, restored {hb_largest_difference(restored, blended, pixels):.3g}")

    # The texture source moves the height pattern with the layers' textures: the follow holds on the moved references.
    hb_call(editor, scene, "terrain_set_surface", texture_source="terrain_uv")
    uv_blended = hb_image(editor, scene, "hb_uv_blended.pfm")
    hb_call(editor, scene, "terrain_set_palette", entries=[HB_HEIGHT_MATERIAL, HB_HEIGHT_MATERIAL])
    uv_heights = hb_image(editor, scene, "hb_uv_heights.pfm")
    hb_call(editor, scene, "undo")
    # The layer references move too: the share is read against references taken at the terrain UV.
    hb_call(editor, scene, "terrain_set_palette", entries=[HB_LAYERS[0], HB_LAYERS[0]])
    uv_lower = hb_image(editor, scene, "hb_uv_lower.pfm")
    hb_call(editor, scene, "undo")
    hb_call(editor, scene, "terrain_set_palette", entries=[HB_LAYERS[1], HB_LAYERS[1]])
    uv_upper = hb_image(editor, scene, "hb_uv_upper.pfm")
    hb_call(editor, scene, "undo")
    uv_low, uv_high, uv_low_count, uv_high_count = hb_follow(hb_share(uv_blended, uv_lower, uv_upper, pixels), linear, uv_heights, mixed)
    hb_call(editor, scene, "undo")
    check("height blend: the terrain UV texture source moves the height pattern with the layer textures (the boundary follows the moved height reference)",
          (hb_mean_difference(uv_heights, heights, pixels) > 0.05) and (uv_low > 0.1) and (uv_high < -0.1) and (uv_low_count > 200) and (uv_high_count > 200),
          f"height reference moved {hb_mean_difference(uv_heights, heights, pixels):.4f}, follow low {uv_low:+.3f} ({uv_low_count}), high {uv_high:+.3f} ({uv_high_count})")

    # A palette material's own Detail Blend height texture takes no part.
    for name in HB_LAYERS:
        editor.call("edit_material", {"scene_name": scene, "material_name": name, "detail_blend_height_channel": "g",
                                      "texture_samplers": {"detail_blend": {"texture": "hb_layer_lower", "scale": [0.37, 0.37]}}})
        editor.wait_idle()
    own_heights = hb_image(editor, scene, "hb_own_heights.pfm")
    check("height blend: the palette materials' own Detail Blend height textures change nothing",
          hb_largest_difference(own_heights, blended, pixels) == 0.0, f"largest difference {hb_largest_difference(own_heights, blended, pixels):.3g}")

    # No height map: the linear mix, Height Blend still on; undo and redo.
    cleared = hb_call(editor, scene, "terrain_set_surface", height_map=None)
    no_map = hb_image(editor, scene, "hb_no_map.pfm")
    hb_call(editor, scene, "undo")
    undone_map = terrain_get_named(editor, scene, HB_NAME).get("height_map", {})
    undone_image = hb_image(editor, scene, "hb_no_map_undone.pfm")
    hb_call(editor, scene, "redo")
    redone_map = terrain_get_named(editor, scene, HB_NAME).get("height_map", {})
    redone_image = hb_image(editor, scene, "hb_no_map_redone.pfm")
    check("height blend: without a height map the terrain draws the linear mix with Height Blend on; undo gives the height map and its image back, redo clears it",
          (cleared.get("height_blend") is True) and (cleared.get("height_map", {}).get("texture") is None) and (hb_largest_difference(no_map, linear_image, pixels) < 1.0e-6)
          and (undone_map.get("texture") == HB_HEIGHT_TEXTURE) and (hb_largest_difference(undone_image, blended, pixels) == 0.0)
          and (redone_map.get("texture") is None) and (hb_largest_difference(redone_image, linear_image, pixels) < 1.0e-6),
          f"no map {hb_largest_difference(no_map, linear_image, pixels):.3g}, undone {undone_map.get('texture')}, redone {redone_map.get('texture')}")
    hb_call(editor, scene, "undo")

    # Refusals.
    refusals = {
        "unknown texture": editor.refusal("terrain_set_surface", {"scene_name": scene, "terrain_name": HB_NAME, "height_map": "No Such Texture"}),
        "channel":         editor.refusal("terrain_set_surface", {"scene_name": scene, "terrain_name": HB_NAME, "height_channel": "x"}),
        "scale 0":         editor.refusal("terrain_set_surface", {"scene_name": scene, "terrain_name": HB_NAME, "height_map_scale": [0.0, 1.0]}),
        "offset shape":    editor.refusal("terrain_set_surface", {"scene_name": scene, "terrain_name": HB_NAME, "height_map_offset": [1.0]}),
        "texture type":    editor.refusal("terrain_set_surface", {"scene_name": scene, "terrain_name": HB_NAME, "height_map": 3})
    }
    after_refusals = terrain_get_named(editor, scene, HB_NAME).get("height_map", {})
    check("height blend: terrain_set_surface refuses an unknown texture, a bad channel, a zero scale, a bad offset and a texture of another type, and changes nothing",
          all(refusals.values()) and (after_refusals.get("texture") == HB_HEIGHT_TEXTURE),
          json.dumps({k: (v or "")[:80] for k, v in refusals.items()}))

    # The Properties rows; they leave Blend Width and Height Influence at values other than the defaults for the save.
    run_surface_height_blend_properties(editor, scene)

    # Save and open: the container names the texture; the scene file writes it although no mesh uses it.
    hb_call(editor, scene, "terrain_set_surface", height_channel="g", height_map_rotation=0.25, height_map_scale=[0.12, 0.08], height_map_offset=[0.3, -0.2])
    saved_state = terrain_get_named(editor, scene, HB_NAME)
    saved_image = hb_image(editor, scene, "hb_saved.pfm")
    path = os.path.join(OUTPUT_DIR, "height_blend.glb")
    save_scene(editor, scene, path)
    stored_meta = read_container(container_of(path))[0].get(HB_NAME, (None, {}, None))[1]
    stored = stored_meta.get("height_map")
    editor.close(scene)
    reopened = editor.load(path)
    opened_state = editor.call("terrain_get", {"scene_name": reopened, "terrain_name": HB_NAME})
    opened_textures = [t.get("name") for t in editor.call("get_scene_textures", {"scene_name": reopened}).get("textures", [])]
    opened_image = hb_image(editor, reopened, "hb_opened.pfm")
    check("height blend: save and open keep the height map (texture by name, channel, rotation, scale, offset) and draw it",
          (stored is not None) and (stored.get("texture") == HB_HEIGHT_TEXTURE) and (HB_HEIGHT_TEXTURE in opened_textures)
          and (opened_state.get("height_map") == saved_state.get("height_map")) and (hb_mean_difference(opened_image, saved_image, pixels) < 0.01),
          f"stored {stored}, opened {opened_state.get('height_map')}, mean difference {hb_mean_difference(opened_image, saved_image, pixels):.4g}")
    blend_keys = ("height_blend", "blend_width", "height_influence")
    check("height blend: save and open keep Height Blend, Blend Width and Height Influence (the latter two not at their defaults)",
          all(opened_state.get(key) == saved_state.get(key) for key in blend_keys) and all(stored_meta.get(key) == saved_state.get(key) for key in blend_keys)
          and (saved_state.get("blend_width") != created.get("blend_width")) and (saved_state.get("height_influence") != created.get("height_influence")),
          f"saved {[saved_state.get(k) for k in blend_keys]}, stored {[stored_meta.get(k) for k in blend_keys]}, opened {[opened_state.get(k) for k in blend_keys]}, "
          f"created {[created.get(k) for k in blend_keys]}")
    hb_call(editor, reopened, "terrain_set_surface", height_blend=False)
    path_off = os.path.join(OUTPUT_DIR, "height_blend_off.glb")
    save_scene(editor, reopened, path_off)
    editor.close(reopened)
    reopened_off = editor.load(path_off)
    off_state = editor.call("terrain_get", {"scene_name": reopened_off, "terrain_name": HB_NAME})
    check("height blend: a terrain saved with Height Blend off opens with it off, the other two settings kept",
          (off_state.get("height_blend") is False) and (off_state.get("blend_width") == saved_state.get("blend_width"))
          and (off_state.get("height_influence") == saved_state.get("height_influence")),
          f"opened {[off_state.get(k) for k in blend_keys]}")
    editor.close(reopened_off)
    path_legacy = os.path.join(OUTPUT_DIR, "height_blend_legacy.glb")
    shutil.copyfile(path, path_legacy)
    edit_terrain_meta(container_of(path), container_of(path_legacy), HB_NAME, lambda meta: {k: v for k, v in meta.items() if k != "height_map"})
    legacy = editor.load(path_legacy)
    legacy_state = editor.call("terrain_get", {"scene_name": legacy, "terrain_name": HB_NAME})
    check("height blend: a container whose terrain meta lacks height_map opens without a height map",
          legacy_state.get("height_map", {}).get("texture") is None, json.dumps(legacy_state.get("height_map")))
    editor.close(legacy)
    warnings = [line for line in log_problems(log_start) if "GPU timer slot pool exhausted" not in line]
    check("height blend: the checks log no warning or error besides the GPU timer pool warning", warnings == [], "; ".join(warnings[:3])[:400])


def run_surface_height_blend_properties(editor, scene):
    """The Properties rows Height Blend, Blend Width and Height Influence: each click or drag is one undo entry."""
    properties = "Properties"
    terrain_id = terrain_get_named(editor, scene, HB_NAME)["id"]
    editor.call("set_window_visibility", {"title": properties, "visible": True, "focus": True})
    editor.call("select_items", {"scene_name": scene, "ids": [terrain_id]})
    editor.wait_idle()
    open_terrain_groups(editor, properties)

    def row_rect(label):
        item = item_by_label(editor, properties, label)
        if item is None:
            return None
        editor.call("imgui_scroll_to_item", {"window": properties, "id": item["id"], "align": "center"})
        editor.wait_frames(2)
        item = item_by_label(editor, properties, label)
        return None if item is None else editor.call("get_imgui_item_rect", {"window": properties, "id": item["id"]})

    before = terrain_get_named(editor, scene, HB_NAME)
    steps = []
    rect = row_rect("Height Blend")
    for expected in (False, True):
        depth = undo_depth(editor)
        if rect is not None:
            editor.call("mouse_click", {"x": rect["center_x"], "y": rect["center_y"]})
            editor.wait_idle()
        steps.append(("Height Blend", terrain_get_named(editor, scene, HB_NAME).get("height_blend") == expected, undo_depth(editor) - depth))
    for label, key in (("Blend Width", "blend_width"), ("Height Influence", "height_influence")):
        depth = undo_depth(editor)
        rect = row_rect(label)
        if rect is not None:
            x, y = rect["center_x"], rect["center_y"]
            editor.call("mouse_drag", {"from": [x, y], "to": [x - 30.0, y], "frames": 10})
            editor.wait_idle()
        after = terrain_get_named(editor, scene, HB_NAME)
        steps.append((label, after.get(key) != before.get(key), undo_depth(editor) - depth))
    after = terrain_get_named(editor, scene, HB_NAME)
    check("height blend: in Properties two clicks on Height Blend turn it off and on, a drag of Blend Width and one of Height Influence change the value, each one undo entry",
          (len(steps) == 4) and all(ok and (entries == 1) for _, ok, entries in steps) and (after.get("hash") == before.get("hash")),
          f"{steps}; blend width {before.get('blend_width')} -> {after.get('blend_width')}, influence {before.get('height_influence')} -> {after.get('height_influence')}")
    editor.call("select_items", {"scene_name": scene, "ids": []})
    editor.wait_idle()


def height_at_surface(editor, scene, position):
    reply = editor.call("terrain_get_height", {"scene_name": scene, "terrain_name": SURFACE_NAME, "x": position[0], "z": position[2]})
    return None if reply.get("outside", True) else reply["surface_weights"]


# --- surface painting ---------------------------------------------------------------------------

PAINT_NAME   = "Paint Terrain"
# Two flat regions of 64 samples at 1 m: world x -64 .. 63 (region 1 from x 0), z -32 .. 31; one chunk per region.
PAINT_ARGS   = {"name": PAINT_NAME, "position": [-64.0, 0.0, -32.0], "sample_spacing": 1.0, "region_size": 64,
                "region_min": [0, 0], "region_count": [2, 1], "fill": {"kind": "flat", "height": 0.0}}
PAINT_EYE    = [0.0, 60.0, 0.0]
PAINT_COLORS = [SURFACE_MATERIALS["Surface Flat"], SURFACE_MATERIALS["Surface Steep"], SURFACE_MATERIALS["Surface Snow"], SURFACE_MATERIALS["Surface Other"]]
PAINT_P      = [-40.0, -10.0]  # region 0: paint, then unpaint
PAINT_Q      = [-20.0, 10.0]   # region 0: spray at strength 0.05, one second per dab
PAINT_Q2     = [-40.0, 15.0]   # region 0: weak spray, 1/60 s per dab
PAINT_TOOL   = [-50.0, 0.0]    # region 0: the tool's strokes
PAINT_R      = [20.0, -10.0]   # region 1: the entry removed from the palette, the region removal
PAINT_BOX    = [40.0, 10.0]    # region 1: a sleeping box
PAINT_S3     = [30.0, 15.0]    # region 1: the paint stroke of the paint-only save


# The GPU timer pool of several open scenes (doc/plans/open_items.md), the box generator's normal fallback and the
# Hotbar quad material's glTF export warning.
PAINT_KNOWN_WARNINGS = ("GPU timer slot pool exhausted", "Used fallback smooth normal")


def paint_call(editor, scene, tool, **arguments):
    reply = editor.call(tool, dict({"scene_name": scene, "terrain_name": PAINT_NAME}, **arguments))
    editor.wait_idle()
    return reply


def paint_stroke(editor, scene, operation, points, **extra):
    return paint_call(editor, scene, "terrain_stroke", **dict({"operation": operation, "points": points, "radius": 6.0, "falloff": 0.0}, **extra))


def paint_weights(editor, scene, point, name=PAINT_NAME):
    reply = editor.call("terrain_get_height", {"scene_name": scene, "terrain_name": name, "x": point[0], "z": point[1]})
    return None if reply.get("outside", True) else reply["surface_weights"]


def mean_weights(editor, scene, point):
    """The weights averaged over the 5 x 5 samples around a sample point: the spray's dither averages out."""
    total = [0.0] * 8
    for dx in range(-2, 3):
        for dz in range(-2, 3):
            weights = paint_weights(editor, scene, [point[0] + dx, point[1] + dz])
            total = [t + w for t, w in zip(total, weights)]
    return [t / 25.0 for t in total]


def paint_image(editor, scene, name):
    _, image = render_down(editor, scene, name, PAINT_EYE, shader_debug=SHADER_DEBUG_BASE_COLOR)
    return image


def paint_pixel_error(image, point, weights, colors):
    rgb = pixel_rgb(image, *project_down(PAINT_EYE, [point[0], 0.0, point[1]]))
    expected = expected_color(weights, colors + [None] * (8 - len(colors)))
    return max(abs(a - b) for a, b in zip(rgb, expected)), rgb, expected


def terrain_image_difference(first, second):
    """The largest difference of two images over the pixels finite in both (the empty background is not); infinite when
    the finite pixels differ in place or there are none."""
    a, b = first[2], second[2]
    if len(a) != len(b):
        return math.inf
    worst, count = 0.0, 0
    for x, y in zip(a, b):
        if math.isfinite(x) != math.isfinite(y):
            return math.inf
        if math.isfinite(x):
            worst = max(worst, abs(x - y))
            count += 1
    return worst if count else math.inf


def surface_items(container):
    """{(storage id, (i, j)): payload} of a container's surface items (kind 12)."""
    items, _records = pav.read_store(container)
    surfaces = {}
    for _key, (kind, _target, _stamp, meta, payload, _info) in items.items():
        if kind == 12:
            parsed = json.loads(meta)
            surfaces[(parsed["storage_id"], tuple(parsed["region"]))] = bytes(payload)
    return surfaces


def flip_surface_byte(source, destination, storage_id, region):
    """A painted sample's base entry in a surface payload set to 9: a block that does not read."""
    shutil.copyfile(source, destination)
    connection = sqlite3.connect(destination)
    try:
        for row_id, meta in connection.execute("SELECT id, meta FROM item WHERE kind = 12").fetchall():
            parsed = json.loads(meta)
            if (parsed.get("storage_id") != storage_id) or (tuple(parsed["region"]) != tuple(region)):
                continue
            payload = bytearray(connection.execute("SELECT payload FROM item_payload WHERE id = ?", (row_id,)).fetchone()[0])
            painted = next(i for i in range(12, len(payload), 4) if payload[i + 3] & 1)
            payload[painted] = 9
            connection.execute("UPDATE item_payload SET payload = ? WHERE id = ?", (bytes(payload), row_id))
            connection.commit()
            return
        raise RuntimeError(f"no surface item of region {region}")
    finally:
        connection.close()


def run_surface_paint(editor):
    """Surface strokes (doc/editor/terrain.md "Strokes", "Surface materials", "Storage"): paint, spray and unpaint over
    MCP and the Terrain tool, undo and redo, the layers kept apart, the palette rule of an empty entry, the storage."""
    log_start = len(pav.read_log())
    scene = create_scene(editor)
    add_sun(editor, scene)
    created = editor.call("terrain_create", dict(PAINT_ARGS, scene_name=scene))
    editor.wait_idle()
    chunk_count = created["chunk_count"]
    names = ["Surface Flat", "Surface Steep", "Surface Snow", "Surface Other"]
    for name, color in zip(names, PAINT_COLORS):
        editor.call("create_material", {"scene_name": scene, "name": name, "base_color": list(color), "roughness": [0.7, 0.7], "metallic": 0.0})
        editor.wait_idle()
    unpainted_hash = created["surface_hash"]

    # Painting needs a palette entry that holds a material.
    refusals = {}
    refusals["an empty palette"] = editor.refusal("terrain_stroke", {"scene_name": scene, "terrain_name": PAINT_NAME, "operation": "paint", "entry": 0, "radius": 6.0, "points": [PAINT_P]})
    for operation in ("material_smooth", "material_smudge"):
        refusals[f"{operation} with an empty palette"] = editor.refusal("terrain_stroke", {"scene_name": scene, "terrain_name": PAINT_NAME, "operation": operation, "radius": 6.0, "points": [PAINT_P]})
    paint_call(editor, scene, "terrain_set_palette", entries=names[:3], rule={"flat": 0, "steep": 1, "snow": 2})
    for label, arguments in (
        ("an entry that holds no material", {"entry": 3}),
        ("an entry of 8",                   {"entry": 8}),
        ("an entry that is not an integer", {"entry": "x"}),
        ("paint without an entry",          {"entry": None}),
        ("spray strength 20",               {"operation": "spray", "entry": 0, "strength": 20.0}),
        ("material smooth strength 20",     {"operation": "material_smooth", "strength": 20.0}),
        ("material smudge strength 20",     {"operation": "material_smudge", "strength": 20.0}),
        ("a material smudge whose first point has no quad", {"operation": "material_smudge", "points": [[-500.0, 0.0]]}),
    ):
        merged = {"scene_name": scene, "terrain_name": PAINT_NAME, "operation": "paint", "entry": 0, "radius": 6.0, "points": [PAINT_P]}
        merged.update(arguments)
        refusals[label] = editor.refusal("terrain_stroke", {key: value for key, value in merged.items() if value is not None})
    state = terrain_get_named(editor, scene, PAINT_NAME)
    check("paint: terrain_stroke refuses painting with an empty palette and with an entry that holds no material (with the reason), a bad entry and spray strength, and changes nothing",
          all(refusals.values()) and ("empty palette" in refusals["an empty palette"]) and ("holds no material" in refusals["an entry that holds no material"])
          and ("empty palette" in refusals["material_smooth with an empty palette"]) and ("empty palette" in refusals["material_smudge with an empty palette"])
          and (state["surface_hash"] == unpainted_hash) and (state["painted_sample_count"] == 0),
          json.dumps({k: (v or "")[:90] for k, v in refusals.items()}))
    paint_call(editor, scene, "terrain_set_palette", entries=names)

    # Paint: entry 3 inside the brush, the rule outside; the heights and the bodies stay.
    before = terrain_get_named(editor, scene, PAINT_NAME)
    painted = paint_stroke(editor, scene, "paint", [PAINT_P], entry=3)
    inside, outside = paint_weights(editor, scene, PAINT_P), paint_weights(editor, scene, [PAINT_P[0] + 9.0, PAINT_P[1]])
    image = paint_image(editor, scene, "paint_painted.pfm")
    error_in, rgb_in, _ = paint_pixel_error(image, PAINT_P, [0, 0, 0, 1], PAINT_COLORS)
    error_out, rgb_out, _ = paint_pixel_error(image, [PAINT_P[0] + 9.0, PAINT_P[1]], [1, 0, 0, 0], PAINT_COLORS)
    check("paint: a paint stroke gives entry 3 weight 1 inside the brush and leaves the rule's entry 0 outside; the pixels show entry 3's and entry 0's base color",
          painted.get("recorded") and (inside is not None) and (abs(inside[3] - 1.0) < 1.0e-6) and (outside is not None) and (abs(outside[0] - 1.0) < 1.0e-6)
          and (error_in < 0.03) and (error_out < 0.03) and (painted["painted_sample_count"] > 100),
          f"inside {inside}, outside {outside}, pixel in {rgb_in} ({error_in:.3f}), out {rgb_out} ({error_out:.3f}), painted {painted.get('painted_sample_count')}")
    check("paint: a paint stroke changes the surface hash and not the height hash, rebuilds no collision body and leaves no chunk collision dirty",
          (painted["surface_hash"] != before["surface_hash"]) and (painted["hash"] == before["hash"]) and (painted.get("rebuilt_bodies") == 0)
          and (painted["collision_dirty_count"] == 0) and (painted["collision_body_count"] == before["collision_body_count"]),
          f"surface changed {painted['surface_hash'] != before['surface_hash']}, heights changed {painted['hash'] != before['hash']}, bodies rebuilt {painted.get('rebuilt_bodies')}")
    paint_call(editor, scene, "undo")
    undone = terrain_get_named(editor, scene, PAINT_NAME)["surface_hash"]
    paint_call(editor, scene, "redo")
    redone = terrain_get_named(editor, scene, PAINT_NAME)["surface_hash"]
    check("paint: undo of the paint stroke restores the surface hash from before it, redo the one after it",
          (undone == before["surface_hash"]) and (redone == painted["surface_hash"]), f"undone {undone == before['surface_hash']}, redone {redone == painted['surface_hash']}")

    # Spray: strength 0.05 of a full blend per second; one second per dab adds 0.05 per dab.
    spray_before = terrain_get_named(editor, scene, PAINT_NAME)["surface_hash"]
    first = paint_stroke(editor, scene, "spray", [PAINT_Q] * 4, entry=1, strength=0.05, time_step=1.0, radius=8.0)
    mix_first = mean_weights(editor, scene, PAINT_Q)
    second = paint_stroke(editor, scene, "spray", [PAINT_Q] * 4, entry=1, strength=0.05, time_step=1.0, radius=8.0)
    mix_second = mean_weights(editor, scene, PAINT_Q)
    image = paint_image(editor, scene, "paint_spray.pfm")
    error_mix, rgb_mix, expected_mix = paint_pixel_error(image, PAINT_Q, paint_weights(editor, scene, PAINT_Q), PAINT_COLORS)
    check("paint: spray at 0.05 per second over 4 s blends entry 1 in to 0.2, a second stroke to 0.4, and the pixel shows the mix",
          first.get("recorded") and second.get("recorded") and (abs(mix_first[1] - 0.2) < 0.02) and (abs(mix_first[0] - 0.8) < 0.02)
          and (abs(mix_second[1] - 0.4) < 0.02) and (error_mix < 0.03),
          f"after one {[round(w, 3) for w in mix_first[:4]]}, after two {[round(w, 3) for w in mix_second[:4]]}, pixel {rgb_mix} vs {expected_mix}")
    weak_before = terrain_get_named(editor, scene, PAINT_NAME)["surface_hash"]
    weak = paint_stroke(editor, scene, "spray", [PAINT_Q2] * 240, entry=1, strength=0.05, time_step=1.0 / 60.0, radius=8.0)
    mix_weak = mean_weights(editor, scene, PAINT_Q2)
    check("paint: a weak spray (0.05 per second, 240 dabs of 1/60 s: under one blend unit per dab) still reaches 0.2",
          weak.get("recorded") and (abs(mix_weak[1] - 0.2) < 0.02), f"mix {[round(w, 3) for w in mix_weak[:4]]}")
    paint_call(editor, scene, "undo")
    check("paint: undo of the weak spray restores the surface hash", terrain_get_named(editor, scene, PAINT_NAME)["surface_hash"] == weak_before)
    paint_call(editor, scene, "undo")
    paint_call(editor, scene, "undo")
    sprays_undone = terrain_get_named(editor, scene, PAINT_NAME)["surface_hash"]
    paint_call(editor, scene, "redo")
    paint_call(editor, scene, "redo")
    check("paint: undo of both sprays restores the hash before them, redo the one after them",
          (sprays_undone == spray_before) and (terrain_get_named(editor, scene, PAINT_NAME)["surface_hash"] == second["surface_hash"]))

    # Unpaint: back to the rule's look.
    unpaint_before = terrain_get_named(editor, scene, PAINT_NAME)["surface_hash"]
    unpainted = paint_stroke(editor, scene, "unpaint", [PAINT_P], radius=7.0)
    back = paint_weights(editor, scene, PAINT_P)
    image = paint_image(editor, scene, "paint_unpainted.pfm")
    error_back, rgb_back, _ = paint_pixel_error(image, PAINT_P, [1, 0, 0, 0], PAINT_COLORS)
    nothing = paint_stroke(editor, scene, "unpaint", [PAINT_P], radius=7.0)
    check("paint: unpaint gives the rule's weights and look back, and an unpaint over unpainted samples records nothing",
          unpainted.get("recorded") and (abs(back[0] - 1.0) < 1.0e-6) and (error_back < 0.03) and (nothing.get("recorded") is False),
          f"weights {back}, pixel {rgb_back} ({error_back:.3f}), second recorded {nothing.get('recorded')}")
    paint_call(editor, scene, "undo")
    undone = terrain_get_named(editor, scene, PAINT_NAME)["surface_hash"]
    paint_call(editor, scene, "redo")
    check("paint: undo of the unpaint restores the painting's hash, redo the unpainted one",
          (undone == unpaint_before) and (terrain_get_named(editor, scene, PAINT_NAME)["surface_hash"] == unpainted["surface_hash"]))

    run_paint_material(editor, scene)
    run_paint_tool(editor, scene)

    # Removing an entry painted samples use: those samples draw by the rule (E5).
    removal_before = paint_stroke(editor, scene, "paint", [PAINT_R], entry=3)
    removed = paint_call(editor, scene, "terrain_set_palette", entries=names[:3])
    rule_weights = paint_weights(editor, scene, PAINT_R)
    image = paint_image(editor, scene, "paint_entry_removed.pfm")
    error_rule, rgb_rule, _ = paint_pixel_error(image, PAINT_R, [1, 0, 0, 0], PAINT_COLORS[:3])
    check("paint: clearing the painted entry 3 from the palette draws its samples by the rule (entry 0, its color) and rebuilds every chunk",
          (removed.get("rebuilt_chunks") == chunk_count) and (rule_weights is not None) and (abs(rule_weights[0] - 1.0) < 1.0e-6) and (rule_weights[3] == 0.0)
          and (error_rule < 0.03) and (removed["surface_hash"] == removal_before["surface_hash"]),
          f"rebuilt {removed.get('rebuilt_chunks')} of {chunk_count}, weights {rule_weights}, pixel {rgb_rule} ({error_rule:.3f})")
    paint_call(editor, scene, "undo")
    restored = paint_weights(editor, scene, PAINT_R)
    check("paint: undo of the clear gives the painted samples entry 3 again", (restored is not None) and (abs(restored[3] - 1.0) < 1.0e-6), str(restored))

    # Region remove and undo keep the painting.
    region_before = terrain_get_named(editor, scene, PAINT_NAME)
    paint_call(editor, scene, "terrain_remove_region", region=[1, 0])
    region_removed = terrain_get_named(editor, scene, PAINT_NAME)
    paint_call(editor, scene, "undo")
    region_back = terrain_get_named(editor, scene, PAINT_NAME)
    weights_back = paint_weights(editor, scene, PAINT_R)
    check("paint: removing a painted region and undoing it keeps its painting (surface hash, weights)",
          (region_removed["surface_hash"] != region_before["surface_hash"]) and (region_back["surface_hash"] == region_before["surface_hash"])
          and (weights_back is not None) and (abs(weights_back[3] - 1.0) < 1.0e-6),
          f"removed changed {region_removed['surface_hash'] != region_before['surface_hash']}, back {region_back['surface_hash'] == region_before['surface_hash']}, weights {weights_back}")

    # A height stroke leaves the surface map.
    raised = paint_call(editor, scene, "terrain_stroke", operation="raise", points=[[50.0, -20.0]], radius=3.0, strength=2.0, time_step=0.5)
    check("paint: a height stroke changes the height hash and leaves the surface hash",
          raised.get("recorded") and (raised["hash"] != region_back["hash"]) and (raised["surface_hash"] == region_back["surface_hash"]))

    run_paint_box(editor, scene)
    broken_start, broken_end = run_paint_storage(editor, scene, names)
    run_paint_unpainted_container(editor, names)
    log = pav.read_log()
    # The unreadable surface block logs its errors (checked above) between broken_start and broken_end.
    warnings = [line for line in (log[log_start:broken_start] + log[broken_end:]).splitlines()
                if (("] [W] [" in line) or ("] [E] [" in line)) and not any(known in line for known in PAINT_KNOWN_WARNINGS)]
    check("paint: the group logs no warning or error besides the unreadable surface block's and the known ones (GPU timer pool, the box's normals, "
          "the Hotbar's)", warnings == [], "; ".join(warnings[:3])[:400])


def run_paint_material(editor, scene):
    """Material smooth and material smudge over MCP: entry 2 up to x = -40 on the row z = -26, entry 3 from x = -39."""
    row = -26.0
    west = paint_stroke(editor, scene, "paint", [[-60.0, row]], entry=2, radius=24.0)
    # The boundary is straight over rows z -32 .. -17: a small circle's edge would leave entry 3 at -39 on the row only.
    east = paint_stroke(editor, scene, "paint", [[60.0, row]], entry=3, radius=99.5)
    boundary = terrain_get_named(editor, scene, PAINT_NAME)
    west_side, east_side = paint_weights(editor, scene, [-40.0, row]), paint_weights(editor, scene, [-39.0, row])
    check("material: the two paint strokes meet on the row: entry 2 at x -40, entry 3 at -39",
          west.get("recorded") and east.get("recorded") and (abs(west_side[2] - 1.0) < 1.0e-6) and (abs(east_side[3] - 1.0) < 1.0e-6),
          f"-40 {west_side}, -39 {east_side}")

    # Material smooth: the boundary blends on both sides, the samples away from it stay; the surface map only.
    depth = len(undo_entries(editor))
    smoothed = paint_stroke(editor, scene, "material_smooth", [[-39.5, row]] * 30, radius=4.0, falloff=0.5, strength=5.0, time_step=1.0 / 60.0)
    after = terrain_get_named(editor, scene, PAINT_NAME)
    west_side, east_side = paint_weights(editor, scene, [-40.0, row]), paint_weights(editor, scene, [-39.0, row])
    far_west, far_east = paint_weights(editor, scene, [-50.0, row]), paint_weights(editor, scene, [-29.0, row])
    entries = undo_entries(editor)
    check("material: material smooth blends the boundary on both sides (each side keeps its entry above one half and takes some of the other), "
          "leaves the samples beyond the radius, changes the surface hash only, rebuilds no body, as one undo entry",
          smoothed.get("recorded") and (0.5 < west_side[2] < 0.99) and (west_side[3] > 0.01) and (0.5 < east_side[3] < 0.99) and (east_side[2] > 0.01)
          and (abs(far_west[2] - 1.0) < 1.0e-6) and (abs(far_east[3] - 1.0) < 1.0e-6) and (after["surface_hash"] != boundary["surface_hash"])
          and (after["hash"] == boundary["hash"]) and (smoothed.get("rebuilt_bodies") == 0) and (len(entries) == depth + 1)
          and ("Terrain stroke material_smooth" in entries[-1].get("description", "")),
          f"-40 {[round(w, 3) for w in west_side[:4]]}, -39 {[round(w, 3) for w in east_side[:4]]}, depth {len(entries)} / {depth + 1}")
    paint_call(editor, scene, "undo")
    check("material: undo of the material smooth restores the surface hash", terrain_get_named(editor, scene, PAINT_NAME)["surface_hash"] == boundary["surface_hash"])

    # Material smudge from entry 2 into entry 3: the carried patch picks up the ground it passes, so entry 2 falls along
    # the drag.
    depth = len(undo_entries(editor))
    drag = [[-56.0 + float(k), row] for k in range(0, 43)]
    smudged = paint_stroke(editor, scene, "material_smudge", drag, radius=4.0, falloff=0.5, strength=2.0, time_step=1.0 / 60.0)
    after = terrain_get_named(editor, scene, PAINT_NAME)
    carried = [mean_weights(editor, scene, [x, row])[2] for x in (-36.0, -28.0, -20.0)]
    entries = undo_entries(editor)
    check("material: a material smudge dragged from entry 2 into entry 3 leaves entry 2's weight falling along the drag (at x -36, -28, -20), "
          "changes the surface hash only, as one undo entry",
          smudged.get("recorded") and (carried[0] > carried[1] > carried[2] > 0.02) and (carried[0] - carried[2] > 0.1)
          and (after["surface_hash"] != boundary["surface_hash"]) and (after["hash"] == boundary["hash"]) and (len(entries) == depth + 1)
          and ("Terrain stroke material_smudge" in entries[-1].get("description", "")),
          f"entry 2 along the drag {[round(w, 3) for w in carried]}, depth {len(entries)} / {depth + 1}")
    paint_call(editor, scene, "undo")
    check("material: undo of the material smudge restores the surface hash", terrain_get_named(editor, scene, PAINT_NAME)["surface_hash"] == boundary["surface_hash"])

    # The carried patch keeps the boundary's shape: dragged four samples with a full push and almost no pickup, the
    # boundary moves from -40 / -39 to -36 / -35, both inside the brush, where one carried mix would paint one mix.
    carried = paint_stroke(editor, scene, "material_smudge", [[-44.0 + float(k), row] for k in range(0, 5)], radius=6.0, falloff=0.0,
                           strength=0.01, time_step=0.1, shape="circle", patch_anchor="sample_grid")
    moved_west, moved_east = paint_weights(editor, scene, [-36.0, row]), paint_weights(editor, scene, [-35.0, row])
    check("material: a material smudge drag of four samples carries the entry boundary four samples and keeps it sharp "
          "(entry 2 at x -36, entry 3 at -35)",
          carried.get("recorded") and (moved_west[2] > 0.95) and (moved_east[3] > 0.95),
          f"-36 {[round(w, 3) for w in moved_west[:4]]}, -35 {[round(w, 3) for w in moved_east[:4]]}")
    if carried.get("recorded"):
        paint_call(editor, scene, "undo")
    paint_call(editor, scene, "undo")
    paint_call(editor, scene, "undo")


def run_paint_tool(editor, scene):
    """The Terrain tool's surface strokes through the input drivers."""
    viewport = isolate_viewport(editor.call, scene_name=scene)
    title, camera_name = viewport.get("title"), viewport.get("camera")
    half = math.radians(-90.0) * 0.5
    editor.call("set_node_transform", {"scene_name": scene, "node_name": camera_name, "translation": [PAINT_TOOL[0], 80.0, PAINT_TOOL[1]],
                                       "rotation_xyzw": [math.sin(half), 0.0, 0.0, math.cos(half)]})
    editor.wait_idle()
    viewport = next(v for v in editor.call("get_viewports")["viewports"] if v.get("title") == title)
    cx, cy = viewport["x"] + viewport["width"] * 0.5, viewport["y"] + viewport["height"] * 0.5
    editor.call("select_items", {"scene_name": scene, "ids": []})
    saved = tool_state(editor)
    editor.call("set_active_tool", {"tool": "terrain"})
    try:
        editor.call("terrain_set_tool_settings", {"operation": "paint", "entry": 5, "radius": 3.0, "falloff": 0.0})
        editor.call("mouse_wheel", {"x": cx, "y": cy, "dy": 0.0})
        wait_tool(editor, lambda r: r.get("brush") is not None)
        hash0 = terrain_get_named(editor, scene, PAINT_NAME)["surface_hash"]
        depth = len(undo_entries(editor))
        log_start = len(pav.read_log())
        editor.call("mouse_drag", {"from": [cx, cy], "to": [cx + 20.0, cy], "frames": 10})
        editor.wait_idle()
        refused_line = last_log_match(log_start, r"Terrain tool: the left paint stroke on '[^']*' did not begin: [^\n]*")
        check("paint tool: a left drag with an entry that holds no material begins no stroke, logs why and changes nothing",
              (refused_line is not None) and ("palette entry 5" in refused_line) and (len(undo_entries(editor)) == depth)
              and (terrain_get_named(editor, scene, PAINT_NAME)["surface_hash"] == hash0), str(refused_line))

        # The right button has its own entry: one that holds no material begins no stroke.
        editor.call("terrain_set_tool_settings", {"entry": 3, "right_operation": "paint", "right_entry": 5})
        editor.call("mouse_drag", {"from": [cx, cy], "to": [cx + 20.0, cy], "frames": 10, "button": "right", "hold": True})
        held_open = tool_state(editor).get("stroke_open")
        editor.call("mouse_release", {"button": "right"})
        editor.wait_idle()
        check("paint tool: a right drag whose own entry holds no material strokes nothing",
              (held_open is False) and (len(undo_entries(editor)) == depth) and (terrain_get_named(editor, scene, PAINT_NAME)["surface_hash"] == hash0),
              f"open while held {held_open}")

        editor.call("mouse_drag", {"from": [cx, cy], "to": [cx + 20.0, cy], "frames": 10, "hold": True})
        held = terrain_get_named(editor, scene, PAINT_NAME)["surface_hash"]
        held_tool = tool_state(editor)
        editor.call("key_press", {"key": "escape"})
        editor.call("mouse_release", {})
        editor.wait_idle()
        check("paint tool: during a held paint drag the surface has changed with nothing recorded; Escape restores the surface hash and records nothing",
              (held != hash0) and held_tool.get("stroke_open") and (held_tool.get("stroke_operation") == "paint")
              and (terrain_get_named(editor, scene, PAINT_NAME)["surface_hash"] == hash0) and (len(undo_entries(editor)) == depth),
              f"changed while held {held != hash0}, stroke {held_tool.get('stroke_operation')}, depth {len(undo_entries(editor))} / {depth}")

        heights0 = terrain_get_named(editor, scene, PAINT_NAME)["hash"]
        editor.call("mouse_drag", {"from": [cx, cy], "to": [cx + 20.0, cy], "frames": 10, "hold": True})
        editor.call("mouse_release", {})
        editor.wait_idle()
        entries = undo_entries(editor)
        after = terrain_get_named(editor, scene, PAINT_NAME)
        brush = (tool_state(editor).get("brush") or {}).get("center", [PAINT_TOOL[0], 0.0, PAINT_TOOL[1]])
        weights = paint_weights(editor, scene, [brush[0], brush[2]])
        check("paint tool: the release records one paint entry; the samples under the pointer take entry 3 and the heights stay",
              (len(entries) == depth + 1) and ("Terrain stroke paint" in entries[-1].get("description", "")) and (after["surface_hash"] != hash0)
              and (after["hash"] == heights0) and (weights is not None) and (weights[3] > 0.99),
              f"depth {len(entries)} / {depth + 1}, last {entries[-1].get('description', '')[:80] if entries else None}, weights {weights}")
        paint_call(editor, scene, "undo")
        check("paint tool: undo of the tool's paint stroke restores the surface hash", terrain_get_named(editor, scene, PAINT_NAME)["surface_hash"] == hash0)

        # A right paint drag paints the right button's own entry (2), not the left one's (3).
        editor.call("terrain_set_tool_settings", {"entry": 3, "right_operation": "paint", "right_entry": 2})
        depth = len(undo_entries(editor))
        editor.call("mouse_drag", {"from": [cx, cy], "to": [cx + 20.0, cy], "frames": 10, "button": "right"})
        editor.wait_idle()
        entries = undo_entries(editor)
        brush = (tool_state(editor).get("brush") or {}).get("center", [PAINT_TOOL[0], 0.0, PAINT_TOOL[1]])
        weights = paint_weights(editor, scene, [brush[0], brush[2]])
        check("paint tool: a right paint drag records one paint entry; the samples under the pointer take the right button's entry 2, not the left's 3",
              (len(entries) == depth + 1) and ("Terrain stroke paint" in entries[-1].get("description", "")) and (weights is not None) and (weights[2] > 0.99),
              f"depth {len(entries)} / {depth + 1}, weights {weights}")
        if len(entries) == depth + 1:
            paint_call(editor, scene, "undo")
        editor.call("terrain_set_tool_settings", {"right_entry": 5})

        # Material smudge on the left button and material smooth on the right, over a spot of entry 3 under the pointer.
        brush = (tool_state(editor).get("brush") or {}).get("center", [PAINT_TOOL[0], 0.0, PAINT_TOOL[1]])
        spot = paint_stroke(editor, scene, "paint", [[brush[0], brush[2]]], entry=3, radius=2.0)
        spot_hash = spot["surface_hash"]
        editor.call("terrain_set_tool_settings", {"operation": "material_smudge", "right_operation": "material_smooth", "spray_strength": 2.0})
        for button, operation in (("left", "material_smudge"), ("right", "material_smooth")):
            depth = len(undo_entries(editor))
            drag_arguments = {"from": [cx, cy], "to": [cx + 20.0, cy], "frames": 10, "hold": True}
            if button == "right":
                drag_arguments["button"] = "right"
            editor.call("mouse_drag", drag_arguments)
            held_tool = tool_state(editor)
            editor.call("mouse_release", {"button": button} if (button == "right") else {})
            editor.wait_idle()
            entries = undo_entries(editor)
            after = terrain_get_named(editor, scene, PAINT_NAME)
            check(f"paint tool: a {button} drag with {operation} opens that stroke and its release records one entry that changed the surface only",
                  held_tool.get("stroke_open") and (held_tool.get("stroke_button") == button) and (held_tool.get("stroke_operation") == operation)
                  and (len(entries) == depth + 1) and (f"Terrain stroke {operation}" in entries[-1].get("description", ""))
                  and (after["surface_hash"] != spot_hash) and (after["hash"] == heights0),
                  f"stroke {held_tool.get('stroke_button')} {held_tool.get('stroke_operation')}, depth {len(entries)} / {depth + 1}")
            paint_call(editor, scene, "undo")
            check(f"paint tool: undo of the tool's {operation} stroke restores the surface hash", terrain_get_named(editor, scene, PAINT_NAME)["surface_hash"] == spot_hash)
        paint_call(editor, scene, "undo")
        editor.call("terrain_set_tool_settings", {"operation": "paint", "right_operation": "paint"})

        # The palette list names the terrain it belongs to; a deleted terrain leaves it, a hover after the undo brings it back.
        terrain_id = terrain_get_named(editor, scene, PAINT_NAME)["id"]
        listed = tool_state(editor).get("palette_terrain_id")
        paint_call(editor, scene, "delete_nodes", ids=[terrain_id])
        after_delete = wait_tool(editor, lambda r: r.get("palette_terrain_id") is None).get("palette_terrain_id")
        paint_call(editor, scene, "undo")
        editor.call("mouse_wheel", {"x": cx + 1.0, "y": cy, "dy": 0.0})
        after_undo = wait_tool(editor, lambda r: r.get("palette_terrain_id") == terrain_id).get("palette_terrain_id")
        check("paint tool: the palette list belongs to the hovered terrain, drops it when the terrain is deleted and takes it again by hover after the undo",
              (listed == terrain_id) and (after_delete is None) and (after_undo == terrain_id), f"listed {listed}, after delete {after_delete}, after undo {after_undo} (id {terrain_id})")
    finally:
        for button in editor.call("get_input_state").get("buttons", []):
            editor.call("mouse_release", {"button": button})
        editor.call("set_active_tool", {"tool": None})
        editor.call("terrain_set_tool_settings", {key: saved[key] for key in ("operation", "right_operation", "radius", "strength", "falloff", "entry", "spray_strength")})
        editor.wait_idle()


def run_paint_box(editor, scene):
    """A paint stroke under a sleeping box rebuilds no body and leaves the box asleep where it lay."""
    editor.call("advance_time", {"mode": "manual"})
    try:
        box = drop_box(editor, scene, "paint box", PAINT_BOX[0], 2.0, PAINT_BOX[1])
        play_until_asleep(editor, scene, box)
        state = body_state(editor, scene, box)
        log_start = len(pav.read_log())
        stroke_reply = paint_stroke(editor, scene, "paint", [PAINT_BOX], entry=2, radius=5.0)
        after = body_state(editor, scene, box)
        played = play_until_asleep(editor, scene, box, "revert")
    finally:
        editor.call("advance_time", {"mode": "wall_clock"})
        editor.wait_idle()
    check("paint: a paint stroke under a sleeping box rebuilds 0 collision bodies (none logged) and the box stays asleep at its position, and stays there in the play after it",
          (state.get("is_active") is False) and stroke_reply.get("recorded") and (stroke_reply.get("rebuilt_bodies") == 0)
          and ("collision of" not in pav.read_log()[log_start:]) and (after.get("is_active") is False) and (after.get("position") == state.get("position"))
          and rests_again(played, state),
          f"asleep before {state.get('is_active') is False}, rebuilt {stroke_reply.get('rebuilt_bodies')}, played {played.get('is_active')} {played.get('position')}, after {after.get('is_active')} {after.get('position')} / {state.get('position')}")


def run_paint_storage(editor, scene, names):
    path = os.path.join(OUTPUT_DIR, "paint.glb")
    container = container_of(path)
    storage_id = terrain_get_named(editor, scene, PAINT_NAME)["storage_id"]
    first = store_reply(save_scene(editor, scene, path))
    surfaces = surface_items(container)
    check("paint storage: the first save writes a surface item for each painted region (both)",
          (first.get("written_surface_count") == 2) and (sorted(region for (_owner, region) in surfaces) == [(0, 0), (1, 0)]), json.dumps(first)[:300])

    paint_call(editor, scene, "terrain_stroke", operation="raise", points=[[50.0, -20.0]], radius=3.0, strength=2.0, time_step=0.5)
    heights_only = store_reply(save_scene(editor, scene, path))
    paint_stroke(editor, scene, "paint", [PAINT_S3], entry=3, radius=4.0)
    surface_only = store_reply(save_scene(editor, scene, path))
    check("paint storage: a save after only a height stroke writes its region's heights and no surface item; after only a paint stroke the surface item and no heights",
          (heights_only.get("written_region_count") == 1) and (heights_only.get("written_surface_count") == 0)
          and (surface_only.get("written_region_count") == 0) and (surface_only.get("written_surface_count") == 1),
          f"height save {heights_only.get('written_region_count')} / {heights_only.get('written_surface_count')}, "
          f"paint save {surface_only.get('written_region_count')} / {surface_only.get('written_surface_count')}")

    # Region 1 unpainted: its stored surface item goes, region 0's stays.
    paint_stroke(editor, scene, "unpaint", [PAINT_R, PAINT_BOX, PAINT_S3], radius=8.0)
    cleared = store_reply(save_scene(editor, scene, path))
    surfaces = surface_items(container)
    check("paint storage: unpainting a region removes its stored surface item at the next save and keeps the other region's",
          (cleared.get("removed_item_count") == 1) and (cleared.get("written_surface_count") == 0)
          and (sorted(region for (_owner, region) in surfaces) == [(0, 0)]), f"{json.dumps(cleared)[:200]}, surface items {sorted(surfaces)}")

    saved = terrain_get_named(editor, scene, PAINT_NAME)
    image_saved = paint_image(editor, scene, "paint_saved.pfm")
    editor.close(scene)  # the caller's scene
    reopened = editor.load(path)
    opened = editor.call("terrain_get", {"scene_name": reopened, "terrain_name": PAINT_NAME})
    image_opened = paint_image(editor, reopened, "paint_opened.pfm")
    check("paint storage: save and reopen keep the surface hash, the painted sample count and the look",
          (opened["surface_hash"] == saved["surface_hash"]) and (opened["painted_sample_count"] == saved["painted_sample_count"])
          and (terrain_image_difference(image_opened, image_saved) < 1.0e-5),
          f"hash {opened['surface_hash'] == saved['surface_hash']}, painted {opened['painted_sample_count']} / {saved['painted_sample_count']}, "
          f"image difference {terrain_image_difference(image_opened, image_saved)}")
    editor.close(reopened)

    # A surface block that does not read: the region is unread, the container unreadable, saves refused.
    broken = os.path.join(OUTPUT_DIR, "paint_broken.glb")
    shutil.copyfile(path, broken)
    flip_surface_byte(container, container_of(broken), storage_id, (0, 0))
    container_bytes = file_bytes(container_of(broken))
    log_start = len(pav.read_log())
    broken_scene = editor.load(broken)
    broken_state = editor.call("terrain_get", {"scene_name": broken_scene, "terrain_name": PAINT_NAME})
    refused = store_reply(save_scene(editor, broken_scene, broken))
    check("paint storage: a surface block with an entry of 9 leaves its region unread with the reason in the log, and the save is refused with the bytes kept",
          (broken_state["storage"]["unread_regions"] == [[0, 0]]) and (broken_state["storage"]["container_unreadable"] is not None)
          and ("its surface map: entry out of range" in pav.read_log()[log_start:]) and (refused.get("outcome") == "refused") and (file_bytes(container_of(broken)) == container_bytes),
          f"unread {broken_state['storage']['unread_regions']}, outcome {refused.get('outcome')}")
    editor.close(broken_scene)
    return log_start, len(pav.read_log())


def run_paint_unpainted_container(editor, names):
    """A container saved before any painting opens with every sample unpainted."""
    scene = create_scene(editor)
    created = editor.call("terrain_create", dict(PAINT_ARGS, scene_name=scene))
    editor.wait_idle()
    for name, color in zip(names, PAINT_COLORS):
        editor.call("create_material", {"scene_name": scene, "name": name, "base_color": list(color)})
        editor.wait_idle()
    paint_call(editor, scene, "terrain_set_palette", entries=names)
    path = os.path.join(OUTPUT_DIR, "paint_before.glb")
    stored = store_reply(save_scene(editor, scene, path))
    painted = paint_stroke(editor, scene, "paint", [PAINT_P], entry=3)
    editor.close(scene)
    reopened = editor.load(path)
    opened = editor.call("terrain_get", {"scene_name": reopened, "terrain_name": PAINT_NAME})
    check("paint storage: a container saved before painting holds no surface item and opens unpainted",
          (stored.get("written_surface_count") == 0) and (surface_items(container_of(path)) == {}) and painted.get("recorded")
          and (opened["painted_sample_count"] == 0) and (opened["surface_hash"] == created["surface_hash"]),
          f"written {stored.get('written_surface_count')}, painted after open {opened['painted_sample_count']}")
    editor.close(reopened)


# --- resample -----------------------------------------------------------------------------------

RESAMPLE_NAME   = "Resample Terrain"
RESAMPLE_ORIGIN = [-128.0, 0.0, -128.0]
# 2 x 2 noise regions of 128 at 1 m (local 0 .. 255 m) of short features, so a downsample changes the drawn surface.
RESAMPLE_ARGS   = {"name": RESAMPLE_NAME, "position": RESAMPLE_ORIGIN, "sample_spacing": 1.0, "region_size": 128,
                   "region_min": [0, 0], "region_count": [2, 2],
                   "fill": {"kind": "noise", "height": 20.0, "amplitude": 6.0, "feature_size": 24.0, "octave_count": 4, "seed": 11}}
# A flat region beside them (local x 256 .. 383 m) where a box rests.
RESAMPLE_FLAT_REGION = [2, 0]
RESAMPLE_FLAT_HEIGHT = 5.0
RESAMPLE_BOX_POINT   = (RESAMPLE_ORIGIN[0] + 320.0, RESAMPLE_ORIGIN[2] + 64.0)
RESAMPLE_PAINT_POINT = [RESAMPLE_ORIGIN[0] + 60.0, RESAMPLE_ORIGIN[2] + 60.0]
RESAMPLE_EYE    = [0.0, 110.0, -150.0]
RESAMPLE_TARGET = [0.0, 0.0, 40.0]


def resample(editor, scene, direction, name=RESAMPLE_NAME):
    reply = editor.call("terrain_resample", {"scene_name": scene, "terrain_name": name, "direction": direction})
    editor.wait_idle()
    return reply


def resample_state(state):
    return (state.get("sample_spacing"), state.get("region_size"), state.get("chunk_count"), state.get("hash"), state.get("surface_hash"))


def position_difference(first, second):
    """The fraction of pixels whose world positions differ by more than 5 cm, and the mean difference in metres."""
    _w, _h, a = read_linear(first)
    _w, _h, b = read_linear(second)
    far_count = 0
    total = 0.0
    count = len(a) // 4
    for i in range(count):
        a_empty = any(math.isnan(a[4 * i + c]) for c in range(3))
        b_empty = any(math.isnan(b[4 * i + c]) for c in range(3))
        if a_empty or b_empty:
            # The background without a sky reads NaN: a pixel the terrain covers in one image only is far off.
            far_count += 1 if (a_empty != b_empty) else 0
            continue
        d = max(abs(a[4 * i + c] - b[4 * i + c]) for c in range(3))
        total += d
        if d > 0.05:
            far_count += 1
    return far_count / count, total / count


def payload_region_sizes(regions, storage_id, save):
    """The region size field (bytes 8 .. 11) of the storage id's region payloads written by `save`."""
    return sorted(struct.unpack("<I", payload[8:12])[0] for (owner, _region), (payload, saved) in regions.items() if (owner == storage_id) and (saved == save))


def wait_resampled(editor, scene, spacing):
    deadline = time.monotonic() + 120.0
    while time.monotonic() < deadline:
        editor.wait_frames(2)
        state = terrain_get_named(editor, scene, RESAMPLE_NAME)
        if state.get("sample_spacing") == spacing:
            editor.wait_idle()
            return state
    return terrain_get_named(editor, scene, RESAMPLE_NAME)


def run_resample(editor):
    """Upsample and downsample (doc/editor/terrain.md "Operations"): MCP with undo and redo, the drawn surface, a box at
    rest, the Properties buttons, the refusals, save and reopen."""
    log_start = len(pav.read_log())
    scene = create_scene(editor)
    add_sun(editor, scene)
    editor.call("terrain_create", dict(RESAMPLE_ARGS, scene_name=scene))
    editor.wait_idle()
    editor.call("terrain_add_region", {"scene_name": scene, "terrain_name": RESAMPLE_NAME, "region": RESAMPLE_FLAT_REGION,
                                       "fill": {"kind": "flat", "height": RESAMPLE_FLAT_HEIGHT}})
    editor.wait_idle()
    editor.call("create_material", {"scene_name": scene, "name": "Resample Paint", "base_color": [0.8, 0.2, 0.1], "roughness": [0.7, 0.7], "metallic": 0.0})
    editor.wait_idle()
    editor.call("terrain_set_palette", {"scene_name": scene, "terrain_name": RESAMPLE_NAME, "entries": ["Resample Paint"]})
    editor.wait_idle()
    stroke(editor, scene, RESAMPLE_NAME, "paint", [RESAMPLE_PAINT_POINT], radius=10.0, falloff=0.0, entry=0)
    editor.call("terrain_set_surface", {"scene_name": scene, "terrain_name": RESAMPLE_NAME, "checker_cells": 128})
    editor.wait_idle()
    original = terrain_get_named(editor, scene, RESAMPLE_NAME)
    terrain_id = original["id"]
    region_count = original["region_count"]
    probes = [[RESAMPLE_ORIGIN[0] + 3.0 + 17.3 * k, RESAMPLE_ORIGIN[2] + 250.0 - 19.1 * k] for k in range(13)]
    probes += [[RESAMPLE_ORIGIN[0] + 127.5, RESAMPLE_ORIGIN[2] + 40.25], [RESAMPLE_ORIGIN[0] + 255.0, RESAMPLE_ORIGIN[2] + 200.0]]
    heights_before = [named_height(editor, scene, RESAMPLE_NAME, x, z) for x, z in probes]
    check("resample: the terrain is 5 regions of 128 at 1 m with 20 chunks, painted and with 128 checker cells",
          (original["sample_spacing"] == 1.0) and (original["region_size"] == 128) and (original["chunk_count"] == 20)
          and (original["painted_sample_count"] > 200) and (original["checker_cells"] == 128) and (None not in heights_before),
          f"{resample_state(original)}, painted {original['painted_sample_count']}")

    # The stroke recorded before a resample is undone after the resample's undo, on the data it was made on, and redone.
    resample(editor, scene, "upsample")
    for _ in range(3):
        editor.call("undo")
        editor.wait_idle()
    unpainted = terrain_get_named(editor, scene, RESAMPLE_NAME)
    for _ in range(3):
        editor.call("redo")
        editor.wait_idle()
    repainted = terrain_get_named(editor, scene, RESAMPLE_NAME)
    editor.call("undo")
    editor.wait_idle()
    check("resample: the paint stroke recorded before an upsample undoes after it on the original data, and redo upsamples the painted terrain again",
          (unpainted.get("painted_sample_count") == 0) and (unpainted.get("sample_spacing") == 1.0) and (unpainted.get("checker_cells") == 16)
          and (unpainted.get("hash") == original["hash"]) and (repainted.get("sample_spacing") == 0.5)
          and (repainted.get("painted_sample_count") == 4 * original["painted_sample_count"])
          and (resample_state(terrain_get_named(editor, scene, RESAMPLE_NAME)) == resample_state(original)),
          f"undone painted {unpainted.get('painted_sample_count')} spacing {unpainted.get('sample_spacing')}, redone {resample_state(repainted)}")

    # A box resting on the flat region.
    editor.call("advance_time", {"mode": "manual"})
    try:
        box = drop_box(editor, scene, "resample box", RESAMPLE_BOX_POINT[0], RESAMPLE_FLAT_HEIGHT + 3.0, RESAMPLE_BOX_POINT[1])
        play_for(editor, scene, 3.0)
        rest = body_state(editor, scene, box)
        check("resample: the box rests asleep on the flat region",
              (abs(rest["position"][1] - (RESAMPLE_FLAT_HEIGHT + BOX_HALF)) < 0.05) and (rest.get("is_active") is False), str(rest)[:200])

        render_camera(editor, scene, "resample_before.png", {"eye": RESAMPLE_EYE, "target": RESAMPLE_TARGET}, shader_debug=SHADER_DEBUG_NONE)
        positions_before, _ = render_camera(editor, scene, "resample_positions_before.pfm", {"eye": RESAMPLE_EYE, "target": RESAMPLE_TARGET},
                                            shader_debug=SHADER_DEBUG_WORLD_POSITION)
        depth = undo_depth(editor)

        # Upsample.
        up = resample(editor, scene, "upsample")
        heights_up = [named_height(editor, scene, RESAMPLE_NAME, x, z) for x, z in probes]
        height_error = max(abs(a - b) for a, b in zip(heights_before, heights_up)) if None not in heights_up else None
        check("resample: upsample halves the spacing, doubles the region size, keeps the regions and quadruples the samples and chunks, as one undo entry",
              (up.get("sample_spacing") == 0.5) and (up.get("region_size") == 256) and (up.get("regions") == original["regions"])
              and (up.get("sample_count") == 4 * original["sample_count"]) and (up.get("chunk_count") == 4 * original["chunk_count"])
              and (up.get("rebuilt_chunks") == up.get("chunk_count")) and (undo_depth(editor) == depth + 1),
              f"{resample_state(up)}, rebuilt {up.get('rebuilt_chunks')}, depth {undo_depth(editor)} after {depth}")
        check("resample: after the upsample every chunk has a body, none is dirty, every region is dirty for the store and the kept height range is the original's",
              (up.get("collision_body_count") == up.get("chunk_count")) and (up.get("rebuilt_bodies") == up.get("chunk_count")) and (up.get("collision_dirty_count") == 0)
              and (up["storage"]["dirty_region_count"] == region_count) and (up["storage"]["dirty_surface_region_count"] == region_count)
              and (up.get("kept_height_range") == original.get("kept_height_range")) and (up.get("kept_height_range") == [up.get("height_min"), up.get("height_max")]),
              f"bodies {up.get('collision_body_count')}, dirty {up.get('collision_dirty_count')}, storage {up.get('storage')}, range {up.get('kept_height_range')} {original.get('kept_height_range')}")
        check("resample: the upsample keeps terrain_get_height at 15 points within 0.1 mm, keeps the painting (4 samples per painted sample) and the checker cells",
              (height_error is not None) and (height_error < 1.0e-4) and (up.get("painted_sample_count") == 4 * original["painted_sample_count"])
              and (up.get("checker_cells") == 128), f"height error {height_error}, painted {up.get('painted_sample_count')}")
        up_png, _ = render_camera(editor, scene, "resample_up.png", {"eye": RESAMPLE_EYE, "target": RESAMPLE_TARGET}, shader_debug=SHADER_DEBUG_NONE)
        positions_up, _ = render_camera(editor, scene, "resample_positions_up.pfm", {"eye": RESAMPLE_EYE, "target": RESAMPLE_TARGET},
                                        shader_debug=SHADER_DEBUG_WORLD_POSITION)
        print(f"images: {os.path.join(OUTPUT_DIR, 'resample_before.png')} {up_png}", flush=True)
        far_fraction, mean_difference = position_difference(positions_before, positions_up)
        check("resample: the world positions the view draws are those from before the upsample (at most 0.5% of the pixels 5 cm off, mean under 5 mm)",
              (far_fraction <= 0.005) and (mean_difference < 0.005), f"far {far_fraction:.5f}, mean {mean_difference:.5f} m")
        stroke_reply = stroke(editor, scene, RESAMPLE_NAME, "raise", [[RESAMPLE_ORIGIN[0] + 200.0, RESAMPLE_ORIGIN[2] + 200.0]], radius=8.0, strength=2.0, time_step=0.5)
        check("resample: a stroke on the upsampled terrain is recorded and its undo restores the hash",
              stroke_reply.get("recorded") is True, str(stroke_reply.get("rebuilt_chunks")))
        editor.call("undo")
        editor.wait_idle()
        check("resample: (the stroke's undo gives the upsampled hash back)", terrain_get_named(editor, scene, RESAMPLE_NAME).get("hash") == up.get("hash"))

        with playing(editor, scene, "revert"):
            settle(editor, 2.0)
            after = body_state(editor, scene, box)
        moved = moved_by(after, rest)
        check("resample: the box resting on the terrain stays at rest in a play after the upsample (within 1 cm, asleep again)",
              (moved < 0.01) and (after.get("is_active") is False), f"moved {moved:.5f} m, {str(after)[:160]}")

        # Undo, redo, then downsample after the upsample gives the original back bit for bit.
        editor.call("undo")
        editor.wait_idle()
        undone = terrain_get_named(editor, scene, RESAMPLE_NAME)
        check("resample: undo of the upsample restores the spacing, region size, chunks, bodies, hashes and checker cells",
              (resample_state(undone) == resample_state(original)) and (undone.get("collision_body_count") == original["chunk_count"])
              and (undone.get("checker_cells") == 128) and (undone.get("kept_height_range") == original.get("kept_height_range")),
              f"{resample_state(undone)} vs {resample_state(original)}")
        editor.call("redo")
        editor.wait_idle()
        redone = terrain_get_named(editor, scene, RESAMPLE_NAME)
        check("resample: redo gives the upsampled terrain again", resample_state(redone) == resample_state(up), f"{resample_state(redone)}")
        down_of_up = resample(editor, scene, "downsample")
        check("resample: a downsample after the upsample is the original bit for bit (heights and surface map)",
              resample_state(down_of_up) == resample_state(original), f"{resample_state(down_of_up)} vs {resample_state(original)}")
        editor.call("undo")
        editor.call("undo")
        editor.wait_idle()
        check("resample: two undos return to the original", resample_state(terrain_get_named(editor, scene, RESAMPLE_NAME)) == resample_state(original))

        # Downsample of the original: the surface changes (the control of the image checks), the checker cells are clamped.
        down = resample(editor, scene, "downsample")
        check("resample: downsample doubles the spacing, halves the region size, keeps a quarter of the samples and clamps the checker cells to 64",
              (down.get("sample_spacing") == 2.0) and (down.get("region_size") == 64) and (down.get("sample_count") * 4 == original["sample_count"])
              and (down.get("chunk_count") == 5) and (down.get("checker_cells") == 64) and (down.get("hash") != original["hash"])
              and (down.get("collision_body_count") == 5),
              f"{resample_state(down)}, checker {down.get('checker_cells')}, bodies {down.get('collision_body_count')}")
        positions_down, _ = render_camera(editor, scene, "resample_positions_down.pfm", {"eye": RESAMPLE_EYE, "target": RESAMPLE_TARGET},
                                          shader_debug=SHADER_DEBUG_WORLD_POSITION)
        down_fraction, down_mean = position_difference(positions_before, positions_down)
        check("resample: (control) the positions drawn after a downsample differ from before beyond the upsample's tolerance",
              (down_fraction > 0.005) or (down_mean >= 0.005), f"far {down_fraction:.5f}, mean {down_mean:.5f} m")
        editor.call("undo")
        editor.wait_idle()
        restored = terrain_get_named(editor, scene, RESAMPLE_NAME)
        check("resample: undo of the downsample restores the original and its 128 checker cells",
              (resample_state(restored) == resample_state(original)) and (restored.get("checker_cells") == 128), f"{resample_state(restored)}")
    finally:
        editor.call("advance_time", {"mode": "wall_clock"})
        editor.wait_idle()

    # Refusals: the limits, the arguments and a chunk id; nothing changes.
    editor.call("terrain_create", {"scene_name": scene, "name": "Fine Terrain", "position": [600.0, 0.0, 0.0], "sample_spacing": 0.25,
                                   "region_size": 64, "region_count": [1, 1], "fill": {"kind": "flat", "height": 0.0}})
    editor.wait_idle()
    fine_before = terrain_get_named(editor, scene, "Fine Terrain")
    chunk_id = original["chunks"][0]["id"] if original.get("chunks") else None
    depth = undo_depth(editor)
    refusals = {
        "spacing": editor.refusal("terrain_resample", {"scene_name": scene, "terrain_name": "Fine Terrain", "direction": "upsample"}),
        "region size": editor.refusal("terrain_resample", {"scene_name": scene, "terrain_name": "Fine Terrain", "direction": "downsample"}),
        "direction": editor.refusal("terrain_resample", {"scene_name": scene, "terrain_name": RESAMPLE_NAME, "direction": "sideways"}),
        "no direction": editor.refusal("terrain_resample", {"scene_name": scene, "terrain_name": RESAMPLE_NAME}),
        "direction type": editor.refusal("terrain_resample", {"scene_name": scene, "terrain_name": RESAMPLE_NAME, "direction": 1}),
        "unknown": editor.refusal("terrain_resample", {"scene_name": scene, "terrain_name": RESAMPLE_NAME, "direction": "upsample", "factor": 2}),
        "chunk id": editor.refusal("terrain_resample", {"scene_name": scene, "terrain_id": chunk_id, "direction": "upsample"}),
    }
    check("resample: terrain_resample refuses a spacing below 0.25 m, a region size below 64, a bad or missing direction, an unknown argument and a chunk id, with the reason, changing nothing",
          all(refusals.values()) and ("sample spacing" in refusals["spacing"]) and ("region size" in refusals["region size"])
          and ("no terrain with id" in refusals["chunk id"]) and ("unknown argument" in refusals["unknown"])
          and (undo_depth(editor) == depth) and (terrain_get_named(editor, scene, "Fine Terrain").get("hash") == fine_before.get("hash"))
          and (resample_state(terrain_get_named(editor, scene, RESAMPLE_NAME)) == resample_state(original)),
          json.dumps({k: (v or "")[:100] for k, v in refusals.items()}))

    # The Properties window's buttons: disabled with the reason on the fine terrain, a click upsamples the other.
    properties = "Properties"
    editor.call("set_window_visibility", {"title": properties, "visible": True, "focus": True})
    editor.call("select_items", {"scene_name": scene, "ids": [fine_before["id"]]})
    editor.wait_idle()
    open_terrain_groups(editor, properties)
    fine_up = item_by_label(editor, properties, "Resolution.upsample")
    fine_down = item_by_label(editor, properties, "Resolution.downsample")
    editor.call("select_items", {"scene_name": scene, "ids": [terrain_id]})
    editor.wait_idle()
    button = item_by_label(editor, properties, "Resolution.upsample")
    check("resample: the Properties buttons are disabled on the 0.25 m terrain of 64 and enabled on the other",
          (fine_up is not None) and (fine_down is not None) and (button is not None) and fine_up["status"]["disabled"] and fine_down["status"]["disabled"]
          and (not button["status"]["disabled"]),
          f"{(fine_up or {}).get('status')}, {(fine_down or {}).get('status')}, {(button or {}).get('status')}")
    depth = undo_depth(editor)
    if button is not None:
        editor.call("imgui_scroll_to_item", {"window": properties, "id": button["id"]})
        editor.call("imgui_click", {"window": properties, "id": button["id"]})
    clicked = wait_resampled(editor, scene, 0.5)
    check("resample: a click on Upsample upsamples the terrain as one undo entry",
          (resample_state(clicked) == resample_state(up)) and (undo_depth(editor) == depth + 1), f"{resample_state(clicked)}, depth {undo_depth(editor)}")
    editor.call("undo")
    editor.wait_idle()
    editor.call("select_items", {"scene_name": scene, "ids": []})
    editor.wait_idle()

    # Save and reopen: the regions stored before a resample are rewritten at the new resolution, and again after its undo.
    storage_id = original["storage_id"]
    path = os.path.join(OUTPUT_DIR, "resample.glb")
    path_up = os.path.join(OUTPUT_DIR, "resample_up.glb")
    save_scene(editor, scene, path)
    _terrains, regions, _records = read_container(container_of(path))
    first_sizes = payload_region_sizes(regions, storage_id, 1)
    resample(editor, scene, "upsample")
    save_scene(editor, scene, path)
    _terrains, regions, _records = read_container(container_of(path))
    up_sizes = payload_region_sizes(regions, storage_id, 2)
    editor.call("undo")
    editor.wait_idle()
    undone_dirty = terrain_get_named(editor, scene, RESAMPLE_NAME)["storage"]
    save_scene(editor, scene, path)
    _terrains, regions, _records = read_container(container_of(path))
    undo_sizes = payload_region_sizes(regions, storage_id, 3)
    editor.call("redo")
    editor.wait_idle()
    save_scene(editor, scene, path_up)
    editor.close(scene)
    reopened = editor.load(path_up)
    stored_up = terrain_get_named(editor, reopened, RESAMPLE_NAME)
    editor.close(reopened)
    reopened = editor.load(path)
    stored_undo = terrain_get_named(editor, reopened, RESAMPLE_NAME)
    editor.close(reopened)
    check("resample: a save after the upsample rewrites every region at 256 over the regions of 128",
          (first_sizes == [128] * region_count) and (up_sizes == [256] * region_count), f"first {first_sizes}, after the upsample {up_sizes}")
    check("resample: its undo marks every region dirty, and the save after it rewrites every region at 128; that container reopens as the original",
          (undone_dirty.get("dirty_region_count") == region_count) and (undone_dirty.get("dirty_surface_region_count") == region_count)
          and (undo_sizes == [128] * region_count) and (resample_state(stored_undo) == resample_state(original)) and (stored_undo.get("checker_cells") == 128)
          and (stored_undo.get("storage", {}).get("unread_regions") == []),
          f"dirty {undone_dirty}, after the undo {undo_sizes}, reopened {resample_state(stored_undo)}")
    check("resample: the upsampled terrain saved and reopened is the upsampled one",
          (resample_state(stored_up) == resample_state(up)) and (stored_up.get("storage", {}).get("unread_regions") == []), f"reopened {resample_state(stored_up)}")

    # The scene image capture beside the open scenes' viewports exhausts the GPU timer pool (doc/plans/open_items.md "GPU timer slot pool exhausted").
    warnings = [line for line in group_warnings(log_start) if "GPU timer slot pool exhausted" not in line]
    check("resample: the group logs no warning or error besides the GPU timer pool warning", warnings == [], "; ".join(warnings[:3])[:400])
    timings = re.findall(r"Terrain (?:up|down)sample of " + RESAMPLE_NAME + r": spacing \S+ m, region size \d+, (\d+) chunks and (\d+) bodies built in ([0-9.]+) ms",
                         pav.read_log()[log_start:])
    print(f"resample timings (chunks, bodies, ms): {timings}", flush=True)


def run_resample_limit(editor):
    """17 regions of 512 would become more than 4096 x 4096 samples. Not part of a whole run: 1088 chunks for one refusal."""
    big_scene = create_scene(editor)
    big = editor.call("terrain_create", {"scene_name": big_scene, "name": "Big Terrain", "sample_spacing": 1.0, "region_size": 512,
                                         "region_count": [17, 1], "fill": {"kind": "flat", "height": 0.0}}, timeout_s=300.0)
    editor.wait_idle()
    big_refusal = editor.refusal("terrain_resample", {"scene_name": big_scene, "terrain_name": "Big Terrain", "direction": "upsample"})
    check("resample: an upsample past 4096 x 4096 samples is refused with the reason, the terrain unchanged",
          (big_refusal is not None) and ("samples" in big_refusal) and (terrain_get_named(editor, big_scene, "Big Terrain").get("hash") == big.get("hash")),
          str(big_refusal)[:200])
    editor.close(big_scene)


# --- uv (texture coordinates) --------------------------------------------------------------------

UV_NAME   = "UV Terrain"
UV_ORIGIN = [-128.0, 0.0, -128.0]
# 2 x 2 regions of 128 at 1 m (local 0 .. 255 m) of smooth noise; chunk borders at local 64 and 192, region borders at 128.
UV_ARGS   = {"name": UV_NAME, "position": UV_ORIGIN, "sample_spacing": 1.0, "region_size": 128, "region_min": [0, 0], "region_count": [2, 2],
             "fill": {"kind": "noise", "height": 0.0, "amplitude": 16.0, "feature_size": 80.0, "octave_count": 2, "seed": 11}}
UV_IMAGE  = 512
UV_EYE    = [0.0, 245.0, 0.0]
# World x (and z) of the chunk and region borders inside the terrain; lines between the cell edges of the planar map
# (cells of 8 m), and planar cell edges inside the chunks.
UV_BORDERS = [-64.0, 0.0, 64.0]
UV_GAP_OFFSETS = [-5.5, -3.5, -2.5, 2.5, 3.5, 5.5]
UV_CELL_EDGE_OFFSETS = [-24.0, -16.0, -8.0, 8.0, 16.0, 24.0]
UV_EDGE_CONTRAST = 0.06


def uv_render(editor, scene, name, shader_debug):
    path = os.path.join(OUTPUT_DIR, name)
    camera = dict(down_camera(UV_EYE), fov_y_degrees=60.0, near=0.1, far=2000.0)
    editor.call("render_scene_image", {"scene": scene, "camera": camera, "width": UV_IMAGE, "height": UV_IMAGE, "output": "linear",
                                       "color_format": "rgba32f", "msaa_samples": 0, "path": path, "shader_debug": shader_debug})
    return path, read_linear(path)


def uv_png(editor, scene, name):
    """The post-processed checker image of the down camera, for a reader."""
    path = os.path.join(OUTPUT_DIR, name)
    camera = dict(down_camera(UV_EYE), fov_y_degrees=60.0, near=0.1, far=2000.0)
    editor.call("render_scene_image", {"scene": scene, "camera": camera, "width": UV_IMAGE, "height": UV_IMAGE, "output": "png",
                                       "msaa_samples": 0, "path": path, "shader_debug": SHADER_DEBUG_TERRAIN_CHECKER})
    return path


def uv_state(editor, scene):
    return terrain_get_named(editor, scene, UV_NAME)


def uv_texture(state):
    return state.get("texture_coordinates")


def uv_line_rate(checker, positions, axis, value):
    """The share of the pixel pairs straddling world `axis` = value (0: x, columns; 2: z, rows) whose checker luminance
    differs by more than UV_EDGE_CONTRAST: a checker cell edge between them."""
    width, height, pixels = checker
    _w, _h, world = positions
    other = 2 if axis == 0 else 0
    pairs = 0
    edges = 0
    for line in range(height if axis == 0 else width):
        for step in range((width if axis == 0 else height) - 1):
            a = (line * width + step) if axis == 0 else (step * width + line)
            b = (a + 1) if axis == 0 else (a + width)
            wa = world[4 * a:4 * a + 3]
            wb = world[4 * b:4 * b + 3]
            if any(math.isnan(c) for c in wa + wb):
                continue
            if not ((wa[axis] < value) and (wb[axis] >= value)):
                continue
            # Inside the terrain along the line, away from its outer edge.
            if abs(wa[other]) > 124.0:
                break
            la = luminance(pixels[4 * a:4 * a + 3])
            lb = luminance(pixels[4 * b:4 * b + 3])
            pairs += 1
            if abs(la - lb) > UV_EDGE_CONTRAST * max(la, lb, 1.0e-6):
                edges += 1
            break
    return edges / max(pairs, 1), pairs


def uv_border_rates(checker, positions):
    """(border, gap, cell edge, border pair count): the edge share of the pixel pairs across the chunk and region
    borders, across lines between the planar map's cell edges, and across planar cell edges inside the chunks."""
    def mean_rate(offsets):
        rates = [uv_line_rate(checker, positions, axis, value + offset) for axis in (0, 2) for value in UV_BORDERS for offset in offsets]
        return sum(r for r, _ in rates) / len(rates), min(n for _, n in rates)
    border, pairs = mean_rate([0.0])
    gap, _ = mean_rate(UV_GAP_OFFSETS)
    cell_edge, _ = mean_rate(UV_CELL_EDGE_OFFSETS)
    return border, gap, cell_edge, pairs


def uv_job(state):
    return state.get("texture_coordinates_job") or {}


def uv_wait_background_idle(editor, timeout=60.0):
    """get_async_status once no background work runs: a job's state is finished a moment before its task ends."""
    deadline = time.monotonic() + timeout
    status = editor.call("get_async_status")
    while (status.get("background_idle") is not True) and (time.monotonic() < deadline):
        editor.wait_frames(1)
        status = editor.call("get_async_status")
    return status


def uv_wait_job(editor, scene, name=UV_NAME, predicate=None, timeout=300.0):
    """The terrain's state once its texture coordinate job reports finished (or `predicate` of the job holds), read
    from terrain_get frame by frame; a finished job's queued apply has settled."""
    predicate = predicate or (lambda job: job.get("state") == "finished")
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        state = terrain_get_named(editor, scene, name)
        if predicate(uv_job(state)):
            if uv_job(state).get("state") == "finished":
                editor.wait_idle()
                state = terrain_get_named(editor, scene, name)
            return state
        editor.wait_frames(1)
    raise RuntimeError(f"the texture coordinate job of {name} did not reach the awaited state")


def uv_wait_held(editor, scene, name=UV_NAME):
    return uv_wait_job(editor, scene, name, predicate=lambda job: job.get("progress", {}).get("held") is True)


def uv_generate(editor, scene, name=UV_NAME, **extra):
    """Starts a job; returns the reply of the start and the state once the job finished."""
    started = editor.call("terrain_generate_texture_coordinates", dict({"scene_name": scene, "terrain_name": name}, **extra))
    return started, uv_wait_job(editor, scene, name)


def uv_texcoord_items(path):
    items, _records = pav.read_store(container_of(path))
    return sorted(json.loads(meta)["region"] for (kind, _target, _stamp, meta, _payload, _info) in items.values() if kind == 13)


def run_uv(editor):
    """Texture coordinates (doc/editor/terrain.md "Texture coordinates"): generate over MCP, the checker image, undo and
    redo, out of date after a stroke and a region change, Upsample then Downsample, save and reopen, clear, refusals."""
    log_start = len(pav.read_log())
    scene = create_scene(editor)
    add_sun(editor, scene)
    editor.call("terrain_create", dict(UV_ARGS, scene_name=scene))
    editor.wait_idle()
    planar = uv_state(editor, scene)
    check("uv: a new terrain has no texture coordinates", (uv_texture(planar) is None) and (planar.get("chunk_count") == 16), str(uv_texture(planar)))
    before_path, before = uv_render(editor, scene, "uv_before.pfm", SHADER_DEBUG_TERRAIN_CHECKER)
    before_png = uv_png(editor, scene, "uv_before.png")
    _p, positions = uv_render(editor, scene, "uv_positions.pfm", SHADER_DEBUG_WORLD_POSITION)
    border_before, gap_before, edge_before, pairs_before = uv_border_rates(before, positions)
    check("uv: (control) on the planar map the pixel pairs across a chunk or region border and across a cell edge inside a chunk straddle a cell edge, those between cell edges do not",
          (border_before > 0.8) and (edge_before > 0.8) and (gap_before < 0.1) and (pairs_before > 100),
          f"border {border_before:.3f}, cell edges {edge_before:.3f}, gaps {gap_before:.3f}, pairs {pairs_before}")
    clear_none = editor.refusal("terrain_clear_texture_coordinates", {"scene_name": scene, "terrain_name": UV_NAME})
    check("uv: clearing a terrain without texture coordinates is refused with the reason", (clear_none is not None) and ("no generated texture coordinates" in clear_none), str(clear_none))

    # Generate (the transport method, whose report these checks read): the call returns with the job solving, the
    # terrain unchanged; the job applies one undo entry.
    depth = undo_depth(editor)
    started, generated = uv_generate(editor, scene, method="area_transport")
    check("uv: generate returns at once with the job solving and the terrain without coordinates",
          (uv_job(started).get("state") == "solving") and (uv_texture(started) is None) and (uv_job(started).get("outcome") is None),
          json.dumps(uv_job(started))[:300])
    job = uv_job(generated)
    solver = job.get("solver") or {}
    texture = uv_texture(generated) or {}
    print(f"uv solver: {json.dumps(solver)[:600]}", flush=True)
    progress = job.get("progress", {})
    check("uv: the job finishes applied, its progress at 1 after the last of its levels",
          (job.get("outcome") == "applied") and (job.get("reason") == "") and (progress.get("fraction") == 1.0)
          and (progress.get("level_count", 0) >= 2) and (progress.get("level_index") == progress.get("level_count", 0) - 1), json.dumps(job)[:300])
    quality = solver.get("quality") or {}
    check("uv: generate stores coordinates as one undo entry that rebuilds every chunk, current, with the measured area error, the solver's far below the planar one",
          (texture.get("out_of_date") is False) and (undo_depth(editor) == depth + 1) and (job.get("rebuilt_chunks") == 16)
          and (texture.get("method") == "area_transport") and (job.get("method") == "area_transport")
          and (texture.get("max_abs_log") == quality.get("max_abs_log")) and (texture.get("rms_log") == quality.get("rms_log"))
          and (solver["error"]["max_abs_log"] < 0.5 * solver["planar_error"]["max_abs_log"]) and (solver["error"]["rms_log"] < 0.5 * solver["planar_error"]["rms_log"])
          and (solver["error"]["folded_triangle_count"] == 0) and (generated["storage"]["dirty_texcoord_region_count"] == 4)
          and (generated.get("hash") == planar.get("hash")),
          f"texture {texture}, rebuilt {job.get('rebuilt_chunks')}, depth {undo_depth(editor)} after {depth}")
    generated_hash = texture.get("hash")
    after_path, after = uv_render(editor, scene, "uv_after.pfm", SHADER_DEBUG_TERRAIN_CHECKER)
    after_png = uv_png(editor, scene, "uv_after.png")
    print(f"uv images: {before_path} {before_png} {after_path} {after_png}", flush=True)
    mean_difference, _largest = image_difference([0.0 if math.isnan(v) else v for v in before[2]], [0.0 if math.isnan(v) else v for v in after[2]])
    border_after, gap_after, edge_after, pairs_after = uv_border_rates(after, positions)
    check("uv: the checker image differs from the planar one", mean_difference > 0.01, f"mean difference {mean_difference:.4f}")
    # A seam along a border would put a cell edge on about half of its pairs or more; a continuous map treats the
    # borders as the planar cell edges inside the chunks, which the map moved off the lines alike.
    check("uv: the generated checker moves the cell edges off the borders as off the cell edges inside the chunks (no discontinuity line along a border)",
          (abs(border_after - edge_after) <= 0.1) and (border_after < 0.5) and (gap_after > gap_before) and (pairs_after > 100),
          f"border {border_after:.3f}, cell edges {edge_after:.3f}, gaps {gap_after:.3f}, pairs {pairs_after}")

    # Undo draws the planar map bit for bit; redo the generated one.
    editor.call("undo")
    editor.wait_idle()
    undone = uv_state(editor, scene)
    undone_image, _i = uv_render(editor, scene, "uv_undone.pfm", SHADER_DEBUG_TERRAIN_CHECKER)
    editor.call("redo")
    editor.wait_idle()
    redone = uv_state(editor, scene)
    redone_image, _i = uv_render(editor, scene, "uv_redone.pfm", SHADER_DEBUG_TERRAIN_CHECKER)
    check("uv: undo removes the coordinates and the checker is the planar image bit for bit; redo gives the generated coordinates and image back",
          (uv_texture(undone) is None) and (file_bytes(undone_image) == file_bytes(before_path)) and ((uv_texture(redone) or {}).get("hash") == generated_hash)
          and (file_bytes(redone_image) == file_bytes(after_path)),
          f"undone {uv_texture(undone)}, redone {uv_texture(redone)}")

    # A height stroke makes them out of date and leaves them; its undo makes them current again.
    stroke_reply = stroke(editor, scene, UV_NAME, "raise", [[10.0, 10.0]], radius=12.0, strength=4.0, time_step=0.5)
    stroked = uv_texture(stroke_reply) or {}
    editor.call("undo")
    editor.wait_idle()
    unstroked = uv_texture(uv_state(editor, scene)) or {}
    check("uv: a height stroke sets out of date and keeps the coordinates; its undo clears out of date",
          (stroke_reply.get("recorded") is True) and (stroked.get("out_of_date") is True) and (stroked.get("hash") == generated_hash)
          and (unstroked.get("out_of_date") is False) and (unstroked.get("hash") == generated_hash), f"stroked {stroked}, undone {unstroked}")

    # Region add and remove.
    added = region_call(editor, "terrain_add_region", scene, [2, 0], fill={"kind": "flat", "height": 0.0}, terrain_name=UV_NAME)
    added_texture = uv_texture(added) or {}
    editor.call("undo")
    editor.wait_idle()
    unadded = uv_texture(uv_state(editor, scene)) or {}
    removed = region_call(editor, "terrain_remove_region", scene, [1, 1], terrain_name=UV_NAME)
    removed_texture = uv_texture(removed) or {}
    editor.call("undo")
    editor.wait_idle()
    unremoved = uv_texture(uv_state(editor, scene)) or {}
    check("uv: a region add and a region remove set out of date; their undos restore the coordinates bit for bit and clear it",
          (added_texture.get("out_of_date") is True) and (added_texture.get("hash") not in (None, generated_hash)) and (unadded.get("out_of_date") is False)
          and (unadded.get("hash") == generated_hash) and (removed_texture.get("out_of_date") is True) and (removed_texture.get("hash") != generated_hash)
          and (unremoved.get("out_of_date") is False) and (unremoved.get("hash") == generated_hash),
          f"added {added_texture}, undone {unadded}, removed {removed_texture}, undone {unremoved}")

    # Upsample then Downsample keeps them bit for bit, out of date; two undos make them current again.
    up = resample(editor, scene, "upsample", name=UV_NAME)
    down = resample(editor, scene, "downsample", name=UV_NAME)
    editor.call("undo")
    editor.call("undo")
    editor.wait_idle()
    unsampled = uv_texture(uv_state(editor, scene)) or {}
    up_texture = uv_texture(up) or {}
    down_texture = uv_texture(down) or {}
    check("uv: an upsample carries the coordinates (out of date), the downsample after it gives them back bit for bit, the undos current again",
          (up.get("sample_spacing") == 0.5) and (up_texture.get("out_of_date") is True) and (up_texture.get("hash") not in (None, generated_hash))
          and (up_texture.get("max_abs_log") == texture.get("max_abs_log")) and (down_texture.get("hash") == generated_hash) and (down_texture.get("out_of_date") is True)
          and (down.get("hash") == planar.get("hash")) and (unsampled.get("hash") == generated_hash) and (unsampled.get("out_of_date") is False),
          f"up {up_texture}, down {down_texture}, undone {unsampled}")

    # Storage: save, undo, save, redo, save; reopen; save, reopen.
    path = os.path.join(OUTPUT_DIR, "uv.glb")
    first = store_reply(save_scene(editor, scene, path))
    first_items = uv_texcoord_items(path)
    editor.call("undo")  # the generate
    editor.wait_idle()
    cleared_save = store_reply(save_scene(editor, scene, path))
    cleared_items = uv_texcoord_items(path)
    editor.call("redo")
    editor.wait_idle()
    third = store_reply(save_scene(editor, scene, path))
    third_items = uv_texcoord_items(path)
    regions_all = [[0, 0], [0, 1], [1, 0], [1, 1]]
    check("uv: a save writes a texture coordinate item per region; after the generate's undo a save removes them, after its redo a save writes them again",
          (first.get("written_texcoord_count") == 4) and (first_items == regions_all) and (cleared_save.get("written_texcoord_count") == 0)
          and (cleared_items == []) and (cleared_save.get("written_region_count") == 0) and (third.get("written_texcoord_count") == 4)
          and (third_items == regions_all) and (third.get("written_region_count") == 0),
          f"first {first}, cleared {cleared_save} {cleared_items}, third {third} {third_items}")
    editor.close(scene)
    reopened = editor.load(path)
    loaded = uv_state(editor, reopened)
    loaded_texture = uv_texture(loaded) or {}
    loaded_image, _i = uv_render(editor, reopened, "uv_reopened.pfm", SHADER_DEBUG_TERRAIN_CHECKER)
    resaved = store_reply(save_scene(editor, reopened, path))
    resaved_items = uv_texcoord_items(path)
    editor.close(reopened)
    reopened = editor.load(path)
    reloaded_texture = uv_texture(uv_state(editor, reopened)) or {}
    check("uv: the reopened terrain has the coordinates bit for bit, current, with the stored area error, and draws the generated image",
          (loaded_texture.get("hash") == generated_hash) and (loaded_texture.get("out_of_date") is False)
          and (loaded_texture.get("max_abs_log") == texture.get("max_abs_log")) and (loaded_texture.get("rms_log") == texture.get("rms_log"))
          and (loaded.get("storage", {}).get("unread_regions") == []) and (file_bytes(loaded_image) == file_bytes(after_path)),
          f"reopened {loaded_texture}")
    check("uv: a save of the reopened scene writes nothing and keeps the items; the next reopen has the same coordinates",
          (resaved.get("written_texcoord_count") == 0) and (resaved.get("written_region_count") == 0) and (resaved_items == regions_all)
          and (reloaded_texture.get("hash") == generated_hash), f"resaved {resaved}, reopened {reloaded_texture}")

    # Clear, and the refusals.
    depth = undo_depth(editor)
    cleared = editor.call("terrain_clear_texture_coordinates", {"scene_name": reopened, "terrain_name": UV_NAME})
    editor.wait_idle()
    check("uv: clear removes the coordinates as one undo entry that rebuilds every chunk",
          (uv_texture(cleared) is None) and (cleared.get("rebuilt_chunks") == 16) and (undo_depth(editor) == depth + 1), str(cleared.get("rebuilt_chunks")))
    chunk_id = loaded["chunks"][0]["id"] if loaded.get("chunks") else None
    depth = undo_depth(editor)
    refusals = {
        "clear again": editor.refusal("terrain_clear_texture_coordinates", {"scene_name": reopened, "terrain_name": UV_NAME}),
        "tolerance":   editor.refusal("terrain_generate_texture_coordinates", {"scene_name": reopened, "terrain_name": UV_NAME, "tolerance": 0.0}),
        "iterations":  editor.refusal("terrain_generate_texture_coordinates", {"scene_name": reopened, "terrain_name": UV_NAME, "max_iterations_per_level": 0}),
        "unknown":     editor.refusal("terrain_generate_texture_coordinates", {"scene_name": reopened, "terrain_name": UV_NAME, "levels": 3}),
        "chunk id":    editor.refusal("terrain_generate_texture_coordinates", {"scene_name": reopened, "terrain_id": chunk_id}),
        "clear chunk id": editor.refusal("terrain_clear_texture_coordinates", {"scene_name": reopened, "terrain_id": chunk_id}),
    }
    check("uv: the refusals (clear without coordinates, tolerance, iteration limit, unknown argument, a chunk id) give the reason and change nothing",
          all(refusals.values()) and ("tolerance" in refusals["tolerance"]) and ("iteration" in refusals["iterations"]) and ("unknown argument" in refusals["unknown"])
          and ("no terrain with id" in refusals["chunk id"]) and ("no terrain with id" in refusals["clear chunk id"]) and (undo_depth(editor) == depth)
          and (uv_texture(uv_state(editor, reopened)) is None),
          json.dumps({k: (v or "")[:100] for k, v in refusals.items()}))

    run_uv_jobs(editor, reopened)
    editor.close(reopened)
    run_uv_methods(editor)
    run_uv_properties(editor)
    run_uv_close(editor)
    run_uv_texture_source(editor)

    # The texture source check reopens the textured file's cubes, whose LOD chains warn (erhe.primitive, not the terrain).
    warnings = [line for line in group_warnings(log_start) if ("GPU timer slot pool exhausted" not in line) and ("[erhe.primitive.primitive] LOD chain:" not in line)]
    check("uv: the group logs no warning or error besides the GPU timer pool warning and the cubes' LOD chain warnings", warnings == [], "; ".join(warnings[:3])[:400])
    run_uv_exit(editor)


# The texture source: a palette material with a texture of 10 m period on a terrain at -120 m, a whole number of
# periods, so World XZ and the terrain UV give the same coordinate; the region border at local 128 m is not a whole
# number of periods, so a texcoord that restarted at a region border would draw a seam there.
UV_SOURCE_NAME    = "UV Source Terrain"
UV_SOURCE_ORIGIN  = [-120.0, 0.0, -120.0]
UV_SOURCE_ARGS    = dict(UV_ARGS, name=UV_SOURCE_NAME, position=UV_SOURCE_ORIGIN)
UV_SOURCE_SCALE   = 0.1
# World x (and z) of the chunk borders (local 64, 192) and the region border (local 128), and of lines between them.
UV_SOURCE_BORDERS = [-56.0, 8.0, 72.0]
UV_SOURCE_LINES   = [-100.3, -84.7, -31.9, -17.3, 31.1, 47.7, 101.3, 117.9]
# World XZ and the terrain UV differ by float rounding of the coordinate only (the translation is 12 periods): a
# filtered fetch moves by at most a step or two of the 8-bit texture.
UV_SOURCE_EQUAL   = 2.0 / 255.0


def uv_source_state(editor, scene):
    return terrain_get_named(editor, scene, UV_SOURCE_NAME)


def uv_source_image(editor, scene, name):
    return uv_render(editor, scene, name, SHADER_DEBUG_BASE_COLOR)


def uv_line_difference(image, positions, axis, value):
    """Mean luminance difference of the neighbouring pixel pairs straddling world `axis` = value (0: x, 2: z) inside
    the terrain, and the pair count."""
    width, height, pixels = image
    _w, _h, world = positions
    other = 2 if axis == 0 else 0
    total, pairs = 0.0, 0
    for line in range(height if axis == 0 else width):
        for step in range((width if axis == 0 else height) - 1):
            a = (line * width + step) if axis == 0 else (step * width + line)
            b = (a + 1) if axis == 0 else (a + width)
            wa = world[4 * a:4 * a + 3]
            wb = world[4 * b:4 * b + 3]
            if any(math.isnan(c) for c in wa + wb):
                continue
            if not ((wa[axis] < value) and (wb[axis] >= value)):
                continue
            if not (UV_SOURCE_ORIGIN[0] + 6.0 < wa[other] < UV_SOURCE_ORIGIN[0] + 250.0):
                break
            total += abs(luminance(pixels[4 * a:4 * a + 3]) - luminance(pixels[4 * b:4 * b + 3]))
            pairs += 1
            break
    return (total / pairs) if pairs else math.inf, pairs


def uv_seam_ratio(image, positions):
    """(the mean neighbour difference across the borders over that across the other lines, border pairs, line mean)."""
    borders = [uv_line_difference(image, positions, axis, value) for axis in (0, 2) for value in UV_SOURCE_BORDERS]
    lines = [uv_line_difference(image, positions, axis, value) for axis in (0, 2) for value in UV_SOURCE_LINES]
    border = sum(d for d, _ in borders) / len(borders)
    line = sum(d for d, _ in lines) / len(lines)
    return border / max(line, 1.0e-9), min(n for _, n in borders), line


def uv_jump_difference(image, positions, jump):
    """Mean luminance difference of pixel pairs `jump` metres apart along world x on the middle row: what a seam that
    moves the texture by that much would put between two neighbours."""
    width, height, pixels = image
    _w, _h, world = positions
    y = height // 2
    xs = [world[4 * (y * width + x)] for x in range(width)]
    total, count = 0.0, 0
    for x in range(width):
        if math.isnan(xs[x]) or not (UV_SOURCE_ORIGIN[0] + 6.0 < xs[x] < UV_SOURCE_ORIGIN[0] + 240.0):
            continue
        other = min(range(x, width), key=lambda i: abs(xs[i] - (xs[x] + jump)) if not math.isnan(xs[i]) else math.inf)
        a = pixels[4 * (y * width + x):4 * (y * width + x) + 3]
        b = pixels[4 * (y * width + other):4 * (y * width + other) + 3]
        total += abs(luminance(a) - luminance(b))
        count += 1
    return (total / count) if count else 0.0


def run_uv_texture_source(editor):
    """The texture source (doc/editor/terrain.md "Properties"): a textured palette drawn at World XZ, at the terrain
    UV without and with generated coordinates, undo and redo, save and reopen, a container without the field."""
    # The scene opened from the textured file keeps the textures' source bytes, so a Save Scene writes them.
    textured = os.path.join(OUTPUT_DIR, "uv_source_textured.glb")
    shutil.copyfile(TEXTURE_SOURCE, textured)
    scene = editor.open_foreign(textured)
    nodes, _roots = root_child_ids(editor, scene)
    imported = [n["id"] for n in nodes if (n.get("parent") == "root") and (n.get("type") == "Xform")]
    add_sun(editor, scene)
    textures = editor.call("get_scene_textures", {"scene_name": scene}).get("textures", [])
    check("uv source: the textured file gives library textures", len(textures) > 0, f"{len(textures)} textures")
    if not textures:
        editor.close(scene)
        return
    editor.call("terrain_create", dict(UV_SOURCE_ARGS, scene_name=scene))
    editor.wait_idle()
    editor.call("create_material", {"scene_name": scene, "name": "UV Source Textured", "base_color": [1.0, 1.0, 1.0],
                                    "texture_samplers": {"base_color": {"texture": textures[0].get("name"), "wrap": "repeat",
                                                                        "scale": [UV_SOURCE_SCALE, UV_SOURCE_SCALE]}}})
    editor.wait_idle()
    # The file's meshes move far out of the view (a delete would drop the file's library): the images show the terrain.
    for node_id in sorted(imported):
        editor.call("set_node_transform", {"scene_name": scene, "node_id": node_id, "translation": [5000.0, 0.0, 5000.0]})
    editor.wait_idle()
    editor.call("terrain_set_palette", {"scene_name": scene, "terrain_name": UV_SOURCE_NAME, "entries": ["UV Source Textured"]})
    editor.wait_idle()
    created = uv_source_state(editor, scene)
    check("uv source: a new terrain samples its palette at World XZ", created.get("texture_source") == "world_xz", str(created.get("texture_source")))
    _p, positions = uv_render(editor, scene, "uv_source_positions.pfm", SHADER_DEBUG_WORLD_POSITION)
    world_path, world = uv_source_image(editor, scene, "uv_source_world.pfm")
    world_png = uv_png_debug(editor, scene, "uv_source_world.png")

    # World XZ to the terrain UV: one undo entry, no chunk rebuilt, the same image within float rounding.
    depth = undo_depth(editor)
    switched = editor.call("terrain_set_surface", {"scene_name": scene, "terrain_name": UV_SOURCE_NAME, "texture_source": "terrain_uv"})
    editor.wait_idle()
    check("uv source: terrain_set_surface texture_source terrain_uv is one undo entry that rebuilds nothing",
          (switched.get("texture_source") == "terrain_uv") and (switched.get("recorded") is True) and (switched.get("rebuilt_chunks") == 0)
          and (switched.get("rebuilt_bodies") == 0) and (undo_depth(editor) == depth + 1),
          f"{switched.get('texture_source')} recorded {switched.get('recorded')} chunks {switched.get('rebuilt_chunks')} depth {undo_depth(editor)} after {depth}")
    planar_path, planar = uv_source_image(editor, scene, "uv_source_planar.pfm")
    planar_png = uv_png_debug(editor, scene, "uv_source_planar.png")
    finite = [i for i in range(len(world[2])) if not (math.isnan(world[2][i]) or math.isnan(planar[2][i]))]
    largest = max(abs(world[2][i] - planar[2][i]) for i in finite)
    mean = sum(abs(world[2][i] - planar[2][i]) for i in finite) / max(len(finite), 1)
    textured = max(world[2][i] for i in finite) - min(world[2][i] for i in finite)
    check(f"uv source: without generated coordinates the terrain UV draws the World XZ image within {UV_SOURCE_EQUAL:.4f} (float rounding of the coordinate), the mean under 1e-4",
          (largest <= UV_SOURCE_EQUAL) and (mean < 1.0e-4) and (textured > 0.1) and (len(finite) > 100000),
          f"largest difference {largest:.3g}, mean {mean:.3g}, value range {textured:.3f}, {len(finite)} values")
    same = editor.call("terrain_set_surface", {"scene_name": scene, "terrain_name": UV_SOURCE_NAME, "texture_source": "terrain_uv"})
    editor.wait_idle()
    refusals = {
        "name":   editor.refusal("terrain_set_surface", {"scene_name": scene, "terrain_name": UV_SOURCE_NAME, "texture_source": "terrain"}),
        "type":   editor.refusal("terrain_set_surface", {"scene_name": scene, "terrain_name": UV_SOURCE_NAME, "texture_source": 10}),
    }
    check("uv source: setting the same source records nothing; an unknown name or a number is refused with the names and changes nothing",
          (same.get("recorded") is False) and all(refusals.values()) and all("must be one of" in reason for reason in refusals.values())
          and (undo_depth(editor) == depth + 1) and (uv_source_state(editor, scene).get("texture_source") == "terrain_uv"),
          json.dumps({k: (v or "")[:120] for k, v in refusals.items()}))

    # Generated coordinates: the image changes and keeps no seam along the chunk and region borders.
    _started, generated = uv_generate(editor, scene, name=UV_SOURCE_NAME)
    check("uv source: the generate applies", uv_job(generated).get("outcome") == "applied", json.dumps(uv_job(generated))[:200])
    mapped_path, mapped = uv_source_image(editor, scene, "uv_source_mapped.pfm")
    mapped_png = uv_png_debug(editor, scene, "uv_source_mapped.png")
    print(f"uv source images: {world_png} {planar_png} {mapped_png}", flush=True)
    changed = sum(abs(planar[2][i] - mapped[2][i]) for i in finite) / max(len(finite), 1)
    check("uv source: with generated coordinates the terrain UV image differs from the planar one", changed > 0.01, f"mean difference {changed:.4f}")
    world_ratio, world_pairs, world_line = uv_seam_ratio(world, positions)
    planar_ratio, _n, _l = uv_seam_ratio(planar, positions)
    mapped_ratio, mapped_pairs, mapped_line = uv_seam_ratio(mapped, positions)
    jump = uv_jump_difference(world, positions, 8.0)
    check("uv source: (control) a seam that moved the texture by 8 m would put neighbours far further apart than neighbours across a line differ",
          jump > 3.0 * world_line, f"jump difference {jump:.4f}, neighbour difference {world_line:.4f}")
    check("uv source: neighbours across the chunk and region borders differ as across other lines, at World XZ, at the planar and at the generated terrain UV (no seam)",
          (world_ratio < 1.5) and (planar_ratio < 1.5) and (mapped_ratio < 1.5) and (world_pairs > 100) and (mapped_pairs > 100),
          f"ratios world {world_ratio:.3f}, planar {planar_ratio:.3f}, generated {mapped_ratio:.3f} (line mean {mapped_line:.4f}), pairs {mapped_pairs}")

    # Undo the generate and the source change: World XZ bit for bit; redo both: the generated image bit for bit.
    editor.call("undo")
    editor.call("undo")
    editor.wait_idle()
    undone = uv_source_state(editor, scene)
    undone_path, _i = uv_source_image(editor, scene, "uv_source_undone.pfm")
    editor.call("redo")
    editor.call("redo")
    editor.wait_idle()
    redone = uv_source_state(editor, scene)
    redone_path, _i = uv_source_image(editor, scene, "uv_source_redone.pfm")
    check("uv source: undo restores World XZ and its image bit for bit; redo gives the terrain UV and the generated image back bit for bit",
          (undone.get("texture_source") == "world_xz") and (uv_texture(undone) is None) and (file_bytes(undone_path) == file_bytes(world_path))
          and (redone.get("texture_source") == "terrain_uv") and (uv_texture(redone) is not None) and (file_bytes(redone_path) == file_bytes(mapped_path)),
          f"undone {undone.get('texture_source')}, redone {redone.get('texture_source')}")

    # Save and reopen keeps the source; a container whose meta lacks the field opens at World XZ.
    path = os.path.join(OUTPUT_DIR, "uv_source.glb")
    save_scene(editor, scene, path)
    stored = read_container(container_of(path))[0].get(UV_SOURCE_NAME, (None, {}, None))[1]
    editor.close(scene)
    reopened = editor.load(path)
    loaded = uv_source_state(editor, reopened)
    loaded_path, loaded_image = uv_source_image(editor, reopened, "uv_source_reopened.pfm")
    print(f"uv source reopened image: {uv_png_debug(editor, reopened, 'uv_source_reopened.png')}", flush=True)
    pairs = [(a, b) for a, b in zip(loaded_image[2], mapped[2]) if not (math.isnan(a) or math.isnan(b))]
    reopened_mean = sum(abs(a - b) for a, b in pairs) / max(len(pairs), 1)
    reopened_largest = max(abs(a - b) for a, b in pairs)
    # The texture reopens from the saved file with its filtering changed near the texel edges (largest difference
    # about 0.4 there); the mean stays far below that of a change of the texture source (changed above).
    check("uv source: the container stores the source; the reopened terrain samples at the terrain UV and draws the generated image (mean difference under a quarter of a source change)",
          (stored.get("texture_source") == "terrain_uv") and (loaded.get("texture_source") == "terrain_uv") and (reopened_mean < 0.25 * changed),
          f"stored {stored.get('texture_source')}, reopened {loaded.get('texture_source')}, mean difference {reopened_mean:.4g} (a source change {changed:.4g}), largest {reopened_largest:.3g}")
    editor.close(reopened)
    path_legacy = os.path.join(OUTPUT_DIR, "uv_source_legacy.glb")
    shutil.copyfile(path, path_legacy)
    edit_terrain_meta(container_of(path), container_of(path_legacy), UV_SOURCE_NAME, lambda meta: {k: v for k, v in meta.items() if k != "texture_source"})
    legacy_meta = read_container(container_of(path_legacy))[0][UV_SOURCE_NAME][1]
    legacy = editor.load(path_legacy)
    legacy_state = uv_source_state(editor, legacy)
    check("uv source: a container whose terrain meta lacks texture_source opens at World XZ",
          ("texture_source" not in legacy_meta) and (legacy_state.get("texture_source") == "world_xz") and (uv_texture(legacy_state) is not None),
          str(legacy_state.get("texture_source")))
    editor.close(legacy)


def uv_png_debug(editor, scene, name):
    """The post-processed base color image of the down camera, for a reader."""
    path = os.path.join(OUTPUT_DIR, name)
    camera = dict(down_camera(UV_EYE), fov_y_degrees=60.0, near=0.1, far=2000.0)
    editor.call("render_scene_image", {"scene": scene, "camera": camera, "width": UV_IMAGE, "height": UV_IMAGE, "output": "png",
                                       "msaa_samples": 0, "path": path, "shader_debug": SHADER_DEBUG_BASE_COLOR})
    return path


def run_uv_jobs(editor, scene):
    """Cancel and discard, made deterministic by the hold: the worker waits at the solver's first iteration."""
    depth = undo_depth(editor)
    editor.call("terrain_generate_texture_coordinates", {"scene_name": scene, "terrain_name": UV_NAME, "hold": True})
    held = uv_wait_held(editor, scene)
    held_job = uv_job(held)
    second = editor.refusal("terrain_generate_texture_coordinates", {"scene_name": scene, "terrain_name": UV_NAME})
    status = editor.call("get_async_status")
    owner = (status.get("background") or {}).get("terrain_texture_coordinates") or {}
    check("uv: a held job runs at its first iteration, a second generate is refused with the reason, and get_async_status lists it as running background work",
          (held_job.get("state") == "solving") and held_job.get("progress", {}).get("started") and (held_job["progress"]["level_index"] == 0)
          and (held_job["progress"]["iteration"] == 0) and (second is not None) and ("is running" in second) and (owner.get("running") == 1)
          and (status.get("background_idle") is False),
          f"{json.dumps(held_job.get('progress'))}, second {second}, owner {owner}")
    editor.call("terrain_cancel_texture_coordinates", {"scene_name": scene, "terrain_name": UV_NAME})
    cancelled = uv_wait_job(editor, scene)
    cancelled_job = uv_job(cancelled)
    status = uv_wait_background_idle(editor)
    no_job = editor.refusal("terrain_cancel_texture_coordinates", {"scene_name": scene, "terrain_name": UV_NAME})
    check("uv: a cancelled job finishes cancelled with the reason, applies nothing and records nothing; a cancel without a job is refused",
          (cancelled_job.get("outcome") == "cancelled") and (cancelled_job.get("reason") == "cancelled over MCP") and (uv_texture(cancelled) is None)
          and (undo_depth(editor) == depth) and ((cancelled_job.get("solver") or {}).get("cancelled") is True)
          and (status.get("background_idle") is True) and (no_job is not None) and ("no texture coordinate job" in no_job),
          f"{json.dumps(cancelled_job)[:300]}, refusal {no_job}")

    # A stroke while the job runs: the result is discarded with the reason, the stroke stays (the transport method solves faster).
    editor.call("terrain_generate_texture_coordinates", {"scene_name": scene, "terrain_name": UV_NAME, "method": "area_transport", "hold": True})
    uv_wait_held(editor, scene)
    stroke_reply = stroke(editor, scene, UV_NAME, "raise", [[-20.0, 30.0]], radius=10.0, strength=4.0, time_step=0.5)
    editor.call("terrain_release_texture_coordinates_hold", {"scene_name": scene, "terrain_name": UV_NAME})
    discarded = uv_wait_job(editor, scene)
    discarded_job = uv_job(discarded)
    check("uv: a stroke while the job solves discards the result with the reason; the terrain has no coordinates and only the stroke is recorded",
          (stroke_reply.get("recorded") is True) and (discarded_job.get("outcome") == "discarded")
          and ("changed while the solve ran" in discarded_job.get("reason", "")) and (uv_texture(discarded) is None)
          and (undo_depth(editor) == depth + 1) and ((discarded_job.get("solver") or {}).get("cancelled") is False),
          json.dumps(discarded_job)[:300])
    editor.call("undo")
    editor.wait_idle()


def uv_figures_finite(texture):
    """The record's method, area error and anisotropy of the map and of the planar map, all present and finite."""
    anisotropy = texture.get("anisotropy") or {}
    planar = texture.get("planar") or {}
    values = [texture.get("max_abs_log"), texture.get("rms_log")] + [anisotropy.get(k) for k in ("max_log", "rms_log", "flat_max_log", "flat_rms_log")]
    values += [planar.get("max_abs_log"), planar.get("rms_log")] + [(planar.get("anisotropy") or {}).get(k) for k in ("max_log", "rms_log", "flat_max_log", "flat_rms_log")]
    return (texture.get("method") in ("isotropic", "area_transport")) and all(isinstance(v, (int, float)) and math.isfinite(v) for v in values)


def run_uv_methods(editor):
    """The two methods: their records by one metric, undo and redo between them, save and reopen, the refusals of the
    method arguments. A steep tilted plane is not checked: terrain_create has no tilt and no tool makes one cheaply."""
    scene = create_scene(editor)
    add_sun(editor, scene)
    editor.call("terrain_create", dict(UV_ARGS, scene_name=scene))
    editor.wait_idle()

    depth = undo_depth(editor)
    _s, isotropic_state = uv_generate(editor, scene)
    isotropic_job = uv_job(isotropic_state)
    isotropic = uv_texture(isotropic_state) or {}
    print(f"uv isotropic: {json.dumps(isotropic)[:600]}", flush=True)
    planar = isotropic.get("planar") or {}
    check("uv: a generate without a method runs the isotropic map and records its method and finite area and anisotropy figures, the job its convergence",
          (isotropic_job.get("outcome") == "applied") and (isotropic_job.get("method") == "isotropic") and isinstance(isotropic_job.get("converged"), bool)
          and (isotropic.get("method") == "isotropic") and uv_figures_finite(isotropic) and (undo_depth(editor) == depth + 1)
          and (((isotropic_job.get("solver") or {}).get("quality") or {}).get("folded_triangle_count") == 0),
          f"{json.dumps(isotropic_job)[:400]}")
    check("uv: the isotropic map's flatness weighted anisotropy and its area error are below the planar map's",
          uv_figures_finite(isotropic)
          and (isotropic["anisotropy"]["flat_rms_log"] < planar["anisotropy"]["flat_rms_log"]) and (isotropic["rms_log"] < planar["rms_log"]),
          f"map {isotropic.get('anisotropy')} {isotropic.get('rms_log')}, planar {planar}")

    _s, transport_state = uv_generate(editor, scene, method="area_transport")
    transport_job = uv_job(transport_state)
    transport = uv_texture(transport_state) or {}
    quality = (transport_job.get("solver") or {}).get("quality") or {}
    check("uv: the transport map records its method and the figures of the common metric (the job's quality), with the same planar figures as the isotropic record",
          (transport_job.get("outcome") == "applied") and (transport.get("method") == "area_transport") and uv_figures_finite(transport)
          and (transport.get("max_abs_log") == quality.get("max_abs_log")) and (transport.get("anisotropy") == quality.get("anisotropy"))
          and (transport.get("planar") == isotropic.get("planar")) and (undo_depth(editor) == depth + 2),
          f"transport {json.dumps(transport)[:400]}, quality {quality}")
    check("uv: the isotropic map's flatness weighted anisotropy is below the transport map's",
          uv_figures_finite(transport) and uv_figures_finite(isotropic)
          and (isotropic["anisotropy"]["flat_rms_log"] < transport["anisotropy"]["flat_rms_log"]),
          f"isotropic {isotropic.get('anisotropy')}, transport {transport.get('anisotropy')}")

    # Undo and redo between the two generates restore each record.
    editor.call("undo")
    editor.wait_idle()
    undone = uv_texture(uv_state(editor, scene))
    editor.call("redo")
    editor.wait_idle()
    redone = uv_texture(uv_state(editor, scene))
    check("uv: the undo of the transport generate restores the isotropic record and coordinates, the redo the transport ones",
          (undone == isotropic) and (redone == transport), f"undone {json.dumps(undone)[:200]}, redone {json.dumps(redone)[:200]}")

    # Save and reopen keep the method and the figures.
    path = os.path.join(OUTPUT_DIR, "uv_methods.glb")
    store_reply(save_scene(editor, scene, path))
    editor.close(scene)
    reopened = editor.load(path)
    loaded = uv_texture(uv_state(editor, reopened))
    check("uv: the reopened terrain has the transport record: method, area and anisotropy figures and the planar ones",
          loaded == transport, f"loaded {json.dumps(loaded)[:300]}")

    depth = undo_depth(editor)
    job_before = uv_job(uv_state(editor, reopened))
    arguments = {"scene_name": reopened, "terrain_name": UV_NAME}
    refusals = {
        "method":          editor.refusal("terrain_generate_texture_coordinates", dict(arguments, method="planar")),
        "weight":          editor.refusal("terrain_generate_texture_coordinates", dict(arguments, isotropy_weight=3.0)),
        "negative weight": editor.refusal("terrain_generate_texture_coordinates", dict(arguments, isotropy_weight=-0.1)),
        "smoothing":       editor.refusal("terrain_generate_texture_coordinates", dict(arguments, curvature_smoothing_radius=-1.0)),
        "turning":         editor.refusal("terrain_generate_texture_coordinates", dict(arguments, curvature_turning_radius=0.0)),
        "floor":           editor.refusal("terrain_generate_texture_coordinates", dict(arguments, curvature_floor=1.5)),
        "tolerance":       editor.refusal("terrain_generate_texture_coordinates", dict(arguments, tolerance=0.1)),
        "transport weight": editor.refusal("terrain_generate_texture_coordinates", dict(arguments, method="area_transport", isotropy_weight=0.3)),
        "transport floor":  editor.refusal("terrain_generate_texture_coordinates", dict(arguments, method="area_transport", curvature_floor=0.1)),
    }
    check("uv: the refusals of the method arguments (an unknown method, the weight, the curvature parameters, an isotropic tolerance, isotropic arguments with area_transport) give the reason and change nothing",
          all(refusals.values()) and ("method" in refusals["method"]) and ("isotropy weight" in refusals["weight"])
          and ("isotropy weight" in refusals["negative weight"]) and ("smoothing radius" in refusals["smoothing"])
          and ("turning radius" in refusals["turning"]) and ("curvature floor" in refusals["floor"]) and ("tolerance" in refusals["tolerance"])
          and ("isotropic method only" in refusals["transport weight"]) and ("isotropic method only" in refusals["transport floor"])
          and (undo_depth(editor) == depth) and (uv_texture(uv_state(editor, reopened)) == transport)
          and (uv_job(uv_state(editor, reopened)) == job_before),
          f"job {json.dumps(job_before)[:100]} -> {json.dumps(uv_job(uv_state(editor, reopened)))[:100]}, "
          + json.dumps({k: (v or "")[-60:] for k, v in refusals.items()}))
    editor.close(reopened)


def uv_pick_combo_entry(editor, window, label, entry):
    """Opens the combo `label` of `window` and clicks `entry` in its popup; True when the entry was clicked."""
    combo = item_by_label(editor, window, label)
    if combo is None:
        return False
    editor.call("imgui_scroll_to_item", {"window": window, "id": combo["id"], "align": "center"})
    editor.wait_frames(2)
    combo = item_by_label(editor, window, label)
    if combo is None:
        return False
    editor.call("imgui_click", {"window": window, "id": combo["id"]})
    editor.wait_frames(2)
    popups = [w.get("name") for w in editor.call("get_imgui_windows").get("windows", []) if w.get("name", "").startswith("##Combo") and not w.get("hidden", True)]
    if not popups:
        return False
    picked = item_by_label(editor, popups[0], entry)
    if picked is None:
        return False
    editor.call("imgui_click", {"window": popups[0], "id": picked["id"]})
    editor.wait_idle()
    return True


def uv_click_generate(editor, scene, properties):
    """Clicks the Properties Generate button and returns the terrain's state once the job finished."""
    generate = uv_properties_item(editor, "Texture Coordinates.generate")
    if generate is not None:
        editor.call("imgui_scroll_to_item", {"window": properties, "id": generate["id"]})
        editor.call("imgui_click", {"window": properties, "id": generate["id"]})
    return uv_wait_job(editor, scene)


def run_uv_properties_method(editor, scene, properties):
    """The Method combo and the Isotropy slider drive the next Generate; the combo hides the slider for Area Transport."""
    slider = uv_properties_item(editor, "Texture Coordinates.isotropy")
    check("uv: the Properties Texture Coordinates row shows the Method combo and, for the default Isotropic method, the Isotropy slider",
          (uv_properties_item(editor, "Texture Coordinates.method") is not None) and (slider is not None), str(slider))
    # A click on the slider's centre sets the middle of its range.
    if slider is not None:
        editor.call("imgui_scroll_to_item", {"window": properties, "id": slider["id"], "align": "center"})
        editor.wait_frames(2)
        slider = uv_properties_item(editor, "Texture Coordinates.isotropy")
    if slider is not None:
        editor.call("imgui_click", {"window": properties, "id": slider["id"]})
        editor.wait_idle()
    weighted = uv_job(uv_click_generate(editor, scene, properties))
    weight = (weighted.get("solver") or {}).get("isotropy_weight")
    check("uv: a click on the Isotropy slider's centre and on Generate runs the isotropic map at a weight near 1",
          (weighted.get("method") == "isotropic") and (weighted.get("outcome") == "applied") and isinstance(weight, (int, float)) and (abs(weight - 1.0) < 0.1),
          f"{json.dumps(weighted)[:300]}")
    picked = uv_pick_combo_entry(editor, properties, "Texture Coordinates.method", "Area Transport")
    hidden = uv_properties_item(editor, "Texture Coordinates.isotropy") is None
    transport = uv_click_generate(editor, scene, properties)
    check("uv: a pick of Area Transport in the Method combo hides the slider, and Generate runs the transport map",
          picked and hidden and (uv_job(transport).get("method") == "area_transport") and (uv_job(transport).get("outcome") == "applied")
          and ((uv_texture(transport) or {}).get("method") == "area_transport"),
          f"picked {picked}, hidden {hidden}, {json.dumps(uv_job(transport))[:200]}")
    # Back to the default for the checks after this one.
    uv_pick_combo_entry(editor, properties, "Texture Coordinates.method", "Isotropic")


def uv_properties_item(editor, label):
    return item_by_label(editor, "Properties", label)


def run_uv_properties(editor):
    """The Properties Terrain group: Generate, the job row with its Cancel, Clear; the screenshot is kept with --keep."""
    scene = create_scene(editor)
    add_sun(editor, scene)
    # A quarter of the samples: the isotropic solves of this group are its time.
    created = editor.call("terrain_create", dict(UV_ARGS, scene_name=scene, region_size=64))
    editor.wait_idle()
    properties = "Properties"
    editor.call("set_window_visibility", {"title": properties, "visible": True, "focus": True})
    editor.call("select_items", {"scene_name": scene, "ids": [created["id"]]})
    editor.wait_idle()
    open_terrain_groups(editor, properties)
    generate = uv_properties_item(editor, "Texture Coordinates.generate")
    clear = uv_properties_item(editor, "Texture Coordinates.clear")
    check("uv: the Properties Texture Coordinates row has Generate enabled and Clear disabled on a terrain without coordinates, and no job row",
          (generate is not None) and (clear is not None) and (not generate["status"]["disabled"]) and clear["status"]["disabled"]
          and (uv_properties_item(editor, "Texture Job.cancel") is None),
          f"{(generate or {}).get('status')}, {(clear or {}).get('status')}")
    depth = undo_depth(editor)
    if generate is not None:
        editor.call("imgui_scroll_to_item", {"window": properties, "id": generate["id"]})
        editor.call("imgui_click", {"window": properties, "id": generate["id"]})
    clicked = uv_wait_job(editor, scene)
    clear = uv_properties_item(editor, "Texture Coordinates.clear")
    check("uv: a click on Generate starts a job that applies the coordinates as one undo entry; Clear is then enabled",
          (uv_job(clicked).get("outcome") == "applied") and (uv_texture(clicked) is not None) and (undo_depth(editor) == depth + 1)
          and (clear is not None) and (not clear["status"]["disabled"]), json.dumps(uv_job(clicked))[:200])
    if clear is not None:
        editor.call("imgui_scroll_to_item", {"window": properties, "id": clear["id"], "align": "center"})
    screenshot = os.path.join(OUTPUT_DIR, "uv_properties.png")
    editor.call("capture_screenshot", {"path": screenshot})
    print(f"uv properties screenshot: {screenshot}", flush=True)

    # A held job shows the progress row with Cancel, Generate disabled; a click on Cancel cancels it.
    editor.call("terrain_generate_texture_coordinates", {"scene_name": scene, "terrain_name": UV_NAME, "hold": True})
    uv_wait_held(editor, scene)
    editor.wait_frames(2)
    cancel = uv_properties_item(editor, "Texture Job.cancel")
    generate = uv_properties_item(editor, "Texture Coordinates.generate")
    if cancel is not None:
        editor.call("imgui_scroll_to_item", {"window": properties, "id": cancel["id"], "align": "center"})
    held_screenshot = os.path.join(OUTPUT_DIR, "uv_properties_held.png")
    editor.call("capture_screenshot", {"path": held_screenshot})
    if cancel is not None:
        editor.call("imgui_scroll_to_item", {"window": properties, "id": cancel["id"]})
        editor.call("imgui_click", {"window": properties, "id": cancel["id"]})
    cancelled = uv_wait_job(editor, scene)
    check("uv: while a job runs the row shows Cancel and Generate is disabled; a click on Cancel finishes it cancelled by the user, the coordinates kept",
          (cancel is not None) and (not cancel["status"]["disabled"]) and (generate is not None) and generate["status"]["disabled"]
          and (uv_job(cancelled).get("outcome") == "cancelled") and (uv_job(cancelled).get("reason") == "cancelled by the user")
          and ((uv_texture(cancelled) or {}).get("hash") == (uv_texture(clicked) or {}).get("hash")),
          f"{(cancel or {}).get('status')}, {(generate or {}).get('status')}, {json.dumps(uv_job(cancelled))[:200]}")
    run_uv_properties_method(editor, scene, properties)
    clear = uv_properties_item(editor, "Texture Coordinates.clear")
    depth = undo_depth(editor)
    if clear is not None:
        editor.call("imgui_scroll_to_item", {"window": properties, "id": clear["id"]})
        editor.call("imgui_click", {"window": properties, "id": clear["id"]})
    editor.wait_idle()
    check("uv: a click on Clear removes the coordinates as one undo entry",
          (uv_texture(uv_state(editor, scene)) is None) and (undo_depth(editor) == depth + 1), str(undo_depth(editor)))

    # The Texture Source combo: a pick of Terrain UV in its popup is one undo entry.
    depth = undo_depth(editor)
    picked = pick_in_combo(editor, properties, "Texture Source", "Terrain UV")
    check("uv: the Properties Texture Source combo lists Terrain UV, and its pick sets the source as one undo entry",
          picked and (uv_state(editor, scene).get("texture_source") == "terrain_uv") and (undo_depth(editor) == depth + 1),
          f"picked {picked}, source {uv_state(editor, scene).get('texture_source')}, depth {undo_depth(editor)} after {depth}")
    editor.call("select_items", {"scene_name": scene, "ids": []})
    editor.wait_idle()
    editor.close(scene)


def run_uv_close(editor):
    """A scene closed with a job running: the job is cancelled, the editor keeps running."""
    log_start = len(pav.read_log())
    scene = create_scene(editor)
    editor.call("terrain_create", dict(UV_ARGS, scene_name=scene, name="Close Terrain"))
    editor.wait_idle()
    editor.call("terrain_generate_texture_coordinates", {"scene_name": scene, "terrain_name": "Close Terrain", "hold": True})
    uv_wait_held(editor, scene, "Close Terrain")
    editor.close(scene)
    deadline = time.monotonic() + 120.0
    while editor.call("get_async_status").get("background_idle") is not True:
        if time.monotonic() > deadline:
            break
        editor.wait_frames(1)
    lines = pav.read_log()[log_start:].splitlines()
    cancelled = [line for line in lines if ("Texture coordinate job of 'Close Terrain': cancelled" in line)]
    check("uv: closing a scene with a held job cancels the job, the background work ends and the editor keeps answering",
          (len(cancelled) == 1) and (editor.call("get_async_status").get("background_idle") is True), "; ".join(cancelled)[:300])


def run_uv_exit(editor):
    """A held job at the shutdown: request_exit, as closing the window does; the editor process ends. Runs last."""
    log_start = len(pav.read_log())
    scene = create_scene(editor)
    editor.call("terrain_create", dict(UV_ARGS, scene_name=scene, name="Exit Terrain"))
    editor.wait_idle()
    editor.call("terrain_generate_texture_coordinates", {"scene_name": scene, "terrain_name": "Exit Terrain", "hold": True})
    held = uv_job(uv_wait_held(editor, scene, "Exit Terrain"))
    editor.call("request_exit")
    try:
        return_code = editor.process.wait(300)
    except subprocess.TimeoutExpired:
        return_code = None
    lines = pav.read_log()[log_start:].splitlines()
    errors = [line for line in lines if ("] [E] [" in line) or (("] [W] [" in line) and ("GPU timer slot pool exhausted" not in line))]
    stopped = [line for line in lines if "Texture coordinate jobs: 1 cancelled at shutdown" in line]
    check("uv: the editor exits with a held job: the job is cancelled at the shutdown, the process ends with 0 and logs no warning or error",
          (held.get("progress", {}).get("held") is True) and (return_code == 0) and (len(stopped) == 1) and (errors == []),
          f"return code {return_code}, {stopped}, {'; '.join(errors[:3])[:300]}")


# --- walkability --------------------------------------------------------------------------------

WALK_NAME   = "Walk Terrain"
# Two flat regions of 64 samples at 1 m: world x -64 .. 63 (region 1 from x 0), z -32 .. 31.
WALK_ARGS   = {"name": WALK_NAME, "position": [-64.0, 0.0, -32.0], "sample_spacing": 1.0, "region_size": 64,
               "region_min": [0, 0], "region_count": [2, 1], "fill": {"kind": "flat", "height": 0.0}}
WALK_PLATEAU = [-40.0, 0.0]   # region 0: a plateau 6 m high whose wall is steeper than 45 degrees
WALK_A       = [-15.0, -15.0] # region 0: mark_walkable, then clear_walkability
WALK_B       = [30.0, 10.0]   # region 1: mark_blocked
WALK_BOX     = [40.0, -15.0]  # region 1: a sleeping box under a mark_blocked stroke
WALK_SEED    = [-15.0, 0.0, 15.0]
WALK_RADIUS  = 4.0
# Samples within a circle of radius 4 on a 1 m grid: integer points with i * i + j * j <= 16.
WALK_DISK_SAMPLES = sum(1 for i in range(-4, 5) for j in range(-4, 5) if (i * i) + (j * j) <= 16)


def walk_call(editor, scene, tool, **arguments):
    reply = editor.call(tool, dict({"scene_name": scene, "terrain_name": WALK_NAME}, **arguments))
    editor.wait_idle()
    return reply


def walk_stroke(editor, scene, operation, points, radius=WALK_RADIUS, **extra):
    return walk_call(editor, scene, "terrain_stroke", **dict({"operation": operation, "points": points, "radius": radius, "shape": "circle"}, **extra))


def walk_at(editor, scene, point, **extra):
    return editor.call("terrain_get_walkability", dict({"scene_name": scene, "terrain_name": WALK_NAME, "position": list(point)}, **extra))


def walk_value(editor, scene, point):
    reply = walk_at(editor, scene, point)
    return reply.get("value"), reply.get("score")


def walk_hash(editor, scene):
    return terrain_get_named(editor, scene, WALK_NAME)["walkability_hash"]


def walkability_items(container):
    """{(storage id, (i, j)): payload} of a container's walkability items (kind 14)."""
    items, _records = pav.read_store(container)
    found = {}
    for _key, (kind, _target, _stamp, meta, payload, _info) in items.items():
        if kind == 14:
            parsed = json.loads(meta)
            found[(parsed["storage_id"], tuple(parsed["region"]))] = bytes(payload)
    return found


def region_items(container):
    items, _records = pav.read_store(container)
    return [key for key, (kind, *_rest) in items.items() if kind == 11]


def run_walkability(editor):
    """The walkability layer in the editor (doc/editor/terrain.md "Walkability", doc/plans/navigation_walkable_paint.md
    step 3): strokes, undo, the layers kept apart, region operations, resampling, storage and the navigation staleness."""
    scene = create_scene(editor)
    created = editor.call("terrain_create", dict(WALK_ARGS, scene_name=scene))
    editor.wait_idle()
    plateau = walk_stroke(editor, scene, "raise", [WALK_PLATEAU], radius=10.0, strength=6.0, falloff=0.1, time_step=1.0)

    # A never painted terrain: every sample automatic, the score of the slope; its save writes no walkability item.
    flat = walk_at(editor, scene, WALK_A)
    wall = None
    for step in range(0, 40):
        point = [WALK_PLATEAU[0] + 6.0 + (0.25 * step), WALK_PLATEAU[1]]
        reply = walk_at(editor, scene, point)
        if (reply.get("value") == "automatic") and (reply.get("score", 1.0) < -0.2):
            wall = point
            break
    wall_before = walk_at(editor, scene, wall) if wall is not None else {}
    unsmoothed = walk_at(editor, scene, wall, smoothing_radius=0.0) if wall is not None else {}
    check("walkability: a new terrain is automatic everywhere: flat ground scores 1 at slope 0, the sculpted plateau's wall scores below 0 "
          "over 45 degrees, and the counts of painted samples are 0",
          plateau.get("recorded") and (flat.get("value") == "automatic") and (abs(flat.get("score", 0.0) - 1.0) < 1.0e-6) and (flat.get("slope") == 0.0)
          and (wall is not None) and (wall_before.get("slope_degrees", 0.0) > 45.0) and (unsmoothed.get("value") == "automatic")
          and (created["walkable_sample_count"] == 0) and (created["blocked_sample_count"] == 0),
          f"flat {json.dumps(flat)[:160]}, wall {wall} {json.dumps(wall_before)[:200]}, counts {created['walkable_sample_count']} / {created['blocked_sample_count']}")
    refusals = {}
    for label, arguments in (
        ("a position outside 2 numbers", {"position": [1.0]}),
        ("a slope limit of 90",          {"position": WALK_A, "slope_limit_degrees": 90.0}),
        ("a negative smoothing radius",  {"position": WALK_A, "smoothing_radius": -1.0}),
        ("an unknown argument",          {"position": WALK_A, "radius": 1.0}),
    ):
        refusals[label] = editor.refusal("terrain_get_walkability", dict({"scene_name": scene, "terrain_name": WALK_NAME}, **arguments))
    outside = walk_at(editor, scene, [500.0, 500.0])
    check("walkability: terrain_get_walkability refuses a bad position, slope limit, smoothing radius and an unknown argument, and replies outside beyond the samples",
          all(value is not None for value in refusals.values()) and (outside.get("outside") is True), json.dumps({k: (v or "")[:80] for k, v in refusals.items()}))

    path = os.path.join(OUTPUT_DIR, "walk.glb")
    container = container_of(path)
    unpainted_save = store_reply(save_scene(editor, scene, path))
    check("walkability storage: a save of the never painted terrain writes its region items and no walkability item",
          (unpainted_save.get("outcome") == "stored") and (unpainted_save.get("written_walkability_count") == 0)
          and (len(region_items(container)) == 2) and (walkability_items(container) == {}),
          f"{json.dumps(unpainted_save)[:300]}, region items {len(region_items(container))}, walkability items {sorted(walkability_items(container))}")

    # A navigation mesh built before the strokes.
    editor.set_export_settings(scene, {})
    editor.call("create_node", {"scene_name": scene, "name": "walk seed", "position": WALK_SEED})
    editor.wait_idle()
    editor.call("navigation_set_seed", {"scene_name": scene, "node": "walk seed"})
    editor.wait_idle()
    job = navigation_build(editor, scene)
    built = editor.call("get_navigation_status", {"scene_name": scene})

    # The refusals: the walkability operations take radius, shape and points only.
    base = terrain_get_named(editor, scene, WALK_NAME)
    depth = len(undo_entries(editor))
    refusals = {}
    for key, value in (("strength", 1.0), ("falloff", 0.5), ("time_step", 0.1), ("entry", 0), ("patch_anchor", "sample_grid")):
        refusals[key] = editor.refusal("terrain_stroke", {"scene_name": scene, "terrain_name": WALK_NAME, "operation": "mark_walkable",
                                                          "radius": WALK_RADIUS, "points": [WALK_A], key: value})
    refusals["radius -0.2"] = editor.refusal("terrain_stroke", {"scene_name": scene, "terrain_name": WALK_NAME, "operation": "mark_blocked", "radius": -0.2, "points": [WALK_A]})
    check("walkability: terrain_stroke refuses strength, falloff, time_step, entry and patch_anchor for a walkability operation and a radius under the limit, "
          "and nothing changes",
          all(value is not None for value in refusals.values()) and ("takes no 'strength'" in (refusals["strength"] or ""))
          and (walk_hash(editor, scene) == base["walkability_hash"]) and (len(undo_entries(editor)) == depth),
          json.dumps({k: (v or "")[:80] for k, v in refusals.items()}))

    # mark_walkable: the value under the brush, the score +1 also on the wall; nothing else changes.
    hashes = [base["walkability_hash"]]
    walkable = walk_stroke(editor, scene, "mark_walkable", [WALK_A, wall])
    hashes.append(walkable["walkability_hash"])
    a_in, a_edge, a_out = walk_value(editor, scene, WALK_A), walk_value(editor, scene, [WALK_A[0] + 4.0, WALK_A[1]]), walk_value(editor, scene, [WALK_A[0] + 5.0, WALK_A[1]])
    wall_after = walk_at(editor, scene, wall)
    check("walkability: mark_walkable makes the samples within the radius (its edge included) walkable with score 1, also on the steep wall, "
          "and leaves the sample beyond it automatic",
          walkable.get("recorded") and (a_in == ("walkable", 1.0)) and (a_edge == ("walkable", 1.0)) and (a_out == ("automatic", 1.0))
          and (wall_after.get("value") == "walkable") and (wall_after.get("score") == 1.0) and (abs(wall_after.get("slope", 0.0) - wall_before.get("slope", -1.0)) < 1.0e-6),
          f"inside {a_in}, edge {a_edge}, beyond {a_out}, wall {wall_after.get('value')} {wall_after.get('score')}")
    check("walkability: with no view in Terrain Walkability a walkability stroke changes the walkability hash and counts and neither the heights, "
          "the surface map, a chunk nor a body; the chunks of the terrain without a palette keep the plain vertex format",
          (walkable["walkability_hash"] != base["walkability_hash"]) and (walkable["walkable_sample_count"] >= 2 * WALK_DISK_SAMPLES - 10)
          and (walkable["hash"] == base["hash"]) and (walkable["surface_hash"] == base["surface_hash"])
          and (walkable.get("rebuilt_chunks") == 0) and (walkable.get("rebuilt_bodies") == 0) and (walkable["collision_dirty_count"] == 0)
          and ([c["id"] for c in walkable["chunks"]] == [c["id"] for c in base["chunks"]])
          and (walkable.get("walkability_overlay_view_count") == 0) and (walkable["chunk_vertex_format"]["layer_weights_chunk_count"] == 0)
          and (walkable["chunk_count"] > 0),
          f"walkable samples {walkable['walkable_sample_count']} (disk {WALK_DISK_SAMPLES}), heights changed {walkable['hash'] != base['hash']}, "
          f"surface changed {walkable['surface_hash'] != base['surface_hash']}, chunks {walkable.get('rebuilt_chunks')}, bodies {walkable.get('rebuilt_bodies')}, "
          f"overlay views {walkable.get('walkability_overlay_view_count')}, format {walkable.get('chunk_vertex_format')}")
    stale = editor.call("get_navigation_status", {"scene_name": scene})
    check("walkability: a navigation mesh built before a walkability stroke is stale after it (geometry changed)",
          (job.get("state") == "done") and not built.get("stale") and stale.get("stale") and ("geometry changed" in (stale.get("stale_reasons") or [])),
          f"job {job.get('state')}, before {built.get('stale_reasons')}, after {stale.get('stale_reasons')}")
    walk_call(editor, scene, "undo")
    stroke_undone = editor.call("get_navigation_status", {"scene_name": scene})
    walk_call(editor, scene, "redo")
    stroke_redone = editor.call("get_navigation_status", {"scene_name": scene})
    check("walkability: the undo of that stroke makes the navigation mesh current again (the layer's hash is the built one) and its redo stale again",
          stale.get("stale") and not stroke_undone.get("stale") and stroke_redone.get("stale")
          and (stroke_redone.get("stale_reasons") == ["geometry changed"]) and (walk_hash(editor, scene) == walkable["walkability_hash"]),
          f"after the undo {stroke_undone.get('stale_reasons')}, after the redo {stroke_redone.get('stale_reasons')}")

    cleared = walk_stroke(editor, scene, "clear_walkability", [WALK_A, wall])
    hashes.append(cleared["walkability_hash"])
    check("walkability: clear_walkability returns the samples to automatic: the score of the slope again, the hash of the never painted terrain",
          cleared.get("recorded") and (walk_value(editor, scene, WALK_A) == ("automatic", 1.0)) and (walk_at(editor, scene, wall).get("score") == wall_before.get("score"))
          and (cleared["walkability_hash"] == base["walkability_hash"]) and (cleared["walkable_sample_count"] == 0),
          f"A {walk_value(editor, scene, WALK_A)}, wall score {walk_at(editor, scene, wall).get('score')} / {wall_before.get('score')}, count {cleared['walkable_sample_count']}")
    blocked = walk_stroke(editor, scene, "mark_blocked", [WALK_B])
    hashes.append(blocked["walkability_hash"])
    b_in, b_out = walk_value(editor, scene, WALK_B), walk_value(editor, scene, [WALK_B[0], WALK_B[1] + 5.0])
    nothing = walk_stroke(editor, scene, "mark_blocked", [WALK_B])
    check("walkability: mark_blocked makes the disk blocked with score -1 and leaves the ground beside it; a second identical stroke records nothing",
          blocked.get("recorded") and (blocked["blocked_sample_count"] == WALK_DISK_SAMPLES) and (b_in == ("blocked", -1.0)) and (b_out == ("automatic", 1.0))
          and (nothing.get("recorded") is False),
          f"count {blocked['blocked_sample_count']} of {WALK_DISK_SAMPLES}, inside {b_in}, beside {b_out}, second {nothing.get('recorded')}")
    check("walkability: each of the three strokes is one undo entry", len(undo_entries(editor)) == depth + 3, f"{len(undo_entries(editor))} entries, {depth} before")

    undone = []
    for _ in range(3):
        walk_call(editor, scene, "undo")
        undone.append(walk_hash(editor, scene))
    after_undo_a = walk_value(editor, scene, WALK_A)
    redone = []
    for _ in range(3):
        walk_call(editor, scene, "redo")
        redone.append(walk_hash(editor, scene))
    check("walkability: undo of the three strokes restores each walkability hash before them in turn, redo each after them, bit for bit",
          (undone == [hashes[2], hashes[1], hashes[0]]) and (redone == [hashes[1], hashes[2], hashes[3]]) and (after_undo_a == ("automatic", 1.0))
          and (len(set(hashes)) == 3),
          f"undone {[h == e for h, e in zip(undone, [hashes[2], hashes[1], hashes[0]])]}, redone {[h == e for h, e in zip(redone, hashes[1:])]}")

    run_walkability_box(editor, scene)

    # Region remove and its undo keep the layer.
    region_before = terrain_get_named(editor, scene, WALK_NAME)
    walk_call(editor, scene, "terrain_remove_region", region=[1, 0])
    region_removed = terrain_get_named(editor, scene, WALK_NAME)
    walk_call(editor, scene, "undo")
    region_back = terrain_get_named(editor, scene, WALK_NAME)
    check("walkability: removing the painted region drops its blocked samples, and its undo brings them back bit for bit",
          (region_before["blocked_sample_count"] > 0) and (region_removed["blocked_sample_count"] == 0)
          and (region_back["walkability_hash"] == region_before["walkability_hash"]) and (walk_value(editor, scene, WALK_B) == ("blocked", -1.0)),
          f"blocked {region_before['blocked_sample_count']} -> {region_removed['blocked_sample_count']} -> {region_back['blocked_sample_count']}")

    # Upsample: every sample a 2 x 2 block; undo restores; Downsample of the upsampled layer is the original.
    up = walk_call(editor, scene, "terrain_resample", direction="upsample")
    up_state = terrain_get_named(editor, scene, WALK_NAME)
    up_b = walk_value(editor, scene, WALK_B)
    walk_call(editor, scene, "undo")
    up_undone = walk_hash(editor, scene)
    walk_call(editor, scene, "redo")
    down = walk_call(editor, scene, "terrain_resample", direction="downsample")
    down_state = terrain_get_named(editor, scene, WALK_NAME)
    check("walkability: Upsample makes each painted sample a 2 x 2 block (4 x the blocked count, the brush centre still blocked), its undo restores the layer, "
          "and a Downsample after it gives the original layer bit for bit",
          (up_state.get("sample_spacing") == 0.5) and (up_state["blocked_sample_count"] == 4 * region_back["blocked_sample_count"]) and (up_b == ("blocked", -1.0))
          and (up_undone == region_back["walkability_hash"]) and (down_state.get("sample_spacing") == 1.0)
          and (down_state["walkability_hash"] == region_back["walkability_hash"]) and ("error" not in up) and ("error" not in down),
          f"up spacing {up_state.get('sample_spacing')} blocked {up_state['blocked_sample_count']} (4 x {region_back['blocked_sample_count']}), centre {up_b}, "
          f"undo {up_undone == region_back['walkability_hash']}, down {down_state.get('sample_spacing')} {down_state['walkability_hash'] == region_back['walkability_hash']}")

    # The slope limit is read by the overlay's class alone: with no view in Terrain Walkability its edit rebuilds nothing.
    log_start = len(pav.read_log())
    slope_before = terrain_get_named(editor, scene, WALK_NAME)
    editor.set_export_settings(scene, {"navigation": {"agent_max_slope": 60.0}})
    editor.wait_idle()
    editor.set_export_settings(scene, {"navigation": {"agent_max_slope": 45.0}})
    editor.wait_idle()
    editor.wait_frames(2)
    slope_after = terrain_get_named(editor, scene, WALK_NAME)
    lines = overlay_log_lines(log_start)
    check("walkability: with no view in Terrain Walkability an agent_max_slope edit and its edit back rebuild no chunk mesh (no overlay rebuild logged, "
          "the chunks on the plain vertex format)",
          (lines == []) and (slope_after["chunk_vertex_format"] == slope_before["chunk_vertex_format"])
          and (slope_after["chunk_vertex_format"]["layer_weights_chunk_count"] == 0) and ([c["id"] for c in slope_after["chunks"]] == [c["id"] for c in slope_before["chunks"]]),
          f"overlay lines {lines[:2]}, format {slope_after.get('chunk_vertex_format')}")

    run_walkability_storage(editor, scene, path)


def overlay_log_lines(log_start):
    """The log lines of the overlay's chunk rebuilds (Terrain_system: on, off, a slope setting edit) since log_start."""
    return [line for line in pav.read_log()[log_start:].splitlines() if "Terrain walkability overlay" in line]


def run_walkability_box(editor, scene):
    """A mark_blocked stroke under a sleeping box rebuilds no body and leaves the box asleep where it lay."""
    editor.call("advance_time", {"mode": "manual"})
    try:
        box = drop_box(editor, scene, "walk box", WALK_BOX[0], 2.0, WALK_BOX[1])
        play_until_asleep(editor, scene, box)
        state = body_state(editor, scene, box)
        log_start = len(pav.read_log())
        stroke_reply = walk_stroke(editor, scene, "mark_blocked", [WALK_BOX], radius=5.0)
        after = body_state(editor, scene, box)
        played = play_until_asleep(editor, scene, box, "revert")
        walk_call(editor, scene, "undo")
        after_undo = body_state(editor, scene, box)
        played_undo = play_until_asleep(editor, scene, box, "revert")
    finally:
        editor.call("advance_time", {"mode": "wall_clock"})
        editor.wait_idle()
    check("walkability: a mark_blocked stroke under a sleeping box and its undo rebuild 0 collision bodies (none logged) and the box stays asleep at its position, and stays there in the play after it",
          (state.get("is_active") is False) and stroke_reply.get("recorded") and (stroke_reply.get("rebuilt_bodies") == 0)
          and ("collision of" not in pav.read_log()[log_start:]) and (after.get("is_active") is False) and (after.get("position") == state.get("position"))
          and (after_undo.get("is_active") is False) and (after_undo.get("position") == state.get("position"))
          and rests_again(played, state) and rests_again(played_undo, state),
          f"asleep before {state.get('is_active') is False}, rebuilt {stroke_reply.get('rebuilt_bodies')}, after {after.get('is_active')} {after.get('position')}, "
          f"after undo {after_undo.get('is_active')} {after_undo.get('position')} / {state.get('position')}")


def run_walkability_storage(editor, scene, path):
    container = container_of(path)
    storage_id = terrain_get_named(editor, scene, WALK_NAME)["storage_id"]
    # Region 0 painted too: two painted regions.
    walk_stroke(editor, scene, "mark_walkable", [WALK_A])
    painted = store_reply(save_scene(editor, scene, path))
    items = walkability_items(container)
    check("walkability storage: a save writes one walkability item per painted region (both) with the layer's byte form (ERWK, 64 x 64 bytes)",
          (painted.get("written_walkability_count") == 2) and (sorted(region for (_owner, region) in items) == [(0, 0), (1, 0)])
          and all((owner == storage_id) and (payload[:4] == b"ERWK") and (len(payload) == 12 + 64 * 64) for (owner, _region), payload in items.items()),
          f"{json.dumps(painted)[:300]}, items {sorted(items)}")
    walk_stroke(editor, scene, "mark_blocked", [WALK_B], radius=2.0)
    walk_stroke(editor, scene, "mark_walkable", [WALK_B], radius=2.0)
    incremental = store_reply(save_scene(editor, scene, path))
    check("walkability storage: a save after a walkability stroke in one region writes that region's walkability item alone and no heights or surface map",
          (incremental.get("written_walkability_count") == 1) and (incremental.get("written_region_count") == 0) and (incremental.get("written_surface_count") == 0),
          json.dumps(incremental)[:300])
    walk_stroke(editor, scene, "clear_walkability", [WALK_A], radius=6.0)
    cleared = store_reply(save_scene(editor, scene, path))
    items = walkability_items(container)
    check("walkability storage: clearing every painted sample of region 0 removes its walkability item at the next save and keeps region 1's",
          (cleared.get("removed_item_count") == 1) and (cleared.get("written_walkability_count") == 0) and (sorted(region for (_owner, region) in items) == [(1, 0)]),
          f"{json.dumps(cleared)[:200]}, items {sorted(items)}")
    saved = terrain_get_named(editor, scene, WALK_NAME)
    saved_b = walk_value(editor, scene, WALK_B)
    editor.close(scene)
    reopened = editor.load(path)
    opened = editor.call("terrain_get", {"scene_name": reopened, "terrain_name": WALK_NAME})
    opened_b = walk_value(editor, reopened, WALK_B)
    check("walkability storage: save, close and open keep the walkability hash, the painted counts and the values",
          (opened["walkability_hash"] == saved["walkability_hash"]) and (opened["walkable_sample_count"] == saved["walkable_sample_count"])
          and (opened["blocked_sample_count"] == saved["blocked_sample_count"]) and (saved["blocked_sample_count"] > 0) and (opened_b == saved_b) and (saved_b[0] == "walkable"),
          f"hash {opened['walkability_hash'] == saved['walkability_hash']}, walkable {opened['walkable_sample_count']} / {saved['walkable_sample_count']}, "
          f"blocked {opened['blocked_sample_count']} / {saved['blocked_sample_count']}, B {opened_b} / {saved_b}")
    editor.close(reopened)


# --- walkability tool and overlay ---------------------------------------------------------------

SHADER_DEBUG_TERRAIN_WALKABILITY = 43
WT_NAME  = "Walk Tool Terrain"
# The walkability group's two flat regions of 64 samples at 1 m: world x -64 .. 63, z -32 .. 31.
WT_ARGS  = dict(WALK_ARGS, name=WT_NAME)
WT_HILL  = [-32.0, 0.0]   # region 0: a smoothstep hill 20 m high over a radius of 20 m, its flank 56 degrees steep
WT_SLOPE = [-22.0, 0.0]   # on the flank, half way out
WT_FLAT  = [40.0, -16.0]  # region 1: flat ground, never painted
WT_BLOCK = [40.0, 14.0]   # region 1: the overlay's mark_blocked stroke
WT_BUMP  = [12.0, 14.0]   # region 1: a raise stroke after the first images
WT_TOOL  = [24.0, -10.0]  # region 1: the camera and the pointer of the Tool Properties checks
WT_EYE   = [0.0, 70.0, 0.0]
# The overlay's linear colors (standard.frag, Shader_debug::terrain_walkability): painted at full strength, automatic at 0.35.
WT_GREEN_FULL = (0.05, 0.60, 0.05)
WT_GREEN_DIM  = (0.0175, 0.21, 0.0175)
WT_ORANGE_DIM = (0.315, 0.1225, 0.0)
WT_RED_FULL   = (0.80, 0.02, 0.02)


def wt_call(editor, scene, tool, **arguments):
    reply = editor.call(tool, dict({"scene_name": scene, "terrain_name": WT_NAME}, **arguments))
    editor.wait_idle()
    return reply


def wt_value(editor, scene, point):
    reply = editor.call("terrain_get_walkability", {"scene_name": scene, "terrain_name": WT_NAME, "position": list(point)})
    return reply.get("value"), reply.get("score")


def wt_color_is(rgb, expected, tolerance=0.02):
    """The overlay color within the tolerance per channel: black, the lit terrain and the other classes do not pass."""
    return (rgb is not None) and all(abs(c - e) <= tolerance for c, e in zip(rgb, expected))


def wt_image(editor, scene, name, shader_debug=SHADER_DEBUG_TERRAIN_WALKABILITY):
    return render_down(editor, scene, name, WT_EYE, shader_debug=shader_debug)[1]


def wt_pixel(editor, scene, image, point):
    height = named_height(editor, scene, WT_NAME, point[0], point[1])
    if height is None:
        return None
    return pixel_rgb(image, *project_down(WT_EYE, [point[0], height, point[1]]))


def wt_tool_labels(editor):
    """The labels of the Tool Properties window's items, read a few frames after a change, and the count of its items
    without a label (the combos: the operations, the brush shape and a palette entry; a text line)."""
    editor.wait_frames(3)
    items = editor.call("get_imgui_items", {"window": "Tool Properties", "limit": 1000, "visible_only": False}).get("items", [])
    labels = {item["display_label"] for item in items if "display_label" in item}
    return labels, sum(1 for item in items if "display_label" not in item)


def run_walkability_tool(editor):
    """The Terrain tool without walkability operations (doc/plans/navigation_walkable_paint.md P2) and the Terrain Walkability
    debug mode (A8, step 4): terrain_set_tool_settings refuses the walkability operations, the Tool Properties rows, and
    the overlay's colors in scene images after strokes, undo, a navigation settings edit and a sculpt stroke."""
    scene = create_scene(editor)
    editor.call("terrain_create", dict(WT_ARGS, scene_name=scene))
    editor.wait_idle()
    hill = wt_call(editor, scene, "terrain_stroke", operation="raise", points=[WT_HILL], radius=20.0, strength=20.0, falloff=1.0, time_step=1.0, shape="circle")
    slope = editor.call("terrain_get_walkability", {"scene_name": scene, "terrain_name": WT_NAME, "position": WT_SLOPE})
    check("walkability tool setup: the hill's flank is steeper than 45 degrees and automatic, the flat ground scores 1",
          hill.get("recorded") and (slope.get("value") == "automatic") and (slope.get("slope_degrees", 0.0) > 50.0)
          and (wt_value(editor, scene, WT_FLAT) == ("automatic", 1.0)), json.dumps(slope)[:200])

    run_walkability_tool_drags(editor, scene)
    run_walkability_overlay(editor, scene)
    run_walkability_overlay_close(editor, scene)


def run_walkability_tool_drags(editor, scene):
    """The Terrain tool has no walkability operations (doc/plans/navigation_walkable_paint.md P2; the Navigation Paint tool
    paints navigation polygons): terrain_set_tool_settings refuses them for either button and changes nothing; Tool
    Properties shows each value an operation reads."""
    viewport = isolate_viewport(editor.call, scene_name=scene)
    title, camera_name = viewport.get("title"), viewport.get("camera")
    half = math.radians(-90.0) * 0.5
    editor.call("set_node_transform", {"scene_name": scene, "node_name": camera_name, "translation": [WT_TOOL[0], 60.0, WT_TOOL[1]],
                                       "rotation_xyzw": [math.sin(half), 0.0, 0.0, math.cos(half)]})
    editor.wait_idle()
    viewport = next(v for v in editor.call("get_viewports")["viewports"] if v.get("title") == title)
    cx, cy = viewport["x"] + viewport["width"] * 0.5, viewport["y"] + viewport["height"] * 0.5
    saved = tool_state(editor)
    editor.call("set_active_tool", {"tool": "terrain"})
    editor.call("set_window_visibility", {"title": "Tool Properties", "visible": True, "focus": True})
    try:
        editor.call("terrain_set_tool_settings", {"operation": "raise", "right_operation": "lower", "radius": 4.0, "shape": "circle"})
        refusals = {}
        for key in ("operation", "right_operation"):
            for operation in ("mark_walkable", "mark_blocked", "clear_walkability"):
                refusals[f"{key} {operation}"] = editor.refusal("terrain_set_tool_settings", {key: operation, "radius": 9.0})
        after = tool_state(editor)
        check("walkability tool: terrain_set_tool_settings refuses mark_walkable, mark_blocked and clear_walkability for either button, "
              "naming the Navigation Paint tool, and changes no value",
              all((refusal is not None) and ("Navigation Paint tool" in refusal) for refusal in refusals.values())
              and (after.get("operation") == "raise") and (after.get("right_operation") == "lower") and (after.get("radius") == 4.0),
              f"{json.dumps(refusals)[:400]}, after {after.get('operation')} / {after.get('right_operation')} radius {after.get('radius')}")
        # The pointer on the terrain: Tool Properties lists the palette of the terrain the brush was last on.
        editor.call("mouse_wheel", {"x": cx, "y": cy, "dy": 0.0})
        wait_tool(editor, lambda r: r.get("brush") is not None)

        # Tool Properties: a value shows when either button's operation reads it. The palette entry combo has no label:
        # raise and spray show it (and the empty palette's line), raise and lower do not.
        editor.call("terrain_set_tool_settings", {"operation": "raise", "right_operation": "spray"})
        sculpt_labels, sculpt_unlabeled = wt_tool_labels(editor)
        editor.call("terrain_set_tool_settings", {"operation": "raise", "right_operation": "lower"})
        lower_labels, lower_unlabeled = wt_tool_labels(editor)
        check("walkability tool: Tool Properties of raise and spray show Radius, Strength, Spray Strength, Falloff and the palette entry; "
              "raise and lower show Strength and Falloff and no Spray Strength or palette entry",
              all(label in sculpt_labels for label in ("Radius", "Strength", "Spray Strength", "Falloff"))
              and all(label in lower_labels for label in ("Radius", "Strength", "Falloff")) and ("Spray Strength" not in lower_labels)
              and (sculpt_unlabeled > lower_unlabeled),
              f"sculpt {sorted(sculpt_labels)}, lower {sorted(lower_labels)}, unlabeled sculpt {sculpt_unlabeled} lower {lower_unlabeled}")
    finally:
        editor.call("set_active_tool", {"tool": None})
        editor.call("set_window_visibility", {"title": "Tool Properties", "visible": False})
        editor.call("terrain_set_tool_settings", {key: saved[key] for key in ("operation", "right_operation", "radius", "strength", "falloff", "shape")})
        editor.wait_idle()


def wt_overlay_state(editor, scene):
    """The scene's views in Terrain Walkability, the chunks on the layer weight format, the chunks' vertex bytes and the chunk count."""
    terrain = terrain_get_named(editor, scene, WT_NAME)
    chunk_format = terrain.get("chunk_vertex_format", {})
    return (terrain.get("walkability_overlay_view_count"), chunk_format.get("layer_weights_chunk_count"), chunk_format.get("vertex_bytes"),
            terrain.get("chunk_count"))


def wt_viewport_title(editor, scene):
    return next(v["title"] for v in editor.call("get_viewports")["viewports"] if v.get("scene") == scene)


def run_walkability_overlay(editor, scene):
    off = wt_overlay_state(editor, scene)
    chunk_count = off[3]
    lit = wt_image(editor, scene, "wt_lit.pfm", shader_debug=SHADER_DEBUG_NONE)
    log_start = len(pav.read_log())
    first = wt_image(editor, scene, "wt_first.pfm")
    capture_lines = overlay_log_lines(log_start)
    after_capture = wt_overlay_state(editor, scene)
    flat, slope, block = (wt_pixel(editor, scene, first, p) for p in (WT_FLAT, WT_SLOPE, WT_BLOCK))
    lit_flat = wt_pixel(editor, scene, lit, WT_FLAT)
    check("walkability overlay: with no view in the mode the terrain without a palette is on the plain vertex format",
          (off[0] == 0) and (off[1] == 0) and (chunk_count > 0) and (off[2] > 0), f"views, layer weight chunks, bytes, chunks {off}")
    check("walkability overlay: render_scene_image in the mode from the off state draws never painted flat ground dim green and the 56 degree "
          "flank dim orange; the color test rejects black and the lit terrain at the same point",
          wt_color_is(flat, WT_GREEN_DIM) and wt_color_is(slope, WT_ORANGE_DIM) and wt_color_is(block, WT_GREEN_DIM)
          and not wt_color_is((0.0, 0.0, 0.0), WT_GREEN_DIM) and not wt_color_is(lit_flat, WT_GREEN_DIM),
          f"flat {flat}, flank {slope}, block point {block}, lit flat {lit_flat}")
    check("walkability overlay: that capture builds the class for itself: one rebuild of every chunk on, one off, and the chunks are back on "
          "the plain format and its bytes",
          (len(capture_lines) == 2) and (" on in scene" in capture_lines[0]) and (f": {chunk_count} chunks rebuilt" in capture_lines[0])
          and (" off in scene" in capture_lines[1]) and (f": {chunk_count} chunks rebuilt" in capture_lines[1]) and (after_capture == off),
          f"lines {[line[-110:] for line in capture_lines]}, after {after_capture}, before {off}")

    # Turned on in the scene's viewport: one rebuild, the layer weight format on every chunk, 12 more bytes per vertex (48 -> 60).
    title = wt_viewport_title(editor, scene)
    log_start = len(pav.read_log())
    pushed = editor.call("push_shader_debug", {"shader_debug": SHADER_DEBUG_TERRAIN_WALKABILITY, "viewport": title})
    editor.wait_idle()
    on = wt_overlay_state(editor, scene)
    on_lines = overlay_log_lines(log_start)
    check("walkability overlay: Terrain Walkability in the viewport rebuilds every chunk once with the class: one view, every chunk on the layer "
          "weight format, the vertex bytes 60 / 48 of the plain ones",
          (pushed.get("viewports") == 1) and (on[0] == 1) and (on[1] == chunk_count) and ((on[2] * 48) == (off[2] * 60))
          and (len(on_lines) == 1) and (" on in scene" in on_lines[0]) and (f": {chunk_count} chunks rebuilt" in on_lines[0]),
          f"pushed {pushed}, state {on} (off {off}), lines {[line[-110:] for line in on_lines]}")
    phase_start = len(pav.read_log())

    # The strokes show on the next capture, with no navigation build.
    blocked = wt_call(editor, scene, "terrain_stroke", operation="mark_blocked", points=[WT_BLOCK], radius=5.0, shape="circle")
    after_block = wt_image(editor, scene, "wt_blocked.pfm")
    walkable = wt_call(editor, scene, "terrain_stroke", operation="mark_walkable", points=[WT_SLOPE], radius=4.0, shape="circle")
    after_walk = wt_image(editor, scene, "wt_walkable.pfm")
    status = editor.call("get_navigation_status", {"scene_name": scene})
    check("walkability overlay: a mark_blocked stroke turns its ground full red and a mark_walkable stroke up the flank turns it full green on "
          "the capture after each, the flat ground staying dim green; no navigation mesh was built",
          blocked.get("recorded") and walkable.get("recorded") and (blocked.get("rebuilt_chunks", 0) > 0)
          and wt_color_is(wt_pixel(editor, scene, after_block, WT_BLOCK), WT_RED_FULL) and wt_color_is(wt_pixel(editor, scene, after_block, WT_SLOPE), WT_ORANGE_DIM)
          and wt_color_is(wt_pixel(editor, scene, after_walk, WT_SLOPE), WT_GREEN_FULL) and wt_color_is(wt_pixel(editor, scene, after_walk, WT_FLAT), WT_GREEN_DIM)
          and (status.get("available") is False) and (status.get("pending") is False),
          f"block {wt_pixel(editor, scene, after_block, WT_BLOCK)}, flank {wt_pixel(editor, scene, after_walk, WT_SLOPE)}, status {json.dumps(status)[:160]}")

    wt_call(editor, scene, "undo")
    undone = wt_pixel(editor, scene, wt_image(editor, scene, "wt_undo.pfm"), WT_SLOPE)
    wt_call(editor, scene, "redo")
    redone = wt_pixel(editor, scene, wt_image(editor, scene, "wt_redo.pfm"), WT_SLOPE)
    check("walkability overlay: undo of the mark_walkable stroke gives the flank its dim orange back and redo the full green",
          wt_color_is(undone, WT_ORANGE_DIM) and wt_color_is(redone, WT_GREEN_FULL), f"undo {undone}, redo {redone}")
    wt_call(editor, scene, "undo")

    # The slope limit is a navigation setting: at 70 degrees the 56 degree flank is walkable; back at 45 it is steep.
    editor.set_export_settings(scene, {"navigation": {"agent_max_slope": 70.0}})
    editor.wait_idle()
    relaxed = wt_pixel(editor, scene, wt_image(editor, scene, "wt_relaxed.pfm"), WT_SLOPE)
    editor.set_export_settings(scene, {"navigation": {"agent_max_slope": 45.0}})
    editor.wait_idle()
    strict = wt_pixel(editor, scene, wt_image(editor, scene, "wt_strict.pfm"), WT_SLOPE)
    check("walkability overlay: an agent_max_slope of 70 degrees draws the flank dim green, 45 degrees dim orange again",
          wt_color_is(relaxed, WT_GREEN_DIM) and wt_color_is(strict, WT_ORANGE_DIM), f"70 {relaxed}, 45 {strict}")

    # A sculpt stroke changes the class of the ground it steepens.
    bump_edge = [WT_BUMP[0] + 2.0, WT_BUMP[1]]
    before_bump = wt_pixel(editor, scene, wt_image(editor, scene, "wt_before_bump.pfm"), bump_edge)
    wt_call(editor, scene, "terrain_stroke", operation="raise", points=[WT_BUMP], radius=4.0, strength=10.0, falloff=1.0, time_step=1.0, shape="circle")
    after_bump = wt_pixel(editor, scene, wt_image(editor, scene, "wt_after_bump.pfm"), bump_edge)
    check("walkability overlay: a raise stroke that steepens flat ground over the limit turns it from dim green to dim orange",
          wt_color_is(before_bump, WT_GREEN_DIM) and wt_color_is(after_bump, WT_ORANGE_DIM), f"before {before_bump}, after {after_bump}")
    phase_lines = overlay_log_lines(phase_start)
    check("walkability overlay: while the viewport shows the mode the captures rebuild nothing for themselves; the two slope edits rebuild every chunk",
          (len(phase_lines) == 2) and all(("slope limit" in line) and (f"; {chunk_count} chunks rebuilt" in line) for line in phase_lines),
          f"{[line[-110:] for line in phase_lines]}")

    # Turned off: one rebuild, back on the plain format and its bytes; then a stroke rebuilds no chunk.
    log_start = len(pav.read_log())
    popped = editor.call("pop_shader_debug")
    editor.wait_idle()
    off_again = wt_overlay_state(editor, scene)
    off_lines = overlay_log_lines(log_start)
    stroke = wt_call(editor, scene, "terrain_stroke", operation="mark_blocked", points=[WT_FLAT], radius=3.0, shape="circle")
    wt_call(editor, scene, "undo")
    check("walkability overlay: leaving the mode rebuilds every chunk once without the class, back on the plain format and its bytes; a stroke "
          "after it rebuilds no chunk",
          (popped.get("restored") == 1) and (off_again == off) and (len(off_lines) == 1) and (" off in scene" in off_lines[0])
          and (f": {chunk_count} chunks rebuilt" in off_lines[0]) and stroke.get("recorded") and (stroke.get("rebuilt_chunks") == 0),
          f"popped {popped}, state {off_again} (off {off}), lines {[line[-110:] for line in off_lines]}, stroke chunks {stroke.get('rebuilt_chunks')}")


def run_walkability_overlay_close(editor, scene):
    """A scene closed while its viewport shows the mode: no chunk rebuilt, a second scene's terrain unaffected throughout."""
    other = create_scene(editor)
    editor.call("terrain_create", dict(WT_ARGS, scene_name=other))
    editor.wait_idle()
    other_off = wt_overlay_state(editor, other)
    pushed = editor.call("push_shader_debug", {"shader_debug": SHADER_DEBUG_TERRAIN_WALKABILITY, "viewport": wt_viewport_title(editor, scene)})
    editor.wait_idle()
    on = wt_overlay_state(editor, scene)
    other_on = wt_overlay_state(editor, other)
    log_start = len(pav.read_log())
    editor.close(scene)
    editor.wait_frames(2)
    close_lines = overlay_log_lines(log_start)
    other_closed = wt_overlay_state(editor, other)
    popped = editor.call("pop_shader_debug")
    editor.wait_idle()
    other_popped = wt_overlay_state(editor, other)
    pop_lines = overlay_log_lines(log_start)[len(close_lines):]
    check("walkability overlay: closing a scene whose viewport shows the mode ends its count with no chunk rebuilt; its viewport closes with "
          "it, so leaving the mode has no viewport to restore, and a second scene's terrain stays at no view on the plain format",
          (pushed.get("viewports") == 1) and (on[0] == 1) and (other_off[0] == 0) and (other_off[1] == 0)
          and (other_on == other_off) and (other_closed == other_off) and (other_popped == other_off)
          and (len(close_lines) == 1) and (" off in closing scene" in close_lines[0]) and ("no chunk rebuilt" in close_lines[0])
          and (popped.get("restored") == 0) and (popped.get("skipped") == 1) and (pop_lines == []),
          f"on {on}, other {other_off} / {other_on} / {other_closed} / {other_popped}, close lines {[line[-90:] for line in close_lines]}, "
          f"popped {popped}, pop lines {pop_lines[:2]}")
    editor.close(other)


# --- follow -------------------------------------------------------------------------------------

FOLLOW_NAME    = "Follow Terrain"
FOLLOW_ORIGIN  = [0.0, 1.0, 0.0]
FOLLOW_FILL    = 2.0
FOLLOW_SURFACE = FOLLOW_ORIGIN[1] + FOLLOW_FILL
# Two by two flat regions of 64 samples at 1 m: world x and z 0 .. 127.
FOLLOW_ARGS    = {"name": FOLLOW_NAME, "position": FOLLOW_ORIGIN, "sample_spacing": 1.0, "region_size": 64,
                  "region_min": [0, 0], "region_count": [2, 2], "fill": {"kind": "flat", "height": FOLLOW_FILL}}
FOLLOW_CENTRE  = [40.0, 40.0]
FOLLOW_STROKE  = {"radius": 10.0, "strength": 2.0, "falloff": 0.5, "time_step": 1.0, "shape": "circle"}
FOLLOW_TOOL    = [40.0, 52.0]  # the tool's strokes, clear of the boxes so the pointer hovers the terrain
FOLLOW_TOOL_SETTINGS = {"operation": "raise", "radius": 15.0, "strength": 5.0, "falloff": 0.5, "shape": "circle"}
FOLLOW_GRID_COUNT = 45  # 45 x 45 = 2025 meshes for the cost of the walk


def follow_call(editor, scene, tool, **arguments):
    reply = editor.call(tool, dict({"scene_name": scene, "terrain_name": FOLLOW_NAME}, **arguments))
    editor.wait_idle()
    return reply


def follow_height(editor, scene, x, z):
    return named_height(editor, scene, FOLLOW_NAME, x, z)


def follow_box(editor, scene, name, x, y, z, size=1.0, motion_mode="none", parent=None):
    arguments = {"scene_name": scene, "shape": "box", "size": [size] * 3, "position": [x, y, z], "motion_mode": motion_mode, "name": name}
    if parent is not None:
        arguments["parent_node_id"] = parent
    reply = editor.call("create_shape", arguments)
    editor.wait_idle()
    node_id = reply.get("node_id", reply.get("id"))
    if node_id is None:
        node_id = next(n["id"] for n in editor.call("get_scene_nodes", {"scene_name": scene})["nodes"] if n["name"] == name)
    return node_id


def follow_position(editor, scene, node_id):
    return editor.call("get_node_details", {"scene_name": scene, "node_id": node_id}).get("world_position")


def follow_positions(editor, scene, nodes):
    return {name: follow_position(editor, scene, node_id) for name, node_id in nodes.items()}


def follow_last_line(log_start):
    lines = [line for line in pav.read_log()[log_start:].splitlines() if "Terrain stroke content follow on" in line]
    return lines[-1] if lines else ""


def run_follow(editor):
    """Content standing on the terrain follows a height stroke at its end (doc/editor/terrain.md "Content on the terrain",
    doc/plans/terrain_content_follow.md build order step 1)."""
    scene = create_scene(editor)
    editor.call("terrain_create", dict(FOLLOW_ARGS, scene_name=scene))
    editor.wait_idle()
    s = FOLLOW_SURFACE
    cx, cz = FOLLOW_CENTRE
    nodes = {}
    nodes["rest"]   = follow_box(editor, scene, "rest box", cx, s + 0.5, cz)                         # resting on the ground
    nodes["static"] = follow_box(editor, scene, "static box", cx + 3.0, s + 0.5, cz, motion_mode="static")
    nodes["sunk"]   = follow_box(editor, scene, "sunk box", cx + 7.0, s + 0.2, cz)                   # sunk, in the falloff band
    # On the ground beside its parent: it would pass the standing test on its own, so a second move would show.
    nodes["child"]  = follow_box(editor, scene, "child box", cx + 0.75, s + 0.25, cz, size=0.5, parent=nodes["rest"])
    nodes["hover"]  = follow_box(editor, scene, "hover box", cx - 3.0, s + 3.0, cz)                  # clear of the ground
    nodes["locked"] = follow_box(editor, scene, "locked box", cx, s + 0.5, cz + 3.0)
    nodes["far"]    = follow_box(editor, scene, "far box", 100.0, s + 0.5, 100.0)                    # outside the stroke
    nodes["edit locked"] = follow_box(editor, scene, "edit locked box", cx, s + 0.5, cz - 6.0)        # lock_items: it stays
    # Per node, as the edit lock is elsewhere: an unlocked child standing on the ground follows its own rise.
    nodes["locked child"] = follow_box(editor, scene, "locked child box", cx + 0.75, s + 0.25, cz - 6.0, size=0.5, parent=nodes["edit locked"])
    empty = editor.call("create_node", {"scene_name": scene, "name": "empty", "position": [cx - 1.0, s, cz - 1.0]})
    editor.wait_idle()
    nodes["empty"] = empty.get("node_id", empty.get("id"))
    editor.call("set_item_flags", {"scene_name": scene, "ids": [nodes["locked"]], "flags": ["lock_translation_y"]})
    editor.call("lock_items", {"scene_name": scene, "ids": [nodes["edit locked"]]})
    editor.wait_idle()
    followers = ("rest", "static", "sunk", "locked child")
    stayers   = ("hover", "locked", "far", "empty", "edit locked")

    editor.call("advance_time", {"mode": "manual"})
    try:
        dynamic = drop_box(editor, scene, "dynamic box", cx, s + 3.0, cz - 3.0)
        play_for(editor, scene, 3.0)
        dynamic_y0 = body_y(editor, scene, dynamic)
        check("follow setup: the dynamic box rests on the flat ground", (dynamic_y0 is not None) and (abs(dynamic_y0 - (s + BOX_HALF)) <= 0.05), f"y {dynamic_y0}")

        p0 = follow_positions(editor, scene, nodes)
        h0 = {name: follow_height(editor, scene, p0[name][0], p0[name][2]) for name in nodes}
        depth = len(undo_entries(editor))
        log_start = len(pav.read_log())
        raised = follow_call(editor, scene, "terrain_stroke", operation="raise", points=[FOLLOW_CENTRE], **FOLLOW_STROKE)
        p1 = follow_positions(editor, scene, nodes)
        h1 = {name: follow_height(editor, scene, p0[name][0], p0[name][2]) for name in nodes}
        rise = {name: h1[name] - h0[name] for name in nodes}
        entries = undo_entries(editor)
        check("follow: a raise records one undo entry and replies moved_content 4 (the resting, the static, the sunk box and the edit locked box's child)",
              raised.get("recorded") and (raised.get("moved_content") == 4) and (len(entries) == depth + 1),
              f"moved {raised.get('moved_content')}, depth {len(entries)} / {depth + 1}")
        check("follow: the raise lifted the ground 2 m under the resting box and less, but some, under the sunk box in the falloff band",
              (abs(rise["rest"] - 2.0) <= 1.0e-4) and (0.05 < rise["sunk"] < 1.95), f"rises {rise['rest']}, {rise['sunk']}")
        for name in followers:
            check(f"follow: the {name} box rose by the rise under its origin",
                  abs(p1[name][1] - (p0[name][1] + rise[name])) <= 1.0e-4 and (p1[name][0] == p0[name][0]) and (p1[name][2] == p0[name][2]),
                  f"{p0[name]} -> {p1[name]}, rise {rise[name]}")
        check("follow: the child of the resting box rode its parent once, by the parent's rise",
              abs(p1["child"][1] - (p0["child"][1] + rise["rest"])) <= 1.0e-4, f"{p0['child']} -> {p1['child']}")
        for name in stayers:
            check(f"follow: the {name} node stays where it was", p1[name] == p0[name], f"{p0[name]} -> {p1[name]}, rise {rise[name]}")
        static_body = body_state(editor, scene, nodes["static"]).get("position", [0.0, None, 0.0])
        check("follow: the static box's body followed its node", (static_body[1] is not None) and (abs(static_body[1] - p1["static"][1]) <= 1.0e-3),
              f"body {static_body}, node {p1['static']}")
        dynamic_y1 = body_y(editor, scene, dynamic)
        with playing(editor, scene, "revert"):
            dynamic_start_y = body_y(editor, scene, dynamic)
        check("follow: the dynamic box stays at the stroke's end and the play's start alone lifts it, by the rise under it and not twice",
              (dynamic_y1 == dynamic_y0) and (dynamic_start_y is not None) and (abs(dynamic_start_y - (dynamic_y0 + 2.0)) <= 0.05),
              f"y {dynamic_y0} -> {dynamic_y1}, play start {dynamic_start_y}")
        line = follow_last_line(log_start)
        check("follow: the stroke's end logs the walk with its node count, candidates and 4 moved", ("4 moved" in line) and ("nodes walked" in line), line[-200:])

        editor.call("undo")
        editor.wait_idle()
        p_undo = follow_positions(editor, scene, nodes)
        h_undo = follow_height(editor, scene, cx, cz)
        check("follow: undo puts the heights and every pose back together", (h_undo == h0["rest"]) and (p_undo == p0),
              f"height {h_undo} / {h0['rest']}, poses {[(n, p_undo[n], p0[n]) for n in nodes if p_undo[n] != p0[n]]}")
        editor.call("redo")
        editor.wait_idle()
        p_redo = follow_positions(editor, scene, nodes)
        h_redo = follow_height(editor, scene, cx, cz)
        check("follow: redo puts the raised heights and the followed poses back together", (h_redo == h1["rest"]) and (p_redo == p1),
              f"height {h_redo} / {h1['rest']}, poses {[(n, p_redo[n], p1[n]) for n in nodes if p_redo[n] != p1[n]]}")

        play_for(editor, scene, 3.0)  # keeps the dynamic box on the raised ground
        dynamic_y2 = body_y(editor, scene, dynamic)
        lowered = follow_call(editor, scene, "terrain_stroke", operation="lower", points=[FOLLOW_CENTRE], **FOLLOW_STROKE)
        p2 = follow_positions(editor, scene, nodes)
        h2 = {name: follow_height(editor, scene, p0[name][0], p0[name][2]) for name in nodes}
        fall = {name: h2[name] - h1[name] for name in nodes}
        check("follow: a lower moves the same four boxes", lowered.get("recorded") and (lowered.get("moved_content") == 4), str(lowered.get("moved_content")))
        for name in followers:
            check(f"follow: the {name} box sank by the rise under its origin, back to its first height",
                  (abs(p2[name][1] - (p1[name][1] + fall[name])) <= 1.0e-4) and (abs(p2[name][1] - p0[name][1]) <= 1.0e-3) and (fall[name] < -0.05),
                  f"{p1[name]} -> {p2[name]}, rise {fall[name]}")
        check("follow: the child rode the lower too", abs(p2["child"][1] - (p1["child"][1] + fall["rest"])) <= 1.0e-4, f"{p1['child']} -> {p2['child']}")
        for name in stayers:
            check(f"follow: the {name} node stays through the lower", p2[name] == p0[name], f"{p0[name]} -> {p2[name]}")
        dynamic_y3 = body_y(editor, scene, dynamic)
        with playing(editor, scene, "revert"):
            settle(editor, 3.0)
            dynamic_fallen_y = body_y(editor, scene, dynamic)
        check("follow: the lower leaves the dynamic box to the play: it stays on the raised position at the stroke's end and falls onto the lowered ground in the play",
              (dynamic_y2 is not None) and (abs(dynamic_y2 - (dynamic_y0 + 2.0)) <= 0.05) and (dynamic_y3 == dynamic_y2)
              and (dynamic_fallen_y is not None) and (abs(dynamic_fallen_y - dynamic_y0) <= 0.05), f"y {dynamic_y2} -> {dynamic_y3}, played {dynamic_fallen_y}")

        off = follow_call(editor, scene, "terrain_stroke", operation="raise", points=[FOLLOW_CENTRE], move_content=False, **FOLLOW_STROKE)
        p3 = follow_positions(editor, scene, nodes)
        h3 = follow_height(editor, scene, cx, cz)
        check("follow: with move_content false a raise changes the heights and moves nothing",
              off.get("recorded") and (off.get("moved_content") == 0) and (h3 > h2["rest"] + 1.0) and (p3 == p2),
              f"moved {off.get('moved_content')}, height {h2['rest']} -> {h3}")
        editor.call("undo")
        editor.wait_idle()
        refusal = editor.refusal("terrain_stroke", {"scene_name": scene, "terrain_name": FOLLOW_NAME, "operation": "raise", "points": [FOLLOW_CENTRE],
                                                    "radius": 5.0, "move_content": "yes"})
        check("follow: terrain_stroke refuses a move_content that is not a boolean", (refusal is not None) and ("move_content" in refusal), str(refusal)[:160])
        painted = follow_call(editor, scene, "terrain_stroke", operation="mark_blocked", points=[FOLLOW_CENTRE], radius=10.0)
        check("follow: a walkability stroke moves no content", painted.get("recorded") and (painted.get("moved_content") == 0) and (follow_positions(editor, scene, nodes) == p2),
              str(painted.get("moved_content")))
        editor.call("undo")
        editor.wait_idle()

        # F9 a: a block joined to another by a connector moves with its join, not by the rise under its own origin.
        first = editor.call("level_place_pieces", {"scene_name": scene, "pieces": [{"shape": "basic.block", "name": "first block", "position": [95.0, s, 30.0]}]})["pieces"][0]
        editor.wait_idle()
        joined = editor.call("level_place_pieces", {"scene_name": scene, "pieces": [{"shape": "basic.block", "name": "joined block",
                                                    "connect": {"connector": "left", "to_piece_id": first["id"], "to_connector": "right"}}]})["pieces"][0]
        editor.wait_idle()
        walls = {"first": first["id"], "joined": joined["id"]}
        w0 = follow_positions(editor, scene, walls)
        wh0 = {name: follow_height(editor, scene, w0[name][0], w0[name][2]) for name in walls}
        wall_stroke = follow_call(editor, scene, "terrain_stroke", operation="raise", points=[[90.0, 30.0]], **FOLLOW_STROKE)
        w1 = follow_positions(editor, scene, walls)
        wh1 = {name: follow_height(editor, scene, w0[name][0], w0[name][2]) for name in walls}
        first_delta = [b - a for a, b in zip(w0["first"], w1["first"])]
        joined_delta = [b - a for a, b in zip(w0["joined"], w1["joined"])]
        joined_links = editor.call("level_get_connections", {"scene_name": scene, "node_id": walls["joined"]}).get("connections", [])
        check("follow: of two blocks joined by a connector the first follows the rise under its origin and the joined one moves with its join, "
              "not by the different rise under its own origin, and stays joined",
              (wall_stroke.get("moved_content") == 2) and (abs(first_delta[1] - (wh1["first"] - wh0["first"])) <= 1.0e-4)
              and all(abs(a - b) <= 1.0e-4 for a, b in zip(first_delta, joined_delta))
              and (abs((wh1["joined"] - wh0["joined"]) - first_delta[1]) > 0.05) and all(c.get("joined") for c in joined_links) and joined_links,
              f"moved {wall_stroke.get('moved_content')}, first {w0['first']} -> {w1['first']}, joined {w0['joined']} -> {w1['joined']}, "
              f"rises {wh1['first'] - wh0['first']} / {wh1['joined'] - wh0['joined']}, links {json.dumps(joined_links)[:200]}")
        editor.call("undo")
        editor.wait_idle()
        check("follow: undo puts both blocks back", follow_positions(editor, scene, walls) == w0, json.dumps(follow_positions(editor, scene, walls)))

        run_follow_walls(editor, scene)
        run_follow_instance(editor, scene)

        run_follow_tool(editor, scene, nodes)
    finally:
        editor.call("advance_time", {"mode": "wall_clock"})
    run_follow_cost(editor)


def follow_links_joined(editor, scene, ids):
    links = [c for node_id in ids for c in editor.call("level_get_connections", {"scene_name": scene, "node_id": node_id}).get("connections", [])]
    return bool(links) and all(c.get("joined") for c in links), links


def run_follow_walls(editor, scene):
    """F9 a: a connector-joined row of walls is one unit, moved rigidly by the rise under its first wall."""
    s = FOLLOW_SURFACE
    first = editor.call("level_place_pieces", {"scene_name": scene, "pieces": [{"shape": "architecture.wall", "name": "wall 1", "position": [70.0, s, 80.0]}]})["pieces"][0]
    editor.wait_idle()
    ids = [first["id"]]
    for name in ("wall 2", "wall 3"):
        placed = editor.call("level_place_pieces", {"scene_name": scene, "pieces": [{"shape": "architecture.wall", "name": name,
                                                    "connect": {"connector": "start", "to_piece_id": ids[-1], "to_connector": "end"}}]})["pieces"][0]
        editor.wait_idle()
        ids.append(placed["id"])
    walls = {f"wall {i + 1}": node_id for i, node_id in enumerate(ids)}
    w0 = follow_positions(editor, scene, walls)
    joined0, _ = follow_links_joined(editor, scene, ids)
    # A full falloff: the rise differs under each wall's origin.
    reply = follow_call(editor, scene, "terrain_stroke", operation="raise", points=[[72.0, 80.0]], radius=14.0, strength=2.0, falloff=1.0, time_step=1.0, shape="circle")
    w1 = follow_positions(editor, scene, walls)
    rises = {name: follow_height(editor, scene, w0[name][0], w0[name][2]) - s for name in walls}
    deltas = {name: [b - a for a, b in zip(w0[name], w1[name])] for name in walls}
    joined1, links = follow_links_joined(editor, scene, ids)
    check("follow walls: a row of three joined walls over a raised area moves rigidly with its first wall, by the rise under it, every join still joined",
          joined0 and joined1 and (reply.get("moved_content") == 3) and (abs(deltas["wall 1"][1] - rises["wall 1"]) <= 1.0e-4)
          and all(abs(a - b) <= 1.0e-4 for name in walls for a, b in zip(deltas[name], deltas["wall 1"]))
          and (abs(rises["wall 3"] - rises["wall 1"]) > 0.05),
          f"moved {reply.get('moved_content')}, deltas {json.dumps(deltas)}, rises {json.dumps(rises)}, links {json.dumps(links)[:300]}")
    editor.call("undo")
    editor.wait_idle()
    check("follow walls: undo puts the row back", follow_positions(editor, scene, walls) == w0, json.dumps(follow_positions(editor, scene, walls)))
    # Only the middle wall's ground: the row's first wall stands on unchanged ground, so the row stays and keeps its joins.
    reply = follow_call(editor, scene, "terrain_stroke", operation="raise", points=[[76.0, 80.0]], radius=2.5, strength=0.5, falloff=0.0, time_step=1.0, shape="circle")
    w2 = follow_positions(editor, scene, walls)
    middle_rise = follow_height(editor, scene, w0["wall 2"][0], w0["wall 2"][2]) - s
    joined2, links = follow_links_joined(editor, scene, ids)
    check("follow walls: a raise under the middle wall alone moves no wall of the row (it follows its first wall, whose ground is unchanged) and keeps every join",
          (reply.get("moved_content") == 0) and (w2 == w0) and joined2 and (middle_rise > 0.1),
          f"moved {reply.get('moved_content')}, middle rise {middle_rise}, links {json.dumps(links)[:300]}")
    editor.call("undo")
    editor.wait_idle()


def run_follow_instance(editor, scene):
    """A prefab instance is one unit: its root follows by the rise under its origin, its sealed parts ride it."""
    s = FOLLOW_SURFACE
    point = [20.0, 100.0]
    before = {n["id"] for n in editor.call("get_scene_nodes", {"scene_name": scene})["nodes"]}
    editor.call("instantiate_prefab", {"scene_name": scene, "path": "res/editor/assets/SM_Deccer_Cubes_Textured.glb", "position": [point[0], s, point[1]]})
    carrier = None
    for _ in range(600):
        editor.wait_frames(2)
        added = [n for n in editor.call("get_scene_nodes", {"scene_name": scene})["nodes"] if n["id"] not in before]
        carriers = [n for n in added if editor.call("get_node_details", {"scene_name": scene, "node_id": n["id"]}).get("composition_arcs")]
        if carriers:
            carrier = carriers[0]["id"]
            break
    editor.wait_idle()
    check("follow instance setup: instantiate_prefab made an instance carrier", carrier is not None, "")
    if carrier is None:
        return
    details = editor.call("get_node_details", {"scene_name": scene, "node_id": carrier})
    # The instance's lowest point 5 cm into the ground.
    low = details["subtree_world_aabb"]["min"][1]
    editor.call("set_node_transform", {"scene_name": scene, "node_id": carrier, "translation": [point[0], details["world_position"][1] + (s - 0.05 - low), point[1]]})
    editor.wait_idle()
    parts = [n["id"] for n in editor.call("get_scene_nodes", {"scene_name": scene})["nodes"] if (n["id"] not in before) and (n["id"] != carrier)]

    def locals_of():
        return {i: editor.call("get_node_details", {"scene_name": scene, "node_id": i}).get("local_transform") for i in parts}

    c0 = follow_position(editor, scene, carrier)
    l0 = locals_of()
    h0 = follow_height(editor, scene, c0[0], c0[2])
    reply = follow_call(editor, scene, "terrain_stroke", operation="raise", points=[point], **FOLLOW_STROKE)
    c1 = follow_position(editor, scene, carrier)
    l1 = locals_of()
    rise = follow_height(editor, scene, c0[0], c0[2]) - h0
    check("follow instance: an instance whose root is an empty, standing on the ground, follows as one node: its root rises by the rise under its origin, "
          "one moved node, no part's local transform changed",
          details.get("mesh") is None and parts and (reply.get("moved_content") == 1) and (abs(c1[1] - (c0[1] + rise)) <= 1.0e-4) and (rise > 1.0) and (l1 == l0),
          f"root mesh {details.get('mesh') is not None}, parts {len(parts)}, moved {reply.get('moved_content')}, root {c0} -> {c1}, rise {rise}, "
          f"changed parts {[i for i in parts if l0[i] != l1[i]][:5]}")
    editor.call("undo")
    editor.wait_idle()
    check("follow instance: undo puts the root back with the parts unchanged", (follow_position(editor, scene, carrier) == c0) and (locals_of() == l0), "")


def run_follow_tool(editor, scene, nodes):
    """The Terrain tool's release follows as MCP's stroke does; Escape moves nothing; Move Content off moves nothing."""
    settle_viewport_hover(editor, scene)
    viewport = isolate_viewport(editor.call, scene_name=scene)
    title, camera_name = viewport.get("title"), viewport.get("camera")
    half = math.radians(-90.0) * 0.5
    editor.call("set_node_transform", {"scene_name": scene, "node_name": camera_name, "translation": [FOLLOW_TOOL[0], 60.0, FOLLOW_TOOL[1]],
                                       "rotation_xyzw": [math.sin(half), 0.0, 0.0, math.cos(half)]})
    editor.wait_idle()
    viewport = next(v for v in editor.call("get_viewports")["viewports"] if v.get("title") == title)
    px, py = viewport["x"] + viewport["width"] * 0.5, viewport["y"] + viewport["height"] * 0.5
    saved = tool_state(editor)
    editor.call("set_active_tool", {"tool": "terrain"})
    editor.call("set_window_visibility", {"title": "Tool Properties", "visible": True, "focus": True})
    try:
        settings = editor.call("terrain_set_tool_settings", dict(FOLLOW_TOOL_SETTINGS, move_content=True))
        labels, _ = wt_tool_labels(editor)
        check("follow tool: Move Content is on by default in the tool's values and its checkbox is in Tool Properties",
              (saved.get("move_content") is True) and (settings.get("move_content") is True) and ("Move Content" in labels), f"saved {saved.get('move_content')}")
        editor.call("mouse_wheel", {"x": px, "y": py, "dy": 0.0})
        wait_tool(editor, lambda r: r.get("brush") is not None)
        rest = nodes["rest"]

        def drag(escape=False):
            p_before = follow_position(editor, scene, rest)
            h_before = follow_height(editor, scene, p_before[0], p_before[2])
            depth = len(undo_entries(editor))
            editor.call("mouse_drag", {"from": [px, py], "to": [px + 6.0, py], "frames": 10, "hold": True})
            held = follow_height(editor, scene, p_before[0], p_before[2])
            if escape:
                editor.call("key_press", {"key": "escape"})
            editor.call("mouse_release", {})
            editor.wait_idle()
            return p_before, h_before, held, follow_position(editor, scene, rest), follow_height(editor, scene, p_before[0], p_before[2]), len(undo_entries(editor)) - depth

        p_before, h_before, held, p_after, h_after, added = drag()
        check("follow tool: the release of a raise moves the resting box by the rise under it in the stroke's one entry",
              (added == 1) and (h_after > h_before + 0.01) and (abs(p_after[1] - (p_before[1] + (h_after - h_before))) <= 1.0e-4),
              f"entries {added}, height {h_before} -> {h_after}, box {p_before} -> {p_after}")
        editor.call("undo")
        editor.wait_idle()
        p_before, h_before, held, p_after, h_after, added = drag(escape=True)
        check("follow tool: Escape during a drag writes the heights back, moves no content and records nothing",
              (held > h_before + 0.01) and (h_after == h_before) and (p_after == p_before) and (added == 0),
              f"held {h_before} -> {held} -> {h_after}, box {p_before} -> {p_after}, entries {added}")
        switched = editor.call("terrain_set_tool_settings", {"move_content": False})
        p_before, h_before, held, p_after, h_after, added = drag()
        check("follow tool: with Move Content off the release records the raise and moves no content",
              (switched.get("move_content") is False) and (added == 1) and (h_after > h_before + 0.01) and (p_after == p_before),
              f"height {h_before} -> {h_after}, box {p_before} -> {p_after}")
        editor.call("undo")
        editor.wait_idle()
    finally:
        editor.call("terrain_set_tool_settings", {key: saved[key] for key in ("operation", "right_operation", "radius", "strength", "falloff", "shape", "move_content")})
        editor.call("set_active_tool", {"tool": None})
        editor.wait_idle()


def run_follow_cost(editor):
    """The cost of the walk in a scene of about 2,000 meshes, logged at the stroke's end."""
    scene = create_scene(editor)
    editor.call("terrain_create", dict(FOLLOW_ARGS, scene_name=scene))
    editor.wait_idle()
    step = 128.0 / FOLLOW_GRID_COUNT
    editor.call("create_shape", {"scene_name": scene, "shape": "box", "size": [0.5, 0.5, 0.5], "name": "grid box", "instance": False, "add_brush": True})
    calls = []
    for i in range(FOLLOW_GRID_COUNT):
        for j in range(FOLLOW_GRID_COUNT):
            calls.append({"tool": "place_brush", "arguments": {"scene_name": scene, "brush_name": "grid box", "motion_mode": "none",
                                                               "position": [(i + 0.5) * step, FOLLOW_SURFACE + 0.25, (j + 0.5) * step], "name": f"grid {i} {j}"}})
    for first in range(0, len(calls), 250):
        editor.call("batch", {"calls": calls[first:first + 250]})
        editor.wait_idle()
    node_count = len(editor.call("get_scene_nodes", {"scene_name": scene})["nodes"])
    log_start = len(pav.read_log())
    reply = follow_call(editor, scene, "terrain_stroke", operation="raise", points=[FOLLOW_CENTRE], **FOLLOW_STROKE)
    line = follow_last_line(log_start)
    match = re.search(r"(\d+) nodes walked, (\d+) candidates, (\d+) moved; walk ([0-9.]+) ms, moves ([0-9.]+) ms", line)
    inside = sum(1 for i in range(FOLLOW_GRID_COUNT) for j in range(FOLLOW_GRID_COUNT)
                 if math.hypot((i + 0.5) * step - FOLLOW_CENTRE[0], (j + 0.5) * step - FOLLOW_CENTRE[1]) < FOLLOW_STROKE["radius"] - 0.5)
    check("follow cost: the walk over a scene of 2,000 meshes visits them all and moves the boxes under the brush, logged with its time",
          (match is not None) and (int(match.group(1)) >= FOLLOW_GRID_COUNT * FOLLOW_GRID_COUNT) and (int(match.group(3)) == reply.get("moved_content"))
          and (int(match.group(3)) >= inside), f"nodes {node_count}, inside {inside}, line {line[-200:]}")
    if match is not None:
        print(f"follow cost: {match.group(1)} nodes walked, {match.group(2)} candidates, {match.group(3)} moved, walk {match.group(4)} ms, moves {match.group(5)} ms", flush=True)


# --- tint ---------------------------------------------------------------------------------------

TINT_NAME  = "Tint Terrain"
# Two flat regions of 64 samples at 1 m: world x -64 .. 63 (region 1 from x 0), z -32 .. 31; one chunk per region.
TINT_ARGS  = dict(WALK_ARGS, name=TINT_NAME)
TINT_EYE   = [0.0, 60.0, 0.0]
TINT_A     = [-30.0, -10.0]  # region 0: the first stroke, painted white and undone, kept
TINT_B     = [30.0, 10.0]    # region 1: the weak strokes
TINT_C     = [-40.0, 15.0]   # region 0: the stroke under a palette
TINT_D     = [20.0, -15.0]   # region 1: the incremental save's stroke
TINT_BOX   = [45.0, -15.0]   # region 1: a sleeping box under a tint stroke
TINT_TOOL  = [-20.0, 12.0]   # region 0: the tool's drags
TINT_SEED  = [-15.0, 0.0, 0.0]
TINT_RADIUS = 6.0
TINT_COLOR_A = [1.0, 0.25, 0.5]
TINT_COLOR_B = [0.2, 0.6, 1.0]
TINT_COLOR_C = [0.5, 1.0, 0.25]
TINT_WHITE   = [1.0, 1.0, 1.0]
# The flat ramp color of a terrain without a palette (erhe::terrain::get_terrain_color(), grass) and the palette's flat entry.
TINT_GRASS = (0.20, 0.40, 0.10)
TINT_FLAT  = SURFACE_MATERIALS["Surface Flat"]


def tint_bytes(color):
    return [int(math.floor((c * 255.0) + 0.5)) for c in color]


def tint_call(editor, scene, tool, **arguments):
    reply = editor.call(tool, dict({"scene_name": scene, "terrain_name": TINT_NAME}, **arguments))
    editor.wait_idle()
    return reply


def tint_stroke(editor, scene, color, points, radius=TINT_RADIUS, **extra):
    """A tint stroke, by default strong enough (10 full ranges per second, one second per dab) to reach the color at once."""
    arguments = dict({"operation": "tint", "color": color, "points": points, "radius": radius, "falloff": 0.0, "shape": "circle",
                      "strength": 10.0, "time_step": 1.0}, **extra)
    return tint_call(editor, scene, "terrain_stroke", **arguments)


def tint_at(editor, scene, point):
    """(tint [r, g, b], wetness) of the sample nearest a world (x, z), as stored; None outside."""
    reply = editor.call("terrain_get_height", {"scene_name": scene, "terrain_name": TINT_NAME, "x": point[0], "z": point[1]})
    color = reply.get("color")
    return None if not color else (color["tint"], color["wetness"])


def tint_state(editor, scene):
    return terrain_get_named(editor, scene, TINT_NAME)


def tint_image(editor, scene, name):
    return render_down(editor, scene, name, TINT_EYE, shader_debug=SHADER_DEBUG_BASE_COLOR)[1]


def tint_pixel(image, point):
    return pixel_rgb(image, *project_down(TINT_EYE, [point[0], 0.0, point[1]]))


def tint_close(rgb, expected, tolerance=0.01):
    return all(abs(a - b) <= tolerance for a, b in zip(rgb, expected))


def tinted(rgb, color_bytes):
    return tuple(c * (b / 255.0) for c, b in zip(rgb, color_bytes))


def color_items(container):
    """{(storage id, (i, j)): payload} of a container's color items (kind 15)."""
    items, _records = pav.read_store(container)
    found = {}
    for _key, (kind, _target, _stamp, meta, payload, _info) in items.items():
        if kind == 15:
            parsed = json.loads(meta)
            found[(parsed["storage_id"], tuple(parsed["region"]))] = bytes(payload)
    return found


def run_tint(editor):
    """The color layer's tint in the editor (doc/editor/terrain.md "Color layer", doc/plans/terrain_materials.md step 2):
    strokes, the drawn vertex color with and without a palette, undo, the layers kept apart, region operations, resampling,
    storage, the navigation staleness and the Terrain tool's Tint operation."""
    scene = create_scene(editor)
    created = editor.call("terrain_create", dict(TINT_ARGS, scene_name=scene))
    editor.wait_idle()
    neutral_hash = created["color_hash"]

    # A never tinted terrain: neutral everywhere; its save writes no color item.
    plain_path = os.path.join(OUTPUT_DIR, "tint_plain.glb")
    plain_save = store_reply(save_scene(editor, scene, plain_path))
    check("tint storage: a new terrain is white and dry everywhere, and a save of the never tinted terrain writes its region items and no color item",
          (created["color_painted_sample_count"] == 0) and (tint_at(editor, scene, TINT_A) == ([255, 255, 255], 0))
          and (plain_save.get("outcome") == "stored") and (plain_save.get("written_color_count") == 0)
          and (len(region_items(container_of(plain_path))) == 2) and (color_items(container_of(plain_path)) == {}),
          f"count {created['color_painted_sample_count']}, A {tint_at(editor, scene, TINT_A)}, save {json.dumps(plain_save)[:240]}, "
          f"color items {sorted(color_items(container_of(plain_path)))}")

    # A navigation mesh built before the strokes.
    editor.set_export_settings(scene, {})
    editor.call("create_node", {"scene_name": scene, "name": "tint seed", "position": TINT_SEED})
    editor.wait_idle()
    editor.call("navigation_set_seed", {"scene_name": scene, "node": "tint seed"})
    editor.wait_idle()
    job = navigation_build(editor, scene)
    built = editor.call("get_navigation_status", {"scene_name": scene})

    # The refusals: tint takes a color and no entry or patch anchor; no other operation takes a color.
    base = tint_state(editor, scene)
    depth = len(undo_entries(editor))
    stroke_base = {"scene_name": scene, "terrain_name": TINT_NAME, "operation": "tint", "radius": TINT_RADIUS, "points": [TINT_A], "color": TINT_COLOR_A}
    refusals = {}
    for label, change in (
        ("tint without a color",       {"color": None}),
        ("a color above 1",            {"color": [1.5, 0.0, 0.0]}),
        ("a negative color",           {"color": [0.5, -0.1, 0.0]}),
        ("a color of 2 numbers",       {"color": [0.5, 0.5]}),
        ("a palette entry",            {"entry": 0}),
        ("a patch anchor",             {"patch_anchor": "sample_grid"}),
        ("strength 20",                {"strength": 20.0}),
        ("raise with a color",         {"operation": "raise"}),
    ):
        arguments = dict(stroke_base, **change)
        refusals[label] = editor.refusal("terrain_stroke", {key: value for key, value in arguments.items() if value is not None})
    check("tint: terrain_stroke refuses tint without a color, a color outside 0 .. 1 or not of 3 numbers, an entry, a patch anchor and "
          "strength 20, and a color for raise; nothing changes",
          all(value is not None for value in refusals.values()) and ("takes no 'color'" in (refusals["raise with a color"] or ""))
          and (tint_state(editor, scene)["color_hash"] == neutral_hash) and (len(undo_entries(editor)) == depth),
          json.dumps({k: (v or "")[:80] for k, v in refusals.items()}))

    # The first stroke: the sample under the brush takes the color, the sample beyond it stays white.
    image_0 = tint_image(editor, scene, "tint_0.pfm")
    bytes_a = tint_bytes(TINT_COLOR_A)
    stroke_a = tint_stroke(editor, scene, TINT_COLOR_A, [TINT_A])
    inside, edge, beyond = tint_at(editor, scene, TINT_A), tint_at(editor, scene, [TINT_A[0] + 5.0, TINT_A[1]]), tint_at(editor, scene, [TINT_A[0] + 8.0, TINT_A[1]])
    check("tint: a tint stroke gives the samples under the brush the color as unorm8 (wetness 0) and leaves the sample beyond the radius white",
          stroke_a.get("recorded") and (inside == (bytes_a, 0)) and (edge == (bytes_a, 0)) and (beyond == ([255, 255, 255], 0))
          and (stroke_a["color_painted_sample_count"] > 100) and (stroke_a["color_hash"] != neutral_hash),
          f"inside {inside}, edge {edge}, beyond {beyond} (color {bytes_a}), count {stroke_a['color_painted_sample_count']}")
    stale = editor.call("get_navigation_status", {"scene_name": scene})
    check("tint: the stroke leaves the heights, the surface map and the walkability layer, rebuilds the terrain's chunk meshes of its samples "
          "(one of two) and no collision body, and a navigation mesh built before it stays current",
          (stroke_a["hash"] == base["hash"]) and (stroke_a["surface_hash"] == base["surface_hash"]) and (stroke_a["walkability_hash"] == base["walkability_hash"])
          and (stroke_a.get("rebuilt_chunks") == 1) and (stroke_a.get("rebuilt_bodies") == 0) and (stroke_a["collision_dirty_count"] == 0)
          and ([c["id"] for c in stroke_a["chunks"]] == [c["id"] for c in base["chunks"]])
          and (job.get("state") == "done") and not built.get("stale") and not stale.get("stale"),
          f"heights {stroke_a['hash'] == base['hash']}, surface {stroke_a['surface_hash'] == base['surface_hash']}, "
          f"walkability {stroke_a['walkability_hash'] == base['walkability_hash']}, chunks {stroke_a.get('rebuilt_chunks')}, "
          f"bodies {stroke_a.get('rebuilt_bodies')}, navigation {job.get('state')} {built.get('stale')} -> {stale.get('stale_reasons')}")

    # Drawn without a palette: the ramp's grass times the tint inside, the grass outside.
    image_1 = tint_image(editor, scene, "tint_1.pfm")
    before_in, after_in = tint_pixel(image_0, TINT_A), tint_pixel(image_1, TINT_A)
    before_out, after_out = tint_pixel(image_0, TINT_C), tint_pixel(image_1, TINT_C)
    check("tint render: without a palette the tinted ground's base color is the ramp's grass times the tint (the capture before the stroke "
          "times the color), not the untinted grass and not black, and the ground beyond the brush is unchanged",
          tint_close(before_in, TINT_GRASS, 0.02) and tint_close(after_in, tinted(before_in, bytes_a)) and not tint_close(after_in, before_in, 0.05)
          and (max(after_in) > 0.1) and tint_close(after_out, before_out, 1.0e-6),
          f"before {fmt_point(before_in)}, after {fmt_point(after_in)}, expected {fmt_point(tinted(before_in, bytes_a))}, "
          f"outside {fmt_point(before_out)} -> {fmt_point(after_out)}")

    # Painting white takes the tint off: the neutral hash and the untinted image; undo puts the tint back.
    white = tint_stroke(editor, scene, TINT_WHITE, [TINT_A], radius=TINT_RADIUS + 1.0)
    image_white = tint_image(editor, scene, "tint_white.pfm")
    tint_call(editor, scene, "undo")
    check("tint: painting white over the tint gives the neutral color hash, no painted sample and the image from before the first stroke bit for bit; "
          "its undo gives the tint back",
          white.get("recorded") and (white["color_hash"] == neutral_hash) and (white["color_painted_sample_count"] == 0)
          and (terrain_image_difference(image_white, image_0) == 0.0) and (tint_state(editor, scene)["color_hash"] == stroke_a["color_hash"]),
          f"hash neutral {white['color_hash'] == neutral_hash}, count {white['color_painted_sample_count']}, "
          f"image difference {terrain_image_difference(image_white, image_0)}")

    # Undo and redo of the first stroke: one entry, the hash and the image of each side.
    entries = undo_entries(editor)
    tint_call(editor, scene, "undo")
    undone = tint_state(editor, scene)["color_hash"]
    image_undone = tint_image(editor, scene, "tint_undone.pfm")
    tint_call(editor, scene, "redo")
    redone = tint_state(editor, scene)["color_hash"]
    image_redone = tint_image(editor, scene, "tint_redone.pfm")
    check("tint: the stroke is one undo entry; its undo restores the neutral hash and the image before it, its redo the tinted hash and image",
          (len(entries) == depth + 1) and ("Terrain stroke tint" in entries[-1].get("description", ""))
          and (undone == neutral_hash) and (terrain_image_difference(image_undone, image_0) == 0.0)
          and (redone == stroke_a["color_hash"]) and (terrain_image_difference(image_redone, image_1) == 0.0),
          f"entries {len(entries)} / {depth + 1} ({entries[-1].get('description', '')[:60] if entries else None}), undone {undone == neutral_hash}, "
          f"image {terrain_image_difference(image_undone, image_0)}, redone {redone == stroke_a['color_hash']}, image {terrain_image_difference(image_redone, image_1)}")

    # A weak stroke (0.1 full ranges per second, 1/60 s per dab: 0.425 units per dab) repeated converges on the color.
    bytes_b = tint_bytes(TINT_COLOR_B)
    distances = [204]  # the farthest channel of the color from white
    weak_recorded = []
    for _ in range(5):
        reply = tint_stroke(editor, scene, TINT_COLOR_B, [TINT_B] * 120, strength=0.1, time_step=1.0 / 60.0)
        weak_recorded.append(reply.get("recorded"))
        value = tint_at(editor, scene, TINT_B)[0]
        distances.append(max(abs(a - b) for a, b in zip(value, bytes_b)))
    around = [tint_at(editor, scene, [TINT_B[0] + dx, TINT_B[1] + dz])[0] for dx, dz in ((2.0, 0.0), (-3.0, 2.0), (0.0, -4.0))]
    # A stroke records exactly when the sample was not yet on the color, and then moves it closer.
    moving = all((distances[k] == 0) or (weak_recorded[k] and (distances[k + 1] < distances[k])) for k in range(5))
    check("tint: a weak tint stroke repeated converges on the color: each stroke moves the sample about 51 units closer, the first from 204 "
          "units, and the last ones reach the color exactly over the disk",
          moving and (180 > distances[1] > 120) and (distances[2] > 0) and (distances[-1] == 0) and all(value == bytes_b for value in around),
          f"distances {distances}, recorded {weak_recorded}, around {around} (color {bytes_b})")
    check("tint: each recorded stroke is one undo entry", len(undo_entries(editor)) == depth + 1 + sum(1 for r in weak_recorded if r),
          f"{len(undo_entries(editor))} entries, {depth} before, weak recorded {weak_recorded}")

    run_tint_box(editor, scene)
    run_tint_regions(editor, scene)
    run_tint_palette(editor, scene, bytes_a, bytes_b)
    run_tint_tool(editor, scene)
    run_tint_storage(editor, scene, plain_path, bytes_b)


def run_tint_box(editor, scene):
    """A tint stroke under a sleeping box rebuilds no body and leaves the box asleep where it lay."""
    editor.call("advance_time", {"mode": "manual"})
    try:
        box = drop_box(editor, scene, "tint box", TINT_BOX[0], 2.0, TINT_BOX[1])
        play_until_asleep(editor, scene, box)
        state = body_state(editor, scene, box)
        log_start = len(pav.read_log())
        stroke_reply = tint_stroke(editor, scene, TINT_COLOR_C, [TINT_BOX], radius=5.0)
        after = body_state(editor, scene, box)
        played = play_until_asleep(editor, scene, box, "revert")
        tint_call(editor, scene, "undo")
        after_undo = body_state(editor, scene, box)
        played_undo = play_until_asleep(editor, scene, box, "revert")
    finally:
        editor.call("advance_time", {"mode": "wall_clock"})
        editor.wait_idle()
    check("tint: a tint stroke under a sleeping box and its undo rebuild 0 collision bodies (none logged) and the box stays asleep at its position, and stays there in the play after it",
          (state.get("is_active") is False) and stroke_reply.get("recorded") and (stroke_reply.get("rebuilt_bodies") == 0)
          and ("collision of" not in pav.read_log()[log_start:]) and (after.get("is_active") is False) and (after.get("position") == state.get("position"))
          and (after_undo.get("is_active") is False) and (after_undo.get("position") == state.get("position"))
          and rests_again(played, state) and rests_again(played_undo, state),
          f"asleep before {state.get('is_active') is False}, rebuilt {stroke_reply.get('rebuilt_bodies')}, after {after.get('is_active')} {after.get('position')}, "
          f"after undo {after_undo.get('is_active')} {after_undo.get('position')} / {state.get('position')}")


def run_tint_regions(editor, scene):
    """Region remove and its undo, Upsample and Downsample keep the color layer by the library's rule."""
    before = tint_state(editor, scene)
    b_before = tint_at(editor, scene, TINT_B)
    tint_call(editor, scene, "terrain_remove_region", region=[1, 0])
    removed = tint_state(editor, scene)
    tint_call(editor, scene, "undo")
    back = tint_state(editor, scene)
    check("tint: removing the region of the weak strokes drops its painted samples, and its undo brings them back bit for bit",
          (removed["color_painted_sample_count"] < before["color_painted_sample_count"]) and (removed["color_painted_sample_count"] > 0)
          and (back["color_hash"] == before["color_hash"]) and (tint_at(editor, scene, TINT_B) == b_before),
          f"painted {before['color_painted_sample_count']} -> {removed['color_painted_sample_count']} -> {back['color_painted_sample_count']}")
    up = tint_call(editor, scene, "terrain_resample", direction="upsample")
    up_state = tint_state(editor, scene)
    up_b = tint_at(editor, scene, TINT_B)
    tint_call(editor, scene, "undo")
    up_undone = tint_state(editor, scene)["color_hash"]
    tint_call(editor, scene, "redo")
    down = tint_call(editor, scene, "terrain_resample", direction="downsample")
    down_state = tint_state(editor, scene)
    check("tint: Upsample makes each painted sample a 2 x 2 block (4 x the painted count, the color under B kept), its undo restores the layer, "
          "and a Downsample after it gives the original layer bit for bit",
          (up_state.get("sample_spacing") == 0.5) and (up_state["color_painted_sample_count"] == 4 * back["color_painted_sample_count"]) and (up_b == b_before)
          and (up_undone == back["color_hash"]) and (down_state.get("sample_spacing") == 1.0)
          and (down_state["color_hash"] == back["color_hash"]) and ("error" not in up) and ("error" not in down),
          f"up spacing {up_state.get('sample_spacing')} painted {up_state['color_painted_sample_count']} (4 x {back['color_painted_sample_count']}), B {up_b} / {b_before}, "
          f"undo {up_undone == back['color_hash']}, down {down_state.get('sample_spacing')} {down_state['color_hash'] == back['color_hash']}")


def run_tint_palette(editor, scene, bytes_a, bytes_b):
    """Drawn with a palette: the flat entry's base color times the tint, and a stroke under the palette against the capture before it."""
    names = ["Surface Flat", "Surface Steep", "Surface Snow"]
    for name in names:
        editor.call("create_material", {"scene_name": scene, "name": name, "base_color": list(SURFACE_MATERIALS[name]), "roughness": [0.7, 0.7], "metallic": 0.0})
        editor.wait_idle()
    tint_call(editor, scene, "terrain_set_palette", entries=names, rule={"flat": 0, "steep": 1, "snow": 2})
    image_p = tint_image(editor, scene, "tint_palette.pfm")
    pixel_a, pixel_b, pixel_out = tint_pixel(image_p, TINT_A), tint_pixel(image_p, TINT_B), tint_pixel(image_p, TINT_C)
    check("tint render: with a palette the tinted ground's base color is the flat entry's base color times the tint (A and B), the untinted "
          "ground the flat entry's color",
          tint_close(pixel_a, tinted(TINT_FLAT, bytes_a), 0.02) and tint_close(pixel_b, tinted(TINT_FLAT, bytes_b), 0.02)
          and tint_close(pixel_out, TINT_FLAT, 0.02) and not tint_close(pixel_a, pixel_out, 0.05) and not tint_close(pixel_b, pixel_out, 0.05),
          f"A {fmt_point(pixel_a)} / {fmt_point(tinted(TINT_FLAT, bytes_a))}, B {fmt_point(pixel_b)} / {fmt_point(tinted(TINT_FLAT, bytes_b))}, "
          f"untinted {fmt_point(pixel_out)} / {fmt_point(TINT_FLAT)}")
    bytes_c = tint_bytes(TINT_COLOR_C)
    stroke_c = tint_stroke(editor, scene, TINT_COLOR_C, [TINT_C])
    image_c = tint_image(editor, scene, "tint_palette_c.pfm")
    before_c, after_c = tint_pixel(image_p, TINT_C), tint_pixel(image_c, TINT_C)
    check("tint render: a tint stroke under a palette multiplies the capture before it by the color at the brush (not the untinted color, not black) "
          "and leaves the earlier tint at A",
          stroke_c.get("recorded") and tint_close(after_c, tinted(before_c, bytes_c)) and not tint_close(after_c, before_c, 0.05) and (max(after_c) > 0.1)
          and tint_close(tint_pixel(image_c, TINT_A), pixel_a, 1.0e-6),
          f"before {fmt_point(before_c)}, after {fmt_point(after_c)}, expected {fmt_point(tinted(before_c, bytes_c))}")


def tint_color_row(editor):
    """Whether Tool Properties shows the Tint Color row: ColorEdit3's channel fields, whose raw labels are ##X, ##Y and ##Z."""
    editor.wait_frames(3)
    items = editor.call("get_imgui_items", {"window": "Tool Properties", "limit": 1000, "visible_only": False}).get("items", [])
    return all(any(item.get("label") == label for item in items) for label in ("##X", "##Y", "##Z"))


def run_tint_tool(editor, scene):
    """The Terrain tool's Tint: terrain_set_tool_settings, the Tint Color row, a drag of one undo entry and Escape."""
    viewport = isolate_viewport(editor.call, scene_name=scene)
    title, camera_name = viewport.get("title"), viewport.get("camera")
    half = math.radians(-90.0) * 0.5
    editor.call("set_node_transform", {"scene_name": scene, "node_name": camera_name, "translation": [TINT_TOOL[0], 60.0, TINT_TOOL[1]],
                                       "rotation_xyzw": [math.sin(half), 0.0, 0.0, math.cos(half)]})
    editor.wait_idle()
    viewport = next(v for v in editor.call("get_viewports")["viewports"] if v.get("title") == title)
    cx, cy = viewport["x"] + viewport["width"] * 0.5, viewport["y"] + viewport["height"] * 0.5
    saved = tool_state(editor)
    editor.call("set_active_tool", {"tool": "terrain"})
    editor.call("set_window_visibility", {"title": "Tool Properties", "visible": True, "focus": True})
    try:
        accepted = editor.call("terrain_set_tool_settings", {"operation": "tint", "right_operation": "lower", "tint_color": [0.25, 0.5, 1.0],
                                                             "radius": 4.0, "shape": "circle", "falloff": 0.0, "spray_strength": 10.0})
        refusals = [editor.refusal("terrain_set_tool_settings", {"tint_color": value}) for value in ([1.5, 0.0, 0.0], [0.5, 0.5], "red")]
        kept = tool_state(editor)
        check("tint tool: terrain_set_tool_settings takes tint and the tint color, refuses a color outside 0 .. 1 or not of 3 numbers, and "
              "terrain_get_tool_settings carries the color",
              (accepted.get("operation") == "tint") and (accepted.get("tint_color") == [0.25, 0.5, 1.0])
              and all(value is not None for value in refusals) and (kept.get("tint_color") == [0.25, 0.5, 1.0]),
              f"{json.dumps({k: accepted.get(k) for k in ('operation', 'tint_color')})}, refusals {[(r or '')[:60] for r in refusals]}")
        editor.call("mouse_wheel", {"x": cx, "y": cy, "dy": 0.0})
        wait_tool(editor, lambda r: r.get("brush") is not None)
        tint_labels, _ = wt_tool_labels(editor)
        tint_row = tint_color_row(editor)
        editor.call("terrain_set_tool_settings", {"operation": "raise", "right_operation": "tint"})
        right_row = tint_color_row(editor)
        editor.call("terrain_set_tool_settings", {"operation": "raise", "right_operation": "lower"})
        sculpt_labels, _ = wt_tool_labels(editor)
        sculpt_row = tint_color_row(editor)
        check("tint tool: Tool Properties shows the Tint Color row, Spray Strength and Falloff while either button holds Tint, and no Tint Color "
              "row or Spray Strength for raise and lower",
              tint_row and right_row and not sculpt_row and all(label in tint_labels for label in ("Spray Strength", "Falloff"))
              and ("Spray Strength" not in sculpt_labels),
              f"rows left {tint_row}, right {right_row}, sculpt {sculpt_row}; tint {sorted(tint_labels)}, sculpt {sorted(sculpt_labels)}")

        editor.call("terrain_set_tool_settings", {"operation": "tint"})
        depth = len(undo_entries(editor))
        before = tint_state(editor, scene)
        editor.call("mouse_drag", {"from": [cx, cy], "to": [cx + 20.0, cy], "frames": 20, "hold": True})
        held = tool_state(editor)
        editor.call("mouse_release", {})
        editor.wait_idle()
        entries = undo_entries(editor)
        after = tint_state(editor, scene)
        value = tint_at(editor, scene, TINT_TOOL)
        check("tint tool: a left drag with Tint opens a tint stroke, gives the sample under the pointer the tint color and records one tint entry; "
              "the heights and the surface map are unchanged",
              held.get("stroke_open") and (held.get("stroke_operation") == "tint") and (value == (tint_bytes([0.25, 0.5, 1.0]), 0))
              and (len(entries) == depth + 1) and ("Terrain stroke tint" in entries[-1].get("description", ""))
              and (after["hash"] == before["hash"]) and (after["surface_hash"] == before["surface_hash"]) and (after["color_hash"] != before["color_hash"]),
              f"stroke {held.get('stroke_operation')}, value {value}, depth {len(entries)} / {depth + 1}")

        editor.call("terrain_set_tool_settings", {"tint_color": [1.0, 1.0, 0.0]})
        depth = len(undo_entries(editor))
        color_before = tint_state(editor, scene)["color_hash"]
        editor.call("mouse_drag", {"from": [cx, cy], "to": [cx + 20.0, cy], "frames": 10, "hold": True})
        held_hash = tint_state(editor, scene)["color_hash"]
        editor.call("key_press", {"key": "escape"})
        editor.call("mouse_release", {})
        editor.wait_idle()
        check("tint tool: Escape during a tint drag writes the layer from before the stroke back and records nothing",
              (held_hash != color_before) and (tint_state(editor, scene)["color_hash"] == color_before) and (len(undo_entries(editor)) == depth)
              and (tint_at(editor, scene, TINT_TOOL) == (tint_bytes([0.25, 0.5, 1.0]), 0)),
              f"changed while held {held_hash != color_before}, depth {len(undo_entries(editor))} / {depth}")
        tint_call(editor, scene, "undo")
    finally:
        for button in editor.call("get_input_state").get("buttons", []):
            editor.call("mouse_release", {"button": button})
        editor.call("set_active_tool", {"tool": None})
        editor.call("set_window_visibility", {"title": "Tool Properties", "visible": False})
        editor.call("terrain_set_tool_settings", {key: saved[key] for key in ("operation", "right_operation", "radius", "strength", "falloff", "shape",
                                                                              "spray_strength", "tint_color")})
        editor.wait_idle()


def run_tint_storage(editor, scene, plain_path, bytes_b):
    path = os.path.join(OUTPUT_DIR, "tint.glb")
    container = container_of(path)
    storage_id = tint_state(editor, scene)["storage_id"]
    saved = store_reply(save_scene(editor, scene, path))
    items = color_items(container)
    check("tint storage: a save writes one color item per tinted region (both) with the layer's byte form (ERCL, 64 x 64 x 4 bytes)",
          (saved.get("written_color_count") == 2) and (sorted(region for (_owner, region) in items) == [(0, 0), (1, 0)])
          and all((owner == storage_id) and (payload[:4] == b"ERCL") and (len(payload) == 12 + 64 * 64 * 4) for (owner, _region), payload in items.items()),
          f"{json.dumps(saved)[:300]}, items {sorted(items)}")
    tint_stroke(editor, scene, TINT_COLOR_A, [TINT_D], radius=2.0)
    incremental = store_reply(save_scene(editor, scene, path))
    check("tint storage: a save after a tint stroke in one region writes that region's color item alone and no heights, surface map or walkability",
          (incremental.get("written_color_count") == 1) and (incremental.get("written_region_count") == 0)
          and (incremental.get("written_surface_count") == 0) and (incremental.get("written_walkability_count") == 0),
          json.dumps(incremental)[:300])
    for point in (TINT_A, TINT_C, TINT_TOOL):
        tint_stroke(editor, scene, TINT_WHITE, [point], radius=TINT_RADIUS + 2.0)
    region_0 = tint_state(editor, scene)
    cleared = store_reply(save_scene(editor, scene, path))
    items = color_items(container)
    check("tint storage: painting every tinted sample of region 0 white removes its color item at the next save and keeps region 1's",
          (cleared.get("removed_item_count") == 1) and (cleared.get("written_color_count") == 0) and (sorted(region for (_owner, region) in items) == [(1, 0)])
          and (region_0["storage"]["dirty_color_region_count"] >= 1),
          f"{json.dumps(cleared)[:240]}, items {sorted(items)}")
    stored = tint_state(editor, scene)
    stored_b = tint_at(editor, scene, TINT_B)
    editor.close(scene)
    reopened = editor.load(path)
    opened = editor.call("terrain_get", {"scene_name": reopened, "terrain_name": TINT_NAME})
    opened_b = tint_at(editor, reopened, TINT_B)
    check("tint storage: save, close and open keep the color hash, the painted count and the tint under B",
          (opened["color_hash"] == stored["color_hash"]) and (opened["color_painted_sample_count"] == stored["color_painted_sample_count"])
          and (stored["color_painted_sample_count"] > 0) and (opened_b == stored_b) and (stored_b[0] == bytes_b) and (opened["storage"]["dirty_color_region_count"] == 0),
          f"hash {opened['color_hash'] == stored['color_hash']}, painted {opened['color_painted_sample_count']} / {stored['color_painted_sample_count']}, "
          f"B {opened_b} / {stored_b}")
    editor.close(reopened)
    plain = editor.load(plain_path)
    plain_state = editor.call("terrain_get", {"scene_name": plain, "terrain_name": TINT_NAME})
    check("tint storage: the container of the never tinted terrain (no color item) opens neutral",
          (plain_state["color_painted_sample_count"] == 0) and (tint_at(editor, plain, TINT_B) == ([255, 255, 255], 0)),
          f"painted {plain_state['color_painted_sample_count']}")
    editor.close(plain)


# --- wetness (doc/editor/terrain.md "Color layer", doc/plans/terrain_materials.md step 3) ---------
WET_NAME   = "Wet Terrain"
# The tint group's two flat regions of 64 samples at 1 m: world x -64 .. 63, z -32 .. 31.
WET_ARGS   = dict(WALK_ARGS, name=WET_NAME)
WET_EYE    = [0.0, 60.0, 0.0]
WET_A      = [-30.0, -10.0]  # region 0: a full wetness stroke
WET_B      = [30.0, 10.0]    # region 1: a weak wetness stroke
WET_C      = [-40.0, 15.0]   # region 0: never wetted
WET_TOOL   = [10.0, -12.0]   # region 1: the tool's drag on the plain terrain
WET_RADIUS = 6.0
WET_ROUGHNESS = 0.7          # the palette materials' roughness
SHADER_DEBUG_VERTEX_COLOR_ALPHA = 11
SHADER_DEBUG_ROUGHNESS          = 25
# A pixel inside a fully wet disk reads the interpolation of equal unorm8 alphas of 1 and the material record's fp32
# values; 1e-3 covers the barycentric rounding of the alpha and the base color factor's product.
WET_TOLERANCE = 1.0e-3


def wet_call(editor, scene, tool, name=WET_NAME, **arguments):
    reply = editor.call(tool, dict({"scene_name": scene, "terrain_name": name}, **arguments))
    editor.wait_idle()
    return reply


def wet_stroke(editor, scene, operation, points, name=WET_NAME, radius=WET_RADIUS, **extra):
    """A wet or dry stroke, by default strong enough (10 full ranges per second, one second per dab) to saturate at once."""
    arguments = dict({"operation": operation, "points": points, "radius": radius, "falloff": 0.0, "shape": "circle",
                      "strength": 10.0, "time_step": 1.0}, **extra)
    return wet_call(editor, scene, "terrain_stroke", name=name, **arguments)


def wet_at(editor, scene, point, name=WET_NAME):
    reply = editor.call("terrain_get_height", {"scene_name": scene, "terrain_name": name, "x": point[0], "z": point[1]})
    color = reply.get("color")
    return None if not color else (color["tint"], color["wetness"])


def wet_images(editor, scene, label, eye=WET_EYE):
    """The base color, roughness and vertex color alpha captures of the down camera."""
    return {
        mode: render_down(editor, scene, f"wet_{label}_{mode}.pfm", eye, shader_debug=debug)[1]
        for mode, debug in (("base", SHADER_DEBUG_BASE_COLOR), ("rough", SHADER_DEBUG_ROUGHNESS), ("alpha", SHADER_DEBUG_VERTEX_COLOR_ALPHA))
    }


def wet_pixel(image, point, eye=WET_EYE):
    return pixel_rgb(image, *project_down(eye, [point[0], 0.0, point[1]]))


def wet_expected(dry_base, dry_roughness, wetness, wet_roughness, wet_darkening):
    """The base color and roughness of D4: base * (1 - w * darkening), mix(r, min(r, wet roughness), w)."""
    base = tuple(c * (1.0 - wetness * wet_darkening) for c in dry_base)
    roughness = dry_roughness + (min(dry_roughness, wet_roughness) - dry_roughness) * wetness
    return base, roughness


def wet_matches(images, point, dry_base, dry_roughness, wet_roughness, wet_darkening, tolerance=WET_TOLERANCE):
    """(ok, detail): the base color and roughness at a point follow D4 at the wetness the alpha capture reads there."""
    wetness = wet_pixel(images["alpha"], point)[0]
    base, roughness = wet_expected(dry_base, dry_roughness, wetness, wet_roughness, wet_darkening)
    got_base, got_rough = wet_pixel(images["base"], point), wet_pixel(images["rough"], point)[0]
    ok = tint_close(got_base, base, tolerance) and (abs(got_rough - roughness) <= tolerance)
    return ok, f"w {wetness:.4f}, base {fmt_point(got_base)} / {fmt_point(base)}, roughness {got_rough:.4f} / {roughness:.4f}"


def wet_setting_is(reply, key, value):
    """A setting of a terrain_get reply equals a value as the float32 the terrain holds."""
    got = reply.get(key)
    return (got is not None) and (struct.unpack("<f", struct.pack("<f", got))[0] == struct.unpack("<f", struct.pack("<f", value))[0])


def move_content_y(editor):
    """The Move Content checkbox's centre y in Tool Properties, read a few frames after a change; None when absent."""
    editor.wait_frames(3)
    items = editor.call("get_imgui_items", {"window": "Tool Properties", "limit": 1000, "visible_only": False}).get("items", [])
    found = [item for item in items if item.get("display_label") == "Move Content"]
    return found[0]["center_y"] if found else None


def images_identical(first, second):
    return all(terrain_image_difference(first[key], second[key]) == 0.0 for key in first)


def run_wetness(editor):
    """The color layer's wetness in the editor (doc/editor/terrain.md "Color layer", doc/plans/terrain_materials.md step 3):
    Wet and Dry strokes, the drawn wetness under a palette (base color and roughness by the two settings), the settings'
    undo and storage, the opaque wet ground, and the wetness stored and not drawn without a palette."""
    scene = create_scene(editor)
    created = editor.call("terrain_create", dict(WET_ARGS, scene_name=scene))
    editor.wait_idle()
    neutral_hash = created["color_hash"]
    check("wetness settings: a new terrain has Wet Roughness 0.15 and Wet Darkening 0.4",
          wet_setting_is(created, "wet_roughness", 0.15) and wet_setting_is(created, "wet_darkening", 0.4),
          f"{created.get('wet_roughness')}, {created.get('wet_darkening')}")

    names = ["Wet Flat", "Wet Steep", "Wet Snow"]
    for name, color in zip(names, (TINT_FLAT, (0.1, 0.8, 0.1), (0.1, 0.1, 0.8))):
        editor.call("create_material", {"scene_name": scene, "name": name, "base_color": list(color), "roughness": [WET_ROUGHNESS, WET_ROUGHNESS], "metallic": 0.0})
        editor.wait_idle()
    wet_call(editor, scene, "terrain_set_palette", entries=names, rule={"flat": 0, "steep": 1, "snow": 2})

    # The refusals: wet and dry take no color, entry or patch anchor; the settings stay within 0 .. 1.
    depth = len(undo_entries(editor))
    stroke_base = {"scene_name": scene, "terrain_name": WET_NAME, "operation": "wet", "radius": WET_RADIUS, "points": [WET_A]}
    refusals = {label: editor.refusal("terrain_stroke", dict(stroke_base, **change)) for label, change in (
        ("wet with a color", {"color": [1.0, 0.0, 0.0]}),
        ("dry with an entry", {"operation": "dry", "entry": 0}),
        ("wet with a patch anchor", {"patch_anchor": "sample_grid"}),
        ("wet strength 20", {"strength": 20.0}),
    )}
    for label, value in (("wet roughness 1.5", {"wet_roughness": 1.5}), ("wet darkening -0.1", {"wet_darkening": -0.1}),
                         ("wet roughness text", {"wet_roughness": "wet"})):
        refusals[label] = editor.refusal("terrain_set_surface", dict({"scene_name": scene, "terrain_name": WET_NAME}, **value))
    unchanged = wet_call(editor, scene, "terrain_get")
    check("wetness: terrain_stroke refuses wet and dry with a color, an entry, a patch anchor or strength 20, and terrain_set_surface a "
          "wet roughness or darkening outside 0 .. 1 or not a number; nothing changes",
          all(value is not None for value in refusals.values()) and (unchanged["color_hash"] == neutral_hash)
          and wet_setting_is(unchanged, "wet_roughness", 0.15) and (len(undo_entries(editor)) == depth),
          json.dumps({k: (v or "")[:70] for k, v in refusals.items()}))

    dry = wet_images(editor, scene, "dry")
    dry_base_a, dry_rough_a = wet_pixel(dry["base"], WET_A), wet_pixel(dry["rough"], WET_A)[0]
    check("wetness render: under a palette the dry ground's vertex color alpha is 0, its base color the flat entry's and its roughness 0.7",
          (wet_pixel(dry["alpha"], WET_A) == (0.0, 0.0, 0.0)) and tint_close(dry_base_a, TINT_FLAT, 0.02) and (abs(dry_rough_a - WET_ROUGHNESS) < 1.0e-6),
          f"alpha {fmt_point(wet_pixel(dry['alpha'], WET_A))}, base {fmt_point(dry_base_a)}, roughness {dry_rough_a}")

    # A full wet stroke at A: wetness 255 under the brush, 0 beyond, the tint kept; one undo entry, no body.
    depth = len(undo_entries(editor))
    wet_a = wet_stroke(editor, scene, "wet", [WET_A])
    entries = undo_entries(editor)
    inside, beyond = wet_at(editor, scene, WET_A), wet_at(editor, scene, [WET_A[0] + 8.0, WET_A[1]])
    check("wetness: a wet stroke gives the samples under the brush wetness 255 and leaves the tint white and the sample beyond the radius dry; "
          "it is one 'wet' undo entry and rebuilds the chunk of its samples and no collision body",
          wet_a.get("recorded") and (inside == ([255, 255, 255], 255)) and (beyond == ([255, 255, 255], 0))
          and (wet_a["color_hash"] != neutral_hash) and (wet_a["hash"] == created["hash"]) and (wet_a["surface_hash"] == created["surface_hash"])
          and (wet_a.get("rebuilt_chunks") == 1) and (wet_a.get("rebuilt_bodies") == 0)
          and (len(entries) == depth + 1) and ("Terrain stroke wet" in entries[-1].get("description", "")),
          f"inside {inside}, beyond {beyond}, chunks {wet_a.get('rebuilt_chunks')}, bodies {wet_a.get('rebuilt_bodies')}, "
          f"entries {len(entries)} / {depth + 1} {entries[-1].get('description', '')[:50] if entries else ''}")

    wet = wet_images(editor, scene, "wet")
    ok_a, detail_a = wet_matches(wet, WET_A, dry_base_a, dry_rough_a, 0.15, 0.4)
    check("wetness render: under the full wet stroke the alpha is 1, the base color the dry one times 0.6 (Wet Darkening 0.4) and the "
          "roughness 0.15 (Wet Roughness), not the dry values; the ground beyond the brush is unchanged bit for bit",
          ok_a and (abs(wet_pixel(wet["alpha"], WET_A)[0] - 1.0) <= WET_TOLERANCE) and (wet_pixel(wet["rough"], WET_A)[0] < 0.2)
          and all(wet_pixel(wet[key], WET_C) == wet_pixel(dry[key], WET_C) for key in wet),
          detail_a)

    # A weak wet stroke at B: a partial wetness; the base color and roughness follow D4 at the alpha read there.
    weak = wet_stroke(editor, scene, "wet", [WET_B], strength=0.5, time_step=0.25)
    weak_value = wet_at(editor, scene, WET_B)
    weak_images = wet_images(editor, scene, "weak")
    dry_base_b, dry_rough_b = wet_pixel(dry["base"], WET_B), wet_pixel(dry["rough"], WET_B)[0]
    ok_b, detail_b = wet_matches(weak_images, WET_B, dry_base_b, dry_rough_b, 0.15, 0.4)
    alpha_b = wet_pixel(weak_images["alpha"], WET_B)[0]
    check("wetness render: a weak wet stroke gives a partial wetness (0.125 full ranges, about 32), drawn as the alpha wetness / 255; the "
          "base color and roughness there are D4 at that wetness",
          weak.get("recorded") and (20 <= weak_value[1] <= 44) and (abs(alpha_b - (weak_value[1] / 255.0)) <= WET_TOLERANCE) and ok_b,
          f"wetness {weak_value}, alpha {alpha_b:.4f}, {detail_b}")

    # The two settings: each edit changes the image by D4, is one undo entry, and its undo restores the image bit for bit.
    for key, value, darkening, roughness in (("wet_roughness", 0.4, 0.4, 0.4), ("wet_darkening", 0.8, 0.8, 0.15)):
        depth = len(undo_entries(editor))
        before = wet_images(editor, scene, f"{key}_before")
        changed = wet_call(editor, scene, "terrain_set_surface", **{key: value})
        after = wet_images(editor, scene, f"{key}_after")
        entries = undo_entries(editor)
        wet_call(editor, scene, "undo")
        undone = wet_images(editor, scene, f"{key}_undone")
        reverted = wet_call(editor, scene, "terrain_get")
        ok, detail = wet_matches(after, WET_A, dry_base_a, dry_rough_a, roughness, darkening)
        check(f"wetness settings: terrain_set_surface {key} {value} records one entry, changes the wet ground by D4 (not the dry ground) and its "
              "undo restores the setting and the images bit for bit",
              changed.get("recorded") and wet_setting_is(changed, key, value) and (changed.get("rebuilt_chunks") == 0) and (len(entries) == depth + 1)
              and ok and not images_identical(after, before) and all(wet_pixel(after[k], WET_C) == wet_pixel(before[k], WET_C) for k in after)
              and images_identical(undone, before) and not wet_setting_is(reverted, key, value),
              f"{detail}; entries {len(entries)} / {depth + 1}, undone {images_identical(undone, before)}")

    # Opaque: a box under the fully wet ground does not show through it.
    box = follow_box(editor, scene, "wet box", WET_A[0], -3.0, WET_A[1], size=2.0)
    boxed = wet_images(editor, scene, "boxed")
    lit_box = render_down(editor, scene, "wet_boxed_lit.pfm", WET_EYE, shader_debug=SHADER_DEBUG_NONE)[1]
    editor.call("delete_nodes", {"scene_name": scene, "ids": [box]})
    editor.wait_idle()
    lit = render_down(editor, scene, "wet_lit.pfm", WET_EYE, shader_debug=SHADER_DEBUG_NONE)[1]
    check("wetness render: wet ground is opaque: a box below the fully wet disk changes neither the debug captures nor the lit capture",
          images_identical(boxed, weak_images) and (terrain_image_difference(lit_box, lit) == 0.0),
          f"debug {images_identical(boxed, weak_images)}, lit {terrain_image_difference(lit_box, lit)}")

    # Dry over both strokes: the neutral hash and the images from before the first wet stroke, bit for bit.
    dried = wet_stroke(editor, scene, "dry", [WET_A, WET_B], radius=WET_RADIUS + 1.0)
    dried_images = wet_images(editor, scene, "dried")
    check("wetness: a dry stroke over both wet disks gives the neutral color hash and the captures from before the wet strokes bit for bit",
          dried.get("recorded") and (dried["color_hash"] == neutral_hash) and images_identical(dried_images, dry)
          and (wet_at(editor, scene, WET_A) == ([255, 255, 255], 0)),
          f"hash {dried['color_hash'] == neutral_hash}, images {[terrain_image_difference(dried_images[k], dry[k]) for k in dry]}")
    wet_call(editor, scene, "undo")

    run_wetness_storage(editor, scene)
    run_wetness_plain(editor)


def run_wetness_storage(editor, scene):
    """Save, close and open keep the wetness and the two settings."""
    wet_call(editor, scene, "terrain_set_surface", wet_roughness=0.25, wet_darkening=0.6)
    stored = wet_call(editor, scene, "terrain_get")
    stored_a, stored_b = wet_at(editor, scene, WET_A), wet_at(editor, scene, WET_B)
    images = wet_images(editor, scene, "stored")
    path = os.path.join(OUTPUT_DIR, "wetness.glb")
    saved = store_reply(save_scene(editor, scene, path))
    editor.close(scene)
    reopened = editor.load(path)
    opened = editor.call("terrain_get", {"scene_name": reopened, "terrain_name": WET_NAME})
    opened_images = wet_images(editor, reopened, "opened")
    check("wetness storage: save, close and open keep the color hash, the wetness under A and B and Wet Roughness 0.25 and Wet Darkening 0.6, "
          "and the captures bit for bit",
          (saved.get("outcome") == "stored") and (opened["color_hash"] == stored["color_hash"]) and (stored_a[1] == 255) and (stored_b[1] > 0)
          and (wet_at(editor, reopened, WET_A) == stored_a) and (wet_at(editor, reopened, WET_B) == stored_b)
          and wet_setting_is(opened, "wet_roughness", 0.25) and wet_setting_is(opened, "wet_darkening", 0.6) and images_identical(opened_images, images),
          f"save {saved.get('outcome')}, hash {opened['color_hash'] == stored['color_hash']}, A {stored_a}, B {stored_b}, "
          f"settings {opened.get('wet_roughness')} {opened.get('wet_darkening')}, images {images_identical(opened_images, images)}")
    editor.close(reopened)


def run_wetness_plain(editor):
    """Without a palette a wet stroke changes the color layer and not the image; the tool says so in Tool Properties."""
    scene = create_scene(editor)
    created = editor.call("terrain_create", dict(WET_ARGS, scene_name=scene))
    editor.wait_idle()
    before = wet_images(editor, scene, "plain_before")
    lit_before = render_down(editor, scene, "wet_plain_lit_before.pfm", WET_EYE, shader_debug=SHADER_DEBUG_NONE)[1]
    stroke = wet_stroke(editor, scene, "wet", [WET_A])
    after = wet_images(editor, scene, "plain_after")
    lit_after = render_down(editor, scene, "wet_plain_lit_after.pfm", WET_EYE, shader_debug=SHADER_DEBUG_NONE)[1]
    check("wetness without a palette: a wet stroke stores wetness 255 and changes the color hash, while the alpha stays 1 and the base color, "
          "roughness and lit captures are unchanged bit for bit",
          stroke.get("recorded") and (wet_at(editor, scene, WET_A)[1] == 255) and (stroke["color_hash"] != created["color_hash"])
          and all(abs(c - 1.0) < 1.0e-6 for c in wet_pixel(after["alpha"], WET_A)) and images_identical(after, before) and (terrain_image_difference(lit_after, lit_before) == 0.0),
          f"recorded {stroke.get('recorded')}, hash {created['color_hash']} -> {stroke['color_hash']}, "
          f"wetness {wet_at(editor, scene, WET_A)}, alpha {wet_pixel(after['alpha'], WET_A)}, same {images_identical(after, before)}, "
          f"lit {terrain_image_difference(lit_after, lit_before)}")
    run_wetness_tool(editor, scene)
    editor.close(scene)


def run_wetness_tool(editor, scene):
    """The Terrain tool's Wet and Dry: terrain_set_tool_settings, the empty palette line, a drag of one undo entry."""
    viewport = isolate_viewport(editor.call, scene_name=scene)
    title, camera_name = viewport.get("title"), viewport.get("camera")
    half = math.radians(-90.0) * 0.5
    editor.call("set_node_transform", {"scene_name": scene, "node_name": camera_name, "translation": [WET_TOOL[0], 60.0, WET_TOOL[1]],
                                       "rotation_xyzw": [math.sin(half), 0.0, 0.0, math.cos(half)]})
    editor.wait_idle()
    viewport = next(v for v in editor.call("get_viewports")["viewports"] if v.get("title") == title)
    cx, cy = viewport["x"] + viewport["width"] * 0.5, viewport["y"] + viewport["height"] * 0.5
    saved = tool_state(editor)
    editor.call("set_active_tool", {"tool": "terrain"})
    editor.call("set_window_visibility", {"title": "Tool Properties", "visible": True, "focus": True})
    try:
        accepted = editor.call("terrain_set_tool_settings", {"operation": "wet", "right_operation": "dry", "radius": 4.0, "shape": "circle",
                                                             "falloff": 0.0, "spray_strength": 10.0})
        editor.call("mouse_wheel", {"x": cx, "y": cy, "dy": 0.0})
        wait_tool(editor, lambda r: r.get("brush") is not None)
        wet_labels, _ = wt_tool_labels(editor)
        # The empty palette line sits above Move Content: it moves the checkbox down by one line per wetting button.
        editor.call("terrain_set_tool_settings", {"operation": "wet", "right_operation": "raise"})
        y_line = move_content_y(editor)
        names = ["Wet Plain Flat"]
        editor.call("create_material", {"scene_name": scene, "name": names[0], "base_color": [0.5, 0.5, 0.5], "roughness": [0.7, 0.7], "metallic": 0.0})
        editor.wait_idle()
        wet_call(editor, scene, "terrain_set_palette", entries=names, rule={"flat": 0, "steep": 0, "snow": 0})
        editor.call("terrain_set_tool_settings", {"operation": "wet", "right_operation": "raise"})
        y_palette = move_content_y(editor)
        wet_call(editor, scene, "undo")
        editor.call("terrain_set_tool_settings", {"operation": "wet", "right_operation": "dry"})
        check("wetness tool: terrain_set_tool_settings takes wet and dry with Spray Strength and Falloff shown; on the terrain without a palette "
              "Wet adds the empty palette line above Move Content, which the same rows with a palette set lack (the checkbox one line higher)",
              (accepted.get("operation") == "wet") and (accepted.get("right_operation") == "dry")
              and all(label in wet_labels for label in ("Spray Strength", "Falloff"))
              and (None not in (y_line, y_palette)) and (y_line > y_palette + 5.0),
              f"{accepted.get('operation')} {accepted.get('right_operation')}, Move Content y without a palette {y_line}, "
              f"with palette {y_palette}, labels {sorted(wet_labels)}")

        depth = len(undo_entries(editor))
        before = tint_state_named(editor, scene, WET_NAME)
        editor.call("mouse_drag", {"from": [cx, cy], "to": [cx + 20.0, cy], "frames": 20, "hold": True})
        held = tool_state(editor)
        editor.call("mouse_release", {})
        editor.wait_idle()
        entries = undo_entries(editor)
        value = wet_at(editor, scene, WET_TOOL)
        check("wetness tool: a left drag with Wet opens a wet stroke, wets the sample under the pointer to 255 and records one wet entry",
              held.get("stroke_open") and (held.get("stroke_operation") == "wet") and (value == ([255, 255, 255], 255))
              and (len(entries) == depth + 1) and ("Terrain stroke wet" in entries[-1].get("description", ""))
              and (tint_state_named(editor, scene, WET_NAME)["color_hash"] != before["color_hash"]),
              f"stroke {held.get('stroke_operation')}, value {value}, depth {len(entries)} / {depth + 1}")
    finally:
        for button in editor.call("get_input_state").get("buttons", []):
            editor.call("mouse_release", {"button": button})
        editor.call("set_active_tool", {"tool": None})
        editor.call("set_window_visibility", {"title": "Tool Properties", "visible": False})
        editor.call("terrain_set_tool_settings", {key: saved[key] for key in ("operation", "right_operation", "radius", "strength", "falloff", "shape",
                                                                              "spray_strength")})
        editor.wait_idle()


def tint_state_named(editor, scene, name):
    return terrain_get_named(editor, scene, name)


# --- macro variation (doc/editor/terrain.md "Macro variation", doc/plans/terrain_materials.md step 4) ---
MACRO_NAME = "Macro Terrain"
MACRO_ARGS = dict(WALK_ARGS, name=MACRO_NAME)  # world x -64 .. 63, z -32 .. 31, flat at 0
MACRO_EYE  = [0.0, 60.0, 0.0]
MACRO_SHIFT = 8.0  # metres the terrain moves along x
# World points inside the terrain before and after the shift, along z = 5.
MACRO_POINTS = [[x, 5.0] for x in range(-50, 50, 3)]


def macro_call(editor, scene, tool, **arguments):
    reply = editor.call(tool, dict({"scene_name": scene, "terrain_name": MACRO_NAME}, **arguments))
    editor.wait_idle()
    return reply


def macro_image(editor, scene, label):
    return render_down(editor, scene, f"macro_{label}.pfm", MACRO_EYE, shader_debug=SHADER_DEBUG_BASE_COLOR)[1]


def macro_sign_changes(image):
    """Sign changes of the luminance about its mean along the image's middle row, over the terrain's finite pixels."""
    width, height, pixels = image
    y = height // 2
    values = [luminance(pixels[4 * (y * width + x):4 * (y * width + x) + 3]) for x in range(width)]
    values = [v for v in values if math.isfinite(v)]
    if not values:
        return 0
    mean = sum(values) / len(values)
    signs = [v > mean for v in values]
    return sum(1 for a, b in zip(signs, signs[1:]) if a != b)


def macro_points_difference(first, second, offset=0.0):
    """The largest channel difference of the first image at each MACRO_POINT and the second at that point plus offset."""
    worst = 0.0
    for x, z in MACRO_POINTS:
        a = pixel_rgb(first, *project_down(MACRO_EYE, [x, 0.0, z]))
        b = pixel_rgb(second, *project_down(MACRO_EYE, [x + offset, 0.0, z]))
        worst = max(worst, max(abs(u - v) for u, v in zip(a, b)))
    return worst


def run_macro(editor):
    """The terrain's macro variation (doc/editor/terrain.md "Macro variation"): the settings, their refusals, undo and
    storage; on against off, strength 0, the pattern tied to the world, the two scales' wavelengths, under a palette."""
    scene = create_scene(editor)
    created = editor.call("terrain_create", dict(MACRO_ARGS, scene_name=scene))
    editor.wait_idle()
    check("macro: a new terrain has Macro Variation off",
          (created.get("macro_variation") is False) and (created.get("macro_strength") == 1.0) and (created.get("macro_scale_0", 0.0) > 0.0),
          f"{created.get('macro_variation')}, strength {created.get('macro_strength')}, scales {created.get('macro_scale_0')} {created.get('macro_scale_1')}")
    depth = len(undo_entries(editor))
    refusals = {label: editor.refusal("terrain_set_surface", dict({"scene_name": scene, "terrain_name": MACRO_NAME}, **change)) for label, change in (
        ("scale 0.05", {"macro_scale_0": 0.05}), ("scale 20000", {"macro_scale_1": 20000.0}), ("strength 1.5", {"macro_strength": 1.5}),
        ("color 1.5", {"macro_color_0": [1.5, 0.5, 0.5]}), ("color of 2", {"macro_color_1": [0.5, 0.5]}), ("switch text", {"macro_variation": "on"}),
    )}
    check("macro: terrain_set_surface refuses a scale outside 0.1 .. 10000 m, a strength outside 0 .. 1, a color outside 0 .. 1 or not of 3 "
          "numbers and a switch that is not a boolean; nothing is recorded",
          all(value is not None for value in refusals.values()) and (len(undo_entries(editor)) == depth)
          and (macro_call(editor, scene, "terrain_get").get("macro_variation") is False),
          json.dumps({k: (v or "")[:60] for k, v in refusals.items()}))

    off = macro_image(editor, scene, "off")
    on_reply = macro_call(editor, scene, "terrain_set_surface", macro_variation=True)
    on = macro_image(editor, scene, "on")
    entries = undo_entries(editor)
    width, height, pixels = on
    changed = sum(1 for i in range(0, len(pixels), 4) if math.isfinite(pixels[i]) and (abs(pixels[i] - off[2][i]) > 1.0e-3))
    finite = sum(1 for i in range(0, len(pixels), 4) if math.isfinite(pixels[i]))
    macro_call(editor, scene, "undo")
    undone = macro_image(editor, scene, "undone")
    check("macro: Macro Variation on is one undo entry that rebuilds no chunk and changes the base color capture over most of the terrain "
          "(not black); its undo gives the capture with it off bit for bit",
          on_reply.get("recorded") and (on_reply.get("rebuilt_chunks") == 0) and (len(entries) == depth + 1)
          and (changed > finite // 2) and (min(luminance(pixel_rgb(on, x, y)) for x, y in ((40, 90), (160, 90), (280, 90))) > 0.01)
          and (terrain_image_difference(undone, off) == 0.0),
          f"recorded {on_reply.get('recorded')}, chunks {on_reply.get('rebuilt_chunks')}, entries {len(entries)} / {depth + 1}, "
          f"changed {changed} / {finite}, undone {terrain_image_difference(undone, off)}")

    macro_call(editor, scene, "terrain_set_surface", macro_variation=True, macro_strength=0.0)
    zero = macro_image(editor, scene, "zero")
    macro_call(editor, scene, "terrain_set_surface", macro_strength=1.0)
    check("macro: Macro Strength 0 with the switch on gives the capture with it off bit for bit",
          terrain_image_difference(zero, off) == 0.0, f"difference {terrain_image_difference(zero, off)}")

    # The pattern stays in the world: the terrain moved along x keeps the color at each world point, and the color does not
    # follow the terrain (the pattern at the shifted point differs).
    before = macro_image(editor, scene, "unmoved")
    position = created.get("position", [-64.0, 0.0, -32.0])
    editor.call("set_node_transform", {"scene_name": scene, "node_name": MACRO_NAME, "translation": [position[0] + MACRO_SHIFT, position[1], position[2]]})
    editor.wait_idle()
    moved = macro_image(editor, scene, "moved")
    moved_position = macro_call(editor, scene, "terrain_get").get("position")
    editor.call("set_node_transform", {"scene_name": scene, "node_name": MACRO_NAME, "translation": position})
    editor.wait_idle()
    stays, follows = macro_points_difference(before, moved), macro_points_difference(before, moved, MACRO_SHIFT)
    check("macro: the pattern is tied to the world position: after the terrain moves 8 m along x the base color at each world point is the "
          "same (within 1e-3, the interpolated position's rounding), while the color 8 m on differs",
          (moved_position is not None) and (abs(moved_position[0] - (position[0] + MACRO_SHIFT)) < 1.0e-4) and (stays < 1.0e-3) and (follows > 0.02),
          f"position {moved_position}, same point {stays:.6f}, shifted point {follows:.4f}")

    # The two scales set the wavelengths: the sign changes along a row grow as a scale shrinks.
    counts = {}
    for label, change in (
        ("scale_0 4", {"macro_color_0": [0.2, 0.2, 0.2], "macro_color_1": [1.0, 1.0, 1.0], "macro_scale_0": 4.0}),
        ("scale_0 16", {"macro_scale_0": 16.0}),
        ("scale_1 4", {"macro_color_0": [1.0, 1.0, 1.0], "macro_color_1": [0.2, 0.2, 0.2], "macro_scale_1": 4.0}),
        ("scale_1 16", {"macro_scale_1": 16.0}),
    ):
        macro_call(editor, scene, "terrain_set_surface", **change)
        counts[label] = macro_sign_changes(macro_image(editor, scene, label.replace(" ", "_")))
    check("macro: each scale sets its color's wavelength: along the middle row the noise at 4 m crosses its mean more than twice as often as at "
          "16 m, for Macro Scale 1 and Macro Scale 2 (a constant image crosses it never)",
          (counts["scale_0 4"] > 2 * counts["scale_0 16"]) and (counts["scale_0 16"] >= 2)
          and (counts["scale_1 4"] > 2 * counts["scale_1 16"]) and (counts["scale_1 16"] >= 2),
          json.dumps(counts))

    # Under a palette: on changes the image, off restores it bit for bit.
    names = ["Macro Flat"]
    editor.call("create_material", {"scene_name": scene, "name": names[0], "base_color": list(TINT_FLAT), "roughness": [0.7, 0.7], "metallic": 0.0})
    editor.wait_idle()
    macro_call(editor, scene, "terrain_set_palette", entries=names, rule={"flat": 0, "steep": 0, "snow": 0})
    palette_on = macro_image(editor, scene, "palette_on")
    macro_call(editor, scene, "terrain_set_surface", macro_variation=False)
    palette_off = macro_image(editor, scene, "palette_off")
    macro_call(editor, scene, "terrain_set_surface", macro_variation=True)
    palette_on_again = macro_image(editor, scene, "palette_on_again")
    flat = pixel_rgb(palette_off, *project_down(MACRO_EYE, [0.0, 0.0, 5.0]))
    check("macro under a palette: the switch changes the base color capture of the palette entry, off gives the entry's color, and on again "
          "gives the first on capture bit for bit",
          (terrain_image_difference(palette_on, palette_off) > 0.02) and tint_close(flat, TINT_FLAT, 0.02)
          and (terrain_image_difference(palette_on_again, palette_on) == 0.0),
          f"on / off {terrain_image_difference(palette_on, palette_off):.4f}, flat {fmt_point(flat)}, again {terrain_image_difference(palette_on_again, palette_on)}")

    # Save, close and open keep the settings and the capture.
    macro_call(editor, scene, "terrain_set_surface", macro_color_0=[0.3, 0.6, 0.9], macro_scale_0=7.5, macro_scale_1=33.0, macro_strength=0.75)
    stored = macro_call(editor, scene, "terrain_get")
    stored_image = macro_image(editor, scene, "stored")
    path = os.path.join(OUTPUT_DIR, "macro.glb")
    saved = store_reply(save_scene(editor, scene, path))
    editor.close(scene)
    reopened = editor.load(path)
    opened = editor.call("terrain_get", {"scene_name": reopened, "terrain_name": MACRO_NAME})
    opened_image = macro_image(editor, reopened, "opened")
    keys = ("macro_variation", "macro_color_0", "macro_color_1", "macro_scale_0", "macro_scale_1", "macro_strength")
    check("macro storage: save, close and open keep the switch, both colors, both scales and the strength, and the capture bit for bit",
          (saved.get("outcome") == "stored") and all(opened.get(key) == stored.get(key) for key in keys) and (stored.get("macro_scale_0") == 7.5)
          and (terrain_image_difference(opened_image, stored_image) == 0.0),
          f"save {saved.get('outcome')}, {json.dumps({key: (stored.get(key), opened.get(key)) for key in keys})[:300]}, "
          f"image {terrain_image_difference(opened_image, stored_image)}")
    editor.close(reopened)


# The windows each group shows beside the viewport (Window_layout); one a check shows besides is docked on the spot.
GROUP_WINDOWS = {
    "regions":          ["Create", "Properties"],
    "place":            ["Level Kit", "Tool Properties"],
    "surface":          ["Properties"],
    "resample":         ["Properties"],
    "walkability tool": ["Tool Properties"],
    "follow":           ["Tool Properties"],
    "tint":             ["Tool Properties"],
    "wetness":          ["Tool Properties"],
    "uv":               ["Properties"],
}


def get_baseline_image(editor, scene):
    """Rendered by the baseline group, or here when this run's job starts at the render group."""
    path = os.path.join(OUTPUT_DIR, "empty.pfm")
    if not os.path.isfile(path):
        render_baseline(editor, scene)
    return path


def render_baseline(editor, scene):
    """The render group's empty image: its camera with the terrain undone, so it runs while the terrain is the last edit."""
    eye_x, eye_z = TERRAIN_ORIGIN[0] + 40.0, TERRAIN_ORIGIN[2] + 40.0
    ground = height_at(editor, scene, eye_x, eye_z)["height"]
    editor.call("undo")
    editor.wait_idle()
    render(editor, scene, "empty.pfm", [eye_x, ground + 4.0, eye_z], [eye_x + 120.0, ground - 40.0, eye_z + 120.0])
    editor.call("redo")
    editor.wait_idle()


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--editor", default=DEFAULT_EDITOR)
    parser.add_argument("--only-create", action="store_true", help="run only the create group")
    parser.add_argument("--only-render", action="store_true", help="run only the render group")
    parser.add_argument("--only-pick",   action="store_true", help="run only the pick group")
    parser.add_argument("--only-query",  action="store_true", help="run only the query group (terrain_raycast)")
    parser.add_argument("--only-collision", action="store_true", help="run only the collision group (chunk bodies)")
    parser.add_argument("--only-regions", action="store_true", help="run only the regions group")
    parser.add_argument("--only-sculpt", action="store_true", help="run only the sculpt group (MCP strokes and the Terrain tool)")
    parser.add_argument("--only-undo",   action="store_true", help="run only the undo group")
    parser.add_argument("--only-save",   action="store_true", help="run only the save group (the terrain container)")
    parser.add_argument("--only-place",  action="store_true", help="run only the place group (Level Kit drags, the Brush tool and foliage on a terrain)")
    parser.add_argument("--only-navigation", action="store_true", help="run only the navigation group (terrains as navigation input)")
    parser.add_argument("--only-surface", action="store_true", help="run only the surface group (palette, rule and painting)")
    parser.add_argument("--only-edges",  action="store_true", help="run only the edges group (edge lines on the chunks)")
    parser.add_argument("--only-resample", action="store_true", help="run only the resample group (upsample and downsample)")
    parser.add_argument("--only-resample-limit", action="store_true", help="run only the resample sample limit check (1088 chunks; a run without --only leaves it out)")
    parser.add_argument("--only-uv", action="store_true", help="run only the uv group (generated texture coordinates)")
    parser.add_argument("--only-walkability", action="store_true", help="run only the walkability group (the walkability layer)")
    parser.add_argument("--only-walkability-tool", action="store_true", help="run only the walkability tool group (the Terrain tool without walkability operations, and the overlay)")
    parser.add_argument("--only-follow", action="store_true", help="run only the follow group (content following a height stroke)")
    parser.add_argument("--only-tint", action="store_true", help="run only the tint group (the color layer's tint)")
    parser.add_argument("--only-macro", action="store_true", help="run only the macro group (the terrain's macro variation)")
    parser.add_argument("--only-wetness", action="store_true", help="run only the wetness group (the color layer's wetness and its settings)")
    parser.add_argument("--keep", action="store_true", help="keep the work directory with the rendered images")
    verify_jobs.add_arguments(parser)
    args = parser.parse_args()
    if verify_jobs.is_parent(args):
        return verify_jobs.run_jobs(args, "terrain")
    verify_jobs.enter_working_directory(args, pav)
    only = {name for name, value in vars(args).items() if name.startswith("only_") and value}

    start = time.monotonic()
    global OUTPUT_DIR
    OUTPUT_DIR = os.path.realpath(tempfile.mkdtemp(prefix="terrain_verify_"))
    print(f"work directory {OUTPUT_DIR}", flush=True)
    editor = None
    try:
        editor = Editor(args.editor)
        Window_layout(editor).set([])
        scene = create_scene(editor)
        add_sun(editor, scene)
        created = create_terrain(editor, scene)
        paint_known = "the known ones"
        timer_known = "the GPU timer pool warning"
        # (name, the --only option's name, the checks, the warnings the group may log and how its check calls them, or None: no check of the log)
        table = [
            ("baseline",         "only_render",           lambda: render_baseline(editor, scene), None),
            ("create",           "only_create",           lambda: run_create(editor, scene, created), ((), None)),
            ("render",           "only_render",           lambda: run_render(editor, scene, created, get_baseline_image(editor, scene)), None),
            ("pick",             "only_pick",             lambda: run_pick(editor, scene, created), None),
            ("query",            "only_query",            lambda: run_query(editor), ((), None)),
            ("collision",        "only_collision",        lambda: run_collision(editor), ((BOX_NORMAL_WARNING,), None)),
            ("regions",          "only_regions",          lambda: run_regions(editor, scene), ((), None)),
            ("sculpt",           "only_sculpt",           lambda: run_sculpt(editor, scene), ((BOX_NORMAL_WARNING,), None)),
            ("undo",             "only_undo",             lambda: run_undo(editor, scene), ((BOX_NORMAL_WARNING,), None)),
            ("edges",            "only_edges",            lambda: run_edges(editor, scene), None),
            ("place",            "only_place",            lambda: run_place(editor), None),
            # The bell's scene images exhaust the GPU timer pool (doc/plans/open_items.md "GPU timer slot pool exhausted").
            ("navigation",       "only_navigation",       lambda: run_navigation(editor), (PAINT_KNOWN_WARNINGS, timer_known)),
            ("save",             "only_save",             lambda: run_save(editor), None),
            ("surface",          "only_surface",          lambda: run_surface(editor), None),
            ("resample",         "only_resample",         lambda: run_resample(editor), None),
            ("resample limit",   "only_resample_limit",   lambda: run_resample_limit(editor), None),
            ("walkability",      "only_walkability",      lambda: run_walkability(editor), (PAINT_KNOWN_WARNINGS, paint_known)),
            ("walkability tool", "only_walkability_tool", lambda: run_walkability_tool(editor), (PAINT_KNOWN_WARNINGS, paint_known)),
            ("follow",           "only_follow",           lambda: run_follow(editor), (PAINT_KNOWN_WARNINGS, timer_known)),
            ("tint",             "only_tint",             lambda: run_tint(editor), (PAINT_KNOWN_WARNINGS, paint_known)),
            ("wetness",          "only_wetness",          lambda: run_wetness(editor), (PAINT_KNOWN_WARNINGS, paint_known)),
            ("macro",            "only_macro",            lambda: run_macro(editor), (PAINT_KNOWN_WARNINGS, paint_known)),
            # Last: its exit check stops the shared editor.
            ("uv",               "only_uv",               lambda: run_uv(editor), None),
        ]
        groups = [(name, function, log_rule) for name, option, function, log_rule in table
                  if (option in only) or ((not only) and (name != "resample limit"))]

        def run_group(name, function, log_rule):
            editor.window_layout.set(GROUP_WINDOWS.get(name, []))
            if name in ("sculpt", "undo", "edges"):
                settle_viewport_hover(editor, scene)
            log_start = len(pav.read_log())
            function()
            if editor.window_layout.undeclared:
                print(f"NOTE: group {name} shows windows GROUP_WINDOWS does not list: {editor.window_layout.undeclared}", flush=True)
            if name == "edges":
                check_edges_log(log_start)
            if log_rule is not None:
                known, known_name = log_rule
                warnings = [line for line in log_warnings(log_start) if not any(text in line for text in known)]
                besides = f" besides {known_name}" if known_name is not None else ""
                check(f"{name}: the group logs no warning or error{besides}", warnings == [], "; ".join(warnings[:3])[:400])

        verify_jobs.run_groups("terrain", verify_jobs.select_groups(args, groups), run_group, pav.REPO_ROOT)
    except Exception as error:  # noqa: BLE001 - a failed step is a failed check
        check("run completed without an error", False, f"{type(error).__name__}: {error}")
    finally:
        for launched in pav.LAUNCHED:
            launched.stop()
        if args.keep:
            print(f"kept {OUTPUT_DIR}")
        else:
            shutil.rmtree(OUTPUT_DIR, ignore_errors=True)
    failed = [label for label, ok in pav.RESULTS if not ok]
    print(f"\n{len(pav.RESULTS) - len(failed)}/{len(pav.RESULTS)} checks passed, {len(failed)} failed in {time.monotonic() - start:.0f} s")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
