#pragma once

#include "geometry_graph/nodes/formula_inputs.hpp"
#include "geometry_graph/nodes/shown_text_node.hpp"

#include "erhe_property/formula.hpp"

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace editor {

inline constexpr std::string_view c_formula_profile_node_type{"formula_profile"};

// Rows of formulas over named inputs, run for i from 0 to the count n: the points of a profile after those of the linked one
// (doc/editor/geometry_nodes.md "Formula profile").
class Formula_profile_node : public Shown_text_node
{
public:
    Formula_profile_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    [[nodiscard]] auto get_evaluation_problem() const -> std::string override;
    void take_evaluation_state(const Geometry_graph_node& from) override;
    [[nodiscard]] auto takes_results_of(const Geometry_graph_node& shadow_node) const -> bool override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;

    [[nodiscard]] auto get_input_value(std::size_t slot) const -> nlohmann::json; // of an input without a link; null: none

private:
    class Row
    {
    public:
        std::string                              text; // "x; y" or "x; y; slot"
        std::unique_ptr<erhe::property::Formula> x;
        std::unique_ptr<erhe::property::Formula> y;
        std::unique_ptr<erhe::property::Formula> slot; // null: the part's
        std::string                              edit; // the text field
        std::string                              refusal; // of a text that was not taken; the row goes on with text
    };
    class State
    {
    public:
        std::vector<Formula_input> inputs;
        std::vector<Row>           rows;
        int                        count{1};
    };

    // Return the refusal, else empty.
    [[nodiscard]] static auto compile_row(const Formula_names& names, const std::string& text, Row& out_row) -> std::string;
    [[nodiscard]] static auto compile    (const std::vector<std::string>& texts, State& io_state) -> std::string;
    [[nodiscard]] auto make_state(const nlohmann::json& in, State& out) const -> std::string;
    // Takes the state or, with the refusal, nothing.
    [[nodiscard]] auto adopt     (State&& state) -> std::string;
    void make_pins();
    [[nodiscard]] auto get_texts() const -> std::vector<std::string>;
    // Of a widget: the lists with one change made.
    [[nodiscard]] auto edit_lists       (const std::vector<Formula_input>& inputs, const std::vector<std::string>& texts) -> std::string;
    [[nodiscard]] auto change_input_text(std::size_t index, const std::string& text) -> std::string;
    void change_input(const List_change& change);
    void rows_imgui  ();
    // The points of the rows after those of the linked profile. Returns why there is no profile, else empty.
    [[nodiscard]] auto add_points(std::vector<glm::vec2>& io_points, std::vector<int>& io_slots) const -> std::string;
    void make_shown(Shown& out) const override;

    State       m_state;
    std::string m_problem;      // of the last evaluation
    std::string m_list_refusal; // of a move, an add or a removal
};

}
