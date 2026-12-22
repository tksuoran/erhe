#pragma once

#include "level/kit_shape.hpp"

#include <memory>
#include <string>
#include <vector>

namespace editor {

class Kit_part_list;

// What one run of a graph shape gives at a set of parameter values; immutable, so it outlives the run's instance.
class Kit_shape_products
{
public:
    std::string                          error; // not empty: the values give no shape
    std::shared_ptr<const Kit_part_list> mesh;
    Kit_collision                        collision    {Kit_collision::convex_hull};
    float                                ceiling_scale{1.0f};
    std::vector<Kit_side>                seam_sides;
};

} // namespace editor
