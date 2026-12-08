#include "texture_graph/material_maker_import.hpp"
#include "texture_graph/material_maker_expression.hpp"
#include "texture_graph/material_maker_import_structure.hpp"
#include "texture_graph/material_maker_type_map.hpp"
#include "texture_graph/embedded_descriptor.hpp"
#include "texture_graph/embedded_group.hpp"
#include "texture_graph/texture_graph_expressions.hpp"
#include "texture_graph/nodes/texture_node_descriptors.hpp"

#include "erhe_graph/node.hpp"
#include "erhe_hash/content_hash.hpp"
#include "erhe_property/expression.hpp"
#include "erhe_sdf/sdf_descriptor.hpp"
#include "erhe_texgen/node_descriptor.hpp"
#include "erhe_texgen/value_type.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <utility>

namespace editor {

using erhe::texgen::Node_descriptor;
using erhe::texgen::Parameter_descriptor;
using erhe::texgen::Parameter_kind;
using erhe::texgen::Value_type;

auto c_str(const Material_maker_left_out_reason reason) -> const char*
{
    switch (reason) {
        case Material_maker_left_out_reason::unported:      return "unported";
        case Material_maker_left_out_reason::generic_arity: return "generic_arity";
        case Material_maker_left_out_reason::three_d:       return "3d";
        case Material_maker_left_out_reason::engine:        return "engine";
        case Material_maker_left_out_reason::website:       return "website";
        case Material_maker_left_out_reason::inline_shader: return "inline_shader";
        case Material_maker_left_out_reason::switch_arity:  return "switch_arity";
        case Material_maker_left_out_reason::profile:       return "profile";
        case Material_maker_left_out_reason::malformed:     return "malformed";
        default:                                            return "?";
    }
}

auto c_str(const Material_maker_link_reason reason) -> const char*
{
    switch (reason) {
        case Material_maker_link_reason::old_output:   return "old_output";
        case Material_maker_link_reason::dangling:     return "dangling";
        case Material_maker_link_reason::incompatible: return "incompatible";
        case Material_maker_link_reason::cycle:        return "cycle";
        case Material_maker_link_reason::duplicate:    return "duplicate";
        case Material_maker_link_reason::malformed:    return "malformed";
        default:                                       return "?";
    }
}

auto Material_maker_import_report::is_complete() const -> bool
{
    const bool dropped_parameter = std::any_of(approximate.begin(), approximate.end(), [](const Material_maker_approximate_node& node) {
        return !node.parameter.empty();
    });
    return left_out.empty() && left_out_links.empty() && !dropped_parameter;
}

auto Material_maker_import_report::to_json() const -> nlohmann::json
{
    nlohmann::json root = nlohmann::json::object();
    root["complete"]          = is_complete();
    root["source_node_count"] = source_node_count;
    root["source_link_count"] = source_link_count;
    root["node_count"]        = node_count;
    root["link_count"]        = link_count;
    root["geometry_node_count"] = geometry_node_count;
    root["geometry_link_count"] = geometry_link_count;
    root["group_count"]         = group_count;
    root["group_asset_count"]   = group_asset_count;
    nlohmann::json left_out_json = nlohmann::json::array();
    for (const Material_maker_left_out_node& node : left_out) {
        left_out_json.push_back({
            {"name", node.name}, {"mm_type", node.mm_type}, {"reason", c_str(node.reason)},
            {"detail", node.detail}, {"lost_inputs", node.lost_inputs}
        });
    }
    root["left_out"] = std::move(left_out_json);
    nlohmann::json approximate_json = nlohmann::json::array();
    for (const Material_maker_approximate_node& node : approximate) {
        nlohmann::json entry = {{"name", node.name}, {"mm_type", node.mm_type}, {"erhe_type", node.erhe_type}, {"parameter", node.parameter}, {"reason", node.reason}};
        if (!node.expression.empty()) {
            entry["expression"] = node.expression;
        }
        approximate_json.push_back(std::move(entry));
    }
    root["approximate"] = std::move(approximate_json);
    nlohmann::json links_json = nlohmann::json::array();
    for (const Material_maker_left_out_link& link : left_out_links) {
        links_json.push_back({
            {"from", link.from}, {"from_port", link.from_port}, {"to", link.to}, {"to_port", link.to_port},
            {"reason", c_str(link.reason)}, {"detail", link.detail}
        });
    }
    root["left_out_links"] = std::move(links_json);
    nlohmann::json notes_json = nlohmann::json::array();
    for (const Material_maker_note& note : notes) {
        notes_json.push_back({{"node", note.node}, {"text", note.text}});
    }
    root["notes"] = std::move(notes_json);
    return root;
}

namespace {

// Deeper JSON is refused before anything copies it: the importer and nlohmann copy and dump values recursively.
constexpr std::size_t c_max_json_depth = 256;

// Texture_buffer_node target sizes; Material Maker's buffer holds an exponent.
constexpr int c_buffer_min_size = 128;
constexpr int c_buffer_max_size = 2048;

// Texture group target maps take size exponents 7 - 11 (apply_texture_group_target_map()).
constexpr int c_group_min_size_exponent = 7;
constexpr int c_group_max_size_exponent = 11;

// Texture_material_output_node sizes.
constexpr int c_material_min_size = 256;
constexpr int c_material_max_size = 2048;

// Texture_material_output_node pins: each channel's primary pin first (texture_material_output_node.cpp).
constexpr Value_type c_material_output_pins[] = {
    Value_type::rgba,      Value_type::rgb,  // albedo
    Value_type::grayscale, Value_type::rgba, // metallic
    Value_type::grayscale, Value_type::rgba, // roughness
    Value_type::rgb,       Value_type::rgba, // normal
    Value_type::grayscale, Value_type::rgba, // occlusion
    Value_type::rgb,       Value_type::rgba  // emissive
};

// material.mmg inputs by port, onto the material_output pin of the same type (-1: no erhe channel).
class Material_input
{
public:
    const char* name;
    int         slot;
};
constexpr Material_input c_material_inputs[] = {
    {"albedo",    1},
    {"metallic",  2},
    {"roughness", 4},
    {"emission", 10},
    {"normal",    6},
    {"ao",        8},
    {"depth",    -1},
    {"opacity",  -1},
    {"sss",      -1}
};

// material.mmg factors the material_output node has no counterpart for, with Material Maker's defaults (depth and sss have no channel).
class Material_factor
{
public:
    const char* name;
    double      default_value;
};
constexpr Material_factor c_material_factors[] = {
    {"metallic",        1.0},
    {"roughness",       1.0},
    {"emission_energy", 1.0},
    {"normal",          1.0},
    {"ao",              1.0}
};

constexpr const char* c_silently_dropped_types[] = { "comment", "comment_line", "debug", "export", "autoexport", "remote" };
constexpr const char* c_engine_types[] = {
    "material_export", "image", "text", "meshmap", "sdf", "webcam"
};
constexpr const char* c_three_d_types[] = { "raymarching_preview", "variations_sdf3dc", "variations_tex3d", "material_raymarching" };

// The 2D profiles a revolution or extrusion takes (D18): the texture node, its erhe::sdf copy and the .mmg defaults.
class Profile_type
{
public:
    const char*                                  mm_type;
    const char*                                  erhe_type;
    std::span<const Material_maker_added_value>  defaults;
};
constexpr Material_maker_added_value c_sdcircle_defaults[] = { {.parameter = "cx", .value = 0.0}, {.parameter = "cy", .value = 0.0}, {.parameter = "r", .value = 0.5} };
constexpr Material_maker_added_value c_sdbox_defaults[]    = { {.parameter = "cx", .value = 0.0}, {.parameter = "cy", .value = 0.0}, {.parameter = "h", .value = 1.0}, {.parameter = "w", .value = 0.5} };
constexpr Material_maker_added_value c_sdngon_defaults[]   = { {.parameter = "cx", .value = 0.0}, {.parameter = "cy", .value = 0.0}, {.parameter = "n", .value = 3.0}, {.parameter = "r", .value = 0.5}, {.parameter = "rot", .value = 0.0} };
constexpr Profile_type c_profile_types[] = {
    {.mm_type = "sdcircle", .erhe_type = "sdf2d_circle", .defaults = c_sdcircle_defaults},
    {.mm_type = "sdbox",    .erhe_type = "sdf2d_box",    .defaults = c_sdbox_defaults},
    {.mm_type = "sdngon",   .erhe_type = "sdf2d_ngon",   .defaults = c_sdngon_defaults}
};

[[nodiscard]] auto find_profile_type(const std::string& mm_type) -> const Profile_type*
{
    for (const Profile_type& profile : c_profile_types) {
        if (mm_type == profile.mm_type) {
            return &profile;
        }
    }
    return nullptr;
}

// Generic ports of a geometry node of the .ptex (sdf3d_color_v) are bounded as the file is.
constexpr int c_max_generic_size = 64;

// sdf_render's color index table (doc/plans/material_maker_import.md R9).
constexpr std::size_t c_color_index_count = 8;

// An inline shader_model pin type the texture graph has no form for (D19).
[[nodiscard]] auto has_3d_pin(const nlohmann::json& shader_model) -> bool
{
    if (!shader_model.is_object()) {
        return false;
    }
    for (const char* key : {"inputs", "outputs"}) {
        const nlohmann::json::const_iterator pins = shader_model.find(key);
        if ((pins == shader_model.end()) || !pins->is_array()) {
            continue;
        }
        for (const nlohmann::json& pin : *pins) {
            const std::string type = material_maker_string(pin, "type", "");
            if (type.starts_with("sdf3d") || type.starts_with("tex3d")) {
                return true;
            }
        }
    }
    return false;
}

// erhe::sdf's int seed from Material Maker's seed (a fraction, or a position hash): the hash differs anyway (D17).
[[nodiscard]] auto geometry_seed(const nlohmann::json& node) -> int
{
    const double seed = std::abs(material_maker_own_seed(node));
    if (!std::isfinite(seed)) {
        return 0;
    }
    const double clamped  = std::min(seed, 1.0e15);
    const double whole    = std::floor(clamped);
    const double fraction = clamped - whole;
    return (static_cast<int>(std::fmod(whole, 65536.0)) ^ static_cast<int>(fraction * 65536.0)) & 0xffff;
}

template <std::size_t N>
[[nodiscard]] auto is_one_of(const std::string& value, const char* const (&list)[N]) -> bool
{
    return std::find_if(std::begin(list), std::end(list), [&value](const char* entry) { return value == entry; }) != std::end(list);
}

[[nodiscard]] auto is_slot0(const Value_type type) -> bool
{
    return erhe::texgen::value_type_slot(type) == erhe::texgen::value_type_slot(Value_type::grayscale);
}

[[nodiscard]] auto value_type_from_name(const std::string& name) -> std::optional<Value_type>
{
    for (unsigned int i = 0; i < erhe::texgen::value_type_count; ++i) {
        const Value_type type = static_cast<Value_type>(i);
        if (name == erhe::texgen::value_type_name(type)) {
            return type;
        }
    }
    return std::nullopt;
}

// A finite value Material Maker writes as a number; a bool counts as 0 or 1.
[[nodiscard]] auto as_number(const nlohmann::json& value) -> std::optional<double>
{
    if (value.is_number()) {
        const double number = value.get<double>();
        return std::isfinite(number) ? std::optional<double>{number} : std::nullopt;
    }
    if (value.is_boolean()) {
        return value.get<bool>() ? 1.0 : 0.0;
    }
    if (value.is_string()) {
        // A float parameter may hold a plain number as text.
        const std::string& text = value.get_ref<const std::string&>();
        // Floating point std::from_chars is missing from the Android NDK libc++; std::string is null-terminated.
        const char* begin  = text.c_str();
        char*       end    = nullptr;
        const double parsed = std::strtod(begin, &end);
        if (!text.empty() && (std::isspace(static_cast<unsigned char>(text.front())) == 0) && (end == (begin + text.size())) && std::isfinite(parsed)) {
            return parsed;
        }
    }
    return std::nullopt;
}

[[nodiscard]] auto format_value(const nlohmann::json& value) -> std::string
{
    return truncate_material_maker_text(value.dump(), 60);
}

[[nodiscard]] auto finite_number_or(const nlohmann::json& value, const double fallback) -> double
{
    if (!value.is_number()) {
        return fallback;
    }
    const double number = value.get<double>();
    return std::isfinite(number) ? number : fallback;
}

// A double cast to int after clamping into [low, high]; the cast of a value outside int's range is undefined.
[[nodiscard]] auto clamped_int(const double value, const int low, const int high) -> int
{
    return static_cast<int>(std::clamp(value, static_cast<double>(low), static_cast<double>(high)));
}

// --- Parameter conversion (D3: by the erhe parameter's kind, as mmg_convert.py convert_value()) ---

class Note_sink
{
public:
    Material_maker_import_report& report;
    const std::string&            node;
    std::string                   mm_type  {};
    std::string                   erhe_type{};

    void add(std::string&& text) const
    {
        report.notes.push_back(Material_maker_note{.node = node, .text = std::move(text)});
    }

    // A parameter value that is not imported: the node keeps erhe's value, so the import is not complete (D7).
    void drop(const std::string& parameter, std::string&& reason) const
    {
        report.approximate.push_back(Material_maker_approximate_node{
            .name = node, .mm_type = mm_type, .erhe_type = erhe_type, .reason = std::move(reason), .parameter = parameter, .expression = {}
        });
    }

    // A formula the import does not translate (G9): listed by node and parameter with its text.
    void drop_expression(const std::string& parameter, const std::string& text, const std::string& reason) const
    {
        report.approximate.push_back(Material_maker_approximate_node{
            .name       = node,
            .mm_type    = mm_type,
            .erhe_type  = erhe_type,
            .reason     = fmt::format("expression {} of parameter '{}' is not imported: {}; erhe's default is kept", truncate_material_maker_text(nlohmann::json(text).dump(), 60), parameter, reason),
            .parameter  = parameter,
            .expression = text
        });
    }
};

[[nodiscard]] auto color_json(const nlohmann::json& value) -> std::optional<nlohmann::json>
{
    if (value.is_object()) {
        return nlohmann::json::array({
            material_maker_number(value, "r", 0.0), material_maker_number(value, "g", 0.0), material_maker_number(value, "b", 0.0), material_maker_number(value, "a", 1.0)
        });
    }
    if (value.is_array() && (value.size() == 4) && std::all_of(value.begin(), value.end(), [](const nlohmann::json& c) { return c.is_number(); })) {
        return value;
    }
    return std::nullopt;
}

[[nodiscard]] auto points_json(const nlohmann::json& value) -> nlohmann::json
{
    nlohmann::json points = nlohmann::json::array();
    const nlohmann::json source = (value.is_object() && value.contains("points") && value["points"].is_array()) ? value["points"] : nlohmann::json::array();
    for (const nlohmann::json& point : source) {
        points.push_back({{"x", material_maker_number(point, "x", 0.0)}, {"y", material_maker_number(point, "y", 0.0)}});
    }
    return points;
}

// The value in the JSON form of Texture_descriptor_node::write_parameters(), or nullopt with a note.
[[nodiscard]] auto convert_descriptor_value(
    const Parameter_descriptor& parameter,
    const nlohmann::json&       value,
    const std::string&          mm_key,
    const Note_sink&            notes
) -> std::optional<nlohmann::json>
{
    const auto refuse = [&](const char* expected) -> std::optional<nlohmann::json> {
        notes.drop(mm_key, fmt::format("parameter '{}' value {} is not {}; erhe's default is kept", mm_key, format_value(value), expected));
        return std::nullopt;
    };
    switch (parameter.kind) {
        case Parameter_kind::float_parameter: {
            const std::optional<double> number = as_number(value);
            if (!number.has_value()) {
                if (value.is_string()) {
                    notes.drop_expression(mm_key, value.get<std::string>(), "a group configuration or linked value takes no expression");
                    return std::nullopt;
                }
                return refuse("a finite number");
            }
            const double v = number.value();
            if (std::abs(v) > static_cast<double>(std::numeric_limits<float>::max())) {
                return refuse("a number within float range");
            }
            // Material Maker's min / max are a slider range; erhe's texture graph enforces none either, so the value is kept.
            return nlohmann::json(static_cast<float>(v));
        }
        case Parameter_kind::color_parameter: {
            std::optional<nlohmann::json> color = color_json(value);
            if (!color.has_value()) {
                return refuse("a color");
            }
            return color;
        }
        case Parameter_kind::enum_parameter: {
            const std::optional<double> number = as_number(value);
            if (!number.has_value() || (std::floor(number.value()) != number.value())) {
                return refuse("an enum index");
            }
            const double index = number.value();
            if ((index < 0.0) || (index >= static_cast<double>(parameter.enum_values.size()))) {
                notes.drop(mm_key, fmt::format("parameter '{}' enum index {} is not among erhe's {} values; erhe's default is kept", mm_key, index, parameter.enum_values.size()));
                return std::nullopt;
            }
            return nlohmann::json(static_cast<int>(index));
        }
        case Parameter_kind::bool_parameter: {
            if (value.is_boolean()) {
                return value;
            }
            if (value.is_number()) {
                return nlohmann::json(value.get<double>() != 0.0);
            }
            return refuse("a bool");
        }
        case Parameter_kind::size_parameter: {
            const std::optional<double> number = as_number(value);
            if (!number.has_value()) {
                return refuse("a size exponent");
            }
            // Kept outside the widget's exponent range, as for floats.
            return nlohmann::json(clamped_int(number.value(), -1000, 1000));
        }
        case Parameter_kind::gradient_parameter: {
            if (!value.is_object()) {
                return refuse("a gradient");
            }
            nlohmann::json stops = nlohmann::json::array();
            if (value.contains("points") && value["points"].is_array()) {
                for (const nlohmann::json& point : value["points"]) {
                    stops.push_back({
                        {"pos",   material_maker_number(point, "pos", 0.0)},
                        {"color", {material_maker_number(point, "r", 0.0), material_maker_number(point, "g", 0.0), material_maker_number(point, "b", 0.0), material_maker_number(point, "a", 1.0)}}
                    });
                }
            }
            const int interpolation = clamped_int(material_maker_number(value, "interpolation", 1.0), 0, 3);
            return nlohmann::json{{"interpolation", interpolation}, {"stops", stops}};
        }
        case Parameter_kind::curve_parameter: {
            if (!value.is_object()) {
                return refuse("a curve");
            }
            nlohmann::json curve = nlohmann::json::array();
            if (value.contains("points") && value["points"].is_array()) {
                for (const nlohmann::json& point : value["points"]) {
                    curve.push_back({
                        {"x", material_maker_number(point, "x", 0.0)}, {"y", material_maker_number(point, "y", 0.0)},
                        {"l", material_maker_number(point, "ls", 0.0)}, {"r", material_maker_number(point, "rs", 0.0)}
                    });
                }
            }
            return curve;
        }
        case Parameter_kind::polygon_parameter: {
            if (!value.is_object()) {
                return refuse("a polygon");
            }
            return points_json(value);
        }
        case Parameter_kind::splines_parameter: {
            if (!value.is_object()) {
                return refuse("splines");
            }
            // types/splines.gd deserialize(): 16 floats per bezier; a trailing partial bezier is dropped.
            std::vector<double> values;
            if (value.contains("values") && value["values"].is_array()) {
                for (const nlohmann::json& v : value["values"]) {
                    values.push_back(finite_number_or(v, 0.0));
                }
            }
            const std::size_t count = 16 * (values.size() / 16);
            nlohmann::json points = nlohmann::json::array();
            for (std::size_t i = 0; i < count; i += 4) {
                points.push_back({{"x", values[i]}, {"y", values[i + 1]}, {"width", values[i + 2]}, {"offset", values[i + 3]}});
            }
            return points;
        }
        case Parameter_kind::lattice_parameter: {
            if (!value.is_object()) {
                return refuse("a lattice");
            }
            const nlohmann::json size = value.value("size", nlohmann::json::object());
            return nlohmann::json{
                {"size",   {clamped_int(material_maker_number(size, "x", 1.0), -1000000, 1000000), clamped_int(material_maker_number(size, "y", 1.0), -1000000, 1000000)}},
                {"points", points_json(value)}
            };
        }
        default: {
            return refuse("of a kind the importer knows");
        }
    }
}

// --- Parameter formulas (doc/plans/material_maker_import_groups.md G9) ---

// A value Material Maker does not read as a number: a formula (gen_shader.gd process_parameters()).
[[nodiscard]] auto is_formula(const nlohmann::json& value) -> bool
{
    return value.is_string() && !as_number(value).has_value();
}

// The variables the composer gives a GLSL text (gen_shader.gd get_common_replace_variables()).
[[nodiscard]] auto is_composer_variable(const std::string& name) -> bool
{
    return
        (name == "uv") || (name == "time") || (name == "seed") || (name == "name") || (name == "node_id") ||
        (name == "?1") || (name == "?2") || (name == "?3") || (name == "?4");
}

// A formula that varies per pixel or per frame stays GLSL.
[[nodiscard]] auto reads_uv_or_time(const std::string& text) -> bool
{
    const std::vector<Material_maker_variable_use> uses = material_maker_variables(text);
    return std::any_of(uses.begin(), uses.end(), [](const Material_maker_variable_use& use) { return (use.name == "uv") || (use.name == "time"); });
}

// A shader_model text: a string, or an array of lines.
[[nodiscard]] auto model_text(const nlohmann::json& value, std::string& out_text) -> bool
{
    out_text.clear();
    if (value.is_string()) {
        out_text = value.get<std::string>();
        return true;
    }
    if (value.is_null()) {
        return true;
    }
    if (!value.is_array()) {
        return false;
    }
    for (std::size_t i = 0; i < value.size(); ++i) {
        if (!value[i].is_string()) {
            return false;
        }
        if (i > 0) {
            out_text.push_back('\n');
        }
        out_text += value[i].get<std::string>();
    }
    return true;
}

// The position of a float parameter among the float parameters of a model: gen_shader.gd adds 17 to rnd_offset per one.
[[nodiscard]] auto float_parameter_index(const nlohmann::json& parameters, const std::string& name) -> std::optional<std::size_t>
{
    std::size_t index = 0;
    for (const nlohmann::json& parameter : parameters) {
        if (material_maker_string(parameter, "type", "") != "float") {
            continue;
        }
        if (material_maker_string(parameter, "name", "") == name) {
            return index;
        }
        ++index;
    }
    return std::nullopt;
}

[[nodiscard]] auto float_parameter_index(const Node_descriptor& descriptor, const std::string& name) -> std::optional<std::size_t>
{
    std::size_t index = 0;
    for (const Parameter_descriptor& parameter : descriptor.parameters) {
        if (parameter.kind != Parameter_kind::float_parameter) {
            continue;
        }
        if (parameter.name == name) {
            return index;
        }
        ++index;
    }
    return std::nullopt;
}

// --- erhe node types ---

// How a group's exposed parameter takes a Material Maker value.
enum class Group_parameter_form : unsigned int
{
    configuration, // an index
    target_size,   // a size exponent, written as pixels (map pow2)
    stated_bool,
    stated_float,
    stated_size,
    descriptor,    // the first plain target's descriptor parameter
    as_is          // a number or bool written as it is
};

class Group_parameter_record
{
public:
    std::string                 name;
    Group_parameter_form        form               {Group_parameter_form::as_is};
    const Parameter_descriptor* parameter          {nullptr};
    std::size_t                 configuration_count{0};
};

// The pins and parameters of an erhe node type: a descriptor or a library group.
class Erhe_type
{
public:
    std::string                         name;
    const Node_descriptor*              descriptor{nullptr};
    std::vector<Value_type>             inputs{};
    std::vector<Value_type>             outputs{};
    std::vector<Group_parameter_record> group_parameters{};

