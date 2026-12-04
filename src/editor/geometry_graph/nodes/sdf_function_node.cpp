#include "geometry_graph/nodes/sdf_function_node.hpp"

#include "graph_editor/graph_editor_widgets.hpp"

#include "erhe_property/dependency_property.hpp"
#include "erhe_property/enum_info.hpp"
#include "erhe_sdf/sdf_function.hpp"

#include <imgui/imgui.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <deque>
#include <memory>
#include <span>
#include <unordered_map>
#include <vector>

namespace editor {

namespace {

// Registration-side stand-in for a descriptor enum parameter: the values are
// indices into the parameter's enum_labels, no C++ enumeration is behind them.
enum class Sdf_enum_parameter : int {};

// Pointer-stable homes for the Enum_entry tables and Enum_info records the registry references.
class Registration_state
{
public:
    std::unordered_map<const erhe::sdf::Sdf_function_descriptor*, erhe::property::Owner_type> owner_types;
    std::deque<std::vector<erhe::property::Enum_entry>>                                       enum_entries;
    std::deque<erhe::property::Enum_info>                                                     enum_infos;
    bool                                                                                      registered{false};
};

auto registration_state() -> Registration_state&
{
    static Registration_state s_state;
    return s_state;
}

[[nodiscard]] auto make_bridge(const std::size_t parameter_index, const erhe::sdf::Sdf_parameter_type type) -> erhe::property::Property_bridge
{
    using erhe::sdf::Sdf_parameter_type;
    return erhe::property::Property_bridge{
        .get = [parameter_index, type](const erhe::property::Dependency_object& object) -> erhe::property::Property_value {
            const erhe::sdf::Sdf_parameter_value& value = static_cast<const Sdf_function_node&>(object).get_parameter_value(parameter_index);
            switch (type) {
                case Sdf_parameter_type::float_type: return value.float_value;
                case Sdf_parameter_type::vec3_type:  return value.vec3_value;
                case Sdf_parameter_type::int_type:   return value.int_value;
                case Sdf_parameter_type::enum_type:  return erhe::property::Enum_value{static_cast<int32_t>(value.int_value)};
                case Sdf_parameter_type::bool_type:  return (value.int_value != 0);
                default:                             return value.float_value;
            }
        },
        .set = [parameter_index, type](erhe::property::Dependency_object& object, const erhe::property::Property_value& incoming) {
            Sdf_function_node&             node  = static_cast<Sdf_function_node&>(object);
            erhe::sdf::Sdf_parameter_value value = node.get_parameter_value(parameter_index);
            switch (type) {
                case Sdf_parameter_type::float_type: value.float_value = std::get<float>(incoming); break;
                case Sdf_parameter_type::vec3_type:  value.vec3_value  = std::get<glm::vec3>(incoming); break;
                case Sdf_parameter_type::int_type:   value.int_value   = std::get<int>(incoming); break;
                case Sdf_parameter_type::enum_type:  value.int_value   = std::get<erhe::property::Enum_value>(incoming).value; break;
                case Sdf_parameter_type::bool_type:  value.int_value   = std::get<bool>(incoming) ? 1 : 0; break;
                default: return;
            }
            node.set_parameter_value(parameter_index, value);
            node.mark_dirty();
        }
    };
}

void register_descriptor_parameter(
    const erhe::sdf::Sdf_parameter_descriptor& parameter,
    const std::size_t                          parameter_index,
    const erhe::property::Owner_type           owner
)
{
    using erhe::property::Property;
    using erhe::property::Property_metadata;
    using erhe::property::Property_ui;
    using erhe::sdf::Sdf_parameter_type;
    const std::string_view label = parameter.label.empty() ? std::string_view{parameter.name} : std::string_view{parameter.label};
    switch (parameter.type) {
        case Sdf_parameter_type::float_type: {
            static_cast<void>(Property<float>::register_property(
                parameter.name, owner,
                Property_metadata{
                    .default_value = parameter.default_value.float_value,
                    .flags         = erhe::property::Property_flags::none, // the graph JSON is the serializer
                    .ui            = Property_ui{.min = parameter.min_value, .max = parameter.max_value, .step = parameter.step, .group = "Parameters", .label = label},
                    .bridge        = make_bridge(parameter_index, parameter.type)
                }
            ));
            break;
        }
        case Sdf_parameter_type::vec3_type: {
            static_cast<void>(Property<glm::vec3>::register_property(
                parameter.name, owner,
                Property_metadata{
                    .default_value = parameter.default_value.vec3_value,
                    .flags         = erhe::property::Property_flags::none,
                    .ui            = Property_ui{.min = parameter.min_value, .max = parameter.max_value, .step = parameter.step, .group = "Parameters", .label = label},
                    .bridge        = make_bridge(parameter_index, parameter.type)
                }
            ));
            break;
        }
        case Sdf_parameter_type::int_type: {
            static_cast<void>(Property<int>::register_property(
                parameter.name, owner,
                Property_metadata{
                    .default_value = parameter.default_value.int_value,
                    .flags         = erhe::property::Property_flags::none,
                    .ui            = Property_ui{.min = parameter.min_value, .max = parameter.max_value, .group = "Parameters", .label = label},
                    .bridge        = make_bridge(parameter_index, parameter.type)
                }
            ));
            break;
        }
        case Sdf_parameter_type::enum_type: {
            std::vector<erhe::property::Enum_entry> entries;
            entries.reserve(parameter.enum_labels.size());
            for (std::size_t i = 0, end = parameter.enum_labels.size(); i < end; ++i) {
                // Labels view the descriptor table's strings, alive for the process.
                entries.push_back(erhe::property::Enum_entry{parameter.enum_labels[i], static_cast<int32_t>(i)});
            }
            Registration_state& state = registration_state();
            state.enum_entries.push_back(std::move(entries));
            state.enum_infos.emplace_back(std::string_view{parameter.name}, std::span<const erhe::property::Enum_entry>{state.enum_entries.back()});
            static_cast<void>(Property<Sdf_enum_parameter>::register_property(
                parameter.name, owner,
                state.enum_infos.back(),
                Property_metadata{
                    .default_value = erhe::property::Enum_value{static_cast<int32_t>(parameter.default_value.int_value)},
                    .flags         = erhe::property::Property_flags::none,
                    .ui            = Property_ui{.group = "Parameters", .label = label},
                    .bridge        = make_bridge(parameter_index, parameter.type)
                }
            ));
            break;
        }
        case Sdf_parameter_type::bool_type: {
            static_cast<void>(Property<bool>::register_property(
                parameter.name, owner,
                Property_metadata{
                    .default_value = (parameter.default_value.int_value != 0),
                    .flags         = erhe::property::Property_flags::none,
                    .ui            = Property_ui{.group = "Parameters", .label = label},
                    .bridge        = make_bridge(parameter_index, parameter.type)
                }
            ));
            break;
        }
        default: {
            break;
        }
    }
}

[[nodiscard]] auto accepts_dimension(const erhe::sdf::Sdf_accepted_dimension accepted, const int dimension) -> bool
{
    switch (accepted) {
        case erhe::sdf::Sdf_accepted_dimension::three: return dimension == 3;
        case erhe::sdf::Sdf_accepted_dimension::two:   return dimension == 2;
        case erhe::sdf::Sdf_accepted_dimension::any:   return true;
        default:                                       return false;
    }
}

[[nodiscard]] auto input_label(const erhe::sdf::Sdf_input_descriptor& input) -> const std::string&
{
    return input.label.empty() ? input.name : input.label;
}

[[nodiscard]] auto parameter_label(const erhe::sdf::Sdf_parameter_descriptor& parameter) -> const std::string&
{
    return parameter.label.empty() ? parameter.name : parameter.label;
}

[[nodiscard]] auto has_value_pin(const erhe::sdf::Sdf_parameter_type type) -> bool
{
    return (type == erhe::sdf::Sdf_parameter_type::float_type) || (type == erhe::sdf::Sdf_parameter_type::vec3_type);
}

} // anonymous namespace

void register_sdf_function_properties()
{
    Registration_state& state = registration_state();
    if (state.registered) {
        return;
    }
    state.registered = true;
    for (const erhe::sdf::Sdf_function_descriptor& descriptor : erhe::sdf::get_sdf_function_descriptors()) {
        const erhe::property::Owner_type owner = erhe::property::allocate_owner_type(Sdf_function_node::property_owner_type(), descriptor.name);
        state.owner_types.emplace(&descriptor, owner);
        for (std::size_t i = 0, end = descriptor.parameters.size(); i < end; ++i) {
            register_descriptor_parameter(descriptor.parameters[i], i, owner);
        }
    }
}

auto Sdf_function_node::property_owner_type() -> erhe::property::Owner_type
{
    static const erhe::property::Owner_type s_id = erhe::property::allocate_owner_type(Graph_editor_node::property_owner_type(), "Sdf_function_node");
    return s_id;
}

auto Sdf_function_node::get_property_owner_type() const -> erhe::property::Owner_type
{
    const Registration_state& state = registration_state();
    const auto i = state.owner_types.find(&m_descriptor);
    return (i != state.owner_types.end()) ? i->second : property_owner_type();
}

Sdf_function_node::Sdf_function_node(const erhe::sdf::Sdf_function_descriptor& descriptor)
    : Geometry_graph_node{descriptor.label.c_str()}
    , m_descriptor      {descriptor}
    , m_parameter_values{descriptor}
{
    for (const erhe::sdf::Sdf_input_descriptor& input : descriptor.inputs) {
        make_input_pin(Geometry_pin_key::sdf_function, input_label(input), input.link_mode == erhe::sdf::Sdf_link_mode::multi_link);
    }
    for (const erhe::sdf::Sdf_parameter_descriptor& parameter : descriptor.parameters) {
        if (parameter.type == erhe::sdf::Sdf_parameter_type::float_type) {
            make_input_pin(Geometry_pin_key::float_value, parameter_label(parameter));
        } else if (parameter.type == erhe::sdf::Sdf_parameter_type::vec3_type) {
            make_input_pin(Geometry_pin_key::vec3_value, parameter_label(parameter));
        }
    }
    make_output_pin(Geometry_pin_key::sdf_function, "function");
}

auto Sdf_function_node::get_descriptor() const -> const erhe::sdf::Sdf_function_descriptor&
{
    return m_descriptor;
}

auto Sdf_function_node::get_parameter_value(const std::size_t index) const -> const erhe::sdf::Sdf_parameter_value&
{
    return m_parameter_values.get_values()[index];
}

void Sdf_function_node::set_parameter_value(const std::size_t index, const erhe::sdf::Sdf_parameter_value& value)
{
    m_parameter_values.set_value(m_descriptor.parameters.at(index).name, value);
}

auto Sdf_function_node::get_value_pin_slot(const std::size_t parameter_index) const -> std::optional<std::size_t>
{
    if (!has_value_pin(m_descriptor.parameters[parameter_index].type)) {
        return {};
    }
    std::size_t slot = m_descriptor.inputs.size();
    for (std::size_t i = 0; i < parameter_index; ++i) {
        if (has_value_pin(m_descriptor.parameters[i].type)) {
            ++slot;
        }
    }
    return slot;
}

auto Sdf_function_node::find_wrong_dimension_input() const -> std::optional<std::size_t>
{
    for (std::size_t i = 0, end = m_descriptor.inputs.size(); i < end; ++i) {
        const std::shared_ptr<const erhe::sdf::Sdf_function> function = get_input(i).get_sdf_function();
        if (function && !accepts_dimension(m_descriptor.inputs[i].dimension, function->get_dimension())) {
            return i;
        }
    }
    return {};
}

void Sdf_function_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    // D6: an input of the wrong dimension gives no output; imgui() shows the warning from the input payloads.
    if (find_wrong_dimension_input().has_value()) {
        set_output(0, Geometry_payload{});
        return;
    }

