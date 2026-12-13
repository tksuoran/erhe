# erhe_ui

Stability: stable

## Purpose
Font rasterization and text layout utilities. Renders TrueType/OpenType fonts into GPU texture atlases using FreeType for glyph rasterization and HarfBuzz for text shaping. Provides glyph measurement, text printing into vertex buffers, and a bitmap class for CPU-side image manipulation. Used by `erhe::renderer::Text_renderer` for in-viewport text.

## Key Types
- `Font` -- Loads a font file, rasterizes glyphs into a texture atlas, and provides `print()` (writes glyph quads to a uint32 buffer), `measure()` (returns bounding rectangle), and `get_quad_count()`. Configurable hinting, DPI, gamma, bolding, and outline thickness.
- `Bitmap` -- CPU-side pixel buffer with multi-component support (1-4 channels). Provides `put()`, `get()`, `blit()` (with optional max-blend and rotation), `fill()`, `post_process()` (premultiplied alpha), and `as_span()`.
- `Glyph` -- (FreeType only) Represents a single rasterized glyph with its metrics, bitmap layout, and atlas rectangle placement.
- `Rectangle` -- 2D axis-aligned bounding box with min/max corners. Supports hit testing, extend, clip, shrink, and grow operations.
- `Glyph_outline_set` / `Glyph_outline` / `Glyph_curve` -- Plain CPU-side glyph outline data (quadratic bezier curves in em units, per-glyph metrics) produced by `extract_glyph_outlines()`. GPU-free; consumed by `erhe::scene_renderer::Glyph_buffer` for GPU curve-based text rendering (e.g. grid axis labels). Contour conversion adapted from gpu-font-rendering (MIT).

## Public API
- Construct `Font(device, path, size, outline_thickness)`, then call `render()` to rasterize.
- `font.print(buffer, text, position, color, out_bounds)` writes glyph quads.
- `font.measure(text)` returns the bounding `Rectangle`.
- `extract_glyph_outlines(font_path, codepoints)` returns quadratic bezier outlines for the given codepoints in slot order; missing glyphs yield `curve_count == 0` entries. Returns `valid == false` without FreeType.
- `Bitmap` is used internally for glyph atlas composition.

## Dependencies
- erhe::graphics (Device, Texture -- for the font atlas texture)
- erhe::verify (ERHE_VERIFY, ERHE_FATAL)
- FreeType (conditional, `ERHE_FONT_RASTERIZATION_LIBRARY_FREETYPE`)
- HarfBuzz (conditional, `ERHE_TEXT_LAYOUT_LIBRARY_HARFBUZZ`)
- RectangleBinPack (rbp::Rect for atlas packing)
- glm, fmt

## Notes
- Font rendering is optional; if FreeType is not available, font features are disabled.
- The `Glyph` class is only compiled when FreeType is available.
- With an `outline_thickness` (pixels) the atlas rectangle of a glyph is grown
  by its stroke, which is in the second channel. The outline is no part of the
  layout: advances, `measure()` and the bounds of `print()` are those of the
  glyph alone. `print()` writes the outlines of the whole string as black
  quads first and then the fills, whose quads `text.vert` tells by w = 0, so
  no outline covers a neighbour's fill.
- `print()` keeps the fraction of the pen position and rounds each glyph to a
  pixel, so a line is as wide as `measure()` says. A glyph the packer rotated
  has its top at the left edge of its atlas rectangle, so its padding is
  measured from the top. `erhe_renderer_gpu_tests` (`Text_renderer_gpu_test`)
  checks both, with and without an outline.
