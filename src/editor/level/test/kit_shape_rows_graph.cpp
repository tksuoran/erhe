#include "kit_shape_test_support.hpp"

// The shapes that are files alone (res/editor/kit_shapes), without a shape of the code.
namespace editor::kit_test {

auto get_graph_rows() -> Kit_shape_rows
{
    Kit_shape_rows rows;
    rows.shapes          = {"architecture.opening_wall", "architecture.window_row", "architecture.gutter", "prop.bracket", "prop.cog_wheel", "prop.crate_open"};
    rows.components      = {{"architecture.opening_wall", Kit_component_rule::exactly, 1}, {"architecture.gutter", Kit_component_rule::exactly, 3}, {"prop.crate_open", Kit_component_rule::exactly, 5}};
    rows.triangle_counts = {{"architecture.opening_wall", 32}, {"architecture.window_row", 252}, {"prop.bracket", 344}, {"prop.cog_wheel", 1268}, {"architecture.gutter", 444}, {"prop.crate_open", 140}};
    rows.pins            = {
        {"architecture.opening_wall 1", 16, 32, 96, 0x4dcff574d71681d5ull, {-2.00000f, 0.00000f, -0.12500f}, {2.00000f, 3.00000f, 0.12500f}, {0.40000f, 1.50000f, 0.00000f}, 26.20000f},
        {"architecture.window_row 1", 122, 147, 546, 0xed77248f94fadf36ull, {-2.00000f, 0.00000f, -0.12500f}, {2.00000f, 3.00000f, 0.12500f}, {0.00000f, 1.99198f, 0.00000f}, 24.86621f},
        {"prop.bracket 1", 166, 344, 1032, 0x42a71e5d3b5ee722ull, {-0.10000f, 0.00000f, -0.12500f}, {0.10000f, 0.25000f, 0.12500f}, {0.00000f, 0.07354f, -0.04505f}, 0.21843f},
        {"prop.cog_wheel 1", 624, 632, 2532, 0x3aa822526fbf5657ull, {-0.40000f, 0.00000f, -0.40000f}, {0.40000f, 0.08000f, 0.40000f}, {0.00000f, 0.05000f, -0.00000f}, 1.02655f},
        {"architecture.gutter 1", 228, 222, 888, 0x08b14577aeb9b52bull, {-1.00000f, -0.00000f, -0.08625f}, {1.00000f, 0.12750f, 0.08250f}, {0.00000f, 0.04371f, -0.00271f}, 0.96949f},
        {"prop.crate_open 1", 80, 70, 280, 0x25849865a0f46403ull, {-0.40000f, 0.00000f, -0.30000f}, {0.40000f, 0.50000f, 0.30000f}, {0.00000f, 0.25600f, 0.00000f}, 3.66572f}
    };
    return rows;
}

} // namespace editor::kit_test