    std::vector<std::shared_ptr<const erhe::sdf::Sdf_function>> inputs;
    inputs.reserve(m_descriptor.inputs.size());
    for (std::size_t i = 0, end = m_descriptor.inputs.size(); i < end; ++i) {
        inputs.push_back(get_input(i).get_sdf_function());
    }

    // A connected value pin overrides its parameter; the copy keeps the node's own values untouched.
    erhe::sdf::Sdf_parameter_values parameters = m_parameter_values;
    for (std::size_t i = 0, end = m_descriptor.parameters.size(); i < end; ++i) {
        const std::optional<std::size_t> slot = get_value_pin_slot(i);
        if (!slot.has_value()) {
            continue;
        }
        const Geometry_payload&                    payload   = get_input(slot.value());
        const erhe::sdf::Sdf_parameter_descriptor& parameter = m_descriptor.parameters[i];
        if ((parameter.type == erhe::sdf::Sdf_parameter_type::float_type) && std::holds_alternative<float>(payload.value)) {
            parameters.set_value(parameter.name, erhe::sdf::Sdf_parameter_value{.float_value = payload.get_float()});
        } else if ((parameter.type == erhe::sdf::Sdf_parameter_type::vec3_type) && std::holds_alternative<glm::vec3>(payload.value)) {
            parameters.set_value(parameter.name, erhe::sdf::Sdf_parameter_value{.vec3_value = payload.get_vec3()});
        }
    }

