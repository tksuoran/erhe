#include "level/kit_mesh_builder.hpp"
#include "level/kit_shape_checks.hpp"

#include "erhe_geometry/geometry.hpp"

#include <geogram/mesh/mesh.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <numeric>
#include <random>
#include <memory>
#include <vector>

namespace {

using editor::Kit_mesh_builder;
using editor::Kit_texture_frame;
using editor::Kit_texture_kind;
using editor::Kit_texture_scope;
using editor::c_kit_metres_per_tile;

// At one metre per tile metres and tiles are equal, so no expectation here can see a missing conversion: another tile
// needs a test that tells them apart.
static_assert(c_kit_metres_per_tile == 1.0f);

auto has_texcoord(const GEO::Mesh& mesh, const GEO::index_t facet, const GEO::index_t local_corner) -> bool
{
    GEO::AttributesManager& attributes = const_cast<GEO::Mesh&>(mesh).facet_corners.attributes();
    if (!attributes.is_defined(erhe::geometry::Attribute_descriptors::s_texcoord_0.present_name)) {
        return false;
    }
    const erhe::geometry::Attribute_present<GEO::vec2f> texcoord{attributes, erhe::geometry::Attribute_descriptors::s_texcoord_0};
    return texcoord.has(mesh.facets.corner(facet, local_corner));
}

auto texcoord_at(const GEO::Mesh& mesh, const GEO::index_t facet, const GEO::index_t local_corner) -> glm::vec2
{
    GEO::AttributesManager& attributes = const_cast<GEO::Mesh&>(mesh).facet_corners.attributes();
    const erhe::geometry::Attribute_present<GEO::vec2f> texcoord{attributes, erhe::geometry::Attribute_descriptors::s_texcoord_0};
    const GEO::index_t corner = mesh.facets.corner(facet, local_corner);
    EXPECT_TRUE(texcoord.has(corner)) << "facet " << facet << " corner " << local_corner;
    if (!texcoord.has(corner)) {
        return glm::vec2{0.0f};
    }
    const GEO::vec2f t = texcoord.get(corner);
    return glm::vec2{t.x, t.y};
}

void expect_near(const glm::vec2& actual, const glm::vec2& expected)
{
    EXPECT_LT(glm::length(actual - expected), 1.0e-5f) << actual.x << " " << actual.y << " expected " << expected.x << " " << expected.y;
}

// The vertices and quads of Kit_mesh_builder::add_box(), built by hand so the test does not depend on the helper's mapping.
auto add_plain_box(Kit_mesh_builder& builder, const glm::vec3& lo, const glm::vec3& hi) -> uint32_t
{
    const uint32_t first_facet = builder.get_facet_count();
    const uint32_t v0 = builder.add_vertex({lo.x, lo.y, lo.z});
    const uint32_t v1 = builder.add_vertex({hi.x, lo.y, lo.z});
    const uint32_t v2 = builder.add_vertex({lo.x, hi.y, lo.z});
    const uint32_t v3 = builder.add_vertex({lo.x, lo.y, hi.z});
    const uint32_t v4 = builder.add_vertex({hi.x, hi.y, lo.z});
    const uint32_t v5 = builder.add_vertex({hi.x, lo.y, hi.z});
    const uint32_t v6 = builder.add_vertex({lo.x, hi.y, hi.z});
    const uint32_t v7 = builder.add_vertex({hi.x, hi.y, hi.z});
    builder.add_quad(v1, v4, v7, v5); // +x
    builder.add_quad(v2, v6, v7, v4); // +y
    builder.add_quad(v3, v5, v7, v6); // +z
    builder.add_quad(v0, v3, v6, v2); // -x
    builder.add_quad(v0, v1, v5, v3); // -y
    builder.add_quad(v0, v2, v4, v1); // -z
    return first_facet;
}

TEST(Kit_mesh_builder_texcoords, facet_without_params_has_no_texcoord)
{
    Kit_mesh_builder builder;
    const uint32_t a = builder.add_vertex(glm::vec3{0.0f, 0.0f, 0.0f});
    const uint32_t b = builder.add_vertex(glm::vec3{1.0f, 0.0f, 0.0f});
    const uint32_t c = builder.add_vertex(glm::vec3{0.0f, 1.0f, 0.0f});
    builder.add_triangle(a, b, c);
    {
        GEO::Mesh mesh{3, true};
        builder.write(mesh);
        EXPECT_FALSE(mesh.facet_corners.attributes().is_defined(erhe::geometry::Attribute_descriptors::s_texcoord_0.present_name));
    }

    // A facet with one vertex lacking coordinates gets none beside a facet that has them.
    const uint32_t d = builder.add_vertex(glm::vec3{2.0f, 0.0f, 0.0f}, glm::vec2{2.0f, 0.0f});
    const uint32_t e = builder.add_vertex(glm::vec3{3.0f, 0.0f, 0.0f}, glm::vec2{3.0f, 0.0f});
    const uint32_t f = builder.add_vertex(glm::vec3{2.0f, 1.0f, 0.0f}, glm::vec2{2.0f, 1.0f});
    builder.add_triangle(d, e, f);
    builder.add_triangle(d, e, c);
    GEO::Mesh mesh{3, true};
    builder.write(mesh);
    for (GEO::index_t k = 0; k < 3; ++k) {
        EXPECT_FALSE(has_texcoord(mesh, 0, k)) << k;
        EXPECT_TRUE (has_texcoord(mesh, 1, k)) << k;
        EXPECT_FALSE(has_texcoord(mesh, 2, k)) << k;
    }
}

TEST(Kit_mesh_builder_texcoords, vertex_params_become_tiles_and_kinds_are_written)
{
    Kit_mesh_builder builder;
    const uint32_t a = builder.add_vertex(glm::vec3{0.0f, 0.0f, 0.0f});
    const uint32_t b = builder.add_vertex(glm::vec3{2.0f, 0.0f, 0.0f}, glm::vec2{2.0f, 0.0f});
    const uint32_t c = builder.add_vertex(glm::vec3{0.0f, 3.0f, 0.0f}, glm::vec2{0.0f, -3.0f});
    builder.set_vertex_param(a, glm::vec2{0.0f, 0.0f});
    builder.add_triangle(a, b, c);
    builder.set_texture_kind(Kit_texture_kind::fitted);
    builder.add_triangle(a, b, c);
    GEO::Mesh mesh{3, true};
    builder.write(mesh);
    expect_near(texcoord_at(mesh, 0, 0), glm::vec2{0.0f, 0.0f});
    expect_near(texcoord_at(mesh, 0, 1), glm::vec2{2.0f, 0.0f} / c_kit_metres_per_tile);
    expect_near(texcoord_at(mesh, 0, 2), glm::vec2{0.0f, -3.0f} / c_kit_metres_per_tile);
    expect_near(texcoord_at(mesh, 1, 1), glm::vec2{2.0f, 0.0f}); // fitted: as given

    std::vector<Kit_texture_kind> kinds;
    editor::read_kit_facet_texture_kinds(mesh, kinds);
    ASSERT_EQ(kinds.size(), 2u);
    EXPECT_EQ(kinds[0], Kit_texture_kind::metric);
    EXPECT_EQ(kinds[1], Kit_texture_kind::fitted);
}

// A ring of four closing with (i + 1) % n: the closing quad's s unwraps against its first corner, no seam vertex.
TEST(Kit_mesh_builder_texcoords, ring_unwraps_by_the_period)
{
    const float    period = 4.0f;
    const uint32_t n      = 4;
    Kit_mesh_builder builder;
    std::array<uint32_t, 8> v{};
    for (uint32_t i = 0; i < n; ++i) {
        const float angle = 6.2831853f * static_cast<float>(i) / static_cast<float>(n);
        const float s     = period * static_cast<float>(i) / static_cast<float>(n);
        v[i]     = builder.add_vertex(glm::vec3{std::cos(angle), 0.0f, -std::sin(angle)}, glm::vec2{s, 1.0f});
        v[n + i] = builder.add_vertex(glm::vec3{std::cos(angle), 1.0f, -std::sin(angle)}, glm::vec2{s, 0.0f});
    }
    {
        const Kit_texture_scope ring_scope{builder, period, Kit_texture_kind::metric};
        for (uint32_t i = 0; i < n; ++i) {
            const uint32_t j = (i + 1) % n;
            builder.add_quad(v[i], v[j], v[n + j], v[n + i]);
        }
    }
    GEO::Mesh mesh{3, true};
    builder.write(mesh);
    expect_near(texcoord_at(mesh, 0, 0), glm::vec2{0.0f, 1.0f});
    expect_near(texcoord_at(mesh, 0, 1), glm::vec2{1.0f, 1.0f});
    expect_near(texcoord_at(mesh, 3, 0), glm::vec2{3.0f, 1.0f});
    expect_near(texcoord_at(mesh, 3, 1), glm::vec2{4.0f, 1.0f}); // vertex 0 at s = period
    expect_near(texcoord_at(mesh, 3, 2), glm::vec2{4.0f, 0.0f});
    expect_near(texcoord_at(mesh, 3, 3), glm::vec2{3.0f, 0.0f});
    EXPECT_EQ(mesh.vertices.nb(), 8u);

    // Without a period (after the scope) the closing quad runs back across the ring.
    builder.add_quad(v[3], v[0], v[n], v[n + 3]);
    GEO::Mesh unwrapped{3, true};
    builder.write(unwrapped);
    expect_near(texcoord_at(unwrapped, 4, 1), glm::vec2{0.0f, 1.0f});
}

TEST(Kit_mesh_builder_texcoords, texture_scope_restores_the_state)
{
    Kit_mesh_builder builder;
    const uint32_t a = builder.add_vertex(glm::vec3{0.0f, 0.0f, 0.0f}, glm::vec2{0.0f, 0.0f});
    const uint32_t b = builder.add_vertex(glm::vec3{1.0f, 0.0f, 0.0f}, glm::vec2{3.0f, 0.0f});
    const uint32_t c = builder.add_vertex(glm::vec3{0.0f, 1.0f, 0.0f}, glm::vec2{0.0f, 1.0f});
    {
        const Kit_texture_scope outer{builder, 4.0f, Kit_texture_kind::fitted};
        {
            const Kit_texture_scope inner{builder, 0.0f, Kit_texture_kind::metric};
            builder.add_triangle(a, b, c); // 0: metric, no unwrap
        }
        builder.add_triangle(a, b, c);     // 1: fitted, unwrapped by 4
    }
    builder.add_triangle(a, b, c);         // 2: the defaults again
    GEO::Mesh mesh{3, true};
    builder.write(mesh);
    std::vector<Kit_texture_kind> kinds;
    editor::read_kit_facet_texture_kinds(mesh, kinds);
    ASSERT_EQ(kinds.size(), 3u);
    EXPECT_EQ(kinds[0], Kit_texture_kind::metric);
    EXPECT_EQ(kinds[1], Kit_texture_kind::fitted);
    EXPECT_EQ(kinds[2], Kit_texture_kind::metric);
    expect_near(texcoord_at(mesh, 0, 1), glm::vec2{3.0f, 0.0f} / c_kit_metres_per_tile);
    expect_near(texcoord_at(mesh, 1, 1), glm::vec2{-1.0f, 0.0f});
    expect_near(texcoord_at(mesh, 2, 1), glm::vec2{3.0f, 0.0f} / c_kit_metres_per_tile);
}

// Explicit corners: a vertex with two values, as at a box's hard edge.
TEST(Kit_mesh_builder_texcoords, explicit_corners_replace_the_last_facet)
{
    Kit_mesh_builder builder;
    const uint32_t a = builder.add_vertex(glm::vec3{0.0f, 0.0f, 0.0f}, glm::vec2{0.0f, 0.0f});
    const uint32_t b = builder.add_vertex(glm::vec3{1.0f, 0.0f, 0.0f}, glm::vec2{1.0f, 0.0f});
    const uint32_t c = builder.add_vertex(glm::vec3{0.0f, 1.0f, 0.0f});
    builder.add_triangle(a, b, c);
    builder.add_triangle(a, b, c);
    const std::array<glm::vec2, 3> params{glm::vec2{5.0f, 6.0f}, glm::vec2{7.0f, 6.0f}, glm::vec2{5.0f, 8.0f}};
    builder.set_facet_params(params);
    GEO::Mesh mesh{3, true};
    builder.write(mesh);
    EXPECT_FALSE(has_texcoord(mesh, 0, 0)); // c has none, so the first facet keeps none
    for (GEO::index_t k = 0; k < 3; ++k) {
        expect_near(texcoord_at(mesh, 1, k), params[k] / c_kit_metres_per_tile);
    }
}

// map_planar() with the piece's frame gives the face table of the subdivided shapes::make_box() (doc/erhe/geometry.md).
TEST(Kit_mesh_builder_texcoords, planar_map_follows_the_box_table)
{
    Kit_mesh_builder builder;
    const glm::vec3  lo{-1.0f, 0.0f, -2.0f};
    const glm::vec3  hi{ 3.0f, 2.0f,  1.0f};
    add_plain_box(builder, glm::vec3{10.0f}, glm::vec3{11.0f}); // before first_facet: stays without coordinates
    const uint32_t first_facet = add_plain_box(builder, lo, hi);
    builder.map_planar(first_facet, Kit_texture_frame{});
    GEO::Mesh mesh{3, true};
    builder.write(mesh);
    EXPECT_FALSE(has_texcoord(mesh, 0, 0));
    const std::array<glm::vec2(*)(const glm::vec3&), 6> table{
        [](const glm::vec3& p) { return glm::vec2{-p.z, -p.y}; }, // +x
        [](const glm::vec3& p) { return glm::vec2{ p.x,  p.z}; }, // +y
        [](const glm::vec3& p) { return glm::vec2{ p.x, -p.y}; }, // +z
        [](const glm::vec3& p) { return glm::vec2{ p.z, -p.y}; }, // -x
        [](const glm::vec3& p) { return glm::vec2{ p.x, -p.z}; }, // -y
        [](const glm::vec3& p) { return glm::vec2{-p.x, -p.y}; }  // -z
    };
    for (GEO::index_t face = 0; face < 6; ++face) {
        const GEO::index_t f = first_facet + face;
        for (GEO::index_t k = 0; k < 4; ++k) {
            const GEO::vec3f p = erhe::geometry::get_pointf(mesh.vertices, mesh.facets.vertex(f, k));
            expect_near(texcoord_at(mesh, f, k), table[face](glm::vec3{p.x, p.y, p.z}) / c_kit_metres_per_tile);
        }
    }

    // A slope rising toward -z: v runs down the slope, u along x; a moved origin moves the coordinates.
    Kit_mesh_builder slope;
    const uint32_t s0 = slope.add_vertex(glm::vec3{0.0f, 0.0f,  0.0f});
    const uint32_t s1 = slope.add_vertex(glm::vec3{1.0f, 0.0f,  0.0f});
    const uint32_t s2 = slope.add_vertex(glm::vec3{1.0f, 1.0f, -1.0f});
    const uint32_t s3 = slope.add_vertex(glm::vec3{0.0f, 1.0f, -1.0f});
    slope.add_quad(s0, s1, s2, s3);
    slope.map_planar(0, Kit_texture_frame{.origin = glm::vec3{0.0f, 1.0f, -1.0f}});
    GEO::Mesh slope_mesh{3, true};
    slope.write(slope_mesh);
    const float diagonal = std::sqrt(2.0f);
    expect_near(texcoord_at(slope_mesh, 0, 3), glm::vec2{0.0f, 0.0f});
    expect_near(texcoord_at(slope_mesh, 0, 2), glm::vec2{1.0f, 0.0f} / c_kit_metres_per_tile);
    expect_near(texcoord_at(slope_mesh, 0, 0), glm::vec2{0.0f, diagonal} / c_kit_metres_per_tile);
}

// The corners of a thin side, rounded far from the origin, do not turn the texture.
TEST(Kit_mesh_builder_texcoords, a_thin_box_maps_alike_wherever_it_stands)
{
    using editor::Kit_box_map_mode;
    const glm::vec3 lo{-0.5f, 0.0f, -0.3f};
    const glm::vec3 hi{ 0.5f, 0.004f, 0.3f};
    for (const Kit_box_map_mode mode : {Kit_box_map_mode::upright, Kit_box_map_mode::along}) {
        for (const float degrees : {17.0f, 33.0f, 71.0f, 140.0f}) {
            const glm::mat3 turn{glm::rotate(glm::mat4{1.0f}, glm::radians(degrees), glm::normalize(glm::vec3{0.3f, 1.0f, 0.2f}))};
            std::array<GEO::Mesh, 2> meshes{GEO::Mesh{3, true}, GEO::Mesh{3, true}};
            for (std::size_t k = 0; k < 2; ++k) {
                const glm::vec3 origin = (k == 0) ? glm::vec3{0.0f} : glm::vec3{23.0f, 9.0f, -19.0f};
                Kit_mesh_builder builder;
                builder.add_box(editor::Kit_frame{.origin = origin, .x = turn[0], .y = turn[1], .z = turn[2]}, lo, hi, {.mode = mode});
                builder.write(meshes[k]);
            }
            for (GEO::index_t facet = 0; facet < 6; ++facet) {
                for (GEO::index_t corner = 0; corner < 4; ++corner) {
                    SCOPED_TRACE(degrees);
                    expect_near(texcoord_at(meshes[1], facet, corner), texcoord_at(meshes[0], facet, corner));
                }
            }
        }
    }
}

// add_mesh() takes a source's corner texture coordinate 0, splitting quads; extract_kit_slot_mesh() copies it.
TEST(Kit_mesh_builder_texcoords, add_mesh_and_extract_keep_texcoords)
{
    GEO::Mesh source{3, true};
    source.vertices.create_vertices(5);
    const std::array<glm::vec3, 5> points{
        glm::vec3{0.0f, 0.0f, 0.0f}, glm::vec3{1.0f, 0.0f, 0.0f}, glm::vec3{1.0f, 1.0f, 0.0f}, glm::vec3{0.0f, 1.0f, 0.0f},
        glm::vec3{0.5f, 2.0f, 0.0f}
    };
    for (GEO::index_t v = 0; v < 5; ++v) {
        erhe::geometry::set_pointf(source.vertices, v, GEO::vec3f{points[v].x, points[v].y, points[v].z});
    }
    const GEO::index_t quad     = source.facets.create_quad(0, 1, 2, 3);
    const GEO::index_t triangle = source.facets.create_triangle(3, 2, 4);
    {
        erhe::geometry::Attribute_present<GEO::vec2f> texcoord{source.facet_corners.attributes(), erhe::geometry::Attribute_descriptors::s_texcoord_0};
        const std::array<GEO::vec2f, 4> quad_uv{GEO::vec2f{0.0f, 1.0f}, GEO::vec2f{1.0f, 1.0f}, GEO::vec2f{1.0f, 0.5f}, GEO::vec2f{0.0f, 0.5f}};
        for (GEO::index_t k = 0; k < 4; ++k) {
            texcoord.set(source.facets.corner(quad, k), quad_uv[k]);
        }
        const std::array<GEO::vec2f, 3> triangle_uv{GEO::vec2f{0.0f, 0.5f}, GEO::vec2f{1.0f, 0.5f}, GEO::vec2f{0.5f, 0.0f}};
        for (GEO::index_t k = 0; k < 3; ++k) {
            texcoord.set(source.facets.corner(triangle, k), triangle_uv[k]);
        }
    }

    Kit_mesh_builder builder;
    builder.set_slot(1);
    builder.add_mesh(source);
    builder.set_slot(0);
    const uint32_t a = builder.add_vertex(glm::vec3{5.0f, 0.0f, 0.0f}, glm::vec2{0.0f, 0.0f});
    const uint32_t b = builder.add_vertex(glm::vec3{6.0f, 0.0f, 0.0f}, glm::vec2{1.0f, 0.0f});
    const uint32_t c = builder.add_vertex(glm::vec3{5.0f, 1.0f, 0.0f}, glm::vec2{0.0f, -1.0f});
    builder.add_triangle(a, b, c);
    GEO::Mesh mesh{3, true};
    builder.write(mesh);
    ASSERT_EQ(mesh.facets.nb(), 4u);
    // The quad (0, 1, 2, 3) became (0, 1, 2) and (0, 2, 3).
    const float tile = c_kit_metres_per_tile;
    expect_near(texcoord_at(mesh, 0, 0), glm::vec2{0.0f, 1.0f}  / tile);
    expect_near(texcoord_at(mesh, 0, 2), glm::vec2{1.0f, 0.5f}  / tile);
    expect_near(texcoord_at(mesh, 1, 1), glm::vec2{1.0f, 0.5f}  / tile);
    expect_near(texcoord_at(mesh, 1, 2), glm::vec2{0.0f, 0.5f}  / tile);
    expect_near(texcoord_at(mesh, 2, 2), glm::vec2{0.5f, 0.0f}  / tile);
    expect_near(texcoord_at(mesh, 3, 2), glm::vec2{0.0f, -1.0f} / tile);

    std::vector<uint32_t> facet_slots;
    editor::read_kit_facet_slots(mesh, facet_slots);
    GEO::Mesh part{3, true};
    editor::extract_kit_slot_mesh(mesh, facet_slots, 1, part);
    ASSERT_EQ(part.facets.nb(), 3u);
    for (GEO::index_t f = 0; f < 3; ++f) {
        for (GEO::index_t k = 0; k < 3; ++k) {
            expect_near(texcoord_at(part, f, k), texcoord_at(mesh, f, k));
        }
    }
    GEO::Mesh other{3, true};
    editor::extract_kit_slot_mesh(mesh, facet_slots, 0, other);
    ASSERT_EQ(other.facets.nb(), 1u);
    expect_near(texcoord_at(other, 0, 1), glm::vec2{1.0f, 0.0f} / tile);

    // A source without texture coordinate 0 adds facets without them.
    GEO::Mesh bare{3, true};
    bare.vertices.create_vertices(3);
    for (GEO::index_t v = 0; v < 3; ++v) {
        erhe::geometry::set_pointf(bare.vertices, v, GEO::vec3f{points[v].x, points[v].y, points[v].z});
    }
    bare.facets.create_triangle(0, 1, 2);
    Kit_mesh_builder bare_builder;
    bare_builder.add_mesh(bare);
    GEO::Mesh bare_mesh{3, true};
    bare_builder.write(bare_mesh);
    EXPECT_FALSE(has_texcoord(bare_mesh, 0, 0));
}

} // anonymous namespace

