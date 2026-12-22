#include "geometry_graph/nodes/group_value.hpp"

#include "app_context.hpp"
#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/geometry_graph_services.hpp"
#include "geometry_graph/geometry_payload.hpp"
#include "geometry_graph/nodes/group_nodes.hpp"
#include "graph_editor/graph_editor_widgets.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_item/item.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_verify/verify.hpp"

#include <geogram/mesh/mesh.h>
#include <glm/glm.hpp>
#include <imgui/imgui.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <tuple>

namespace editor {

namespace {

using erhe::property::Dependency_object;
using erhe::property::Owner_type;
using erhe::property::Property;
using erhe::property::Property_metadata;
using erhe::property::Property_ui;
using erhe::property::Property_value;
using json = nlohmann::json;

[[nodiscard]] auto to_property_value(const std::size_t key, const json& value) -> Property_value
{
    // A failed instance has the names and types of its inputs, not their defaults.
    switch (key) {
        case Geometry_pin_key::float_value: return value.is_null() ? 0.0f  : value.get<float>();
        case Geometry_pin_key::int_value:   return value.is_null() ? 0     : value.get<int>();
        case Geometry_pin_key::bool_value:  return value.is_null() ? false : value.get<bool>();
        case Geometry_pin_key::vec3_value:  return value.is_null() ? glm::vec3{0.0f} : glm::vec3{value[0].get<float>(), value[1].get<float>(), value[2].get<float>()};
        case Geometry_pin_key::vec4_value:
            return value.is_null() ? glm::vec4{0.0f} : glm::vec4{value[0].get<float>(), value[1].get<float>(), value[2].get<float>(), value[3].get<float>()};
        case Geometry_pin_key::material:    return value.is_null() ? std::string{} : value.get<std::string>();
        default:                            ERHE_FATAL("not the type of a group value");
    }
}

[[nodiscard]] auto to_json(const std::size_t key, const Property_value& value) -> json
{
    switch (key) {
        case Geometry_pin_key::float_value: return std::get<float>(value);
        case Geometry_pin_key::int_value:   return std::get<int>(value);
        case Geometry_pin_key::bool_value:  return std::get<bool>(value);
        case Geometry_pin_key::vec3_value: {
            const glm::vec3 v = std::get<glm::vec3>(value);
            return json::array({v.x, v.y, v.z});
        }
        case Geometry_pin_key::vec4_value: {
            const glm::vec4 v = std::get<glm::vec4>(value);
            return json::array({v.x, v.y, v.z, v.w});
        }
        case Geometry_pin_key::material:    return std::get<std::string>(value);
        default:                            ERHE_FATAL("not the type of a group value");
    }
}

[[nodiscard]] auto is_finite(const float value) -> bool { return std::isfinite(value); }
[[nodiscard]] auto is_finite(const glm::vec3& value) -> bool { return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z); }
[[nodiscard]] auto is_finite(const glm::vec4& value) -> bool { return is_finite(glm::vec3{value}) && std::isfinite(value.w); }

template <typename T>
[[nodiscard]] auto accept_finite(const Property_value& value) -> bool
{
    return is_finite(std::get<T>(value)); // JSON has no text for the others
}

[[nodiscard]] auto make_value_metadata() -> Property_metadata
{
    return Property_metadata{
        .flags           = erhe::property::Property_flags::none, // the graph JSON is the serializer
        .ui              = Property_ui{.step = 0.01f, .tooltip = "The value of this instance; without one it follows the default of the group", .label = "Value"},
        .compute_default = [](const Dependency_object& object) -> Property_value { return static_cast<const Group_value&>(object).get_default(); }
    };
}

[[nodiscard]] auto make_material_metadata() -> Property_metadata
{
    Property_metadata metadata = make_value_metadata();
    metadata.ui.reference_item_types = erhe::Item_type::material;
    return metadata;
}

[[nodiscard]] auto group_value_type() -> Owner_type
{
    static const Owner_type s_id = erhe::property::allocate_owner_type(erhe::property::root_owner_type, "Group_value");
    return s_id;
}

// One type for each kind of value: a registered property has one type for all objects of its owner.
[[nodiscard]] auto float_type   () -> Owner_type { static const Owner_type s_id = erhe::property::allocate_owner_type(group_value_type(), "Group_value_float");    return s_id; }
[[nodiscard]] auto int_type     () -> Owner_type { static const Owner_type s_id = erhe::property::allocate_owner_type(group_value_type(), "Group_value_int");      return s_id; }
[[nodiscard]] auto bool_type    () -> Owner_type { static const Owner_type s_id = erhe::property::allocate_owner_type(group_value_type(), "Group_value_bool");     return s_id; }
[[nodiscard]] auto vec3_type    () -> Owner_type { static const Owner_type s_id = erhe::property::allocate_owner_type(group_value_type(), "Group_value_vec3");     return s_id; }
[[nodiscard]] auto vec4_type    () -> Owner_type { static const Owner_type s_id = erhe::property::allocate_owner_type(group_value_type(), "Group_value_vec4");     return s_id; }
[[nodiscard]] auto material_type() -> Owner_type { static const Owner_type s_id = erhe::property::allocate_owner_type(group_value_type(), "Group_value_material"); return s_id; }

[[nodiscard]] auto value_type_of(const std::size_t key) -> Owner_type
{
    switch (key) {
        case Geometry_pin_key::float_value: return float_type();
        case Geometry_pin_key::int_value:   return int_type();
        case Geometry_pin_key::bool_value:  return bool_type();
        case Geometry_pin_key::vec3_value:  return vec3_type();
        case Geometry_pin_key::vec4_value:  return vec4_type();
        case Geometry_pin_key::material:    return material_type();
        default:                            return group_value_type();
    }
}

[[nodiscard]] auto get_drag_step(const Geometry_group_parameter& parameter) -> float
{
    return (parameter.unit == Kit_unit::degrees) ? 0.5f : 0.01f;
}

const Property<float>       s_float_property    = Property<float>      ::register_property("value", float_type(),    make_value_metadata(), accept_finite<float>);
const Property<int>         s_int_property      = Property<int>        ::register_property("value", int_type(),      make_value_metadata());
const Property<bool>        s_bool_property     = Property<bool>       ::register_property("value", bool_type(),     make_value_metadata());
const Property<glm::vec3>   s_vec3_property     = Property<glm::vec3>  ::register_property("value", vec3_type(),     make_value_metadata(), accept_finite<glm::vec3>);
const Property<glm::vec4>   s_vec4_property     = Property<glm::vec4>  ::register_property("value", vec4_type(),     make_value_metadata(), accept_finite<glm::vec4>);
const Property<std::string> s_material_property = Property<std::string>::register_property("value", material_type(), make_material_metadata());

// The owner type whose metadata has the range and step; made once for each, so inputs that state the same share it.
[[nodiscard]] auto stated_type_of(const std::size_t key, const Geometry_group_parameter& parameter) -> Owner_type
{
    ERHE_VERIFY((key == Geometry_pin_key::float_value) || (key == Geometry_pin_key::int_value));
    Property_metadata metadata = make_value_metadata();
    metadata.ui.step = get_drag_step(parameter);
    if (!parameter.labels.empty()) {
        metadata.ui.min = 0.0f;
        metadata.ui.max = static_cast<float>(parameter.labels.size() - 1);
    } else if (parameter.range.has_value()) {
        metadata.ui.min = static_cast<float>(parameter.range->min_value);
        metadata.ui.max = static_cast<float>(parameter.range->max_value);
    }
    static std::map<std::tuple<std::size_t, std::optional<float>, std::optional<float>, std::optional<float>>, Owner_type> s_types;
    const auto [i, is_new] = s_types.try_emplace({key, metadata.ui.min, metadata.ui.max, metadata.ui.step}, erhe::property::root_owner_type);
    if (is_new) {
        const bool                                 is_float = (key == Geometry_pin_key::float_value);
        const erhe::property::Dependency_property& property = is_float ? s_float_property.get() : s_int_property.get();
        i->second = erhe::property::allocate_owner_type(value_type_of(key), is_float ? "Group_value_stated_float" : "Group_value_stated_int");
        const_cast<erhe::property::Dependency_property&>(property).override_metadata(i->second, std::move(metadata));
    }
    return i->second;
}

} // anonymous namespace