    [[nodiscard]] auto find_descriptor_parameter(const std::string& parameter_name) const -> const Parameter_descriptor*
    {
        if (descriptor == nullptr) {
            return nullptr;
        }
        for (const Parameter_descriptor& parameter : descriptor->parameters) {
            if (parameter.name == parameter_name) {
                return &parameter;
            }
        }
        return nullptr;
    }

    [[nodiscard]] auto find_group_parameter(const std::string& parameter_name) const -> const Group_parameter_record*
    {
        for (const Group_parameter_record& record : group_parameters) {
            if (record.name == parameter_name) {
                return &record;
            }
        }
        return nullptr;
    }
};

[[nodiscard]] auto descriptor_type(const Node_descriptor& descriptor) -> Erhe_type
{
    Erhe_type type{.name = descriptor.name, .descriptor = &descriptor};
    for (const erhe::texgen::Input_descriptor& input : descriptor.inputs) {
        type.inputs.push_back(input.type);
    }
    for (const erhe::texgen::Output_descriptor& output : descriptor.outputs) {
        type.outputs.push_back(output.type);
    }
    return type;
}

// The interface and exposed parameters of a library group asset, as Texture_group_node::prepare_asset() reads them.
[[nodiscard]] auto group_type(const std::string& name, const nlohmann::json& asset, std::string& out_error) -> std::optional<Erhe_type>
{
    if (!asset.is_object() || !asset.contains("nodes") || !asset["nodes"].is_array()) {
        out_error = "the library asset has no nodes";
        return std::nullopt;
    }
    const nlohmann::json& nodes = asset["nodes"];
    class Interface_entry
    {
    public:
        int        order;
        Value_type type;
    };
    std::vector<Interface_entry> inputs;
    std::vector<Interface_entry> outputs;
    for (const nlohmann::json& node : nodes) {
        const std::string node_type = material_maker_string(node, "type", "");
        if ((node_type != "group_input") && (node_type != "group_output")) {
            continue;
        }
        const nlohmann::json parameters = node.value("parameters", nlohmann::json::object());
        const std::optional<Value_type> value_type = value_type_from_name(material_maker_string(parameters, "type", "rgba"));
        if (!value_type.has_value()) {
            out_error = "the library asset has an interface node of an unknown type";
            return std::nullopt;
        }
        const int order = clamped_int(material_maker_number(parameters, "order", 0.0), -1000000, 1000000);
        ((node_type == "group_input") ? inputs : outputs).push_back(Interface_entry{.order = order, .type = value_type.value()});
    }
    const auto by_order = [](const Interface_entry& lhs, const Interface_entry& rhs) { return lhs.order < rhs.order; };
    std::stable_sort(inputs.begin(),  inputs.end(),  by_order);
    std::stable_sort(outputs.begin(), outputs.end(), by_order);

    Erhe_type type{.name = name};
    for (const Interface_entry& entry : inputs) {
        type.inputs.push_back(entry.type);
    }
    for (const Interface_entry& entry : outputs) {
        type.outputs.push_back(entry.type);
    }
    const nlohmann::json parameters = asset.value("parameters", nlohmann::json::array());
    if (!parameters.is_array()) {
        return type;
    }
    for (const nlohmann::json& parameter : parameters) {
        if (!parameter.is_object() || !parameter.contains("name") || !parameter["name"].is_string()) {
            continue;
        }
        Group_parameter_record record{.name = parameter["name"].get<std::string>()};
        if (parameter.contains("configurations") && parameter["configurations"].is_array()) {
            record.form                = Group_parameter_form::configuration;
            record.configuration_count = parameter["configurations"].size();
        } else if (parameter.contains("kind") && parameter["kind"].is_string()) {
            const std::string kind = parameter["kind"].get<std::string>();
            record.form = (kind == "bool") ? Group_parameter_form::stated_bool : (kind == "size") ? Group_parameter_form::stated_size : Group_parameter_form::stated_float;
        } else if (parameter.contains("targets") && parameter["targets"].is_array()) {
            for (const nlohmann::json& target : parameter["targets"]) {
                if (!target.is_object() || target.contains("map")) {
                    continue;
                }
                const int index = clamped_int(material_maker_number(target, "node", -1.0), -1, 1000000000);
                if ((index < 0) || (static_cast<std::size_t>(index) >= nodes.size()) || !nodes[index].is_object()) {
                    break;
                }
                const std::string target_type      = material_maker_string(nodes[index], "type", "");
                const std::string target_parameter = material_maker_string(target, "parameter", "");
                if (((target_type == "buffer") || (target_type == "iterate_end")) && (target_parameter == "size")) {
                    record.form = Group_parameter_form::target_size;
                } else if (const Node_descriptor* descriptor = get_texture_node_descriptor(target_type); descriptor != nullptr) {
                    for (const Parameter_descriptor& candidate : descriptor->parameters) {
                        if (candidate.name == target_parameter) {
                            record.form      = Group_parameter_form::descriptor;
                            record.parameter = &candidate;
                        }
                    }
                }
                break;
            }
        }
        type.group_parameters.push_back(std::move(record));
    }
    return type;
}

[[nodiscard]] auto convert_group_value(
    const Group_parameter_record& record,
    const nlohmann::json&         value,
    const std::string&            mm_key,
    const Note_sink&              notes
) -> std::optional<nlohmann::json>
{
    const std::optional<double> number = as_number(value);
    switch (record.form) {
        case Group_parameter_form::descriptor: {
            return convert_descriptor_value(*record.parameter, value, mm_key, notes);
        }
        case Group_parameter_form::configuration: {
            if (!number.has_value() || (number.value() < 0.0) || (number.value() >= static_cast<double>(record.configuration_count)) || (std::floor(number.value()) != number.value())) {
                notes.drop(mm_key, fmt::format("parameter '{}' value {} is not one of the group's {} configurations; erhe's default is kept", mm_key, format_value(value), record.configuration_count));
                return std::nullopt;
            }
            return nlohmann::json(static_cast<int>(number.value()));
        }
        case Group_parameter_form::target_size: {
            if (!number.has_value()) {
                break;
            }
            const int exponent = clamped_int(number.value(), -1000, 1000);
            const int clamped  = std::clamp(exponent, c_group_min_size_exponent, c_group_max_size_exponent);
            if (clamped != exponent) {
                notes.add(fmt::format("parameter '{}' size exponent {} clamped to {} (target sizes 2^{} - 2^{})", mm_key, exponent, clamped, c_group_min_size_exponent, c_group_max_size_exponent));
            }
            return nlohmann::json(1 << clamped);
        }
        case Group_parameter_form::stated_bool: {
            if (!number.has_value()) {
                break;
            }
            return nlohmann::json(number.value() != 0.0);
        }
        case Group_parameter_form::stated_size: {
            if (!number.has_value()) {
                break;
            }
            return nlohmann::json(clamped_int(number.value(), -1000, 1000));
        }
        case Group_parameter_form::stated_float:
        case Group_parameter_form::as_is:
        default: {
            if (value.is_boolean()) {
                return value;
            }
            if (!number.has_value()) {
                break;
            }
            return nlohmann::json(number.value());
        }
    }
    notes.drop(mm_key, fmt::format("parameter '{}' value {} does not fit the group parameter; erhe's default is kept", mm_key, format_value(value)));
    return std::nullopt;
}

// --- The import ---

enum class Mipmap_default : unsigned int
{
    off,
    on
};

enum class Mm_node_kind : unsigned int
{
    dropped,  // left out without a note (D4)
    left_out, // in the report (D7)
    typed,    // a descriptor or library group, possibly through a type map row
    material,
    buffer,
    reroute,
    switch_node, // one erhe switch per output
    iterate,     // an iterate_begin / iterate_end zone
    geometry,    // a 3D SDF node of the geometry graph (D17)
    profile      // a 2D profile that feeds only revolutions and extrusions: in the geometry graph only (D18)
};

// Where a Material Maker port lands.
enum class Port_status : unsigned int
{
    ok,
    old_output,   // a listed-output row lacks this old output
    out_of_range, // the node has no such port
    no_channel,   // a material input erhe's material_output has no pin for
    unlinked,     // a bypassed reroute with nothing linked into it
    left_out,     // a bypassed reroute fed by a left-out node
    no_switch,    // a switch output erhe's switch cannot carry (fill, sdf2d)
    geometry      // an output of a node of the geometry graph
};

class Port_end
{
public:
    Port_status status{Port_status::out_of_range};
    std::size_t node  {0};
    std::size_t slot  {0};
    std::size_t left_out_index{0}; // Port_status::left_out
};

class Inserted_port
{
public:
    int         from{0};
    std::size_t node{0};
    std::size_t slot{0};
};

class Mm_node
{
public:
    std::string                    name;
    std::string                    mm_type;
    const nlohmann::json*          json          {nullptr};
    Mm_node_kind                   kind          {Mm_node_kind::dropped};
    std::size_t                    erhe_index    {0};
    std::size_t                    left_out_index{0};
    const Material_maker_type_row* row           {nullptr};
    std::vector<Inserted_port>     inserted;
    bool                           material_unlit{false};
    bool                           bypassed      {false}; // a reroute replaced by direct links
    int                            switch_outputs{0};
    int                            switch_choices{0};
    std::vector<std::optional<std::size_t>> switch_nodes; // the erhe switch of each output; nullopt: left out
    std::size_t                    iterate_begin {0};     // erhe_index is the zone's iterate_end
    int                            geometry_ports{1};     // sdf3d_color_v: one sdf3d_color per generic port
    std::vector<std::size_t>       geometry_nodes;        // Geo_node indices; raymarching: its sdf_function_output
    bool                           sdf_render    {false}; // raymarching: sdf_render here, sdf_function_output there
};

class Geo_node
{
public:
    std::string    type;
    nlohmann::json parameters = nlohmann::json::object();
    double         x{0.0};
    double         y{0.0};
    std::size_t    function_inputs{0}; // the function pins come first (Sdf_function_node)
};

// A geometry node's map from Material Maker: a type map row, or a profile type.
class Geometry_map
{
public:
    std::string_view                                 erhe_type;
    std::span<const Material_maker_parameter_rename> renames {};
    std::span<const Material_maker_added_value>      added   {};
    std::span<const Material_maker_added_value>      defaults{};
};

class Out_node
{
public:
    std::string             type;
    nlohmann::json          parameters = nlohmann::json::object();
    double                  x{0.0};
    double                  y{0.0};
    std::vector<Value_type> inputs{};
    std::vector<Value_type> outputs{};
};

class Pending_link
{
public:
    std::size_t source_node{0};
    std::size_t source_slot{0};
    std::size_t sink_node  {0};
    std::size_t sink_slot  {0};
    std::size_t connection {std::numeric_limits<std::size_t>::max()}; // max: an inserted node's own link
    std::size_t owner      {0};                                       // the Mm_node an inserted node's own link belongs to
};

// Where a chain of reroutes reads from: the first producer upstream that is not a reroute.
enum class Chain_end : unsigned int
{
    node,     // node, port
    unlinked, // a reroute with nothing linked into it, or linked from a missing node
    cycle     // the chain runs in a cycle of reroutes
};

class Reroute_chain
{
public:
    Chain_end   end         {Chain_end::unlinked};
    std::size_t node        {0};
    int         port        {0};
    bool        nonzero_port{false}; // a reroute on the way reads from another reroute's output other than 0
};

// An embedded group asset the import made of a kept inline graph (G1, G2).
class Import_group
{
public:
    std::string                                              name;
    nlohmann::json                                           asset;
    Erhe_type                                                type;
    std::vector<std::shared_ptr<const Parameter_descriptor>> widgets; // the parameters type.group_parameters point to
};

// What the root import and the conversions of its kept inline graphs share.
class Import_shared
{
public:
    Material_maker_import_report                 report;
    Embedded_descriptor_table                    descriptors; // the root's; group assets use them (E1)
    std::vector<Import_group>                    groups;      // in the order made, each asset once; write_graph() writes the used ones
    std::map<std::string, std::size_t>           group_index;
    std::map<const nlohmann::json*, std::string> kept_groups; // inline graph -> its group type
    std::vector<Material_maker_inline_graph>     graphs;      // the survey; kept graphs convert from these
    std::map<const nlohmann::json*, std::size_t> graph_index; // inline graph -> its survey entry
    std::map<std::string, std::size_t>           library_depths; // library group -> the nesting it adds at load
};

enum class Target_node : unsigned int
{
    buffer,
    zone // an iteration zone's iterate_end
};

// How a route converts a value: as the erhe parameter takes it, or as a buffer's or zone's target option.
enum class Route_form : unsigned int
{
    parameter,
    target_size,   // a size exponent written as pixels (map pow2)
    target_format, // f32: a bool written as float32 / float16 (map f32_format)
    target_filter, // a bool written as linear / nearest; no group map
    target_bool,
    target_int
};

// Where a Material Maker parameter of a node of a kept graph lands: one erhe parameter.
class Parameter_route
{
public:
    std::size_t                           out_node{0};
    std::string                           erhe_key;
    std::string                           mm_key;
    const Material_maker_type_row*        row{nullptr};
    std::optional<Parameter_descriptor>   descriptor_parameter{};
    std::optional<Group_parameter_record> group_parameter{};
    bool                                  plain{true}; // no value map of the type map row: a group parameter writes its value as it is
    Route_form                            form {Route_form::parameter};

    // The group target map that writes a linked value to it; nullptr: no map takes it.
    [[nodiscard]] auto target_map() const -> const char*
    {
        switch (form) {
            case Route_form::parameter:     return plain ? "" : nullptr;
            case Route_form::target_size:   return "pow2";
            case Route_form::target_format: return "f32_format";
            case Route_form::target_bool:
            case Route_form::target_int:    return "";
            default:                        return nullptr;
        }
    }

    [[nodiscard]] auto takes_float() const -> bool
    {
        if (!plain || (form != Route_form::parameter)) {
            return false;
        }
        if (descriptor_parameter.has_value()) {
            return descriptor_parameter->kind == Parameter_kind::float_parameter;
        }
        if (group_parameter.has_value()) {
            const Group_parameter_form form = group_parameter->form;
            return
                (form == Group_parameter_form::stated_float) || (form == Group_parameter_form::as_is) ||
                ((form == Group_parameter_form::descriptor) && (group_parameter->parameter->kind == Parameter_kind::float_parameter));
        }
        return false;
    }
};

// A named_parameter widget of the remote of the kept graph being converted.
class Named_widget
{
public:
    std::string    name;
    nlohmann::json default_value;
};

class Group_target
{
public:
    std::size_t node{0};
    std::string parameter;
};

enum class Formula_name_kind : unsigned int
{
    value,           // a number of an enclosing graph
    group_parameter, // a named parameter of the kept graph being converted
    unresolved
};

class Formula_name
{
public:
    Formula_name_kind kind{Formula_name_kind::unresolved};
    double            value{0.0};
    std::string       group_name;
};

// A float parameter added to a descriptor for a $<name> its formulas read: a target of the group's parameter, or the value.
class Added_parameter
{
public:
    std::string name;
    double      value{0.0};
    std::string group_name;
};

class Glsl_formulas
{
public:
    nlohmann::json               model;
    std::vector<std::string>     taken; // the Material Maker keys whose formulas went into the GLSL
    std::vector<Added_parameter> added;
};

class Importer
{
public:
    // group: the kept inline graph root is, converted into a group asset by run_group(); null for the file's root.
    // input_types: the types of the values crossing the kept graph's inputs (G2); null: the declared port types.
    Importer(
        const nlohmann::json&                  root,
        const Material_maker_import_options&   options,
        Import_shared*                         shared,
        const Material_maker_inline_graph*     group,
        const std::vector<Value_type>*         input_types = nullptr
    )
        : m_root           {root}
        , m_options        {options}
        , m_graph_mesh_name{
            !options.graph_mesh_name.empty() ? options.graph_mesh_name : fmt::format("{} SDF", options.name.empty() ? std::string{"Material Maker"} : options.name)
        }
        , m_shared         {(shared != nullptr) ? *shared : m_own_shared}
        , m_group          {group}
        , m_input_types    {input_types}
    {
    }

    auto run() -> Material_maker_import_result
    {
        run_root();
        m_result.report = std::move(m_shared.report);
        return std::move(m_result);
    }

    // The group asset of the kept graph (G2): its nodes, links, interface nodes, exposed parameters and label (G6).
    auto run_group() -> nlohmann::json
    {
        read_widgets();
        convert_graph();
        apply_internal_remotes();
        nlohmann::json asset = write_nodes_and_links();
        asset["label"] = material_maker_string(m_root, "label", "Graph");
        nlohmann::json parameters = write_group_parameters();
        if (!parameters.empty()) {
            asset["parameters"] = std::move(parameters);
        }
        return asset;
    }

private:
    void run_root()
    {
        if (json_depth_exceeds(m_root, c_max_json_depth)) {
            m_result.error = fmt::format("the file nests JSON deeper than {} levels", c_max_json_depth);
            return;
        }
        if (!m_root.is_object()) {
            m_result.error = "the file is not a JSON object";
            return;
        }
        if (!m_root.contains("nodes") || !m_root["nodes"].is_array()) {
            m_result.error = "the file has no 'nodes' array";
            return;
        }
        if (m_root.contains("connections") && !m_root["connections"].is_array() && !m_root["connections"].is_object()) {
            m_result.error = "'connections' is neither an array nor an object";
            return;
        }
        if (raw_node_count_exceeds(m_root, embedded_descriptor_max_count)) {
            m_result.error = fmt::format("the file has more than {} nodes", embedded_descriptor_max_count);
            return;
        }
        if (m_options.groups == Material_maker_group_mode::keep) {
            convert_kept_groups();
        }
        convert_graph();
        write_graph();
        write_geometry_graph();
    }

    void convert_graph()
    {
        const Material_maker_flatten_options flatten_options{.kept_groups = m_shared.kept_groups, .group = m_group};
        m_flat = flatten_material_maker_graph(m_root, report(), flatten_options);
        find_geometry_only_profiles();
        read_nodes();
        read_connections();
        decide_profiles();
        assign_color_ids();
        convert_geometry_nodes();
        convert_switches();
        decide_reroutes();
        convert_links();
        retype_group_nodes();
        if (m_group != nullptr) {
            retype_group_outputs();
        }
        convert_geometry_links();
    }

    // The declared types of a graph's gen_inputs ports.
    [[nodiscard]] static auto declared_input_types(const nlohmann::json& graph) -> std::vector<Value_type>
    {
        std::vector<Value_type> types;
        for (const nlohmann::json& node : graph["nodes"]) {
            if (!node.is_object() || (material_maker_string(node, "type", "") != "ios") || (material_maker_string(node, "name", "") != "gen_inputs")) {
                continue;
            }
            for (const nlohmann::json& port : node.value("ports", nlohmann::json::array())) {
                types.push_back(value_type_from_name(material_maker_string(port, "type", "")).value_or(Value_type::rgba));
            }
            break;
        }
        return types;
    }

    // Material Maker converts nothing at a port (gen_ios.gd): a group input takes the type of the value the instance
    // links into it, so each kept graph converts again when its instance's producers differ from what it was made with.
    void retype_group_nodes()
    {
        // Upstream first (Kahn over the level's links, acyclic after drop_cycles()), so one visit sees each
        // group's producers final, however long a chain of groups is.
        std::vector<std::size_t> group_of_out(m_out_nodes.size(), m_mm_nodes.size());
        for (std::size_t i = 0; i < m_mm_nodes.size(); ++i) {
            if ((m_flat.nodes[i].role == Material_maker_flat_role::group) && (m_mm_nodes[i].kind == Mm_node_kind::typed)) {
                group_of_out[m_mm_nodes[i].erhe_index] = i;
            }
        }
        std::vector<std::size_t>              in_degree(m_out_nodes.size(), 0);
        std::vector<std::vector<std::size_t>> successors(m_out_nodes.size());
        for (const Pending_link& link : m_pending) {
            successors[link.source_node].push_back(link.sink_node);
            ++in_degree[link.sink_node];
        }
        std::vector<std::size_t> ready;
        for (std::size_t i = m_out_nodes.size(); i-- > 0;) {
            if (in_degree[i] == 0) {
                ready.push_back(i);
            }
        }
        while (!ready.empty()) {
            const std::size_t out_index = ready.back();
            ready.pop_back();
            if (group_of_out[out_index] < m_mm_nodes.size()) {
                retype_group_node(group_of_out[out_index]);
            }
            for (const std::size_t next : successors[out_index]) {
                if (--in_degree[next] == 0) {
                    ready.push_back(next);
                }
            }
        }
    }

    void retype_group_node(const std::size_t mm_index)
    {
        const Material_maker_flat_node& flat_node = m_flat.nodes[mm_index];
        const std::size_t out_index = m_mm_nodes[mm_index].erhe_index;
        std::vector<Value_type> types = declared_input_types(*flat_node.group_json);
        for (const Pending_link& link : m_pending) {
            if ((link.sink_node == out_index) && (link.sink_slot < types.size())) {
                types[link.sink_slot] = m_out_nodes[link.source_node].outputs[link.source_slot];
            }
        }
        if (types == m_out_nodes[out_index].inputs) {
            return;
        }
        const std::string name = convert_kept_graph(m_shared.graph_index.at(flat_node.group_json), &types);
        if (name.empty()) {
            return;
        }
        const Import_group& group = m_shared.groups[m_shared.group_index.at(name)];
        Out_node& out = m_out_nodes[out_index];
        out.type    = name;
        out.inputs  = group.type.inputs;
        out.outputs = group.type.outputs;
    }

    // A group output takes the type of the value its inner producer links into it.
    void retype_group_outputs()
    {
        for (std::size_t i = 0; i < m_mm_nodes.size(); ++i) {
            if ((m_flat.nodes[i].role != Material_maker_flat_role::group_output) || (m_mm_nodes[i].kind != Mm_node_kind::typed)) {
                continue;
            }
            Out_node& out = m_out_nodes[m_mm_nodes[i].erhe_index];
            for (const Pending_link& link : m_pending) {
                if (link.sink_node == m_mm_nodes[i].erhe_index) {
                    const Value_type type = m_out_nodes[link.source_node].outputs[link.source_slot];
                    out.inputs[0]            = type;
                    out.parameters["type"] = erhe::texgen::value_type_name(type);
                }
            }
        }
    }

    // Converts the survey's kept graph with these input types and registers its asset; its type name, or empty.
    auto convert_kept_graph(const std::size_t index, const std::vector<Value_type>* input_types) -> std::string
    {
        const Material_maker_inline_graph& graph = m_shared.graphs[index];
        Importer converter{*graph.json, m_options, &m_shared, &graph, input_types};
        nlohmann::json    asset = converter.run_group();
        const std::string name  = make_embedded_group_name(asset);
        if (const std::map<std::string, std::size_t>::const_iterator held = m_shared.group_index.find(name); held != m_shared.group_index.end()) {
            if (m_shared.groups[held->second].asset != asset) {
                report().notes.push_back(Material_maker_note{.node = graph.path, .text = fmt::format("inline graph is not kept: another asset has its name {}", name)});
                return {};
            }
        } else {
            std::string error;
            std::optional<Erhe_type> type = group_type(name, asset, error);
            if (!type.has_value()) {
                report().notes.push_back(Material_maker_note{.node = graph.path, .text = fmt::format("inline graph is not kept: {}", error)});
                return {};
            }
            Import_group group{.name = name, .asset = std::move(asset), .type = std::move(type.value()), .widgets = {}};
            converter.take_first_target_widgets(group);
            m_shared.group_index.emplace(name, m_shared.groups.size());
            m_shared.groups.push_back(std::move(group));
        }
        m_shared.kept_groups[graph.json] = name;
        return name;
    }

