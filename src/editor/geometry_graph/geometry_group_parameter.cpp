#include "geometry_graph/geometry_group_parameter.hpp"

#include "geometry_graph/geometry_embedded_group.hpp"
#include "level/kit_enum_name.hpp"

#include <fmt/format.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace editor {

namespace {

using json = nlohmann::json;

constexpr const char* c_unless_default = "unless_default";

[[nodiscard]] auto find(const json& in, const char* const key) -> const json*
{
    const json::const_iterator i = in.find(key);
    return ((i != in.end()) && !i->is_null()) ? &*i : nullptr;
}

// One number an input of the type can hold.
[[nodiscard]] auto is_number_of(const std::size_t pin_key, const json& value) -> bool
{
    if (pin_key == Geometry_pin_key::int_value) {
        return is_geometry_group_value(pin_key, value);
    }
    return value.is_number() && (std::abs(value.get<double>()) <= static_cast<double>(std::numeric_limits<float>::max()));
}

[[nodiscard]] auto number_json(const std::size_t pin_key, const double value) -> json
{
    return (pin_key == Geometry_pin_key::int_value) ? json(static_cast<int>(value)) : json(value);
}

[[nodiscard]] auto read_range(const json& in, const std::size_t pin_key, std::optional<Geometry_group_parameter::Range>& out) -> std::string
{
    const json* const min_json = find(in, "min");
    const json* const max_json = find(in, "max");
    if ((min_json == nullptr) && (max_json == nullptr)) {
        return {};
    }
    if ((min_json == nullptr) || (max_json == nullptr)) {
        return "a range has both 'min' and 'max'";
    }
    if (!is_number_of(pin_key, *min_json) || !is_number_of(pin_key, *max_json)) {
        return fmt::format("the range {} to {} is not of type {}", min_json->dump(), max_json->dump(), geometry_pin_type_name(pin_key));
    }
    const Geometry_group_parameter::Range range{.min_value = min_json->get<double>(), .max_value = max_json->get<double>()};
    if (range.min_value > range.max_value) {
        return fmt::format("the range {} to {} is empty", min_json->dump(), max_json->dump());
    }
    out = range;
    return {};
}

template <typename T>
[[nodiscard]] auto read_name(const json& in, const char* const key, const T last, T& out) -> std::string
{
    const json* const name = find(in, key);
    if (name == nullptr) {
        return {};
    }
    const std::optional<T> value = name->is_string() ? parse_kit_enum_name<T>(name->get_ref<const std::string&>(), last) : std::nullopt;
    if (!value.has_value()) {
        return fmt::format("{} is no {}", name->dump(), key);
    }
    out = value.value();
    return {};
}

[[nodiscard]] auto read_parameter(const json& in, const std::size_t pin_key, Geometry_group_parameter& out) -> std::string
{
    if (const json* const description = find(in, "description"); description != nullptr) {
        if (!description->is_string()) {
            return "'description' must be a string";
        }
        out.description = description->get<std::string>();
    }
    const bool is_number = (pin_key == Geometry_pin_key::float_value) || (pin_key == Geometry_pin_key::int_value);
    for (const std::string& key : get_geometry_group_parameter_keys()) {
        if (!is_number && (key != "description") && (find(in, key.c_str()) != nullptr)) {
            return fmt::format("'{}' needs a float or int input", key);
        }
    }
    if (std::string refusal = read_name(in, "unit", Kit_unit::none, out.unit); !refusal.empty()) {
        return refusal;
    }
    if (std::string refusal = read_range(in, pin_key, out.range); !refusal.empty()) {
        return refusal;
    }
    if (std::string refusal = read_name(in, "default_scale", Kit_default_scale::wall_heights, out.default_scale); !refusal.empty()) {
        return refusal;
    }
    if ((out.default_scale != Kit_default_scale::meters) && (pin_key != Geometry_pin_key::float_value)) {
        return "'default_scale' needs a float input";
    }
    if (const json* const labels = find(in, "labels"); labels != nullptr) {
        if (pin_key != Geometry_pin_key::int_value) {
            return "'labels' needs an int input";
        }
        if (out.range.has_value()) {
            return "'labels' state the range; 'min' and 'max' cannot";
        }
        if (!labels->is_array() || labels->empty()) {
            return "'labels' must be a list of names";
        }
        for (const json& label : *labels) {
            if (!label.is_string() || label.get_ref<const std::string&>().empty()) {
                return "'labels' must be a list of names";
            }
            if (std::ranges::find(out.labels, label.get_ref<const std::string&>()) != out.labels.end()) {
                return fmt::format("'labels' has {} twice", label.dump());
            }
            out.labels.push_back(label.get<std::string>());
        }
    }
    if (const json* const derive = find(in, "derive"); derive != nullptr) {
        if (!derive->is_object()) {
            return "'derive' must be an object of min, max, step and by_default";
        }
        Geometry_group_parameter::Derive rule;
        if (std::string refusal = read_range(*derive, pin_key, rule.range); !refusal.empty()) {
            return fmt::format("'derive': {}", refusal);
        }
        if (rule.range.has_value() != out.labels.empty()) {
            return out.labels.empty() ? "'derive' needs 'min' and 'max'" : "'derive' of an input with labels has no 'min' and 'max'";
        }
        if (const json* const step = find(*derive, "step"); step != nullptr) {
            if ((pin_key != Geometry_pin_key::float_value) || !is_number_of(pin_key, *step) || (step->get<double>() < 0.0)) {
                return "the 'step' of 'derive' must be a number of zero or more, of a float input";
            }
            rule.step = step->get<double>();
        }
        if (const json* const by_default = find(*derive, "by_default"); by_default != nullptr) {
            if (!by_default->is_boolean()) {
                return "'by_default' of 'derive' must be true or false";
            }
            rule.default_source = by_default->get<bool>() ? Kit_value_source::seed : Kit_value_source::explicit_value;
        }
        out.derive = rule;
    }
    if (const json* const text = find(in, "text"); text != nullptr) {
        if (*text != c_unless_default) {
            return fmt::format("'text' can be '{}' alone", c_unless_default);
        }
        if ((pin_key == Geometry_pin_key::int_value) && out.labels.empty()) {
            return "'text' needs a float input or one with labels";
        }
        out.text_presence = Kit_text_presence::unless_default;
    }
    return {};
}

} // anonymous namespace