// Every pair of points within the distance is joined, whatever the points have in common: by the search of all pairs.
TEST(Kit_mesh_builder_texcoords, a_weld_finds_every_pair)
{
    for (const unsigned int seed : {1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u}) {
        std::mt19937     random{seed};
        const auto       draw   = [&random](const float low, const float high) { return low + ((high - low) * (static_cast<float>(random()) / 4294967296.0f)); };
        const float      extent = (seed % 2 == 0) ? 1.0f : 40.0f;
        const float      least  = editor::c_kit_near_miss_distance * extent;
        const glm::vec3  middle = (seed > 4) ? glm::vec3{100.0f, -3.0f, 7.0f} : glm::vec3{0.0f};
        const glm::vec3  flat   = glm::vec3{(seed % 4) != 1, (seed % 4) != 2, (seed % 4) != 3};
        std::vector<glm::vec3> points{middle, middle + glm::vec3{extent}};
        for (int i = 0; i < 100; ++i) {
            points.push_back(middle + (flat * glm::vec3{draw(0.0f, extent), draw(0.0f, extent), draw(0.0f, extent)}));
            for (unsigned int k = random() % 4; k > 0; --k) { // chains among them
                points.push_back(points.back() + (0.7f * least * glm::vec3{draw(-1.0f, 1.0f), draw(-1.0f, 1.0f), draw(-1.0f, 1.0f)}));
            }
        }
        std::shuffle(points.begin(), points.end(), random);
        std::vector<std::size_t> first(points.size());
        std::iota(first.begin(), first.end(), std::size_t{0});
        for (std::size_t a = 0; a < points.size(); ++a) {
            for (std::size_t b = 0; b < a; ++b) {
                if ((first[a] != first[b]) && (glm::distance(points[a], points[b]) <= least)) {
                    const std::size_t from = std::max(first[a], first[b]);
                    std::ranges::replace(first, from, std::min(first[a], first[b]));
                }
            }
        }
        std::vector<glm::vec3> expected;
        Kit_mesh_builder       builder;
        for (std::size_t i = 0; i < points.size(); ++i) {
            static_cast<void>(builder.add_vertex(points[i]));
            if (first[i] == i) {
                expected.push_back(points[i]);
            }
        }
        builder.weld_from(0, 0);
        EXPECT_LT(expected.size(), points.size());
        EXPECT_EQ(builder.get_positions(), expected) << seed;
    }
}