Group_value::Group_value(Group_node& node, const std::string& name, const std::size_t key)
    : m_node      {node}
    , m_name      {name}
    , m_key       {key}
    , m_owner_type{value_type_of(key)}
    , m_default   {to_property_value(key, json{})}
{
}

auto Group_value::get_property_owner_type() const -> Owner_type
{
    return m_owner_type;
}

void Group_value::set_parameter(const Geometry_group_parameter& parameter)
{
    m_owner_type = (parameter.labels.empty() && !parameter.range.has_value() && (parameter.unit != Kit_unit::degrees))
        ? value_type_of(m_key)
        : stated_type_of(m_key, parameter);
}

auto Group_value::get_property() const -> const erhe::property::Dependency_property&
{
    switch (m_key) {
        case Geometry_pin_key::float_value: return s_float_property.get();
        case Geometry_pin_key::int_value:   return s_int_property.get();
        case Geometry_pin_key::bool_value:  return s_bool_property.get();
        case Geometry_pin_key::vec3_value:  return s_vec3_property.get();
        case Geometry_pin_key::vec4_value:  return s_vec4_property.get();
        case Geometry_pin_key::material:    return s_material_property.get();
        default:                            ERHE_FATAL("not the type of a group value");
    }
}

auto Group_value::get_name() const -> const std::string&
{
    return m_name;
}