    set_output(0, Geometry_payload{.value = m_descriptor.make(inputs, parameters)});
}

void Sdf_function_node::imgui()
{
    using erhe::sdf::Sdf_parameter_type;
    for (std::size_t i = 0, end = m_descriptor.parameters.size(); i < end; ++i) {
        const erhe::sdf::Sdf_parameter_descriptor& parameter = m_descriptor.parameters[i];
        erhe::sdf::Sdf_parameter_value             value     = get_parameter_value(i);
        bool                                       changed   = false;
        ImGui::PushID(static_cast<int>(i));
        const char* label = parameter_label(parameter).c_str();
        switch (parameter.type) {
            case Sdf_parameter_type::float_type: {
                ImGui::TextUnformatted(label);
                ImGui::SetNextItemWidth(140.0f * content_scale());
                changed = ImGui::DragFloat("##float", &value.float_value, parameter.step, parameter.min_value, parameter.max_value);
                break;
            }
            case Sdf_parameter_type::vec3_type: {
                ImGui::TextUnformatted(label);
                ImGui::SetNextItemWidth(220.0f * content_scale());
                changed = ImGui::DragFloat3("##vec3", &value.vec3_value.x, parameter.step, parameter.min_value, parameter.max_value);
                break;
            }
            case Sdf_parameter_type::int_type: {
                ImGui::TextUnformatted(label);
                ImGui::SetNextItemWidth(140.0f * content_scale());
                changed = ImGui::DragInt("##int", &value.int_value, 0.1f, static_cast<int>(parameter.min_value), static_cast<int>(parameter.max_value));
                break;
            }
            case Sdf_parameter_type::enum_type: {
                const int count = static_cast<int>(parameter.enum_labels.size());
                ImGui::TextUnformatted(label);
                changed = imgui_index_stepper("##enum", value.int_value, count);
                ImGui::SameLine();
                const bool in_range = (value.int_value >= 0) && (value.int_value < count);
                ImGui::TextUnformatted(in_range ? parameter.enum_labels[static_cast<std::size_t>(value.int_value)].c_str() : "?");
                break;
            }
            case Sdf_parameter_type::bool_type: {
                bool flag = (value.int_value != 0);
                changed = ImGui::Checkbox(label, &flag);
                value.int_value = flag ? 1 : 0;
                break;
            }
            default: {
                break;
            }
        }
        ImGui::PopID();
        if (changed) {
            set_parameter_value(i, value);
            mark_dirty();
        }
    }

    // Derived from the input payloads copied back after evaluation (evaluate() runs on the shadow clone).
    const std::optional<std::size_t> wrong_input = find_wrong_dimension_input();
    if (wrong_input.has_value()) {
        const erhe::sdf::Sdf_input_descriptor& input = m_descriptor.inputs[wrong_input.value()];
        const char* expected =
            (input.dimension == erhe::sdf::Sdf_accepted_dimension::two) ? "a 2D profile" : "a 3D function";
        ImGui::TextColored(ImVec4{1.0f, 0.5f, 0.2f, 1.0f}, "Input %s needs %s", input_label(input).c_str(), expected);
    }
}

