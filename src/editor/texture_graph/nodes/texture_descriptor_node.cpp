#include "texture_graph/nodes/texture_descriptor_node.hpp"
#include "texture_graph/embedded_descriptor.hpp"
#include "texture_graph/nodes/texture_node_descriptors.hpp"
#include "texture_graph/texture_graph_expressions.hpp"
#include "texture_graph/texture_graph_properties.hpp"
#include "texture_graph/texture_payload.hpp"
#include "texture_graph/texture_graph_widgets.hpp"

#include "graph_editor/graph_editor_widgets.hpp"
#include "editor_log.hpp"
#include "erhe_property/dependency_property.hpp"
#include "erhe_property/expression.hpp"

#include "erhe_texgen/node_descriptor.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <nlohmann/json.hpp>

#include <cstdint>
#include <cstdio>
#include <initializer_list>
#include <string>
#include <vector>

namespace editor {

namespace {

[[nodiscard]] auto read_points(const nlohmann::json& array) -> std::vector<erhe::texgen::Point_2d>
{
    std::vector<erhe::texgen::Point_2d> points;
    points.reserve(array.size());
    for (const nlohmann::json& point_json : array) {
        points.push_back(erhe::texgen::Point_2d{.x = point_json.value("x", 0.0f), .y = point_json.value("y", 0.0f)});
    }
    return points;
}

// An array of objects whose listed keys are numbers; the reason when it is not.
[[nodiscard]] auto refuse_point_array(const nlohmann::json& array, std::initializer_list<const char*> keys) -> std::string
{
    if (!array.is_array()) {
        return "not an array of points";
    }
    for (const nlohmann::json& point_json : array) {
        if (!point_json.is_object()) {
            return "a point is not an object";
        }
        for (const char* key : keys) {
            if (point_json.contains(key) && !point_json[key].is_number()) {
                return std::string{"a point's '"} + key + "' is not a number";
            }
        }
        if (!point_json.contains("x") || !point_json.contains("y")) {
            return "a point lacks 'x' or 'y'";
        }
    }
    return {};
}

// The reason a point-list value has the wrong shape, empty when it is fine or not a point list.
[[nodiscard]] auto refuse_point_list(const erhe::texgen::Parameter_descriptor& parameter, const nlohmann::json& entry) -> std::string
{
    switch (parameter.kind) {
        case erhe::texgen::Parameter_kind::polygon_parameter: {
            const std::string reason = refuse_point_array(entry, {"x", "y"});
            if (!reason.empty()) {
                return reason;
            }
            return (entry.size() < 3) ? "fewer than 3 points" : "";
        }
        case erhe::texgen::Parameter_kind::splines_parameter: {
            const std::string reason = refuse_point_array(entry, {"x", "y", "width", "offset"});
            if (!reason.empty()) {
                return reason;
            }
            return ((entry.size() % 4) != 0) ? "the point count is not a multiple of 4 (four points per bezier)" : "";
        }
        case erhe::texgen::Parameter_kind::lattice_parameter: {
            if (!entry.is_object() || !entry.contains("size") || !entry.contains("points")) {
                return "not an object with 'size' and 'points'";
            }
            const nlohmann::json& size = entry["size"];
            if (!size.is_array() || (size.size() != 2) || !size[0].is_number_integer() || !size[1].is_number_integer()) {
                return "'size' is not [x, y] of integers";
            }
            for (const nlohmann::json& axis : size) {
                if ((axis.get<std::int64_t>() < 1) || (axis.get<std::int64_t>() > texture_lattice_max_size)) {
                    return "'size' is not [x, y] of integers 1 - " + std::to_string(texture_lattice_max_size);
                }
            }
            const std::string reason = refuse_point_array(entry["points"], {"x", "y"});
            if (!reason.empty()) {
                return reason;
            }
            const int         size_x   = size[0].get<int>();
            const int         size_y   = size[1].get<int>();
            const std::size_t expected = static_cast<std::size_t>((size_x + 1) * (size_y + 1));
            if (entry["points"].size() != expected) {
                return "a lattice of size " + std::to_string(size_x) + " x " + std::to_string(size_y) + " needs " + std::to_string(expected) + " points";
            }
            return {};
        }
        default: {
            return {};
        }
    }
}

} // anonymous namespace

auto texture_points_json(const std::vector<erhe::texgen::Point_2d>& points) -> nlohmann::json
{
    nlohmann::json array = nlohmann::json::array();
    for (const erhe::texgen::Point_2d& point : points) {
        array.push_back({{"x", point.x}, {"y", point.y}});
    }
    return array;
}

auto texture_splines_json(const std::vector<erhe::texgen::Spline_point>& points) -> nlohmann::json
{
    nlohmann::json array = nlohmann::json::array();
    for (const erhe::texgen::Spline_point& point : points) {
        array.push_back({{"x", point.x}, {"y", point.y}, {"width", point.width}, {"offset", point.offset}});
    }
    return array;
}

auto texture_lattice_json(const int size_x, const int size_y, const std::vector<erhe::texgen::Point_2d>& points) -> nlohmann::json
{
    return nlohmann::json{{"size", {size_x, size_y}}, {"points", texture_points_json(points)}};
}

// Deterministic reseed source: a monotonic counter mixed with the node id gives
// a fresh, visibly different pattern on each click without touching the C++ RNG
// (per the environment's determinism rule). The result lands in [0, 1000).
auto texture_graph_next_reseed_value(const std::size_t node_id) -> float
{
    static std::uint32_t s_counter = 0; // UI runs single-threaded, so no atomics
    ++s_counter;
    std::uint32_t h = (s_counter * 2654435761u) ^ (static_cast<std::uint32_t>(node_id) * 40503u);
    h ^= h >> 15;
    h *= 0x2c1b3c6du;
    h ^= h >> 12;
    return static_cast<float>(h % 100000u) * 0.01f;
}

Texture_descriptor_node::Texture_descriptor_node(const erhe::texgen::Node_descriptor& descriptor)
    : Texture_graph_node{descriptor.label.c_str()}
    , m_generic_info    {get_texture_node_generic_info(descriptor.name)}
    , m_descriptor      {&descriptor}
{
    if (m_generic_info != nullptr) {
        m_generic_layout = m_generic_info->layout;
        m_max_arity      = m_generic_info->get_max_arity();
    }
    build_pins_from_descriptor(descriptor);
    init_parameter_values();
    update_parameter_properties();
}

void Texture_descriptor_node::update_parameter_properties()
{
    m_parameter_properties.assign(m_descriptor->parameters.size(), nullptr);
    m_seed_property = nullptr;
    if (m_embedded) {
        return; // properties are registered at startup only, so an embedded descriptor has none
    }
    const erhe::property::Owner_type         owner    = get_property_owner_type();
    const erhe::property::Property_registry& registry = erhe::property::Property_registry::get();
    for (std::size_t i = 0, end = m_descriptor->parameters.size(); i < end; ++i) {
        const erhe::texgen::Parameter_descriptor& parameter = m_descriptor->parameters[i];
        if (texture_parameter_has_property(parameter.kind)) {
            m_parameter_properties[i] = registry.find(owner, parameter.name);
        }
    }
    if (m_descriptor->uses_seed()) {
        m_seed_property = registry.find(owner, "seed");
    }
}

auto Texture_descriptor_node::find_parameter_property(const std::string_view name) const -> const erhe::property::Dependency_property*
{
    if (m_descriptor->uses_seed() && (name == "seed")) {
        return m_seed_property;
    }
    for (std::size_t i = 0, end = m_descriptor->parameters.size(); i < end; ++i) {
        if (m_descriptor->parameters[i].name == name) {
            return m_parameter_properties[i];
        }
    }
    return nullptr;
}

auto Texture_descriptor_node::has_parameter_expression(const std::string_view name) const -> bool
{
    const erhe::property::Dependency_property* property = find_parameter_property(name);
    return (property != nullptr) && get_expression(*property).has_value();
}

void Texture_descriptor_node::write_expressions(nlohmann::json& out) const
{
    nlohmann::json expressions = nlohmann::json::object();
    for (std::size_t i = 0, end = m_descriptor->parameters.size(); i < end; ++i) {
        const erhe::property::Dependency_property* property = m_parameter_properties[i];
        if (property == nullptr) {
            continue;
        }
        if (const std::optional<std::string_view> text = get_expression(*property); text.has_value()) {
            expressions[m_descriptor->parameters[i].name] = std::string{text.value()};
        }
    }
    if (m_seed_property != nullptr) {
        if (const std::optional<std::string_view> text = get_expression(*m_seed_property); text.has_value()) {
            expressions["seed"] = std::string{text.value()};
        }
    }
    if (!expressions.empty()) {
        out[texture_expressions_key] = std::move(expressions);
    }
}

void Texture_descriptor_node::apply_expressions(const nlohmann::json& in)
{
    const nlohmann::json* expressions = (in.contains(texture_expressions_key) && in[texture_expressions_key].is_object()) ? &in[texture_expressions_key] : nullptr;
    if (expressions != nullptr) {
        for (const auto& [name, text] : expressions->items()) {
            if (find_parameter_property(name) == nullptr) {
                log_graph_editor->warn("Texture graph: node '{}' expression for '{}' ignored: the node has no parameter of that name that takes an expression", get_name(), name);
            }
        }
    }
    const auto apply = [this, &in, expressions](const std::string& name, const erhe::property::Dependency_property* property) {
        if (property == nullptr) {
            return;
        }
        const nlohmann::json* text = nullptr;
        if (expressions != nullptr) {
            const nlohmann::json::const_iterator i = expressions->find(name);
            text = (i != expressions->end()) ? &(*i) : nullptr;
        }
        if ((text != nullptr) && text->is_string() && !text->get<std::string>().empty()) {
            // A full parameters JSON carries the value too: installing again evaluates over it.
            if (!set_expression(*property, text->get<std::string>())) {
                return; // logged by set_expression
            }
            const std::string_view error = get_expression_error(*property);
            // An inner node of a group resolves ".." when the group takes the subgraph; the group logs what stays unresolved.
            const bool waits_for_group = (m_enclosing_group == nullptr) && (error.find(fmt::format("{{{}/", texture_enclosing_group_path)) != std::string_view::npos);
            if (!error.empty() && !waits_for_group) {
                log_graph_editor->warn("Texture graph: node '{}' expression '{}' for '{}': {}", get_name(), text->get<std::string>(), name, error);
            }
            return;
        }
        // A value without an expression, or a cleared expression: the parameter is no longer driven.
        if (((text != nullptr) || in.contains(name)) && get_expression(*property).has_value()) {
            const erhe::property::Property_value value = property->get_metadata(get_property_owner_type()).bridge.get(*this);
            static_cast<void>(set_value(*property, value));
        }
    };
    for (std::size_t i = 0, end = m_descriptor->parameters.size(); i < end; ++i) {
        apply(m_descriptor->parameters[i].name, m_parameter_properties[i]);
    }
    apply("seed", m_seed_property);
}

auto Texture_descriptor_node::refuse_expressions(const nlohmann::json& in) const -> std::string
{
    if (!in.contains(texture_expressions_key)) {
        return {};
    }
    const nlohmann::json& expressions = in[texture_expressions_key];
    if (!expressions.is_object()) {
        return "'expressions' must be an object of {parameter: expression text}";
    }
    for (const auto& [name, text] : expressions.items()) {
        const erhe::property::Dependency_property* property = find_parameter_property(name);
        if (property == nullptr) {
            return m_embedded
                ? fmt::format("expression for '{}': a parameter of an embedded descriptor takes no expression", name)
                : fmt::format("expression for '{}': the node has no float, color, enum, bool or size parameter or seed of that name", name);
        }
        if (!text.is_string() && !text.is_null()) {
            return fmt::format("expression for '{}' must be a string, or null or empty to clear it", name);
        }
        if (text.is_string() && !text.get<std::string>().empty()) {
            std::string error;
            if (!erhe::property::validate_expression_text(*property, text.get<std::string>(), error)) {
                return fmt::format("expression '{}' for '{}' rejected: {}", text.get<std::string>(), name, error);
            }
        }
    }
    return {};
}

void Texture_descriptor_node::clear_parameter_expressions()
{
    const auto clear = [this](const erhe::property::Dependency_property* property) {
        if ((property != nullptr) && get_expression(*property).has_value()) {
            const erhe::property::Property_value value = property->get_metadata(get_property_owner_type()).bridge.get(*this);
            static_cast<void>(set_value(*property, value));
        }
    };
    for (const erhe::property::Dependency_property* property : m_parameter_properties) {
        clear(property);
    }
    clear(m_seed_property);
}

void Texture_descriptor_node::begin_driven_widget(const erhe::property::Dependency_property* property) const
{
    if ((property != nullptr) && get_expression(*property).has_value()) {
        ImGui::BeginDisabled(); // the expression drives the value; Node Properties edits the expression
    }
}

void Texture_descriptor_node::end_driven_widget(const erhe::property::Dependency_property* property) const
{
    if ((property == nullptr) || !get_expression(*property).has_value()) {
        return;
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        const std::string_view text  = get_expression(*property).value();
        const std::string_view error = get_expression_error(*property);
        if (error.empty()) {
            ImGui::SetTooltip("= %.*s", static_cast<int>(text.size()), text.data());
        } else {
            ImGui::SetTooltip("= %.*s\n%.*s", static_cast<int>(text.size()), text.data(), static_cast<int>(error.size()), error.data());
        }
    }
}

void Texture_descriptor_node::init_parameter_values()
{
    const erhe::texgen::Node_descriptor& descriptor = *m_descriptor;
    // Initialize the live parameter values from the descriptor defaults. The
    // field of Parameter_value that matters is the one matching the parameter
    // kind; the others stay at their harmless zero defaults.
    m_parameter_values.clear();
    m_parameter_values.resize(descriptor.parameters.size());
    for (std::size_t i = 0, end = descriptor.parameters.size(); i < end; ++i) {
        const erhe::texgen::Parameter_descriptor& parameter = descriptor.parameters[i];
        erhe::texgen::Parameter_value&            value     = m_parameter_values[i];
        switch (parameter.kind) {
            case erhe::texgen::Parameter_kind::float_parameter: value.float_value   = parameter.default_float;         break;
            case erhe::texgen::Parameter_kind::color_parameter: value.color_value   = parameter.default_color;         break;
            case erhe::texgen::Parameter_kind::enum_parameter:  value.enum_index    = parameter.default_enum_index;    break;
            case erhe::texgen::Parameter_kind::bool_parameter:  value.bool_value    = parameter.default_bool;          break;
            case erhe::texgen::Parameter_kind::size_parameter:  value.size_exponent = parameter.default_size_exponent; break;
            case erhe::texgen::Parameter_kind::gradient_parameter: {
                value.gradient_stops         = parameter.default_gradient_stops;
                value.gradient_interpolation = parameter.default_gradient_interpolation;
                break;
            }
            case erhe::texgen::Parameter_kind::curve_parameter: {
                value.curve_points = parameter.default_curve_points;
                break;
            }
            default: break;
        }
    }
    // Point lists start as Compose_node normalizes them (Material Maker's triangle, the regular lattice grid).
    const erhe::texgen::Compose_node defaults{descriptor, 0};
    for (std::size_t i = 0, end = descriptor.parameters.size(); i < end; ++i) {
        const erhe::texgen::Parameter_value& normalized = defaults.get_parameter_value(i);
        erhe::texgen::Parameter_value&       value      = m_parameter_values[i];
        switch (descriptor.parameters[i].kind) {
            case erhe::texgen::Parameter_kind::polygon_parameter: value.polygon_points = normalized.polygon_points; break;
            case erhe::texgen::Parameter_kind::splines_parameter: value.splines_points = normalized.splines_points; break;
            case erhe::texgen::Parameter_kind::lattice_parameter: {
                value.lattice_size_x = normalized.lattice_size_x;
                value.lattice_size_y = normalized.lattice_size_y;
                value.lattice_points = normalized.lattice_points;
                break;
            }
            default: break;
        }
    }
}

Texture_descriptor_node::Texture_descriptor_node(const std::shared_ptr<const Embedded_descriptor>& embedded)
    : Texture_descriptor_node{embedded->descriptor}
{
    m_embedded = embedded;
    // A registered type of the same name says nothing about the graph's own descriptor.
    m_generic_info   = nullptr;
    m_generic_layout = erhe::texgen::Generic_layout{};
    m_max_arity      = 1;
    if (embedded->generic_template.has_value()) {
        m_generic_layout = erhe::texgen::get_generic_layout(embedded->generic_template.value());
        m_max_arity      = texture_node_max_arity(embedded->generic_template.value());
    }
    update_parameter_properties();
}

auto Texture_descriptor_node::get_arity() const -> std::size_t
{
    return m_arity;
}

auto Texture_descriptor_node::get_max_arity() const -> std::size_t
{
    return m_max_arity;
}

auto Texture_descriptor_node::get_generic_layout() const -> const erhe::texgen::Generic_layout&
{
    return m_generic_layout;
}

void Texture_descriptor_node::set_arity(const std::size_t arity)
{
    ERHE_VERIFY((arity >= 1) && (arity <= m_max_arity));
    if (arity == m_arity) {
        return;
    }
    nlohmann::json values = nlohmann::json::object();
    write_parameters(values);
    // Each arity is an owner type of its own: the expressions move to the new arity's properties by name.
    clear_parameter_expressions();
    if (m_embedded) {
        m_embedded_expansion = (arity == 1)
            ? std::shared_ptr<const erhe::texgen::Node_descriptor>{}
            : std::make_shared<const erhe::texgen::Node_descriptor>(erhe::texgen::expand_generic(m_embedded->generic_template.value(), arity));
        m_descriptor = m_embedded_expansion ? m_embedded_expansion.get() : &m_embedded->descriptor;
    } else {
        ERHE_VERIFY(m_generic_info != nullptr);
        m_descriptor = (arity == 1) ? get_texture_node_descriptor(m_descriptor->name) : &m_generic_info->above_arity_1[arity - 2];
    }
    m_arity = arity;
    clear_pins();
    build_pins_from_descriptor(*m_descriptor);
    init_parameter_values();
    update_parameter_properties();
    values.erase("arity");
    // The expressions of the parameters this arity lacks stay in the undo record's parameters.
    if (values.contains(texture_expressions_key)) {
        nlohmann::json& expressions = values[texture_expressions_key];
        std::vector<std::string> dropped;
        for (const auto& [name, text] : expressions.items()) {
            if (find_parameter_property(name) == nullptr) {
                dropped.push_back(name);
            }
        }
        for (const std::string& name : dropped) {
            expressions.erase(name);
        }
    }
    read_parameters(values); // the parameters both arities have keep their values; marks the node dirty
}

auto Texture_descriptor_node::get_embedded_descriptor() const -> const std::shared_ptr<const Embedded_descriptor>&
{
    return m_embedded;
}

void Texture_descriptor_node::evaluate(Texture_graph&)
{
    // Step 2: composition happens at sinks in Step 3; here evaluate() only
    // records how this node's outputs are typed and that this live node is
    // their producer, so downstream nodes and (Step 3) sinks can walk upstream
    // via the payload references with correct types.
    pull_inputs();
    update_sampler_input_error(*m_descriptor);
    for (std::size_t i = 0, end = m_descriptor->outputs.size(); i < end; ++i) {
        Texture_payload payload{};
        payload.source_node  = this;
        payload.output_index = i;
        payload.value_type   = m_descriptor->outputs[i].type;
        set_output(i, payload);
    }
}

auto texture_parameter_widget(
    const erhe::texgen::Parameter_descriptor& parameter,
    erhe::texgen::Parameter_value&            value,
    const float                               content_scale
) -> bool
{
    bool changed = false;
    const char* label = parameter.label.empty() ? parameter.name.c_str() : parameter.label.c_str();
    switch (parameter.kind) {
        case erhe::texgen::Parameter_kind::float_parameter: {
            graph_parameter_row(label);
            if (ImGui::DragFloat("##float", &value.float_value, parameter.step, parameter.min_value, parameter.max_value)) {
                changed = true;
            }
            break;
        }
        case erhe::texgen::Parameter_kind::color_parameter: {
            graph_parameter_row(label);
            // A swatch that opens a real color picker. The picker is a
            // popup, illegal between BeginNode / EndNode, so the widget
            // defers it (see graph_editor_widgets.hpp).
            if (imgui_color_edit("##color", value.color_value.data(), content_scale)) {
                changed = true;
            }
            break;
        }
        case erhe::texgen::Parameter_kind::enum_parameter: {
            std::vector<const char*> names;
            names.reserve(parameter.enum_values.size());
            for (const erhe::texgen::Enum_value& enum_value : parameter.enum_values) {
                names.push_back(enum_value.label.c_str());
            }
            int index = static_cast<int>(value.enum_index);
            graph_parameter_row(label);
            if (imgui_enum_combo(label, index, names.data(), static_cast<int>(names.size()), content_scale)) {
                value.enum_index = static_cast<std::size_t>(index);
                changed = true;
            }
            break;
        }
        case erhe::texgen::Parameter_kind::bool_parameter: {
            graph_parameter_row(label);
            if (ImGui::Checkbox("##bool", &value.bool_value)) {
                changed = true;
            }
            break;
        }
        case erhe::texgen::Parameter_kind::size_parameter: {
            graph_parameter_row(label);
            // The exponent drag shows the texture size it stands for.
            char size_format[32];
            std::snprintf(size_format, sizeof(size_format), "%d (2^%%d)", 1 << value.size_exponent);
            if (ImGui::DragInt("##size", &value.size_exponent, 0.1f, parameter.min_size_exponent, parameter.max_size_exponent, size_format)) {
                changed = true;
            }
            break;
        }
        case erhe::texgen::Parameter_kind::gradient_parameter: {
            graph_text_line();
            ImGui::TextUnformatted(label);
            if (texture_gradient_editor("##gradient", value.gradient_stops, value.gradient_interpolation, content_scale)) {
                changed = true;
            }
            break;
        }
        case erhe::texgen::Parameter_kind::curve_parameter: {
            graph_text_line();
            ImGui::TextUnformatted(label);
            if (texture_curve_editor("##curve", value.curve_points, content_scale)) {
                changed = true;
            }
            break;
        }
        case erhe::texgen::Parameter_kind::polygon_parameter: {
            graph_text_line();
            ImGui::TextUnformatted(label);
            const Polygon_shape shape = parameter.polygon_closed ? Polygon_shape::closed : Polygon_shape::open;
            if (texture_polygon_editor("##polygon", value.polygon_points, shape, content_scale)) {
                changed = true;
            }
            break;
        }
        case erhe::texgen::Parameter_kind::splines_parameter: {
            graph_text_line();
            ImGui::TextUnformatted(label);
            if (texture_splines_editor("##splines", value.splines_points, content_scale)) {
                changed = true;
            }
            break;
        }
        case erhe::texgen::Parameter_kind::lattice_parameter: {
            graph_text_line();
            ImGui::TextUnformatted(label);
            if (texture_lattice_editor("##lattice", value.lattice_size_x, value.lattice_size_y, value.lattice_points, content_scale)) {
                changed = true;
            }
            break;
        }
        default: break;
    }
    return changed;
}

void Texture_descriptor_node::imgui()
{
    for (std::size_t i = 0, end = m_descriptor->parameters.size(); i < end; ++i) {
        ImGui::PushID(static_cast<int>(i));
        begin_driven_widget(m_parameter_properties[i]);
        if (texture_parameter_widget(m_descriptor->parameters[i], m_parameter_values[i], content_scale())) {
            mark_dirty();
        }
        end_driven_widget(m_parameter_properties[i]);
        ImGui::PopID();
    }

    if (m_descriptor->uses_seed()) {
        graph_parameter_row("Seed");
        const ImGuiStyle& style = ImGui::GetStyle();
        const float reseed_width = ImGui::CalcTextSize("Reseed").x + (2.0f * style.FramePadding.x);
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - reseed_width - style.ItemSpacing.x);
        begin_driven_widget(m_seed_property);
        if (ImGui::DragFloat("##seed", &m_seed, 1.0f)) {
            mark_dirty();
        }
        end_driven_widget(m_seed_property);
        ImGui::SameLine();
        if (ImGui::Button("Reseed")) {
            // A new pseudo-random seed; the parameter-edit gesture in
            // node_editor() turns this dirty flag into an undoable operation.
            m_seed = texture_graph_next_reseed_value(get_id());
            mark_dirty();
        }
    }
}

