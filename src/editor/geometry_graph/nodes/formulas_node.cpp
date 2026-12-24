#include "geometry_graph/nodes/formulas_node.hpp"

#include "graph_editor/graph_editor_widgets.hpp"
#include "level/kit_field_reader.hpp"

#include "erhe_graph/pin.hpp"
#include "erhe_imgui/imgui_item_recorder.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <imgui/misc/cpp/imgui_stdlib.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <limits>
#include <span>
#include <utility>

namespace editor {

using erhe::property::Formula;

namespace {

constexpr const char* c_row_form =
    "name = formula, over the inputs and the rows above; int, bool or vec3 (x; y; z) may go before the name.\n"
    "An int is rounded to the nearest: floor() cuts a positive value as a C++ cast does, ceil() a negative one.\n"
    "p.x, p.y and p.z read a vec3 p; single() rounds to a float; draw(seed, k) is the draw k of a seed, from 0 to below 1,\n"
    "draw_int(seed, k, c) the same draw as a whole number from 0 to below c, and stream_draw('name', seed, k) and\n"
    "stream_draw_int('name', seed, k, c) are those of a stream of the seed with a name";

} // anonymous namespace

Formulas_node::Formulas_node()
    : Shown_text_node{"Formulas"}
{
    m_state.inputs.push_back(make_formula_input("a", Geometry_pin_key::float_value, 0.0));
    ERHE_VERIFY(compile({"x = a"}, m_state).empty());
    make_pins();
}

void Formulas_node::make_pins()
{
    for (const Formula_input& input : m_state.inputs) {
        make_input_pin(input.key, input.name);
    }
    for (const Row& row : m_state.rows) {
        make_output_pin(row.key, row.name);
    }
}

auto Formulas_node::parse_row(const std::string& text, Row& out_row, std::array<std::string_view, 3>& out_formulas) -> std::string
{
    if (text.size() > c_max_formula_row_length) {
        return fmt::format("the row has {} characters; it takes {}", text.size(), c_max_formula_row_length);
    }
    const std::string_view view   = text;
    const std::size_t      equals = view.find('=');
    if (equals == std::string_view::npos) {
        return fmt::format("'{}' is not 'name = formula'", text);
    }
    std::string_view name;
    if (std::string refusal = parse_formula_name(view.substr(0, equals), out_row.key, name); !refusal.empty()) {
        return refusal;
    }
    out_row.text = text;
    out_row.edit = text;
    out_row.name = name;
    const std::string_view formulas       = view.substr(equals + 1);
    const std::size_t      wanted_count   = (out_row.key == Geometry_pin_key::vec3_value) ? 3 : 1;
    const std::size_t      formula_count  = static_cast<std::size_t>(std::ranges::count(formulas, ';')) + 1;
    if (formula_count != wanted_count) {
        return fmt::format("'{}' has {} formulas, not {}", name, formula_count, (wanted_count == 3) ? "the three of a vec3, with ; between them" : "one");
    }
    for (std::size_t i = 0, begin = 0; i < wanted_count; ++i) {
        const std::size_t end = std::min(formulas.find(';', begin), formulas.size());
        out_formulas[i] = trim_formula_text(formulas.substr(begin, end - begin));
        begin = end + 1;
    }
    return {};
}

auto Formulas_node::compile(const std::vector<std::string>& texts, State& io_state) -> std::string
{
    if ((io_state.inputs.size() > erhe::graph::max_pin_count) || (texts.size() > erhe::graph::max_pin_count)) {
        return fmt::format("{} inputs and {} rows; it takes {} of each", io_state.inputs.size(), texts.size(), erhe::graph::max_pin_count);
    }
    Formula_names names;
    for (const Formula_input& input : io_state.inputs) {
        if (std::string refusal = names.add(input.name, input.key); !refusal.empty()) {
            return refusal;
        }
    }
    io_state.rows.clear();
    io_state.rows.reserve(texts.size());
    for (const std::string& text : texts) {
        Row&                            row = io_state.rows.emplace_back();
        std::array<std::string_view, 3> formulas;
        if (std::string refusal = parse_row(text, row, formulas); !refusal.empty()) {
            return refusal;
        }
        row.first_value = names.get_value_count();
        for (std::size_t i = 0; i < ((row.key == Geometry_pin_key::vec3_value) ? 3 : 1); ++i) {
            std::string error;
            row.formulas[i] = names.compile(formulas[i], error);
            if (!row.formulas[i]) {
                return fmt::format("the row '{}': {} in '{}'", row.name, error, formulas[i]);
            }
        }
        if (std::string refusal = names.add(row.name, row.key); !refusal.empty()) {
            return refusal;
        }
    }
    return {};
}

auto Formulas_node::make_state(const nlohmann::json& in, State& out) const -> std::string
{
    out.inputs = m_state.inputs;
    std::vector<std::string> texts = get_texts();
    Kit_field_reader         reader{in};
    read_formula_inputs(reader, out.inputs);
    reader.read_texts("rows", texts);
    if (std::string refusal = reader.finish(); !refusal.empty()) {
        return refusal;
    }
    for (Formula_input& input : out.inputs) {
        input.refusal.clear();
    }
    return compile(texts, out);
}

namespace {

template <typename T>
[[nodiscard]] auto get_named_pins(const std::vector<T>& entries) -> std::vector<Named_pin>
{
    std::vector<Named_pin> pins;
    for (const T& entry : entries) {
        pins.push_back(Named_pin{.name = entry.name, .key = entry.key});
    }
    return pins;
}

} // anonymous namespace

auto Formulas_node::find_new_slots(const State& state, New_slots& out_inputs, New_slots& out_outputs) const -> std::string
{
    std::string refusal = find_new_pin_slots(*this, Pin_side::input, 0, get_named_pins(state.inputs), out_inputs);
    return refusal.empty() ? find_new_pin_slots(*this, Pin_side::output, 0, get_named_pins(state.rows), out_outputs) : refusal;
}

auto Formulas_node::adopt(State&& state) -> std::string
{
    New_slots input_slots;
    New_slots output_slots;
    if (std::string refusal = find_new_slots(state, input_slots, output_slots); !refusal.empty()) {
        return refusal;
    }
    const bool keeps_pins =
        has_named_pins(*this, Pin_side::input,  0, get_named_pins(state.inputs)) &&
        has_named_pins(*this, Pin_side::output, 0, get_named_pins(state.rows));
    m_state = std::move(state);
    if (!keeps_pins) {
        remake_pins(input_slots, output_slots, [this]() { make_pins(); });
    }
    mark_dirty();
    return {};
}

auto Formulas_node::compute() -> std::string
{
    const std::vector<Formula_input>& inputs = m_state.inputs;
    std::vector<Row>&                 rows   = m_state.rows;
    m_values.assign(inputs.size() + (3 * rows.size()), 0.0);
    std::string problem;
    for (std::size_t i = 0; i < inputs.size(); ++i) {
        const double value = inputs[i].get_value(get_input(i));
        m_values[i] = value;
        const auto reads = [i](const std::unique_ptr<Formula>& formula) { return formula && formula->uses(i); };
        if (!std::isfinite(value) && problem.empty() && std::ranges::any_of(rows, [&reads](const Row& row) { return std::ranges::any_of(row.formulas, reads); })) {
            problem = fmt::format("the input '{}' is {}", inputs[i].name, value);
        }
    }
    for (std::size_t i = 0; i < rows.size(); ++i) {
        Row&                          row = rows[i];
        const std::span<const double> values{m_values.data(), row.first_value}; // what was there when the row was compiled
        glm::vec3                     result{0.0f};
        bool                          is_good = problem.empty();
        for (int c = 0; (c < 3) && is_good; ++c) {
            if (row.formulas[static_cast<std::size_t>(c)]) {
                result[c] = static_cast<float>(row.formulas[static_cast<std::size_t>(c)]->evaluate(values));
                is_good   = std::isfinite(result[c]);
                if (!is_good) {
                    problem = fmt::format("the row '{}' is {}", row.name, describe_formula_result(*row.formulas[static_cast<std::size_t>(c)], result[c]));
                }
            }
        }
        if (is_good && (row.key == Geometry_pin_key::int_value) && (std::abs(result.x) >= static_cast<float>(std::numeric_limits<int>::max()))) {
            problem = fmt::format("the row '{}' is {}, which is no int", row.name, result.x);
            is_good = false;
        }
        if (!is_good) {
            set_output(i, Geometry_payload{});
            continue;
        }
        double* const value = &m_values[row.first_value]; // what the output gives
        switch (row.key) {
            case Geometry_pin_key::int_value: {
                const int whole = static_cast<int>(std::lround(result.x));
                set_output(i, Geometry_payload{.value = whole});
                *value = static_cast<double>(whole);
                break;
            }
            case Geometry_pin_key::bool_value: {
                set_output(i, Geometry_payload{.value = (result.x != 0.0f)});
                *value = (result.x != 0.0f) ? 1.0 : 0.0;
                break;
            }
            case Geometry_pin_key::vec3_value: {
                set_output(i, Geometry_payload{.value = result});
                std::copy_n(&result.x, 3, value);
                break;
            }
            default: {
                set_output(i, Geometry_payload{.value = result.x});
                *value = static_cast<double>(result.x);
                break;
            }
        }
    }
    return problem;
}

auto Formulas_node::makes_draws() const -> bool
{
    return std::ranges::any_of(m_state.rows, [](const Row& row) {
        return std::ranges::any_of(row.formulas, [](const std::unique_ptr<Formula>& formula) { return formula && formula->has_draw(); });
    });
}

void Formulas_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    m_problem = compute();
}

