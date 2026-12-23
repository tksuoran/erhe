#pragma once

#include "geometry_graph/nodes/shown_text_node.hpp"

#include "erhe_property/formula.hpp"

#include <array>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace editor {

inline constexpr std::string_view c_formulas_node_type{"formulas"};

// Rows of "name = formula" over named float inputs and the rows before, each an output (doc/editor/geometry_nodes.md "Formulas").
class Formulas_node : public Shown_text_node
{
public:
    Formulas_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    [[nodiscard]] auto get_evaluation_problem() const -> std::string override;
    void take_evaluation_state(const Geometry_graph_node& from) override;
    [[nodiscard]] auto takes_results_of(const Geometry_graph_node& shadow_node) const -> bool override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;

    [[nodiscard]] auto get_input_value(std::size_t slot) const -> float; // of an input without a link

private:
    class Input
    {
    public:
        std::string name;
        float       value{0.0f};
        std::string edit;    // the text field
        std::string refusal; // of a name that was not taken
    };
    class Row
    {
    public:
        std::string                                             text; // "name = formula", with a type before the name
        std::string                                             name;
        std::size_t                                             key{0}; // of the pin
        std::array<std::unique_ptr<erhe::property::Formula>, 3> formulas; // the components of a vec3, else the first alone
        std::string                                             edit;
        std::string                                             refusal;
    };
    class State
    {
    public:
        std::vector<Input> inputs;
        std::vector<Row>   rows;
    };

    [[nodiscard]] static auto make_input(const std::string& name, float value) -> Input;
    [[nodiscard]] static auto parse_row (const std::string& text, Row& out_row, std::array<std::string_view, 3>& out_formulas) -> std::string;
    // Compiles the texts. Returns the refusal, else empty.
    [[nodiscard]] static auto compile(const std::vector<std::string>& texts, State& io_state) -> std::string;
    [[nodiscard]] auto make_state   (const nlohmann::json& in, State& out) const -> std::string;
    // Where the links of each pin go in the state; a renamed pin is the one that takes the place of one that went.
    [[nodiscard]] auto find_new_slots(const State& state, New_slots& out_inputs, New_slots& out_outputs) const -> std::string;
    // Takes the state or, with the refusal, nothing.
    [[nodiscard]] auto adopt(State&& state) -> std::string;
    void make_pins();
    [[nodiscard]] auto compute() -> std::string; // sets the outputs; returns the first problem
    void make_shown(Shown& out) const override;

    void inputs_imgui();
    void rows_imgui  ();
    [[nodiscard]] auto get_texts() const -> std::vector<std::string>;
    // Of a widget: the lists with one change made.
    [[nodiscard]] auto edit_lists(const std::vector<Input>& inputs, const std::vector<std::string>& texts) -> std::string;
    [[nodiscard]] auto rename_input(std::size_t index, const std::string& name) -> std::string;
    [[nodiscard]] auto change_row  (std::size_t index, const std::string& text) -> std::string;

    State               m_state;
    std::vector<double> m_values;  // of the inputs and the rows, while they are computed
    std::string         m_problem; // of the last evaluation
    std::string         m_list_refusal; // of a move, an add or a removal
};

}
