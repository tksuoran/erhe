#include "erhe_geometry/shapes/grid_count.hpp"

#include <fmt/format.h>

#include <cstdint>
#include <limits>
#include <stdexcept>

namespace erhe::geometry::shapes {

auto get_grid_count(const int a, const int b) -> int
{
    constexpr int64_t max_count = std::numeric_limits<int>::max() / 4; // corners of a quad
    const int64_t     count     = static_cast<int64_t>(a) * static_cast<int64_t>(b);
    if ((a < 0) || (b < 0) || (count > max_count)) {
        throw std::length_error{fmt::format("a shape of {} x {} parts is more than a mesh can have", a, b)};
    }
    return static_cast<int>(count);
}

} // namespace erhe::geometry::shapes