auto Texture_descriptor_node::has_unregistered_parameters() const -> bool
{
    if (m_embedded && (!m_descriptor->parameters.empty() || m_descriptor->uses_seed())) {
        return true;
    }
    for (const erhe::texgen::Parameter_descriptor& parameter : m_descriptor->parameters) {
        if (!texture_parameter_has_property(parameter.kind)) {
            return true;
        }
    }
    return false;
}

void Texture_descriptor_node::unregistered_parameters_imgui(App_context& context)
{
    // The edit gesture of properties_imgui(): one undoable operation when the widget deactivates.
    if (m_committed_parameters.empty()) {
        m_committed_parameters = dump_parameters();
    }
    // Properties are registered at startup only, so an embedded descriptor's parameters are all drawn here.
    for (std::size_t i = 0, end = m_descriptor->parameters.size(); i < end; ++i) {
        if (!m_embedded && texture_parameter_has_property(m_descriptor->parameters[i].kind)) {
            continue;
        }
        ImGui::PushID(static_cast<int>(i));
        if (texture_parameter_widget(m_descriptor->parameters[i], m_parameter_values[i], 1.0f)) {
            mark_dirty();
            m_parameter_edit_in_progress = true;
        }
        ImGui::PopID();
    }
    if (m_embedded && m_descriptor->uses_seed()) {
        graph_line();
        if (ImGui::DragFloat("Seed", &m_seed, 1.0f)) {
            mark_dirty();
            m_parameter_edit_in_progress = true;
        }
    }
    commit_parameter_edit(context);
}

