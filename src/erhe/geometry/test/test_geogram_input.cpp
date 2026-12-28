#include "erhe_geometry/geogram_input.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/operation/csg/difference.hpp"
#include "erhe_geometry/operation/csg/intersection.hpp"
#include "erhe_geometry/operation/csg/union.hpp"
#include "erhe_geometry/operation/generate_frame_field_tangents.hpp"
#include "erhe_geometry/operation/make_atlas.hpp"
#include "erhe_geometry/operation/remesh.hpp"
#include "erhe_geometry/operation/repair.hpp"
#include "erhe_geometry/shapes/box.hpp"
#include "erhe_geometry/shapes/convex_hull.hpp"
#include "erhe_geometry/shapes/sphere.hpp"

#include <geogram/mesh/mesh.h>
#include <glm/glm.hpp>

#include <gtest/gtest.h>

#include <functional>
#include <limits>
#include <string>
#include <vector>

// Meshes that Geogram cannot take are refused with a reason before it gets them (doc/erhe/geogram.md "Input check").
namespace {

using erhe::geometry::Geometry;
using erhe::geometry::Geogram_input_error;
using erhe::geometry::operation::Atlas_packer;
using erhe::geometry::operation::Atlas_parameterizer;
using erhe::geometry::operation::Boolean_mode;

constexpr float        c_infinity     = std::numeric_limits<float>::infinity();
constexpr float        c_not_finite[] = {std::numeric_limits<float>::quiet_NaN(), c_infinity, -c_infinity};
constexpr GEO::index_t c_bad_vertex   = 5;

class Guarded_operation
{
public:
    const char*                                     name;
    std::function<void(const Geometry&, Geometry&)> run;
};

void make_box(Geometry& geometry)
{
    erhe::geometry::shapes::make_box(geometry.get_mesh(), GEO::vec3f{1.0f, 1.0f, 1.0f}, GEO::vec3i{1, 1, 1}, 1.0f);
    geometry.process({.flags = Geometry::process_flag_connect | Geometry::process_flag_build_edges});
}

[[nodiscard]] auto get_guarded_operations() -> std::vector<Guarded_operation>
{
    using namespace erhe::geometry::operation;
    using Boolean = void (*)(const Geometry&, const Geometry&, Geometry&, Boolean_mode);
    const auto as_first = [](const Boolean boolean) {
        return [boolean](const Geometry& source, Geometry& destination) {
            Geometry box{"box"};
            make_box(box);
            boolean(source, box, destination, Boolean_mode::fast);
        };
    };
    const auto as_second = [](const Boolean boolean) {
        return [boolean](const Geometry& source, Geometry& destination) {
            Geometry box{"box"};
            make_box(box);
            boolean(box, source, destination, Boolean_mode::fast);
        };
    };
    std::vector<Guarded_operation> operations{
        {"repair",              &repair},
        {"union, first",        as_first (&union_)},
        {"union, second",       as_second(&union_)},
        {"intersection, first", as_first (&intersection)},
        {"difference, second",  as_second(&difference)},
        {"remesh",              [](const Geometry& source, Geometry& destination) { remesh(source, destination, 100, 0.0,  true); }},
        {"anisotropic remesh",  [](const Geometry& source, Geometry& destination) { remesh(source, destination, 100, 0.04, true); }},
        {"decimate",            [](const Geometry& source, Geometry& destination) { decimate(source, destination, 10, true); }},
        {"frame field",         [](const Geometry& source, Geometry& destination) { generate_frame_field_tangents(source, destination); }}
    };
    for (const Atlas_parameterizer parameterizer : {Atlas_parameterizer::projection, Atlas_parameterizer::lscm, Atlas_parameterizer::spectral_lscm, Atlas_parameterizer::abf}) {
        operations.push_back({"atlas", [parameterizer](const Geometry& source, Geometry& destination) {
            make_atlas(source, destination, 0, 45.0, parameterizer, Atlas_packer::xatlas);
        }});
    }
    return operations;
}

// The reason of the refusal; empty: the operation ran.
[[nodiscard]] auto get_refusal(const Guarded_operation& operation, const Geometry& source) -> std::string
{
    Geometry destination{"destination"};
    try {
        operation.run(source, destination);
    } catch (const Geogram_input_error& error) {
        return error.what();
    }
    return {};
}

[[nodiscard]] auto contains(const std::string& text, const char* const part) -> bool
{
    return text.find(part) != std::string::npos;
}

} // anonymous namespace

