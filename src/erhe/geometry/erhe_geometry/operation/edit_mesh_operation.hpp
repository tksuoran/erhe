#pragma once

#include "erhe_geometry/edit_mesh.hpp"
#include "erhe_geometry/operation/geometry_operation.hpp"

#include <vector>

namespace erhe::geometry::operation {

// A Geometry_operation whose result is composed on an Edit_mesh scratch.
// The constructor loads m_edit_mesh from the source (which must have edge
// connectivity). A subclass's build() runs Edit_mesh primitives on
// m_edit_mesh, then calls emit(), which writes the scratch into the
// destination through the provenance tables, so every attribute is
// interpolated from the source and remap_component_selection() maps a
// source vertex to the destination vertex whose provenance is that vertex
// with weight 1, and a source facet to the destination facets carrying it.
class Edit_mesh_operation : public Geometry_operation
{
public:
    Edit_mesh_operation(const Geometry& source, Geometry& destination);

    // By facet of the destination that emit() wrote: whether it is another facet than the one of the source it comes
    // from (other vertices, or one of them at another place), or comes from none.
    [[nodiscard]] auto get_changed_facets() const -> std::vector<bool>;

protected:
    // Compacts the scratch (tombstoned elements dropped) into the
    // destination: vertices in one create_vertices(n), then one polygon per
    // live facet, provenance recorded for every vertex, corner and facet;
    // attribute interpolation, then the scratch positions (the authority for
    // positions), sanitize() and process() with structural_post_process_flags;
    // finally edge sharpness for every scratch edge that carries it. A wire
    // edge (no facets) has no destination edge; a loose vertex is emitted.
    void emit();

    // Called by emit() when the destination facets exist, one for each live scratch facet in slot order, before
    // anything renumbers them: a facet attribute written here stays with its facet.
    virtual void write_emitted_facets() {}

    // Called by emit() when the destination corners have their interpolated attributes and the vertices their positions,
    // before anything renumbers them: a normal written here stays with its corner.
    virtual void write_emitted_normals() {}

    // After emit(): the destination vertex of a live scratch vertex
    // (GEO::NO_INDEX for a deleted one).
    [[nodiscard]] auto get_emitted_vertex(GEO::index_t scratch_vertex) const -> GEO::index_t;

    Edit_mesh m_edit_mesh;

private:
    std::vector<GEO::index_t> m_scratch_to_dst_vertex;
};

} // namespace erhe::geometry::operation
