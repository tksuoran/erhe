#include "texture_graph/material_maker_import.hpp"
#include "texture_graph/material_maker_import_structure.hpp"
#include "texture_graph/material_maker_type_map.hpp"
#include "texture_graph/embedded_descriptor.hpp"
#include "texture_graph/nodes/texture_node_descriptors.hpp"

#include "erhe_texgen/node_descriptor.hpp"
#include "erhe_texgen/value_type.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <optional>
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
        approximate_json.push_back({{"name", node.name}, {"mm_type", node.mm_type}, {"erhe_type", node.erhe_type}, {"parameter", node.parameter}, {"reason", node.reason}});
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
constexpr const char* c_three_d_types[] = { "raymarching", "raymarching_preview", "variations_sdf3dc", "material_raymarching" };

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
        double parsed = 0.0;
        const char* begin = text.data();
        const char* end   = text.data() + text.size();
        const std::from_chars_result result = std::from_chars(begin, end, parsed);
        if ((result.ec == std::errc{}) && (result.ptr == end) && (begin != end) && std::isfinite(parsed)) {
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
            .name = node, .mm_type = mm_type, .erhe_type = erhe_type, .reason = std::move(reason), .parameter = parameter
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
                    // Group_converter substitutes an expression into a companion's GLSL; the importer has no .mmg model to do that.
                    notes.drop(mm_key, fmt::format("parameter '{}' is the expression {}, which is not imported; erhe's default is kept", mm_key, format_value(value)));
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
    std::vector<Value_type>             inputs;
    std::vector<Value_type>             outputs;
    std::vector<Group_parameter_record> group_parameters;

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
    iterate      // an iterate_begin / iterate_end zone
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
    no_switch     // a switch output erhe's switch cannot carry (fill, sdf2d)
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
};

class Out_node
{
public:
    std::string             type;
    nlohmann::json          parameters = nlohmann::json::object();
    double                  x{0.0};
    double                  y{0.0};
    std::vector<Value_type> inputs;
    std::vector<Value_type> outputs;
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

class Importer
{
public:
    Importer(const nlohmann::json& root, const Material_maker_import_options& options)
        : m_root   {root}
        , m_options{options}
    {
    }

