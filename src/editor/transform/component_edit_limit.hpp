#pragma once

#include "erhe_geometry/operation/limit_cause.hpp"

#include <geogram/basic/numeric.h>

#include <cstddef>
#include <limits>
#include <string>

namespace editor {

// The limit of the value of a component edit for one sign of the value (doc/editor/transform.md "Limit of a drag").
class Component_edit_limit
{
public:
    float                                  limit       {std::numeric_limits<float>::infinity()}; // a size, as the operation reports it
    float                                  stop        {std::numeric_limits<float>::infinity()}; // a size: where the value stops, the limit or just short of it
    erhe::geometry::operation::Limit_cause cause       {erhe::geometry::operation::Limit_cause::none};
    float                                  edge_length {0.0f};
    GEO::index_t                           facet       {GEO::NO_INDEX}; // of the geometry before the edit
    std::size_t                            turned_walls{0};             // they stop nothing
};

// What an edit with a limit tells in the drag readout, the status line and MCP get_transform_state.
class Component_edit_state
{
public:
    const char*          kind      {""};    // the transform mode or the scalar edit
    const char*          label     {""};    // of the undo entry
    float                value     {0.0f};  // in units of the mesh that sets the limit
    float                depth     {0.0f};  // of an inset, in the same units
    bool                 is_stopped{false}; // the value is at the stop
    Component_edit_limit limit;             // of the sign of the value; of several meshes the least in world units
    std::string          mesh_name;         // of that mesh
    std::string          limit_text;        // "limit 1: an edge 1 long is used up"; empty without a limit
    std::string          turned_walls_text; // empty without turned walls
    std::string          status_text;       // label, value and both texts
};

// Fills the texts of the limit; of_what (" of Box", or empty) follows a face number.
void describe(Component_edit_state& state, const std::string& of_what);

// Fills status_text from label, value, depth and the texts of the limit. Keeps the capacity of the string.
void describe_status(Component_edit_state& state);

} // namespace editor
