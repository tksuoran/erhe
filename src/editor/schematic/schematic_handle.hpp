#pragma once

#include <glm/glm.hpp>

namespace editor {

enum class Schematic_handle_kind : unsigned int {
    distance = 0
};

// Where a handle node puts its viewport handle: evaluated, in world space (doc/editor/schematic_view.md "Handle nodes").
class Schematic_handle
{
public:
    Schematic_handle_kind kind           {Schematic_handle_kind::distance};
    const char*           problem        {nullptr}; // why no view shows it; null: one can, and what follows holds
    glm::vec3             start          {0.0f};    // where the value is 0
    glm::vec3             grip           {0.0f};
    glm::vec3             direction      {0.0f};    // unit
    float                 world_per_unit {0.0f};    // meters the grip moves for a value one larger
    float                 meters_per_unit{0.0f};    // the same in the frame of the anchor
};

} // namespace editor