    auto run() -> Material_maker_import_result
    {
        if (json_depth_exceeds(m_root, c_max_json_depth)) {
            m_result.error = fmt::format("the file nests JSON deeper than {} levels", c_max_json_depth);
            return std::move(m_result);
        }
        if (!m_root.is_object()) {
            m_result.error = "the file is not a JSON object";
            return std::move(m_result);
        }
        if (!m_root.contains("nodes") || !m_root["nodes"].is_array()) {
            m_result.error = "the file has no 'nodes' array";
            return std::move(m_result);
        }
        if (m_root.contains("connections") && !m_root["connections"].is_array() && !m_root["connections"].is_object()) {
            m_result.error = "'connections' is neither an array nor an object";
            return std::move(m_result);
        }
        if (raw_node_count_exceeds(m_root, embedded_descriptor_max_count)) {
            m_result.error = fmt::format("the file has more than {} nodes", embedded_descriptor_max_count);
            return std::move(m_result);
        }
        m_flat = flatten_material_maker_graph(m_root, report());
        read_nodes();
        read_connections();
        convert_switches();
        decide_reroutes();
        convert_links();
        write_graph();
        return std::move(m_result);
    }

private:
    [[nodiscard]] auto report() -> Material_maker_import_report& { return m_result.report; }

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
        node.x = material_maker_number(position, "x", 0.0);
        node.y = material_maker_number(position, "y", 0.0) + y_offset;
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
            classify(node);
        }
    }

    // loader.gd create_gen(): the keys decide before the type (S2).
    void classify(Mm_node& node)
    {
        const nlohmann::json& json = *node.json;
        if (json.contains("shader_model")) {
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
        Out_node& out = m_out_nodes[node.erhe_index];
        out.parameters = std::move(options);
        // Texture_buffer_node: one input and one output pin per f, rgb, rgba.
        out.inputs  = {Value_type::grayscale, Value_type::rgb, Value_type::rgba};
        out.outputs = {Value_type::grayscale, Value_type::rgb, Value_type::rgba};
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
        const int iterations = clamped_int(as_number(parameters.value("iterations", nlohmann::json(5))).value_or(5.0), -1000000, 1000000);
        if ((iterations < 1) || (iterations > 50)) {
            notes.add(fmt::format("iterations {} is outside erhe's 1 - 50; erhe runs the nearest count", iterations));
        }

        node.kind          = Mm_node_kind::iterate;
        node.iterate_begin = add_out_node("iterate_begin", json, 0.0);
        m_out_nodes[node.iterate_begin].parameters["zone"] = zone;
        m_out_nodes[node.iterate_begin].outputs = {Value_type::rgba};
        node.erhe_index = add_out_node("iterate_end", json, 80.0);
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
        }
    }

    // D9: the node's shader_model becomes a descriptor the graph owns; the node then imports as any descriptor node.
    void convert_inline_shader(Mm_node& node)
    {
        std::string base = "mm_inline_";
        for (const char c : node.name) {
            const bool plain = (std::isalnum(static_cast<unsigned char>(c)) != 0) || (c == '_') || (c == '-') || (c == '.');
            base.push_back(plain ? c : '_');
        }
        if (base.size() > (embedded_descriptor_max_name_bytes - 16)) {
            base.resize(embedded_descriptor_max_name_bytes - 16);
        }
        std::string name = base;
        for (int suffix = 2; m_embedded.find(name); ++suffix) {
            name = fmt::format("{}_{}", base, suffix);
        }
        const Embedded_descriptor_result made = make_embedded_descriptor(name, *node.json);
        if (!made.embedded) {
            leave_out(node, Material_maker_left_out_reason::inline_shader, std::string{made.refusal});
            return;
        }
        // An identical shader model shares the entry of the first node that had it.
        std::shared_ptr<const Embedded_descriptor> shared;
        for (const std::shared_ptr<const Embedded_descriptor>& held : m_embedded.get_entries()) {
            if (held->source == made.embedded->source) {
                shared = held;
                break;
            }
        }
        if (!shared) {
            std::string refusal;
            shared = m_embedded.add(made.embedded, refusal);
            if (!shared) {
                leave_out(node, Material_maker_left_out_reason::inline_shader, std::move(refusal));
                return;
            }
        }
        convert_typed(node, shared.get());
    }

    void convert_typed(Mm_node& node, const Embedded_descriptor* embedded = nullptr)
    {
        const nlohmann::json& json = *node.json;

        if (json.contains("generic_size") && (material_maker_number(json, "generic_size", 1.0) != 1.0)) {
            leave_out(node, Material_maker_left_out_reason::unported, fmt::format("generic_size {} (erhe ports have arity 1)", format_value(json["generic_size"])));
            return;
        }

        const Material_maker_type_row* row = (embedded != nullptr) ? nullptr : find_material_maker_type_row(node.mm_type);
        if ((row != nullptr) && (row->graph == Material_maker_graph::geometry)) {
            leave_out(node, Material_maker_left_out_reason::three_d, "3D node");
            return;
        }
        const std::string erhe_name = (embedded != nullptr) ? embedded->name : ((row != nullptr) ? std::string{row->erhe_type} : node.mm_type);
        if ((embedded == nullptr) && (row == nullptr)) {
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
        const std::optional<Erhe_type> type = (embedded != nullptr) ? std::optional<Erhe_type>{descriptor_type(embedded->descriptor)} : find_erhe_type(erhe_name, type_error);
        if (!type.has_value()) {
            leave_out(
                node, Material_maker_left_out_reason::unported,
                type_error.empty() ? fmt::format("erhe has no node type '{}'", erhe_name) : fmt::format("library group '{}': {}", erhe_name, type_error)
            );
            return;
        }

        nlohmann::json parameters = nlohmann::json::object();
        const nlohmann::json mm_parameters = json.value("parameters", nlohmann::json::object());
        if (!mm_parameters.is_object()) {
            notes.drop("parameters", "'parameters' is not an object; erhe's defaults are kept");
        } else {
            for (const auto& [mm_key, mm_value] : mm_parameters.items()) {
                convert_parameter(node, row, type.value(), mm_key, mm_value, parameters);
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

        node.kind       = Mm_node_kind::typed;
        node.row        = row;
        node.erhe_index = add_out_node(erhe_name, json, 0.0);
        m_out_nodes[node.erhe_index].parameters = std::move(parameters);
        m_out_nodes[node.erhe_index].inputs     = type->inputs;
        m_out_nodes[node.erhe_index].outputs    = type->outputs;

        // An old output erhe has as a chain: the newer node's slot feeds an inserted node (D8).
        if (row != nullptr) {
            for (const Material_maker_output_map& output : row->outputs) {
                if (output.inserted_type.empty()) {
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
                m_pending.push_back(Pending_link{
                    .source_node = node.erhe_index, .source_slot = static_cast<std::size_t>(output.slot),
                    .sink_node = index, .sink_slot = static_cast<std::size_t>(output.inserted_input),
                    .owner = static_cast<std::size_t>(&node - m_mm_nodes.data())
                });
                node.inserted.push_back(Inserted_port{.from = output.from, .node = index, .slot = static_cast<std::size_t>(output.inserted_output)});
            }
        }
    }

    void convert_parameter(
        const Mm_node&                 node,
        const Material_maker_type_row* row,
        const Erhe_type&               type,
        const std::string&             mm_key,
        const nlohmann::json&          mm_value_in,
        nlohmann::json&                parameters
    )
    {
        const Note_sink notes{.report = report(), .node = node.name, .mm_type = node.mm_type, .erhe_type = type.name};
        if (mm_key == "seed") {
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
        for (const std::string& erhe_key : erhe_keys) {
            convert_parameter_target(row, type, mm_key, erhe_key, mm_value, notes, parameters);
        }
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
                notes.drop(mm_key, fmt::format("parameter '{}' value {} has no counterpart on erhe's {}.{}; erhe's default is kept", mm_key, format_value(mm_value), type.name, erhe_key));
                return;
            }
            for (const Material_maker_float_map& float_map : row->float_values) {
                if (float_map.parameter != mm_key) {
                    continue;
                }
                const std::optional<double> number = as_number(mm_value);
                for (const Material_maker_float_entry& entry : float_map.entries) {
                    if (number.has_value() && (entry.from == number.value())) {
                        convert_erhe_parameter(type, mm_key, erhe_key, nlohmann::json(entry.value), notes, parameters);
                        return;
                    }
                }
                notes.drop(mm_key, fmt::format("parameter '{}' value {} has no counterpart on erhe's {}.{}; erhe's default is kept", mm_key, format_value(mm_value), type.name, erhe_key));
                return;
            }
        }
        convert_erhe_parameter(type, mm_key, erhe_key, mm_value, notes, parameters);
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
        std::optional<nlohmann::json> converted;
        if (const Parameter_descriptor* parameter = type.find_descriptor_parameter(erhe_key); parameter != nullptr) {
            converted = convert_descriptor_value(*parameter, value, mm_key, notes);
        } else if (const Group_parameter_record* record = type.find_group_parameter(erhe_key); record != nullptr) {
            converted = convert_group_value(*record, value, mm_key, notes);
        } else {
            // erhe's types have the parameters of their .mmg, so Material Maker ignores such a key too: a note, not a loss.
            notes.add(fmt::format("parameter '{}' is not a parameter of erhe's {}; dropped", mm_key, type.name));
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
            if (m_incoming.at(std::make_pair(connection.to, connection.to_port)) != connection_index) {
                leave_out_link(connection, Material_maker_link_reason::duplicate, "the input is already linked");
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
    void drop_cycles()
    {
        enum class Mark : unsigned char { unvisited, on_stack, done };
        const std::size_t count = m_out_nodes.size();
        std::vector<std::vector<std::size_t>> successors(count); // pending link indices by source node, in file order
        for (std::size_t i = 0; i < m_pending.size(); ++i) {
            successors[m_pending[i].source_node].push_back(i);
        }
        std::vector<Mark>        marks(count, Mark::unvisited);
        std::vector<bool>        dropped(m_pending.size(), false);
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
                const std::size_t sink       = m_pending[link_index].sink_node;
                if (marks[sink] == Mark::on_stack) {
                    dropped[link_index] = true;
                } else if (marks[sink] == Mark::unvisited) {
                    marks[sink] = Mark::on_stack;
                    stack.emplace_back(sink, 0); // top is not used after this
                }
            }
        }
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

    void write_graph()
    {
        nlohmann::json links = nlohmann::json::array();
        for (const Pending_link& link : m_pending) {
            write_link(link, links);
        }
        nlohmann::json nodes = nlohmann::json::array();
        for (const Out_node& node : m_out_nodes) {
            nodes.push_back({{"type", node.type}, {"parameters", node.parameters}, {"x", node.x}, {"y", node.y}});
        }
        report().node_count = nodes.size();
        report().link_count = links.size();
        m_result.texture_graph = nlohmann::json{{"version", 1}, {"nodes", std::move(nodes)}, {"links", std::move(links)}};
        if (!m_embedded.get_entries().empty()) {
            nlohmann::json descriptors = nlohmann::json::array();
            for (const std::shared_ptr<const Embedded_descriptor>& embedded : m_embedded.get_entries()) {
                descriptors.push_back(embedded_descriptor_json(*embedded));
            }
            m_result.texture_graph["descriptors"] = std::move(descriptors);
        }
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
    Material_maker_flat_graph                                  m_flat;
    Material_maker_import_result                               m_result;
    std::vector<Mm_node>                                       m_mm_nodes;
    std::map<std::string, std::size_t>                         m_by_name;
    std::vector<Material_maker_connection>                                    m_connections;
    std::map<std::pair<std::string, int>, std::size_t>         m_incoming;
    std::vector<Out_node>                                      m_out_nodes;
    std::vector<Pending_link>                                  m_pending;
    Embedded_descriptor_table                                  m_embedded;
    std::vector<Reroute_chain>                                 m_chains;       // by Mm_node index, filled by reroute_chain()
    std::vector<unsigned char>                                 m_chain_visits; // reroute_chain()'s Visit
    std::vector<std::pair<std::size_t, bool>>                  m_chain_path;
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
    Importer importer{ptex, options};
    return importer.run();
}

auto import_material_maker_graph_text(const std::string_view ptex_text, const Material_maker_import_options& options) -> Material_maker_import_result
{
    const std::optional<std::string> text = strip_trailing_commas(ptex_text, c_max_json_depth);
    if (!text.has_value()) {
        Material_maker_import_result result;
        result.error = fmt::format("the file nests JSON deeper than {} levels", c_max_json_depth);
        return result;
    }
    const nlohmann::json root = nlohmann::json::parse(text.value(), nullptr, false);
    if (root.is_discarded()) {
        Material_maker_import_result result;
        result.error = "the file is not valid JSON";
        return result;
    }
    return import_material_maker_graph(root, options);
}

} // namespace editor