auto Texture_descriptor_node::descriptor() const -> const erhe::texgen::Node_descriptor*
{
    return m_descriptor;
}

auto Texture_descriptor_node::get_property_owner_type() const -> erhe::property::Owner_type
{
    return texture_descriptor_owner_type(m_descriptor);
}

auto Texture_descriptor_node::parameter_value(const std::size_t index) -> erhe::texgen::Parameter_value&
{
    return m_parameter_values.at(index);
}

auto Texture_descriptor_node::parameter_value(const std::size_t index) const -> const erhe::texgen::Parameter_value&
{
    return m_parameter_values.at(index);
}

auto Texture_descriptor_node::is_seeded() const -> bool
{
    return m_descriptor->uses_seed();
}

auto Texture_descriptor_node::refuse_parameters(const nlohmann::json& in) const -> std::string
{
    // An arity change rebuilds the pins, so it is its own operation that handles the links.
    if (in.contains("arity") && (!in["arity"].is_number_integer() || (in["arity"].get<std::int64_t>() != static_cast<std::int64_t>(m_arity)))) {
        return fmt::format("'arity' changes through texture_graph_set_arity, not as a parameter (the node's arity is {})", m_arity);
    }
    for (const erhe::texgen::Parameter_descriptor& parameter : m_descriptor->parameters) {
        if (!in.contains(parameter.name)) {
            continue;
        }
        const std::string reason = refuse_point_list(parameter, in[parameter.name]);
        if (!reason.empty()) {
            return "parameter '" + parameter.name + "': " + reason;
        }
    }
    return refuse_expressions(in);
}

