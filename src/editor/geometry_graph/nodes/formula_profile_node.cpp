#include "geometry_graph/nodes/formula_profile_node.hpp"

#include "editor_log.hpp"
#include "graph_editor/graph_editor_widgets.hpp"
#include "level/kit_field_reader.hpp"
#include "level/kit_part_blocks.hpp"
#include "level/kit_profile.hpp"

#include "erhe_graph/pin.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <imgui/misc/cpp/imgui_stdlib.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <string_view>
#include <utility>

namespace editor {

using erhe::property::Formula;

namespace {

constexpr std::size_t c_before_slot      = 0;
constexpr std::size_t c_count_slot       = 1;
constexpr std::size_t c_first_input_slot = 2;

[[nodiscard]] auto get_named_pins(const std::vector<Formula_input>& inputs) -> std::vector<Named_pin>
{
    std::vector<Named_pin> pins;
    for (const Formula_input& input : inputs) {
        pins.push_back(Named_pin{.name = input.name, .key = input.key});
    }
    return pins;
}

} // anonymous namespace

Formula_profile_node::Formula_profile_node()
    : Shown_text_node{"Formula Profile"}
{
    ERHE_VERIFY(compile({"0.5; 0", "0.5; 1"}, m_state).empty());
    make_pins();
}

void Formula_profile_node::make_pins()
{
    make_input_pin(Geometry_pin_key::profile,   "before");
    make_input_pin(Geometry_pin_key::int_value, "count");
    for (const Formula_input& input : m_state.inputs) {
        make_input_pin(input.key, input.name);
    }
    make_output_pin(Geometry_pin_key::profile, "profile");
}

auto Formula_profile_node::compile_row(const Formula_names& names, const std::string& text, Row& out_row) -> std::string
{
    if (text.size() > c_max_formula_row_length) {
        return fmt::format("the row has {} characters; it takes {}", text.size(), c_max_formula_row_length);
    }
    std::vector<std::string_view> parts;
    for (std::size_t begin = 0; begin <= text.size(); ) {
        const std::size_t end = std::min(text.find(';', begin), text.size());
        parts.push_back(std::string_view{text}.substr(begin, end - begin));
        begin = end + 1;
    }
    if ((parts.size() < 2) || (parts.size() > 3)) {
        return fmt::format("'{}' is not 'x; y' or 'x; y; slot'", text);
    }
    out_row.text = text;
    out_row.edit = text;
    const std::array<std::unique_ptr<Formula>*, 3> formulas{&out_row.x, &out_row.y, &out_row.slot};
    for (std::size_t i = 0; i < parts.size(); ++i) {
        std::string error;
        *formulas[i] = names.compile(parts[i], error);
        if (!*formulas[i]) {
            return fmt::format("{} in '{}'", error, parts[i]);
        }
    }
    return {};
}

auto Formula_profile_node::compile(const std::vector<std::string>& texts, State& io_state) -> std::string
{
    constexpr std::size_t c_max_input_count = erhe::graph::max_pin_count - c_first_input_slot;
    if (io_state.inputs.size() > c_max_input_count) {
        return fmt::format("{} inputs; it takes {}", io_state.inputs.size(), c_max_input_count);
    }
    if (texts.size() > c_max_kit_profile_points) {
        return fmt::format("{} rows; it takes {}", texts.size(), c_max_kit_profile_points);
    }
    Formula_names names;
    for (const Named_pin& own : {Named_pin{.name = "i", .key = Geometry_pin_key::int_value}, Named_pin{.name = "n", .key = Geometry_pin_key::int_value}}) {
        static_cast<void>(names.add(own.name, own.key));
    }
    for (const Formula_input& input : io_state.inputs) {
        if ((input.name == "before") || (input.name == "count")) {
            return fmt::format("'{}' is an input the node has", input.name);
        }
        if (std::string refusal = names.add(input.name, input.key); !refusal.empty()) {
            return refusal;
        }
    }
    io_state.rows.clear();
    io_state.rows.reserve(texts.size());
    for (const std::string& text : texts) {
        if (std::string refusal = compile_row(names, text, io_state.rows.emplace_back()); !refusal.empty()) {
            return refusal;
        }
    }
    return {};
}

auto Formula_profile_node::add_points(std::vector<glm::vec2>& io_points, std::vector<int>& io_slots) const -> std::string
{
    const int count = get_input(c_count_slot).get_int(m_state.count);
    if (count < 0) {
        return fmt::format("the count is {}", count);
    }
    const std::size_t total = io_points.size() + (static_cast<std::size_t>(count) * m_state.rows.size());
    if (total > c_max_kit_profile_points) {
        return fmt::format("{} points; a profile takes at most {}", total, c_max_kit_profile_points);
    }
    std::vector<double> values{0.0, static_cast<double>(count)}; // i and n, then the inputs
    for (std::size_t k = 0; k < m_state.inputs.size(); ++k) {
        const Formula_input& input = m_state.inputs[k];
        const double         value = input.get_value(get_input(c_first_input_slot + k));
        const std::size_t    index = values.size();
        const auto           reads = [index](const std::unique_ptr<Formula>& formula) { return formula && formula->uses(index); };
        if (!std::isfinite(value) && std::ranges::any_of(m_state.rows, [&reads](const Row& row) { return reads(row.x) || reads(row.y) || reads(row.slot); })) {
            return fmt::format("the input '{}' is {}", input.name, value);
        }
        values.push_back(value);
    }
    if (!io_slots.empty() || std::ranges::any_of(m_state.rows, [](const Row& row) { return static_cast<bool>(row.slot); })) {
        io_slots.resize(total, c_kit_part_own_slot);
    }
    for (int i = 0; i < count; ++i) {
        values[0] = static_cast<double>(i);
        for (std::size_t k = 0, end = m_state.rows.size(); k < end; ++k) {
            const Row&      row = m_state.rows[k];
            const glm::vec2 point{static_cast<float>(row.x->evaluate(values)), static_cast<float>(row.y->evaluate(values))};
            if (!std::isfinite(point.x) || !std::isfinite(point.y)) {
                return fmt::format("the row {} gives ({}, {}) at i = {}", k + 1, point.x, point.y, i);
            }
            if (row.slot) {
                const double slot = std::round(row.slot->evaluate(values));
                if (!(slot >= static_cast<double>(c_kit_part_own_slot)) || !(slot <= static_cast<double>(c_last_kit_part_slot))) {
                    return fmt::format("the row {} gives the slot {} at i = {}; the last is {}", k + 1, slot, i, c_last_kit_part_slot);
                }
                io_slots[io_points.size()] = static_cast<int>(slot);
            }
            io_points.push_back(point);
        }
    }
    return {};
}

void Formula_profile_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    const std::shared_ptr<const Kit_profile> before  = get_input(c_before_slot).get_profile();
    const std::shared_ptr<Kit_profile>       profile = before ? std::make_shared<Kit_profile>(*before) : std::make_shared<Kit_profile>();
    m_problem = add_points(profile->points, profile->slots);
    set_output(0, m_problem.empty() ? Geometry_payload{.value = std::shared_ptr<const Kit_profile>{profile}} : Geometry_payload{});
}

