#pragma once

#include "level/kit_shape.hpp"

#include <string>

namespace editor::kit_test {

// Whether converted may replace reference (doc/plans/level_kit_graph_shapes.md D8): the first difference, by name and
// value, with the reference's value last; empty: none. The checks that no parameter values change.
[[nodiscard]] auto compare_kit_shape_declarations(const Kit_shape_definition& reference, const Kit_shape_definition& converted) -> std::string;

// The declarations, then what both give at the values, which are of reference.
[[nodiscard]] auto compare_kit_shapes(const Kit_shape_definition& reference, const Kit_shape_definition& converted, const Kit_parameter_values& values) -> std::string;

// At the defaults, the range corners, each label and three seeds: what the test of a converted shape runs.
[[nodiscard]] auto compare_kit_shapes_over_sweep(const Kit_shape_definition& reference, const Kit_shape_definition& converted) -> std::string;

} // namespace editor::kit_test
