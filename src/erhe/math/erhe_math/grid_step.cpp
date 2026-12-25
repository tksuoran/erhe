#include "erhe_math/grid_step.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace erhe::math {

auto get_nice_step(const float raw_step) -> float
{
    if (!(raw_step > 0.0f) || !std::isfinite(raw_step)) {
        return 1.0f;
    }
    const float power    = std::pow(10.0f, std::floor(std::log10(raw_step)));
    const float mantissa = raw_step / power;
    if (mantissa < 1.5f) return 1.0f * power;
    if (mantissa < 3.5f) return 2.0f * power;
    if (mantissa < 7.5f) return 5.0f * power;
    return 10.0f * power;
}

auto get_grid_step(const float minimum, const float maximum, const float pixels, const float spacing) -> float
{
    const float raw_step = (maximum - minimum) * (spacing / std::max(pixels, 1.0f));
    // Even after rounding to a nice step, adding it must advance a float at either end.
    const float resolution = std::max(std::abs(minimum), std::abs(maximum)) * std::numeric_limits<float>::epsilon();
    return get_nice_step(std::max({raw_step, resolution, std::numeric_limits<float>::min()}));
}

} // namespace erhe::math
