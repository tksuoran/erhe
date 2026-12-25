#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/shapes/cone.hpp"
#include "erhe_geometry/shapes/sphere.hpp"
#include "erhe_geometry/shapes/torus.hpp"

#include <geogram/mesh/mesh.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace {

constexpr float pi = 3.14159265358979f;

// Distance between two u values on the circle u ~ u + 1.
auto wrapped_distance(const float a, const float b) -> float
{
    const float d = std::abs(a - b);
    return std::min(d, 1.0f - d);
}

} // anonymous namespace

// u grows eastward and v = 0 is the north pole, as on Godot's SphereMesh
// (`doc/erhe/geometry.md` "Shape texture coordinates").
TEST(Sphere, texcoords_upright_and_eastward)
{
    GEO::Mesh mesh{3, true};
    const float radius = 2.0f;
    erhe::geometry::shapes::make_sphere(mesh, radius, 16, 8);
    erhe::geometry::Mesh_attributes attributes{mesh};

    int checked = 0;
    for (GEO::index_t vertex : mesh.vertices) {
        if (!attributes.vertex_texcoord_0.has(vertex)) {
            continue; // the poles carry per-corner texcoords
        }
        const GEO::vec3f p  = erhe::geometry::get_pointf(mesh.vertices, vertex);
        const GEO::vec2f uv = attributes.vertex_texcoord_0.get(vertex);

        const float expected_v = 0.5f - (std::asin(p.y / radius) / pi);
        EXPECT_NEAR(uv.y, expected_v, 1.0e-5f) << "vertex " << vertex;

        const float phi        = std::atan2(p.z, p.x);
        const float expected_u = 1.0f - (phi / (2.0f * pi));
        EXPECT_NEAR(wrapped_distance(uv.x - std::floor(uv.x), expected_u - std::floor(expected_u)), 0.0f, 1.0e-5f) << "vertex " << vertex;

        // The tangent frame follows the texcoords: T along +u (east), B along -v (north, the image's top).
        const GEO::vec3f N    = attributes.vertex_normal.get(vertex);
        const GEO::vec4f T4   = attributes.vertex_tangent.get(vertex);
        const GEO::vec3f T    {T4.x, T4.y, T4.z};
        const GEO::vec3f B    = attributes.vertex_bitangent.get(vertex);
        const GEO::vec3f east = GEO::normalize(GEO::cross(GEO::vec3f{0.0f, 1.0f, 0.0f}, N));
        EXPECT_GT(GEO::dot(T, east), 0.999f) << "vertex " << vertex;
        const GEO::vec3f north = GEO::cross(N, east);
        EXPECT_GT(GEO::dot(B, north), 0.999f) << "vertex " << vertex;
        const float handedness = (GEO::dot(GEO::cross(N, T), B) < 0.0f) ? -1.0f : 1.0f;
        EXPECT_EQ(T4.w, handedness) << "vertex " << vertex;
        ++checked;
    }
    EXPECT_EQ(checked, 16 * 7);
}

TEST(Sphere, scale_mesh_texture_coordinates)
{
    GEO::Mesh reference{3, true};
    GEO::Mesh scaled   {3, true};
    erhe::geometry::shapes::make_sphere(reference, 1.0f, 8, 4);
    erhe::geometry::shapes::make_sphere(scaled,    1.0f, 8, 4);
    erhe::geometry::Mesh_attributes reference_attributes{reference};
    erhe::geometry::Mesh_attributes scaled_attributes   {scaled};
    erhe::geometry::scale_mesh_texture_coordinates(scaled, scaled_attributes, 0, glm::vec2{4.0f, 2.0f});

    for (GEO::index_t vertex : reference.vertices) {
        ASSERT_EQ(reference_attributes.vertex_texcoord_0.has(vertex), scaled_attributes.vertex_texcoord_0.has(vertex));
        if (reference_attributes.vertex_texcoord_0.has(vertex)) {
            const GEO::vec2f a = reference_attributes.vertex_texcoord_0.get(vertex);
            const GEO::vec2f b = scaled_attributes.vertex_texcoord_0.get(vertex);
            EXPECT_FLOAT_EQ(b.x, 4.0f * a.x);
            EXPECT_FLOAT_EQ(b.y, 2.0f * a.y);
        }
    }
    int corner_count = 0;
    for (GEO::index_t corner = 0; corner < reference.facet_corners.nb(); ++corner) {
        ASSERT_EQ(reference_attributes.corner_texcoord_0.has(corner), scaled_attributes.corner_texcoord_0.has(corner));
        if (reference_attributes.corner_texcoord_0.has(corner)) {
            const GEO::vec2f a = reference_attributes.corner_texcoord_0.get(corner);
            const GEO::vec2f b = scaled_attributes.corner_texcoord_0.get(corner);
            EXPECT_FLOAT_EQ(b.x, 4.0f * a.x);
            EXPECT_FLOAT_EQ(b.y, 2.0f * a.y);
            ++corner_count;
        }
    }
    EXPECT_GT(corner_count, 0); // the seam and pole corners
}

// The number of parts is a product of two counts: one that no mesh can have is reported, not made.
TEST(Shape_counts, more_parts_than_a_mesh_can_have_throw)
{
    GEO::Mesh mesh{3, true};
    EXPECT_THROW(erhe::geometry::shapes::make_torus(mesh, 1.0f, 0.25f, 65536, 65536), std::length_error);
    EXPECT_THROW(erhe::geometry::shapes::make_sphere(mesh, 1.0f, 65536, 65537), std::length_error);
    EXPECT_THROW(erhe::geometry::shapes::make_cylinder(mesh, 0.0f, 1.0f, 1.0f, true, true, 65536, 65535), std::length_error);
    EXPECT_EQ(mesh.vertices.nb(), 0u);
}
