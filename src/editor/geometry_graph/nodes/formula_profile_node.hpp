#pragma once

#include "geometry_graph/nodes/shown_text_node.hpp"

#include "erhe_property/formula.hpp"

#include <array>
#include <memory>
#include <string>
#include <vector>

namespace editor {

// Rows of formulas over the float inputs a - h, run for i from 0 to the count n: the points of a profile after those of the
// linked one (doc/editor/geometry_nodes.md "Formula profile").
class Formula_profile_node : public Shown_text_node
{
public:
    static constexpr std::size_t c_input_count = 8;

    Formula_profile_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    [[nodiscard]] auto get_evaluation_problem() const -> std::string override;
    void take_evaluation_state(const Geometry_graph_node& from) override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;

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

    [[nodiscard]] static auto make_row(const std::string& text, Row& out_row) -> std::string;
    // Takes all or, with the refusal, nothing.
    [[nodiscard]] auto read_fields(const nlohmann::json& in) -> std::string;
    // The points of the rows after those of the linked profile. Returns why there is no profile, else empty.
    [[nodiscard]] auto add_points(std::vector<glm::vec2>& io_points, std::vector<int>& io_slots) const -> std::string;
    [[nodiscard]] auto uses(std::size_t input) const -> bool;
    [[nodiscard]] auto uses_pin(const erhe::graph::Pin& pin) const -> bool override;
    void make_shown(Shown& out) const override;

    std::vector<Row>                 m_rows;
    std::array<float, c_input_count> m_inputs {};
    int                              m_count  {1};
    std::string                      m_problem; // of the last evaluation
};

}
