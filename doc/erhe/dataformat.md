# erhe_dataformat

Stability: stable

## Purpose
Graphics-API-agnostic pixel and vertex data format definitions. Provides a comprehensive
`Format` enum covering 8/16/32-bit scalar through vec4 types in various numeric representations
(unorm, snorm, uint, sint, float, sRGB), packed formats, and depth/stencil formats. Also
provides vertex format descriptions for building vertex attribute layouts.

## Key Types
- `Format` -- Enum with ~70 entries covering all common pixel/vertex data formats. The
  10-10-10-2 formats `format_packed1010102_vec4_*` hold red in the low 10 bits (Vulkan
  `A2B10G10R10`, OpenGL `GL_RGB10_A2`, Metal `RGB10A2`); `format_packed1010102_vec4_bgra_unorm`
  holds blue there (Vulkan `A2R10G10B10`, Metal `BGR10A2`, no OpenGL equivalent). New values
  are appended at the end, so stored `Format` values keep their meaning.
- `Format_kind` -- Classifies a format as unsigned_integer, signed_integer, float, or depth_stencil.
- `Vertex_attribute` -- A single vertex attribute: format, usage type, usage index, byte offset.
- `Vertex_attribute_usage` -- Enum: position, tangent, bitangent, normal, color, joint_indices, joint_weights, tex_coord, custom.
- `Vertex_stream` -- A collection of attributes sharing a binding and stride.
- `Vertex_format` -- A collection of vertex streams forming a complete vertex layout.

## Public API
- `get_format_size_bytes(format)` / `get_component_count(format)` -- Query format properties.
- `convert(src, src_format, dst, dst_format, scale)` -- Convert one element between formats. The source is any format with components, at any alignment: integers of 8, 16 and 32 bits, normalized, scaled and sRGB (alpha is linear) formats, 16 and 32 bit floats, the packed 1010102 formats and packed 111110. A component that the source does not have is 0. A float outside a 32 bit integer range becomes its nearest end and NaN 0. Undefined, block-compressed and depth / stencil sources are fatal, and so is a value that an 8 or 16 bit destination cannot hold. Tests: `src/erhe/dataformat/test/test_convert.cpp`.
- `convert_clamped(src, src_format, dst, dst_format)` -- `convert()` for values that come from a file: they are limited to the range of an 8 or 16 bit integer destination, NaN becomes 0.
- `float_to_snorm16()` / `pack_unorm4x8()` / etc. -- Packing/conversion utilities.
- `srgb_to_linear()` / `linear_rgb_to_srgb()` -- Color space conversions.
- `Vertex_format::find_attribute(usage_type, index)` -- Look up an attribute in the format.
- `get_vertex_format_signature(format)` -- Canonical text of a format's memory layout (per stream the stride, per attribute usage, index, format and offset), the `signature` of the `ERHE_gpu_vertex_streams` glTF extension (`doc/erhe/gltf.md` "GPU vertex streams on export"); equal signatures mean byte-identical layouts. Tests: `src/erhe/dataformat/test/test_vertex_format_signature.cpp`.

## Dependencies
- **erhe libraries:** `erhe::log`, `erhe::verify`
- **External:** fmt

## Notes
- This library is purely data-description; it has no GPU dependencies.
- Used by both `erhe::gl` and `erhe::graphics` to bridge format descriptions.
- Custom attribute indices are defined as constants: `custom_attribute_id` (0), `custom_attribute_aniso_control` (1), `custom_attribute_valency_edge_count` (2), `custom_attribute_metallic_roughness` (3), `custom_attribute_wireframe` (4), and the wind vertex stream's `custom_attribute_wind_branch_origin` (5), `custom_attribute_wind_branch_axis` (6) and `custom_attribute_wind_leaf` (7) (`doc/erhe/scene_renderer.md` "Wind vertex stream").
