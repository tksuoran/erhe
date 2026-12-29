#pragma once

#include <glm/glm.hpp>

namespace power_deluxe {

// Simplex noise in four dimensions, with the same bits on every platform
[[nodiscard]] auto get_simplex_noise(glm::vec4 v) -> float;

} // namespace power_deluxe
