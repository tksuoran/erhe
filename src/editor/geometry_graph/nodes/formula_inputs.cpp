#include "geometry_graph/nodes/formula_inputs.hpp"

#include "geometry_graph/geometry_graph_node.hpp"
#include "graph_editor/graph_editor_widgets.hpp"
#include "graph_editor/json_number.hpp"
#include "level/kit_field_reader.hpp"

#include "erhe_graph/pin.hpp"
#include "erhe_imgui/imgui_item_recorder.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <imgui/misc/cpp/imgui_stdlib.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <limits>

namespace editor {

using erhe::property::Formula;

namespace {

constexpr std::size_t c_max_name_length = 64;

[[nodiscard]] auto is_letter(const char c) -> bool
{
    return ((c >= 'a') && (c <= 'z')) || ((c >= 'A') && (c <= 'Z'));
}

[[nodiscard]] auto is_name_character(const char c) -> bool
{
    return is_letter(c) || ((c >= '0') && (c <= '9')) || (c == '_');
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

// Of a type other than float.
[[nodiscard]] auto get_type_name(const std::size_t key) -> const char*
{
    return (key == Geometry_pin_key::int_value) ? "int" : ((key == Geometry_pin_key::bool_value) ? "bool" : "vec3");
}

[[nodiscard]] auto refuse_name(const std::string_view name) -> std::string
{
    if (name.empty() || (name.size() > c_max_name_length) || !is_letter(name.front()) || !std::ranges::all_of(name, is_name_character)) {
        return fmt::format("'{}' is no name: a letter, then letters, digits and _", name);
    }
    if (name.find("__") != std::string_view::npos) { // between a vec3 and its component in a compiled text
        return fmt::format("'{}' is no name: it has two _ side by side", name);
    }
    if (find_type(name).has_value()) {
        return fmt::format("'{}' is a type, not a name", name);
    }
    return Formula::has_name(name) ? fmt::format("'{}' is a function or constant of the formulas, not a name", name) : std::string{};
}

// Calls visit(word, position) for the names and numbers of the text, and copies what is between them and in quotes. visit adds to the result
// and returns the position to go on from.
template <typename Visit>
[[nodiscard]] auto replace_words(const std::string_view text, const Visit& visit) -> std::string
{
    std::string result;
    for (std::size_t i = 0; i < text.size(); ) {
        if (!is_name_character(text[i])) {
            const std::size_t close = (text[i] == '\'') ? text.find('\'', i + 1) : i; // the name of a stream
            const std::size_t count = std::min(close, text.size() - 1) + 1 - i;
            result += text.substr(i, count);
            i      += count;
            continue;
        }
        std::size_t end = i + 1; // of a number too, whose exponent is no name
        while ((end < text.size()) && is_name_character(text[end])) {
            ++end;
        }
        i = visit(text.substr(i, end - i), i, result);
    }
    return result;
}

[[nodiscard]] auto get_input_text(const Formula_input& input) -> std::string
{
    return (input.key == Geometry_pin_key::float_value) ? input.name : fmt::format("{} {}", get_type_name(input.key), input.name);
}

[[nodiscard]] auto get_pins(const Geometry_graph_node& node, const Pin_side side) -> const etl::vector<erhe::graph::Pin, erhe::graph::max_pin_count>&
{
    return (side == Pin_side::input) ? node.get_input_pins() : node.get_output_pins();
}

} // anonymous namespace

auto trim_formula_text(const std::string_view text) -> std::string_view
{
    const std::size_t first = text.find_first_not_of(" \t");
    return (first == std::string_view::npos) ? std::string_view{} : text.substr(first, text.find_last_not_of(" \t") - first + 1);
}

auto describe_formula_result(const Formula& formula, const double result) -> std::string
{
    const std::string problem = formula.get_problem();
    return problem.empty() ? fmt::format("{}", result) : fmt::format("{}: {}", result, problem);
}

auto parse_formula_name(const std::string_view text, std::size_t& out_key, std::string_view& out_name) -> std::string
{
    out_name = trim_formula_text(text);
    out_key  = Geometry_pin_key::float_value;
    if (const std::size_t space = out_name.find_first_of(" \t"); space != std::string_view::npos) {
        const std::optional<std::size_t> type = find_type(out_name.substr(0, space));
        if (!type.has_value()) {
            return fmt::format("'{}' is no type: float, int, bool or vec3", out_name.substr(0, space));
        }
        out_key  = type.value();
        out_name = trim_formula_text(out_name.substr(space));
    }
    return refuse_name(out_name);
}

auto rename_in_formula(const std::string_view text, const std::string_view from, const std::string_view to) -> std::string
{
    return replace_words(text, [text, from, to](const std::string_view word, const std::size_t position, std::string& result) {
        const bool is_component = (position > 0) && (text[position - 1] == '.');
        result += ((word == from) && !is_component) ? to : word;
        return position + word.size();
    });
}

auto Formula_names::add(const std::string_view name, const std::size_t key) -> std::string
{
    if (std::string refusal = refuse_name(name); !refusal.empty()) {
        return refusal;
    }
    if (std::ranges::find(m_names, name) != m_names.end()) {
        return fmt::format("there are two of the name '{}'", name);
    }
    m_names.emplace_back(name);
    if (key != Geometry_pin_key::vec3_value) {
        m_variables.emplace_back(name);
        return {};
    }
    m_vec3_names.emplace_back(name);
    for (const char component : {'x', 'y', 'z'}) {
        m_variables.push_back(fmt::format("{}__{}", name, component));
    }
    return {};
}

auto Formula_names::compile(const std::string_view text, std::string& out_error) const -> std::unique_ptr<Formula>
{
    out_error.clear();
    const std::string compiled = replace_words(text, [&](const std::string_view word, const std::size_t position, std::string& result) {
        const std::size_t end = position + word.size();
        result += word;
        if ((word.find("__") != std::string_view::npos) && out_error.empty()) {
            out_error = refuse_name(word);
        }
        if (std::ranges::find(m_vec3_names, word) == m_vec3_names.end()) {
            return end;
        }
        const bool has_component =
            ((end + 1) < text.size()) && (text[end] == '.') && (text[end + 1] >= 'x') && (text[end + 1] <= 'z') &&
            (((end + 2) == text.size()) || !is_name_character(text[end + 2]));
        if (!has_component) {
            out_error = out_error.empty() ? fmt::format("'{0}' is a vec3: read {0}.x, {0}.y or {0}.z", word) : out_error;
            return end;
        }
        result += "__";
        result += text[end + 1];
        return end + 2;
    });
    const std::vector<std::string_view> variables{m_variables.begin(), m_variables.end()};
    return out_error.empty() ? Formula::compile(compiled, variables, out_error) : nullptr;
}

auto Formula_names::get_value_count() const -> std::size_t
{
    return m_variables.size();
}

auto Formula_input::get_value(const Geometry_payload& payload) const -> double
{
    switch (key) {
        case Geometry_pin_key::int_value:  return static_cast<double>(payload.get_int(static_cast<int>(value)));
        case Geometry_pin_key::bool_value: return payload.get_bool(value != 0.0) ? 1.0 : 0.0;
        default:                           return static_cast<double>(payload.get_float(static_cast<float>(value)));
    }
}

auto Formula_input::to_json() const -> nlohmann::json
{
    switch (key) {
        case Geometry_pin_key::int_value:  return static_cast<int>(value);
        case Geometry_pin_key::bool_value: return (value != 0.0);
        default:                           return static_cast<float>(value);
    }
}

auto make_formula_input(const std::string_view name, const std::size_t key, const double value) -> Formula_input
{
    Formula_input input{.name = std::string{name}, .key = key, .value = value, .edit = {}, .refusal = {}};
    input.edit = get_input_text(input);
    return input;
}

auto change_formula_input(Formula_input& input, const std::string_view text) -> std::string
{
    std::size_t      key = 0;
    std::string_view name;
    if (std::string refusal = parse_formula_name(text, key, name); !refusal.empty()) {
        return refusal;
    }
    if (key == Geometry_pin_key::vec3_value) {
        return "an input is a float, an int or a bool";
    }
    const bool   is_bool = (key == Geometry_pin_key::bool_value);
    const double value   = is_bool ? ((input.value != 0.0) ? 1.0 : 0.0) : ((key == Geometry_pin_key::int_value) ? std::round(input.value) : input.value);
    input = make_formula_input(name, key, value);
    return {};
}

void read_formula_inputs(Kit_field_reader& reader, std::vector<Formula_input>& out_inputs)
{
    reader.read_list(
        "inputs", R"(a list of {"name": text, "type": "float", "int" or "bool", "value": one of the type})", out_inputs,
        [](const nlohmann::json& entry, Formula_input& input) {
            if (!entry.is_object() || !entry.contains("name") || !entry["name"].is_string()) {
                return false;
            }
            const nlohmann::json type = entry.contains("type") ? entry["type"] : nlohmann::json("float");
            if (entry.size() != (1u + (entry.contains("type") ? 1u : 0u) + (entry.contains("value") ? 1u : 0u)) || !type.is_string()) {
                return false;
            }
            const std::size_t    key   = find_type(type.get_ref<const std::string&>()).value_or(Geometry_pin_key::vec3_value);
            const nlohmann::json value = entry.contains("value") ? entry["value"] : ((key == Geometry_pin_key::bool_value) ? nlohmann::json(false) : nlohmann::json(0));
            double               number = std::numeric_limits<double>::infinity();
            switch (key) {
                case Geometry_pin_key::float_value: number = is_json_number<float>(value) ? static_cast<double>(value.get<float>()) : number; break;
                case Geometry_pin_key::int_value:   number = value.is_number_integer() ? value.get<double>()              : number; break;
                case Geometry_pin_key::bool_value:  number = value.is_boolean() ? (value.get<bool>() ? 1.0 : 0.0)         : number; break;
                default:                            break; // no type of an input
            }
            input = make_formula_input(entry["name"].get<std::string>(), key, number);
            return std::isfinite(number) && ((key != Geometry_pin_key::int_value) || (std::abs(number) <= static_cast<double>(std::numeric_limits<int>::max())));
        }
    );
}

auto write_formula_inputs(const std::vector<Formula_input>& inputs) -> nlohmann::json
{
    nlohmann::json out = nlohmann::json::array();
    for (const Formula_input& input : inputs) {
        nlohmann::json entry{{"name", input.name}, {"value", input.to_json()}};
        if (input.key != Geometry_pin_key::float_value) {
            entry["type"] = get_type_name(input.key);
        }
        out.push_back(std::move(entry));
    }
    return out;
}

auto find_new_pin_slots(
    const Geometry_graph_node&               node,
    const Pin_side                           side,
    const std::size_t                        first,
    const std::vector<Named_pin>&            pins,
    std::vector<std::optional<std::size_t>>& out_slots
) -> std::string
{
    const etl::vector<erhe::graph::Pin, erhe::graph::max_pin_count>& old_pins = get_pins(node, side);
    std::vector<Named_pin> before;
    out_slots.clear();
    for (std::size_t slot = 0; slot < old_pins.size(); ++slot) {
        if (slot < first) {
            out_slots.push_back(slot);
        } else {
            before.push_back(Named_pin{.name = old_pins[slot].get_name(), .key = old_pins[slot].get_key()});
        }
    }
    const auto has_name = [](const std::vector<Named_pin>& list, const std::string_view name) { return std::ranges::find(list, name, &Named_pin::name) != list.end(); };
    for (std::size_t i = 0; i < before.size(); ++i) {
        const std::size_t same       = static_cast<std::size_t>(std::ranges::find(pins, before[i]) - pins.begin());
        const bool        is_renamed =
            (same == pins.size()) && (i < pins.size()) && (pins[i].key == before[i].key) && !has_name(before, pins[i].name) && !has_name(pins, before[i].name);
        if ((same < pins.size()) || is_renamed) {
            out_slots.push_back(first + (is_renamed ? i : same));
            continue;
        }
        out_slots.push_back(std::nullopt);
        if (!old_pins[first + i].get_links().empty()) {
            return fmt::format("the {} '{}' is linked; disconnect it before it goes or changes its type", (side == Pin_side::input) ? "input" : "row", before[i].name);
        }
    }
    return {};
}

auto has_named_pins(const Geometry_graph_node& node, const Pin_side side, const std::size_t first, const std::vector<Named_pin>& pins) -> bool
{
    const etl::vector<erhe::graph::Pin, erhe::graph::max_pin_count>& own_pins = get_pins(node, side);
    if (own_pins.size() != (first + pins.size())) {
        return false;
    }
    for (std::size_t i = 0; i < pins.size(); ++i) {
        if ((own_pins[first + i].get_name() != pins[i].name) || (own_pins[first + i].get_key() != pins[i].key)) {
            return false;
        }
    }
    return true;
}

auto has_same_pins(const Geometry_graph_node& lhs, const Geometry_graph_node& rhs) -> bool
{
    return std::ranges::all_of(std::array{Pin_side::input, Pin_side::output}, [&lhs, &rhs](const Pin_side side) {
        return std::ranges::equal(get_pins(lhs, side), get_pins(rhs, side), [](const erhe::graph::Pin& a, const erhe::graph::Pin& b) {
            return (a.get_name() == b.get_name()) && (a.get_key() == b.get_key());
        });
    });
}

auto list_popup_imgui(const std::size_t index, const std::size_t count) -> List_edit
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

auto formula_inputs_imgui(Geometry_graph_node& node, std::vector<Formula_input>& inputs, const std::size_t first) -> List_change
{
    List_change change;
    for (std::size_t i = 0; i < inputs.size(); ++i) {
        Formula_input&          input     = inputs[i];
        const std::size_t       slot      = first + i;
        const erhe::graph::Pin& pin       = node.get_input_pins()[slot];
        ImGui::PushID(static_cast<int>(slot));
        graph_line();
        graph_line_pin(pin);
        ImGui::SetNextItemWidth(0.5f * ImGui::GetContentRegionAvail().x);
        ImGui::InputText("##name", &input.edit);
        if (ImGui::IsItemDeactivatedAfterEdit() && (input.edit != get_input_text(input))) {
            change = List_change{.index = i, .edit = List_edit::text};
        }
        ImGui::SetItemTooltip("%s", "The name of the input; int or bool may go before it");
        if (const List_edit edit = list_popup_imgui(i, inputs.size()); edit != List_edit::none) {
            change = List_change{.index = i, .edit = edit};
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-FLT_MIN);
        const double used       = input.get_value(node.get_input(slot));
        double       new_value  = input.value;
        bool         is_changed = false;
        switch (input.key) {
            case Geometry_pin_key::int_value: {
                int constant = static_cast<int>(input.value);
                is_changed = graph_input_value(pin, constant, static_cast<int>(used), Graph_drag{.speed = 0.05f});
                new_value  = static_cast<double>(constant);
                break;
            }
            case Geometry_pin_key::bool_value: {
                bool constant = (input.value != 0.0);
                is_changed = graph_input_value(pin, constant, used != 0.0);
                new_value  = constant ? 1.0 : 0.0;
                break;
            }
            default: {
                float constant = static_cast<float>(input.value);
                is_changed = graph_input_value(pin, constant, static_cast<float>(used));
                new_value  = static_cast<double>(constant);
                break;
            }
        }
        if (is_changed) {
            input.value = new_value;
            node.mark_dirty();
        }
        if (!input.refusal.empty()) {
            graph_wrapped_text(ImGui::GetStyleColorVec4(ImGuiCol_Text), input.refusal.c_str());
        }
        ImGui::PopID();
    }
    return change;
}

auto make_free_name(const std::string_view base, const std::vector<std::string_view>& taken) -> std::string
{
    std::string name{base};
    for (int number = 2; std::ranges::find(taken, name) != taken.end(); ++number) {
        name = fmt::format("{}{}", base, number);
    }
    return name;
}

} // namespace editor