TEST(Geogram_input, clean_mesh_is_taken)
{
    Geometry source{"source"};
    make_box(source);
    for (const Guarded_operation& operation : get_guarded_operations()) {
        EXPECT_EQ(get_refusal(operation, source), "") << operation.name;
    }
}

TEST(Geogram_input, point_that_is_not_finite_is_refused)
{
    for (const float value : c_not_finite) {
        for (const int axis : {0, 1, 2}) {
            Geometry source{"source"};
            make_box(source);
            source.get_mesh().vertices.single_precision_point_ptr(c_bad_vertex)[axis] = value;
            for (const Guarded_operation& operation : get_guarded_operations()) {
                const std::string refusal = get_refusal(operation, source);
                EXPECT_TRUE(contains(refusal, "not finite (vertex 5)")) << operation.name << ", " << value << ", axis " << axis << ": '" << refusal << "'";
            }
        }
    }
}

TEST(Geogram_input, no_point_is_finite)
{
    for (const float value : c_not_finite) {
        Geometry source{"source"};
        make_box(source);
        for (const GEO::index_t vertex : source.get_mesh().vertices) {
            erhe::geometry::set_pointf(source.get_mesh().vertices, vertex, GEO::vec3f{value, value, value});
        }
        for (const Guarded_operation& operation : get_guarded_operations()) {
            EXPECT_TRUE(contains(get_refusal(operation, source), "not finite (vertex 0)")) << operation.name << ", " << value;
        }
    }
}

TEST(Geogram_input, facet_that_names_no_vertex_is_refused)
{
    for (const GEO::index_t past_the_end : {GEO::index_t{0}, GEO::index_t{1000}}) {
        Geometry source{"source"};
        make_box(source);
        GEO::Mesh&         mesh   = source.get_mesh();
        const GEO::index_t vertex = mesh.vertices.nb() + past_the_end;
        mesh.facet_corners.set_vertex_no_check(mesh.facets.corner(2, 1), vertex);
        for (const Guarded_operation& operation : get_guarded_operations()) {
            const std::string refusal = get_refusal(operation, source);
            EXPECT_TRUE(contains(refusal, "its facet 2 names vertex")) << operation.name << ": '" << refusal << "'";
        }
    }
}

TEST(Geogram_input, boolean_names_the_mesh)
{
    Geometry good{"good"};
    make_box(good);
    Geometry bad{"bad"};
    make_box(bad);
    bad.get_mesh().vertices.single_precision_point_ptr(c_bad_vertex)[0] = c_infinity;
    const auto get_text = [](const Geometry& lhs, const Geometry& rhs) -> std::string {
        Geometry destination{"destination"};
        try {
            erhe::geometry::operation::union_(lhs, rhs, destination, Boolean_mode::fast);
        } catch (const Geogram_input_error& error) {
            return error.what();
        }
        return {};
    };
    EXPECT_TRUE(contains(get_text(bad,  good), "the first mesh"));
    EXPECT_TRUE(contains(get_text(good, bad),  "the second mesh"));
}

TEST(Geogram_input, double_precision_is_read)
{
    Geometry source{"source"};
    make_box(source);
    GEO::Mesh& mesh = source.get_mesh();
    mesh.vertices.set_double_precision();
    EXPECT_EQ(erhe::geometry::find_non_finite_vertex(mesh), GEO::NO_INDEX);
    mesh.vertices.point_ptr(c_bad_vertex)[1] = std::numeric_limits<double>::quiet_NaN();
    EXPECT_EQ(erhe::geometry::find_non_finite_vertex(mesh), c_bad_vertex);
    EXPECT_THROW(erhe::geometry::check_geogram_input(mesh), Geogram_input_error);
}

