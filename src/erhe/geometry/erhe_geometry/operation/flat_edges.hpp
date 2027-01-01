#pragma once

#include <geogram/basic/numeric.h>
#include <glm/glm.hpp>

#include <map>

namespace erhe::geometry { class Edit_mesh; }

namespace erhe::geometry::operation {

// The vector area of a facet and its unit normal (zero without area).
class Facet_area
{
public:
    glm::dvec3 vector_area{0.0};
    glm::dvec3 normal     {0.0};
};

// Which edges of an Edit_mesh lie inside a face (doc/erhe/geometry.md "Flat faces"). Facet areas are kept from the first use.
class Flat_edges
{
public:
    explicit Flat_edges(const Edit_mesh& edit_mesh);

    // True when the facet has b right after a.
    [[nodiscard]] auto is_directed_in_facet(GEO::index_t facet, GEO::index_t a, GEO::index_t b) const -> bool;

    // Exactly two facets, which run along the edge in opposite directions.
    [[nodiscard]] auto is_between_two_facets(GEO::index_t edge) const -> bool;

    [[nodiscard]] auto get_facet_area(GEO::index_t facet) -> const Facet_area&;

    // The flat edge of the selection rules (erhe_geometry/selection_rule.hpp); false for GEO::NO_INDEX.
    [[nodiscard]] auto is_flat(GEO::index_t edge) -> bool;

    // Flat and without a sharpness: the two facets are one face.
    [[nodiscard]] auto is_inside_face(GEO::index_t edge) -> bool;

private:
    const Edit_mesh&                   m_edit_mesh;
    std::map<GEO::index_t, Facet_area> m_facet_areas;
};

} // namespace erhe::geometry::operation
