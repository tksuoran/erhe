#pragma once

#include "level/kit_shape.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace editor::kit_test {

// Whether converted may replace reference (doc/plans/level_kit_graph_shapes.md D8): the first difference, by name and
// value, with the reference's value last; empty: none. The checks that no parameter values change.
[[nodiscard]] auto compare_kit_shape_declarations(const Kit_shape_definition& reference, const Kit_shape_definition& converted) -> std::string;

// Whether the texts are equal but for their numbers of two or more decimals, each within one unit of its last printed
// digit: formulas compute in double where the generators do in float. Both print the same count of decimals.
[[nodiscard]] auto is_same_check_message(std::string_view reference, std::string_view converted) -> bool;

// The declarations, then what both give at the values, which are of reference.
[[nodiscard]] auto compare_kit_shapes(const Kit_shape_definition& reference, const Kit_shape_definition& converted, const Kit_parameter_values& values) -> std::string;

// What the test of a converted shape runs: for the defaults and each other label the insides of the ranges, a series of
// values over all of them and the range corners; for each two other labels the insides and the series; for three seeds the series.
// Also the places near the first where the reference steps or a check starts to fail (doc/editor/level_kit_graph_shapes.md "Converting a C++ shape").
[[nodiscard]] auto compare_kit_shapes_over_sweep(const Kit_shape_definition& reference, const Kit_shape_definition& converted) -> std::string;

enum class Kit_sweep_part_kind : unsigned int { defaults = 0, label, label_pairs, seeds };

// A part of the sweep that a test case runs alone; the parts of get_kit_sweep_parts() are the whole sweep.
class Kit_sweep_part
{
public:
    std::string         name; // of letters, digits and underscores where the labels are
    Kit_sweep_part_kind kind{Kit_sweep_part_kind::defaults};
    std::string         parameter; // of a label
    std::string         label;
};

[[nodiscard]] auto get_kit_sweep_parts               (const Kit_shape_definition& reference) -> std::vector<Kit_sweep_part>;
[[nodiscard]] auto compare_kit_shapes_over_sweep_part(const Kit_shape_definition& reference, const Kit_shape_definition& converted, const Kit_sweep_part& part) -> std::string;

} // namespace editor::kit_test