auto Formula_profile_node::get_evaluation_problem() const -> std::string
{
    return m_problem;
}

void Formula_profile_node::take_evaluation_state(const Geometry_graph_node& from)
{
    m_problem = static_cast<const Formula_profile_node&>(from).m_problem;
}

auto Formula_profile_node::takes_results_of(const Geometry_graph_node& shadow_node) const -> bool
{
    return has_same_pins(*this, shadow_node);
}

auto Formula_profile_node::get_input_value(const std::size_t slot) const -> nlohmann::json
{
    switch (slot) {
        case c_before_slot: return {};
        case c_count_slot:  return m_state.count;
        default:            return m_state.inputs.at(slot - c_first_input_slot).to_json();
    }
}

void Formula_profile_node::make_shown(Shown& out) const
{
    const std::shared_ptr<const Kit_profile> before = get_input (c_before_slot).get_profile();
    const std::shared_ptr<const Kit_profile> after  = get_output(0).get_profile();
    out.inputs.push_back(before ? fmt::format("{} points", before->points.size()) : std::string{"none"});
    out.title = after ? fmt::format("= {} points", after->points.size()) : std::string{"no output"};
    if (!m_problem.empty()) {
        out.warnings.push_back(fmt::format("No output: {}", m_problem));
    }
}

