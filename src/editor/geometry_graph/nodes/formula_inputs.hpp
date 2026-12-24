#pragma once

#include "geometry_graph/geometry_payload.hpp"

#include "erhe_property/formula.hpp"

#include <nlohmann/json_fwd.hpp>

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace editor {

class Geometry_graph_node;
class Kit_field_reader;

// What the nodes with formulas over named inputs share (doc/editor/geometry_nodes.md "Formulas").

constexpr std::size_t c_max_formula_row_length = 1000; // bounds the depth of the compiled trees

[[nodiscard]] auto trim_formula_text(std::string_view text) -> std::string_view;

// "nan", with why where the formula knows.
[[nodiscard]] auto describe_formula_result(const erhe::property::Formula& formula, double result) -> std::string;

// "name", or a type and a name: "int count". Returns the refusal, else empty.
[[nodiscard]] auto parse_formula_name(std::string_view text, std::size_t& out_key, std::string_view& out_name) -> std::string;

// The text with one name in place of another; the component of a vec3 is no name.
[[nodiscard]] auto rename_in_formula(std::string_view text, std::string_view from, std::string_view to) -> std::string;

// The variables of formulas, in the order of their values: one for a number or a bool, three for a vec3.
class Formula_names
{
public:
    // Returns why there cannot be one of the name, else empty.
    [[nodiscard]] auto add(std::string_view name, std::size_t key) -> std::string;
    // Null with out_error when the text is no formula over the names.
    [[nodiscard]] auto compile(std::string_view text, std::string& out_error) const -> std::unique_ptr<erhe::property::Formula>;
    [[nodiscard]] auto get_value_count() const -> std::size_t;

private:
    std::vector<std::string> m_names;
    std::vector<std::string> m_vec3_names;
    std::vector<std::string> m_variables; // as the compiled texts have them
};

// A float, an int or a bool.
class Formula_input
{
public:
    // Of an unlinked input its value.
    [[nodiscard]] auto get_value(const Geometry_payload& payload) const -> double;
    [[nodiscard]] auto to_json  () const -> nlohmann::json; // the value

    std::string name;
    std::size_t key{Geometry_pin_key::float_value};
    double      value{0.0};
    std::string edit;    // the text field
    std::string refusal; // of a text that was not taken
};
[[nodiscard]] auto make_formula_input(std::string_view name, std::size_t key, double value) -> Formula_input;

// The name and type of the text. Returns the refusal, else empty.
[[nodiscard]] auto change_formula_input(Formula_input& input, std::string_view text) -> std::string;

void read_formula_inputs (Kit_field_reader& reader, std::vector<Formula_input>& out_inputs); // the field 'inputs'
[[nodiscard]] auto write_formula_inputs(const std::vector<Formula_input>& inputs) -> nlohmann::json;

class Named_pin
{
public:
    [[nodiscard]] auto operator==(const Named_pin&) const -> bool = default;

    std::string_view name;
    std::size_t      key{0};
};

enum class Pin_side : unsigned int
{
    input = 0,
    output
};

// By old slot, the new one of each pin of the node when those from first on become pins; a new name in the place of one that
// went is a rename. Returns the refusal of a linked pin that goes, else empty.
[[nodiscard]] auto find_new_pin_slots(
    const Geometry_graph_node&               node,
    Pin_side                                 side,
    std::size_t                              first,
    const std::vector<Named_pin>&            pins,
    std::vector<std::optional<std::size_t>>& out_slots
) -> std::string;
[[nodiscard]] auto has_named_pins(const Geometry_graph_node& node, Pin_side side, std::size_t first, const std::vector<Named_pin>& pins) -> bool;
[[nodiscard]] auto has_same_pins (const Geometry_graph_node& lhs, const Geometry_graph_node& rhs) -> bool;

// What a right click on an entry of a list, or its text field, asks for.
enum class List_edit : unsigned int
{
    none = 0,
    move_up,
    move_down,
    remove,
    text // the text field was edited
};

// Of the field drawn last.
[[nodiscard]] auto list_popup_imgui(std::size_t index, std::size_t count) -> List_edit;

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

class List_change
{
public:
    std::size_t index{0};
    List_edit   edit {List_edit::none};
};

// The rows of the inputs, whose pins start at first. A changed value is taken and marks the node; the rest is returned.
[[nodiscard]] auto formula_inputs_imgui(Geometry_graph_node& node, std::vector<Formula_input>& inputs, std::size_t first) -> List_change;

// "a", or with the lowest number behind it that is not taken.
[[nodiscard]] auto make_free_name(std::string_view base, const std::vector<std::string_view>& taken) -> std::string;

} // namespace editor
