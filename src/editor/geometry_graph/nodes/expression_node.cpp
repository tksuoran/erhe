#include "geometry_graph/nodes/expression_node.hpp"

#include "editor_log.hpp"
#include "geometry_graph/nodes/formula_inputs.hpp"
#include "graph_editor/graph_editor_widgets.hpp"
#include "graph_editor/graph_node_property_bridge.hpp"
#include "level/kit_field_reader.hpp"

#include "erhe_graph/pin.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <imgui/misc/cpp/imgui_stdlib.h>
#include <nlohmann/json.hpp>

#include <cfloat>
#include <cmath>
#include <string_view>
#include <utility>

namespace editor {

using erhe::property::Formula;
using erhe::property::Property;
using erhe::property::Property_metadata;
using erhe::property::Property_ui;

namespace {

constexpr std::array<std::string_view, Expression_node::c_input_count> c_names{"a", "b", "c", "d", "e", "f", "g", "h"};
constexpr std::array<const char*, Expression_node::c_input_count>      c_labels{"A", "B", "C", "D", "E", "F", "G", "H"};
constexpr std::size_t c_max_formula_length = 1000; // bounds the depth of the compiled tree

[[nodiscard]] auto compile_formula(const std::string_view text, std::string& out_error) -> std::unique_ptr<Formula>
{
    if (text.size() > c_max_formula_length) {
        out_error = fmt::format("the formula has {} characters; it takes {}", text.size(), c_max_formula_length);
        return nullptr;
    }
    std::string              error;
    std::unique_ptr<Formula> formula = Formula::compile(text, c_names, error);
    out_error = formula ? std::string{} : fmt::format("{} in '{}'", error, text);
    return formula;
}

template <std::size_t... I>
[[nodiscard]] auto make_input_properties(std::index_sequence<I...>, const auto& make) -> std::array<Property<float>, sizeof...(I)>
{
    return {make(I)...};
}

} // anonymous namespace

auto Expression_node::property_owner_type() -> erhe::property::Owner_type
{
    static const erhe::property::Owner_type s_id = erhe::property::allocate_owner_type(Graph_editor_node::property_owner_type(), "Expression_node");
    return s_id;
}

auto Expression_node::get_property_owner_type() const -> erhe::property::Owner_type
{
    return property_owner_type();
}

const Property<std::string> Expression_node::formula_property = Property<std::string>::register_member(
    "formula", Expression_node::property_owner_type(), &Expression_node::m_formula,
    Property_metadata{
        .default_value = std::string{"a"},
        .flags         = erhe::property::Property_flags::none, // the graph JSON is the serializer
        .ui            = Property_ui{.group = "Parameters", .tooltip = "One formula over a - h, in the language of property expressions", .label = "Formula"},
        .bridge        = erhe::property::Property_bridge{
            .validate = [](const erhe::property::Dependency_object&, const erhe::property::Property_value& value, std::string& out_error) -> bool {
                return compile_formula(std::get<std::string>(value), out_error) != nullptr;
            }
        }
    },
    [](Expression_node& node) {
        node.compile();
        mark_node_dirty(node);
    }
);

const std::array<Property<float>, Expression_node::c_input_count> Expression_node::input_properties = make_input_properties(
    std::make_index_sequence<Expression_node::c_input_count>{},
    [](const std::size_t i) {
        return Property<float>::register_member<Expression_node, float>(
            c_names[i], Expression_node::property_owner_type(),
            [i](auto& node) -> auto& { return node.m_inputs[i]; },
            Property_metadata{
                .flags = erhe::property::Property_flags::none,
                .ui    = Property_ui{
                    .step         = 0.01f,
                    .group        = "Parameters",
                    .label        = c_labels[i],
                    .visible_when = [i](const erhe::property::Dependency_object& object) -> bool {
                        return static_cast<const Expression_node&>(object).m_compiled->uses(i);
                    }
                }
            },
            mark_node_dirty
        );
    }
);

Expression_node::Expression_node()
    : Geometry_graph_node{"Expression"}
{
    for (const std::string_view name : c_names) {
        make_input_pin(Geometry_pin_key::float_value, name);
    }
    make_output_pin(Geometry_pin_key::float_value, "out");
    compile();
}

auto Expression_node::uses_pin(const erhe::graph::Pin& pin) const -> bool
{
    if (pin.is_source() || m_compiled->uses(pin.get_slot())) {
        return true;
    }
    for (std::size_t i = 0; i < pin.get_slot(); ++i) {
        if (!m_compiled->uses(i) && get_input_pins()[i].get_links().empty()) {
            return false; // another one comes first
        }
    }
    return true;
}

void Expression_node::compile()
{
    std::string error;
    m_compiled = compile_formula(m_formula, error);
    ERHE_VERIFY(m_compiled); // every text that gets here was compiled once
    m_edit = m_formula;
    m_refusal.clear();
}

auto Expression_node::compute(float& out) const -> std::string
{
    std::array<double, c_input_count> values{};
    for (std::size_t i = 0; i < c_input_count; ++i) {
        const float value = get_input(i).get_float(m_inputs[i]);
        if (!std::isfinite(value) && m_compiled->uses(i)) {
            return fmt::format("the input {} is {}", c_names[i], value);
        }
        values[i] = static_cast<double>(value);
    }
    out = static_cast<float>(m_compiled->evaluate(values));
    return std::isfinite(out) ? std::string{} : fmt::format("the result is {}", describe_formula_result(*m_compiled, out));
}

auto Expression_node::makes_draws() const -> bool
{
    return m_compiled->has_draw();
}

void Expression_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    float result = 0.0f;
    set_output(0, compute(result).empty() ? Geometry_payload{.value = result} : Geometry_payload{});
}

