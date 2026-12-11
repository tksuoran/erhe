# create/

Stability: stable

## Purpose

Provides the Create tool and shape generator classes for interactively creating new mesh primitives in the scene.

## Key Types

- **`Create`** -- A `Tool` that shows a panel with buttons for creating new shapes. Each button triggers a shape generator. Manages preview display, normal style, and density settings. Its Nodes section also holds the Terrain button and form (`doc/editor/terrain.md` "Creating a terrain").

- **`Create_shape`** -- Abstract base for interactive shape creation. Subclasses provide ImGui controls for their parameters and generate a `Brush` when invoked.

- **`Create_uv_sphere`** -- UV sphere generator with configurable latitude/longitude subdivision and a UV Scale for texture coordinate 0 (default 1 x 1; 4 x 2 maps a texture as Material Maker's preview sphere does). MCP `create_shape` takes it as `uv_scale` and the geometry graph Sphere node as UV Scale U / V.

- **`Create_cone`** -- Cone generator with configurable base/top radii, height, and subdivision.

- **`Create_capsule`** -- Capsule generator with configurable bottom/top radii (tapered capsules supported), mid-section length, and subdivision.

- **`Create_torus`** -- Torus generator with configurable major/minor radii and subdivision.

- **`Create_box`** -- Box generator with configurable dimensions and subdivision.

- **`Create_preview_settings`** -- Settings for preview rendering (ideal shape vs. subdivided shape; `draw_hidden`, the window's "Preview Hidden Lines" checkbox, draws the parts occluded by scene geometry as dimmed hidden lines, off draws only the unoccluded parts; `self_occluded_lines`, the "Preview Self-occluded Lines" checkbox, draws the parts behind the shape's own silhouette as thin minor lines, off draws only the self-visible parts). `Create_shape::get_line_renderer` draws the visible lines at stencil reference 2 and the self-occluded lines through a second bucket at reference 1 (`Primitive_renderer::set_minor_line_renderer`), so a visible line always wins the pixels it shares with a self-occluded one.

## Public API / Integration Points

- `Create::tool_render()` -- renders shape preview in viewport
- Shape generators produce `Brush` objects that can be placed in the scene

## Dependencies

- erhe::geometry, erhe::primitive
- editor: Tool, App_context, Brush, Scene_root
