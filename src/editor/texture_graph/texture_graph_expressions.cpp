#include "texture_graph/texture_graph_expressions.hpp"

#include "erhe_property/dependency_property.hpp"

#include <fmt/format.h>
#include <nlohmann/json.hpp>

#include <cctype>
#include <vector>

namespace editor {

namespace {

[[nodiscard]] auto trim(std::string_view text) -> std::string_view
{
    while (!text.empty() && (std::isspace(static_cast<unsigned char>(text.front())) != 0)) {
        text.remove_prefix(1);
    }
    while (!text.empty() && (std::isspace(static_cast<unsigned char>(text.back())) != 0)) {
        text.remove_suffix(1);
    }
    return text;
}

} // anonymous namespace

auto Texture_group_parameter_source::property_owner_type() -> erhe::property::Owner_type
{
    static const erhe::property::Owner_type s_id = erhe::property::allocate_owner_type(erhe::property::root_owner_type, "Texture_group_parameter_source");
    return s_id;
}

auto Texture_group_parameter_source::value_property() -> const erhe::property::Dependency_property&
{
    static const erhe::property::Property<float> s_property = erhe::property::Property<float>::register_computed(
        "value", property_owner_type(),
        [](const erhe::property::Dependency_object& object) -> erhe::property::Property_value {
            return static_cast<const Texture_group_parameter_source&>(object).get_number();
        },
        erhe::property::Property_metadata{
            .flags = erhe::property::Property_flags::none,
            .ui    = erhe::property::Property_ui{.label = "Value"}
        }
    );
    return s_property.get();
}

Texture_group_parameter_source::Texture_group_parameter_source(std::string name)
    : m_name{std::move(name)}
{
}

auto Texture_group_parameter_source::get_property_owner_type() const -> erhe::property::Owner_type
{
    return property_owner_type();
}

auto Texture_group_parameter_source::get_name() const -> const std::string&
{
    return m_name;
}

auto Texture_group_parameter_source::get_number() const -> float
{
    return m_number;
}

void Texture_group_parameter_source::set_number(const float number)
{
    if (number == m_number) {
        return;
    }
    m_number = number;
    invalidate_dependents(value_property());
}

auto texture_group_parameter_number(const nlohmann::json& value, float& out_number) -> bool
{
    if (value.is_boolean()) {
        out_number = value.get<bool>() ? 1.0f : 0.0f;
        return true;
    }
    if (value.is_number()) {
        out_number = value.get<float>();
        return true;
    }
    return false;
}

auto replace_enclosing_group_references(const std::string_view text, const nlohmann::json& values, std::string& out_text) -> bool
{
    out_text.clear();
    std::size_t position = 0;
    while (position < text.size()) {
        const std::size_t open = text.find('{', position);
        if (open == std::string_view::npos) {
            out_text.append(text.substr(position));
            break;
        }
        const std::size_t close = text.find('}', open + 1);
        if (close == std::string_view::npos) {
            out_text.append(text.substr(position));
            break;
        }
        out_text.append(text.substr(position, open - position));
        const std::string_view inner = trim(text.substr(open + 1, close - open - 1));
        const std::size_t      slash = inner.rfind('/');
        if ((slash == std::string_view::npos) || (trim(inner.substr(0, slash)) != texture_enclosing_group_path)) {
            out_text.append(text.substr(open, close - open + 1));
            position = close + 1;
            continue;
        }
        const std::string name{trim(inner.substr(slash + 1))};
        float number = 0.0f;
        if (!values.is_object() || !values.contains(name) || !texture_group_parameter_number(values[name], number)) {
            return false;
        }
        out_text.append(fmt::format("({})", number));
        position = close + 1;
    }
    return true;
}

void bake_enclosing_group_references(nlohmann::json& parameters, const nlohmann::json& group_values)
{
    if (!parameters.is_object() || !parameters.contains(texture_expressions_key) || !parameters[texture_expressions_key].is_object()) {
        return;
    }
    nlohmann::json& expressions = parameters[texture_expressions_key];
    std::vector<std::string> dropped;
    for (auto& [name, text] : expressions.items()) {
        if (!text.is_string()) {
            continue;
        }
        std::string replaced;
        if (replace_enclosing_group_references(text.get<std::string>(), group_values, replaced)) {
            text = replaced;
        } else {
            dropped.push_back(name);
        }
    }
    for (const std::string& name : dropped) {
        expressions.erase(name);
    }
    if (expressions.empty()) {
        parameters.erase(texture_expressions_key);
    }
}

} // namespace editor