    // The nesting a library group adds at load: 1 plus its deepest inner library group.
    auto library_depth(const std::string& name) -> std::size_t
    {
        if (const std::map<std::string, std::size_t>::const_iterator known = m_shared.library_depths.find(name); known != m_shared.library_depths.end()) {
            return known->second;
        }
        const nlohmann::json* asset = m_options.find_library_group ? m_options.find_library_group(name) : nullptr;
        if (asset == nullptr) {
            m_shared.library_depths[name] = 0;
            return 0;
        }
        m_shared.library_depths[name] = texture_group_max_depth + 1; // a library that contains itself fails at load
        std::size_t depth = 1;
        for (const nlohmann::json& node : asset->value("nodes", nlohmann::json::array())) {
            const std::string type = material_maker_string(node, "type", "");
            if (!type.empty() && (type != name)) {
                depth = std::max(depth, 1 + library_depth(type));
            }
        }
        m_shared.library_depths[name] = depth;
        return depth;
    }

    // The deepest library group among a graph's own nodes, by the erhe type each maps to.
    auto own_library_depth(const nlohmann::json& graph) -> std::size_t
    {
        std::size_t depth = 0;
        for (const nlohmann::json& node : graph["nodes"]) {
            const std::string type = material_maker_string(node, "type", "");
            const Material_maker_type_row* row = find_material_maker_type_row(type);
            depth = std::max(depth, library_depth((row != nullptr) ? std::string{row->erhe_type} : type));
        }
        return depth;
    }

    [[nodiscard]] auto report() -> Material_maker_import_report& { return m_shared.report; }

    // --- Kept inline graphs (doc/plans/material_maker_import_groups.md G2 - G7) ---

    // Why G4 flattens an inline graph by its own nodes and ports; empty: they allow keeping it.
    [[nodiscard]] static auto own_flatten_reason(const nlohmann::json& graph, std::string& out_bad_content) -> std::string
    {
        std::vector<std::string> widget_names;
        for (const nlohmann::json& node : graph["nodes"]) {
            if (!node.is_object()) {
                continue;
            }
            const std::string type = material_maker_string(node, "type", "");
            const std::string name = material_maker_string(node, "name", "");
            const Material_maker_type_row* row = find_material_maker_type_row(type);
            if (out_bad_content.empty() && (((row != nullptr) && (row->graph == Material_maker_graph::geometry)) || (type == "raymarching"))) {
                out_bad_content = fmt::format("it holds '{}', a node of the geometry graph", name);
            }
            const bool material_model = node.contains("shader_model") && node["shader_model"].is_object() && node["shader_model"].contains("preview_shader");
            if (out_bad_content.empty() && (material_model || (type == "material") || (type == "material_tesselated") || (type == "material_dynamic") || (type == "material_unlit"))) {
                out_bad_content = fmt::format("it holds '{}', a material node", name);
            }
            if ((type == "ios") && ((name == "gen_inputs") || (name == "gen_outputs"))) {
                const nlohmann::json ports = node.value("ports", nlohmann::json::array());
                if (!ports.is_array()) {
                    return fmt::format("its {} has no port list", name);
                }
                if (ports.size() > erhe::graph::max_pin_count) {
                    return fmt::format("its {} has {} ports, over the group limit of {}", name, ports.size(), erhe::graph::max_pin_count);
                }
                for (const nlohmann::json& port : ports) {
                    const std::string port_type = material_maker_string(port, "type", "");
                    if (!value_type_from_name(port_type).has_value()) {
                        return fmt::format("its {} has a port of type '{}', which a group pin cannot carry", name, port_type);
                    }
                }
            }
            if ((name == "gen_parameters") && node.contains("widgets") && node["widgets"].is_array()) {
                for (const nlohmann::json& widget : node["widgets"]) {
                    const std::string widget_name = material_maker_string(widget, "name", "");
                    if (widget_name.empty() || (widget_name == "path") || (widget_name == "interface") || (widget_name == "arity")) {
                        return fmt::format("its parameter name '{}' is empty or reserved", widget_name);
                    }
                    if (std::find(widget_names.begin(), widget_names.end(), widget_name) != widget_names.end()) {
                        return fmt::format("its parameter '{}' is listed twice", widget_name);
                    }
                    widget_names.push_back(widget_name);
                }
            }
        }
        return {};
    }

    // The portal links of a graph's own nodes: link -> (has a portal_in, has a portal_out).
    [[nodiscard]] static auto portal_ends(const nlohmann::json& graph) -> std::map<std::string, std::pair<bool, bool>>
    {
        std::map<std::string, std::pair<bool, bool>> ends;
        for (const nlohmann::json& node : graph["nodes"]) {
            if (!node.is_object() || (material_maker_string(node, "type", "") != "portal")) {
                continue;
            }
            const std::string link = material_maker_string(node.value("parameters", nlohmann::json::object()), "link", "aperture_1");
            std::pair<bool, bool>& end = ends[link];
            if (material_maker_number(node, "io", 0.0) == 1.0) {
                end.second = true;
            } else {
                end.first = true;
            }
        }
        return ends;
    }

    // The inline graphs, by path, that hold a node upstream of a node of the geometry graph (D13 - D19): flattened,
    // the node lands on the geometry side or feeds it across the bridge, which a group pin cannot carry.
    [[nodiscard]] static auto find_geometry_feeders(const std::vector<Material_maker_inline_graph>& graphs, const Material_maker_flat_graph& flat) -> std::map<std::string, std::string>
    {
        std::map<std::string, std::vector<std::string>> sources; // flat node -> the flat nodes linked into it
        for (const Material_maker_connection& connection : flat.connections) {
            sources[connection.to].push_back(connection.from);
        }
        std::set<std::string> graph_paths;
        for (const Material_maker_inline_graph& graph : graphs) {
            graph_paths.insert(graph.path);
        }
        std::map<std::string, std::string> result;
        std::set<std::string>              visited;
        std::vector<std::string>           stack;
        for (const Material_maker_flat_node& node : flat.nodes) {
            const std::string type = material_maker_string(node.json, "type", "");
            const Material_maker_type_row* row = find_material_maker_type_row(type);
            const bool geometry = ((row != nullptr) && (row->graph == Material_maker_graph::geometry)) || (type == "raymarching");
            if (!geometry || node.name.empty()) {
                continue;
            }
            const std::string reason = fmt::format("its output feeds '{}', a node of the geometry graph", node.name);
            stack.push_back(node.name);
            while (!stack.empty()) {
                const std::string name = std::move(stack.back());
                stack.pop_back();
                if (!visited.insert(name).second) {
                    continue;
                }
                for (std::size_t slash = name.find('/'); slash != std::string::npos; slash = name.find('/', slash + 1)) {
                    const std::string path = name.substr(0, slash);
                    if (graph_paths.contains(path)) {
                        result.emplace(path, reason);
                    }
                }
                const std::map<std::string, std::vector<std::string>>::const_iterator upstream = sources.find(name);
                if (upstream != sources.end()) {
                    stack.insert(stack.end(), upstream->second.begin(), upstream->second.end());
                }
            }
        }
        return result;
    }

    // G4 for every inline graph, innermost first; then each kept graph becomes an embedded group asset.
    void convert_kept_groups()
    {
        Material_maker_flat_graph flat;
        m_shared.graphs = survey_material_maker_inline_graphs(m_root, flat);
        const std::vector<Material_maker_inline_graph>& graphs = m_shared.graphs;
        if (graphs.empty()) {
            return;
        }
        for (std::size_t i = 0; i < graphs.size(); ++i) {
            m_shared.graph_index.emplace(graphs[i].json, i);
        }
        const std::map<std::string, std::string> geometry_reach = find_geometry_feeders(graphs, flat);
        std::vector<std::map<std::string, std::pair<bool, bool>>> portals;
        std::map<std::string, std::pair<bool, bool>> all_portals = portal_ends(m_root);
        for (const Material_maker_inline_graph& graph : graphs) {
            portals.push_back(portal_ends(*graph.json));
            for (const auto& [link, end] : portals.back()) {
                std::pair<bool, bool>& all = all_portals[link];
                all.first  = all.first  || end.first;
                all.second = all.second || end.second;
            }
        }
        std::vector<std::string> reasons     (graphs.size());
        std::vector<std::string> bad_content (graphs.size());
        std::vector<std::size_t> kept_depth  (graphs.size(), 0); // the depth of the kept groups it is or holds
        std::vector<std::size_t> child_depth (graphs.size(), 0);
        for (std::size_t i = graphs.size(); i-- > 0;) {
            const Material_maker_inline_graph& graph = graphs[i];
            std::string own_bad;
            std::string reason = own_flatten_reason(*graph.json, own_bad);
            if (!own_bad.empty()) {
                bad_content[i] = own_bad;
            }
            if (reason.empty() && !bad_content[i].empty()) {
                reason = bad_content[i];
            }
            if (const std::map<std::string, std::string>::const_iterator reach = geometry_reach.find(graph.path); reason.empty() && (reach != geometry_reach.end())) {
                reason = reach->second;
            }
            if (reason.empty()) {
                for (const auto& [link, end] : portals[i]) {
                    const std::pair<bool, bool>& all = all_portals[link];
                    if ((!end.first && all.first) || (!end.second && all.second)) {
                        reason = fmt::format("its portal '{}' pairs with a portal outside it", link);
                        break;
                    }
                }
            }
            child_depth[i] = std::max(child_depth[i], own_library_depth(*graph.json));
            if (reason.empty() && ((child_depth[i] + 1) > texture_group_max_depth)) {
                reason = fmt::format("its groups would nest deeper than {}", texture_group_max_depth);
            }
            reasons[i]    = reason;
            kept_depth[i] = reason.empty() ? (child_depth[i] + 1) : child_depth[i];
            if (graph.parent != material_maker_no_graph) {
                child_depth[graph.parent] = std::max(child_depth[graph.parent], kept_depth[i]);
                if (bad_content[graph.parent].empty()) {
                    bad_content[graph.parent] = bad_content[i];
                }
            }
        }
        for (std::size_t i = 0; i < graphs.size(); ++i) {
            if (!reasons[i].empty()) {
                report().notes.push_back(Material_maker_note{
                    .node = graphs[i].path,
                    .text = fmt::format("inline graph '{}' is flattened: {}", material_maker_string(*graphs[i].json, "label", "Graph"), reasons[i])
                });
            }
        }
        for (std::size_t i = graphs.size(); i-- > 0;) {
            if (!reasons[i].empty()) {
                continue;
            }
            if (convert_kept_graph(i, nullptr).empty()) {
                continue;
            }
            ++report().group_count;
        }
    }

    // The named_parameter, linked_control and config_control widgets of the converted graph's remotes.
    void read_widgets()
    {
        for (const nlohmann::json& node : m_root["nodes"]) {
            // Only gen_parameters is the graph's interface (gen_graph.gd); other remotes are internal.
            if (!node.is_object() || (material_maker_string(node, "name", "") != "gen_parameters") || !node.contains("widgets") || !node["widgets"].is_array()) {
                continue;
            }
            const nlohmann::json remote_values = node.value("parameters", nlohmann::json::object());
            m_remote_values = remote_values.is_object() ? remote_values : nlohmann::json::object();
            for (const nlohmann::json& widget : node["widgets"]) {
                m_widgets.push_back(widget);
                if (material_maker_string(widget, "type", "") != "named_parameter") {
                    continue;
                }
                const std::string name = material_maker_string(widget, "name", "");
                const double remote_value = material_maker_number(remote_values, name.c_str(), 0.0);
                m_named.push_back(Named_widget{.name = name, .default_value = material_maker_number(widget, "default", remote_value)});
            }
            break;
        }
    }

    // The configuration labels of a config_control, in Material Maker's order (sorted keys).
    [[nodiscard]] static auto configuration_entries(const nlohmann::json& widget) -> std::vector<std::pair<std::string, nlohmann::json>>
    {
        std::vector<std::pair<std::string, nlohmann::json>> entries;
        const nlohmann::json source = widget.value("configurations", nlohmann::json::object());
        if (source.is_object()) {
            for (const auto& [label, values] : source.items()) {
                entries.emplace_back(label, values.is_array() ? values : nlohmann::json::array());
            }
        }
        return entries;
    }

    // An internal remote (not gen_parameters) is no interface: its config_control values reach their targets in
    // the asset; the flattener applied its linked_control values and resolved its named parameters.
    void apply_internal_remotes()
    {
        for (const nlohmann::json& node : m_root["nodes"]) {
            if (!node.is_object() || (material_maker_string(node, "name", "") == "gen_parameters") || !node.contains("widgets") || !node["widgets"].is_array()) {
                continue;
            }
            const std::string    node_name = m_group->path + "/" + material_maker_string(node, "name", "");
            const Note_sink      notes{.report = report(), .node = node_name, .mm_type = "remote", .erhe_type = {}};
            const nlohmann::json values = node.value("parameters", nlohmann::json::object());
            for (const nlohmann::json& widget : node["widgets"]) {
                const std::string type = material_maker_string(widget, "type", "");
                const std::string name = material_maker_string(widget, "name", "");
                if (!values.is_object() || !values.contains(name)) {
                    continue;
                }
                if (type == "config_control") {
                    const std::vector<std::pair<std::string, nlohmann::json>> entries = configuration_entries(widget);
                    const std::optional<double> index = as_number(values[name]);
                    if (!index.has_value() || (index.value() < 0.0) || (index.value() >= static_cast<double>(entries.size()))) {
                        continue;
                    }
                    for (const nlohmann::json& value : entries[static_cast<std::size_t>(index.value())].second) {
                        if (value.is_object() && value.contains("value")) {
                            apply_route_value(value, value["value"], notes);
                        }
                    }
                }
            }
        }
    }

    void apply_route_value(const nlohmann::json& reference, const nlohmann::json& value, const Note_sink& notes)
    {
        const std::vector<Parameter_route>* routes = find_routes(reference);
        if (routes == nullptr) {
            return;
        }
        for (const Parameter_route& route : *routes) {
            std::optional<nlohmann::json> converted = convert_route_value(route, value, notes);
            if (converted.has_value()) {
                m_out_nodes[route.out_node].parameters[route.erhe_key] = std::move(converted.value());
            }
        }
    }

    // group_type() reads a linked parameter's widget from a registered descriptor only; the first target's route
    // also knows an embedded descriptor's or an inner group's.
    void take_first_target_widgets(Import_group& group) const
    {
        for (Group_parameter_record& record : group.type.group_parameters) {
            const std::map<std::string, Parameter_route>::const_iterator first = m_first_targets.find(record.name);
            if ((record.form != Group_parameter_form::as_is) || (first == m_first_targets.end())) {
                continue;
            }
            if (first->second.descriptor_parameter.has_value()) {
                std::shared_ptr<const Parameter_descriptor> widget = std::make_shared<const Parameter_descriptor>(first->second.descriptor_parameter.value());
                record.form      = Group_parameter_form::descriptor;
                record.parameter = widget.get();
                group.widgets.push_back(std::move(widget));
            } else if (first->second.group_parameter.has_value()) {
                record.form                = first->second.group_parameter->form;
                record.parameter           = first->second.group_parameter->parameter;
                record.configuration_count = first->second.group_parameter->configuration_count;
            }
        }
    }

    [[nodiscard]] auto find_named(const std::string& name) const -> const Named_widget*
    {
        for (const Named_widget& named : m_named) {
            if (named.name == name) {
                return &named;
            }
        }
        return nullptr;
    }

    [[nodiscard]] static auto widget_label(const nlohmann::json& widget, const std::string& name) -> std::string
    {
        std::string label = material_maker_string(widget, "label", "");
        if (label.empty()) {
            label = material_maker_string(widget, "shortdesc", "");
        }
        return label.empty() ? name : label;
    }

    [[nodiscard]] auto find_routes(const nlohmann::json& reference) const -> const std::vector<Parameter_route>*
    {
        const std::string node   = m_group->path + "/" + material_maker_string(reference, "node", "");
        const std::string widget = material_maker_string(reference, "widget", "");
        const std::map<std::pair<std::string, std::string>, std::vector<Parameter_route>>::const_iterator i = m_routes.find(std::make_pair(node, widget));
        return (i == m_routes.end()) ? nullptr : &i->second;
    }

    // The asset's exposed parameters (G2): named_parameter and linked_control as linked parameters, config_control as a configuration.
    [[nodiscard]] auto write_group_parameters() -> nlohmann::json
    {
        nlohmann::json parameters = nlohmann::json::array();
        const std::string& path = m_group->path;
        const Note_sink notes{.report = report(), .node = path, .mm_type = "graph", .erhe_type = {}};
        for (const nlohmann::json& widget : m_widgets) {
            const std::string type = material_maker_string(widget, "type", "");
            const std::string name = material_maker_string(widget, "name", "");
            if (type == "named_parameter") {
                const Named_widget* named = find_named(name);
                double default_value = named->default_value.get<double>();
                double min_value     = material_maker_number(widget, "min", default_value);
                double max_value     = material_maker_number(widget, "max", default_value);
                // The range takes the default and this instance's value, which Material Maker lets lie outside the slider.
                min_value = std::min(min_value, default_value);
                max_value = std::max(max_value, default_value);
                const std::optional<double> instance = as_number(m_group->parameters.value(name, nlohmann::json{}));
                if (instance.has_value()) {
                    min_value = std::min(min_value, instance.value());
                    max_value = std::max(max_value, instance.value());
                }
                nlohmann::json targets = nlohmann::json::array();
                const std::map<std::string, std::vector<Group_target>>::const_iterator found = m_named_targets.find(name);
                if (found != m_named_targets.end()) {
                    for (const Group_target& target : found->second) {
                        targets.push_back({{"node", target.node}, {"parameter", target.parameter}});
                    }
                }
                parameters.push_back({
                    {"name", name}, {"label", widget_label(widget, name)}, {"kind", "float"},
                    {"default", default_value}, {"min", min_value}, {"max", max_value}, {"targets", std::move(targets)}
                });
            } else if (type == "linked_control") {
                // Targets without a map first: the first target gives the kind and range (doc/editor/texture_graph.md "Groups").
                nlohmann::json plain_targets  = nlohmann::json::array();
                nlohmann::json mapped_targets = nlohmann::json::array();
                std::string    first_map;
                for (const nlohmann::json& reference : widget.value("linked_widgets", nlohmann::json::array())) {
                    const std::vector<Parameter_route>* routes = find_routes(reference);
                    if (routes == nullptr) {
                        notes.add(fmt::format("parameter '{}': the linked widget {} is no imported parameter; it is not a target", name, truncate_material_maker_text(reference.dump(), 60)));
                        continue;
                    }
                    for (const Parameter_route& route : *routes) {
                        const char* map = route.target_map();
                        if (map == nullptr) {
                            notes.add(fmt::format("parameter '{}': the linked widget {} takes its value in a form no group target map writes; it is not a target", name, truncate_material_maker_text(reference.dump(), 60)));
                            continue;
                        }
                        if (*map == '\0') {
                            if (plain_targets.empty()) {
                                m_first_targets.emplace(name, route);
                            }
                            plain_targets.push_back({{"node", route.out_node}, {"parameter", route.erhe_key}});
                        } else {
                            if (mapped_targets.empty()) {
                                first_map = map;
                            }
                            mapped_targets.push_back({{"node", route.out_node}, {"parameter", route.erhe_key}, {"map", map}});
                        }
                    }
                }
                if (plain_targets.empty() && mapped_targets.empty()) {
                    notes.add(fmt::format("parameter '{}' has no target erhe takes; it is not exposed", name));
                    continue;
                }
                const bool all_mapped = plain_targets.empty();
                nlohmann::json targets = std::move(plain_targets);
                for (nlohmann::json& target : mapped_targets) {
                    targets.push_back(std::move(target));
                }
                nlohmann::json entry = {{"name", name}, {"label", widget_label(widget, name)}, {"targets", std::move(targets)}};
                if (all_mapped) {
                    // Every target carries a map, so the parameter states its kind; the default is the remote's value.
                    const double value = as_number(m_remote_values.value(name, nlohmann::json{})).value_or(0.0);
                    if (first_map == "pow2") {
                        entry["kind"]    = "size";
                        entry["default"] = std::clamp(clamped_int(value, -1000, 1000), c_group_min_size_exponent, c_group_max_size_exponent);
                        entry["min"]     = c_group_min_size_exponent;
                        entry["max"]     = c_group_max_size_exponent;
                    } else {
                        entry["kind"]    = "bool";
                        entry["default"] = (value != 0.0);
                    }
                }
                parameters.push_back(std::move(entry));
            } else if (type == "config_control") {
                nlohmann::json configurations = nlohmann::json::array();
                {
                    for (const auto& [label, values] : configuration_entries(widget)) {
                        nlohmann::json values_json = nlohmann::json::array();
                        for (const nlohmann::json& value : values) {
                            const std::vector<Parameter_route>* routes = find_routes(value);
                            if ((routes == nullptr) || !value.contains("value")) {
                                notes.add(fmt::format("parameter '{}' configuration '{}': {} is no imported parameter; dropped", name, label, truncate_material_maker_text(value.dump(), 60)));
                                continue;
                            }
                            for (const Parameter_route& route : *routes) {
                                std::optional<nlohmann::json> converted = convert_route_value(route, value["value"], notes);
                                if (converted.has_value()) {
                                    values_json.push_back({{"node", route.out_node}, {"parameter", route.erhe_key}, {"value", std::move(converted.value())}});
                                }
                            }
                        }
                        configurations.push_back({{"label", label}, {"values", std::move(values_json)}});
                    }
                }
                if (configurations.empty()) {
                    notes.add(fmt::format("parameter '{}' has no configurations; it is not exposed", name));
                    continue;
                }
                // The configuration the remote holds (gen_remote.gd _enter_tree()); the group node holds the instance's.
                const std::optional<double> held = as_number(m_remote_values.value(name, nlohmann::json{}));
                const bool held_valid = held.has_value() && (held.value() >= 0.0) && (held.value() < static_cast<double>(configurations.size())) && (std::floor(held.value()) == held.value());
                const int  default_index = held_valid ? static_cast<int>(held.value()) : 0;
                parameters.push_back({{"name", name}, {"label", widget_label(widget, name)}, {"default", default_index}, {"configurations", std::move(configurations)}});
            } else {
                notes.add(fmt::format("parameter '{}' is a {} widget, which erhe has no group parameter for", name, type));
            }
        }
        return parameters;
    }

    // Iterative, so a deep value cannot exhaust the stack before it is refused.
    [[nodiscard]] static auto json_depth_exceeds(const nlohmann::json& root, const std::size_t max_depth) -> bool
    {
        std::vector<std::pair<const nlohmann::json*, std::size_t>> stack{{&root, 1}};
        while (!stack.empty()) {
            const auto [value, depth] = stack.back();
            stack.pop_back();
            if (!value->is_structured()) {
                continue;
            }
            if (depth > max_depth) {
                return true;
            }
            for (const nlohmann::json& child : *value) {
                stack.emplace_back(&child, depth + 1);
            }
        }
        return false;
    }

