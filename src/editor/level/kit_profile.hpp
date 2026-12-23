#pragma once

#include <glm/glm.hpp>

#include <cstddef>
#include <vector>

namespace editor {

// A row of points in a plane: the (radius, y) of the rings of a lathe, or the (x, z) of its plan.
class Kit_profile
{
public:
    std::vector<glm::vec2> points;
};

constexpr std::size_t c_max_kit_profile_points = 256;

} // namespace editor