auto Formulas_node::get_evaluation_problem() const -> std::string
{
    return m_problem;
}

void Formulas_node::take_evaluation_state(const Geometry_graph_node& from)
{
    m_problem = static_cast<const Formulas_node&>(from).m_problem;
}

auto Formulas_node::takes_results_of(const Geometry_graph_node& shadow_node) const -> bool
{
    return has_same_pins(*this, shadow_node);
}

auto Formulas_node::get_input_value(const std::size_t slot) const -> nlohmann::json
{
    return m_state.inputs.at(slot).to_json();
}

void Formulas_node::make_shown(Shown& out) const
{
    if (!m_problem.empty()) {
        out.warnings.push_back(fmt::format("No output: {}", m_problem));
    }
}

auto Formulas_node::get_texts() const -> std::vector<std::string>
{
    std::vector<std::string> texts;
    for (const Row& row : m_state.rows) {
        texts.push_back(row.text);
    }
    return texts;
}

auto Formulas_node::edit_lists(const std::vector<Formula_input>& inputs, const std::vector<std::string>& texts) -> std::string
{
    State state;
    for (const Formula_input& input : inputs) {
        state.inputs.push_back(make_formula_input(input.name, input.key, input.value));
    }
    std::string refusal = compile(texts, state);
    return refusal.empty() ? adopt(std::move(state)) : refusal;
}

