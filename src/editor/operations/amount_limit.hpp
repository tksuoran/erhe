#pragma once

#include "erhe_geometry/operation/limit_cause.hpp"

#include <geogram/basic/numeric.h>

#include <cstddef>
#include <string>
#include <string_view>

namespace editor {

// The limit of an amount ("width", "thickness", "distance") and the edge or face that sets it: the words of the
// geometry graph nodes and of the drags of the mesh tools (doc/editor/transform.md "Limit of a drag").
class Amount_limit
{
public:
    const char*                            name       {""};
    float                                  asked      {0.0f}; // with its sign
    float                                  limit      {0.0f}; // a size
    erhe::geometry::operation::Limit_cause cause      {erhe::geometry::operation::Limit_cause::none};
    float                                  edge_length{0.0f};
    GEO::index_t                           facet      {GEO::NO_INDEX};
};

// "none", "edge", "facet", "reach": the cause in MCP replies.
[[nodiscard]] auto c_str(erhe::geometry::operation::Limit_cause cause) -> const char*;

// Down to four digits, so that the amount named is one with room.
[[nodiscard]] auto describe_room(float limit) -> std::string;

// The amount with room, with the sign of the amount asked.
[[nodiscard]] auto describe_room(const Amount_limit& limit) -> std::string;

// What happens at the limit: "an edge 1 long is used up", "face 3 of the input is reached" with of_what " of the input".
[[nodiscard]] auto describe_limit_place(const Amount_limit& limit, std::string_view of_what) -> std::string;

// The walls that no distance makes right.
[[nodiscard]] auto describe_turned_walls(std::size_t count) -> std::string;

} // namespace editor