auto get_geometry_group_parameter_keys() -> const std::vector<std::string>&
{
    static const std::vector<std::string> s_keys{"description", "unit", "min", "max", "default_scale", "derive", "labels", "text"};
    return s_keys;
}

auto read_geometry_group_parameter(const json& in, const std::string_view pin_name, const std::size_t pin_key, Geometry_group_parameter& out) -> std::string
{
    out = Geometry_group_parameter{};
    const std::string refusal = read_parameter(in, pin_key, out);
    return refusal.empty() ? std::string{} : fmt::format("input '{}' ({}): {}", pin_name, geometry_pin_type_name(pin_key), refusal);
}

void write_geometry_group_parameter(const Geometry_group_parameter& parameter, const std::size_t pin_key, json& out)
{
    if (!parameter.description.empty()) {
        out["description"] = parameter.description;
    }
    if (parameter.unit != Kit_unit::none) {
        out["unit"] = c_str(parameter.unit);
    }
    if (parameter.range.has_value()) {
        out["min"] = number_json(pin_key, parameter.range->min_value);
        out["max"] = number_json(pin_key, parameter.range->max_value);
    }
    if (parameter.default_scale != Kit_default_scale::meters) {
        out["default_scale"] = c_str(parameter.default_scale);
    }
    if (parameter.derive.has_value()) {
        json derive = json::object();
        if (parameter.derive->range.has_value()) {
            derive["min"] = number_json(pin_key, parameter.derive->range->min_value);
            derive["max"] = number_json(pin_key, parameter.derive->range->max_value);
        }
        if (parameter.derive->step != 0.0) {
            derive["step"] = parameter.derive->step;
        }
        if (parameter.derive->default_source == Kit_value_source::seed) {
            derive["by_default"] = true;
        }
        out["derive"] = std::move(derive);
    }
    if (!parameter.labels.empty()) {
        out["labels"] = parameter.labels;
    }
    if (parameter.text_presence == Kit_text_presence::unless_default) {
        out["text"] = c_unless_default;
    }
}

auto make_geometry_group_label_edit(const Geometry_group_parameter& parameter, const std::string_view text) -> json
{
    json labels = json::array();
    for (std::size_t begin = 0; begin <= text.size(); ) {
        const std::size_t end   = std::min(text.find(',', begin), text.size());
        const std::size_t first = text.find_first_not_of(' ', begin);
        if (first < end) {
            labels.push_back(std::string{text.substr(first, text.find_last_not_of(' ', end - 1) + 1 - first)});
        }
        begin = end + 1;
    }
    const bool has_labels = !labels.empty();
    json       edit{{"labels", has_labels ? std::move(labels) : json{}}};
    if (has_labels == parameter.labels.empty()) {
        edit["derive"] = nullptr; // a rule has a range exactly when there are no labels
    }
    if (has_labels) {
        edit["min"] = nullptr; // the labels state the range
        edit["max"] = nullptr;
    }
    return edit;
}

} // namespace editor
