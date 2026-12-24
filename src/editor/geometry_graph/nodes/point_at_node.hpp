#pragma once

#include "geometry_graph/nodes/shown_text_node.hpp"

#include <string>
#include <string_view>

namespace editor {

inline constexpr std::string_view c_point_at_node_type{"point_at"};

// The coordinates of one point of a list, as numbers (doc/editor/geometry_nodes.md "Point at").
class Point_at_node : public Shown_text_node
{
public:
    Point_at_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    [[nodiscard]] auto get_evaluation_problem() const -> std::string override;
    void take_evaluation_state(const Geometry_graph_node& from) override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;

private:
    void make_shown(Shown& out) const override;

    int         m_index{-1}; // below 0 it counts from the end
    std::string m_problem;   // of the last evaluation
};

}
