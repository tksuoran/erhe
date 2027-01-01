#pragma once

#include "erhe_geometry/selection_rule.hpp"

#include <geogram/basic/numeric.h>

#include <cstddef>
#include <string>
#include <vector>

namespace erhe::geometry { class Geometry; }
namespace erhe::graph    { class Pin; }

// A `selection` input of a node that works on a mesh (doc/editor/geometry_nodes.md "A node with a selection input").

namespace editor {

class Geometry_payload;

// Why a link of the input gives no selection; empty when each does, and for an input without links.
[[nodiscard]] auto check_selection_input(const erhe::graph::Pin& pin) -> std::string;

// The rule as a short text for a row of a node; `none` without one.
[[nodiscard]] auto describe_selection_input(const Geometry_payload& selection) -> std::string;

// What a selection takes of one mesh: ascending indices of facets, or edges as the sets of the operations hold them.
class Taken_elements
{
public:
    [[nodiscard]] auto get_count() const -> std::size_t;
    [[nodiscard]] auto is_empty () const -> bool { return get_count() == 0; }

    erhe::geometry::Selection_form              form{erhe::geometry::Selection_form::facets};
    std::vector<GEO::index_t>                   facets;
    std::vector<erhe::geometry::Selection_edge> edges;
    std::size_t                                 total_count{0}; // the facets of the mesh, or its edges but the flat ones
};

// All elements without a selection. Adds a warning for each tag that no face has, and one when nothing is taken. On the
// evaluation worker.
[[nodiscard]] auto take_selected_elements(
    const Geometry_payload&         selection,
    const erhe::geometry::Geometry& geometry,
    erhe::geometry::Selection_form  form,
    std::vector<std::string>&       out_warnings
) -> Taken_elements;

} // namespace editor
