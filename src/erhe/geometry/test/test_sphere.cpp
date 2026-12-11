#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/shapes/sphere.hpp"

#include <geogram/mesh/mesh.h>

#include <gtest/gtest.h>

#include <cmath>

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

        // The tangent frame follows the texcoords: T = dP/du (east), B = dP/dv (south).
        const GEO::vec3f N    = attributes.vertex_normal.get(vertex);
        const GEO::vec4f T4   = attributes.vertex_tangent.get(vertex);
        const GEO::vec3f T    {T4.x, T4.y, T4.z};
        const GEO::vec3f B    = attributes.vertex_bitangent.get(vertex);
        const GEO::vec3f east = GEO::normalize(GEO::cross(GEO::vec3f{0.0f, 1.0f, 0.0f}, N));
        EXPECT_GT(GEO::dot(T, east), 0.999f) << "vertex " << vertex;
        const GEO::vec3f north = GEO::cross(N, east);
        EXPECT_LT(GEO::dot(B, north), -0.999f) << "vertex " << vertex;
        const float handedness = (GEO::dot(GEO::cross(N, T), B) < 0.0f) ? -1.0f : 1.0f;
        EXPECT_EQ(T4.w, handedness) << "vertex " << vertex;
        ++checked;
    }
    EXPECT_EQ(checked, 16 * 7);
}
