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

constexpr std::array<std::string_view, 10> c_names{"a", "b", "c", "d", "e", "f", "g", "h", "i", "n"};
constexpr std::size_t c_before_slot      = 0;
constexpr std::size_t c_count_slot       = 1;
constexpr std::size_t c_first_input_slot = 2;
constexpr std::size_t c_index_variable   = 8;
constexpr std::size_t c_count_variable   = 9;
constexpr std::size_t c_max_row_length   = 1000; // bounds the depth of the compiled trees

} // anonymous namespace

Formula_profile_node::Formula_profile_node()
    : Shown_text_node{"Formula Profile"}
{
    make_input_pin(Geometry_pin_key::profile,   "before");
    make_input_pin(Geometry_pin_key::int_value, "count");
    for (std::size_t i = 0; i < c_input_count; ++i) {
        make_input_pin(Geometry_pin_key::float_value, c_names[i]);
    }
    make_output_pin(Geometry_pin_key::profile, "profile");
    for (const char* const text : {"0.5; 0", "0.5; 1"}) {
        ERHE_VERIFY(make_row(text, m_rows.emplace_back()).empty());
    }
}

auto Formula_profile_node::make_row(const std::string& text, Row& out_row) -> std::string
{
    if (text.size() > c_max_row_length) {
        return fmt::format("the row has {} characters; it takes {}", text.size(), c_max_row_length);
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
    Row row{.text = text, .edit = text};
    const std::array<std::unique_ptr<Formula>*, 3> formulas{&row.x, &row.y, &row.slot};
    for (std::size_t i = 0; i < parts.size(); ++i) {
        std::string error;
        *formulas[i] = Formula::compile(parts[i], c_names, error);
        if (!*formulas[i]) {
            return fmt::format("{} in '{}'", error, parts[i]);
        }
    }
    out_row = std::move(row);
    return {};
}

auto Formula_profile_node::uses(const std::size_t input) const -> bool
{
    return std::ranges::any_of(m_rows, [input](const Row& row) { return row.x->uses(input) || row.y->uses(input) || (row.slot && row.slot->uses(input)); });
}

auto Formula_profile_node::uses_pin(const erhe::graph::Pin& pin) const -> bool
{
    return pin.is_source() || (pin.get_slot() < c_first_input_slot) || uses(pin.get_slot() - c_first_input_slot);
}

auto Formula_profile_node::add_points(std::vector<glm::vec2>& io_points, std::vector<int>& io_slots) const -> std::string
{
    const int count = get_input(c_count_slot).get_int(m_count);
    if (count < 0) {
        return fmt::format("the count is {}", count);
    }
    const std::size_t total = io_points.size() + (static_cast<std::size_t>(count) * m_rows.size());
    if (total > c_max_kit_profile_points) {
        return fmt::format("{} points; a profile takes at most {}", total, c_max_kit_profile_points);
    }
    std::array<double, c_names.size()> values{};
    for (std::size_t i = 0; i < c_input_count; ++i) {
        const float value = get_input(c_first_input_slot + i).get_float(m_inputs[i]);
        if (!std::isfinite(value) && uses(i)) {
            return fmt::format("the input {} is {}", c_names[i], value);
        }
        values[i] = static_cast<double>(value);
    }
    values[c_count_variable] = static_cast<double>(count);
    if (!io_slots.empty() || std::ranges::any_of(m_rows, [](const Row& row) { return static_cast<bool>(row.slot); })) {
        io_slots.resize(total, c_kit_part_own_slot);
    }
    for (int i = 0; i < count; ++i) {
        values[c_index_variable] = static_cast<double>(i);
        for (std::size_t k = 0, end = m_rows.size(); k < end; ++k) {
            const Row&      row = m_rows[k];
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

void Formula_profile_node::imgui()
{
    const Shown& shown = get_shown();
    show_input_text(c_before_slot);
    const auto is_linked = [this](const std::size_t slot) { return !get_input_pins()[slot].get_links().empty(); };
    int count = get_input(c_count_slot).get_int(m_count);
    ImGui::BeginDisabled(is_linked(c_count_slot));
    graph_parameter_row("count");
    graph_line_pin(get_input_pins()[c_count_slot]);
    if (ImGui::DragInt("##count", &count, 0.05f, 0, static_cast<int>(c_max_kit_profile_points), "%d", ImGuiSliderFlags_AlwaysClamp)) {
        m_count = count;
        mark_dirty();
    }
    ImGui::SetItemTooltip("%s", "How often the rows run; i counts from 0 and n is the count");
    ImGui::EndDisabled();
    for (std::size_t i = 0; i < c_input_count; ++i) {
        const std::size_t slot = c_first_input_slot + i;
        if (is_pin_shown(get_input_pins()[slot])) {
            const float value = get_input(slot).get_float(m_inputs[i]);
            if (graph_input_row(get_input_pins()[slot], &m_inputs[i], is_linked(slot) ? &value : nullptr, 1)) { mark_dirty(); }
        }
    }
    for (std::size_t i = 0; i < m_rows.size(); ++i) {
        Row& row = m_rows[i];
        ImGui::PushID(static_cast<int>(i));
        graph_line();
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputText("##row", &row.edit);
        const bool is_edited = ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SetItemTooltip("%s", "x; y or x; y; slot, over a - h, i and n");
        if (is_edited) {
            const std::string text = row.edit;
            row.refusal = make_row(text, row); // the text stays in the field for the author to mend
            if (row.refusal.empty()) {
                mark_dirty();
            }
        }
        if (!row.refusal.empty()) {
            graph_wrapped_text(ImGui::GetStyleColorVec4(ImGuiCol_Text), row.refusal.c_str());
        }
        ImGui::PopID();
    }
    graph_line();
    if (ImGui::Button("Add row")) {
        const std::string text = m_rows.empty() ? std::string{"0.5; 0"} : m_rows.back().text;
        ERHE_VERIFY(make_row(text, m_rows.emplace_back()).empty());
        mark_dirty();
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(m_rows.empty());
    if (ImGui::Button("Remove last")) {
        m_rows.pop_back();
        mark_dirty();
    }
    ImGui::EndDisabled();
    graph_text_line();
    ImGui::TextUnformatted(shown.title.c_str());
    graph_show_warnings(shown.warnings);
}

void Formula_profile_node::write_parameters(nlohmann::json& out) const
{
    nlohmann::json& rows = out["rows"];
    rows = nlohmann::json::array();
    for (const Row& row : m_rows) {
        rows.push_back(row.text);
    }
    out["count"] = m_count;
    for (std::size_t i = 0; i < c_input_count; ++i) {
        out[std::string{c_names[i]}] = m_inputs[i];
    }
}

auto Formula_profile_node::refuse_parameters(const nlohmann::json& in) const -> std::string
{
    Formula_profile_node read;
    return read.read_fields(in);
}

auto Formula_profile_node::read_fields(const nlohmann::json& in) -> std::string
{
    std::vector<std::string>         texts;
    std::array<float, c_input_count> inputs = m_inputs;
    int                              count  = m_count;
    Kit_field_reader                 reader{in};
    reader.read_texts ("rows",  texts);
    reader.read_int_in("count", 0, static_cast<int>(c_max_kit_profile_points), count);
    for (std::size_t i = 0; i < c_input_count; ++i) {
        reader.read_float(c_names[i].data(), inputs[i]);
    }
    if (texts.size() > c_max_kit_profile_points) {
        reader.refuse("rows", fmt::format("a list of at most {}", c_max_kit_profile_points));
    }
    const bool has_rows = reader.find("rows") != nullptr;
    if (std::string refusal = reader.finish(); !refusal.empty()) {
        return refusal;
    }
    std::vector<Row> rows;
    for (const std::string& text : texts) {
        if (std::string refusal = make_row(text, rows.emplace_back()); !refusal.empty()) {
            return refusal;
        }
    }
    if (has_rows) {
        m_rows = std::move(rows);
    }
    m_inputs = inputs;
    m_count  = count;
    return {};
}

void Formula_profile_node::read_parameters(const nlohmann::json& in)
{
    if (const std::string refusal = read_fields(in); !refusal.empty()) {
        log_graph_editor->warn("{} node: {}; its fields stay as they were", get_name(), refusal);
        return;
    }
    mark_dirty();
}

}
