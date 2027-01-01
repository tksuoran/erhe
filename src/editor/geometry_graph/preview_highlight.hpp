#pragma once

#include "erhe_geometry/selection_rule.hpp"

#include <geogram/basic/numeric.h>

#include <cstddef>
#include <memory>
#include <span>
#include <vector>

namespace erhe::geometry { class Geometry; }

// What a node with a selection input took, in the picture of its preview (doc/editor/geometry_nodes.md "Highlight of the preview").

namespace editor {

class Preview_highlight
{
public:
    std::vector<GEO::index_t>                       facets; // of the mesh the preview shows, drawn in the highlight color
    std::vector<erhe::geometry::Selection_edge>     edges;  // of edge_geometry, drawn as bars
    std::shared_ptr<const erhe::geometry::Geometry> edge_geometry;
    std::size_t                                     taken_count{0}; // of the selection
};

// The edges where the facets end.
[[nodiscard]] auto get_outline_edges(const erhe::geometry::Geometry& geometry, std::span<const GEO::index_t> facets) -> std::vector<erhe::geometry::Selection_edge>;

// A copy with the facets in the highlight color.
[[nodiscard]] auto make_tinted_geometry(const erhe::geometry::Geometry& render_geometry, std::span<const GEO::index_t> facets) -> std::shared_ptr<erhe::geometry::Geometry>;

// A bar of four sides along each edge, its thickness by the size of the geometry; null when no edge has a length.
[[nodiscard]] auto make_edge_bars(const erhe::geometry::Geometry& geometry, std::span<const erhe::geometry::Selection_edge> edges) -> std::shared_ptr<erhe::geometry::Geometry>;

} // namespace editor
