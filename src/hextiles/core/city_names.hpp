#pragma once

#include <string>
#include <vector>

namespace hextiles {

class Random;

// Different names for the cities of a new game; count is at most max_city_count
[[nodiscard]] auto draw_city_names(Random& random, int count) -> std::vector<std::string>;

} // namespace hextiles
