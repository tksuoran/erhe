#include "kit_shape_test_support.hpp"

// The shapes that are files alone (res/editor/kit_shapes), without a shape of the code.
namespace editor::kit_test {

auto get_graph_rows() -> Kit_shape_rows
{
    Kit_shape_rows rows;
    rows.shapes          = {"architecture.opening_wall", "architecture.window_row"};
    rows.components      = {{"architecture.opening_wall", Kit_component_rule::exactly, 1}};
    rows.triangle_counts = {{"architecture.opening_wall", 32}, {"architecture.window_row", 252}};
    rows.pins            = {
        {"architecture.opening_wall 1", 16, 32, 96, 0x4dcff574d71681d5ull, {-2.00000f, 0.00000f, -0.12500f}, {2.00000f, 3.00000f, 0.12500f}, {0.40000f, 1.50000f, 0.00000f}, 26.20000f},
        {"architecture.window_row 1", 122, 147, 546, 0xed77248f94fadf36ull, {-2.00000f, 0.00000f, -0.12500f}, {2.00000f, 3.00000f, 0.12500f}, {0.00000f, 1.99198f, 0.00000f}, 24.86621f}
    };
    return rows;
}

} // namespace editor::kit_test
