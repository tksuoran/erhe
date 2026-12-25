#pragma once

namespace erhe::math {

// Rounds a raw step to 1, 2 or 5 times a power of ten (ticks of a ruler or a grid).
[[nodiscard]] auto get_nice_step(float raw_step) -> float;

// The nice step of grid lines about `spacing` pixels apart over a range shown on `pixels` pixels.
// Adding it to any value of the range gives another float, so a loop over the lines ends.
[[nodiscard]] auto get_grid_step(float minimum, float maximum, float pixels, float spacing) -> float;

} // namespace erhe::math