// The rows follow a new name.
auto Formulas_node::change_input_text(const std::size_t index, const std::string& text) -> std::string
{
    std::vector<Formula_input> inputs = m_state.inputs;
    if (std::string refusal = change_formula_input(inputs[index], text); !refusal.empty()) {
        return refusal;
    }
    std::vector<std::string> texts = get_texts();
    for (std::string& row : texts) {
        const std::size_t equals = row.find('=');
        row = row.substr(0, equals) + rename_in_formula(std::string_view{row}.substr(equals), m_state.inputs[index].name, inputs[index].name);
    }
    return edit_lists(inputs, texts);
}

void Formulas_node::change_input(const List_change& change)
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

// The rows below follow a new name.
auto Formulas_node::change_row(const std::size_t index, const std::string& text) -> std::string
{
    Row                             row;
    std::array<std::string_view, 3> formulas;
    if (std::string refusal = parse_row(text, row, formulas); !refusal.empty()) {
        return refusal;
    }
    std::vector<std::string> texts  = get_texts();
    const std::string&       before = m_state.rows[index].name;
    texts[index] = text;
    for (std::size_t i = index + 1; (i < texts.size()) && (row.name != before); ++i) {
        const std::size_t equals = texts[i].find('=');
        texts[i] = texts[i].substr(0, equals) + rename_in_formula(std::string_view{texts[i]}.substr(equals), before, row.name);
    }
    return edit_lists(m_state.inputs, texts);
}