auto Group_value::get_key() const -> std::size_t
{
    return m_key;
}

auto Group_value::is_present() const -> bool
{
    return m_is_present;
}

void Group_value::set_absent()
{
    m_is_present = false;
}

auto Group_value::get_default() const -> const Property_value&
{
    return m_default;
}

void Group_value::take(const json* const value, const json& default_value)
{
    const erhe::property::Dependency_property& property = get_property();
    m_is_present = true;
    m_is_taking  = true;
    if (Property_value new_default = to_property_value(m_key, default_value); !(new_default == m_default)) {
        const Property_value               old_value  = get_value(property);
        const erhe::property::Value_source old_source = get_value_source(property);
        m_default = std::move(new_default);
        refresh_computed_default(property, old_value, old_source);
    }
    if (value == nullptr) {
        if (has_local_value(property)) {
            clear_value(property);
        }
    } else if (const Property_value new_value = to_property_value(m_key, *value); !has_local_value(property) || !(get_value(property) == new_value)) {
        set_value(property, new_value);
    }
    m_is_taking = false;
}

auto Group_value::get_json() const -> std::optional<json>
{
    const erhe::property::Dependency_property& property = get_property();
    return has_local_value(property) ? std::optional<json>{to_json(m_key, get_value(property))} : std::nullopt;
}

void Group_value::on_property_changed(const erhe::property::Property_changed_args&)
{
    if (!m_is_taking) {
        m_node.on_value_changed(*this);
    }
}

namespace {

template <std::size_t N>
[[nodiscard]] auto drag_vector_imgui(const json& value) -> std::optional<json>
{
    std::array<float, N> v{};
    for (std::size_t i = 0; (i < N) && value.is_array(); ++i) {
        v[i] = value[i].get<float>();
    }
    return ImGui::DragScalarN("##value", ImGuiDataType_Float, v.data(), static_cast<int>(N), 0.01f, nullptr, nullptr, "%.3f") ? std::optional<json>{json(v)} : std::nullopt;
}

[[nodiscard]] auto material_imgui(const App_context& context, const Geometry_graph_node& node, const json& value) -> std::optional<json>
{
    const std::string                                                    name            = value.is_string() ? value.get<std::string>() : std::string{};
    const std::vector<std::shared_ptr<erhe::primitive::Material>>* const scene_materials = context.geometry_graph_services->get_materials(node);
    if (scene_materials == nullptr) {
        ImGui::TextUnformatted(name.empty() ? "(no material)" : name.c_str());
        return {};
    }
    const std::vector<std::shared_ptr<erhe::primitive::Material>>& materials = *scene_materials;
    const std::vector<std::shared_ptr<erhe::primitive::Material>>::const_iterator i = std::ranges::find_if(
        materials, [&name](const std::shared_ptr<erhe::primitive::Material>& material) { return material->get_name() == name; }
    );
    const std::shared_ptr<erhe::primitive::Material> current = (i != materials.end()) ? *i : std::shared_ptr<erhe::primitive::Material>{};
    char preview_buffer[128];
    const char* const preview = reference_preview(preview_buffer, current ? current->get_name().c_str() : nullptr, name, "(no material)");
    std::shared_ptr<erhe::primitive::Material> picked;
    if (imgui_item_combo("material", materials, current, preview, picked, node.content_scale(), dropped_item_as<erhe::primitive::Material>)) {
        return json(picked->get_name());
    }
    return {};
}

} // anonymous namespace

