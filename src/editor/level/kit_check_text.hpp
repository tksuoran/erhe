#pragma once

#include <string>

namespace editor {

// The numbers of the messages of kit shape checks (doc/editor/level_kit_graph_shapes.md "The graph of a shape").

enum class Kit_check_failure : unsigned int {
    less = 0, // the value is less than the limit
    greater
};

constexpr int c_check_length_decimals = 3; // metres
constexpr int c_check_angle_decimals  = 2; // degrees
constexpr int c_check_most_decimals   = 6;

[[nodiscard]] auto print_check_number(float value, int decimals) -> std::string;

// A value that fails against a limit: where both print alike, one unit of the last digit beyond the limit.
[[nodiscard]] auto print_failed_check_number(float value, Kit_check_failure failure, float limit, int decimals) -> std::string;

[[nodiscard]] auto print_check_length(float value) -> std::string;
[[nodiscard]] auto print_short_length(float value, float least) -> std::string;
[[nodiscard]] auto print_long_length (float value, float most) -> std::string;
[[nodiscard]] auto print_check_angle (float value) -> std::string;
[[nodiscard]] auto print_steep_angle (float value, float most) -> std::string;

} // namespace editor