auto Formula_profile_node::get_texts() const -> std::vector<std::string>
{
    std::vector<std::string> texts;
    for (const Row& row : m_state.rows) {
        texts.push_back(row.text);
    }
    return texts;
}

auto Formula_profile_node::edit_lists(const std::vector<Formula_input>& inputs, const std::vector<std::string>& texts) -> std::string
{
    State state;
    state.count = m_state.count;
    for (const Formula_input& input : inputs) {
        state.inputs.push_back(make_formula_input(input.name, input.key, input.value));
    }
    std::string refusal = compile(texts, state);
    return refusal.empty() ? adopt(std::move(state)) : refusal;
}

// The rows follow a new name.
auto Formula_profile_node::change_input_text(const std::size_t index, const std::string& text) -> std::string
{
    std::vector<Formula_input> inputs = m_state.inputs;
    if (std::string refusal = change_formula_input(inputs[index], text); !refusal.empty()) {
        return refusal;
    }
    std::vector<std::string> texts = get_texts();
    for (std::string& row : texts) {
        row = rename_in_formula(row, m_state.inputs[index].name, inputs[index].name);
    }
    return edit_lists(inputs, texts);
}

void Formula_profile_node::change_input(const List_change& change)
{
    if (change.edit == List_edit::text) {
        const std::string text    = m_state.inputs[change.index].edit;
        std::string       refusal = change_input_text(change.index, text);
        if (!refusal.empty()) { // the text stays in the field for the author to mend
            m_state.inputs[change.index].refusal = std::move(refusal);
        }
    } else if (change.edit != List_edit::none) {
        std::vector<Formula_input> inputs = m_state.inputs;
        apply_list_edit(inputs, change.index, change.edit);
        m_list_refusal = edit_lists(inputs, get_texts());
    }
}

void Formula_profile_node::rows_imgui()
{
    List_change change;
    for (std::size_t i = 0; i < m_state.rows.size(); ++i) {
        Row& row = m_state.rows[i];
        ImGui::PushID(static_cast<int>(i));
        graph_line();
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputText("##row", &row.edit);
        if (ImGui::IsItemDeactivatedAfterEdit() && (row.edit != row.text)) {
            change = List_change{.index = i, .edit = List_edit::text};
        }
        ImGui::SetItemTooltip("%s", "x; y or x; y; slot, over the inputs, i and n");
        if (const List_edit edit = list_popup_imgui(i, m_state.rows.size()); edit != List_edit::none) {
            change = List_change{.index = i, .edit = edit};
        }
        if (!row.refusal.empty()) {
            graph_wrapped_text(ImGui::GetStyleColorVec4(ImGuiCol_Text), row.refusal.c_str());
        }
        ImGui::PopID();
    }
    if (change.edit == List_edit::none) {
        return;
    }
    std::vector<std::string> texts = get_texts();
    if (change.edit == List_edit::text) {
        texts[change.index] = m_state.rows[change.index].edit;
        std::string refusal = edit_lists(m_state.inputs, texts);
        if (!refusal.empty()) {
            m_state.rows[change.index].refusal = std::move(refusal); // the text stays in the field for the author to mend
        }
        return;
    }
    apply_list_edit(texts, change.index, change.edit);
    m_list_refusal = edit_lists(m_state.inputs, texts);
}

