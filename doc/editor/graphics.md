# graphics/

Stability: stable

## Purpose

Editor-level graphics utilities: icon management, thumbnail generation, and gradient textures.

## Key Types

- **`Icon_set`** -- Manages icon atlases for the editor UI. Loads icon fonts and rasterizes icons at multiple sizes (small, large, hotbar). Provides `draw_icon()` and `add_icons()` for rendering type-specific icons in ImGui. Icons are used throughout the UI for items, tools, and content library entries. The custom icon font `res/fonts/icons.ttf` is built from `res/editor/icons/*.svg` by `scripts/build_icon_font.py`; an icon holds filled outlines only, and `res/editor/icons/outlines/<name>.svg` is the glyph source of an icon whose drawing uses strokes.

- **`Thumbnails`** -- Generates small preview images for materials and brushes. Renders a sphere with each material into a small framebuffer. Updates incrementally (one thumbnail per frame). Used by content library UI and properties panel.

- **`Gradients`** (`gradients.hpp`) -- Gradient texture utilities.

## Public API / Integration Points

- `Icon_set::draw_icon()` -- draw an icon at current ImGui cursor position
- `Icon_set::add_icons()` -- add type-appropriate icons before an ImGui item
- `Thumbnails::update()` -- called once per frame in M2, after the ImGui windows, to render the pending thumbnails into the upload command buffer (`doc/editor/editor.md` "Frame phases and the render thread")

## Dependencies

- erhe::graphics, erhe::imgui
- editor: App_context, Programs, Mesh_memory