void Sdf_function_node::write_parameters(nlohmann::json& out) const
{
    using erhe::sdf::Sdf_parameter_type;
    for (std::size_t i = 0, end = m_descriptor.parameters.size(); i < end; ++i) {
        const erhe::sdf::Sdf_parameter_descriptor& parameter = m_descriptor.parameters[i];
        const erhe::sdf::Sdf_parameter_value&      value     = get_parameter_value(i);
        switch (parameter.type) {
            case Sdf_parameter_type::float_type: out[parameter.name] = value.float_value; break;
            case Sdf_parameter_type::vec3_type:  write_vec3(out, parameter.name.c_str(), value.vec3_value); break;
            case Sdf_parameter_type::int_type:   out[parameter.name] = value.int_value; break;
            case Sdf_parameter_type::enum_type:  out[parameter.name] = value.int_value; break;
            case Sdf_parameter_type::bool_type:  out[parameter.name] = (value.int_value != 0); break;
            default: break;
        }
    }
}

void Sdf_function_node::read_parameters(const nlohmann::json& in)
{
    using erhe::sdf::Sdf_parameter_type;
    // An absent or mistyped key keeps the current value (partial updates of geometry_graph_set_parameter).
    for (std::size_t i = 0, end = m_descriptor.parameters.size(); i < end; ++i) {
        const erhe::sdf::Sdf_parameter_descriptor& parameter = m_descriptor.parameters[i];
        const auto entry = in.find(parameter.name);
        if (entry == in.end()) {
            continue;
        }
        erhe::sdf::Sdf_parameter_value value = get_parameter_value(i);
        switch (parameter.type) {
            case Sdf_parameter_type::float_type: {
                if (entry->is_number()) {
                    value.float_value = entry->get<float>();
                }
                break;
            }
            case Sdf_parameter_type::vec3_type: {
                value.vec3_value = read_vec3(in, parameter.name.c_str(), value.vec3_value);
                break;
            }
            case Sdf_parameter_type::int_type: {
                if (entry->is_number()) {
                    value.int_value = std::clamp(entry->get<int>(), static_cast<int>(parameter.min_value), static_cast<int>(parameter.max_value));
                }
                break;
            }
            case Sdf_parameter_type::enum_type: {
                // make() casts the index to its operation enumeration, so it stays inside the label table.
                if (entry->is_number() && !parameter.enum_labels.empty()) {
                    value.int_value = std::clamp(entry->get<int>(), 0, static_cast<int>(parameter.enum_labels.size()) - 1);
                }
                break;
            }
            case Sdf_parameter_type::bool_type: {
                if (entry->is_boolean()) {
                    value.int_value = entry->get<bool>() ? 1 : 0;
                } else if (entry->is_number()) {
                    value.int_value = (entry->get<int>() != 0) ? 1 : 0;
                }
                break;
            }
            default: {
                break;
            }
        }
        set_parameter_value(i, value);
    }
    mark_dirty();
}

}
