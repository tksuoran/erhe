#pragma once

#include "geometry_graph/nodes/formula_rows_node.hpp"

#include <string_view>

namespace editor {

inline constexpr std::string_view c_formula_points_node_type{"formula_points"};

// Formula rows that give a list of points in space, after those of the linked one; a row can be a ring of points
// (doc/editor/geometry_nodes.md "Formula points").
class Formula_points_node : public Formula_rows_node
{
public:
    Formula_points_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;

private:
    // The count, which a linked profile gives.
    [[nodiscard]] auto get_count() const -> int;
    void make_shown(Shown& out) const override;
};

}
