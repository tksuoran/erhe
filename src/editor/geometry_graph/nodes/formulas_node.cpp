#include "geometry_graph/nodes/formulas_node.hpp"

#include "editor_log.hpp"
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

constexpr std::size_t c_max_row_length  = 1000; // bounds the depth of the compiled trees
constexpr std::size_t c_max_name_length = 64;
constexpr const char* c_row_form        = "name = formula, over the inputs and the rows above; int, bool or vec3 (x; y; z) may go before the name";

[[nodiscard]] auto is_letter(const char c) -> bool
{
    return ((c >= 'a') && (c <= 'z')) || ((c >= 'A') && (c <= 'Z'));
}

[[nodiscard]] auto is_name_character(const char c) -> bool
{
    return is_letter(c) || ((c >= '0') && (c <= '9')) || (c == '_');
}

[[nodiscard]] auto trim(std::string_view text) -> std::string_view
{
    const std::size_t first = text.find_first_not_of(" \t");
    return (first == std::string_view::npos) ? std::string_view{} : text.substr(first, text.find_last_not_of(" \t") - first + 1);
}

// Null for what is no type.
[[nodiscard]] auto find_type(const std::string_view name) -> std::optional<std::size_t>
{
    if (name == "float") { return Geometry_pin_key::float_value; }
    if (name == "int"  ) { return Geometry_pin_key::int_value;   }
    if (name == "bool" ) { return Geometry_pin_key::bool_value;  }
    if (name == "vec3" ) { return Geometry_pin_key::vec3_value;  }
    return {};
}

[[nodiscard]] auto refuse_name(const std::string_view name) -> std::string
{
    if (name.empty() || (name.size() > c_max_name_length) || !is_letter(name.front()) || !std::ranges::all_of(name, is_name_character)) {
        return fmt::format("'{}' is no name: a letter, then letters, digits and _", name);
    }
    return find_type(name).has_value() ? fmt::format("'{}' is a type, not a name", name) : std::string{};
}

// The text with one name in place of another.
[[nodiscard]] auto rename_in(const std::string_view text, const std::string_view from, const std::string_view to) -> std::string
{
    std::string result;
    for (std::size_t i = 0; i < text.size(); ) {
        std::size_t end = i + 1;
        if (is_name_character(text[i])) { // a number too, whose exponent is no name
            while ((end < text.size()) && is_name_character(text[end])) {
                ++end;
            }
        }
        const std::string_view word = text.substr(i, end - i);
        result += (word == from) ? to : word;
        i = end;
    }
    return result;
}

} // anonymous namespace

Formulas_node::Formulas_node()
    : Shown_text_node{"Formulas"}
{
    m_state.inputs.push_back(make_input("a", 0.0f));
    ERHE_VERIFY(compile({"x = a"}, m_state).empty());
    make_pins();
}

auto Formulas_node::make_input(const std::string& name, const float value) -> Input
{
    return Input{.name = name, .value = value, .edit = name, .refusal = {}};
}

void Formulas_node::make_pins()
{
    for (const Input& input : m_state.inputs) {
        make_input_pin(Geometry_pin_key::float_value, input.name);
    }
    for (const Row& row : m_state.rows) {
        make_output_pin(row.key, row.name);
    }
}

auto Formulas_node::parse_row(const std::string& text, Row& out_row, std::array<std::string_view, 3>& out_formulas) -> std::string
{
    if (text.size() > c_max_row_length) {
        return fmt::format("the row has {} characters; it takes {}", text.size(), c_max_row_length);
    }
    const std::string_view view   = text;
    const std::size_t      equals = view.find('=');
    if (equals == std::string_view::npos) {
        return fmt::format("'{}' is not 'name = formula'", text);
    }
    std::string_view name = trim(view.substr(0, equals));
    out_row.key = Geometry_pin_key::float_value;
    if (const std::size_t space = name.find_first_of(" \t"); space != std::string_view::npos) {
        const std::optional<std::size_t> type = find_type(name.substr(0, space));
        if (!type.has_value()) {
            return fmt::format("'{}' is no type: float, int, bool or vec3", name.substr(0, space));
        }
        out_row.key = type.value();
        name        = trim(name.substr(space));
    }
    if (std::string refusal = refuse_name(name); !refusal.empty()) {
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
        out_formulas[i] = trim(formulas.substr(begin, end - begin));
        begin = end + 1;
    }
    return {};
}

