#include "erhe_texgen/value_type.hpp"

#include "erhe_verify/verify.hpp"

namespace erhe::texgen {

namespace {

// Indexed by Value_type
constexpr const char* c_value_type_names[value_type_count] = { "f", "rgb", "rgba", "sdf2d", "fill" };
constexpr const char* c_glsl_type_names [value_type_count] = { "float", "vec3", "vec4", "float", "vec4" };
constexpr int         c_value_type_slots[value_type_count] = { 0, 0, 0, 1, 5 };

// From Material Maker's nodes/preview_sdf2d.gdshader; min(256, preview_size) is 256.0.
constexpr const char* c_preview_sdf2d_glsl =
    "vec4 texgen_preview_sdf2d(float d) {\n"
    "    vec3 col = vec3(clamp(6.0 * cos(d * 256.0) - 5.0, 0.0, 1.0));\n"
    "    col *= clamp(1.0 - d * d, 0.0, 1.0);\n"
    "    col *= vec3(1.0, vec2(step(-0.015, d)));\n"
    "    col *= vec3(vec2(step(d, 0.015)), 1.0);\n"
    "    return vec4(col, 1.0);\n"
    "}\n";

// From Material Maker's nodes/preview_fill.gdshader.
constexpr const char* c_preview_fill_glsl =
    "vec4 texgen_preview_fill(vec4 f) {\n"
    "    return vec4(sign(dot(f, vec4(1.0))) * (vec3(0.1) + 0.9 * fract(vec3(3456.765, 6523.12, 2373.987) * f.rgb + 2341.876 * f.aaa)), 1.0);\n"
    "}\n";

// Conversion expression templates inside slot 0, indexed [from][to].
// "$(value)" is the placeholder for the source expression.
// From Material Maker's io_types.mmt (MIT license), except -> f takes red.
constexpr std::size_t slot0_type_count = 3;
constexpr const char* c_conversion_templates[slot0_type_count][slot0_type_count] = {
    // from grayscale ("f")
    {
        nullptr,                        // f    -> f
        "vec3($(value))",               // f    -> rgb
        "vec4(vec3($(value)), 1.0)"     // f    -> rgba
    },
    // from rgb
    {
        "(dot($(value), vec3(1.0))/3.0)",         // rgb  -> f (channel average, Material Maker io_types.mmt)
        nullptr,                          // rgb  -> rgb
        "vec4($(value), 1.0)"             // rgb  -> rgba
    },
    // from rgba
    {
        "(dot(($(value)).rgb, vec3(1.0))/3.0)", // rgba -> f (channel average, Material Maker io_types.mmt)
        "(($(value)).rgb)",                     // rgba -> rgb
        nullptr                                 // rgba -> rgba
    }
};

[[nodiscard]] auto substitute_value(const char* const expression_template, const std::string_view expression) -> std::string
{
    std::string result{expression_template};
    const std::string placeholder{"$(value)"};
    std::size_t search_position = 0;
    while (true) {
        const std::size_t position = result.find(placeholder, search_position);
        if (position == std::string::npos) {
            break;
        }
        result.replace(position, placeholder.length(), expression);
        // Advance past the inserted expression: it may itself contain the
        // literal text "$(value)", which must not be re-matched (that would
        // loop forever).
        search_position = position + expression.length();
    }
    return result;
}

} // anonymous namespace

auto value_type_name(const Value_type type) -> const char*
{
    const std::size_t index = static_cast<std::size_t>(type);
    ERHE_VERIFY(index < value_type_count);
    return c_value_type_names[index];
}

auto glsl_type_name(const Value_type type) -> const char*
{
    const std::size_t index = static_cast<std::size_t>(type);
    ERHE_VERIFY(index < value_type_count);
    return c_glsl_type_names[index];
}

auto value_type_slot(const Value_type type) -> int
{
    const std::size_t index = static_cast<std::size_t>(type);
    ERHE_VERIFY(index < value_type_count);
    return c_value_type_slots[index];
}

auto is_link_compatible(const Value_type from, const Value_type to) -> bool
{
    return value_type_slot(from) == value_type_slot(to);
}

auto conversion_template(const Value_type from, const Value_type to) -> const char*
{
    const std::size_t from_index = static_cast<std::size_t>(from);
    const std::size_t to_index   = static_cast<std::size_t>(to);
    ERHE_VERIFY(from_index < value_type_count);
    ERHE_VERIFY(to_index   < value_type_count);
    if ((from_index >= slot0_type_count) || (to_index >= slot0_type_count)) {
        return nullptr;
    }
    return c_conversion_templates[from_index][to_index];
}

auto convert(const std::string_view expression, const Value_type from, const Value_type to) -> std::string
{
    if (from == to) {
        return std::string{expression};
    }
    const char* const conversion = conversion_template(from, to);
    ERHE_VERIFY(conversion != nullptr);
    return substitute_value(conversion, expression);
}

auto preview_function_glsl(const Value_type type) -> const char*
{
    switch (type) {
        case Value_type::sdf2d: return c_preview_sdf2d_glsl;
        case Value_type::fill:  return c_preview_fill_glsl;
        default:                return nullptr;
    }
}

auto to_preview(const std::string_view expression, const Value_type type) -> std::string
{
    switch (type) {
        case Value_type::sdf2d: return substitute_value("texgen_preview_sdf2d($(value))", expression);
        case Value_type::fill:  return substitute_value("texgen_preview_fill($(value))", expression);
        default:                return convert(expression, type, Value_type::rgba);
    }
}

} // namespace erhe::texgen