void Texture_descriptor_node::configure(erhe::texgen::Compose_node& compose_node) const
{
    for (std::size_t i = 0, end = m_descriptor->parameters.size(); i < end; ++i) {
        const erhe::texgen::Parameter_descriptor& parameter = m_descriptor->parameters[i];
        const erhe::texgen::Parameter_value&      value     = m_parameter_values[i];
        switch (parameter.kind) {
            case erhe::texgen::Parameter_kind::float_parameter: compose_node.set_float        (parameter.name, value.float_value);   break;
            case erhe::texgen::Parameter_kind::color_parameter: compose_node.set_color        (parameter.name, value.color_value);   break;
            case erhe::texgen::Parameter_kind::enum_parameter:  compose_node.set_enum_index   (parameter.name, value.enum_index);    break;
            case erhe::texgen::Parameter_kind::bool_parameter:  compose_node.set_bool         (parameter.name, value.bool_value);    break;
            case erhe::texgen::Parameter_kind::size_parameter:  compose_node.set_size_exponent(parameter.name, value.size_exponent); break;
            case erhe::texgen::Parameter_kind::gradient_parameter: compose_node.set_gradient(parameter.name, value.gradient_stops, value.gradient_interpolation); break;
            case erhe::texgen::Parameter_kind::curve_parameter:    compose_node.set_curve   (parameter.name, value.curve_points); break;
            case erhe::texgen::Parameter_kind::polygon_parameter:  compose_node.set_polygon (parameter.name, value.polygon_points); break;
            case erhe::texgen::Parameter_kind::splines_parameter:  compose_node.set_splines (parameter.name, value.splines_points); break;
            case erhe::texgen::Parameter_kind::lattice_parameter:  compose_node.set_lattice (parameter.name, value.lattice_size_x, value.lattice_size_y, value.lattice_points); break;
            default: break;
        }
    }
    if (m_descriptor->uses_seed()) {
        compose_node.set_seed(m_seed);
    }
}

