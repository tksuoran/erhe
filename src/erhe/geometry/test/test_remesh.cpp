#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/operation/remesh.hpp"
#include "erhe_geometry/shapes/sphere.hpp"
#include "erhe_geometry/shapes/torus.hpp"

#include <geogram/basic/command_line.h>
#include <geogram/basic/command_line_args.h>
#include <geogram/mesh/mesh.h>
#include <geogram/mesh/mesh_geometry.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <vector>

using erhe::geometry::Geometry;

namespace {

constexpr unsigned int target_point_count = 2000;

class Remesh_quality
{
public:
    double mean_shape      {0.0}; // of the triangles; 1 is equilateral
    double min_shape       {1.0};
    double edge_deviation  {0.0}; // standard deviation of the edge length by its mean
    double regular_fraction{0.0}; // of the vertices with six triangles
    int    border_edges    {0};
};

auto measure(const GEO::Mesh& mesh) -> Remesh_quality
{
    Remesh_quality   quality;
    std::vector<int> valence(mesh.vertices.nb(), 0);
    double           length_sum         = 0.0;
    double           length_squared_sum = 0.0;
    int              edge_count         = 0;
    for (const GEO::index_t facet : mesh.facets) {
        EXPECT_EQ(mesh.facets.nb_vertices(facet), 3u);
        const GEO::vec3f p0 = erhe::geometry::get_pointf(mesh.vertices, mesh.facets.vertex(facet, 0));
        const GEO::vec3f p1 = erhe::geometry::get_pointf(mesh.vertices, mesh.facets.vertex(facet, 1));
        const GEO::vec3f p2 = erhe::geometry::get_pointf(mesh.vertices, mesh.facets.vertex(facet, 2));
        const double     area        = 0.5 * static_cast<double>(GEO::length(GEO::cross(p1 - p0, p2 - p0)));
        const double     squared_sum = static_cast<double>(GEO::length2(p1 - p0) + GEO::length2(p2 - p1) + GEO::length2(p0 - p2));
        const double     shape       = (squared_sum > 0.0) ? ((4.0 * std::sqrt(3.0) * area) / squared_sum) : 0.0;
        quality.mean_shape += shape;
        quality.min_shape   = std::min(quality.min_shape, shape);
        for (const double length : {GEO::length(p1 - p0), GEO::length(p2 - p1), GEO::length(p0 - p2)}) {
            length_sum         += length;
            length_squared_sum += length * length;
            ++edge_count;
        }
        for (GEO::index_t corner = 0; corner < 3; ++corner) {
            ++valence[mesh.facets.vertex(facet, corner)];
            if (mesh.facets.adjacent(facet, corner) == GEO::NO_FACET) {
                ++quality.border_edges;
            }
        }
    }
    const double mean_length = length_sum / edge_count;
    quality.mean_shape      /= mesh.facets.nb();
    quality.edge_deviation   = std::sqrt(std::max(0.0, (length_squared_sum / edge_count) - (mean_length * mean_length))) / mean_length;
    quality.regular_fraction = static_cast<double>(std::count(valence.begin(), valence.end(), 6)) / static_cast<double>(valence.size());
    return quality;
}

class Remesh_test : public ::testing::Test
{
protected:
    static void SetUpTestSuite()
    {
        GEO::CmdLine::import_arg_group("algo"); // remesh_smooth() reads both, as in the editor
        GEO::CmdLine::import_arg_group("remesh");
    }

    static auto remesh(Geometry& source, const double anisotropy) -> Remesh_quality
    {
        source.process({.flags = Geometry::process_flag_connect | Geometry::process_flag_build_edges});
        Geometry destination{"remeshed"};
        erhe::geometry::operation::remesh(source, destination, target_point_count, anisotropy, false);
        const GEO::Mesh& mesh = destination.get_mesh();
        EXPECT_GT(mesh.vertices.nb(), (target_point_count * 9) / 10);
        EXPECT_LT(mesh.vertices.nb(), (target_point_count * 11) / 10);
        return measure(mesh);
    }
};

} // anonymous namespace

TEST_F(Remesh_test, a_sphere_gets_even_triangles)
{
    Geometry source{"sphere"};
    erhe::geometry::shapes::make_sphere(source.get_mesh(), 1.0f, 48, 24);
    const Remesh_quality quality = remesh(source, 0.0);
    EXPECT_GT(quality.mean_shape,     0.975);
    EXPECT_GT(quality.min_shape,      0.6);
    EXPECT_LT(quality.edge_deviation, 0.085);
    EXPECT_EQ(quality.border_edges,   0);
}

TEST_F(Remesh_test, a_torus_gets_even_triangles)
{
    Geometry source{"torus"};
    erhe::geometry::shapes::make_torus(source.get_mesh(), 1.0f, 0.35f, 48, 24);
    const Remesh_quality quality = remesh(source, 0.0);
    EXPECT_GT(quality.mean_shape,     0.975);
    EXPECT_GT(quality.min_shape,      0.6);
    EXPECT_LT(quality.edge_deviation, 0.085);
    EXPECT_EQ(quality.border_edges,   0);
}

TEST_F(Remesh_test, anisotropic_remesh_of_a_torus_is_closed)
{
    Geometry source{"torus"};
    erhe::geometry::shapes::make_torus(source.get_mesh(), 1.0f, 0.35f, 48, 24);
    const Remesh_quality quality = remesh(source, 0.04);
    EXPECT_EQ(quality.border_edges, 0);
}