auto Expression_node::get_evaluation_problem() const -> std::string
{
    float result = 0.0f;
    return compute(result);
}

auto Expression_node::get_warnings() const -> std::vector<std::string>
{
    std::vector<std::string> warnings = Geometry_graph_node::get_warnings();
    if (!m_refusal.empty()) {
        warnings.push_back(fmt::format("{}; the node keeps '{}'", m_refusal, m_formula));
    }
    if (const std::string problem = get_evaluation_problem(); !problem.empty()) {
        warnings.push_back(fmt::format("No output: {}", problem));
    }
    return warnings;
}

auto Expression_node::get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value>
{
    const std::array<Property<float>, c_input_count>::const_iterator i = std::ranges::find(input_properties, &property, &Property<float>::get_ptr);
    if (i == input_properties.end()) {
        return {};
    }
    const std::size_t slot = static_cast<std::size_t>(i - input_properties.begin());
    return find_linked_property_value(property, {{property, slot, get_input(slot).get_float(m_inputs[slot])}});
}

void Expression_node::imgui()
{
    graph_line();
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::InputText("##formula", &m_edit);
    const float field_width = ImGui::GetItemRectSize().x - (2.0f * ImGui::GetStyle().FramePadding.x);
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        std::string refusal;
        if (compile_formula(m_edit, refusal)) {
            m_formula = m_edit;
            compile();
            mark_dirty();
        } else {
            m_refusal = std::move(refusal); // the text stays in the field for the author to mend
        }
    }
    if (ImGui::CalcTextSize(m_formula.c_str()).x > field_width) { // the field shows a part of it
        graph_wrapped_text(ImGui::GetStyleColorVec4(ImGuiCol_Text), m_formula.c_str());
    }
    for (std::size_t i = 0; i < c_input_count; ++i) {
        const erhe::graph::Pin& pin       = get_input_pins()[i];
        const bool              is_linked = !pin.get_links().empty();
        if (is_pin_shown(pin)) {
            const float value = get_input(i).get_float(m_inputs[i]);
            if (graph_input_row(pin, &m_inputs[i], is_linked ? &value : nullptr, 1)) { mark_dirty(); }
        }
    }
    graph_text_line();
    if (get_output(0).has_value()) {
        ImGui::Text("= %f", static_cast<double>(get_output(0).get_float()));
    } else {
        ImGui::TextUnformatted("no output");
    }
    graph_show_warnings(*this);
}

void Expression_node::write_parameters(nlohmann::json& out) const
{
    out["formula"] = m_formula;
    for (std::size_t i = 0; i < c_input_count; ++i) {
        out[std::string{c_names[i]}] = m_inputs[i];
    }
}

auto Expression_node::refuse_parameters(const nlohmann::json& in) const -> std::string
{
    Expression_node read;
    return read.read_fields(in);
}

auto Expression_node::read_fields(const nlohmann::json& in) -> std::string
{
    std::string                      formula = m_formula;
    std::array<float, c_input_count> inputs  = m_inputs;
    Kit_field_reader                 reader{in};
    reader.read_text("formula", formula);
    for (std::size_t i = 0; i < c_input_count; ++i) {
        reader.read_float(c_names[i].data(), inputs[i]);
    }
    if (std::string refusal = reader.finish(); !refusal.empty()) {
        return refusal;
    }
    if (std::string refusal; !compile_formula(formula, refusal)) {
        return refusal;
    }
    m_inputs  = inputs;
    m_formula = std::move(formula);
    compile();
    return {};
}

void Expression_node::read_parameters(const nlohmann::json& in)
{
    if (std::string refusal = read_fields(in); !refusal.empty()) {
        log_graph_editor->warn("{} node: {}; its fields stay as they were", get_name(), refusal);
        m_refusal = std::move(refusal);
        return;
    }
    mark_dirty();
}

}
