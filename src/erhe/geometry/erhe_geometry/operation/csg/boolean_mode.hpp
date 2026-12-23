#pragma once

namespace erhe::geometry::operation {

// How a mesh boolean runs. The solid is the same.
enum class Boolean_mode : unsigned int
{
    fast = 0,  // on geogram's workers: the vertices, facets and triangulation may differ from run to run
    repeatable // equal inputs give equal meshes to the bit; 2 to 3 times slower
};

} // namespace erhe::geometry::operation
