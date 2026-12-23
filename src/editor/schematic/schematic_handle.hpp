#pragma once

#include <glm/glm.hpp>

namespace editor {

enum class Schematic_handle_kind : unsigned int {
    distance = 0,
    angle
};

// Where a handle node puts its viewport handle: evaluated, in world space (doc/editor/schematic_view.md "Handle nodes").
class Schematic_handle
{
public:
    Schematic_handle_kind kind           {Schematic_handle_kind::distance};
    const char*           problem        {nullptr}; // why no view shows it; null: one can, and what follows holds
    glm::vec3             start          {0.0f};    // distance: where the value is 0; angle: the center
    glm::vec3             grip           {0.0f};
    glm::vec3             direction      {0.0f};    // unit; angle: across the arc's plane, the value grows counterclockwise seen from its tip
    float                 world_per_unit {0.0f};    // distance: meters the grip moves for a value one larger
    float                 meters_per_unit{0.0f};    // the same in the frame of the anchor
    glm::vec3             axis_u         {0.0f};    // angle: from the center to 0 and 90 degrees
    glm::vec3             axis_v         {0.0f};
    float                 angle          {0.0f};    // angle: radians
};

// How far a drag is from where it began.
class Schematic_handle_motion
{
public:
    float amount{0.0f}; // distance: meters along the direction; angle: degrees
};

enum class Schematic_snap_step : unsigned int {
    editor = 0, // that of a transform tool, which the node's own beats
    given       // in units of the value
};

} // namespace editor