// Opposite corners that are one: of a quad nothing is left, and of a bow of six corners its two triangles.
TEST(Kit_mesh_builder_texcoords, a_weld_splits_a_facet_at_a_corner_it_has_twice)
{
    const auto weld = [](const std::vector<glm::vec3>& points) {
        Kit_mesh_builder      builder;
        std::vector<uint32_t> corners;
        for (const glm::vec3& point : points) {
            corners.push_back(builder.add_vertex(point, glm::vec2{point}));
        }
        builder.add_polygon(corners);
        builder.weld_from(0, 0);
        std::unique_ptr<GEO::Mesh> mesh = std::make_unique<GEO::Mesh>(3, true);
        builder.write(*mesh);
        return mesh;
    };
    EXPECT_EQ(weld({{0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 1.0e-6f, 0.0f}, {-1.0f, 0.0f, 0.0f}})->facets.nb(), 0u);
    const std::unique_ptr<GEO::Mesh> bow = weld({{0.0f, 0.0f, 0.0f}, {1.0f, -1.0f, 0.0f}, {1.0f, 1.0f, 0.0f}, {0.0f, 1.0e-6f, 0.0f}, {-1.0f, 1.0f, 0.0f}, {-1.0f, -1.0f, 0.0f}});
    ASSERT_EQ(bow->facets.nb(), 2u);
    for (const GEO::index_t facet : bow->facets) {
        ASSERT_EQ(bow->facets.nb_vertices(facet), 3u);
        for (GEO::index_t c = 0; c < 3; ++c) {
            const GEO::vec3f p = erhe::geometry::get_pointf(bow->vertices, bow->facets.vertex(facet, c));
            expect_near(texcoord_at(*bow, facet, c), glm::vec2{p.x, p.y});
        }
    }
}

