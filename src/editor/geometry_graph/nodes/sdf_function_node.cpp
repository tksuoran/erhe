#include "geometry_graph/nodes/sdf_function_node.hpp"

#include "graph_editor/graph_editor_widgets.hpp"
#include "graph_editor/json_number.hpp"

#include "erhe_graph/link.hpp"
#include "erhe_graph/pin.hpp"
#include "erhe_property/dependency_property.hpp"
#include "erhe_property/enum_info.hpp"
#include "erhe_sdf/sdf_function.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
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

const ImVec4 c_warning_color{1.0f, 0.5f, 0.2f, 1.0f};

constexpr const char* c_band_problem_text = "Parameters use up the narrow band";

[[nodiscard]] auto expected_dimension_text(const erhe::sdf::Sdf_input_descriptor& input) -> const char*
{
    switch (input.dimension) {
        case erhe::sdf::Sdf_accepted_dimension::two:   return "a 2D profile";
        case erhe::sdf::Sdf_accepted_dimension::three: return "a 3D function";
        default:                                       return "a 2D or 3D function";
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
    const std::unordered_map<const erhe::sdf::Sdf_function_descriptor*, erhe::property::Owner_type>::const_iterator i =
        state.owner_types.find(&m_descriptor);
    return (i != state.owner_types.end()) ? i->second : property_owner_type();
}

auto Sdf_function_node::make_label(const erhe::sdf::Sdf_function_descriptor& descriptor) -> std::string
{
    return "SDF Function " + descriptor.label;
}

Sdf_function_node::Sdf_function_node(const erhe::sdf::Sdf_function_descriptor& descriptor)
    : Geometry_graph_node{make_label(descriptor).c_str()}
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

auto Sdf_function_node::find_dimension_problem() const -> std::optional<Dimension_problem>
{
    // The inputs that accept either dimension share one dimension per node (D6).
    bool node_has_2d = false;
    bool node_has_3d = false;
    for (std::size_t i = 0, end = m_descriptor.inputs.size(); i < end; ++i) {
        bool has_2d = false;
        bool has_3d = false;
        bool wrong  = false;
        for (const erhe::graph::Link* link : get_input_pins().at(i).get_links()) {
            const erhe::graph::Pin*    source_pin  = link->get_source();
            const Geometry_graph_node* source_node = dynamic_cast<const Geometry_graph_node*>(source_pin->get_owner_node());
            if (source_node == nullptr) {
                continue;
            }
            const std::shared_ptr<const erhe::sdf::Sdf_function> function = source_node->get_output(source_pin->get_slot()).get_sdf_function();
            if (!function) {
                continue;
            }
            const int dimension = function->get_dimension();
            has_2d = has_2d || (dimension == 2);
            has_3d = has_3d || (dimension == 3);
            wrong  = wrong  || !accepts_dimension(m_descriptor.inputs[i].dimension, dimension);
        }
        if (has_2d && has_3d) {
            return Dimension_problem{.input = i, .mixed = true};
        }
        if (wrong) {
            return Dimension_problem{.input = i, .mixed = false};
        }
        if (m_descriptor.inputs[i].dimension == erhe::sdf::Sdf_accepted_dimension::any) {
            node_has_2d = node_has_2d || has_2d;
            node_has_3d = node_has_3d || has_3d;
            if (node_has_2d && node_has_3d) {
                return Dimension_problem{.input = i, .mixed = true};
            }
        }
    }
    return {};
}

auto Sdf_function_node::find_band_problem(
    const std::span<const std::shared_ptr<const erhe::sdf::Sdf_function>> inputs,
    const erhe::sdf::Sdf_function&                                        output
) const -> std::optional<Band_problem>
{
    // A grid function's clamp reaches every node above it (get_clamp_distance()); the node whose
    // parameters use the trusted band up is the one that warns.
    float band = erhe::sdf::sdf_infinity;
    for (const std::shared_ptr<const erhe::sdf::Sdf_function>& input : inputs) {
        if (input) {
            band = std::min(band, input->get_clamp_distance());
        }
    }
    if (std::isinf(band) || (output.get_clamp_distance() > 0.0f)) {
        return {};
    }
    return Band_problem{.band = band};
}

void Sdf_function_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    // D6: a mixed or wrong-dimension input gives no output.
    m_dimension_problem = find_dimension_problem();
    m_band_problem.reset();
    if (m_dimension_problem.has_value()) {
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

    // A used-up band gives no output, as a dimension mismatch does: the result's values and bounds
    // would come from the clamp plateau (doc/editor/geometry_nodes.md "SDF").
    std::shared_ptr<const erhe::sdf::Sdf_function> output = m_descriptor.make(inputs, parameters);
    m_band_problem = find_band_problem(inputs, *output);
    if (m_band_problem.has_value()) {
        set_output(0, Geometry_payload{});
        return;
    }
    set_output(0, Geometry_payload{.value = std::move(output)});
}

auto Sdf_function_node::get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value>
{
    using erhe::sdf::Sdf_parameter_descriptor;
    const std::vector<Sdf_parameter_descriptor>&                parameters = m_descriptor.parameters;
    const std::vector<Sdf_parameter_descriptor>::const_iterator i          = std::ranges::find_if(
        parameters, [&property](const Sdf_parameter_descriptor& parameter) { return parameter.name == property.get_name(); }
    );
    if (i == parameters.end()) {
        return {};
    }
    const std::size_t                index = static_cast<std::size_t>(i - parameters.begin());
    const std::optional<std::size_t> slot  = get_value_pin_slot(index);
    if (!slot.has_value()) {
        return {};
    }
    const erhe::sdf::Sdf_parameter_value& constant = get_parameter_value(index);
    const Geometry_payload&               input    = get_input(slot.value());
    return (i->type == erhe::sdf::Sdf_parameter_type::float_type)
        ? find_linked_property_value(property, {{property, slot.value(), input.get_float(constant.float_value)}})
        : find_linked_property_value(property, {{property, slot.value(), input.get_vec3(constant.vec3_value)}});
}

void Sdf_function_node::imgui()
{
    using erhe::sdf::Sdf_parameter_type;
    for (std::size_t i = 0, end = m_descriptor.parameters.size(); i < end; ++i) {
        const erhe::sdf::Sdf_parameter_descriptor& parameter = m_descriptor.parameters[i];
        // A reference: a polyline value would allocate on copy; only the edited scalar is copied.
        const erhe::sdf::Sdf_parameter_value&      current   = get_parameter_value(i);
        ImGui::PushID(static_cast<int>(i));
        const char* label = parameter_label(parameter).c_str();
        switch (parameter.type) {
            case Sdf_parameter_type::float_type: {
                float             edited = current.float_value;
                const std::size_t slot   = get_value_pin_slot(i).value();
                if (graph_input_row(get_input_pins()[slot], label, edited, get_input(slot).get_float(edited), Graph_drag{.speed = parameter.step, .min_value = parameter.min_value, .max_value = parameter.max_value})) {
                    set_parameter_value(i, erhe::sdf::Sdf_parameter_value{.float_value = edited});
                    mark_dirty();
                }
                break;
            }
            case Sdf_parameter_type::vec3_type: {
                glm::vec3         edited = current.vec3_value;
                const std::size_t slot   = get_value_pin_slot(i).value();
                if (graph_input_row(get_input_pins()[slot], label, edited, get_input(slot).get_vec3(edited), Graph_drag{.speed = parameter.step, .min_value = parameter.min_value, .max_value = parameter.max_value})) {
                    set_parameter_value(i, erhe::sdf::Sdf_parameter_value{.vec3_value = edited});
                    mark_dirty();
                }
                break;
            }
            case Sdf_parameter_type::int_type: {
                int edited = current.int_value;
                graph_parameter_row(label);
                if (ImGui::DragInt("##int", &edited, 0.1f, static_cast<int>(parameter.min_value), static_cast<int>(parameter.max_value))) {
                    set_parameter_value(i, erhe::sdf::Sdf_parameter_value{.int_value = edited});
                    mark_dirty();
                }
                break;
            }
            case Sdf_parameter_type::enum_type: {
                int edited = current.int_value;
                graph_parameter_row(label);
                if (imgui_enum_combo("##enum", edited, parameter.enum_labels, content_scale())) {
                    set_parameter_value(i, erhe::sdf::Sdf_parameter_value{.int_value = edited});
                    mark_dirty();
                }
                break;
            }
            case Sdf_parameter_type::bool_type: {
                bool flag = (current.int_value != 0);
                graph_line();
                if (ImGui::Checkbox(label, &flag)) {
                    set_parameter_value(i, erhe::sdf::Sdf_parameter_value{.int_value = flag ? 1 : 0});
                    mark_dirty();
                }
                break;
            }
            default: {
                break; // a polyline has no widget
            }
        }
        ImGui::PopID();
    }

    if (m_dimension_problem.has_value()) {
        const erhe::sdf::Sdf_input_descriptor& input = m_descriptor.inputs[m_dimension_problem->input];
        if (m_dimension_problem->mixed) {
            graph_text_line();
            ImGui::TextColored(c_warning_color, "Input %s mixes 2D and 3D functions", input_label(input).c_str());
        } else {
            graph_text_line();
            ImGui::TextColored(c_warning_color, "Input %s needs %s", input_label(input).c_str(), expected_dimension_text(input));
        }
    }
    if (m_band_problem.has_value()) {
        graph_text_line();
        ImGui::TextColored(c_warning_color, "%s of an input (%.3f)", c_band_problem_text, m_band_problem->band);
    }
}

void Sdf_function_node::take_evaluation_state(const Geometry_graph_node& from)
{
    const Sdf_function_node& shadow = static_cast<const Sdf_function_node&>(from);
    m_dimension_problem = shadow.m_dimension_problem;
    m_band_problem      = shadow.m_band_problem;
}

auto Sdf_function_node::get_warnings() const -> std::vector<std::string>
{
    std::vector<std::string> warnings = Geometry_graph_node::get_warnings();
    if (m_dimension_problem.has_value()) {
        const erhe::sdf::Sdf_input_descriptor& input = m_descriptor.inputs[m_dimension_problem->input];
        if (m_dimension_problem->mixed) {
            warnings.push_back(fmt::format("Input {} mixes 2D and 3D functions", input_label(input)));
        } else {
            warnings.push_back(fmt::format("Input {} needs {}", input_label(input), expected_dimension_text(input)));
        }
    }
    if (m_band_problem.has_value()) {
        warnings.push_back(fmt::format("{} of an input ({:.3f})", c_band_problem_text, m_band_problem->band));
    }
    return warnings;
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
    // An absent or mistyped key keeps the current value (partial updates of geometry_graph_set_parameter);
    // a loaded value is clamped to the descriptor range.
    for (std::size_t i = 0, end = m_descriptor.parameters.size(); i < end; ++i) {
        const erhe::sdf::Sdf_parameter_descriptor& parameter = m_descriptor.parameters[i];
        const nlohmann::json::const_iterator entry = in.find(parameter.name);
        if (entry == in.end()) {
            continue;
        }
        erhe::sdf::Sdf_parameter_value value = get_parameter_value(i);
        switch (parameter.type) {
            case Sdf_parameter_type::float_type: {
                if (entry->is_number()) {
                    value.float_value = std::clamp(get_json_number<float>(*entry), parameter.min_value, parameter.max_value);
                }
                break;
            }
            case Sdf_parameter_type::vec3_type: {
                value.vec3_value = glm::clamp(
                    read_vec3(in, parameter.name.c_str(), value.vec3_value),
                    glm::vec3{parameter.min_value},
                    glm::vec3{parameter.max_value}
                );
                break;
            }
            case Sdf_parameter_type::int_type: {
                if (entry->is_number()) {
                    value.int_value = std::clamp(get_json_number<int>(*entry), static_cast<int>(parameter.min_value), static_cast<int>(parameter.max_value));
                }
                break;
            }
            case Sdf_parameter_type::enum_type: {
                // make() casts the index to its operation enumeration, so it stays inside the label table.
                if (entry->is_number() && !parameter.enum_labels.empty()) {
                    value.int_value = std::clamp(get_json_number<int>(*entry), 0, static_cast<int>(parameter.enum_labels.size()) - 1);
                }
                break;
            }
            case Sdf_parameter_type::bool_type: {
                if (entry->is_boolean()) {
                    value.int_value = entry->get<bool>() ? 1 : 0;
                } else if (entry->is_number()) {
                    value.int_value = (get_json_number<int>(*entry) != 0) ? 1 : 0;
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
