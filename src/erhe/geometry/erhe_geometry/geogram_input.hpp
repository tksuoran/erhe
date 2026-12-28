#pragma once

#include <geogram/basic/numeric.h>

#include <stdexcept>
#include <string_view>

namespace GEO { class Mesh; }

namespace erhe::geometry {

// A mesh that Geogram's algorithms cannot take; what() is the reason, for the user (doc/erhe/geogram.md "Input check").
class Geogram_input_error : public std::runtime_error
{
public:
    using std::runtime_error::runtime_error;
};

// The first vertex with a coordinate that is NaN or infinite; GEO::NO_INDEX: none.
[[nodiscard]] auto find_non_finite_vertex(const GEO::Mesh& mesh) -> GEO::index_t;

// Throws Geogram_input_error for a position that is not finite and for a facet that names no vertex of the mesh.
void check_geogram_input(const GEO::Mesh& mesh, std::string_view mesh_name = "the mesh");

// Throws Geogram_input_error for a facet of at least min_corner_count corners that has a vertex at two corners in a row.
void check_no_repeated_vertices(const GEO::Mesh& mesh, GEO::index_t min_corner_count, std::string_view mesh_name = "the mesh");

} // namespace erhe::geometry