void Texture_descriptor_node::write_parameters(nlohmann::json& out) const
{
    if (m_arity != 1) {
        out["arity"] = m_arity; // absent means 1, so a graph without a generic node above arity 1 is written as before
    }
    for (std::size_t i = 0, end = m_descriptor->parameters.size(); i < end; ++i) {
        const erhe::texgen::Parameter_descriptor& parameter = m_descriptor->parameters[i];
        const erhe::texgen::Parameter_value&      value     = m_parameter_values[i];
        const std::string&                        name      = parameter.name;
        switch (parameter.kind) {
            case erhe::texgen::Parameter_kind::float_parameter: out[name] = value.float_value; break;
            case erhe::texgen::Parameter_kind::color_parameter: out[name] = { value.color_value[0], value.color_value[1], value.color_value[2], value.color_value[3] }; break;
            case erhe::texgen::Parameter_kind::enum_parameter:  out[name] = static_cast<int>(value.enum_index); break;
            case erhe::texgen::Parameter_kind::bool_parameter:  out[name] = value.bool_value; break;
            case erhe::texgen::Parameter_kind::size_parameter:  out[name] = value.size_exponent; break;
            case erhe::texgen::Parameter_kind::gradient_parameter: {
                // Object: { "interpolation": int, "stops": [ { "pos": f, "color": [r,g,b,a] }, ... ] }
                nlohmann::json gradient  = nlohmann::json::object();
                gradient["interpolation"] = static_cast<int>(value.gradient_interpolation);
                nlohmann::json stops = nlohmann::json::array();
                for (const erhe::texgen::Gradient_stop& stop : value.gradient_stops) {
                    stops.push_back({
                        {"pos",   stop.position},
                        {"color", { stop.color[0], stop.color[1], stop.color[2], stop.color[3] }}
                    });
                }
                gradient["stops"] = stops;
                out[name] = gradient;
                break;
            }
            case erhe::texgen::Parameter_kind::curve_parameter: {
                // Array: [ { "x": f, "y": f, "l": f, "r": f }, ... ]
                nlohmann::json curve = nlohmann::json::array();
                for (const erhe::texgen::Curve_point& point : value.curve_points) {
                    curve.push_back({
                        {"x", point.x}, {"y", point.y},
                        {"l", point.left_slope}, {"r", point.right_slope}
                    });
                }
                out[name] = curve;
                break;
            }
            case erhe::texgen::Parameter_kind::polygon_parameter: out[name] = texture_points_json (value.polygon_points); break;
            case erhe::texgen::Parameter_kind::splines_parameter: out[name] = texture_splines_json(value.splines_points); break;
            case erhe::texgen::Parameter_kind::lattice_parameter: out[name] = texture_lattice_json(value.lattice_size_x, value.lattice_size_y, value.lattice_points); break;
            default: break;
        }
    }
    if (m_descriptor->uses_seed()) {
        out["seed"] = m_seed;
    }
    write_expressions(out);
}