auto group_value_imgui(const App_context& context, const Geometry_graph_node& node, const Geometry_group_pin& pin, const json& value) -> std::optional<json>
{
    // Without a range both ends are 0, which ImGui takes as none.
    const Geometry_group_parameter::Range range = pin.parameter.range.value_or(Geometry_group_parameter::Range{});
    switch (pin.key) {
        case Geometry_pin_key::float_value: {
            const char* const format = (pin.parameter.unit == Kit_unit::degrees) ? "%.3f deg" : ((pin.parameter.unit == Kit_unit::meters) ? "%.3f m" : "%.3f");
            float v = value.is_number() ? value.get<float>() : 0.0f;
            const bool is_changed = ImGui::DragFloat(
                "##value", &v, get_drag_step(pin.parameter), static_cast<float>(range.min_value), static_cast<float>(range.max_value), format
            );
            return is_changed ? std::optional<json>{v} : std::nullopt;
        }
        case Geometry_pin_key::int_value: {
            int v = value.is_number() ? value.get<int>() : 0;
            if (!pin.parameter.labels.empty()) {
                return imgui_enum_combo("value", v, pin.parameter.labels, node.content_scale()) ? std::optional<json>{v} : std::nullopt;
            }
            return ImGui::DragInt("##value", &v, 0.1f, static_cast<int>(range.min_value), static_cast<int>(range.max_value)) ? std::optional<json>{v} : std::nullopt;
        }
        case Geometry_pin_key::bool_value: {
            bool v = value.is_boolean() && value.get<bool>();
            return ImGui::Checkbox("##value", &v) ? std::optional<json>{v} : std::nullopt;
        }
        case Geometry_pin_key::vec3_value: return drag_vector_imgui<3>(value);
        case Geometry_pin_key::vec4_value: return drag_vector_imgui<4>(value);
        case Geometry_pin_key::material:   return material_imgui(context, node, value);
        default:                           return {};
    }
}

void group_payload_imgui(const char* const prefix, const std::size_t key, const Geometry_payload& payload)
{
    switch (key) {
        case Geometry_pin_key::float_value: ImGui::Text("%s%.3f", prefix, payload.get_float()); break;
        case Geometry_pin_key::int_value:   ImGui::Text("%s%d", prefix, payload.get_int()); break;
        case Geometry_pin_key::bool_value:  ImGui::Text("%s%s", prefix, payload.get_bool() ? "true" : "false"); break;
        case Geometry_pin_key::vec3_value: {
            const glm::vec3 value = payload.get_vec3();
            ImGui::Text("%s%.3f %.3f %.3f", prefix, value.x, value.y, value.z);
            break;
        }
        case Geometry_pin_key::vec4_value: {
            const glm::vec4 value = payload.get_vec4();
            ImGui::Text("%s%.3f %.3f %.3f %.3f", prefix, value.x, value.y, value.z, value.w);
            break;
        }
        case Geometry_pin_key::material: {
            const std::shared_ptr<erhe::primitive::Material> material = payload.get_material();
            ImGui::Text("%s%s", prefix, material ? material->get_name().c_str() : "(none)");
            break;
        }
        case Geometry_pin_key::geometry: {
            const std::shared_ptr<erhe::geometry::Geometry> geometry = payload.get_geometry();
            if (geometry) {
                ImGui::Text("Vertices: %u Facets: %u", geometry->get_mesh().vertices.nb(), geometry->get_mesh().facets.nb());
            } else {
                ImGui::TextUnformatted("(no geometry)");
            }
            break;
        }
        default: ImGui::Text("%s%s", prefix, payload.has_value() ? "(has a value)" : "(no value)"); break;
    }
}

} // namespace editor
