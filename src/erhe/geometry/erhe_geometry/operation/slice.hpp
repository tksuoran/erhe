#pragma once

#include <geogram/basic/numeric.h>

#include <span>
#include <vector>

namespace erhe::geometry { class Geometry; }

// A mesh cut at planes across an axis (doc/erhe/geometry.md "Slice").

namespace erhe::geometry::operation {

enum class Mesh_axis : unsigned int {
    x = 0,
    y,
    z
};

class Slice_result
{
public:
    std::vector<GEO::index_t> source_facets; // of each destination facet
};

// source has edges and is not changed. Each facet that crosses a plane (the coordinate `axis` is one of positions) is
// split there; nothing else changes and no gap opens.
void slice(
    const Geometry&         source,
    Geometry&               destination,
    Mesh_axis               axis,
    std::span<const double> positions,
    Slice_result*           result = nullptr
);

} // namespace erhe::geometry::operation