TEST(Kit_mesh_builder_texcoords, a_facet_split_by_a_weld_keeps_its_given_normals)
{
    Kit_mesh_builder bow;
    std::vector<uint32_t> corners;
    for (const glm::vec3& point : {glm::vec3{0.0f}, glm::vec3{1.0f, -1.0f, 0.0f}, glm::vec3{1.0f, 1.0f, 0.0f}, glm::vec3{0.0f, 1.0e-6f, 0.0f}, glm::vec3{-1.0f, 1.0f, 0.0f}, glm::vec3{-1.0f, -1.0f, 0.0f}}) {
        corners.push_back(bow.add_vertex(point));
    }
    bow.add_polygon(corners);
    GEO::Mesh source{3, true};
    bow.write(source);
    editor::Kit_mesh_copy copy{source, editor::Kit_mesh_slots::of_part, editor::Kit_mesh_edges::as_given};
    const auto get_normal = [](const float x, const float y) { return glm::normalize(glm::vec3{0.25f * x, 0.125f * y, 1.0f}); };
    copy.corner_normals.clear();
    for (const uint32_t vertex : copy.corner_vertices) {
        copy.corner_normals.push_back(get_normal(copy.positions[vertex].x, copy.positions[vertex].y));
    }
    Kit_mesh_builder builder;
    builder.add_mesh(copy, editor::Kit_frame{});
    builder.weld_from(0, 0);
    GEO::Mesh mesh{3, true};
    builder.write(mesh);
    ASSERT_EQ(mesh.facets.nb(), 2u);
    const erhe::geometry::Mesh_attributes attributes{mesh};
    for (const GEO::index_t corner : mesh.facet_corners) {
        const GEO::vec3f                p = erhe::geometry::get_pointf(mesh.vertices, mesh.facet_corners.vertex(corner));
        const std::optional<GEO::vec3f> n = attributes.corner_normal.try_get(corner);
        ASSERT_TRUE(n.has_value()) << corner;
        EXPECT_LT(glm::distance(glm::vec3{n->x, n->y, n->z}, get_normal(p.x, p.y)), 1.0e-5f) << corner;
    }
}