    // The nodes of the root and of every inline graph, counted before flattening copies any of them.
    [[nodiscard]] static auto raw_node_count_exceeds(const nlohmann::json& root, const std::size_t limit) -> bool
    {
        std::size_t count = 0;
        std::vector<const nlohmann::json*> graphs{&root};
        while (!graphs.empty()) {
            const nlohmann::json* graph = graphs.back();
            graphs.pop_back();
            const nlohmann::json::const_iterator nodes = graph->find("nodes");
            if ((nodes == graph->end()) || !nodes->is_array()) {
                continue;
            }
            count += nodes->size();
            if (count > limit) {
                return true;
            }
            for (const nlohmann::json& node : *nodes) {
                if (node.is_object()) {
                    graphs.push_back(&node);
                }
            }
        }
        return false;
    }

    void leave_out(Mm_node& node, const Material_maker_left_out_reason reason, std::string&& detail)
    {
        node.kind           = Mm_node_kind::left_out;
        node.left_out_index = report().left_out.size();
        report().left_out.push_back(Material_maker_left_out_node{
            .name = node.name, .mm_type = node.mm_type, .reason = reason, .detail = std::move(detail)
        });
    }

    auto add_out_node(const std::string& type, const nlohmann::json& mm_node, const double y_offset) -> std::size_t
    {
        const nlohmann::json position = mm_node.value("node_position", nlohmann::json::object());
        Out_node node{.type = type};
        node.x = material_maker_position_scale * material_maker_number(position, "x", 0.0);
        node.y = material_maker_position_scale * (material_maker_number(position, "y", 0.0) + y_offset);
        m_out_nodes.push_back(std::move(node));
        return m_out_nodes.size() - 1;
    }

    // The erhe type of a name: a descriptor, else a library group.
    [[nodiscard]] auto find_erhe_type(const std::string& name, std::string& out_error) -> std::optional<Erhe_type>
    {
        if (const Node_descriptor* descriptor = get_texture_node_descriptor(name); descriptor != nullptr) {
            return descriptor_type(*descriptor);
        }
        if (!m_options.find_library_group) {
            return std::nullopt;
        }
        const nlohmann::json* asset = m_options.find_library_group(name);
        if (asset == nullptr) {
            return std::nullopt;
        }
        return group_type(name, *asset, out_error);
    }

    void read_nodes()
    {
        m_mm_nodes.reserve(m_flat.nodes.size());
        for (const Material_maker_flat_node& flat_node : m_flat.nodes) {
            const nlohmann::json& node_json = flat_node.json;
            Mm_node& node = m_mm_nodes.emplace_back();
            node.json = &node_json;
            if (!node_json.is_object()) {
                leave_out(node, Material_maker_left_out_reason::malformed, "the node is not a JSON object");
                continue;
            }
            if (node_json.contains("name") && node_json["name"].is_string()) {
                node.name = node_json["name"].get<std::string>();
            }
            if (node_json.contains("type") && node_json["type"].is_string()) {
                node.mm_type = node_json["type"].get<std::string>();
            }
            if (node.name.empty()) {
                leave_out(node, Material_maker_left_out_reason::malformed, "the node has no name");
                continue;
            }
            if (!flat_node.malformed.empty()) {
                leave_out(node, Material_maker_left_out_reason::malformed, std::string{flat_node.malformed});
                continue;
            }
            if (m_by_name.contains(node.name)) {
                leave_out(node, Material_maker_left_out_reason::malformed, "another node has the same name");
                continue;
            }
            m_by_name.emplace(node.name, m_mm_nodes.size() - 1);
            if (flat_node.role == Material_maker_flat_role::group) {
                const std::map<std::string, std::size_t>::const_iterator group = m_shared.group_index.find(flat_node.group_type);
                convert_typed(node, nullptr, &m_shared.groups[group->second]);
                continue;
            }
            if ((flat_node.role == Material_maker_flat_role::group_input) || (flat_node.role == Material_maker_flat_role::group_output)) {
                convert_interface(node, flat_node.role);
                continue;
            }
            classify(node);
        }
    }

    // A port of the converted graph: a group_input or group_output with the port's name, type and index as order.
    void convert_interface(Mm_node& node, const Material_maker_flat_role role)
    {
        const nlohmann::json& parameters = (*node.json)["parameters"];
        const std::optional<Value_type> type = value_type_from_name(parameters["type"].get<std::string>());
        if (!type.has_value()) {
            leave_out(node, Material_maker_left_out_reason::malformed, "a group port of a type erhe's group pins lack");
            return;
        }
        const bool input = (role == Material_maker_flat_role::group_input);
        node.kind       = Mm_node_kind::typed;
        node.erhe_index = add_out_node(input ? "group_input" : "group_output", *node.json, 0.0);
        Out_node& out = m_out_nodes[node.erhe_index];
        out.parameters = parameters;
        Value_type pin_type = type.value();
        const std::size_t order = parameters["order"].get<std::size_t>();
        if (input && (m_input_types != nullptr) && (order < m_input_types->size())) {
            pin_type = (*m_input_types)[order]; // the type the instance links in (G2)
            out.parameters["type"] = erhe::texgen::value_type_name(pin_type);
        }
        (input ? out.outputs : out.inputs).push_back(pin_type);
    }

    // loader.gd create_gen(): the keys decide before the type (S2).
    void classify(Mm_node& node)
    {
        const nlohmann::json& json = *node.json;
        if (json.contains("shader_model")) {
            if (has_3d_pin(json["shader_model"])) {
                leave_out(node, Material_maker_left_out_reason::three_d, "inline shader node with a 3D pin type");
                return;
            }
            const bool material = json["shader_model"].is_object() && json["shader_model"].contains("preview_shader");
            if (material) {
                leave_out(node, Material_maker_left_out_reason::inline_shader, "inline material node");
            } else {
                convert_inline_shader(node);
            }
            return;
        }
        if (json.contains("nodes") || json.contains("connections")) {
            // flatten_material_maker_graph() flattened every well-formed one.
            leave_out(node, Material_maker_left_out_reason::malformed, "inline graph whose 'nodes' or 'connections' is malformed, or that nests too deep");
            return;
        }
        if (json.contains("widgets") || is_one_of(node.mm_type, c_silently_dropped_types)) {
            node.kind = Mm_node_kind::dropped;
            return;
        }
        if (node.mm_type.empty()) {
            leave_out(node, Material_maker_left_out_reason::malformed, "the node has no type");
            return;
        }
        if (node.mm_type.starts_with("website:")) {
            leave_out(node, Material_maker_left_out_reason::website, "a node shared on the Material Maker site");
            return;
        }
        if (node.mm_type == "raymarching") {
            convert_raymarching(node);
            return;
        }
        if (const Material_maker_type_row* row = find_material_maker_type_row(node.mm_type); (row != nullptr) && (row->graph == Material_maker_graph::geometry)) {
            classify_geometry(node, *row);
            return;
        }
        if (m_geometry_only_profiles.contains(node.name) && (find_profile_type(node.mm_type) != nullptr)) {
            node.kind = Mm_node_kind::profile;
            return;
        }
        if (node.mm_type.starts_with("sdf3d_") || node.mm_type.starts_with("tex3d_") || is_one_of(node.mm_type, c_three_d_types)) {
            leave_out(node, Material_maker_left_out_reason::three_d, "3D node");
            return;
        }
        if ((node.mm_type == "material") || (node.mm_type == "material_tesselated") || (node.mm_type == "material_dynamic") || (node.mm_type == "material_unlit")) {
            convert_material(node);
            return;
        }
        if (node.mm_type == "buffer") {
            convert_buffer(node);
            return;
        }
        if (node.mm_type == "reroute") {
            node.kind = Mm_node_kind::reroute; // decide_reroutes() emits it once the value through it is known
            return;
        }
        if (node.mm_type == "iterate_buffer") {
            convert_iterate(node);
            return;
        }
        if (node.mm_type == "switch") {
            node.kind = Mm_node_kind::switch_node; // convert_switches() after the other nodes: its types follow its producers
            return;
        }
        if (is_one_of(node.mm_type, c_engine_types)) {
            leave_out(node, Material_maker_left_out_reason::engine, "engine node erhe has no counterpart for");
            return;
        }
        convert_typed(node);
    }

    // --- The geometry graph (D17 - D19) ---

    [[nodiscard]] static auto is_profile_consumer(const std::string_view erhe_type) -> bool
    {
        return (erhe_type == "sdf3d_revolution") || (erhe_type == "sdf3d_extrusion");
    }

    [[nodiscard]] static auto is_generic_color(const Mm_node& node) -> bool
    {
        return node.mm_type == "sdf3d_color_v";
    }

    [[nodiscard]] static auto is_color_node(const Mm_node& node) -> bool
    {
        return (node.kind == Mm_node_kind::geometry) && (node.row->erhe_type == "sdf3d_color");
    }

    // D18: a profile whose every link goes into a revolution or extrusion is in the geometry graph only.
    void find_geometry_only_profiles()
    {
        std::map<std::string, std::string> types; // flat node name -> Material Maker type
        for (const Material_maker_flat_node& flat_node : m_flat.nodes) {
            types.emplace(flat_node.name, material_maker_string(flat_node.json, "type", ""));
        }
        std::set<std::string> profile_consumers;
        std::set<std::string> other_consumers;
        for (const Material_maker_connection& connection : m_flat.connections) {
            const std::map<std::string, std::string>::const_iterator from = types.find(connection.from);
            if ((from == types.end()) || (find_profile_type(from->second) == nullptr)) {
                continue;
            }
            const std::map<std::string, std::string>::const_iterator to = types.find(connection.to);
            const Material_maker_type_row* row = (to != types.end()) ? find_material_maker_type_row(to->second) : nullptr;
            const bool takes_profile =
                (row != nullptr) && (row->graph == Material_maker_graph::geometry) && is_profile_consumer(row->erhe_type) &&
                (connection.from_port == 0) && (connection.to_port == 0);
            (takes_profile ? profile_consumers : other_consumers).insert(connection.from);
        }
        for (const std::string& name : profile_consumers) {
            if (!other_consumers.contains(name)) {
                m_geometry_only_profiles.insert(name);
            }
        }
    }

    // raymarching is sdf_render in the texture graph and an sdf_function_output named after it in the geometry graph.
    void convert_raymarching(Mm_node& node)
    {
        const nlohmann::json& json = *node.json;
        node.kind       = Mm_node_kind::typed;
        node.sdf_render = true;
        node.erhe_index = add_out_node("sdf_render", json, 0.0);
        Out_node& out = m_out_nodes[node.erhe_index];
        out.outputs = {Value_type::grayscale, Value_type::rgb, Value_type::grayscale}; // height, normal, color index
        out.parameters["graph_mesh"] = m_graph_mesh_name;
        out.parameters["output"]     = node.name;
        out.parameters["flip_v"]     = false; // R8: Material Maker's mapping
        const std::size_t output = add_geo_node("sdf_function_output", json, 0.0, 1);
        m_geo_nodes[output].parameters["name"] = node.name;
        node.geometry_nodes.push_back(output);
        m_sdf_renders.push_back(node.erhe_index);
    }

    void classify_geometry(Mm_node& node, const Material_maker_type_row& row)
    {
        const nlohmann::json& json = *node.json;
        node.row = &row;
        const double generic_size = material_maker_number(json, "generic_size", 1.0);
        if (is_generic_color(node)) {
            if ((generic_size < 1.0) || (generic_size > static_cast<double>(c_max_generic_size)) || (std::floor(generic_size) != generic_size)) {
                leave_out(node, Material_maker_left_out_reason::malformed, fmt::format("generic_size {} is not a port count of 1 - {}", generic_size, c_max_generic_size));
                return;
            }
            node.geometry_ports = static_cast<int>(generic_size);
        } else if (generic_size != 1.0) {
            leave_out(node, Material_maker_left_out_reason::unported, fmt::format("generic_size {} (erhe ports have arity 1)", generic_size));
            return;
        }
        if (erhe::sdf::find_sdf_function_descriptor(row.erhe_type) == nullptr) {
            leave_out(node, Material_maker_left_out_reason::unported, fmt::format("erhe::sdf has no descriptor '{}'", row.erhe_type));
            return;
        }
        node.kind = Mm_node_kind::geometry;
    }

    class Producer
    {
    public:
        std::size_t node{0};
        int         port{0};
    };

    // The first producer upstream of a connection that is not a reroute; nullopt: dangling or unlinked.
    [[nodiscard]] auto resolve_producer(const Material_maker_connection& connection) -> std::optional<Producer>
    {
        const std::optional<std::size_t> producer = find_mm_node_index(connection.from);
        if (!producer.has_value()) {
            return std::nullopt;
        }
        if (m_mm_nodes[producer.value()].kind != Mm_node_kind::reroute) {
            return Producer{.node = producer.value(), .port = connection.from_port};
        }
        const Reroute_chain& chain = reroute_chain(producer.value());
        if ((chain.end != Chain_end::node) || chain.nonzero_port || (connection.from_port != 0)) {
            return std::nullopt;
        }
        return Producer{.node = chain.node, .port = chain.port};
    }

    // D18: a revolution or extrusion keeps a profile of c_profile_types; another profile leaves it out.
    void decide_profiles()
    {
        for (Mm_node& node : m_mm_nodes) {
            if ((node.kind != Mm_node_kind::geometry) || !is_profile_consumer(node.row->erhe_type)) {
                continue;
            }
            const std::map<std::pair<std::string, int>, std::size_t>::const_iterator incoming = m_incoming.find(std::make_pair(node.name, 0));
            if (incoming == m_incoming.end()) {
                continue;
            }
            const std::optional<Producer> producer = resolve_producer(m_connections[incoming->second]);
            if (!producer.has_value()) {
                continue; // convert_geometry_links() reports a dangling link
            }
            const Mm_node& source = m_mm_nodes[producer->node];
            const bool profile =
                (producer->port == 0) && (find_profile_type(source.mm_type) != nullptr) &&
                ((source.kind == Mm_node_kind::typed) || (source.kind == Mm_node_kind::profile));
            if (!profile) {
                leave_out(node, Material_maker_left_out_reason::profile, fmt::format("the profile is '{}' ({}); erhe takes sdcircle, sdbox or sdngon", source.name, source.mm_type));
            }
        }
    }

    [[nodiscard]] static auto color_key(const Mm_node& node, const int port) -> std::string
    {
        return is_generic_color(node) ? fmt::format("c{}", port + 1) : std::string{"c"};
    }

    // A color node's value at a port: its parameter, else the .mmg default 0; nullopt when it is not a number.
    [[nodiscard]] static auto color_value(const Mm_node& node, const int port) -> std::optional<double>
    {
        const nlohmann::json parameters = node.json->value("parameters", nlohmann::json::object());
        const std::string key = color_key(node, port);
        if (!parameters.is_object() || !parameters.contains(key)) {
            return 0.0;
        }
        return as_number(parameters[key]);
    }

    // R9: id 0 keeps the value 0 of an uncolored shape; the first 7 other distinct values, in ascending order, take
    // ids 1 - 7. A further value shares the id of the nearest one (color_id()).
    void assign_color_ids()
    {
        std::vector<double> others;
        for (const Mm_node& node : m_mm_nodes) {
            if (!is_color_node(node)) {
                continue;
            }
            for (int port = 0; port < node.geometry_ports; ++port) {
                const std::optional<double> value = color_value(node, port);
                const bool new_value =
                    value.has_value() && (value.value() != 0.0) && (std::find(others.begin(), others.end(), value.value()) == others.end());
                if (new_value && (others.size() < (c_color_index_count - 1))) {
                    others.push_back(value.value());
                }
            }
        }
        std::sort(others.begin(), others.end());
        m_color_values.assign(1, 0.0);
        m_color_values.insert(m_color_values.end(), others.begin(), others.end());
        for (const std::size_t index : m_sdf_renders) {
            for (std::size_t id = 0; id < m_color_values.size(); ++id) {
                m_out_nodes[index].parameters[fmt::format("color_index_{}", id)] = static_cast<float>(m_color_values[id]);
            }
        }
    }

    // The id of a color value: its own, or the nearest value's (second: false).
    [[nodiscard]] auto color_id(const double value) const -> std::pair<int, bool>
    {
        std::size_t nearest = 0;
        for (std::size_t id = 0; id < m_color_values.size(); ++id) {
            if (m_color_values[id] == value) {
                return {static_cast<int>(id), true};
            }
            if (std::abs(m_color_values[id] - value) < std::abs(m_color_values[nearest] - value)) {
                nearest = id;
            }
        }
        return {static_cast<int>(nearest), false};
    }

    auto add_geo_node(const std::string_view type, const nlohmann::json& mm_node, const double y_offset, const std::size_t function_inputs) -> std::size_t
    {
        const nlohmann::json position = mm_node.value("node_position", nlohmann::json::object());
        m_geo_nodes.push_back(Geo_node{
            .type            = std::string{type},
            .x               = material_maker_position_scale * material_maker_number(position, "x", 0.0),
            .y               = material_maker_position_scale * (material_maker_number(position, "y", 0.0) + y_offset),
            .function_inputs = function_inputs
        });
        return m_geo_nodes.size() - 1;
    }

    void convert_geometry_nodes()
    {
        for (Mm_node& node : m_mm_nodes) {
            if (node.kind != Mm_node_kind::geometry) {
                continue;
            }
            const erhe::sdf::Sdf_function_descriptor& descriptor = *erhe::sdf::find_sdf_function_descriptor(node.row->erhe_type);
            const Note_sink notes{.report = report(), .node = node.name, .mm_type = node.mm_type, .erhe_type = descriptor.name};
            if (is_color_node(node)) {
                convert_color(node, descriptor, notes);
                continue;
            }
            const std::size_t index = add_geo_node(descriptor.name, *node.json, 0.0, descriptor.inputs.size());
            node.geometry_nodes.push_back(index);
            nlohmann::json parameters = nlohmann::json::object();
            convert_geometry_parameters(
                node,
                Geometry_map{.erhe_type = node.row->erhe_type, .renames = node.row->parameters, .added = node.row->added, .defaults = node.row->defaults},
                descriptor, notes, parameters
            );
            m_geo_nodes[index].parameters = std::move(parameters);
            if (node.row->fidelity == Material_maker_fidelity::approximate) {
                report().approximate.push_back(Material_maker_approximate_node{
                    .name = node.name, .mm_type = node.mm_type, .erhe_type = descriptor.name, .reason = std::string{node.row->reason}
                });
            }
        }
    }

    // sdf3d_color takes the R9 id of c; sdf3d_color_v is one sdf3d_color per generic port.
    void convert_color(Mm_node& node, const erhe::sdf::Sdf_function_descriptor& descriptor, const Note_sink& notes)
    {
        const nlohmann::json parameters = node.json->value("parameters", nlohmann::json::object());
        std::set<std::string> color_keys;
        for (int port = 0; port < node.geometry_ports; ++port) {
            const std::string key   = color_key(node, port);
            const std::size_t index = add_geo_node(descriptor.name, *node.json, 80.0 * port, descriptor.inputs.size());
            node.geometry_nodes.push_back(index);
            color_keys.insert(key);
            const std::optional<double> value = color_value(node, port);
            if (!value.has_value()) {
                notes.drop(key, fmt::format("parameter '{}' value {} is not a number; id 0 is kept", key, format_value(parameters.value(key, nlohmann::json{}))));
                continue;
            }
            const auto [id, exact] = color_id(value.value());
            m_geo_nodes[index].parameters["id"] = id;
            if (!exact) {
                notes.drop(key, fmt::format(
                    "color index {} is beyond the {} values sdf_render's table holds; it shares id {} (value {})",
                    value.value(), c_color_index_count, id, m_color_values[static_cast<std::size_t>(id)]
                ));
            }
            const double table_value = m_color_values[static_cast<std::size_t>(id)];
            if ((table_value < 0.0) || (table_value > static_cast<double>(c_color_index_count - 1))) {
                notes.drop(key, fmt::format(
                    "color value {} is outside sdf_render's color_index range 0 - {}; it is clamped there",
                    table_value, c_color_index_count - 1
                ));
            }
        }
        if (!parameters.is_object()) {
            return;
        }
        for (const auto& [key, value] : parameters.items()) {
            if ((key != "seed") && !color_keys.contains(key)) {
                notes.add(fmt::format("parameter '{}' is not a parameter of erhe's {}; dropped", key, descriptor.name));
            }
        }
    }

    void convert_geometry_parameters(
        const Mm_node&                            node,
        const Geometry_map&                       map,
        const erhe::sdf::Sdf_function_descriptor& descriptor,
        const Note_sink&                          notes,
        nlohmann::json&                           out
    )
    {
        nlohmann::json parameters = node.json->value("parameters", nlohmann::json::object());
        if (!parameters.is_object()) {
            notes.drop("parameters", "'parameters' is not an object; Material Maker's defaults are used");
            parameters = nlohmann::json::object();
        }
        // erhe's defaults are not the .mmg's: a parameter the node does not store takes the .mmg value.
        for (const Material_maker_added_value& entry : map.defaults) {
            const std::string key{entry.parameter};
            if (!parameters.contains(key)) {
                parameters[key] = entry.value;
            }
        }
        std::vector<std::string> targets;
        for (const auto& [mm_key, value] : parameters.items()) {
            if (mm_key == "seed") {
                continue;
            }
            targets.clear();
            bool dropped = false;
            for (const Material_maker_parameter_rename& rename : map.renames) {
                if (rename.from != mm_key) {
                    continue;
                }
                if (rename.to.empty()) {
                    dropped = true;
                } else {
                    targets.push_back(std::string{rename.to});
                }
            }
            if (dropped) {
                notes.add(fmt::format("parameter '{}' has no counterpart on erhe's {}; dropped", mm_key, descriptor.name));
                continue;
            }
            if (targets.empty()) {
                targets.push_back(mm_key);
            }
            for (const std::string& target : targets) {
                convert_sdf_value(descriptor, mm_key, target, value, notes, out);
            }
        }
        for (const Material_maker_added_value& entry : map.added) {
            const std::string key{entry.parameter};
            convert_sdf_value(descriptor, key, key, nlohmann::json(entry.value), notes, out);
        }
        if (descriptor.find_parameter("seed").has_value()) {
            out["seed"] = geometry_seed(*node.json);
        }
    }

    // The value in the JSON form of Sdf_function_node::write_parameters(); erhe clamps a loaded value into the
    // descriptor's range, so a value outside it is reported.
    static void convert_sdf_value(
        const erhe::sdf::Sdf_function_descriptor& descriptor,
        const std::string&                        mm_key,
        const std::string&                        erhe_key,
        const nlohmann::json&                     value,
        const Note_sink&                          notes,
        nlohmann::json&                           out
    )
    {
        using erhe::sdf::Sdf_parameter_type;
        const std::optional<std::size_t> index = descriptor.find_parameter(erhe_key);
        if (!index.has_value()) {
            notes.add(fmt::format("parameter '{}' is not a parameter of erhe's {}; dropped", mm_key, descriptor.name));
            return;
        }
        const erhe::sdf::Sdf_parameter_descriptor& parameter = descriptor.parameters[index.value()];
        const std::optional<double> number = as_number(value);
        if (!number.has_value()) {
            if (value.is_string()) {
                notes.drop_expression(mm_key, value.get<std::string>(), "erhe::sdf parameters take no expression");
            } else {
                notes.drop(mm_key, fmt::format("parameter '{}' value {} is not a finite number; erhe's default is kept", mm_key, format_value(value)));
            }
            return;
        }
        const double v = number.value();
        switch (parameter.type) {
            case Sdf_parameter_type::float_type:
            case Sdf_parameter_type::int_type: {
                const double low     = static_cast<double>(parameter.min_value);
                const double high    = static_cast<double>(parameter.max_value);
                const bool   integer = (parameter.type == Sdf_parameter_type::int_type);
                const double clamped = std::clamp(integer ? std::round(v) : v, low, high);
                if (clamped != v) {
                    notes.drop(mm_key, fmt::format("parameter '{}' value {} is outside erhe's {} - {}{}; imported as {}", mm_key, v, low, high, integer ? " (an integer)" : "", clamped));
                }
                if (integer) {
                    out[erhe_key] = static_cast<int>(clamped);
                } else {
                    out[erhe_key] = static_cast<float>(clamped);
                }
                return;
            }
            case Sdf_parameter_type::enum_type: {
                if ((v < 0.0) || (v >= static_cast<double>(parameter.enum_labels.size())) || (std::floor(v) != v)) {
                    notes.drop(mm_key, fmt::format("parameter '{}' enum index {} is not among erhe's {} values; erhe's default is kept", mm_key, v, parameter.enum_labels.size()));
                    return;
                }
                out[erhe_key] = static_cast<int>(v);
                return;
            }
            case Sdf_parameter_type::bool_type: {
                out[erhe_key] = (v != 0.0);
                return;
            }
            default: {
                notes.drop(mm_key, fmt::format("parameter '{}' is of a kind the importer has no form for; erhe's default is kept", mm_key));
                return;
            }
        }
    }