void Texture_descriptor_node::read_parameters(const nlohmann::json& in)
{
    // A graph load or a paste applies the arity before the node has links; set_arity() verifies that.
    if (in.contains("arity")) {
        const nlohmann::json& arity = in["arity"];
        // A USD file carries it as a signed int.
        const std::int64_t value = arity.is_number_integer() ? arity.get<std::int64_t>() : std::int64_t{0};
        if ((value >= 1) && (value <= static_cast<std::int64_t>(m_max_arity))) {
            set_arity(static_cast<std::size_t>(value));
        } else {
            log_graph_editor->warn("Texture graph: node '{}' arity {} ignored: the type takes 1 to {}", get_name(), arity.dump(), m_max_arity);
        }
    }
    for (std::size_t i = 0, end = m_descriptor->parameters.size(); i < end; ++i) {
        const erhe::texgen::Parameter_descriptor& parameter = m_descriptor->parameters[i];
        erhe::texgen::Parameter_value&            value     = m_parameter_values[i];
        const std::string&                        name      = parameter.name;

        // Gradient migration: a saved colorize graph from before the gradient
        // widget (MVP fixed two-stop version) stored "color_lo" / "color_hi"
        // rather than a "gradient" object. When the gradient key is absent but
        // those two are present, synthesize a two-stop linear gradient from
        // them so old files still load with the intended look.
        if (
            (parameter.kind == erhe::texgen::Parameter_kind::gradient_parameter) &&
            !in.contains(name) &&
            in.contains("color_lo") && in["color_lo"].is_array() && (in["color_lo"].size() == 4) &&
            in.contains("color_hi") && in["color_hi"].is_array() && (in["color_hi"].size() == 4)
        ) {
            erhe::texgen::Gradient_stop lo{.position = 0.0f, .color = {0.0f, 0.0f, 0.0f, 1.0f}};
            erhe::texgen::Gradient_stop hi{.position = 1.0f, .color = {1.0f, 1.0f, 1.0f, 1.0f}};
            for (std::size_t c = 0; c < 4; ++c) {
                lo.color[c] = in["color_lo"][c].get<float>();
                hi.color[c] = in["color_hi"][c].get<float>();
            }
            value.gradient_stops         = {lo, hi};
            value.gradient_interpolation = erhe::texgen::Gradient_interpolation::linear;
            continue;
        }

        if (!in.contains(name)) {
            continue;
        }
        const nlohmann::json& entry = in[name];
        // A malformed point list (a hand-edited file; MCP refuses it first) keeps the current points.
        if (const std::string reason = refuse_point_list(parameter, entry); !reason.empty()) {
            log_graph_editor->warn("Texture graph: node '{}' parameter '{}' ignored: {}", get_name(), name, reason);
            continue;
        }
        switch (parameter.kind) {
            case erhe::texgen::Parameter_kind::float_parameter: {
                value.float_value = entry.get<float>();
                break;
            }
            case erhe::texgen::Parameter_kind::color_parameter: {
                if (entry.is_array() && (entry.size() == 4)) {
                    for (std::size_t c = 0; c < 4; ++c) {
                        value.color_value[c] = entry[c].get<float>();
                    }
                }
                break;
            }
            case erhe::texgen::Parameter_kind::enum_parameter: {
                value.enum_index = static_cast<std::size_t>(entry.get<int>());
                break;
            }
            case erhe::texgen::Parameter_kind::bool_parameter: {
                value.bool_value = entry.get<bool>();
                break;
            }
            case erhe::texgen::Parameter_kind::size_parameter: {
                value.size_exponent = entry.get<int>();
                break;
            }
            case erhe::texgen::Parameter_kind::gradient_parameter: {
                if (entry.is_object() && entry.contains("stops") && entry["stops"].is_array()) {
                    std::vector<erhe::texgen::Gradient_stop> stops;
                    for (const nlohmann::json& stop_json : entry["stops"]) {
                        erhe::texgen::Gradient_stop stop{};
                        stop.position = stop_json.value("pos", 0.0f);
                        if (stop_json.contains("color") && stop_json["color"].is_array() && (stop_json["color"].size() == 4)) {
                            for (std::size_t c = 0; c < 4; ++c) {
                                stop.color[c] = stop_json["color"][c].get<float>();
                            }
                        }
                        stops.push_back(stop);
                    }
                    if (!stops.empty()) {
                        value.gradient_stops = std::move(stops);
                    }
                    value.gradient_interpolation =
                        static_cast<erhe::texgen::Gradient_interpolation>(entry.value("interpolation", 1));
                }
                break;
            }
            case erhe::texgen::Parameter_kind::curve_parameter: {
                if (entry.is_array()) {
                    std::vector<erhe::texgen::Curve_point> points;
                    for (const nlohmann::json& point_json : entry) {
                        erhe::texgen::Curve_point point{};
                        point.x           = point_json.value("x", 0.0f);
                        point.y           = point_json.value("y", 0.0f);
                        point.left_slope  = point_json.value("l", 0.0f);
                        point.right_slope = point_json.value("r", 0.0f);
                        points.push_back(point);
                    }
                    if (!points.empty()) {
                        value.curve_points = std::move(points);
                    }
                }
                break;
            }
            case erhe::texgen::Parameter_kind::polygon_parameter: {
                value.polygon_points = read_points(entry);
                break;
            }
            case erhe::texgen::Parameter_kind::splines_parameter: {
                value.splines_points.clear();
                for (const nlohmann::json& point_json : entry) {
                    value.splines_points.push_back(erhe::texgen::Spline_point{
                        .x      = point_json.value("x", 0.0f),
                        .y      = point_json.value("y", 0.0f),
                        .width  = point_json.value("width", 0.01f),
                        .offset = point_json.value("offset", 0.0f)
                    });
                }
                break;
            }
            case erhe::texgen::Parameter_kind::lattice_parameter: {
                value.lattice_size_x = entry["size"][0].get<int>();
                value.lattice_size_y = entry["size"][1].get<int>();
                value.lattice_points = read_points(entry["points"]);
                break;
            }
            default: break;
        }
    }
    if (m_descriptor->uses_seed() && in.contains("seed")) {
        m_seed = in["seed"].get<float>();
    }
    apply_expressions(in);
    mark_dirty();
}

} // namespace editor