// Two grids at one place in a plane across x: the search along x alone took a minute for them.
TEST(Kit_mesh_builder_texcoords, a_weld_of_a_plane_takes_no_square_of_its_points)
{
    constexpr int    side = 192;
    Kit_mesh_builder builder;
    for (int i = 0; i < (2 * side * side); ++i) {
        static_cast<void>(builder.add_vertex(glm::vec3{0.0f, 0.01f * static_cast<float>(i % side), 0.01f * static_cast<float>((i / side) % side)}));
    }
    const std::chrono::steady_clock::time_point begin = std::chrono::steady_clock::now();
    builder.weld_from(0, 0);
    EXPECT_LT(std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count(), 10.0);
    EXPECT_EQ(builder.get_positions().size(), static_cast<std::size_t>(side * side));
}

// A tent whose first point is behind the weld: the ridge's two points are one, a facet of three points at two places goes,
// and one that loses a point keeps the texture coordinates of the corners that stay.
TEST(Kit_mesh_builder_texcoords, a_weld_joins_points_and_drops_what_collapses)
{
    Kit_mesh_builder builder;
    const uint32_t outside = builder.add_vertex(glm::vec3{0.0f, 0.0f, 0.0f});
    static_cast<void>(builder.add_vertex(glm::vec3{0.0f, 5.0f, 0.0f}));
    static_cast<void>(builder.add_vertex(glm::vec3{5.0f, 5.0f, 0.0f}));
    builder.add_triangle(outside, 2, 1);
    const uint32_t first_vertex = static_cast<uint32_t>(builder.get_positions().size());
    const uint32_t first_facet  = builder.get_facet_count();
    const uint32_t a            = builder.add_vertex(glm::vec3{0.0f, 0.0f, 0.0f}, glm::vec2{0.0f, 1.0f});
    const uint32_t b            = builder.add_vertex(glm::vec3{1.0f, 0.0f, 0.0f}, glm::vec2{1.0f, 1.0f});
    const uint32_t top_b        = builder.add_vertex(glm::vec3{0.5f, 1.0f, 0.0f}, glm::vec2{1.0f, 0.0f});
    const uint32_t top_a        = builder.add_vertex(glm::vec3{0.5f, 1.0f, 5.0e-6f}, glm::vec2{0.25f, 0.0f});
    const uint32_t other_b      = builder.add_vertex(glm::vec3{1.0f, 0.0f, 0.0f}, glm::vec2{7.0f, 7.0f});
    const uint32_t far_corner   = builder.add_vertex(glm::vec3{2.0f, 1.0f, 0.0f}, glm::vec2{8.0f, 7.0f});
    builder.set_slot(1);
    builder.add_triangle(a, top_b, top_a);              // two places
    builder.set_slot(2);
    builder.add_quad(a, b, top_b, top_a);               // a triangle
    builder.set_slot(3);
    builder.add_triangle(other_b, far_corner, top_a);
    builder.add_hard_edge(top_b, top_a);                // no edge any more
    builder.add_hard_edge(other_b, top_a);
    builder.weld_from(first_vertex, first_facet);
    EXPECT_EQ(builder.get_positions().size(), first_vertex + 4u); // a stays beside the point outside
    EXPECT_EQ(builder.get_facet_count(), first_facet + 2u);
    builder.add_triangle(outside, 1, 2); // what is added after it stands
    GEO::Mesh mesh{3, true};
    builder.write(mesh);
    ASSERT_EQ(mesh.facets.nb(), 4u);
    std::vector<uint32_t> slots;
    editor::read_kit_facet_slots(mesh, slots);
    EXPECT_EQ(slots, (std::vector<uint32_t>{0, 2, 3, 3}));
    const auto get_corners = [&mesh](const GEO::index_t facet) {
        std::vector<uint32_t> corners;
        for (GEO::index_t c = 0; c < mesh.facets.nb_vertices(facet); ++c) {
            corners.push_back(mesh.facets.vertex(facet, c));
        }
        return corners;
    };
    EXPECT_EQ(get_corners(1), (std::vector<uint32_t>{a, b, top_b}));
    EXPECT_EQ(get_corners(2), (std::vector<uint32_t>{b, first_vertex + 3u, top_b}));
    expect_near(texcoord_at(mesh, 1, 2), glm::vec2{1.0f,  0.0f});
    expect_near(texcoord_at(mesh, 2, 0), glm::vec2{7.0f,  7.0f}); // a seam: both sides keep theirs
    expect_near(texcoord_at(mesh, 2, 2), glm::vec2{0.25f, 0.0f});
    EXPECT_FALSE(has_texcoord(mesh, 3, 0));
    const erhe::geometry::Attribute_present<GEO::vec3f> normals{mesh.facet_corners.attributes(), erhe::geometry::Attribute_descriptors::s_normal};
    EXPECT_TRUE (normals.has(mesh.facets.corner(1, 1))); // beside the hard edge
    EXPECT_FALSE(normals.has(mesh.facets.corner(1, 0)));
}