    // The geometry copy of a 2D profile, made once per profile node (D18).
    [[nodiscard]] auto profile_copy(const std::size_t producer) -> std::optional<std::size_t>
    {
        const std::map<std::size_t, std::size_t>::const_iterator found = m_profile_copies.find(producer);
        if (found != m_profile_copies.end()) {
            return found->second;
        }
        const Mm_node& node = m_mm_nodes[producer];
        const Profile_type* profile = find_profile_type(node.mm_type);
        const erhe::sdf::Sdf_function_descriptor* descriptor = (profile != nullptr) ? erhe::sdf::find_sdf_function_descriptor(profile->erhe_type) : nullptr;
        if (descriptor == nullptr) {
            return std::nullopt;
        }
        const Note_sink notes{.report = report(), .node = node.name, .mm_type = node.mm_type, .erhe_type = descriptor->name};
        nlohmann::json parameters = nlohmann::json::object();
        convert_geometry_parameters(node, Geometry_map{.erhe_type = profile->erhe_type, .defaults = profile->defaults}, *descriptor, notes, parameters);
        const std::size_t index = add_geo_node(descriptor->name, *node.json, 0.0, descriptor->inputs.size());
        m_geo_nodes[index].parameters = std::move(parameters);
        m_profile_copies.emplace(producer, index);
        return index;
    }

    class Geo_end
    {
    public:
        std::size_t node{0};
        std::size_t slot{0};
    };

    [[nodiscard]] auto geometry_sink(const Mm_node& node, const int port) const -> std::optional<Geo_end>
    {
        if (node.geometry_nodes.empty() || (port < 0)) {
            return std::nullopt;
        }
        if (node.sdf_render) {
            return (port == 0) ? std::optional<Geo_end>{Geo_end{.node = node.geometry_nodes[0], .slot = 0}} : std::nullopt;
        }
        if (is_generic_color(node)) {
            return (static_cast<std::size_t>(port) < node.geometry_nodes.size()) ? std::optional<Geo_end>{Geo_end{.node = node.geometry_nodes[port], .slot = 0}} : std::nullopt;
        }
        int slot = port;
        for (const Material_maker_input_map& input : node.row->inputs) {
            if (input.from == port) {
                slot = input.to;
            }
        }
        const std::size_t geo = node.geometry_nodes[0];
        if ((slot < 0) || (static_cast<std::size_t>(slot) >= m_geo_nodes[geo].function_inputs)) {
            return std::nullopt;
        }
        return Geo_end{.node = geo, .slot = static_cast<std::size_t>(slot)};
    }

    [[nodiscard]] auto geometry_source(const Mm_node& node, const int port) const -> std::optional<Geo_end>
    {
        if ((node.kind != Mm_node_kind::geometry) || node.geometry_nodes.empty() || (port < 0)) {
            return std::nullopt;
        }
        if (is_generic_color(node)) {
            return (static_cast<std::size_t>(port) < node.geometry_nodes.size()) ? std::optional<Geo_end>{Geo_end{.node = node.geometry_nodes[port], .slot = 0}} : std::nullopt;
        }
        return (port == 0) ? std::optional<Geo_end>{Geo_end{.node = node.geometry_nodes[0], .slot = 0}} : std::nullopt;
    }

    // The links into geometry nodes and sdf_render, set aside by convert_links().
    void convert_geometry_links()
    {
        for (const std::size_t connection_index : m_geometry_connections) {
            const Material_maker_connection& connection = m_connections[connection_index];
            const Mm_node& to   = *find_mm_node(connection.to);
            const Mm_node& from = *find_mm_node(connection.from);
            if (from.kind == Mm_node_kind::dropped) {
                leave_out_link(connection, Material_maker_link_reason::dangling, fmt::format("'{}' is a {} node, which has no outputs", from.name, from.mm_type));
                continue;
            }
            const std::optional<Geo_end> sink = geometry_sink(to, connection.to_port);
            if (!sink.has_value()) {
                leave_out_link(connection, Material_maker_link_reason::dangling, fmt::format("'{}' ({}) has no 3D SDF input {} in erhe", to.name, to.mm_type, connection.to_port));
                continue;
            }
            if ((from.kind == Mm_node_kind::reroute) && !from.bypassed) {
                leave_out_link(connection, Material_maker_link_reason::incompatible, fmt::format("the reroute '{}' carries a texture value into a 3D SDF input", from.name));
                continue;
            }
            const std::optional<Producer> producer = resolve_producer(connection);
            if (!producer.has_value()) {
                continue; // an unlinked reroute: the input reads its default, as in Material Maker
            }
            const Mm_node& source_node = m_mm_nodes[producer->node];
            if (source_node.kind == Mm_node_kind::left_out) {
                report().left_out[source_node.left_out_index].lost_inputs.push_back(fmt::format("{}:{}", connection.to, connection.to_port));
                continue;
            }
            std::optional<Geo_end> source = geometry_source(source_node, producer->port);
            const bool profile_link =
                !to.sdf_render && (to.kind == Mm_node_kind::geometry) && is_profile_consumer(to.row->erhe_type) && (sink->slot == 0) &&
                (producer->port == 0) && (find_profile_type(source_node.mm_type) != nullptr) &&
                ((source_node.kind == Mm_node_kind::typed) || (source_node.kind == Mm_node_kind::profile));
            if (profile_link) {
                const std::optional<std::size_t> copy = profile_copy(producer->node);
                if (copy.has_value()) {
                    source = Geo_end{.node = copy.value(), .slot = 0};
                }
            }
            if (!source.has_value()) {
                leave_out_link(
                    connection,
                    (source_node.kind == Mm_node_kind::geometry) ? Material_maker_link_reason::dangling : Material_maker_link_reason::incompatible,
                    (source_node.kind == Mm_node_kind::geometry)
                        ? fmt::format("'{}' ({}) has no output {}", source_node.name, source_node.mm_type, producer->port)
                        : fmt::format("output {} of '{}' ({}) is a texture value, not a 3D SDF", producer->port, source_node.name, source_node.mm_type)
                );
                continue;
            }
            m_geo_pending.push_back(Pending_link{
                .source_node = source->node, .source_slot = source->slot, .sink_node = sink->node, .sink_slot = sink->slot, .connection = connection_index
            });
        }
        const std::vector<bool> dropped = find_cycle_links(m_geo_nodes.size(), m_geo_pending);
        std::vector<Pending_link> kept;
        kept.reserve(m_geo_pending.size());
        for (std::size_t i = 0; i < m_geo_pending.size(); ++i) {
            if (dropped[i]) {
                leave_out_link(m_connections[m_geo_pending[i].connection], Material_maker_link_reason::cycle, "the link closes a cycle");
                continue;
            }
            kept.push_back(m_geo_pending[i]);
        }
        m_geo_pending = std::move(kept);
    }

    void write_geometry_graph()
    {
        if (m_geo_nodes.empty()) {
            return;
        }
        nlohmann::json nodes = nlohmann::json::array();
        for (const Geo_node& node : m_geo_nodes) {
            nodes.push_back({{"type", node.type}, {"parameters", node.parameters}, {"x", node.x}, {"y", node.y}});
        }
        nlohmann::json links = nlohmann::json::array();
        for (const Pending_link& link : m_geo_pending) {
            links.push_back({{"source_node", link.source_node}, {"source_slot", link.source_slot}, {"sink_node", link.sink_node}, {"sink_slot", link.sink_slot}});
        }
        report().geometry_node_count = nodes.size();
        report().geometry_link_count = links.size();
        m_result.geometry_graph = nlohmann::json{{"version", 1}, {"nodes", std::move(nodes)}, {"links", std::move(links)}};
    }

    void convert_material(Mm_node& node)
    {
        const nlohmann::json& json = *node.json;
        const std::string& name = node.name;
        const Note_sink notes{report(), name};
        node.kind           = Mm_node_kind::material;
        node.material_unlit = (node.mm_type == "material_unlit");
        node.erhe_index     = add_out_node("material_output", json, 0.0);
        Out_node& out = m_out_nodes[node.erhe_index];
        out.inputs.assign(std::begin(c_material_output_pins), std::end(c_material_output_pins));
        if (!m_options.name.empty()) {
            out.parameters["name"] = m_options.name;
        }
        if (!m_options.material_name.empty()) {
            if (m_material_bound) {
                notes.add(fmt::format("not bound to the Material '{}'; the graph's first material node drives it", m_options.material_name));
            } else {
                out.parameters["material"] = m_options.material_name;
                out.parameters["assign"]   = true;
                m_material_bound           = true;
            }
        }
        const nlohmann::json parameters = json.value("parameters", nlohmann::json::object());
        if (!parameters.is_object()) {
            notes.add("'parameters' is not an object; erhe's defaults are kept");
            return;
        }
        if (node.material_unlit) {
            notes.add("material_unlit: its color is imported as the base color of a lit material");
            if (parameters.contains("blend") && (as_number(parameters["blend"]).value_or(0.0) != 0.0)) {
                notes.add("material_unlit: the blend mode is not imported");
            }
            return;
        }
        if (parameters.contains("size")) {
            const std::optional<double> exponent = as_number(parameters["size"]);
            if (exponent.has_value()) {
                const int e    = static_cast<int>(std::clamp(exponent.value(), 0.0, 30.0));
                const int size = std::clamp(1 << e, c_material_min_size, c_material_max_size);
                if (size != (1 << e)) {
                    notes.add(fmt::format("size {} is outside erhe's {} - {}, imported as {}", 1 << e, c_material_min_size, c_material_max_size, size));
                }
                out.parameters["size"] = size;
            } else {
                notes.add(fmt::format("size {} is not a size exponent; erhe's default is kept", format_value(parameters["size"])));
            }
        }
        if (parameters.contains("albedo_color")) {
            const std::optional<nlohmann::json> color = color_json(parameters["albedo_color"]);
            if (!color.has_value() || (color.value() != nlohmann::json::array({1.0, 1.0, 1.0, 1.0}))) {
                notes.add(fmt::format("albedo_color {} is not imported; erhe's material_output has no color factor", format_value(parameters["albedo_color"])));
            }
        }
        for (const Material_factor& factor : c_material_factors) {
            if (!parameters.contains(factor.name)) {
                continue;
            }
            const std::optional<double> value = as_number(parameters[factor.name]);
            if (!value.has_value() || (value.value() != factor.default_value)) {
                notes.add(fmt::format("{} {} is not imported; erhe's material_output has no such factor", factor.name, format_value(parameters[factor.name])));
            }
        }
        if (parameters.contains("flags_transparent") && (parameters["flags_transparent"] == true)) {
            notes.add("flags_transparent is not imported; erhe's material_output has no opacity");
        }
    }

    void convert_buffer(Mm_node& node)
    {
        const nlohmann::json& json = *node.json;
        const Note_sink notes{report(), node.name};
        nlohmann::json parameters = json.value("parameters", nlohmann::json::object());
        if (!parameters.is_object()) {
            notes.add("'parameters' is not an object; Material Maker's defaults are used");
            parameters = nlohmann::json::object();
        }
        // gen_buffer.gd: version 2 buffers create mipmaps by default (mmg_convert.py target_options()).
        nlohmann::json options = target_options(parameters, (material_maker_number(json, "version", 0.0) == 2.0) ? Mipmap_default::on : Mipmap_default::off, notes);
        options["pause"] = false;

        node.kind       = Mm_node_kind::buffer;
        node.erhe_index = add_out_node("buffer", json, 0.0);
        add_target_routes(node, node.erhe_index, Target_node::buffer);
        Out_node& out = m_out_nodes[node.erhe_index];
        out.parameters = std::move(options);
        // Texture_buffer_node: one input and one output pin per f, rgb, rgba.
        out.inputs  = {Value_type::grayscale, Value_type::rgb, Value_type::rgba};
        out.outputs = {Value_type::grayscale, Value_type::rgb, Value_type::rgba};
    }

    // A kept graph's remote reaches a buffer's or zone's options through these routes (G2).
    void add_target_routes(const Mm_node& node, const std::size_t out_node, const Target_node target)
    {
        if (m_group == nullptr) {
            return;
        }
        const auto add = [&](const char* mm_key, const char* erhe_key, const Route_form form) {
            m_routes[std::make_pair(node.name, std::string{mm_key})].push_back(Parameter_route{.out_node = out_node, .erhe_key = erhe_key, .mm_key = mm_key, .form = form});
        };
        add("size",   "size",   Route_form::target_size);
        add("f32",    "format", Route_form::target_format);
        add("filter", "filter", Route_form::target_filter);
        add("mipmap", "mipmap", Route_form::target_bool);
        if (target == Target_node::zone) {
            add("iterations", "iterations", Route_form::target_int);
            add("shrink",     "shrink",     Route_form::target_bool);
        }
    }

    // The size, format, filter and mipmap of a Material Maker buffer (gen_buffer.gd): size 2^9 when absent, 16-bit unless f32.
    [[nodiscard]] static auto target_options(const nlohmann::json& parameters, const Mipmap_default mipmap_default, const Note_sink& notes) -> nlohmann::json
    {
        const double exponent = std::clamp(as_number(parameters.value("size", nlohmann::json(9))).value_or(9.0), 0.0, 30.0);
        const int    size     = 1 << static_cast<int>(exponent);
        const int    clamped  = std::clamp(size, c_buffer_min_size, c_buffer_max_size);
        if (clamped != size) {
            notes.add(fmt::format("size {} is outside erhe's target sizes {} - {}, imported as {}", size, c_buffer_min_size, c_buffer_max_size, clamped));
        }
        const bool f32    = as_number(parameters.value("f32",    nlohmann::json(false))).value_or(0.0) != 0.0;
        const bool filter = as_number(parameters.value("filter", nlohmann::json(true))).value_or(1.0) != 0.0;
        const bool mipmap = as_number(parameters.value("mipmap", nlohmann::json(mipmap_default == Mipmap_default::on))).value_or(0.0) != 0.0;
        nlohmann::json options = nlohmann::json::object();
        options["size"]   = clamped;
        options["format"] = f32 ? "float32" : "float16";
        options["filter"] = filter ? "linear" : "nearest";
        options["mipmap"] = mipmap;
        return options;
    }

    // The value of a formula read once, as gen_base.gd calculate_float_parameter() reads one: the named values of the
    // enclosing graphs substituted, then evaluated. Nullopt with the reason for any other name ($rnd, $seed, a group parameter).
    [[nodiscard]] auto evaluate_constant_formula(const Mm_node& node, const std::string& text, std::string& out_error) const -> std::optional<double>
    {
        const Material_maker_flat_node& flat_node = m_flat.nodes[static_cast<std::size_t>(&node - m_mm_nodes.data())];
        const Material_maker_variable_text variable = [&](const std::string& name, std::string& out_name_error) -> std::optional<std::string> {
            const Formula_name resolved = resolve_formula_name(flat_node, name);
            if (resolved.kind == Formula_name_kind::value) {
                return material_maker_formula_number(resolved.value);
            }
            out_name_error = (resolved.kind == Formula_name_kind::group_parameter)
                ? fmt::format("it reads the group parameter '{}', whose value differs per group node", resolved.group_name)
                : fmt::format("it reads ${}, which names no value of the enclosing graph", name);
            return std::nullopt;
        };
        std::string error;
        const std::string translated = translate_material_maker_formula(text, variable, error);
        if (translated.empty()) {
            out_error = error;
            return std::nullopt;
        }
        const std::unique_ptr<erhe::property::Expression> expression = erhe::property::Expression::compile(translated, erhe::property::Property_type::floating, error);
        const std::optional<erhe::property::Property_value> value = expression ? expression->evaluate(nullptr) : std::nullopt;
        if (!value.has_value() || !std::holds_alternative<float>(value.value()) || !std::isfinite(std::get<float>(value.value()))) {
            out_error = fmt::format("its translation '{}' does not evaluate", translated);
            return std::nullopt;
        }
        return static_cast<double>(std::get<float>(value.value()));
    }

    // iterate_buffer as an iteration zone, as mmg_convert.py convert_iterate().
    void convert_iterate(Mm_node& node)
    {
        const nlohmann::json& json = *node.json;
        const Note_sink notes{report(), node.name};
        nlohmann::json parameters = json.value("parameters", nlohmann::json::object());
        if (!parameters.is_object()) {
            notes.add("'parameters' is not an object; Material Maker's defaults are used");
            parameters = nlohmann::json::object();
        }
        if (as_number(parameters.value("autostop", nlohmann::json(false))).value_or(0.0) != 0.0) {
            notes.add("autostop is not imported; the zone runs every iteration");
        }
        // Unsigned: read_zone() of texture_iterate_node.cpp takes only an unsigned zone.
        const std::size_t zone = 1 + static_cast<std::size_t>(std::count_if(m_out_nodes.begin(), m_out_nodes.end(), [](const Out_node& out) { return out.type == "iterate_begin"; }));
        const nlohmann::json options = target_options(parameters, Mipmap_default::off, notes);
        const nlohmann::json iterations_value = parameters.value("iterations", nlohmann::json(5));
        double iterations_number = as_number(iterations_value).value_or(5.0);
        if (is_formula(iterations_value)) {
            std::string error;
            const std::optional<double> evaluated = evaluate_constant_formula(node, iterations_value.get<std::string>(), error);
            if (evaluated.has_value()) {
                iterations_number = evaluated.value();
                notes.add(fmt::format("iterations takes the value {} of its expression {}", iterations_number, format_value(iterations_value)));
            } else {
                notes.drop_expression("iterations", iterations_value.get<std::string>(), error);
            }
        }
        const int iterations = clamped_int(iterations_number, -1000000, 1000000);
        if ((iterations < 1) || (iterations > 50)) {
            notes.add(fmt::format("iterations {} is outside erhe's 1 - 50; erhe runs the nearest count", iterations));
        }

        node.kind          = Mm_node_kind::iterate;
        node.iterate_begin = add_out_node("iterate_begin", json, 0.0);
        m_out_nodes[node.iterate_begin].parameters["zone"] = zone;
        m_out_nodes[node.iterate_begin].outputs = {Value_type::rgba};
        node.erhe_index = add_out_node("iterate_end", json, 80.0);
        add_target_routes(node, node.erhe_index, Target_node::zone);
        Out_node& end = m_out_nodes[node.erhe_index];
        end.parameters["zone"]       = zone;
        end.parameters["size"]       = options["size"];
        end.parameters["iterations"] = iterations;
        end.parameters["shrink"]     = as_number(parameters.value("shrink", nlohmann::json(false))).value_or(0.0) != 0.0;
        end.parameters["format"]     = options["format"];
        end.parameters["filter"]     = options["filter"];
        end.parameters["mipmap"]     = options["mipmap"];
        end.inputs  = {Value_type::rgba, Value_type::rgba}; // init, loop
        end.outputs = {Value_type::rgba};
    }

    [[nodiscard]] auto find_mm_node_index(const std::string& name) const -> std::optional<std::size_t>
    {
        const std::map<std::string, std::size_t>::const_iterator i = m_by_name.find(name);
        return (i == m_by_name.end()) ? std::nullopt : std::optional<std::size_t>{i->second};
    }

    // The chain of a reroute. Each reroute is walked once over all calls: the result is kept for every reroute on the way.
    [[nodiscard]] auto reroute_chain(const std::size_t reroute) -> const Reroute_chain&
    {
        enum class Visit : unsigned char { unvisited, on_path, done };
        if (m_chains.size() != m_mm_nodes.size()) {
            m_chains.assign(m_mm_nodes.size(), Reroute_chain{});
            m_chain_visits.assign(m_mm_nodes.size(), static_cast<unsigned char>(Visit::unvisited));
        }
        std::vector<std::pair<std::size_t, bool>>& path = m_chain_path; // reroute, whether it reads a reroute's nonzero output
        path.clear();
        std::size_t   current = reroute;
        Reroute_chain tail{};
        for (;;) {
            const Visit visit = static_cast<Visit>(m_chain_visits[current]);
            if (visit == Visit::done) {
                tail = m_chains[current];
                break;
            }
            if (visit == Visit::on_path) {
                // Every reroute of the ring reads each port of the ring.
                tail = Reroute_chain{.end = Chain_end::cycle};
                const std::vector<std::pair<std::size_t, bool>>::const_iterator ring = std::find_if(
                    path.begin(), path.end(), [current](const std::pair<std::size_t, bool>& entry) { return entry.first == current; }
                );
                tail.nonzero_port = std::any_of(ring, path.cend(), [](const std::pair<std::size_t, bool>& entry) { return entry.second; });
                break;
            }
            m_chain_visits[current] = static_cast<unsigned char>(Visit::on_path);
            path.emplace_back(current, false);
            const std::map<std::pair<std::string, int>, std::size_t>::const_iterator i = m_incoming.find(std::make_pair(m_mm_nodes[current].name, 0));
            if (i == m_incoming.end()) {
                break;
            }
            const Material_maker_connection& connection = m_connections[i->second];
            const std::optional<std::size_t> producer = find_mm_node_index(connection.from);
            if (!producer.has_value()) {
                break;
            }
            if (m_mm_nodes[producer.value()].kind != Mm_node_kind::reroute) {
                tail = Reroute_chain{.end = Chain_end::node, .node = producer.value(), .port = connection.from_port};
                break;
            }
            path.back().second = (connection.from_port != 0);
            current = producer.value();
        }
        bool nonzero_port = tail.nonzero_port;
        for (std::vector<std::pair<std::size_t, bool>>::const_reverse_iterator i = path.crbegin(); i != path.crend(); ++i) {
            nonzero_port = nonzero_port || i->second;
            Reroute_chain chain = tail;
            chain.nonzero_port = nonzero_port;
            m_chains[i->first]       = chain;
            m_chain_visits[i->first] = static_cast<unsigned char>(Visit::done);
        }
        return m_chains[reroute];
    }

