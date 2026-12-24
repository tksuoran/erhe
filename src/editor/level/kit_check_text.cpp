#include "level/kit_check_text.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cmath>

namespace editor {

namespace {

// The value in units of the last digit.
[[nodiscard]] auto to_units(const float value, const int decimals) -> double
{
    return std::round(static_cast<double>(value) * std::pow(10.0, decimals));
}

[[nodiscard]] auto print_units(const double units, const int decimals) -> std::string
{
    return fmt::format("{:.{}f}", (units == 0.0) ? 0.0 : (units / std::pow(10.0, decimals)), decimals); // no "-0.000"
}

} // anonymous namespace

auto print_check_number(const float value, const int decimals) -> std::string
{
    return print_units(to_units(value, decimals), decimals);
}

auto print_failed_check_number(const float value, const Kit_check_failure failure, const float limit, const int decimals) -> std::string
{
    const double units       = to_units(value, decimals);
    const double limit_units = to_units(limit, decimals);
    return print_units((failure == Kit_check_failure::less) ? std::min(units, limit_units - 1.0) : std::max(units, limit_units + 1.0), decimals);
}

auto print_check_length(const float value) -> std::string
{
    return print_check_number(value, c_check_length_decimals);
}

auto print_short_length(const float value, const float least) -> std::string
{
    return print_failed_check_number(value, Kit_check_failure::less, least, c_check_length_decimals);
}

auto print_long_length(const float value, const float most) -> std::string
{
    return print_failed_check_number(value, Kit_check_failure::greater, most, c_check_length_decimals);
}

auto print_check_angle(const float value) -> std::string
{
    return print_check_number(value, c_check_angle_decimals);
}

auto print_steep_angle(const float value, const float most) -> std::string
{
    return print_failed_check_number(value, Kit_check_failure::greater, most, c_check_angle_decimals);
}

} // namespace editor