void Formulas_node::rows_imgui()
{
    std::optional<std::size_t> changed;
    std::size_t                edited_index = 0;
    List_edit                  edit         = List_edit::none;
    const float                value_width  = ImGui::CalcTextSize("-000.0000").x;
    for (std::size_t i = 0; i < m_state.rows.size(); ++i) {
        Row& row = m_state.rows[i];
        ImGui::PushID(static_cast<int>(i));
        graph_line();
        graph_line_pin(get_output_pins()[i]);
        ImGui::SetNextItemWidth(-(value_width + ImGui::GetStyle().ItemSpacing.x));
        ImGui::InputText("##row", &row.edit);
        erhe::imgui::set_item_debug_label(row.name);
        const float field_width = ImGui::GetItemRectSize().x - (2.0f * ImGui::GetStyle().FramePadding.x);
        if (ImGui::IsItemDeactivatedAfterEdit() && (row.edit != row.text)) {
            changed = i;
        }
        ImGui::SetItemTooltip("%s", c_row_form);
        if (const List_edit item_edit = list_popup_imgui(i, m_state.rows.size()); item_edit != List_edit::none) {
            edit         = item_edit;
            edited_index = i;
        }
        ImGui::SameLine();
        const Geometry_payload& output = get_output(i);
        if (!output.has_value()) {
            ImGui::TextUnformatted("-");
        } else {
            switch (row.key) {
                case Geometry_pin_key::int_value:  ImGui::Text("%d", output.get_int()); break;
                case Geometry_pin_key::bool_value: ImGui::TextUnformatted(output.get_bool() ? "true" : "false"); break;
                case Geometry_pin_key::vec3_value: {
                    const glm::vec3 v = output.get_vec3();
                    ImGui::TextUnformatted("(vec3)");
                    ImGui::SetItemTooltip("%.4f; %.4f; %.4f", static_cast<double>(v.x), static_cast<double>(v.y), static_cast<double>(v.z));
                    break;
                }
                default: ImGui::Text("%.4f", static_cast<double>(output.get_float())); break;
            }
        }
        if (ImGui::CalcTextSize(row.text.c_str()).x > field_width) { // the field shows a part of it
            graph_wrapped_text(ImGui::GetStyleColorVec4(ImGuiCol_Text), row.text.c_str());
        }
        if (!row.refusal.empty()) {
            graph_wrapped_text(ImVec4{1.0f, 0.5f, 0.2f, 1.0f}, row.refusal.c_str());
        }
        ImGui::PopID();
    }
    if (changed.has_value()) {
        const std::string text    = m_state.rows[changed.value()].edit;
        std::string       refusal = change_row(changed.value(), text);
        if (!refusal.empty()) {
            m_state.rows[changed.value()].refusal = std::move(refusal);
        }
    } else if (edit != List_edit::none) {
        std::vector<std::string> texts = get_texts();
        apply_list_edit(texts, edited_index, edit);
        m_list_refusal = edit_lists(m_state.inputs, texts);
    }
}

void Formulas_node::imgui()
{
    change_input(formula_inputs_imgui(*this, m_state.inputs, 0));
    rows_imgui();
    const auto get_free_name = [this](const std::string_view base) {
        std::vector<std::string_view> names;
        for (const Formula_input& input : m_state.inputs) { names.push_back(input.name); }
        for (const Row&           row   : m_state.rows)   { names.push_back(row.name); }
        return make_free_name(base, names);
    };
    graph_line();
    if (ImGui::Button("Add input")) {
        std::vector<Formula_input> inputs = m_state.inputs;
        inputs.push_back(make_formula_input(get_free_name("a"), Geometry_pin_key::float_value, 0.0));
        m_list_refusal = edit_lists(inputs, get_texts());
    }
    ImGui::SameLine();
    if (ImGui::Button("Add row")) {
        std::vector<std::string> texts = get_texts();
        texts.push_back(fmt::format("{} = 0", get_free_name("x")));
        m_list_refusal = edit_lists(m_state.inputs, texts);
    }
    ImGui::SetItemTooltip("%s", "A right click on a row or on the name of an input moves or removes it");
    if (!m_list_refusal.empty()) {
        graph_wrapped_text(ImVec4{1.0f, 0.5f, 0.2f, 1.0f}, m_list_refusal.c_str());
    }
    graph_show_warnings(get_shown().warnings);
}

void Formulas_node::write_parameters(nlohmann::json& out) const
{
    out["inputs"] = write_formula_inputs(m_state.inputs);
    out["rows"]   = get_texts();
}

auto Formulas_node::refuse_parameters(const nlohmann::json& in) const -> std::string
{
    State       state;
    std::string refusal = make_state(in, state);
    New_slots   input_slots;
    New_slots   output_slots;
    return refusal.empty() ? find_new_slots(state, input_slots, output_slots) : refusal;
}

void Formulas_node::read_parameters(const nlohmann::json& in)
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