    // The type a connection's producer outputs, through reroutes; nullopt when not known yet.
    [[nodiscard]] auto producer_type(const Material_maker_connection& connection) -> std::optional<Value_type>
    {
        const std::optional<std::size_t> producer_index = find_mm_node_index(connection.from);
        if (!producer_index.has_value()) {
            return std::nullopt;
        }
        std::size_t producer = producer_index.value();
        int         port     = connection.from_port;
        if (m_mm_nodes[producer].kind == Mm_node_kind::reroute) {
            const Reroute_chain& chain = reroute_chain(producer);
            if (chain.end != Chain_end::node) {
                return std::nullopt;
            }
            producer = chain.node;
            port     = chain.port;
        }
        const Port_end end = output_end(m_mm_nodes[producer], port);
        if (end.status != Port_status::ok) {
            return std::nullopt;
        }
        return m_out_nodes[end.node].outputs[end.slot];
    }

    void convert_switches()
    {
        for (Mm_node& node : m_mm_nodes) {
            if (node.kind == Mm_node_kind::switch_node) {
                convert_switch(node);
            }
        }
    }

    // gen_switch.gd: input c * outputs + o feeds output o when source is c. One erhe switch per output, all with the
    // one source, as mmg_convert.py convert_switch().
    void convert_switch(Mm_node& node)
    {
        const nlohmann::json& json = *node.json;
        const Note_sink notes{.report = report(), .node = node.name, .mm_type = node.mm_type, .erhe_type = "switch"};
        nlohmann::json parameters = json.value("parameters", nlohmann::json::object());
        if (!parameters.is_object()) {
            notes.add("'parameters' is not an object; Material Maker's defaults are used");
            parameters = nlohmann::json::object();
        }
        const std::optional<double> outputs = as_number(parameters.value("outputs", nlohmann::json(2)));
        const std::optional<double> choices = as_number(parameters.value("choices", nlohmann::json(2)));
        const std::optional<double> source  = as_number(parameters.value("source",  nlohmann::json(0)));
        const bool valid =
            outputs.has_value() && choices.has_value() &&
            (outputs.value() >= 1.0) && (outputs.value() <= 16.0) && (std::floor(outputs.value()) == outputs.value()) &&
            (choices.value() >= 1.0) && (std::floor(choices.value()) == choices.value());
        if (!valid) {
            leave_out(node, Material_maker_left_out_reason::malformed, "'outputs' or 'choices' is not a count");
            return;
        }
        if (choices.value() > 4.0) {
            leave_out(node, Material_maker_left_out_reason::switch_arity, fmt::format("{} choices (erhe's switch has 4)", choices.value()));
            return;
        }
        node.switch_outputs = static_cast<int>(outputs.value());
        node.switch_choices = static_cast<int>(choices.value());
        const bool source_valid = source.has_value() && (source.value() >= 0.0) && (source.value() < 4.0) && (std::floor(source.value()) == source.value());
        if (!source_valid) {
            notes.drop("source", fmt::format("source {} is not one of erhe's 4 switch inputs; erhe's default is kept", format_value(parameters.value("source", nlohmann::json{}))));
        }
        std::vector<std::size_t> feeding; // the connections into the inputs of one output, in file order
        for (int output = 0; output < node.switch_outputs; ++output) {
            feeding.clear();
            for (int choice = 0; choice < node.switch_choices; ++choice) {
                const std::map<std::pair<std::string, int>, std::size_t>::const_iterator i = m_incoming.find(std::make_pair(node.name, (choice * node.switch_outputs) + output));
                if (i != m_incoming.end()) {
                    feeding.push_back(i->second);
                }
            }
            std::sort(feeding.begin(), feeding.end());
            std::optional<Value_type> type;
            for (const std::size_t connection : feeding) {
                type = producer_type(m_connections[connection]);
                if (type.has_value()) {
                    break;
                }
            }
            if (type.has_value() && !is_slot0(type.value())) {
                notes.add(fmt::format("output {} carries {}, which erhe's switch has no form for; it is left out", output, erhe::texgen::value_type_name(type.value())));
                node.switch_nodes.push_back(std::nullopt);
                continue;
            }
            const char* erhe_type =
                !type.has_value()                     ? "switch" :
                (type.value() == Value_type::grayscale) ? "switch_grayscale" :
                (type.value() == Value_type::rgb)       ? "switch_rgb" : "switch";
            const Node_descriptor* descriptor = get_texture_node_descriptor(erhe_type);
            const std::size_t index = add_out_node(erhe_type, json, 80.0 * output);
            Out_node& out = m_out_nodes[index];
            if (source_valid) {
                out.parameters["source"] = static_cast<int>(source.value());
            }
            const Erhe_type pins = descriptor_type(*descriptor);
            out.inputs  = pins.inputs;
            out.outputs = pins.outputs;
            node.switch_nodes.push_back(index);
            if (m_group != nullptr) {
                Parameter_route route{.out_node = index, .erhe_key = "source", .mm_key = "source"};
                if (const Parameter_descriptor* parameter = pins.find_descriptor_parameter("source"); parameter != nullptr) {
                    route.descriptor_parameter = *parameter;
                }
                m_routes[std::make_pair(node.name, std::string{"source"})].push_back(std::move(route));
            }
        }
    }

    // D9: the node's shader_model becomes a descriptor the graph owns; the node then imports as any descriptor node.
    // The name is a hash of the source, so one model has one name in every graph and a paste between graphs merges.
    void convert_inline_shader(Mm_node& node)
    {
        // G9: an inline shader's formulas go into its GLSL; the node then is of the descriptor mm_expr_<hash>.
        const nlohmann::json mm_parameters = node.json->value("parameters", nlohmann::json::object());
        const bool has_formula = mm_parameters.is_object() && std::any_of(mm_parameters.begin(), mm_parameters.end(), [](const nlohmann::json& value) { return is_formula(value); });
        if (has_formula && (*node.json)["shader_model"].is_object()) {
            std::string error;
            std::optional<Glsl_formulas> glsl = move_formulas_into_glsl(node, nullptr, (*node.json)["shader_model"], mm_parameters, error);
            std::shared_ptr<const Embedded_descriptor> shared;
            if (glsl.has_value()) {
                nlohmann::json shader_node = nlohmann::json::object();
                shader_node["shader_model"] = glsl->model;
                nlohmann::json parameters = mm_parameters;
                for (const std::string& key : glsl->taken) {
                    parameters.erase(key);
                }
                shader_node["parameters"] = parameters;
                shared = add_formula_descriptor(shader_node, error);
                if (shared) {
                    // The node converts from the model and parameters its descriptor holds.
                    Material_maker_flat_node& flat_node = m_flat.nodes[static_cast<std::size_t>(&node - m_mm_nodes.data())];
                    flat_node.json["shader_model"] = glsl->model;
                    flat_node.json["parameters"]   = std::move(parameters);
                    convert_typed(node, shared.get(), nullptr, &glsl->added);
                    return;
                }
            }
            m_formula_errors[&node] = error;
        }
        const Embedded_descriptor_result probe = make_embedded_descriptor("mm_inline", *node.json);
        if (!probe.embedded) {
            leave_out(node, Material_maker_left_out_reason::inline_shader, std::string{probe.refusal});
            return;
        }
        const std::string source = probe.embedded->source.dump();
        const std::string hash   = erhe::hash::Xxh3_128_hasher::hash(std::as_bytes(std::span{source.data(), source.size()})).to_hex();
        const std::string name   = "mm_inline_" + hash.substr(0, 16);
        const Embedded_descriptor_result made = make_embedded_descriptor(name, *node.json);
        if (!made.embedded) {
            leave_out(node, Material_maker_left_out_reason::inline_shader, std::string{made.refusal});
            return;
        }
        // An identical shader model shares the entry of the first node that had it.
        std::string refusal;
        const std::shared_ptr<const Embedded_descriptor> shared = m_shared.descriptors.add(made.embedded, refusal);
        if (!shared) {
            leave_out(node, Material_maker_left_out_reason::inline_shader, std::move(refusal));
            return;
        }
        convert_typed(node, shared.get());
    }

    // group: a kept inline graph, a node of that embedded group.
    // added: the float parameters move_formulas_into_glsl() gave the node's descriptor.
    void convert_typed(Mm_node& node, const Embedded_descriptor* embedded = nullptr, const Import_group* group = nullptr, const std::vector<Added_parameter>* added = nullptr)
    {
        const nlohmann::json& json = *node.json;

        const double generic_size = material_maker_number(json, "generic_size", 1.0);
        if ((generic_size < 1.0) || (std::floor(generic_size) != generic_size)) {
            leave_out(node, Material_maker_left_out_reason::malformed, fmt::format("generic_size {} is not a port count", generic_size));
            return;
        }

        const Material_maker_type_row* row = ((embedded != nullptr) || (group != nullptr)) ? nullptr : find_material_maker_type_row(node.mm_type);
        std::vector<Added_parameter> registered_added;
        if ((row != nullptr) && (row->graph == Material_maker_graph::geometry)) {
            leave_out(node, Material_maker_left_out_reason::three_d, "3D node");
            return;
        }
        std::string erhe_name = (group != nullptr) ? group->name : (embedded != nullptr) ? embedded->name : ((row != nullptr) ? std::string{row->erhe_type} : node.mm_type);
        if ((embedded == nullptr) && (group == nullptr) && (row == nullptr)) {
            // The identity map is only safe onto an erhe node ported from the .mmg of the same name (D8).
            if (const Material_maker_ported_type* ported = find_material_maker_ported_type(erhe_name); ported != nullptr) {
                leave_out(
                    node, Material_maker_left_out_reason::unported,
                    fmt::format("erhe's {} is ported from {}.mmg, and the type map has no row for {}.mmg", erhe_name, ported->source_mmg, node.mm_type)
                );
                return;
            }
        }
        const Note_sink notes{.report = report(), .node = node.name, .mm_type = node.mm_type, .erhe_type = erhe_name};
        std::string type_error;
        std::optional<Erhe_type> type =
            (group != nullptr)    ? std::optional<Erhe_type>{group->type} :
            (embedded != nullptr) ? std::optional<Erhe_type>{descriptor_type(embedded->descriptor)} :
                                    find_erhe_type(erhe_name, type_error);
        if (!type.has_value()) {
            leave_out(
                node, Material_maker_left_out_reason::unported,
                type_error.empty() ? fmt::format("erhe has no node type '{}'", erhe_name) : fmt::format("library group '{}': {}", erhe_name, type_error)
            );
            return;
        }
        // D21: generic_size is the arity of the erhe node; its pins and parameters are the template's expansion.
        std::optional<Node_descriptor> expansion; // owns type->descriptor above arity 1 of an embedded descriptor
        std::size_t                    arity = 1;
        if (generic_size > 1.0) {
            std::size_t max_arity = 1;
            if (embedded != nullptr) {
                if (embedded->generic_template.has_value()) {
                    max_arity = texture_node_max_arity(embedded->generic_template.value());
                }
            } else if (const Texture_node_generic_info* generic_info = get_texture_node_generic_info(erhe_name); generic_info != nullptr) {
                max_arity = generic_info->get_max_arity();
            }
            if (max_arity == 1) {
                leave_out(node, Material_maker_left_out_reason::unported, fmt::format("generic_size {} (erhe's {} has no generic ports)", generic_size, erhe_name));
                return;
            }
            if (generic_size > static_cast<double>(max_arity)) {
                leave_out(node, Material_maker_left_out_reason::generic_arity, fmt::format("generic_size {} (erhe's {} takes up to {})", generic_size, erhe_name, max_arity));
                return;
            }
            arity = static_cast<std::size_t>(generic_size);
            if (embedded != nullptr) {
                expansion = erhe::texgen::expand_generic(embedded->generic_template.value(), arity);
                type      = descriptor_type(expansion.value());
            } else {
                type = descriptor_type(get_texture_node_generic_info(erhe_name)->above_arity_1[arity - 2]);
            }
        }

        nlohmann::json parameters = nlohmann::json::object();
        nlohmann::json mm_parameters = json.value("parameters", nlohmann::json::object());
        // G9: a formula with $uv or $time stays GLSL, so a registered node holding one becomes an embedded descriptor.
        std::shared_ptr<const Embedded_descriptor> formula_descriptor;
        if ((embedded == nullptr) && (group == nullptr) && (type->descriptor != nullptr) && mm_parameters.is_object()) {
            bool per_pixel = false;
            for (const auto& [mm_key, mm_value] : mm_parameters.items()) {
                const std::string           erhe_key  = renamed_key(row, mm_key);
                const Parameter_descriptor* parameter = erhe_key.empty() ? nullptr : type->find_descriptor_parameter(erhe_key);
                per_pixel = per_pixel || (
                    is_formula(mm_value) && reads_uv_or_time(mm_value.get<std::string>()) && (parameter != nullptr) &&
                    (parameter->kind == Parameter_kind::float_parameter) && !is_value_mapped(row, mm_key)
                );
            }
            if (per_pixel) {
                std::string error;
                const nlohmann::json model = make_shader_model_json(*type->descriptor, error);
                std::optional<Glsl_formulas> glsl = model.is_object() ? move_formulas_into_glsl(node, row, model, mm_parameters, error) : std::nullopt;
                if (glsl.has_value()) {
                    formula_descriptor = add_formula_descriptor(nlohmann::json{{"shader_model", glsl->model}}, error);
                }
                if (formula_descriptor) {
                    for (const std::string& key : glsl->taken) {
                        mm_parameters.erase(key);
                    }
                    registered_added = std::move(glsl->added);
                    added     = &registered_added;
                    embedded  = formula_descriptor.get();
                    erhe_name = embedded->name;
                    type      = descriptor_type(embedded->descriptor);
                    arity     = 1;
                    expansion.reset();
                } else {
                    m_formula_errors[&node] = error;
                }
            }
        }
        if (!mm_parameters.is_object()) {
            notes.drop("parameters", "'parameters' is not an object; erhe's defaults are kept");
        } else {
            const std::size_t out_index = m_out_nodes.size(); // add_out_node() below
            for (const auto& [mm_key, mm_value] : mm_parameters.items()) {
                convert_parameter(node, row, type.value(), mm_key, mm_value, parameters, out_index);
            }
            if (added != nullptr) {
                Material_maker_flat_node& flat_node = m_flat.nodes[static_cast<std::size_t>(&node - m_mm_nodes.data())];
                for (const Added_parameter& parameter : *added) {
                    if (!parameter.group_name.empty()) {
                        flat_node.group_references[parameter.name] = parameter.group_name;
                    }
                    convert_parameter(node, nullptr, type.value(), parameter.name, nlohmann::json(parameter.value), parameters, out_index);
                }
            }
        }
        if (row != nullptr) {
            for (const Material_maker_added_value& added : row->added) {
                const std::string key{added.parameter};
                convert_erhe_parameter(type.value(), key, key, nlohmann::json(added.value), notes, parameters);
            }
            if (row->fidelity == Material_maker_fidelity::approximate) {
                report().approximate.push_back(Material_maker_approximate_node{
                    .name = node.name, .mm_type = node.mm_type, .erhe_type = erhe_name, .reason = std::string{row->reason}
                });
            }
        }
        if ((type->descriptor != nullptr) && type->descriptor->uses_seed()) {
            parameters["seed"] = material_maker_own_seed(json);
        }
        if (arity > 1) {
            parameters["arity"] = arity;
        }

        node.kind       = Mm_node_kind::typed;
        node.row        = row;
        node.erhe_index = add_out_node(erhe_name, json, 0.0);
        m_out_nodes[node.erhe_index].parameters = std::move(parameters);
        m_out_nodes[node.erhe_index].inputs     = type->inputs;
        m_out_nodes[node.erhe_index].outputs    = type->outputs;

        // An old output erhe has as a chain: the newer node's slot feeds an inserted node (D8).
        if (row != nullptr) {
            for (const Material_maker_output_map& output : row->outputs) {
                if (output.inserted_type.empty() || !is_output_read(node.name, output.from)) {
                    continue;
                }
                const Node_descriptor* inserted = get_texture_node_descriptor(output.inserted_type);
                if (inserted == nullptr) {
                    notes.add(fmt::format("the inserted node type '{}' does not exist; output {} is not reached", output.inserted_type, output.from));
                    continue;
                }
                const std::size_t index = add_out_node(std::string{output.inserted_type}, json, 80.0);
                Out_node& out = m_out_nodes[index];
                const Erhe_type inserted_type = descriptor_type(*inserted);
                out.inputs  = inserted_type.inputs;
                out.outputs = inserted_type.outputs;
                if (inserted->uses_seed()) {
                    out.parameters["seed"] = material_maker_own_seed(json);
                }
                for (const Material_maker_added_value& value : output.inserted_values) {
                    const std::string key{value.parameter};
                    convert_erhe_parameter(inserted_type, key, key, nlohmann::json(value.value), notes, out.parameters);
                }
                m_pending.push_back(Pending_link{
                    .source_node = node.erhe_index, .source_slot = static_cast<std::size_t>(output.slot),
                    .sink_node = index, .sink_slot = static_cast<std::size_t>(output.inserted_input),
                    .owner = static_cast<std::size_t>(&node - m_mm_nodes.data())
                });
                node.inserted.push_back(Inserted_port{.from = output.from, .node = index, .slot = static_cast<std::size_t>(output.inserted_output)});
            }
        }
    }

    // Runs in read_nodes(), before read_connections() takes m_flat.connections.
    [[nodiscard]] auto is_output_read(const std::string& name, const int port) const -> bool
    {
        return std::any_of(m_flat.connections.begin(), m_flat.connections.end(), [&](const Material_maker_connection& connection) {
            return (connection.from == name) && (connection.from_port == port);
        });
    }

    // --- Parameter formulas (doc/plans/material_maker_import_groups.md G9) ---

    // What a $<name> of a formula reads in the node's enclosing graphs: a value that is itself "$<name>" names one a
    // level up, as when flattened; in the kept graph being converted a named parameter is the group's parameter.
    [[nodiscard]] auto resolve_formula_name(const Material_maker_flat_node& flat_node, const std::string& name) const -> Formula_name
    {
        const Material_maker_name_scope* scope   = flat_node.scope.get();
        std::string                      current = name;
        while (scope != nullptr) {
            if (scope->converted_group && (m_group != nullptr) && (find_named(current) != nullptr)) {
                return Formula_name{.kind = Formula_name_kind::group_parameter, .value = 0.0, .group_name = current};
            }
            const std::map<std::string, nlohmann::json>::const_iterator i = scope->named_values.find(current);
            if (i == scope->named_values.end()) {
                break;
            }
            if (const std::optional<double> number = as_number(i->second); number.has_value()) {
                return Formula_name{.kind = Formula_name_kind::value, .value = number.value(), .group_name = {}};
            }
            current = material_maker_named_reference(i->second);
            if (current.empty()) {
                break;
            }
            scope = scope->parent.get();
        }
        return Formula_name{};
    }

    // The erhe parameter a Material Maker parameter lands on (its first rename); empty when the row drops it.
    [[nodiscard]] static auto renamed_key(const Material_maker_type_row* row, const std::string& mm_key) -> std::string
    {
        if (row != nullptr) {
            for (const Material_maker_parameter_rename& rename : row->parameters) {
                if (rename.from == mm_key) {
                    return std::string{rename.to};
                }
            }
        }
        return mm_key;
    }

    [[nodiscard]] static auto is_value_mapped(const Material_maker_type_row* row, const std::string& mm_key) -> bool
    {
        if (row == nullptr) {
            return false;
        }
        return
            std::any_of(row->values.begin(), row->values.end(), [&mm_key](const Material_maker_value_map& map) { return map.parameter == mm_key; }) ||
            std::any_of(row->float_values.begin(), row->float_values.end(), [&mm_key](const Material_maker_float_map& map) { return map.parameter == mm_key; });
    }

    // The node's effective seed as GLSL holds it: a float uniform.
    [[nodiscard]] static auto formula_seed(const Mm_node& node) -> double
    {
        return static_cast<double>(static_cast<float>(material_maker_number(*node.json, "seed", 0.0)));
    }

    // G9: the formulas of a model's float parameters go into its GLSL as (<formula>) at each use of the parameter, with
    // $rnd as gen_shader.gd rewrites it; a $<name> of an enclosing graph becomes a float parameter <name>.
    [[nodiscard]] auto move_formulas_into_glsl(
        const Mm_node&                 node,
        const Material_maker_type_row* row,
        nlohmann::json                 model,
        const nlohmann::json&          mm_parameters,
        std::string&                   out_error
    ) const -> std::optional<Glsl_formulas>
    {
        const Material_maker_flat_node& flat_node = m_flat.nodes[static_cast<std::size_t>(&node - m_mm_nodes.data())];
        if (!model.contains("parameters") || !model["parameters"].is_array()) {
            model["parameters"] = nlohmann::json::array();
        }
        nlohmann::json& model_parameters = model["parameters"];
        std::set<std::string> model_names;
        for (const char* key : {"inputs", "parameters"}) {
            if (model.contains(key) && model[key].is_array()) {
                for (const nlohmann::json& item : model[key]) {
                    model_names.insert(material_maker_string(item, "name", ""));
                }
            }
        }
        // The GLSL texts of the model, made strings.
        std::vector<nlohmann::json*> slots;
        for (const char* key : {"code", "instance"}) {
            if (model.contains(key)) {
                slots.push_back(&model[key]);
            }
        }
        for (const char* list : {"inputs", "outputs", "parameters"}) {
            if (!model.contains(list) || !model[list].is_array()) {
                continue;
            }
            for (nlohmann::json& item : model[list]) {
                if (!item.is_object()) {
                    continue;
                }
                if (std::string_view{list} == "inputs") {
                    if (item.contains("default")) {
                        slots.push_back(&item["default"]);
                    }
                } else if (std::string_view{list} == "outputs") {
                    for (const char* type : {"f", "rgb", "rgba", "sdf2d", "fill"}) {
                        if (item.contains(type)) {
                            slots.push_back(&item[type]);
                        }
                    }
                } else if (item.contains("values") && item["values"].is_array()) {
                    for (nlohmann::json& value : item["values"]) {
                        if (value.is_object() && value.contains("value")) {
                            slots.push_back(&value["value"]);
                        }
                    }
                }
            }
        }
        std::vector<std::string> texts(slots.size());
        for (std::size_t i = 0; i < slots.size(); ++i) {
            if (!model_text(*slots[i], texts[i])) {
                out_error = "the shader model has a text that is no string";
                return std::nullopt;
            }
        }

        Glsl_formulas result;
        std::vector<std::pair<std::string, std::string>> replacements; // model parameter -> its formula
        for (const auto& [mm_key, value] : mm_parameters.items()) {
            if (!is_formula(value) || is_value_mapped(row, mm_key)) {
                continue;
            }
            const std::string erhe_key = renamed_key(row, mm_key);
            const std::optional<std::size_t> float_index = float_parameter_index(model_parameters, erhe_key);
            if (erhe_key.empty() || !float_index.has_value()) {
                continue;
            }
            std::string text = material_maker_replace_rnd(value.get<std::string>(), 17 * static_cast<int>(float_index.value()));
            if (text.find_first_not_of(" \t\r\n") == std::string::npos) {
                continue; // Material Maker's GLSL breaks only where the parameter is used; the report lists it
            }
            for (const Material_maker_variable_use& use : material_maker_variables(text)) {
                if (is_composer_variable(use.name)) {
                    continue;
                }
                const std::string own = renamed_key(row, use.name);
                if (!own.empty() && model_names.contains(own)) {
                    if (own != use.name) {
                        text = replace_material_maker_variable(text, use.name, "$" + own);
                    }
                    continue;
                }
                if (use.call) {
                    out_error = fmt::format("the formula of '{}' calls ${}(, which is no input", mm_key, use.name);
                    return std::nullopt;
                }
                const Formula_name name = resolve_formula_name(flat_node, use.name);
                if (name.kind == Formula_name_kind::unresolved) {
                    out_error = fmt::format("the formula of '{}' reads ${}, which names no parameter", mm_key, use.name);
                    return std::nullopt;
                }
                const bool held = std::any_of(result.added.begin(), result.added.end(), [&use](const Added_parameter& added) { return added.name == use.name; });
                if (!held) {
                    const Named_widget* named = (name.kind == Formula_name_kind::group_parameter) ? find_named(name.group_name) : nullptr;
                    result.added.push_back(Added_parameter{
                        .name       = use.name,
                        .value      = (named != nullptr) ? named->default_value.get<double>() : name.value,
                        .group_name = name.group_name
                    });
                }
            }
            replacements.emplace_back(erhe_key, text);
            result.taken.push_back(mm_key);
        }
        if (replacements.empty()) {
            out_error = "no formula of a float parameter";
            return std::nullopt;
        }
        // A formula may read another parameter whose formula moves in too: substitute until none is left.
        for (std::size_t pass = 0; pass <= replacements.size(); ++pass) {
            bool changed = false;
            for (std::string& text : texts) {
                for (const auto& [parameter, formula] : replacements) {
                    std::string replaced = replace_material_maker_variable(text, parameter, "(" + formula + ")");
                    // Formulas reading each other may double the text per pass; stop at the descriptor's GLSL limit.
                    if (replaced.size() > embedded_descriptor_max_glsl_bytes) {
                        out_error = fmt::format("the formulas substituted into the GLSL exceed {} bytes", embedded_descriptor_max_glsl_bytes);
                        return std::nullopt;
                    }
                    if (replaced != text) {
                        text    = std::move(replaced);
                        changed = true;
                    }
                }
            }
            if (!changed) {
                break;
            }
            if (pass == replacements.size()) {
                out_error = "the formulas read each other in a cycle";
                return std::nullopt;
            }
        }
        for (std::size_t i = 0; i < slots.size(); ++i) {
            *slots[i] = texts[i];
        }
        nlohmann::json kept_parameters = nlohmann::json::array();
        for (nlohmann::json& parameter : model_parameters) {
            const std::string name = material_maker_string(parameter, "name", "");
            const bool taken = std::any_of(replacements.begin(), replacements.end(), [&name](const std::pair<std::string, std::string>& entry) { return entry.first == name; });
            if (!taken) {
                kept_parameters.push_back(std::move(parameter));
            }
        }
        for (const Added_parameter& added : result.added) {
            kept_parameters.push_back({
                {"name", added.name}, {"label", added.name}, {"type", "float"}, {"default", added.value},
                {"min", std::min(0.0, added.value)}, {"max", std::max(1.0, added.value)}, {"step", 0.01}
            });
        }
        model["parameters"] = std::move(kept_parameters);
        result.model = std::move(model);
        return result;
    }

