#pragma once

#include "tools/mesh_component_selection.hpp" // Mesh_component_mode, Mesh_edge_key
#include "transform/component_edit_limit.hpp"

#include "erhe_geometry/operation/extrude_faces.hpp"
#include "erhe_primitive/enums.hpp"

#include <geogram/basic/numeric.h>
#include <geogram/basic/geometry.h> // GEO::vec3f

#include <memory>
#include <set>
#include <vector>

namespace erhe::geometry { class Geometry; }

namespace editor {

// How the extruded vertices are subsequently moved by the gizmo drag:
//   none   - by the raw gizmo delta (move_directions left empty);
//   group  - each disjoint (connected) selection subset along its own average normal;
//   vertex - each vertex along its own original vertex normal.
enum class Extrude_normal_mode
{
    none,
    group,
    vertex
};

// The walls of a face extrude, for finish_extrude_walls() at the commit.
class Extrude_walls
{
public:
    std::shared_ptr<const erhe::geometry::Geometry> source; // what the extrusion was built from; it stays as it is
    std::set<GEO::index_t>                          facets; // of the source: the moved ones
    erhe::geometry::operation::Detached_facets      detached;
};

// Result of building an extruded copy of a Geometry from a mesh component selection.
class Extrude_result
{
public:
    std::shared_ptr<erhe::geometry::Geometry> geometry;           // copy of source + extrude topology
    std::vector<GEO::index_t>                 moved_vertices;      // vertices the gizmo moves (duplicates + interior)
    std::vector<GEO::vec3f>                   move_directions;     // normal modes only: per moved vertex, the unit
                                                                   // (geometry-local) direction it slides along - its
                                                                   // disjoint subset's average normal (group mode) or
                                                                   // its own original vertex normal (vertex mode);
                                                                   // parallel to moved_vertices, empty in none mode
    std::set<GEO::index_t>                    selection_vertices;  // selection sets to carry onto the new geometry
    std::set<Mesh_edge_key>                   selection_edges;
    std::set<GEO::index_t>                    selection_facets;
    erhe::geometry::operation::Detached_facets detached;           // face mode: the walls

    [[nodiscard]] auto is_valid() const -> bool
    {
        return static_cast<bool>(geometry) && !moved_vertices.empty();
    }
};

// Build a new Geometry that is `source` plus an extrusion of the selected components.
//   - face   : region extrude of `selected_facets` - the vertices on the selection
//              boundary are duplicated, the selected facets are re-pointed to the
//              duplicates, and bridge quads are added along the boundary. Interior
//              vertices (surrounded only by selected facets) move directly.
//   - edge   : each selected edge's endpoints are duplicated and a bridge quad is added.
//   - vertex : each selected vertex is duplicated and a 2-vertex polygon (an implicit
//              edge) is added.
// The duplicated / moved vertices start coincident with their originals; the caller
// moves them with the gizmo. Original vertex / facet indices are preserved, so the
// caller's `selected_facets` stay valid on the result. Returns an invalid result
// (is_valid() == false) when there is nothing to extrude. The result geometry has its
// connectivity / edges / centroids rebuilt. Positions are coincident here, so the new
// faces are degenerate: they store a zero facet normal, which the live move recomputes.
// The new faces of an edge or vertex extrude have the tag `side` in a tagged mesh; the
// walls of a face extrude get theirs from finish_extrude_walls().
//
// When `normal_mode` is `group`, the selection of an edge or vertex extrude is additionally
// partitioned into disjoint connected subsets (edges joined at shared vertices; vertices
// joined by a mesh edge) and each subset's unit average normal is computed;
// `result.move_directions` is then filled parallel to `moved_vertices` so the caller can
// slide each subset along its own normal instead of applying the raw gizmo delta. Faces
// along their normals are extrude_facets_along_normals(). When `vertex`, each moved vertex
// instead gets the unit normal of its own original vertex (the stored vertex normal, else
// the facet-averaged normal). When `none`, `move_directions` is left empty.
[[nodiscard]] auto extrude_mesh_components(
    const erhe::geometry::Geometry& source,
    Mesh_component_mode             mode,
    const std::set<GEO::index_t>&   selected_vertices,
    const std::set<Mesh_edge_key>&  selected_edges,
    const std::set<GEO::index_t>&   selected_facets,
    Extrude_normal_mode             normal_mode
) -> Extrude_result;

// Faces along their normals, by erhe::geometry::operation::extrude_faces() in the mode region
// (doc/editor/transform.md "Extrude along normals"): the mesh of distance 0, which a drag moves.
class Normal_extrude
{
public:
    std::shared_ptr<erhe::geometry::Geometry> geometry;
    std::vector<GEO::index_t>                 moved_vertices;
    std::vector<GEO::vec3>                    move_directions; // mesh space, per unit of distance, parallel to moved_vertices
    Component_edit_limit                      limit;           // of the distances above 0

    [[nodiscard]] auto is_valid() const -> bool
    {
        return static_cast<bool>(geometry) && !moved_vertices.empty();
    }
};

// What extrude_faces() leaves of a distance with its clamp.
class Normal_extrude_commit
{
public:
    std::shared_ptr<erhe::geometry::Geometry> geometry;
    std::set<GEO::index_t>                    selected_facets; // what the facets taken are now
    bool                                      is_welded{false}; // at the limit: vertices, facets and corners have other indices than in the drag
};

[[nodiscard]] auto extrude_facets_along_normals(const erhe::geometry::Geometry& source, const std::set<GEO::index_t>& facets) -> Normal_extrude;

// The limit of the distances of one sign (below 0: sign < 0), and where a drag stops.
[[nodiscard]] auto get_normal_extrude_limit(const erhe::geometry::Geometry& source, const std::set<GEO::index_t>& facets, float sign) -> Component_edit_limit;

// normal_style: of the build that shows the mesh. Where the weld joins vertices, a corner keeps on it the normal its
// corner of the source shows, as the node Extrude Faces does for every corner.
[[nodiscard]] auto commit_normal_extrude(const erhe::geometry::Geometry& source, const std::set<GEO::index_t>& facets, float distance, erhe::primitive::Normal_style normal_style) -> Normal_extrude_commit;

// After the move of an edge or vertex extrude: stores the facet normal on the corners that
// carry no normal (the new faces), which is what they show. Degenerate facets are skipped.
void finalize_extrude_normals(erhe::geometry::Geometry& geometry);

// After the move of a face extrude: the walls get what erhe::geometry::operation::extrude_faces()
// gives its walls (doc/erhe/geometry.md "Walls of detached facets").
void finish_extrude_walls(erhe::geometry::Geometry& geometry, const Extrude_walls& walls);

}
