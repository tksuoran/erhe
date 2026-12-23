#pragma once

#include "level/kit_connector.hpp"
#include "level/kit_light.hpp"
#include "level/kit_shape.hpp"
#include "level/kit_standard_property.hpp"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace editor {

class Kit_part_list;

// One value the shape supplies over its connector.
class Kit_shape_supply
{
public:
    const char*                connector{""}; // static storage, as Kit_connector::name
    Kit_standard_property      property {Kit_standard_property::room_height};
    int                        priority {0};
    float                      length   {0.0f};
    std::optional<std::size_t> slot;          // of a material
};

// What one run of a graph shape gives at a set of parameter values; immutable, so it outlives the run's instance.
class Kit_shape_products
{
public:
    std::string                          error; // not empty: the values give no shape
    std::optional<std::size_t>           problem_node_index; // of the asset node the error is of, when it is of one
    std::shared_ptr<const Kit_part_list> mesh;
    Kit_collision                        collision    {Kit_collision::convex_hull};
    float                                ceiling_scale{1.0f};
    std::vector<Kit_side>                seam_sides;
    std::vector<Kit_connector>           connectors; // those the values have
    std::vector<Kit_shape_supply>        supply;     // over them
    std::vector<Kit_light_frame>         light_frames;
    std::string                          combination_failure; // the message of the first check that fails, else empty
    std::string                          walkability_failure; // the same for the agent of the run
};

} // namespace editor
