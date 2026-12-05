#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace erhe::texgen {

// Value types that can flow between texture graph nodes.
//
// Ported from Material Maker's io_types.mmt (MIT license,
// https://github.com/RodZill4/material-maker).
//
// Every type takes the coordinate "vec2 uv". Links need equal slots;
// conversions exist inside slot 0 only (doc/erhe/texgen.md "Value types").
enum class Value_type : unsigned int {
    grayscale = 0, // GLSL float - Material Maker type name "f", slot 0
    rgb       = 1, // GLSL vec3  - color, slot 0
    rgba      = 2, // GLSL vec4  - color + alpha, slot 0
    sdf2d     = 3, // GLSL float - 2D signed distance, slot 1
    fill      = 4  // GLSL vec4  - Material Maker fill data, slot 5
};

constexpr std::size_t value_type_count = 5;

// Short Material Maker style type key: "f" / "rgb" / "rgba" / "sdf2d" / "fill"
[[nodiscard]] auto value_type_name(Value_type type) -> const char*;

// GLSL type name: "float" / "vec3" / "vec4"
[[nodiscard]] auto glsl_type_name(Value_type type) -> const char*;

// Material Maker's slot_type of the type in io_types.mmt.
[[nodiscard]] auto value_type_slot(Value_type type) -> int;

// True when an output of type `from` may link to an input of type `to`.
[[nodiscard]] auto is_link_compatible(Value_type from, Value_type to) -> bool;

// Returns the GLSL conversion expression template converting a value of type
// `from` to type `to`, with "$(value)" as the placeholder for the source
// expression. Returns nullptr when from == to (no conversion needed).
[[nodiscard]] auto conversion_template(Value_type from, Value_type to) -> const char*;

// Wraps `expression` in the from -> to conversion expression.
// Returns the expression unchanged when from == to.
[[nodiscard]] auto convert(std::string_view expression, Value_type from, Value_type to) -> std::string;

// GLSL function that maps a value of `type` to a displayable vec4, or nullptr
// for slot 0 types (they convert to rgba). From Material Maker's preview shaders.
[[nodiscard]] auto preview_function_glsl(Value_type type) -> const char*;

// `expression` of `type` as the vec4 a sink writes: slot 0 converts to rgba,
// the other types call their preview function.
[[nodiscard]] auto to_preview(std::string_view expression, Value_type type) -> std::string;

} // namespace erhe::texgen
