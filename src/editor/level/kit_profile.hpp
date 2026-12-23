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
    std::vector<int>       slots; // empty, or for each point the slot of a lathe's band that ends at it; c_kit_part_own_slot: the part's
};

constexpr std::size_t c_max_kit_profile_points = 256;
constexpr int         c_kit_part_own_slot      = -1;

} // namespace editor
