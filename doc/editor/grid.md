# Grid

Stability: mostly stable

The editor grid (`src/editor/grid/`) is an infinite reference plane with four
levels of lines and axis coordinate labels, used for display, hover and
snapping. `Grid_tool` owns every grid; `Grid` is an item of its own
(`erhe::Item<Item_base, Item_base, Grid>`), in no scene hierarchy and never
cloned. Its registered properties (plane, frame node, offset, rotation,
Intersect Enable) place it, are edited in the Grid window and last for the
session.

Everything else - visibility, snapping, cell sizes, colors, labels, Behind
Content - is the `Grid_config` of the scene a view shows
(`Scene_settings::grid`, Properties of the scene > Scene Settings > Grid), for
drawing, hover and snapping alike; a grid is drawn when both the scene's grid
and the grid's own `visible` are on.

## Frame

`Grid.plane_type` picks the plane: `XZ`, `XY` and `YZ` are world planes placed
by `Grid.center` and `Grid.rotation`; `Node` follows the world transform of the
node `Grid.frame_node` names (a weak object reference, so the grid never keeps a
node alive). `frame_node` unset is the world frame. The grid takes a transform
observer token (`doc/erhe/scene.md` "Transform observers") on that node when
`frame_node` changes and re-derives `world_from_grid` / `grid_from_world` on
each notification, so nothing is recomputed per frame.

`frame_node` is session state: a grid is in no scene to name a node in, so the value carries no serialize flag and starts
unset in every session. `Grid_tool` subscribes to `App_message_bus::close_scene`
and `items_removed` and clears `frame_node` on the grids naming content that
leaves (doc/editor/coding_rules.md "Scene-hosted references in editor parts"); the
`get_editor_references` MCP query reports each grid's frame node. A grid is in
no scene, so MCP addresses it by its name or item id (`get_item_properties`,
`set_item_property`) and `set_item_property` takes `reference_id` for
`frame_node`.

## Rendering

The grid is one fullscreen composition pass ("Grid", `app_rendering.cpp`)
whose shaders (`res/editor/shaders/grid.vert`, `grid.frag`) read everything
from the camera UBO. `Grid::render()` runs once per rendered view, when the
grid tool records the view's tools in M2, and builds a `Grid_pass_state`
(`scene/viewport_render_state.hpp`: the enable flag and the
`erhe::scene_renderer::Grid_parameters` with the appearance and the view's
`Grid_frame` in `world_from_grid`, `grid_flags`). A viewport records it into
its render state copy of the frame (`Viewport_scene_view::record_grid`), and
the grid pass (`Composition_pass_data::view_grid_use`) takes enable and
parameters from the view's render state when it prepares that view, so every
viewport draws its own grid; the headset, which has no viewport render
state, sets the pass's own fields (`App_rendering::set_grid`). `write_camera_entry()` derives
`grid_from_world` and the precision wrap offset (grid space, snapped to the
level 0 cell) from it. `grid.frag` intersects the view ray with the plane in
wrapped world space and takes line and label coordinates from
`grid_from_world`.

### Line coverage

`grid_line_coverage()` gives the share of a pixel that one level's lines
cover. Lines are centered on the integers of `uv` (in cells) and `w` wide, a
fraction of a cell. Along one axis the length covered by lines up to `x` is,
but for a constant, `A(x) = w n + clamp(x - n, -w / 2, w / 2)` with the
nearest line `n = floor(x + 1/2)`, so the mean over a filter of width `f`
around `x` is `(A(x + f / 2) - A(x - f / 2)) / f`. `f` is 1.4 times the width
of the pixel, which is the length of the screen gradient of that axis of
`uv`; a filter of one pixel shows steps on thin slanted lines. A line thinner
than a pixel fades by its share of the pixel, and cells much smaller than a
pixel give their mean `w`. The two axes combine as
`1 - (1 - c_x) (1 - c_y)`, since crossing lines overlap.

## View frame

`Grid::get_view_frame(camera)` returns the plane one view shows and hovers
(`Grid_frame`: `world_from_grid`, `grid_from_world`, `label_sign`). For a grid
with an XZ, XY or YZ plane seen through an orthographic camera whose right, up
and back vectors each run along a world axis (dot product above `1 - 1e-4`),
the frame is the axis plane facing the camera through the grid origin: grid x
= camera right, grid z = camera down, grid y (normal) = towards the camera.
Top views get XZ, Front and Back XY, Right and Left YZ; the four view
(`four_view.md`) shows a grid in every cell. Every other case - perspective
camera, tilted orthographic camera, `Node` plane - uses the grid's own plane.
The frame is derived from the camera at each use, never cached.

The label shader draws glyph up along grid -z and reads along grid +x, so the
camera-derived axes keep labels upright and unmirrored. `label_sign` (+1 / -1
per labelled grid axis) multiplies the printed value, so labels show world
coordinates when a grid axis runs along a negative world axis.

## Orthographic canvas

An orthographic camera shows a checkerboard canvas behind the scene in place
of the sky: the sky pass (`Sky_composition_pass`, `app_rendering.cpp`) draws
`res/editor/shaders/sky.frag` in every sky mode, and `sky.frag` detects the
orthographic projection from the camera UBO (`world_from_clip` keeps clip w at
1). The pass takes the view's `Grid_parameters` from its render state
(`View_grid_use::parameters`; the grid pass uses `parameters_and_enable`), so
the canvas lies in the view frame's plane with one checker cell per grid cell
(`grid_size[1]`), anchored at the grid origin; the grid's own visibility does
not hide it. Along parallel view rays the shader moves each pixel onto the
plane. A canvas point above world Y = 0 takes the sky color, below it the
ground color; a canvas in a horizontal plane (Top / Bottom) takes the side
the view looks towards (ground from above). The colors and the two checker
intensities are `Sky_config` settings of their own (`ortho_sky_color`,
`ortho_ground_color`, `ortho_checker_intensity_a`, `ortho_checker_intensity_b`),
carried in `Sky_parameters::ortho_sky_color` and `ortho_ground_color`;
perspective views keep the gradient / checker sky. A render without a
viewport render state (the headset, `render_scene_image`) uses the pass's own
default grid parameters: the world XZ plane.

## Hover and snap

`Grid_tool::update_hover(camera, ray)` intersects each grid in its view frame
for the hovering `Scene_view`'s camera. The grid `Hover_entry` carries that
`Grid_frame` (`grid_frame`) next to `grid_weak`; consumers acting on a grid
hover (`Brush_tool`, `Reference_frame`, `Hover_tool`) take the plane, its
normal / tangent / bitangent and `Grid_frame::snap_world_position()` from
the entry, so placement lands on the plane the view shows.

`Grid_frame` also carries the cell size and the snap step of the scene's
`Grid_config`, taken when `Scene_view::update_grid_hover()` made the hover.

`Grid_config::cell_count` bounds the intersection region to that many cells from the
grid origin along each plane axis; 0, the default, leaves it unbounded, so
hover and placement reach the whole plane.

## Depth

The grid pipeline tests depth and never writes it. `Grid_depth_mode` selects
where the grid sits: `depth_tested` (default) at its plane, so content in
front of the plane covers the lines; `behind_content` (`Grid_config::behind_content`,
Behind Content) at far depth, where the
`less_or_equal` test passes only on pixels no content has drawn.

## Future work

- [Screen-space label size in orthographic views](../plans/editor.md)
