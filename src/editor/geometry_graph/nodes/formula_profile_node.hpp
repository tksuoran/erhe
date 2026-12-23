#pragma once

#include "geometry_graph/nodes/formula_rows_node.hpp"

#include <string_view>

namespace editor {

inline constexpr std::string_view c_formula_profile_node_type{"formula_profile"};

// Formula rows that give the points of a profile, after those of the linked one (doc/editor/geometry_nodes.md "Formula profile").
class Formula_profile_node : public Formula_rows_node
{
public:
    Formula_profile_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;

private:
    void make_shown(Shown& out) const override;
};

}