auto Formulas_node::compile(const std::vector<std::string>& texts, State& io_state) -> std::string
{
    if ((io_state.inputs.size() > erhe::graph::max_pin_count) || (texts.size() > erhe::graph::max_pin_count)) {
        return fmt::format("{} inputs and {} rows; it takes {} of each", io_state.inputs.size(), texts.size(), erhe::graph::max_pin_count);
    }
    std::vector<std::string_view> names; // views of the texts and of the inputs, which stay where they are
    const auto add_name = [&names](const std::string_view name) -> std::string {
        if (std::ranges::find(names, name) != names.end()) {
            return fmt::format("there are two of the name '{}'", name);
        }
        names.push_back(name);
        return {};
    };
    for (const Input& input : io_state.inputs) {
        std::string refusal = refuse_name(input.name);
        if (refusal.empty()) {
            refusal = add_name(input.name);
        }
        if (!refusal.empty()) {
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
        for (std::size_t i = 0; i < ((row.key == Geometry_pin_key::vec3_value) ? 3 : 1); ++i) {
            std::string error;
            row.formulas[i] = Formula::compile(formulas[i], names, error);
            if (!row.formulas[i]) {
                return fmt::format("the row '{}': {} in '{}'", row.name, error, formulas[i]);
            }
        }
        if (std::string refusal = add_name(row.name); !refusal.empty()) {
            return refusal;
        }
        if (row.key == Geometry_pin_key::vec3_value) {
            names.back() = std::string_view{" "}; // keeps the place of the row: no formula can read a vec3
        }
    }
    // A name that a vec3 has counts too.
    for (std::size_t i = 0; i < io_state.rows.size(); ++i) {
        const std::string& name = io_state.rows[i].name;
        if (
            (std::ranges::count(io_state.rows, name, &Row::name) > 1) ||
            (std::ranges::find(io_state.inputs, name, &Input::name) != io_state.inputs.end())
        ) {
            return fmt::format("there are two of the name '{}'", name);
        }
    }
    return {};
}

auto Formulas_node::make_state(const nlohmann::json& in, State& out) const -> std::string
{
    std::vector<std::pair<std::string, float>> inputs;
    for (const Input& input : m_state.inputs) {
        inputs.emplace_back(input.name, input.value);
    }
    std::vector<std::string> texts = get_texts();
    Kit_field_reader         reader{in};
    reader.read_list("inputs", R"(a list of {"name": text, "value": number})", inputs, [](const nlohmann::json& entry, std::pair<std::string, float>& input) {
        if (!entry.is_object() || !entry.contains("name") || !entry["name"].is_string() || (entry.size() > (entry.contains("value") ? 2u : 1u))) {
            return false;
        }
        const nlohmann::json value = entry.value("value", nlohmann::json{0.0f});
        input.first  = entry["name"].get<std::string>();
        input.second = value.is_number() ? value.get<float>() : std::numeric_limits<float>::infinity();
        return std::isfinite(input.second);
    });
    reader.read_texts("rows", texts);
    if (std::string refusal = reader.finish(); !refusal.empty()) {
        return refusal;
    }
    out.inputs.reserve(inputs.size());
    for (const auto& [name, value] : inputs) {
        out.inputs.push_back(make_input(name, value));
    }
    return compile(texts, out);
}

auto Formulas_node::find_new_slots(const State& state, New_slots& out_inputs, New_slots& out_outputs) const -> std::string
{
    class Pin
    {
    public:
        [[nodiscard]] auto operator==(const Pin&) const -> bool = default;
        std::string_view name;
        std::size_t      key;
    };
    const auto find = [](const auto& old_pins, const std::vector<Pin>& pins, New_slots& out, const char* const kind) -> std::string {
        std::vector<Pin> before;
        for (const erhe::graph::Pin& pin : old_pins) {
            before.push_back(Pin{.name = pin.get_name(), .key = pin.get_key()});
        }
        out.clear();
        for (std::size_t i = 0; i < before.size(); ++i) {
            const std::size_t same = static_cast<std::size_t>(std::ranges::find(pins, before[i]) - pins.begin());
            const bool        is_renamed =
                (same == pins.size()) && (i < pins.size()) && (pins[i].key == before[i].key) &&
                (std::ranges::find(before, pins[i].name, &Pin::name) == before.end()) && (std::ranges::find(pins, before[i].name, &Pin::name) == pins.end());
            out.push_back((same < pins.size()) ? std::optional<std::size_t>{same} : (is_renamed ? std::optional<std::size_t>{i} : std::nullopt));
            if (!out.back().has_value() && !old_pins[i].get_links().empty()) {
                return fmt::format("the {} '{}' is linked; disconnect it before it goes or changes its type", kind, before[i].name);
            }
        }
        return {};
    };
    std::vector<Pin> inputs;
    for (const Input& input : state.inputs) {
        inputs.push_back(Pin{.name = input.name, .key = Geometry_pin_key::float_value});
    }
    std::vector<Pin> outputs;
    for (const Row& row : state.rows) {
        outputs.push_back(Pin{.name = row.name, .key = row.key});
    }
    std::string refusal = find(get_input_pins(), inputs, out_inputs, "input");
    return refusal.empty() ? find(get_output_pins(), outputs, out_outputs, "row") : refusal;
}

auto Formulas_node::adopt(State&& state) -> std::string
{
    New_slots input_slots;
    New_slots output_slots;
    if (std::string refusal = find_new_slots(state, input_slots, output_slots); !refusal.empty()) {
        return refusal;
    }
    const auto has_pins = [](const auto& pins, const auto& entries) {
        return std::ranges::equal(pins, entries, [](const erhe::graph::Pin& pin, const auto& entry) { return pin.get_name() == entry.name; });
    };
    const bool keeps_pins =
        has_pins(get_input_pins(), state.inputs) && has_pins(get_output_pins(), state.rows) &&
        std::ranges::equal(get_output_pins(), state.rows, [](const erhe::graph::Pin& pin, const Row& row) { return pin.get_key() == row.key; });
    m_state = std::move(state);
    if (!keeps_pins) {
        remake_pins(input_slots, output_slots, [this]() { make_pins(); });
    }
    mark_dirty();
    return {};
}

auto Formulas_node::compute() -> std::string
{
    const std::vector<Input>& inputs = m_state.inputs;
    std::vector<Row>&         rows   = m_state.rows;
    m_values.assign(inputs.size() + rows.size(), 0.0);
    std::string problem;
    for (std::size_t i = 0; i < inputs.size(); ++i) {
        const float value = get_input(i).get_float(inputs[i].value);
        m_values[i] = static_cast<double>(value);
        const auto reads = [i](const std::unique_ptr<Formula>& formula) { return formula && formula->uses(i); };
        if (!std::isfinite(value) && problem.empty() && std::ranges::any_of(rows, [&reads](const Row& row) { return std::ranges::any_of(row.formulas, reads); })) {
            problem = fmt::format("the input '{}' is {}", inputs[i].name, value);
        }
    }
    for (std::size_t i = 0; i < rows.size(); ++i) {
        Row&                          row = rows[i];
        const std::span<const double> values{m_values.data(), inputs.size() + i}; // what was there when the row was compiled
        glm::vec3                     result{0.0f};
        bool                          is_good = problem.empty();
        for (int c = 0; (c < 3) && is_good; ++c) {
            if (row.formulas[static_cast<std::size_t>(c)]) {
                result[c] = static_cast<float>(row.formulas[static_cast<std::size_t>(c)]->evaluate(values));
                is_good   = std::isfinite(result[c]);
                if (!is_good) {
                    problem = fmt::format("the row '{}' is {}", row.name, result[c]);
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
        double& value = m_values[inputs.size() + i]; // what the output gives
        switch (row.key) {
            case Geometry_pin_key::int_value: {
                const int whole = static_cast<int>(std::lround(result.x));
                set_output(i, Geometry_payload{.value = whole});
                value = static_cast<double>(whole);
                break;
            }
            case Geometry_pin_key::bool_value: {
                set_output(i, Geometry_payload{.value = (result.x != 0.0f)});
                value = (result.x != 0.0f) ? 1.0 : 0.0;
                break;
            }
            case Geometry_pin_key::vec3_value: {
                set_output(i, Geometry_payload{.value = result});
                break;
            }
            default: {
                set_output(i, Geometry_payload{.value = result.x});
                value = static_cast<double>(result.x);
                break;
            }
        }
    }
    return problem;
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
    const auto has_same_pins = [](const auto& lhs, const auto& rhs) {
        return std::ranges::equal(lhs, rhs, [](const erhe::graph::Pin& a, const erhe::graph::Pin& b) { return (a.get_name() == b.get_name()) && (a.get_key() == b.get_key()); });
    };
    return has_same_pins(get_input_pins(), shadow_node.get_input_pins()) && has_same_pins(get_output_pins(), shadow_node.get_output_pins());
}

auto Formulas_node::get_input_value(const std::size_t slot) const -> float
{
    return m_state.inputs.at(slot).value;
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

auto Formulas_node::edit_lists(const std::vector<Input>& inputs, const std::vector<std::string>& texts) -> std::string
{
    State state;
    for (const Input& input : inputs) {
        state.inputs.push_back(make_input(input.name, input.value));
    }
    std::string refusal = compile(texts, state);
    return refusal.empty() ? adopt(std::move(state)) : refusal;
}

auto Formulas_node::rename_input(const std::size_t index, const std::string& name) -> std::string
{
    std::vector<Input>       inputs = m_state.inputs;
    std::vector<std::string> texts  = get_texts();
    const std::string        before = std::exchange(inputs[index].name, name);
    for (std::string& text : texts) {
        const std::size_t equals = text.find('=');
        text = text.substr(0, equals) + rename_in(std::string_view{text}.substr(equals), before, name);
    }
    return edit_lists(inputs, texts);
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
        texts[i] = texts[i].substr(0, equals) + rename_in(std::string_view{texts[i]}.substr(equals), before, row.name);
    }
    return edit_lists(m_state.inputs, texts);
}

namespace {

enum class List_edit : unsigned int { none = 0, move_up, move_down, remove };

// Of the field drawn last.
[[nodiscard]] auto list_popup_imgui(const std::size_t index, const std::size_t count) -> List_edit
{
    List_edit edit = List_edit::none;
    if (ImGui::BeginPopupContextItem("##list")) {
        if (ImGui::MenuItem("Move Up",   nullptr, false, index > 0))           { edit = List_edit::move_up;   }
        if (ImGui::MenuItem("Move Down", nullptr, false, (index + 1) < count)) { edit = List_edit::move_down; }
        if (ImGui::MenuItem("Remove"))                                         { edit = List_edit::remove;    }
        ImGui::EndPopup();
    }
    return edit;
}

template <typename T>
void apply_list_edit(std::vector<T>& list, const std::size_t index, const List_edit edit)
{
    switch (edit) {
        case List_edit::move_up:   std::swap(list[index], list[index - 1]); break;
        case List_edit::move_down: std::swap(list[index], list[index + 1]); break;
        case List_edit::remove:    list.erase(list.begin() + static_cast<std::ptrdiff_t>(index)); break;
        default:                   break;
    }
}

[[nodiscard]] auto make_free_name(const std::string_view base, const auto& is_taken) -> std::string
{
    std::string name{base};
    for (int number = 2; is_taken(name); ++number) {
        name = fmt::format("{}{}", base, number);
    }
    return name;
}

} // anonymous namespace

void Formulas_node::inputs_imgui()
{
    std::optional<std::size_t> renamed;
    std::size_t                edited_index = 0;
    List_edit                  edit         = List_edit::none;
    for (std::size_t i = 0; i < m_state.inputs.size(); ++i) {
        Input&                  input     = m_state.inputs[i];
        const erhe::graph::Pin& pin       = get_input_pins()[i];
        const bool              is_linked = !pin.get_links().empty();
        ImGui::PushID(static_cast<int>(i));
        graph_line();
        graph_line_pin(pin);
        ImGui::SetNextItemWidth(0.5f * ImGui::GetContentRegionAvail().x);
        ImGui::InputText("##name", &input.edit);
        if (ImGui::IsItemDeactivatedAfterEdit() && (input.edit != input.name)) {
            renamed = i;
        }
        if (const List_edit item_edit = list_popup_imgui(i, m_state.inputs.size()); item_edit != List_edit::none) {
            edit         = item_edit;
            edited_index = i;
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-FLT_MIN);
        float value = is_linked ? get_input(i).get_float(input.value) : input.value;
        ImGui::BeginDisabled(is_linked);
        if (ImGui::DragFloat("##value", &value, 0.01f)) {
            input.value = value;
            mark_dirty();
        }
        erhe::imgui::set_item_debug_label(input.name);
        ImGui::EndDisabled();
        if (!input.refusal.empty()) {
            graph_wrapped_text(ImGui::GetStyleColorVec4(ImGuiCol_Text), input.refusal.c_str());
        }
        ImGui::PopID();
    }
    if (renamed.has_value()) {
        const std::string name    = m_state.inputs[renamed.value()].edit;
        std::string       refusal = rename_input(renamed.value(), name);
        if (!refusal.empty()) { // the text stays in the field for the author to mend
            m_state.inputs[renamed.value()].refusal = std::move(refusal);
        }
    } else if (edit != List_edit::none) {
        std::vector<Input> inputs = m_state.inputs;
        apply_list_edit(inputs, edited_index, edit);
        m_list_refusal = edit_lists(inputs, get_texts());
    }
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
    inputs_imgui();
    rows_imgui();
    const auto is_taken = [this](const std::string& name) {
        return (std::ranges::find(m_state.inputs, name, &Input::name) != m_state.inputs.end()) || (std::ranges::find(m_state.rows, name, &Row::name) != m_state.rows.end());
    };
    graph_line();
    if (ImGui::Button("Add input")) {
        std::vector<Input> inputs = m_state.inputs;
        inputs.push_back(make_input(make_free_name("a", is_taken), 0.0f));
        m_list_refusal = edit_lists(inputs, get_texts());
    }
    ImGui::SameLine();
    if (ImGui::Button("Add row")) {
        std::vector<std::string> texts = get_texts();
        texts.push_back(fmt::format("{} = 0", make_free_name("x", is_taken)));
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
    nlohmann::json inputs = nlohmann::json::array();
    for (const Input& input : m_state.inputs) {
        inputs.push_back(nlohmann::json{{"name", input.name}, {"value", input.value}});
    }
    out["inputs"] = std::move(inputs);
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
        log_graph_editor->warn("{} node: {}; its fields stay as they were", get_name(), refusal);
        return;
    }
    m_list_refusal.clear();
}

}