    // The embedded descriptor mm_expr_<hash> of a shader node whose model holds formulas.
    [[nodiscard]] auto add_formula_descriptor(const nlohmann::json& shader_node, std::string& out_error) -> std::shared_ptr<const Embedded_descriptor>
    {
        const Embedded_descriptor_result probe = make_embedded_descriptor("mm_expr", shader_node);
        if (!probe.embedded) {
            out_error = probe.refusal;
            return {};
        }
        const std::string source = probe.embedded->source.dump();
        const std::string hash   = erhe::hash::Xxh3_128_hasher::hash(std::as_bytes(std::span{source.data(), source.size()})).to_hex();
        const Embedded_descriptor_result made = make_embedded_descriptor("mm_expr_" + hash.substr(0, 16), shader_node);
        if (!made.embedded) {
            out_error = made.refusal;
            return {};
        }
        std::shared_ptr<const Embedded_descriptor> shared = m_shared.descriptors.add(made.embedded, out_error);
        return shared;
    }

    // A formula as an erhe::property expression of parameter erhe_key (G9), and its value at import.
    [[nodiscard]] auto translate_formula(
        const Mm_node&                 node,
        const Material_maker_type_row* row,
        const Erhe_type&               type,
        const std::string&             erhe_key,
        const std::string&             text,
        std::string&                   out_expression,
        std::optional<float>&          out_value,
        std::string&                   out_error
    ) const -> bool
    {
        if (reads_uv_or_time(text)) {
            out_error = fmt::format("it reads $uv or $time, which vary per pixel or frame, and erhe's {} cannot take it into GLSL{}", type.name, m_formula_errors.contains(&node) ? (": " + m_formula_errors.at(&node)) : std::string{});
            return false;
        }
        const Material_maker_flat_node& flat_node = m_flat.nodes[static_cast<std::size_t>(&node - m_mm_nodes.data())];
        const std::optional<std::size_t> float_index = float_parameter_index(*type.descriptor, erhe_key);
        const std::string replaced = material_maker_replace_rnd(text, 17 * static_cast<int>(float_index.value_or(0)));
        const bool seeded = type.descriptor->uses_seed();
        const nlohmann::json mm_parameters = node.json->value("parameters", nlohmann::json::object());
        // references: the expression; values: the same formula with every reference read now, for the saved value.
        for (const bool references : {true, false}) {
            const Material_maker_variable_text variable = [&](const std::string& name, std::string& out_name_error) -> std::optional<std::string> {
                if (name == "seed") {
                    return (references && seeded) ? std::string{"{seed}"} : material_maker_formula_number(formula_seed(node));
                }
                const std::string own = renamed_key(row, name);
                const Parameter_descriptor* own_parameter = own.empty() ? nullptr : type.find_descriptor_parameter(own);
                if (own_parameter != nullptr) {
                    if ((own_parameter->kind != Parameter_kind::float_parameter) || is_value_mapped(row, name)) {
                        out_name_error = fmt::format("it reads ${}, which is no float property of erhe's {}", name, type.name);
                        return std::nullopt;
                    }
                    if (own == erhe_key) {
                        out_name_error = "it reads its own parameter";
                        return std::nullopt;
                    }
                    if (references) {
                        return fmt::format("{{{}}}", own);
                    }
                    const nlohmann::json own_value = mm_parameters.value(name, nlohmann::json{});
                    return material_maker_formula_number(as_number(own_value).value_or(static_cast<double>(own_parameter->default_float)));
                }
                const Formula_name resolved = resolve_formula_name(flat_node, name);
                if (resolved.kind == Formula_name_kind::value) {
                    return material_maker_formula_number(resolved.value);
                }
                if (resolved.kind == Formula_name_kind::group_parameter) {
                    if (references) {
                        return fmt::format("{{../{}}}", resolved.group_name);
                    }
                    return material_maker_formula_number(find_named(resolved.group_name)->default_value.get<double>());
                }
                out_name_error = fmt::format("it reads ${}, which names no parameter", name);
                return std::nullopt;
            };
            std::string error;
            const std::string translated = translate_material_maker_formula(replaced, variable, error);
            if (translated.empty()) {
                out_error = error;
                return false;
            }
            std::unique_ptr<erhe::property::Expression> expression = erhe::property::Expression::compile(translated, erhe::property::Property_type::floating, error);
            if (!expression) {
                out_error = fmt::format("its translation '{}' does not compile: {}", translated, error);
                return false;
            }
            if (references) {
                out_expression = translated;
                continue;
            }
            const std::optional<erhe::property::Property_value> value = expression->evaluate(nullptr);
            if (value.has_value() && std::holds_alternative<float>(value.value()) && std::isfinite(std::get<float>(value.value()))) {
                out_value = std::get<float>(value.value());
            }
        }
        return true;
    }

    // A formula on a parameter (G9): an expression of a descriptor node's float parameter, or the value an embedded
    // group's parameter takes; otherwise an approximate entry naming the formula.
    void convert_formula(
        const Mm_node&                 node,
        const Material_maker_type_row* row,
        const Erhe_type&               type,
        const std::string&             mm_key,
        const std::string&             erhe_key,
        const std::string&             text,
        const Note_sink&               notes,
        nlohmann::json&                parameters
    )
    {
        if (const Group_parameter_record* record = type.find_group_parameter(erhe_key); record != nullptr) {
            if (!m_shared.group_index.contains(type.name)) {
                notes.drop_expression(mm_key, text, fmt::format("a parameter of the library group {} takes no expression", type.name));
                return;
            }
            // A group parameter is no property: a formula of constants and enclosing values takes its value.
            const Material_maker_flat_node& flat_node = m_flat.nodes[static_cast<std::size_t>(&node - m_mm_nodes.data())];
            const Material_maker_variable_text variable = [&](const std::string& name, std::string& out_name_error) -> std::optional<std::string> {
                const Formula_name resolved = resolve_formula_name(flat_node, name);
                if (resolved.kind == Formula_name_kind::value) {
                    return material_maker_formula_number(resolved.value);
                }
                out_name_error = (resolved.kind == Formula_name_kind::group_parameter)
                    ? fmt::format("it reads the group parameter '{}', and a group node's parameter takes no expression", resolved.group_name)
                    : fmt::format("it reads ${}, which names no value of the enclosing graph", name);
                return std::nullopt;
            };
            std::string error;
            const std::string translated = reads_uv_or_time(text) ? std::string{} : translate_material_maker_formula(material_maker_replace_rnd(text, 0), variable, error);
            if (translated.empty()) {
                notes.drop_expression(mm_key, text, error.empty() ? std::string{"it reads $uv or $time, and a group node's parameter takes no expression"} : error);
                return;
            }
            std::unique_ptr<erhe::property::Expression> expression = erhe::property::Expression::compile(translated, erhe::property::Property_type::floating, error);
            const std::optional<erhe::property::Property_value> value = expression ? expression->evaluate(nullptr) : std::nullopt;
            if (!value.has_value() || !std::holds_alternative<float>(value.value())) {
                notes.drop_expression(mm_key, text, fmt::format("its translation '{}' does not evaluate", translated));
                return;
            }
            std::optional<nlohmann::json> converted = convert_group_value(*record, nlohmann::json(std::get<float>(value.value())), mm_key, notes);
            if (converted.has_value()) {
                parameters[erhe_key] = std::move(converted.value());
                notes.add(fmt::format("parameter '{}' takes the value {} of its expression {}", mm_key, std::get<float>(value.value()), format_value(nlohmann::json(text))));
            }
            return;
        }
        // Material Maker reads a formula for a float parameter only; any other value converts as it does.
        const Parameter_descriptor* parameter = type.find_descriptor_parameter(erhe_key);
        if ((parameter == nullptr) || (parameter->kind != Parameter_kind::float_parameter)) {
            convert_parameter_target(row, type, mm_key, erhe_key, nlohmann::json(text), notes, parameters);
            return;
        }
        if (is_value_mapped(row, mm_key)) {
            notes.drop_expression(mm_key, text, fmt::format("erhe's {}.{} takes the value through a value map", type.name, erhe_key));
            return;
        }
        if (m_shared.descriptors.find(type.name)) {
            const std::map<const Mm_node*, std::string>::const_iterator error = m_formula_errors.find(&node);
            notes.drop_expression(mm_key, text, fmt::format("an inline shader takes its formulas into its GLSL{}", (error != m_formula_errors.end()) ? (", which failed: " + error->second) : std::string{}));
            return;
        }
        std::string          expression;
        std::optional<float> value;
        std::string          error;
        if (!translate_formula(node, row, type, erhe_key, text, expression, value, error)) {
            notes.drop_expression(mm_key, text, error);
            return;
        }
        if (value.has_value()) {
            parameters[erhe_key] = value.value();
        }
        parameters[std::string{texture_expressions_key}][erhe_key] = expression;
    }

    void convert_parameter(
        const Mm_node&                 node,
        const Material_maker_type_row* row,
        const Erhe_type&               type,
        const std::string&             mm_key,
        const nlohmann::json&          mm_value_in,
        nlohmann::json&                parameters,
        const std::size_t              out_index
    )
    {
        const Note_sink notes{.report = report(), .node = node.name, .mm_type = node.mm_type, .erhe_type = type.name};
        if (mm_key == "seed") {
            if (type.find_group_parameter("seed") != nullptr) {
                // The node's seed comes from Material Maker's seed keys; a group parameter of that name has no counterpart.
                notes.drop(mm_key, "parameter 'seed' of the group is not imported; erhe's group parameter takes its default");
            }
            return;
        }
        // Every rename entry of the old name is a target; none means the name is unchanged.
        std::vector<std::string> erhe_keys;
        if (row != nullptr) {
            for (const Material_maker_parameter_rename& rename : row->parameters) {
                if (rename.from != mm_key) {
                    continue;
                }
                if (rename.to.empty()) {
                    notes.add(fmt::format("parameter '{}' has no counterpart on erhe's {}; dropped", mm_key, type.name));
                    return;
                }
                erhe_keys.push_back(std::string{rename.to});
            }
        }
        if (erhe_keys.empty() && (row != nullptr)) {
            // The old node has no parameter of a renamed one's new name (normal_map: param0 is normal_map2's size).
            const bool renamed_to = std::any_of(row->parameters.begin(), row->parameters.end(), [&mm_key](const Material_maker_parameter_rename& rename) {
                return rename.to == mm_key;
            });
            if (renamed_to) {
                notes.add(fmt::format("parameter '{}' is not a parameter of Material Maker's {}; dropped", mm_key, node.mm_type));
                return;
            }
        }
        if (erhe_keys.empty()) {
            erhe_keys.push_back(mm_key);
        }
        const nlohmann::json& mm_value = mm_value_in; // "$name" values are resolved by flatten_material_maker_graph()
        const bool formula = is_formula(mm_value);
        if (m_group == nullptr) {
            for (const std::string& erhe_key : erhe_keys) {
                if (formula) {
                    convert_formula(node, row, type, mm_key, erhe_key, mm_value.get<std::string>(), notes, parameters);
                } else {
                    convert_parameter_target(row, type, mm_key, erhe_key, mm_value, notes, parameters);
                }
            }
            return;
        }
        // In a kept graph a "$name" of a named parameter is a target of the group's parameter, which writes it (G2);
        // the asset holds the parameter's default, so instances of one graph share it.
        const Material_maker_flat_node& flat_node = m_flat.nodes[static_cast<std::size_t>(&node - m_mm_nodes.data())];
        const std::map<std::string, std::string>::const_iterator reference = flat_node.group_references.find(mm_key);
        const Named_widget* named = (reference != flat_node.group_references.end()) ? find_named(reference->second) : nullptr;
        for (const std::string& erhe_key : erhe_keys) {
            Parameter_route route{.out_node = out_index, .erhe_key = erhe_key, .mm_key = mm_key, .row = row};
            if (const Parameter_descriptor* parameter = type.find_descriptor_parameter(erhe_key); parameter != nullptr) {
                route.descriptor_parameter = *parameter;
            } else if (const Group_parameter_record* record = type.find_group_parameter(erhe_key); record != nullptr) {
                route.group_parameter = *record;
            }
            if (row != nullptr) {
                const bool value_mapped =
                    std::any_of(row->values.begin(), row->values.end(), [&mm_key](const Material_maker_value_map& map) { return map.parameter == mm_key; }) ||
                    std::any_of(row->float_values.begin(), row->float_values.end(), [&mm_key](const Material_maker_float_map& map) { return map.parameter == mm_key; });
                route.plain = !value_mapped;
            }
            const bool target = (named != nullptr) && route.takes_float();
            if ((named != nullptr) && !target) {
                notes.add(fmt::format("parameter '{}' reads the group parameter '{}', which does not drive erhe's {}.{}; it keeps this instance's value", mm_key, named->name, type.name, erhe_key));
            }
            if (formula && !target) {
                convert_formula(node, row, type, mm_key, erhe_key, mm_value.get<std::string>(), notes, parameters);
            } else {
                convert_parameter_target(row, type, mm_key, erhe_key, target ? named->default_value : mm_value, notes, parameters);
            }
            if (target) {
                m_named_targets[named->name].push_back(Group_target{.node = out_index, .parameter = erhe_key});
            }
            m_routes[std::make_pair(node.name, mm_key)].push_back(std::move(route));
        }
    }

    // A value of a configuration converted as the parameter's own value is.
    [[nodiscard]] static auto convert_route_value(const Parameter_route& route, const nlohmann::json& value, const Note_sink& notes) -> std::optional<nlohmann::json>
    {
        const std::optional<double> number = as_number(value);
        switch (route.form) {
            case Route_form::target_size: {
                if (!number.has_value()) {
                    return std::nullopt;
                }
                return nlohmann::json(std::clamp(1 << std::clamp(static_cast<int>(number.value()), 0, 30), c_buffer_min_size, c_buffer_max_size));
            }
            case Route_form::target_format: return number.has_value() ? std::optional<nlohmann::json>{(number.value() != 0.0) ? "float32" : "float16"} : std::nullopt;
            case Route_form::target_filter: return number.has_value() ? std::optional<nlohmann::json>{(number.value() != 0.0) ? "linear" : "nearest"} : std::nullopt;
            case Route_form::target_bool:   return number.has_value() ? std::optional<nlohmann::json>{number.value() != 0.0} : std::nullopt;
            case Route_form::target_int:    return number.has_value() ? std::optional<nlohmann::json>{clamped_int(number.value(), -1000000, 1000000)} : std::nullopt;
            default: {
                break;
            }
        }
        nlohmann::json parameters = nlohmann::json::object();
        convert_route_target(
            route.row, notes.erhe_type,
            route.descriptor_parameter.has_value() ? &route.descriptor_parameter.value() : nullptr,
            route.group_parameter.has_value()      ? &route.group_parameter.value()      : nullptr,
            route.mm_key, route.erhe_key, value, notes, parameters
        );
        if (!parameters.contains(route.erhe_key)) {
            return std::nullopt;
        }
        return parameters[route.erhe_key];
    }

    static void convert_parameter_target(
        const Material_maker_type_row* row,
        const Erhe_type&               type,
        const std::string&             mm_key,
        const std::string&             erhe_key,
        const nlohmann::json&          mm_value,
        const Note_sink&               notes,
        nlohmann::json&                parameters
    )
    {
        convert_route_target(row, type.name, type.find_descriptor_parameter(erhe_key), type.find_group_parameter(erhe_key), mm_key, erhe_key, mm_value, notes, parameters);
    }

    static void convert_route_target(
        const Material_maker_type_row* row,
        const std::string&             type_name,
        const Parameter_descriptor*    descriptor_parameter,
        const Group_parameter_record*  group_parameter,
        const std::string&             mm_key,
        const std::string&             erhe_key,
        const nlohmann::json&          mm_value,
        const Note_sink&               notes,
        nlohmann::json&                parameters
    )
    {
        if (row != nullptr) {
            for (const Material_maker_value_map& value_map : row->values) {
                if (value_map.parameter != mm_key) {
                    continue;
                }
                const std::optional<double> number = as_number(mm_value);
                for (const Material_maker_value_entry& entry : value_map.entries) {
                    if (number.has_value() && (entry.from == number.value())) {
                        parameters[erhe_key] = entry.index;
                        return;
                    }
                }
                notes.drop(mm_key, fmt::format("parameter '{}' value {} has no counterpart on erhe's {}.{}; erhe's default is kept", mm_key, format_value(mm_value), type_name, erhe_key));
                return;
            }
            for (const Material_maker_float_map& float_map : row->float_values) {
                if (float_map.parameter != mm_key) {
                    continue;
                }
                const std::optional<double> number = as_number(mm_value);
                for (const Material_maker_float_entry& entry : float_map.entries) {
                    if (number.has_value() && (entry.from == number.value())) {
                        convert_leaf(type_name, descriptor_parameter, group_parameter, mm_key, erhe_key, nlohmann::json(entry.value), notes, parameters);
                        return;
                    }
                }
                notes.drop(mm_key, fmt::format("parameter '{}' value {} has no counterpart on erhe's {}.{}; erhe's default is kept", mm_key, format_value(mm_value), type_name, erhe_key));
                return;
            }
        }
        convert_leaf(type_name, descriptor_parameter, group_parameter, mm_key, erhe_key, mm_value, notes, parameters);
    }

    static void convert_erhe_parameter(
        const Erhe_type&      type,
        const std::string&    mm_key,
        const std::string&    erhe_key,
        const nlohmann::json& value,
        const Note_sink&      notes,
        nlohmann::json&       parameters
    )
    {
        convert_leaf(type.name, type.find_descriptor_parameter(erhe_key), type.find_group_parameter(erhe_key), mm_key, erhe_key, value, notes, parameters);
    }

    static void convert_leaf(
        const std::string&            type_name,
        const Parameter_descriptor*   descriptor_parameter,
        const Group_parameter_record* group_parameter,
        const std::string&            mm_key,
        const std::string&            erhe_key,
        const nlohmann::json&         value,
        const Note_sink&              notes,
        nlohmann::json&               parameters
    )
    {
        std::optional<nlohmann::json> converted;
        if (descriptor_parameter != nullptr) {
            converted = convert_descriptor_value(*descriptor_parameter, value, mm_key, notes);
        } else if (group_parameter != nullptr) {
            converted = convert_group_value(*group_parameter, value, mm_key, notes);
        } else {
            // erhe's types have the parameters of their .mmg, so Material Maker ignores such a key too: a note, not a loss.
            notes.add(fmt::format("parameter '{}' is not a parameter of erhe's {}; dropped", mm_key, type_name));
            return;
        }
        if (converted.has_value()) {
            parameters[erhe_key] = std::move(converted.value());
        }
    }

    void read_connections()
    {
        m_connections = std::move(m_flat.connections);
        for (std::size_t i = 0; i < m_connections.size(); ++i) {
            m_incoming.emplace(std::make_pair(m_connections[i].to, m_connections[i].to_port), i); // the first one wins
        }
    }

    [[nodiscard]] auto find_mm_node(const std::string& name) -> Mm_node*
    {
        const std::map<std::string, std::size_t>::const_iterator i = m_by_name.find(name);
        return (i == m_by_name.end()) ? nullptr : &m_mm_nodes[i->second];
    }

    // The value type a reroute carries: the type of the first producer upstream that is not a reroute.
    [[nodiscard]] auto reroute_value_type(const std::size_t reroute) -> std::optional<Value_type>
    {
        const Reroute_chain& chain = reroute_chain(reroute);
        if (chain.end != Chain_end::node) {
            return std::nullopt;
        }
        const Port_end end = output_end(m_mm_nodes[chain.node], chain.port);
        if (end.status != Port_status::ok) {
            return std::nullopt;
        }
        return m_out_nodes[end.node].outputs[end.slot];
    }

    // erhe's reroute is rgba: a reroute that carries fill or sdf2d is replaced by direct links.
    void decide_reroutes()
    {
        for (std::size_t index = 0; index < m_mm_nodes.size(); ++index) {
            Mm_node& node = m_mm_nodes[index];
            if (node.kind != Mm_node_kind::reroute) {
                continue;
            }
            // A 3D SDF value through a reroute: its consumers in the geometry graph link to the producer.
            const Reroute_chain& chain = reroute_chain(index);
            if ((chain.end == Chain_end::node) && (m_mm_nodes[chain.node].row != nullptr) && (m_mm_nodes[chain.node].row->graph == Material_maker_graph::geometry)) {
                node.bypassed = true;
                continue;
            }
            const std::optional<Value_type> type = reroute_value_type(index);
            if (type.has_value() && !is_slot0(type.value())) {
                node.bypassed = true;
                continue;
            }
            const Node_descriptor* descriptor = get_texture_node_descriptor("reroute");
            node.erhe_index = add_out_node("reroute", *node.json, 0.0);
            m_out_nodes[node.erhe_index].inputs  = descriptor_type(*descriptor).inputs;
            m_out_nodes[node.erhe_index].outputs = descriptor_type(*descriptor).outputs;
        }
    }

