#include "geometry_graph/nodes/formula_rows_node.hpp"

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
#include <limits>
#include <utility>

namespace editor {

using erhe::property::Formula;

namespace {

[[nodiscard]] auto get_named_pins(const std::vector<Formula_input>& inputs) -> std::vector<Named_pin>
{
    std::vector<Named_pin> pins;
    for (const Formula_input& input : inputs) {
        pins.push_back(Named_pin{.name = input.name, .key = input.key});
    }
    return pins;
}

[[nodiscard]] auto get_width(const std::size_t key) -> std::size_t
{
    return (key == Geometry_pin_key::vec3_value) ? 3 : 1;
}

[[nodiscard]] auto starts_with_word(const std::string_view text, const std::string_view word) -> bool
{
    return text.starts_with(word) && (text.size() > word.size()) && ((text[word.size()] == ' ') || (text[word.size()] == '('));
}

} // anonymous namespace

auto Formula_rows_node::Row::uses(const std::size_t first, const std::size_t count) const -> bool
{
    for (std::size_t index = first; index < (first + count); ++index) {
        const auto reads = [index](const std::unique_ptr<Formula>& formula) { return formula && formula->uses(index); };
        if (std::ranges::any_of(formulas, reads) || reads(slot) || reads(condition)) {
            return true;
        }
    }
    return false;
}

Formula_rows_node::Formula_rows_node(const Formula_rows_form& form)
    : Shown_text_node{form.title}
    , m_form         {form}
{
    State state;
    ERHE_VERIFY(compile({form.new_rows[0], form.new_rows[1]}, state).empty());
    m_rows        = std::move(state.rows);
    m_value_count = state.value_count;
    make_pins();
}

void Formula_rows_node::make_pins()
{
    for (const Named_pin& own : m_form.own_inputs) {
        make_input_pin(own.key, own.name);
    }
    for (const Formula_input& input : m_inputs) {
        make_input_pin(input.key, input.name);
    }
    make_output_pin(m_form.output.key, m_form.output.name);
}

auto Formula_rows_node::has_around() const -> bool
{
    return m_form.indices.size() > c_j;
}

auto Formula_rows_node::parse_row(const std::string& text, Row& out_row, Row_parts& out_parts) const -> std::string
{
    if (text.size() > c_max_formula_row_length) {
        return fmt::format("the row has {} characters; it takes {}", text.size(), c_max_formula_row_length);
    }
    out_row.text = text;
    out_row.edit = text;
    std::string_view formulas = trim_formula_text(text);
    if (const std::size_t equals = formulas.find('='); equals != std::string_view::npos) {
        std::string_view name;
        if (std::string refusal = parse_formula_name(formulas.substr(0, equals), out_row.key, name); !refusal.empty()) {
            return refusal;
        }
        out_row.name = name;
        formulas     = formulas.substr(equals + 1);
    } else if (starts_with_word(formulas, "if")) {
        const std::size_t colon = formulas.find(':');
        if (colon == std::string_view::npos) {
            return fmt::format("'{}' has no ':' after its condition", text);
        }
        out_parts.condition = trim_formula_text(formulas.substr(2, colon - 2));
        formulas            = formulas.substr(colon + 1);
        if (out_parts.condition.empty()) {
            return fmt::format("'{}' has no condition after 'if'", text);
        }
    }
    formulas = trim_formula_text(formulas);
    if (out_row.name.empty() && (m_form.slot == Formula_rows_slot::before) && starts_with_word(formulas, "slot")) {
        const std::size_t colon = formulas.find(':');
        if (colon == std::string_view::npos) {
            return fmt::format("'{}' has no ':' after its slot", text);
        }
        out_parts.slot = trim_formula_text(formulas.substr(4, colon - 4));
        formulas       = trim_formula_text(formulas.substr(colon + 1));
    }
    for (std::size_t k = 0; out_row.name.empty() && (k < m_form.words.size()); ++k) {
        const std::string_view word = m_form.words[k].name;
        if (starts_with_word(formulas, word)) {
            out_row.word = k + 1;
            formulas     = formulas.substr(word.size());
            break;
        }
    }
    for (std::size_t begin = 0; begin <= formulas.size(); ) {
        const std::size_t end = std::min(formulas.find(';', begin), formulas.size());
        out_parts.formulas.push_back(trim_formula_text(formulas.substr(begin, end - begin)));
        begin = end + 1;
    }
    const std::size_t count = out_parts.formulas.size();
    if (!out_row.name.empty()) {
        const std::size_t wanted = get_width(out_row.key);
        return (count == wanted)
            ? std::string{}
            : fmt::format("'{}' has {} formulas, not {}", out_row.name, count, (wanted == 3) ? "the three of a vec3, with ; between them" : "one");
    }
    const std::size_t least = (out_row.word > 0) ? m_form.words[out_row.word - 1].least_count : m_form.coordinate_count;
    const std::size_t most  = std::max(m_form.most_formulas, m_form.coordinate_count + ((m_form.slot == Formula_rows_slot::after) ? 1 : 0));
    return ((count < least) || (count > most)) ? fmt::format("'{}' is not {}", text, m_form.row_form) : std::string{};
}

auto Formula_rows_node::compile(const std::vector<std::string>& texts, State& io_state) const -> std::string
{
    const std::size_t max_input_count = erhe::graph::max_pin_count - m_form.own_inputs.size();
    if (io_state.inputs.size() > max_input_count) {
        return fmt::format("{} inputs; it takes {}", io_state.inputs.size(), max_input_count);
    }
    if (texts.size() > c_max_kit_profile_points) {
        return fmt::format("{} rows; it takes {}", texts.size(), c_max_kit_profile_points);
    }
    const auto is_word = [this](const std::string_view name) {
        return ((m_form.slot == Formula_rows_slot::before) && (name == "slot")) || std::ranges::find(m_form.words, name, &Formula_row_word::name) != m_form.words.end();
    };
    Formula_names names;
    for (const Named_pin& index : m_form.indices) {
        static_cast<void>(names.add(index.name, index.key));
    }
    for (const Formula_input& input : io_state.inputs) {
        if (std::ranges::find(m_form.own_inputs, std::string_view{input.name}, &Named_pin::name) != m_form.own_inputs.end()) {
            return fmt::format("'{}' is an input the node has", input.name);
        }
        if (is_word(input.name)) {
            return fmt::format("'{}' is a word of the rows", input.name);
        }
        if (std::string refusal = names.add(input.name, input.key); !refusal.empty()) {
            return refusal;
        }
    }
    // The names first: a row may read one below it, for its value of the index before.
    std::vector<Row_parts> parts(texts.size());
    io_state.rows.clear();
    io_state.rows.reserve(texts.size());
    for (std::size_t i = 0; i < texts.size(); ++i) {
        Row& row = io_state.rows.emplace_back();
        if (std::string refusal = parse_row(texts[i], row, parts[i]); !refusal.empty()) {
            return refusal;
        }
        if (!row.name.empty()) {
            if (is_word(row.name)) {
                return fmt::format("'{}' is a word of the rows", row.name);
            }
            row.first_value = names.get_value_count();
            if (std::string refusal = names.add(row.name, row.key); !refusal.empty()) {
                return refusal;
            }
        }
    }
    io_state.value_count = names.get_value_count();
    for (std::size_t i = 0; i < texts.size(); ++i) {
        Row&       row         = io_state.rows[i];
        const auto compile_one = [&names, &row](const std::string_view text, std::unique_ptr<Formula>& out_formula) -> std::string {
            std::string error;
            out_formula = names.compile(text, error);
            if (out_formula) {
                return {};
            }
            return row.name.empty() ? fmt::format("{} in '{}'", error, text) : fmt::format("the row '{}': {} in '{}'", row.name, error, text);
        };
        std::string refusal = parts[i].condition.empty() ? std::string{} : compile_one(parts[i].condition, row.condition);
        if (refusal.empty() && !parts[i].slot.empty()) {
            refusal = compile_one(parts[i].slot, row.slot);
        }
        for (std::size_t k = 0; refusal.empty() && (k < parts[i].formulas.size()); ++k) {
            refusal = compile_one(parts[i].formulas[k], row.formulas.emplace_back());
        }
        if (!refusal.empty()) {
            return refusal;
        }
    }
    return has_around() ? find_around_rows(io_state.rows) : std::string{};
}

auto Formula_rows_node::find_around_rows(std::vector<Row>& io_rows) const -> std::string
{
    const auto reads_row = [](const Row& row, const Row& named) { return row.uses(named.first_value, get_width(named.key)); };
    for (bool is_changed = true; is_changed; ) {
        is_changed = false;
        for (Row& row : io_rows) {
            if (row.name.empty() || row.is_around) {
                continue;
            }
            row.is_around = row.uses(c_j, 1) || std::ranges::any_of(io_rows, [&row, &reads_row](const Row& named) { return named.is_around && reads_row(row, named); });
            is_changed    = is_changed || row.is_around;
        }
    }
    for (std::size_t i = 0; i < io_rows.size(); ++i) {
        Row& row = io_rows[i];
        for (std::size_t k = i; row.is_around && (k < io_rows.size()); ++k) {
            if (io_rows[k].is_around && reads_row(row, io_rows[k])) {
                return fmt::format("the row '{}' depends on j and reads '{}', which is not above it: only a row without j keeps its value for the next index", row.name, io_rows[k].name);
            }
        }
        for (std::size_t k = io_rows.size(); row.name.empty() && (k-- > 0); ) {
            const Row& named = io_rows[k];
            if (named.is_around && (reads_row(row, named) || std::ranges::any_of(row.around_rows, [&](const std::size_t other) { return reads_row(io_rows[other], named); }))) {
                row.around_rows.push_back(k);
            }
        }
        std::ranges::reverse(row.around_rows);
    }
    return {};
}

auto Formula_rows_node::set_values(const int count, const int around, const Kit_profile* const over) -> std::string
{
    m_values.assign(m_value_count, 0.0);
    m_values[c_n] = static_cast<double>(count);
    if (has_around()) {
        m_values[c_m] = static_cast<double>(around);
        if ((over == nullptr) && std::ranges::any_of(m_rows, [](const Row& row) { return row.uses(c_p, 3); })) {
            return "a row reads p, the point of a profile: link one to 'over'";
        }
    }
    std::size_t index = 0;
    for (const Named_pin& own : m_form.indices) {
        index += get_width(own.key);
    }
    for (std::size_t k = 0; k < m_inputs.size(); ++k, ++index) {
        const double value = m_inputs[k].get_value(get_input(m_form.own_inputs.size() + k));
        if (!std::isfinite(value) && std::ranges::any_of(m_rows, [index](const Row& row) { return row.uses(index, 1); })) {
            return fmt::format("the input '{}' is {}", m_inputs[k].name, value);
        }
        m_values[index] = value;
    }
    return {};
}

auto Formula_rows_node::run_named_row(Row& row) -> std::string
{
    std::array<float, 3> result{};
    for (std::size_t c = 0, end = get_width(row.key); c < end; ++c) {
        result[c] = static_cast<float>(row.formulas[c]->evaluate(m_values));
        if (!std::isfinite(result[c])) {
            return fmt::format("the row '{}' is {}", row.name, describe_formula_result(*row.formulas[c], result[c]));
        }
    }
    double* const value = &m_values[row.first_value];
    switch (row.key) {
        case Geometry_pin_key::int_value: {
            if (std::abs(result[0]) >= static_cast<float>(std::numeric_limits<int>::max())) {
                return fmt::format("the row '{}' is {}, which is no int", row.name, result[0]);
            }
            *value = static_cast<double>(std::lround(result[0]));
            break;
        }
        case Geometry_pin_key::bool_value: *value = (result[0] != 0.0f) ? 1.0 : 0.0; break;
        default:                           std::copy_n(result.begin(), get_width(row.key), value); break;
    }
    return {};
}

auto Formula_rows_node::run_row(const std::size_t row_index, const std::size_t i, const std::size_t j) -> std::string
{
    const Row& row = m_rows[row_index];
    for (const std::size_t index : row.around_rows) {
        if (std::string problem = run_named_row(m_rows[index]); !problem.empty()) {
            return problem;
        }
    }
    if (row.condition) {
        const double condition = row.condition->evaluate(m_values);
        if (!std::isfinite(condition)) {
            return fmt::format("the condition of the row {} is {}", row_index + 1, describe_formula_result(*row.condition, condition));
        }
        if (condition == 0.0) {
            return {};
        }
    }
    m_row_values.clear();
    for (const std::unique_ptr<Formula>& formula : row.formulas) {
        m_row_values.push_back(formula->evaluate(m_values));
        if (std::isnan(m_row_values.back()) && !formula->get_problem().empty()) { // a formula with a problem gives a NaN
            return fmt::format("the row {} is {}", row_index + 1, describe_formula_result(*formula, m_row_values.back()));
        }
    }
    return take_row(Row_result{.row = row_index, .word = row.word, .i = i, .j = j, .slot = row.slot ? std::optional<double>{row.slot->evaluate(m_values)} : std::nullopt, .values = m_row_values});
}

void Formula_rows_node::begin_rows(const std::size_t total)
{
    m_points.clear();
    m_slots.clear();
    m_points.reserve(total);
}

auto Formula_rows_node::take_row(const Row_result& result) -> std::string
{
    glm::vec3 point{0.0f};
    for (std::size_t c = 0; c < m_form.coordinate_count; ++c) {
        point[static_cast<glm::length_t>(c)] = static_cast<float>(result.values[c]);
    }
    if (!std::isfinite(point.x) || !std::isfinite(point.y) || !std::isfinite(point.z)) {
        return (m_form.coordinate_count == 3)
            ? fmt::format("the row {} gives ({}, {}, {})", result.row + 1, point.x, point.y, point.z)
            : fmt::format("the row {} gives ({}, {})", result.row + 1, point.x, point.y);
    }
    if (result.values.size() > m_form.coordinate_count) {
        m_slots.resize(m_points.size() + 1, c_kit_part_own_slot);
        if (std::string problem = read_slot(result.row, result.values.back(), m_slots.back()); !problem.empty()) {
            return problem;
        }
    }
    m_points.push_back(point);
    return {};
}

auto Formula_rows_node::read_slot(const std::size_t row, const double value, int& out_slot) -> std::string
{
    const double slot = std::round(value);
    if (!(slot >= static_cast<double>(c_kit_part_own_slot)) || !(slot <= static_cast<double>(c_last_kit_part_slot))) {
        return fmt::format("the row {} gives the slot {} (the last is {})", row + 1, slot, c_last_kit_part_slot);
    }
    out_slot = static_cast<int>(slot);
    return {};
}

void Formula_rows_node::check_own_fields(Kit_field_reader&) const
{
}

void Formula_rows_node::take_own_fields(Kit_field_reader&)
{
}

auto Formula_rows_node::get_own_field(std::size_t) const -> nlohmann::json
{
    return nullptr;
}

auto Formula_rows_node::run_rows(const int count, const int around, const std::shared_ptr<const Kit_profile>& over) -> std::string
{
    const bool was_run = std::exchange(m_is_run, false);
    for (const auto& [name, value] : {std::pair{"count", count}, std::pair{"around", around}}) {
        if ((value < 0) || (static_cast<std::size_t>(value) > m_form.max_points)) {
            return fmt::format("the {} is {}; it is from 0 to {}", name, value, m_form.max_points);
        }
    }
    const std::size_t row_count = static_cast<std::size_t>(std::ranges::count_if(m_rows, [](const Row& row) { return row.name.empty(); }));
    const std::size_t total     = static_cast<std::size_t>(count) * static_cast<std::size_t>(around) * row_count; // where no condition leaves one out
    if (total > m_form.max_points) {
        return fmt::format("{} {}; {} takes at most {}", total, m_form.item, m_form.list, m_form.max_points);
    }
    if (std::string problem = set_values(count, around, over.get()); !problem.empty()) {
        return problem;
    }
    if (was_run && (m_values == m_run_values) && (over == m_run_over)) {
        m_is_run = true;
        return {};
    }
    m_run_values = m_values;
    m_run_over   = over;
    begin_rows(total);
    for (int i = 0; i < count; ++i) {
        m_values[c_i] = static_cast<double>(i);
        if (over) {
            const glm::vec2& p = over->points[static_cast<std::size_t>(i)];
            m_values[c_p]     = static_cast<double>(p.x);
            m_values[c_p + 1] = static_cast<double>(p.y);
        }
        for (Row& row : m_rows) {
            if (!row.name.empty() && !row.is_around) {
                if (const std::string problem = run_named_row(row); !problem.empty()) {
                    return fmt::format("{} at i = {}", problem, i);
                }
            }
        }
        for (std::size_t k = 0, end = m_rows.size(); k < end; ++k) {
            for (int j = 0; m_rows[k].name.empty() && (j < around); ++j) {
                if (has_around()) {
                    m_values[c_j] = static_cast<double>(j);
                }
                if (const std::string problem = run_row(k, static_cast<std::size_t>(i), static_cast<std::size_t>(j)); !problem.empty()) {
                    return (around > 1) ? fmt::format("{} at i = {}, j = {}", problem, i, j) : fmt::format("{} at i = {}", problem, i);
                }
            }
        }
    }
    if (!m_slots.empty()) {
        m_slots.resize(m_points.size(), c_kit_part_own_slot);
    }
    m_is_run = true;
    return {};
}

auto Formula_rows_node::makes_draws() const -> bool
{
    const auto draws = [](const std::unique_ptr<Formula>& formula) { return formula && formula->has_draw(); };
    return std::ranges::any_of(m_rows, [&draws](const Row& row) { return std::ranges::any_of(row.formulas, draws) || draws(row.slot) || draws(row.condition); });
}

auto Formula_rows_node::get_evaluation_problem() const -> std::string
{
    return m_problem;
}

void Formula_rows_node::take_evaluation_state(const Geometry_graph_node& from)
{
    m_problem = static_cast<const Formula_rows_node&>(from).m_problem;
}

auto Formula_rows_node::takes_results_of(const Geometry_graph_node& shadow_node) const -> bool
{
    return has_same_pins(*this, shadow_node);
}

auto Formula_rows_node::get_input_value(const std::size_t slot) const -> nlohmann::json
{
    if (slot >= m_form.own_inputs.size()) {
        return m_inputs.at(slot - m_form.own_inputs.size()).to_json();
    }
    const std::string_view name = m_form.own_inputs[slot].name;
    return (name == "count") ? nlohmann::json(m_count) : ((name == "around") ? nlohmann::json(m_around) : get_own_field(slot));
}

auto Formula_rows_node::get_texts() const -> std::vector<std::string>
{
    std::vector<std::string> texts;
    for (const Row& row : m_rows) {
        texts.push_back(row.text);
    }
    return texts;
}

auto Formula_rows_node::edit_lists(const std::vector<Formula_input>& inputs, const std::vector<std::string>& texts) -> std::string
{
    State state;
    state.count  = m_count;
    state.around = m_around;
    for (const Formula_input& input : inputs) {
        state.inputs.push_back(make_formula_input(input.name, input.key, input.value));
    }
    std::string refusal = compile(texts, state);
    return refusal.empty() ? adopt(std::move(state)) : refusal;
}

// The rows follow a new name.
auto Formula_rows_node::change_input_text(const std::size_t index, const std::string& text) -> std::string
{
    std::vector<Formula_input> inputs = m_inputs;
    if (std::string refusal = change_formula_input(inputs[index], text); !refusal.empty()) {
        return refusal;
    }
    std::vector<std::string> texts = get_texts();
    for (std::string& row : texts) {
        const std::size_t equals = row.find('=');
        const std::size_t begin  = (equals == std::string::npos) ? 0 : equals;
        row = row.substr(0, begin) + rename_in_formula(std::string_view{row}.substr(begin), m_inputs[index].name, inputs[index].name);
    }
    return edit_lists(inputs, texts);
}

void Formula_rows_node::change_input(const List_change& change)
{
    if (change.edit == List_edit::text) {
        const std::string text    = m_inputs[change.index].edit;
        std::string       refusal = change_input_text(change.index, text);
        if (!refusal.empty()) { // the text stays in the field for the author to mend
            m_inputs[change.index].refusal = std::move(refusal);
        }
    } else if (change.edit != List_edit::none) {
        std::vector<Formula_input> inputs = m_inputs;
        apply_list_edit(inputs, change.index, change.edit);
        m_list_refusal = edit_lists(inputs, get_texts());
    }
}

void Formula_rows_node::rows_imgui()
{
    List_change change;
    for (std::size_t i = 0; i < m_rows.size(); ++i) {
        Row& row = m_rows[i];
        ImGui::PushID(static_cast<int>(i));
        graph_line();
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputText("##row", &row.edit);
        if (ImGui::IsItemDeactivatedAfterEdit() && (row.edit != row.text)) {
            change = List_change{.index = i, .edit = List_edit::text};
        }
        ImGui::SetItemTooltip(
            "%.*s, over the inputs, the indices and the named rows\n"
            "if condition: before it - it is there only where the condition is not 0\n"
            "name = formula - a value for the rows; a row above it, or itself, reads that of the index before, 0 at the first\n"
            "draw(seed, k) - the draw k of a seed, from 0 to below 1; draw_int(seed, k, c) - the same draw as a whole number below c\n"
            "stream_draw('name', seed, k), stream_draw_int('name', seed, k, c) - those of a stream of the seed with a name%s",
            static_cast<int>(m_form.row_form.size()), m_form.row_form.data(),
            has_around() ? "\nA row that depends on j runs after all rows without j and reads their values of this index, wherever they stand" : ""
        );
        if (const List_edit edit = list_popup_imgui(i, m_rows.size()); edit != List_edit::none) {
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
        texts[change.index] = m_rows[change.index].edit;
        std::string refusal = edit_lists(m_inputs, texts);
        if (!refusal.empty()) {
            m_rows[change.index].refusal = std::move(refusal); // the text stays in the field for the author to mend
        }
        return;
    }
    apply_list_edit(texts, change.index, change.edit);
    m_list_refusal = edit_lists(m_inputs, texts);
}

void Formula_rows_node::count_imgui(const std::size_t slot, const char* const label, int& constant, const int used, const char* const tooltip)
{
    if (graph_input_row(get_input_pins()[slot], label, constant, used, Graph_drag{.speed = 0.05f, .min_value = 0.0f, .max_value = static_cast<float>(m_form.max_points), .flags = ImGuiSliderFlags_AlwaysClamp})) {
        mark_dirty();
    }
    ImGui::SetItemTooltip("%s", tooltip);
}

void Formula_rows_node::lists_imgui()
{
    change_input(formula_inputs_imgui(*this, m_inputs, m_form.own_inputs.size()));
    rows_imgui();
    graph_line();
    if (ImGui::Button("Add input")) {
        std::vector<std::string_view> names;
        for (const Formula_input& input : m_inputs) {
            names.push_back(input.name);
        }
        for (const Row& row : m_rows) {
            names.push_back(row.name);
        }
        std::vector<Formula_input> inputs = m_inputs;
        inputs.push_back(make_formula_input(make_free_name("a", names), Geometry_pin_key::float_value, 0.0));
        m_list_refusal = edit_lists(inputs, get_texts());
    }
    ImGui::SameLine();
    if (ImGui::Button("Add row")) {
        std::vector<std::string> texts = get_texts();
        texts.push_back((m_rows.empty() || !m_rows.back().name.empty()) ? std::string{m_form.new_rows[0]} : texts.back());
        m_list_refusal = edit_lists(m_inputs, texts);
    }
    ImGui::SetItemTooltip("%s", "A right click on a row or on the name of an input moves or removes it");
    if (!m_list_refusal.empty()) {
        graph_wrapped_text(ImVec4{1.0f, 0.5f, 0.2f, 1.0f}, m_list_refusal.c_str());
    }
}

void Formula_rows_node::result_imgui()
{
    const Shown& shown = get_shown();
    graph_text_line();
    ImGui::TextUnformatted(shown.title.c_str());
    graph_show_warnings(shown.warnings);
}

void Formula_rows_node::write_parameters(nlohmann::json& out) const
{
    out["inputs"] = write_formula_inputs(m_inputs);
    out["rows"]   = get_texts();
    out["count"]  = m_count;
    if (has_around()) {
        out["around"] = m_around;
    }
}

auto Formula_rows_node::make_state(const nlohmann::json& in, State& out) const -> std::string
{
    out.inputs = m_inputs;
    out.count  = m_count;
    out.around = m_around;
    std::vector<std::string> texts = get_texts();
    Kit_field_reader         reader{in};
    read_formula_inputs(reader, out.inputs);
    reader.read_texts ("rows",  texts);
    reader.read_int_in("count", 0, static_cast<int>(m_form.max_points), out.count);
    if (has_around()) {
        reader.read_int_in("around", 0, static_cast<int>(m_form.max_points), out.around);
    }
    check_own_fields(reader);
    std::string refusal = reader.finish();
    return refusal.empty() ? compile(texts, out) : refusal;
}

auto Formula_rows_node::adopt(State&& state) -> std::string
{
    const std::size_t            first = m_form.own_inputs.size();
    const std::vector<Named_pin> pins  = get_named_pins(state.inputs); // they name the texts of the state
    New_slots                    input_slots;
    if (std::string refusal = find_new_pin_slots(*this, Pin_side::input, first, pins, input_slots); !refusal.empty()) {
        return refusal;
    }
    const bool keeps_pins = has_named_pins(*this, Pin_side::input, first, pins);
    m_inputs      = std::move(state.inputs);
    m_rows        = std::move(state.rows);
    m_count       = state.count;
    m_around      = state.around;
    m_value_count = state.value_count;
    m_is_run      = false;
    if (!keeps_pins) {
        remake_pins(input_slots, New_slots{0}, [this]() { make_pins(); });
    }
    mark_dirty();
    return {};
}

auto Formula_rows_node::refuse_parameters(const nlohmann::json& in) const -> std::string
{
    State       state;
    std::string refusal = make_state(in, state);
    New_slots   input_slots;
    return refusal.empty() ? find_new_pin_slots(*this, Pin_side::input, m_form.own_inputs.size(), get_named_pins(state.inputs), input_slots) : refusal;
}

void Formula_rows_node::read_parameters(const nlohmann::json& in)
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
    Kit_field_reader reader{in};
    take_own_fields(reader);
    m_list_refusal.clear();
}

}
