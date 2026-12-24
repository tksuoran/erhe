#include "level/kit_shape_member.hpp"

#include "level/kit_field_reader.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <iterator>
#include <mutex>
#include <optional>
#include <span>
#include <unordered_set>

namespace editor {

namespace {

using json = nlohmann::json;

[[nodiscard]] auto read_coordinate(const json& entry, Kit_handle_coordinate& out) -> bool
{
    if (!entry.is_object()) {
        return false;
    }
    Kit_field_reader reader{entry};
    reader.read_name ("unit",      Kit_handle_unit::from_origin, out.unit);
    reader.read_float("value",     out.value);
    return reader.finish().empty();
}

[[nodiscard]] auto vec3_json(const glm::vec3& v) -> json
{
    return json::array({v.x, v.y, v.z});
}

// Empty when the shape has a parameter of the name that is a length.
[[nodiscard]] auto check_length_parameter(const Kit_shape_definition& shape, const std::string_view name) -> std::string
{
    const std::optional<std::size_t> index = shape.find_parameter(name);
    if (!index.has_value()) {
        return fmt::format("there is no input '{}'", name);
    }
    const Kit_parameter& parameter = shape.parameters[index.value()];
    const bool           is_length = (parameter.type == Kit_parameter_type::float_value) && (parameter.unit == Kit_unit::meters);
    return is_length ? std::string{} : fmt::format("the input '{}' is no float in meters", name);
}

[[nodiscard]] auto check_condition(const Kit_shape_definition& shape, const Kit_handle_condition& condition) -> std::string
{
    if (condition.parameter.empty()) {
        return condition.values.empty() ? std::string{} : "its condition has values and no parameter";
    }
    const std::optional<std::size_t> index = shape.find_parameter(condition.parameter);
    if (!index.has_value() || (shape.parameters[index.value()].type != Kit_parameter_type::enum_value)) {
        return fmt::format("its condition's '{}' is no input with labels", condition.parameter);
    }
    if (condition.values.empty()) {
        return "its condition has no values";
    }
    const std::vector<std::string>& labels = shape.parameters[index.value()].enum_values;
    for (const std::string& value : condition.values) {
        if (std::ranges::find(labels, value) == labels.end()) {
            return fmt::format("its condition's '{}' is no label of '{}'", value, condition.parameter);
        }
    }
    return {};
}

[[nodiscard]] auto check_handle(const Kit_shape_definition& shape, const Kit_parameter_handle& handle) -> std::string
{
    if (std::string refusal = check_length_parameter(shape, handle.parameter); !refusal.empty()) {
        return refusal;
    }
    if (!handle.start_parameter.empty()) {
        if ((handle.kind != Kit_handle_kind::line) || (handle.span != Kit_handle_span::from_base)) {
            return "a start parameter needs a line from the base";
        }
        if (std::string refusal = check_length_parameter(shape, handle.start_parameter); !refusal.empty()) {
            return refusal;
        }
    }
    if ((handle.span == Kit_handle_span::proportional) && (handle.kind != Kit_handle_kind::face)) {
        return "a proportional handle is a face";
    }
    for (const Kit_handle_coordinate& coordinate : handle.at) {
        if (coordinate.unit == Kit_handle_unit::bounds_share) {
            if ((coordinate.value < 0.0f) || (coordinate.value > 1.0f) || !coordinate.parameter.empty()) {
                return "a place in shares of the bounds is 0 to 1 and names no parameter";
            }
        } else if (!coordinate.parameter.empty()) {
            if (std::string refusal = check_length_parameter(shape, coordinate.parameter); !refusal.empty()) {
                return refusal;
            }
        }
    }
    return check_condition(shape, handle.condition);
}

constexpr std::array<const char*, 4> c_check_value_names{"a", "b", "c", "d"};

class Placeholder
{
public:
    std::size_t index   {0};
    int         decimals{c_check_length_decimals};
    std::size_t length  {0}; // of its text; 0: none
};

// "{a}" or "{a:2}" at the start of the text.
[[nodiscard]] auto read_placeholder(const std::string_view text) -> Placeholder
{
    if ((text.size() < 3) || (text[0] != '{') || (text[1] < 'a') || (text[1] > 'd')) {
        return {};
    }
    Placeholder placeholder{.index = static_cast<std::size_t>(text[1] - 'a')};
    if (text[2] == '}') {
        placeholder.length = 3;
    } else if ((text.size() >= 5) && (text[2] == ':') && (text[3] >= '0') && (text[3] <= ('0' + c_check_most_decimals)) && (text[4] == '}')) {
        placeholder.decimals = text[3] - '0';
        placeholder.length   = 5;
    }
    return placeholder;
}

// What a message must be when it is not; empty when it is.
[[nodiscard]] auto refuse_message(const std::string_view message) -> std::string
{
    for (std::size_t i = 0, end = message.size(); i < end; ) {
        const std::size_t length = read_placeholder(message.substr(i)).length;
        if ((length == 0) && ((message[i] == '{') || (message[i] == '}'))) {
            return "a text in which braces stand around a, b, c or d alone, or with a count of decimals from 0 to 6, as in {a:2}";
        }
        i += std::max<std::size_t>(length, 1);
    }
    return {};
}

} // anonymous namespace

auto is_kit_shape_member_node_type(const std::string_view type_name) -> bool
{
    return
        (type_name == c_connector_node_type)    || (type_name == c_handle_node_type) || (type_name == c_supply_node_type) ||
        (type_name == c_map_property_node_type) || (type_name == c_detail_count_node_type) ||
        (type_name == c_check_node_type)        || (type_name == c_light_frame_node_type);
}

auto is_kit_shape_run_node_type(const std::string_view type_name) -> bool
{
    return (type_name == c_agent_node_type) || (type_name == c_detail_node_type);
}

auto c_str(const Kit_check_kind kind) -> const char*
{
    switch (kind) {
        case Kit_check_kind::combination: return "combination";
        case Kit_check_kind::walkability: return "walkability";
        default:                          return "?";
    }
}

auto c_str(const Kit_check_failure failure) -> const char*
{
    switch (failure) {
        case Kit_check_failure::less:    return "less";
        case Kit_check_failure::greater: return "greater";
        default:                         return "?";
    }
}

auto read_kit_check_fields(const json& in, Kit_check_fields& out_fields) -> std::string
{
    Kit_check_fields fields = out_fields;
    Kit_field_reader reader{in};
    reader.read_int ("order",   fields.order);
    reader.read_name("kind",    Kit_check_kind::walkability, fields.kind);
    reader.read_name("failure", Kit_check_failure::greater, fields.failure);
    for (std::size_t i = 0; i < fields.values.size(); ++i) {
        reader.read_float(c_check_value_names[i], fields.values[i]);
    }
    reader.read_text("message", fields.message);
    if (reader.finish().empty() && !refuse_message(fields.message).empty()) {
        reader.refuse("message", refuse_message(fields.message));
    }
    if (reader.finish().empty()) {
        out_fields = std::move(fields);
    }
    return reader.finish();
}

void write_kit_check_fields(const Kit_check_fields& fields, json& out)
{
    out["order"]   = fields.order;
    out["kind"]    = c_str(fields.kind);
    out["failure"] = c_str(fields.failure);
    for (std::size_t i = 0; i < fields.values.size(); ++i) {
        out[c_check_value_names[i]] = fields.values[i];
    }
    out["message"] = fields.message;
}

auto has_kit_check_value(const Kit_check_fields& fields, const std::size_t index) -> bool
{
    const std::string_view message = fields.message;
    for (std::size_t i = 0, end = message.size(); i < end; ++i) {
        const Placeholder placeholder = read_placeholder(message.substr(i));
        if ((placeholder.length > 0) && (placeholder.index == index)) {
            return true;
        }
    }
    return false;
}

auto get_kit_check_failure(const Kit_check_fields& fields, const std::array<float, 4>& values) -> std::string
{
    const bool is_failure = (fields.failure == Kit_check_failure::less) ? (values[0] < values[1]) : (values[0] > values[1]);
    if (!is_failure) {
        return {};
    }
    const std::string_view text = fields.message;
    std::string            message;
    for (std::size_t i = 0, end = text.size(); i < end; ) {
        const Placeholder placeholder = read_placeholder(text.substr(i));
        if (placeholder.length == 0) {
            message += text[i++];
            continue;
        }
        message += (placeholder.index == 0)
            ? print_failed_check_number(values[0], fields.failure, values[1], placeholder.decimals)
            : print_check_number(values[placeholder.index], placeholder.decimals);
        i += placeholder.length;
    }
    return message;
}

auto read_kit_light_frame_fields(const json& in, Kit_light_frame_fields& out_fields) -> std::string
{
    Kit_light_frame_fields fields = out_fields;
    Kit_field_reader       reader{in};
    reader.read_int  ("order",            fields.order);
    reader.read_text ("name",             fields.name);
    reader.read_name ("type",             Kit_light_type::spot, fields.start.type);
    reader.read_vec3 ("position",         fields.position);
    reader.read_vec3 ("direction",        fields.direction);
    reader.read_vec3 ("color",            fields.start.color);
    reader.read_float("intensity",        fields.start.intensity);
    reader.read_float("range",            fields.start.range);
    reader.read_float("inner_spot_angle", fields.start.inner_spot_angle);
    reader.read_float("outer_spot_angle", fields.start.outer_spot_angle);
    if (reader.finish().empty()) {
        out_fields = std::move(fields);
    }
    return reader.finish();
}

void write_kit_light_frame_fields(const Kit_light_frame_fields& fields, json& out)
{
    out["order"]            = fields.order;
    out["name"]             = fields.name;
    out["type"]             = c_str(fields.start.type);
    out["position"]         = vec3_json(fields.position);
    out["direction"]        = vec3_json(fields.direction);
    out["color"]            = vec3_json(fields.start.color);
    out["intensity"]        = fields.start.intensity;
    out["range"]            = fields.start.range;
    out["inner_spot_angle"] = fields.start.inner_spot_angle;
    out["outer_spot_angle"] = fields.start.outer_spot_angle;
}

auto check_kit_check_fields(const std::vector<Kit_check_fields>& checks) -> std::string
{
    for (std::size_t i = 0, end = checks.size(); i < end; ++i) {
        if (checks[i].message.empty()) {
            return fmt::format("the check {} has no message", checks[i].order);
        }
        if ((i > 0) && (checks[i - 1].order == checks[i].order)) {
            return fmt::format("the checks '{}' and '{}' have the same order {}", checks[i - 1].message, checks[i].message, checks[i].order);
        }
    }
    return {};
}

auto check_kit_light_frame_fields(const std::vector<Kit_light_frame_fields>& frames) -> std::string
{
    for (std::size_t i = 0, end = frames.size(); i < end; ++i) {
        if (frames[i].name.empty()) {
            return fmt::format("the light frame {} has no name", frames[i].order);
        }
        if ((i > 0) && (frames[i - 1].order == frames[i].order)) {
            return fmt::format("the light frames '{}' and '{}' have the same order {}", frames[i - 1].name, frames[i].name, frames[i].order);
        }
    }
    return {};
}

auto read_kit_map_property_fields(const json& in, Kit_map_property_fields& out_fields) -> std::string
{
    Kit_map_property_fields fields = out_fields;
    Kit_field_reader        reader{in};
    reader.read_name("property", Kit_standard_property::wall_material, fields.property);
    reader.read_text("slot",     fields.slot);
    if (reader.finish().empty()) {
        out_fields = std::move(fields);
    }
    return reader.finish();
}

void write_kit_map_property_fields(const Kit_map_property_fields& fields, json& out)
{
    out["property"] = c_str(fields.property);
    out["slot"]     = fields.slot;
}

auto read_kit_detail_count_fields(const json& in, Kit_detail_count& out_fields) -> std::string
{
    Kit_detail_count fields = out_fields;
    Kit_field_reader reader{in};
    reader.read_int("dimensions", fields.dimensions);
    reader.read_int("step",       fields.step);
    reader.read_int("least",      fields.least);
    if (reader.finish().empty() && ((fields.dimensions < 1) || (fields.step < 1))) {
        reader.refuse((fields.dimensions < 1) ? "dimensions" : "step", "a whole number from 1");
    }
    if (reader.finish().empty()) {
        out_fields = std::move(fields);
    }
    return reader.finish();
}

void write_kit_detail_count_fields(const Kit_detail_count& fields, json& out)
{
    out["dimensions"] = fields.dimensions;
    out["step"]       = fields.step;
    out["least"]      = fields.least;
}

auto read_kit_connector_fields(const json& in, Kit_connector_fields& out_fields) -> std::string
{
    Kit_connector_fields            fields = out_fields;
    std::vector<Kit_connector_type> types;
    Kit_field_reader                reader{in};
    reader.read_int  ("order",    fields.order);
    reader.read_text ("name",     fields.name);
    reader.read_names("types",    Kit_connector_type::rail, types);
    reader.read_name ("rail_end", Kit_rail_end::host, fields.types.rail_end);
    reader.read_vec3 ("position", fields.position);
    reader.read_vec3 ("outward",  fields.outward);
    reader.read_vec3 ("up",       fields.up);
    if (reader.find("types") != nullptr) {
        fields.types.bits = 0u;
        for (const Kit_connector_type type : types) {
            fields.types.bits |= Kit_connector_types::of(type).bits;
        }
    }
    if (reader.finish().empty()) {
        out_fields = std::move(fields);
    }
    return reader.finish();
}

void write_kit_connector_fields(const Kit_connector_fields& fields, json& out)
{
    out["order"] = fields.order;
    out["name"]  = fields.name;
    json& types  = out["types"];
    types        = json::array();
    for (std::size_t i = 0; i < c_connector_type_count; ++i) {
        if (fields.types.contains(static_cast<Kit_connector_type>(i))) {
            types.push_back(c_str(static_cast<Kit_connector_type>(i)));
        }
    }
    out["rail_end"] = c_str(fields.types.rail_end);
    out["position"] = vec3_json(fields.position);
    out["outward"]  = vec3_json(fields.outward);
    out["up"]       = vec3_json(fields.up);
}

auto read_kit_handle_fields(const json& in, Kit_handle_fields& out_fields) -> std::string
{
    Kit_handle_fields                  fields = out_fields;
    Kit_parameter_handle&              handle = fields.handle;
    std::vector<Kit_handle_coordinate> at;
    Kit_field_reader                   reader{in};
    reader.read_int  ("order",            fields.order);
    reader.read_name ("kind",             Kit_handle_kind::line, handle.kind);
    reader.read_name ("side",             Kit_side::z_pos, handle.side);
    reader.read_name ("span",             Kit_handle_span::proportional, handle.span);
    reader.read_texts("condition_values", handle.condition.values);
    reader.read_list ("at", "a list of unit and value", at, read_coordinate);
    if (reader.find("at") != nullptr) {
        if (at.size() == handle.at.size()) {
            std::ranges::copy(at, handle.at.begin());
        } else {
            reader.refuse("at", "a list of three places");
        }
    }
    if (reader.finish().empty()) {
        out_fields = std::move(fields);
    }
    return reader.finish();
}

void write_kit_handle_fields(const Kit_handle_fields& fields, json& out)
{
    const Kit_parameter_handle& handle = fields.handle;
    out["order"]            = fields.order;
    out["kind"]             = c_str(handle.kind);
    out["side"]             = c_str(handle.side);
    out["span"]             = c_str(handle.span);
    out["condition_values"] = handle.condition.values;
    json& at = out["at"];
    at       = json::array();
    for (const Kit_handle_coordinate& coordinate : handle.at) {
        at.push_back(json{{"unit", c_str(coordinate.unit)}, {"value", coordinate.value}});
    }
}

auto read_kit_supply_fields(const json& in, Kit_supply_fields& out_fields) -> std::string
{
    Kit_supply_fields fields = out_fields;
    Kit_field_reader  reader{in};
    reader.read_name ("property",  Kit_standard_property::wall_material, fields.property);
    reader.read_int  ("priority",  fields.priority);
    reader.read_float("length",    fields.length);
    reader.read_text ("slot",      fields.slot);
    if (reader.finish().empty()) {
        out_fields = std::move(fields);
    }
    return reader.finish();
}

void write_kit_supply_fields(const Kit_supply_fields& fields, json& out)
{
    out["property"]  = c_str(fields.property);
    out["priority"]  = fields.priority;
    out["length"]    = fields.length;
    out["slot"]      = fields.slot;
}

auto check_kit_connector_fields(const std::vector<Kit_connector_fields>& connectors) -> std::string
{
    if (connectors.size() > c_max_shape_connectors) {
        return fmt::format("it has {} connectors, over the limit of {}", connectors.size(), c_max_shape_connectors);
    }
    for (std::size_t i = 0, end = connectors.size(); i < end; ++i) {
        const Kit_connector_fields& connector = connectors[i];
        // A piece keeps the names of its disabled connectors in one text with commas.
        const std::vector<std::string> names = parse_connector_names(connector.name);
        if ((names.size() != 1) || (names.front() != connector.name)) {
            return fmt::format("the connector name '{}' is empty, or has a comma or a space at an end", connector.name);
        }
        if (connector.types.is_empty()) {
            return fmt::format("the connector '{}' accepts no type", connector.name);
        }
        for (std::size_t j = 0; j < i; ++j) {
            if (connectors[j].name == connector.name) {
                return fmt::format("it has two connectors '{}'", connector.name);
            }
            if (connectors[j].order == connector.order) {
                return fmt::format("the connectors '{}' and '{}' have the same order {}", connectors[j].name, connector.name, connector.order);
            }
        }
    }
    return {};
}

auto check_kit_handle_fields(const Kit_shape_definition& shape, const std::vector<Kit_handle_fields>& handles) -> std::string
{
    for (std::size_t i = 0, end = handles.size(); i < end; ++i) {
        const Kit_handle_fields& fields = handles[i];
        if (std::string refusal = check_handle(shape, fields.handle); !refusal.empty()) {
            return fmt::format("the handle of '{}' on {}: {}", fields.handle.parameter, c_str(fields.handle.side), refusal);
        }
        if ((i > 0) && (handles[i - 1].order == fields.order)) {
            return fmt::format(
                "the handles of '{}' on {} and of '{}' on {} have the same order {}",
                handles[i - 1].handle.parameter, c_str(handles[i - 1].handle.side), fields.handle.parameter, c_str(fields.handle.side), fields.order
            );
        }
    }
    return {};
}

auto check_kit_supply_fields(const Kit_shape_definition& shape, const std::vector<Kit_supply_fields>& supplies) -> std::string
{
    for (std::size_t i = 0, end = supplies.size(); i < end; ++i) {
        const Kit_supply_fields& supply = supplies[i];
        const auto refuse = [&supply](const std::string_view cause) {
            return fmt::format("the supply of '{}' over '{}': {}", c_str(supply.property), supply.connector, cause);
        };
        if ((get_kind(supply.property) == Kit_property_kind::length) != supply.slot.empty()) {
            return refuse(supply.slot.empty() ? "a material needs a slot" : "a length has no slot");
        }
        if (!supply.slot.empty() && (std::ranges::find(shape.material_slots, supply.slot) == shape.material_slots.end())) {
            return refuse(fmt::format("there is no slot '{}'", supply.slot));
        }
        for (std::size_t j = 0; j < i; ++j) {
            if ((supplies[j].connector == supply.connector) && (supplies[j].property == supply.property)) {
                return refuse("it is there twice");
            }
        }
    }
    return {};
}

auto make_kit_connector(
    const char* const          name,
    const Kit_connector_types& types,
    const glm::vec3&           position,
    const glm::vec3&           outward,
    const glm::vec3&           up,
    Kit_connector&             out_connector
) -> std::string
{
    constexpr float min_length = 1.0e-4f;
    const auto is_finite = [](const glm::vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); };
    if (!is_finite(position) || !is_finite(outward) || !is_finite(up)) {
        return fmt::format("the frame of the connector '{}' is not finite", name);
    }
    if (!(glm::length(outward) > min_length)) {
        return fmt::format("the outward axis of the connector '{}' has no direction", name);
    }
    const glm::vec3 unit_outward = glm::normalize(outward);
    const glm::vec3 across       = up - (glm::dot(up, unit_outward) * unit_outward);
    if (!(glm::length(across) > (min_length * std::max(1.0f, glm::length(up))))) {
        return fmt::format("the up axis of the connector '{}' is along its outward axis", name);
    }
    out_connector = Kit_connector{.name = name, .position = position, .outward = unit_outward, .up = glm::normalize(across), .types = types};
    return {};
}

auto get_static_kit_name(const std::string_view name) -> const char*
{
    static std::mutex                      s_mutex;
    static std::unordered_set<std::string> s_names;
    const std::lock_guard<std::mutex>      lock{s_mutex};
    return s_names.emplace(name).first->c_str();
}

} // namespace editor