// A box with one facet more, not processed: build_edges() verifies that no vertex is twice in a row.
void make_box_with_facet(Geometry& geometry, const std::vector<GEO::index_t>& facet_vertices)
{
    GEO::Mesh& mesh = geometry.get_mesh();
    erhe::geometry::shapes::make_box(mesh, GEO::vec3f{1.0f, 1.0f, 1.0f}, GEO::vec3i{1, 1, 1}, 1.0f);
    const GEO::index_t facet = mesh.facets.create_polygon(static_cast<GEO::index_t>(facet_vertices.size()));
    for (std::size_t i = 0; i < facet_vertices.size(); ++i) {
        mesh.facets.set_vertex(facet, static_cast<GEO::index_t>(i), facet_vertices[i]);
    }
}

// Geogram drops these facets: a check that refused them would take repair() its work.
TEST(Geogram_input, facet_with_a_vertex_twice_in_a_row)
{
    const std::vector<std::vector<GEO::index_t>> facets{{0, 0, 1}, {2, 2, 2}, {0, 0, 1, 1}, {0, 1, 2, 2}, {0, 0, 1, 2, 3}};
    for (const std::vector<GEO::index_t>& facet_vertices : facets) {
        Geometry source{"source"};
        make_box_with_facet(source, facet_vertices);
        EXPECT_NO_THROW(erhe::geometry::check_geogram_input(source.get_mesh()));
        for (const Guarded_operation& operation : get_guarded_operations()) {
            const std::string name       = operation.name;
            const bool        is_boolean = contains(name, "first") || contains(name, "second");
            const bool        is_refused = (name == "frame field") || (is_boolean && (facet_vertices.size() > 3));
            if (is_refused) {
                EXPECT_TRUE(contains(get_refusal(operation, source), "at two corners in a row")) << name;
                continue;
            }
#if !defined(NDEBUG)
            if ((name != "repair") && (name != "decimate")) {
                continue; // a debug build of Geogram asserts, a release build drops the facet
            }
#endif
            EXPECT_EQ(get_refusal(operation, source), "") << name;
        }
    }
}

TEST(Geogram_input, atlas_leaves_the_attributes_bound)
{
    Geometry geometry{"geometry"};
    make_box(geometry);
    geometry.get_mesh().vertices.single_precision_point_ptr(c_bad_vertex)[0] = c_infinity;
    EXPECT_THROW(geometry.process({.flags = Geometry::process_flag_generate_atlas_texture_coordinates}), Geogram_input_error);
    geometry.get_attributes().corner_texcoord_0.set(0, GEO::vec2f{0.5f, 0.25f});
    EXPECT_TRUE(geometry.get_attributes().corner_texcoord_0.has(0));
}

TEST(Geogram_input, convex_hull_of_points_that_are_not_finite_is_none)
{
    for (const float value : c_not_finite) {
        for (const std::size_t bad_point : {std::size_t{0}, std::size_t{4}}) {
            std::vector<glm::vec3> points{{0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 1.0f, 1.0f}};
            points[bad_point].y = value;
            GEO::Mesh hull{};
            EXPECT_FALSE(erhe::geometry::shapes::make_convex_hull(hull, points)) << value << ", point " << bad_point;
            EXPECT_EQ(hull.facets.nb(), 0u);
        }
    }
}

// The octree of weld() divides a box of infinite size without end when more than 32 points are in it.
TEST(Geogram_input, weld_refuses_points_that_are_not_finite)
{
    for (const float value : c_not_finite) {
        Geometry source{"source"};
        erhe::geometry::shapes::make_sphere(source.get_mesh(), 1.0f, 48, 24);
        source.process({.flags = Geometry::process_flag_connect | Geometry::process_flag_build_edges});
        source.get_mesh().vertices.single_precision_point_ptr(c_bad_vertex)[0] = value;
        Geometry destination{"destination"};
        EXPECT_THROW(erhe::geometry::operation::weld(source, destination), Geogram_input_error) << value;
    }
}