void Formula_profile_node::imgui()
{
    show_input_text(c_before_slot);
    const bool is_count_linked = !get_input_pins()[c_count_slot].get_links().empty();
    int        count           = get_input(c_count_slot).get_int(m_state.count);
    ImGui::BeginDisabled(is_count_linked);
    graph_parameter_row("count");
    graph_line_pin(get_input_pins()[c_count_slot]);
    if (ImGui::DragInt("##count", &count, 0.05f, 0, static_cast<int>(c_max_kit_profile_points), "%d", ImGuiSliderFlags_AlwaysClamp)) {
        m_state.count = count;
        mark_dirty();
    }
    ImGui::SetItemTooltip("%s", "How often the rows run; i counts from 0 and n is the count");
    ImGui::EndDisabled();
    change_input(formula_inputs_imgui(*this, m_state.inputs, c_first_input_slot));
    rows_imgui();
    graph_line();
    if (ImGui::Button("Add input")) {
        std::vector<std::string_view> names;
        for (const Formula_input& input : m_state.inputs) {
            names.push_back(input.name);
        }
        std::vector<Formula_input> inputs = m_state.inputs;
        inputs.push_back(make_formula_input(make_free_name("a", names), Geometry_pin_key::float_value, 0.0));
        m_list_refusal = edit_lists(inputs, get_texts());
    }
    ImGui::SameLine();
    if (ImGui::Button("Add row")) {
        std::vector<std::string> texts = get_texts();
        texts.push_back(texts.empty() ? std::string{"0.5; 0"} : texts.back());
        m_list_refusal = edit_lists(m_state.inputs, texts);
    }
    ImGui::SetItemTooltip("%s", "A right click on a row or on the name of an input moves or removes it");
    if (!m_list_refusal.empty()) {
        graph_wrapped_text(ImVec4{1.0f, 0.5f, 0.2f, 1.0f}, m_list_refusal.c_str());
    }
    const Shown& shown = get_shown();
    graph_text_line();
    ImGui::TextUnformatted(shown.title.c_str());
    graph_show_warnings(shown.warnings);
}

void Formula_profile_node::write_parameters(nlohmann::json& out) const
{
    out["inputs"] = write_formula_inputs(m_state.inputs);
    out["rows"]   = get_texts();
    out["count"]  = m_state.count;
}

auto Formula_profile_node::make_state(const nlohmann::json& in, State& out) const -> std::string
{
    out.inputs = m_state.inputs;
    out.count  = m_state.count;
    std::vector<std::string> texts = get_texts();
    Kit_field_reader         reader{in};
    read_formula_inputs(reader, out.inputs);
    reader.read_texts ("rows",  texts);
    reader.read_int_in("count", 0, static_cast<int>(c_max_kit_profile_points), out.count);
    std::string refusal = reader.finish();
    return refusal.empty() ? compile(texts, out) : refusal;
}

auto Formula_profile_node::adopt(State&& state) -> std::string
{
    const std::vector<Named_pin> pins = get_named_pins(state.inputs);
    New_slots                    input_slots;
    if (std::string refusal = find_new_pin_slots(*this, Pin_side::input, c_first_input_slot, pins, input_slots); !refusal.empty()) {
        return refusal;
    }
    const bool keeps_pins = has_named_pins(*this, Pin_side::input, c_first_input_slot, pins); // which name the state's texts
    m_state = std::move(state);
    if (!keeps_pins) {
        remake_pins(input_slots, New_slots{0}, [this]() { make_pins(); });
    }
    mark_dirty();
    return {};
}

auto Formula_profile_node::refuse_parameters(const nlohmann::json& in) const -> std::string
{
    State       state;
    std::string refusal = make_state(in, state);
    New_slots   input_slots;
    return refusal.empty() ? find_new_pin_slots(*this, Pin_side::input, c_first_input_slot, get_named_pins(state.inputs), input_slots) : refusal;
}

void Formula_profile_node::read_parameters(const nlohmann::json& in)
{
    State       state;
    std::string refusal = make_state(in, state);
    if (refusal.empty()) {
        refusal = adopt(std::move(state));
    }
    if (!refusal.empty()) {
        note_refused_parameters(refusal);
        return;
    }
    m_list_refusal.clear();
}

}