    // The erhe end of an output port of a node that is not a bypassed reroute.
    [[nodiscard]] auto output_end(const Mm_node& node, const int port) const -> Port_end
    {
        switch (node.kind) {
            case Mm_node_kind::buffer: {
                return (port == 0) ? Port_end{.status = Port_status::ok, .node = node.erhe_index, .slot = 2} : Port_end{};
            }
            case Mm_node_kind::reroute: {
                return (port == 0) ? Port_end{.status = Port_status::ok, .node = node.erhe_index, .slot = 0} : Port_end{};
            }
            case Mm_node_kind::iterate: {
                return (port == 0) ? Port_end{.status = Port_status::ok, .node = node.erhe_index,    .slot = 0} :
                       (port == 1) ? Port_end{.status = Port_status::ok, .node = node.iterate_begin, .slot = 0} : Port_end{};
            }
            case Mm_node_kind::geometry:
            case Mm_node_kind::profile: {
                return Port_end{.status = Port_status::geometry};
            }
            case Mm_node_kind::switch_node: {
                if (static_cast<std::size_t>(port) >= node.switch_nodes.size()) {
                    return Port_end{};
                }
                const std::optional<std::size_t> index = node.switch_nodes[port];
                return index.has_value() ? Port_end{.status = Port_status::ok, .node = index.value(), .slot = 0} : Port_end{.status = Port_status::no_switch};
            }
            case Mm_node_kind::typed: {
                for (const Inserted_port& inserted : node.inserted) {
                    if (inserted.from == port) {
                        return Port_end{.status = Port_status::ok, .node = inserted.node, .slot = inserted.slot};
                    }
                }
                std::size_t slot = static_cast<std::size_t>(port);
                if ((node.row != nullptr) && (node.row->output_policy == Material_maker_output_policy::listed)) {
                    const std::span<const Material_maker_output_map>::iterator i = std::find_if(
                        node.row->outputs.begin(), node.row->outputs.end(),
                        [port](const Material_maker_output_map& output) { return output.from == port; }
                    );
                    if (i == node.row->outputs.end()) {
                        return Port_end{.status = Port_status::old_output};
                    }
                    slot = static_cast<std::size_t>(i->slot);
                }
                if (slot >= m_out_nodes[node.erhe_index].outputs.size()) {
                    return Port_end{};
                }
                return Port_end{.status = Port_status::ok, .node = node.erhe_index, .slot = slot};
            }
            default: {
                return Port_end{};
            }
        }
    }

    // The erhe source end of a connection's source, through bypassed reroutes. The reroutes of one chain share its
    // producer, so they are bypassed alike (decide_reroutes()).
    [[nodiscard]] auto source_end(const std::size_t from, const int port) -> Port_end
    {
        const Mm_node& node = m_mm_nodes[from];
        if ((node.kind != Mm_node_kind::reroute) || !node.bypassed) {
            if (node.kind == Mm_node_kind::left_out) {
                return Port_end{.status = Port_status::left_out, .left_out_index = node.left_out_index};
            }
            return output_end(node, port);
        }
        if (port != 0) {
            return Port_end{};
        }
        const Reroute_chain& chain = reroute_chain(from);
        if (chain.nonzero_port) {
            return Port_end{};
        }
        if (chain.end != Chain_end::node) {
            return Port_end{.status = Port_status::unlinked};
        }
        const Mm_node& producer = m_mm_nodes[chain.node];
        if (producer.kind == Mm_node_kind::left_out) {
            return Port_end{.status = Port_status::left_out, .left_out_index = producer.left_out_index};
        }
        return output_end(producer, chain.port);
    }

    [[nodiscard]] auto sink_end(const Mm_node& node, const int port) const -> Port_end
    {
        switch (node.kind) {
            case Mm_node_kind::buffer: {
                return (port == 0) ? Port_end{.status = Port_status::ok, .node = node.erhe_index, .slot = 2} : Port_end{};
            }
            case Mm_node_kind::reroute: {
                return (port == 0) ? Port_end{.status = Port_status::ok, .node = node.erhe_index, .slot = 0} : Port_end{};
            }
            case Mm_node_kind::iterate: {
                return (port <= 1) ? Port_end{.status = Port_status::ok, .node = node.erhe_index, .slot = static_cast<std::size_t>(port)} : Port_end{};
            }
            case Mm_node_kind::switch_node: {
                if ((node.switch_outputs == 0) || ((port / node.switch_outputs) >= node.switch_choices)) {
                    return Port_end{};
                }
                const std::optional<std::size_t> index = node.switch_nodes[static_cast<std::size_t>(port % node.switch_outputs)];
                if (!index.has_value()) {
                    return Port_end{.status = Port_status::no_switch};
                }
                return Port_end{.status = Port_status::ok, .node = index.value(), .slot = static_cast<std::size_t>(port / node.switch_outputs)};
            }
            case Mm_node_kind::material: {
                if (node.material_unlit) {
                    return (port == 0) ? Port_end{.status = Port_status::ok, .node = node.erhe_index, .slot = 0} : Port_end{};
                }
                if (static_cast<std::size_t>(port) >= std::size(c_material_inputs)) {
                    return Port_end{};
                }
                const int slot = c_material_inputs[port].slot;
                if (slot < 0) {
                    return Port_end{.status = Port_status::no_channel};
                }
                return Port_end{.status = Port_status::ok, .node = node.erhe_index, .slot = static_cast<std::size_t>(slot)};
            }
            case Mm_node_kind::typed: {
                std::size_t slot = static_cast<std::size_t>(port);
                if (node.row != nullptr) {
                    for (const Material_maker_input_map& input : node.row->inputs) {
                        if (input.from == port) {
                            slot = static_cast<std::size_t>(input.to);
                        }
                    }
                }
                if (slot >= m_out_nodes[node.erhe_index].inputs.size()) {
                    return Port_end{};
                }
                return Port_end{.status = Port_status::ok, .node = node.erhe_index, .slot = slot};
            }
            default: {
                return Port_end{};
            }
        }
    }

    void leave_out_link(const Material_maker_connection& connection, const Material_maker_link_reason reason, std::string&& detail)
    {
        report().left_out_links.push_back(Material_maker_left_out_link{
            .from = connection.from, .from_port = connection.from_port, .to = connection.to, .to_port = connection.to_port,
            .reason = reason, .detail = std::move(detail)
        });
    }

    void convert_links()
    {
        std::map<std::pair<std::size_t, std::size_t>, std::size_t> linked_sinks;
        for (std::size_t connection_index = 0; connection_index < m_connections.size(); ++connection_index) {
            const Material_maker_connection& connection = m_connections[connection_index];
            Mm_node* from = find_mm_node(connection.from);
            Mm_node* to   = find_mm_node(connection.to);
            if ((from == nullptr) || (to == nullptr)) {
                leave_out_link(connection, Material_maker_link_reason::dangling, fmt::format("no node '{}'", (from == nullptr) ? connection.from : connection.to));
                continue;
            }
            if ((to->kind == Mm_node_kind::left_out) || (to->kind == Mm_node_kind::dropped)) {
                continue; // lost with the node
            }
            if (const std::size_t first = m_incoming.at(std::make_pair(connection.to, connection.to_port)); first != connection_index) {
                const Material_maker_connection& kept = m_connections[first];
                if ((kept.from != connection.from) || (kept.from_port != connection.from_port)) {
                    leave_out_link(connection, Material_maker_link_reason::duplicate, "the input is already linked");
                }
                continue; // a repeat of the kept link carries nothing
            }
            if ((to->kind == Mm_node_kind::geometry) || to->sdf_render) {
                m_geometry_connections.push_back(connection_index); // convert_geometry_links()
                continue;
            }
            if ((to->kind == Mm_node_kind::reroute) && to->bypassed) {
                continue; // the reroute's consumers link to its producer
            }
            if (from->kind == Mm_node_kind::dropped) {
                leave_out_link(connection, Material_maker_link_reason::dangling, fmt::format("'{}' is a {} node, which has no outputs", from->name, from->mm_type));
                continue;
            }
            const Port_end sink = sink_end(*to, connection.to_port);
            if (sink.status == Port_status::no_channel) {
                report().notes.push_back(Material_maker_note{
                    .node = to->name,
                    .text = fmt::format("input {} is not imported; erhe's material_output has no such channel", c_material_inputs[connection.to_port].name)
                });
                continue;
            }
            if (sink.status == Port_status::no_switch) {
                leave_out_link(connection, Material_maker_link_reason::incompatible, fmt::format("the output of '{}' it feeds carries fill or sdf2d, which erhe's switch has no form for", to->name));
                continue;
            }
            if (sink.status != Port_status::ok) {
                leave_out_link(connection, Material_maker_link_reason::dangling, fmt::format("'{}' ({}) has no input {}", to->name, to->mm_type, connection.to_port));
                continue;
            }
            const Port_end source = source_end(find_mm_node_index(connection.from).value(), connection.from_port);
            if (source.status == Port_status::left_out) {
                report().left_out[source.left_out_index].lost_inputs.push_back(fmt::format("{}:{}", connection.to, connection.to_port));
                continue;
            }
            if (source.status == Port_status::unlinked) {
                continue; // an empty reroute: the consumer reads its default, as in Material Maker
            }
            if (source.status == Port_status::no_switch) {
                leave_out_link(connection, Material_maker_link_reason::incompatible, fmt::format("output {} of '{}' carries fill or sdf2d, which erhe's switch has no form for", connection.from_port, from->name));
                continue;
            }
            if (source.status == Port_status::geometry) {
                leave_out_link(connection, Material_maker_link_reason::incompatible, fmt::format("output {} of '{}' is a 3D SDF, which a texture node does not take", connection.from_port, from->name));
                continue;
            }
            if (source.status == Port_status::old_output) {
                leave_out_link(connection, Material_maker_link_reason::old_output, fmt::format("output {} of {} has no counterpart on erhe's {}", connection.from_port, from->mm_type, m_out_nodes[from->erhe_index].type));
                continue;
            }
            if (source.status != Port_status::ok) {
                leave_out_link(connection, Material_maker_link_reason::dangling, fmt::format("'{}' ({}) has no output {}", from->name, from->mm_type, connection.from_port));
                continue;
            }
            std::size_t sink_slot = sink.slot;
            if (to->kind == Mm_node_kind::buffer) {
                // The buffer's input pin follows the producer's type; fill and sdf2d go to rgba through a conversion.
                const Value_type source_type = m_out_nodes[source.node].outputs[source.slot];
                sink_slot = is_slot0(source_type) ? static_cast<std::size_t>(source_type) : 2;
            }
            const std::pair<std::size_t, std::size_t> sink_key{sink.node, sink_slot};
            if (linked_sinks.contains(sink_key)) {
                leave_out_link(connection, Material_maker_link_reason::duplicate, "the input is already linked");
                continue;
            }
            linked_sinks.emplace(sink_key, connection_index);
            m_pending.push_back(Pending_link{
                .source_node = source.node, .source_slot = source.slot, .sink_node = sink.node, .sink_slot = sink_slot, .connection = connection_index
            });
        }
        drop_cycles();
    }

    // A pending link that is not written: a file connection, or an inserted node's own link.
    void leave_out_pending(const Pending_link& link, const Material_maker_link_reason reason, std::string&& detail)
    {
        if (link.connection < m_connections.size()) {
            leave_out_link(m_connections[link.connection], reason, std::move(detail));
            return;
        }
        const Mm_node& owner = m_mm_nodes[link.owner];
        report().left_out_links.push_back(Material_maker_left_out_link{
            .from = owner.name, .from_port = static_cast<int>(link.source_slot), .to = m_out_nodes[link.sink_node].type, .to_port = static_cast<int>(link.sink_slot),
            .reason = reason, .detail = fmt::format("the link into the {} node inserted for {}: {}", m_out_nodes[link.sink_node].type, owner.name, detail)
        });
    }

    // Material Maker refuses cycles; a file that has one loses each link a depth-first walk finds closing one.
    [[nodiscard]] static auto find_cycle_links(const std::size_t count, const std::vector<Pending_link>& links) -> std::vector<bool>
    {
        enum class Mark : unsigned char { unvisited, on_stack, done };
        std::vector<std::vector<std::size_t>> successors(count); // link indices by source node, in file order
        for (std::size_t i = 0; i < links.size(); ++i) {
            successors[links[i].source_node].push_back(i);
        }
        std::vector<Mark>        marks(count, Mark::unvisited);
        std::vector<bool>        dropped(links.size(), false);
        std::vector<std::pair<std::size_t, std::size_t>> stack; // node, next successor
        for (std::size_t root = 0; root < count; ++root) {
            if (marks[root] != Mark::unvisited) {
                continue;
            }
            marks[root] = Mark::on_stack;
            stack.emplace_back(root, 0);
            while (!stack.empty()) {
                std::pair<std::size_t, std::size_t>& top = stack.back();
                if (top.second == successors[top.first].size()) {
                    marks[top.first] = Mark::done;
                    stack.pop_back();
                    continue;
                }
                const std::size_t link_index = successors[top.first][top.second++];
                const std::size_t sink       = links[link_index].sink_node;
                if (marks[sink] == Mark::on_stack) {
                    dropped[link_index] = true;
                } else if (marks[sink] == Mark::unvisited) {
                    marks[sink] = Mark::on_stack;
                    stack.emplace_back(sink, 0); // top is not used after this
                }
            }
        }
        return dropped;
    }

    void drop_cycles()
    {
        const std::vector<bool> dropped = find_cycle_links(m_out_nodes.size(), m_pending);
        std::vector<Pending_link> kept;
        kept.reserve(m_pending.size());
        for (std::size_t i = 0; i < m_pending.size(); ++i) {
            if (dropped[i]) {
                leave_out_pending(m_pending[i], Material_maker_link_reason::cycle, "the link closes a cycle");
                continue;
            }
            kept.push_back(m_pending[i]);
        }
        m_pending = std::move(kept);
    }

    // A link between a fill and a slot 0 pin gets fill_to_rgba or rgba_to_fill between them (D8).
    void write_link(const Pending_link& link, nlohmann::json& links)
    {
        const Value_type source_type = m_out_nodes[link.source_node].outputs[link.source_slot];
        const Value_type sink_type   = m_out_nodes[link.sink_node].inputs[link.sink_slot];
        const auto emit = [&links](const std::size_t source_node, const std::size_t source_slot, const std::size_t sink_node, const std::size_t sink_slot) {
            links.push_back({{"source_node", source_node}, {"source_slot", source_slot}, {"sink_node", sink_node}, {"sink_slot", sink_slot}});
        };
        if (erhe::texgen::is_link_compatible(source_type, sink_type)) {
            emit(link.source_node, link.source_slot, link.sink_node, link.sink_slot);
            return;
        }
        const char* converter_type = nullptr;
        if ((source_type == Value_type::fill) && is_slot0(sink_type)) {
            converter_type = "fill_to_rgba";
        } else if (is_slot0(source_type) && (sink_type == Value_type::fill)) {
            converter_type = "rgba_to_fill";
        }
        const Node_descriptor* converter = (converter_type != nullptr) ? get_texture_node_descriptor(converter_type) : nullptr;
        if (converter == nullptr) {
            leave_out_pending(
                link, Material_maker_link_reason::incompatible,
                fmt::format("{} output to {} input", erhe::texgen::value_type_name(source_type), erhe::texgen::value_type_name(sink_type))
            );
            return;
        }
        const Out_node& source = m_out_nodes[link.source_node];
        const Out_node& sink   = m_out_nodes[link.sink_node];
        Out_node node{.type = converter_type, .x = 0.5 * (source.x + sink.x), .y = 0.5 * (source.y + sink.y)};
        const Erhe_type type = descriptor_type(*converter);
        node.inputs  = type.inputs;
        node.outputs = type.outputs;
        m_out_nodes.push_back(std::move(node));
        const std::size_t index = m_out_nodes.size() - 1;
        emit(link.source_node, link.source_slot, index, 0);
        emit(index, 0, link.sink_node, link.sink_slot);
    }

    [[nodiscard]] auto write_nodes_and_links() -> nlohmann::json
    {
        nlohmann::json links = nlohmann::json::array();
        for (const Pending_link& link : m_pending) {
            write_link(link, links);
        }
        nlohmann::json nodes = nlohmann::json::array();
        for (const Out_node& node : m_out_nodes) {
            nodes.push_back({{"type", node.type}, {"parameters", node.parameters}, {"x", node.x}, {"y", node.y}});
        }
        return nlohmann::json{{"version", 1}, {"nodes", std::move(nodes)}, {"links", std::move(links)}};
    }

    void write_graph()
    {
        m_result.texture_graph = write_nodes_and_links();
        report().node_count = m_result.texture_graph["nodes"].size();
        report().link_count = m_result.texture_graph["links"].size();
        if (!m_shared.descriptors.get_entries().empty()) {
            nlohmann::json descriptors = nlohmann::json::array();
            for (const std::shared_ptr<const Embedded_descriptor>& embedded : m_shared.descriptors.get_entries()) {
                descriptors.push_back(embedded_descriptor_json(*embedded));
            }
            m_result.texture_graph["descriptors"] = std::move(descriptors);
        }
        // The entries the root's nodes use and those nest, in the order made; a retyped graph leaves its first asset unused.
        std::set<std::string>    used;
        std::vector<std::string> pending;
        for (const Out_node& node : m_out_nodes) {
            pending.push_back(node.type);
        }
        while (!pending.empty()) {
            const std::string type = std::move(pending.back());
            pending.pop_back();
            const std::map<std::string, std::size_t>::const_iterator group = m_shared.group_index.find(type);
            if ((group == m_shared.group_index.end()) || !used.insert(type).second) {
                continue;
            }
            for (const nlohmann::json& node : m_shared.groups[group->second].asset["nodes"]) {
                pending.push_back(node["type"].get<std::string>());
            }
        }
        if (!used.empty()) {
            nlohmann::json groups = nlohmann::json::array();
            for (const Import_group& group : m_shared.groups) {
                if (used.contains(group.name)) {
                    groups.push_back({{"name", group.name}, {"asset", group.asset}});
                }
            }
            m_result.texture_graph["groups"] = std::move(groups);
        }
        report().group_asset_count = used.size();
        if (!m_options.attribution.is_empty()) {
            m_result.texture_graph["attribution"] = m_options.attribution.to_json();
        }
        bool has_material = false;
        for (const Mm_node& node : m_mm_nodes) {
            has_material = has_material || (node.kind == Mm_node_kind::material);
        }
        if (!has_material) {
            report().notes.push_back(Material_maker_note{.text = "the graph has no material node; no material_output is imported"});
        }
    }

    const nlohmann::json&                                      m_root;
    const Material_maker_import_options&                       m_options;
    std::string                                                m_graph_mesh_name;
    Import_shared                                              m_own_shared;
    Import_shared&                                             m_shared;
    const Material_maker_inline_graph*                         m_group{nullptr};
    const std::vector<Value_type>*                             m_input_types{nullptr};
    std::vector<nlohmann::json>                                m_widgets;       // the converted graph's gen_parameters widgets
    nlohmann::json                                             m_remote_values = nlohmann::json::object(); // gen_parameters' own values
    std::vector<Named_widget>                                  m_named;
    std::map<std::string, std::vector<Group_target>>           m_named_targets; // named parameter -> the inner parameters reading "$name"
    std::map<std::pair<std::string, std::string>, std::vector<Parameter_route>> m_routes; // (node, Material Maker parameter) -> erhe parameters
    std::map<std::string, Parameter_route>                     m_first_targets; // linked_control -> its first target
    bool                                                       m_material_bound{false}; // a material_output node names options.material_name
    Material_maker_flat_graph                                  m_flat;
    Material_maker_import_result                               m_result;
    std::vector<Mm_node>                                       m_mm_nodes;
    std::map<std::string, std::size_t>                         m_by_name;
    std::vector<Material_maker_connection>                                    m_connections;
    std::map<std::pair<std::string, int>, std::size_t>         m_incoming;
    std::vector<Out_node>                                      m_out_nodes;
    std::vector<Pending_link>                                  m_pending;
    std::vector<Reroute_chain>                                 m_chains;       // by Mm_node index, filled by reroute_chain()
    std::vector<unsigned char>                                 m_chain_visits; // reroute_chain()'s Visit
    std::vector<std::pair<std::size_t, bool>>                  m_chain_path;
    std::set<std::string>                                      m_geometry_only_profiles; // D18
    std::vector<Geo_node>                                      m_geo_nodes;
    std::vector<Pending_link>                                  m_geo_pending;
    std::vector<std::size_t>                                   m_geometry_connections;   // into geometry nodes and sdf_render
    std::map<std::size_t, std::size_t>                         m_profile_copies;         // Mm_node index -> Geo_node index
    std::vector<std::size_t>                                   m_sdf_renders;            // Out_node indices
    std::vector<double>                                        m_color_values;           // R9: value by id
    std::map<const Mm_node*, std::string>                      m_formula_errors;         // why a node's formulas did not go into GLSL
};

// Godot's JSON accepts a comma before a closing bracket (S1); nlohmann does not. nullopt: the text nests brackets
// deeper than max_depth, refused before nlohmann builds the value.
[[nodiscard]] auto strip_trailing_commas(const std::string_view text, const std::size_t max_depth) -> std::optional<std::string>
{
    std::string result;
    result.reserve(text.size());
    bool        in_string = false;
    bool        escaped   = false;
    std::size_t depth     = 0;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (in_string) {
            result.push_back(c);
            if (escaped) {
                escaped = false;
            } else if (c == '\\') {
                escaped = true;
            } else if (c == '"') {
                in_string = false;
            }
            continue;
        }
        if (c == '"') {
            in_string = true;
        } else if ((c == '[') || (c == '{')) {
            if (++depth > max_depth) {
                return std::nullopt;
            }
        } else if ((c == ']') || (c == '}')) {
            depth = (depth > 0) ? (depth - 1) : 0;
        } else if (c == ',') {
            std::size_t next = i + 1;
            while ((next < text.size()) && ((text[next] == ' ') || (text[next] == '\t') || (text[next] == '\n') || (text[next] == '\r'))) {
                ++next;
            }
            if ((next < text.size()) && ((text[next] == ']') || (text[next] == '}'))) {
                continue;
            }
        }
        result.push_back(c);
    }
    return result;
}

} // namespace

auto import_material_maker_graph(const nlohmann::json& ptex, const Material_maker_import_options& options) -> Material_maker_import_result
{
    Importer importer{ptex, options, nullptr, nullptr};
    return importer.run();
}

auto parse_material_maker_ptex_text(const std::string_view ptex_text, std::string& error) -> nlohmann::json
{
    const std::optional<std::string> text = strip_trailing_commas(ptex_text, c_max_json_depth);
    if (!text.has_value()) {
        error = fmt::format("the file nests JSON deeper than {} levels", c_max_json_depth);
        return nlohmann::json::value_t::discarded;
    }
    nlohmann::json root = nlohmann::json::parse(text.value(), nullptr, false);
    if (root.is_discarded()) {
        error = "the file is not valid JSON";
    }
    return root;
}

auto import_material_maker_graph_text(const std::string_view ptex_text, const Material_maker_import_options& options) -> Material_maker_import_result
{
    std::string          error;
    const nlohmann::json root = parse_material_maker_ptex_text(ptex_text, error);
    if (root.is_discarded()) {
        Material_maker_import_result result;
        result.error = error;
        return result;
    }
    return import_material_maker_graph(root, options);
}

} // namespace editor
