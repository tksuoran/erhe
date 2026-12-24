#pragma once

#include <glm/glm.hpp>

namespace hextiles {

// Simplex noise in four dimensions, with the same bits on every platform
[[nodiscard]] auto get_simplex_noise(glm::vec4 v) -> float;

} // namespace hextiles
